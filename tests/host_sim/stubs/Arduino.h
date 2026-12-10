// Minimal Arduino/ESP32 stand-ins for PC simulation only. NOT used on the board.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <string>
#include <map>
#include <functional>
#include <vector>
#include <math.h>
#define ESP_ARDUINO_VERSION_MAJOR 3
#define PROGMEM
typedef const char *PGM_P;

extern uint64_t g_fakeUs;
inline uint32_t millis() { return (uint32_t)(g_fakeUs / 1000); }
inline uint32_t micros() { return (uint32_t)g_fakeUs; }
inline void delay(uint32_t ms) { g_fakeUs += (uint64_t)ms * 1000; }

class String {
 public:
  std::string s;
  String() {}
  String(const char *c) : s(c ? c : "") {}
  String(const std::string &x) : s(x) {}
  const char *c_str() const { return s.c_str(); }
  bool startsWith(const char *p) const { return s.rfind(p, 0) == 0; }
  bool endsWith(const char *p) const { size_t n = strlen(p); return s.size() >= n && s.compare(s.size() - n, n, p) == 0; }
  String &operator+=(const char *o) { s += o; return *this; }
  bool operator==(const char *o) const { return s == o; }
  bool operator!=(const char *o) const { return s != o; }
  bool operator==(const String &o) const { return s == o.s; }
  bool operator!=(const String &o) const { return s != o.s; }
  String operator+(const char *o) const { return String(s + o); }
  String operator+(const String &o) const { return String(s + o.s); }
};

struct FakeSerial {
  bool quiet = true;
  void begin(int) {}
  explicit operator bool() const { return true; }
  void print(const char *t) { if (!quiet) std::printf("%s", t); }
  void println(const char *t) { if (!quiet) std::printf("%s\n", t); }
  int printf(const char *f, ...) { if (quiet) return 0; va_list a; va_start(a, f); int r = std::vprintf(f, a); va_end(a); return r; }
};
extern FakeSerial Serial;

extern std::map<int, uint32_t> g_ledcDuty;
inline bool ledcAttach(uint8_t pin, uint32_t, uint8_t) { g_ledcDuty[pin] = 0; return true; }
inline bool ledcWrite(uint8_t pin, uint32_t duty) { g_ledcDuty[pin] = duty; return true; }
