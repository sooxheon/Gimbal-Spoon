"""Run from the repository folder: python -m unittest discover -s tests -v  (fake ESP32 only)"""
import importlib.util
import json
import threading
import unittest
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.error import HTTPError
from urllib.parse import parse_qs
from urllib.request import Request, build_opener, ProxyHandler

ROOT = Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('easier_eat_server', ROOT/'server.py')
module=importlib.util.module_from_spec(spec); spec.loader.exec_module(module)
client=build_opener(ProxyHandler({}))

class FakeDevice(BaseHTTPRequestHandler):
    threshold=0.8
    def respond(self, status, data):
        payload=json.dumps(data).encode();self.send_response(status)
        self.send_header('Content-Type','application/json');self.end_headers();self.wfile.write(payload)
    def do_GET(self): self.respond(200, {'threshold':self.__class__.threshold,'imu':True})
    def do_POST(self):
        body=self.rfile.read(int(self.headers.get('Content-Length',0))).decode()
        if self.path=='/api/settings':
            try: value=float(parse_qs(body)['threshold'][0])
            except (ValueError,KeyError): return self.respond(400,{'error':'invalid threshold'})
            if not .2<=value<=3: return self.respond(400,{'error':'out of range'})
            self.__class__.threshold=value
        self.respond(200,{'threshold':self.__class__.threshold,'mode':0})
    def log_message(self,*args): pass

class ProxyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.device=ThreadingHTTPServer(('127.0.0.1',0),FakeDevice)
        cls.proxy=module.AppServer(0, 'http://127.0.0.1:'+str(cls.device.server_port))
        cls.url='http://127.0.0.1:'+str(cls.proxy.server_port)
        for s in (cls.device,cls.proxy): threading.Thread(target=s.serve_forever,daemon=True).start()
    @classmethod
    def tearDownClass(cls):
        for s in (cls.proxy,cls.device):s.shutdown();s.server_close()
    def test_page_and_assets(self):
        for route,part in [('/','온결 스푼'),('/app.js','window.Spoon'),('/device-link.js','/api/state'),
                           ('/test/','기기 점검'),('/test/device.js','setSensitivity'),('/test/app.js','/api/settings')]:
            with client.open(self.url+route) as r:self.assertIn(part,r.read().decode())
        with client.open(self.url+'/assets/fonts/Pretendard-subset.woff2') as r:
            self.assertEqual(r.headers['Content-Type'],'font/woff2'); self.assertGreater(len(r.read()),50000)
    def test_test_redirect(self):
        class NoRedirect(__import__('urllib.request').request.HTTPRedirectHandler):
            def redirect_request(self,*a,**k): return None
        opener=build_opener(ProxyHandler({}),NoRedirect)
        with self.assertRaises(HTTPError) as e:opener.open(self.url+'/test')
        self.assertEqual(e.exception.code,302); self.assertEqual(e.exception.headers['Location'],'/test/')
    def test_setting_roundtrip(self):
        req=Request(self.url+'/api/settings',data=b'threshold=0.3',method='POST')
        with client.open(req) as r:self.assertEqual(json.load(r)['threshold'],.3)
        with client.open(self.url+'/api/state') as r:self.assertEqual(json.load(r)['threshold'],.3)
    def test_device_rejection_preserved(self):
        with self.assertRaises(HTTPError) as e:client.open(Request(self.url+'/api/settings',data=b'threshold=99'))
        self.assertEqual(e.exception.code,400)
    def test_stop_and_heartbeat(self):
        for path in ('/api/stop','/api/ping'):
            with client.open(Request(self.url+path,data=b'')) as r:self.assertEqual(r.status,200)
    def test_unknown_route(self):
        with self.assertRaises(HTTPError) as e:client.open(self.url+'/api/anything')
        self.assertEqual(e.exception.code,404)
    def test_cross_origin_rejected(self):
        req=Request(self.url+'/api/stop',data=b'',headers={'Origin':'https://unrelated.example'})
        with self.assertRaises(HTTPError) as e:client.open(req)
        self.assertEqual(e.exception.code,403)
    def test_code_not_served(self):
        for path in ('/../server.py','/server.py','/firmware/Easier_Eat_SG92R_Web/Easier_Eat_SG92R_Web.ino',
                     '/tools/build_web_files.py','/test/../server.py','/.git/config','/README_KO.md'):
            with self.assertRaises(HTTPError,msg=path) as e:client.open(self.url+path)
            self.assertEqual(e.exception.code,404,path)
    def test_disconnected_device(self):
        previous=self.proxy.device
        unused=ThreadingHTTPServer(('127.0.0.1',0),FakeDevice);port=unused.server_port;unused.server_close()
        self.proxy.device='http://127.0.0.1:'+str(port)
        try:
            with self.assertRaises(HTTPError) as e:client.open(self.url+'/api/state')
            self.assertEqual(e.exception.code,502)
        finally:self.proxy.device=previous

if __name__=='__main__':unittest.main()
