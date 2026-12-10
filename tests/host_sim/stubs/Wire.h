#pragma once
#include "Arduino.h"
struct FakeMpu { int wiredSda = 9, wiredScl = 8; float accelScale = 1.0f; bool present = true; uint8_t who = 0x68; float ax = 0, ay = 0, az = 1, gx = 0, gy = 0, gz = 0; uint8_t regs[128] = {}; };
extern FakeMpu g_mpu;
class TwoWire {
  uint8_t tx[8]; int txn = 0; uint8_t ptr = 0; uint8_t rx[32]; int rxn = 0, rxi = 0;
  static void put(uint8_t *b, float v) { long x = lroundf(v); if (x > 32767) x = 32767; if (x < -32768) x = -32768; int16_t i = (int16_t)x; b[0] = (uint8_t)((uint16_t)i >> 8); b[1] = (uint8_t)(i & 0xFF); }
 public:
  int sda = -1, scl = -1;
  bool begin(int a, int b, uint32_t) { sda = a; scl = b; return true; }
  void end() {}
  void setTimeOut(uint16_t) {}
  void beginTransmission(uint8_t) { txn = 0; }
  size_t write(uint8_t v) { if (txn < 8) tx[txn++] = v; return 1; }
  uint8_t endTransmission(bool = true) {
    if (!g_mpu.present || !(sda == g_mpu.wiredSda && scl == g_mpu.wiredScl)) return 2;
    ptr = tx[0];
    if (txn >= 2) g_mpu.regs[tx[0] & 127] = tx[1];
    return 0;
  }
  uint8_t requestFrom(int, int n) {
    if (!g_mpu.present || !(sda == g_mpu.wiredSda && scl == g_mpu.wiredScl)) return 0;
    uint8_t d[128] = {};
    d[0x75] = g_mpu.who;
    for (int r : {0x19, 0x1A, 0x1B, 0x1C, 0x6B}) d[r] = g_mpu.regs[r];
    put(&d[0x3B], g_mpu.ax * 8192 * g_mpu.accelScale); put(&d[0x3D], g_mpu.ay * 8192 * g_mpu.accelScale); put(&d[0x3F], g_mpu.az * 8192 * g_mpu.accelScale);
    put(&d[0x43], g_mpu.gx * 65.5f); put(&d[0x45], g_mpu.gy * 65.5f); put(&d[0x47], g_mpu.gz * 65.5f);
    rxn = n; rxi = 0;
    for (int i = 0; i < n && i < 32; i++) rx[i] = d[(ptr + i) & 127];
    return (uint8_t)n;
  }
  int read() { return rxi < rxn ? rx[rxi++] : -1; }
};
extern TwoWire Wire;
