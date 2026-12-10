"""Local development server for the team app + setup page, with an ESP32 API relay.

    python server.py                 then open http://127.0.0.1:8000  (team app)
                                               http://127.0.0.1:8000/test/  (setup page)
Laptop must be on the spoon's Wi-Fi (Team1_GimbalSpoon). No pip packages; Python >= 3.9.
Edits to web files show after a browser refresh. The board itself serves the same files
after `python tools/build_web_files.py` and a firmware upload.
"""
import argparse
import http.client
import mimetypes
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.error import HTTPError, URLError
from urllib.parse import unquote, urlsplit
from urllib.request import Request, build_opener, ProxyHandler

ROOT = Path(__file__).resolve().parent
TEST_DIR = ROOT / 'test-page'
APP_FILES = {'index.html', 'style.css', 'app.js', 'device-link.js'}
ROUTES = {
    ('GET', '/api/state'), ('POST', '/api/ping'), ('POST', '/api/stop'),
    ('POST', '/api/calibrate'), ('POST', '/api/settings'), ('POST', '/api/save'),
    ('POST', '/api/mechanics'), ('POST', '/api/mode'),
}
mimetypes.add_type('font/woff2', '.woff2')
mimetypes.add_type('text/javascript', '.js')


class AppServer(ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, port, device):
        super().__init__(('127.0.0.1', port), Handler)
        self.device = device.rstrip('/')
        self.device_lock = threading.Lock()
        # Send device traffic directly, not through system HTTP proxy settings.
        self.opener = build_opener(ProxyHandler({}))


def resolve_static(path):
    """Map a URL path to a file the web app may serve, or None."""
    if path in ('', '/'):
        path = '/index.html'
    if path == '/test/':
        path = '/test/index.html'
    rel = unquote(path).lstrip('/')
    if rel.startswith('test/'):
        base, rel = TEST_DIR, rel[len('test/'):]
    elif rel in APP_FILES or rel.startswith('assets/'):
        base = ROOT
    else:
        return None
    candidate = (base / rel).resolve()
    try:
        candidate.relative_to(base.resolve())
    except ValueError:
        return None
    if base == ROOT and not (rel in APP_FILES or candidate.is_relative_to((ROOT / 'assets').resolve())):
        return None
    return candidate if candidate.is_file() else None


class Handler(BaseHTTPRequestHandler):
    def reply(self, status, body, content_type='text/plain; charset=utf-8', extra=None):
        if isinstance(body, str):
            body = body.encode('utf-8')
        self.send_response(status)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(body)))
        self.send_header('Cache-Control', 'no-store')
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != 'HEAD':
            try:
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

    def allowed_origin(self):
        port = self.server.server_port
        hosts = {f'127.0.0.1:{port}', f'localhost:{port}'}
        if self.headers.get('Host') not in hosts:
            self.reply(403, 'Open this server at http://127.0.0.1:' + str(port))
            return False
        origin = self.headers.get('Origin')
        if origin and origin not in {'http://' + h for h in hosts}:
            self.reply(403, 'Cross-origin requests are not allowed.')
            return False
        return True

    def do_GET(self):
        if not self.allowed_origin():
            return
        parsed = urlsplit(self.path)
        if parsed.path.startswith('/api/'):
            return self.forward()
        if parsed.path == '/test':
            return self.reply(302, '', extra={'Location': '/test/'})
        f = resolve_static(parsed.path)
        if f is None:
            return self.reply(404, 'Not found')
        ctype = mimetypes.guess_type(f.name)[0] or 'application/octet-stream'
        if ctype.startswith('text/') or ctype in ('application/javascript', 'image/svg+xml'):
            ctype += '; charset=utf-8'
        self.reply(200, f.read_bytes(), ctype)

    def do_HEAD(self):
        self.do_GET()

    def do_POST(self):
        if self.allowed_origin():
            self.forward()

    def forward(self):
        parsed = urlsplit(self.path)
        if (self.command, parsed.path) not in ROUTES or parsed.query:
            return self.reply(404, 'Unknown device API.')
        body = None
        if self.command == 'POST':
            if self.headers.get('Transfer-Encoding'):
                return self.reply(400, 'Use Content-Length.')
            try:
                length = int(self.headers.get('Content-Length', '0'))
            except ValueError:
                return self.reply(400, 'Invalid length.')
            if not 0 <= length <= 4096:
                return self.reply(413, 'Request too large.')
            body = self.rfile.read(length)
        if not self.server.device_lock.acquire(timeout=0.4):
            return self.reply(503, 'Device is busy. Try again.')
        try:
            req = Request(self.server.device + parsed.path, data=body, method=self.command,
                          headers={'Content-Type': 'application/x-www-form-urlencoded'})
            try:
                with self.server.opener.open(req, timeout=1.2) as r:
                    payload = r.read(65537)
                    if len(payload) > 65536:
                        return self.reply(502, 'Device response too large.')
                    self.reply(r.status, payload, r.headers.get('Content-Type', 'text/plain'))
            except HTTPError as e:
                self.reply(e.code, e.read(65536), e.headers.get('Content-Type', 'text/plain'))
            except (URLError, OSError, http.client.HTTPException):
                self.reply(502, 'ESP32 연결 실패: Team1_GimbalSpoon Wi-Fi 연결과 보드 전원을 확인하세요.')
        finally:
            self.server.device_lock.release()

    def log_message(self, fmt, *args):
        # Avoid flooding the terminal with polling requests.
        if not self.path.startswith(('/api/state', '/api/ping')):
            super().log_message(fmt, *args)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--port', type=int, default=8000)
    parser.add_argument('--device', default='http://192.168.4.1')
    args = parser.parse_args()
    u = urlsplit(args.device)
    if u.scheme != 'http' or not u.hostname or u.path not in ('', '/') or u.query or u.fragment or u.username:
        parser.error('--device must be a plain http://host[:port] address')
    if not 1 <= args.port <= 65535:
        parser.error('--port must be 1..65535')
    try:
        server = AppServer(args.port, args.device)
    except OSError as e:
        parser.exit(1, f'Cannot start server: {e}\nTry: python server.py --port 8001\n')
    print(f'App:   http://127.0.0.1:{args.port}\nSetup: http://127.0.0.1:{args.port}/test/\n'
          f'ESP32: {args.device}\nStop server: Ctrl+C', flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()


if __name__ == '__main__':
    main()
