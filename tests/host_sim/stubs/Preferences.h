#pragma once
#include "Arduino.h"
extern std::map<std::string, float> g_prefs;
struct Preferences {
  bool begin(const char *, bool) { return true; }
  float getFloat(const char *k, float d) { auto it = g_prefs.find(k); return it == g_prefs.end() ? d : it->second; }
  size_t putFloat(const char *k, float v) { g_prefs[k] = v; return 4; }
  int getInt(const char *k, int d) { auto it = g_prefs.find(k); return it == g_prefs.end() ? d : (int)it->second; }
  size_t putInt(const char *k, int v) { g_prefs[k] = (float)v; return 4; }
  bool getBool(const char *k, bool d) { auto it = g_prefs.find(k); return it == g_prefs.end() ? d : it->second != 0; }
  size_t putBool(const char *k, bool v) { g_prefs[k] = v ? 1.0f : 0.0f; return 1; }
};
