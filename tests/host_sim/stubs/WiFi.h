#pragma once
#include "Arduino.h"
enum { WIFI_AP = 2 };
enum { WIFI_POWER_8_5dBm = 34 };
struct IPAddress { uint8_t b[4]; IPAddress(int a, int c, int d, int e) { b[0] = a; b[1] = c; b[2] = d; b[3] = e; } };
struct WiFiClass {
  int maxClients = -1;
  void mode(int) {}
  bool softAPConfig(IPAddress, IPAddress, IPAddress) { return true; }
  bool softAP(const char *, const char *, int, int, int maxc) { maxClients = maxc; return true; }
  bool setTxPower(int) { return true; }
};
extern WiFiClass WiFi;
