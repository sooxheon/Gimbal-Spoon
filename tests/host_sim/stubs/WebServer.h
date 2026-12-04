#pragma once
#include "Arduino.h"
enum HTTPMethod { HTTP_GET, HTTP_POST };
struct FakeResponse { int code = 0; std::string type, body, location; bool gzip = false; std::string cache; };
class WebServer {
  struct Route { std::string path; HTTPMethod m; std::function<void()> fn; };
  std::vector<Route> routes; std::function<void()> nf;
  std::map<std::string, std::string> args; std::string curUri, curHost; std::string pendingLocation; bool pendingGzip = false; std::string pendingCache;
 public:
  FakeResponse last;
  explicit WebServer(int) {}
  void on(const char *p, HTTPMethod m, std::function<void()> f) { routes.push_back({p, m, f}); }
  void onNotFound(std::function<void()> f) { nf = f; }
  void begin() {}
  void handleClient() {}
  bool hasArg(const char *n) { return args.count(n) > 0; }
  String arg(const char *n) { auto it = args.find(n); return it == args.end() ? String("") : String(it->second); }
  String uri() { return String(curUri); }
  String hostHeader() { return String(curHost); }
  void sendHeader(const char *k, const String &v, bool = false) {
    std::string key(k);
    if (key == "Location") pendingLocation = v.s;
    if (key == "Content-Encoding" && v.s == "gzip") pendingGzip = true;
    if (key == "Cache-Control") pendingCache = v.s;
  }
  void sendBytes(int c, const char *t, const char *b, size_t n) {
    last.code = c; last.type = t; last.body.assign(b, n); last.location = pendingLocation; last.gzip = pendingGzip; last.cache = pendingCache;
    pendingLocation.clear(); pendingGzip = false; pendingCache.clear();
  }
  void send(int c, const char *t, const char *b) { sendBytes(c, t, b, strlen(b)); }
  void send_P(int c, PGM_P t, PGM_P b) { send(c, t, b); }
  void send_P(int c, PGM_P t, PGM_P b, size_t n) { sendBytes(c, t, b, n); }
  // test helper
  FakeResponse request(HTTPMethod m, const std::string &path, std::map<std::string, std::string> a = {}, const std::string &host = "192.168.4.1") {
    args = a; curUri = path; curHost = host; last = FakeResponse();
    for (auto &r : routes) if (r.path == path && r.m == m) { r.fn(); return last; }
    nf(); return last;
  }
};
