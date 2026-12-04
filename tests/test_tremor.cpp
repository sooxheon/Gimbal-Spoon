// PC unit tests for Tremor.h
// Build & run:  g++ -std=c++17 -I firmware/Easier_Eat_SG92R_Web tests/test_tremor.cpp -o t && ./t
#include <cmath>
#include <cstdio>
#include <random>
#include <initializer_list>
#include "Tremor.h"
static int failures = 0;
#define CHECK(c, m) do { if (!(c)) { std::printf("FAIL: %s\n", m); failures++; } else std::printf("ok   %s\n", m); } while (0)
using spoon::TremorMeter;
static TremorMeter t;
static void feed(float seconds, float hz, float ampG, float tilt, float noise, float slowArm = 0) {
  std::mt19937 r(7); std::normal_distribution<float> n(0, noise);
  for (int i = 0; i < (int)(seconds * 100); i++) {
    float s = i / 100.0f;
    float trem = ampG * std::sin(2 * 3.14159265f * hz * s);
    float arm = slowArm * std::sin(2 * 3.14159265f * 0.4f * s);      // slow lifting motion
    t.add(-std::sin(tilt) + 0.6f * trem + n(r), 0.8f * trem + arm + n(r), std::cos(tilt) + n(r));
  }
}
int main() {
  t.begin();
  char m[160];
  for (float hz : {4.0f, 5.5f, 8.0f, 11.0f}) {
    t.reset(); feed(4, hz, 0.15f, 0.3f, 0.003f);
    std::snprintf(m, sizeof m, "%.1f Hz tremor -> %.2f Hz, %.3f g (true vector RMS %.3f g)", hz, t.hz(), t.g(), 0.15f * std::sqrt(0.36f + 0.64f) / std::sqrt(2.0f));
    CHECK(std::fabs(t.hz() - hz) < 0.3f && std::fabs(t.g() - 0.106f) < 0.02f, m);
  }
  t.reset(); feed(4, 5, 0, 0.3f, 0.002f);
  std::snprintf(m, sizeof m, "still hand -> %.2f Hz, %.4f g (no tremor reported)", t.hz(), t.g());
  CHECK(t.hz() == 0 && t.g() < 0.01f, m);
  t.reset(); feed(4, 6, 0.05f, 0.3f, 0.002f, 0.3f);
  std::snprintf(m, sizeof m, "6 Hz tremor during slow 0.4 Hz arm movement -> %.2f Hz", t.hz());
  CHECK(std::fabs(t.hz() - 6) < 0.3f, m);
  std::printf(failures ? "\n%d FAILED\n" : "\nALL PASSED\n", failures);
  return failures ? 1 : 0;
}
