// PC unit tests for ControlMath.h (sensor on the handle, feedforward)
// Build & run:  g++ -std=c++17 -I arduino/Easier_Eat_SG92R_Web tests/test_control_math.cpp -o t && ./t
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include "ControlMath.h"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::printf("FAIL: %s\n", msg); failures++; } else std::printf("ok   %s\n", msg); } while (0)

using namespace spoon;

struct M { float a[3][3]; };
static M mul(const M &x, const M &y) { M r{}; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) for (int k = 0; k < 3; k++) r.a[i][j] += x.a[i][k] * y.a[k][j]; return r; }
static M rx(float d) { float c = std::cos(d * DEG2RAD), s = std::sin(d * DEG2RAD); return M{{{1, 0, 0}, {0, c, -s}, {0, s, c}}}; }
static M ry(float d) { float c = std::cos(d * DEG2RAD), s = std::sin(d * DEG2RAD); return M{{{c, 0, s}, {0, 1, 0}, {-s, 0, c}}}; }
static float tiltOf(const M &r) { return std::acos(std::fmin(1.0f, r.a[2][2])) * RAD2DEG; }

int main() {
  // Dead band
  CHECK(deadzone(0.5f, 0.8f) == 0, "change below threshold -> 0");
  CHECK(std::fabs(deadzone(0.5f, 0.3f) - 0.2f) < 1e-6f, "0.5 deg with 0.3 threshold -> 0.2");
  CHECK(deadzone(-0.5f, 0.3f) == -deadzone(0.5f, 0.3f), "dead band is symmetric");

  // Compensation: opposite sign, scale, limit
  CHECK(std::fabs(compensationUs(5.0f, 0.0f, 0.09f) + 55.56f) < 0.05f, "+5 deg handle -> -55.6 us at 9 deg/100us");
  CHECK(compensationUs(0.5f, 0.8f, 0.09f) == 0, "inside threshold -> no command");
  CHECK(compensationUs(40.0f, 0.8f, 0.09f) == -OUTPUT_LIMIT_US, "large change clamps to -150 us");
  CHECK(compensationUs(-40.0f, 0.8f, 0.09f) == OUTPUT_LIMIT_US, "large negative change clamps to +150 us");

  // Firmware limits passed in: +-75 deg at 9 deg/100us = +-833 us, 180 deg/s = 2000 us/s
  CHECK(std::fabs(compensationUs(-90.0f, 0.0f, 0.09f, 833.3f) - 833.3f) < 0.1f, "custom limit: 90 deg request clamps to 833 us (75 deg)");
  {
    float o = 0, prev = 0, maxStep = 0;
    for (int k = 0; k < 100; k++) { slewTo(o, 800.0f, 0.01f, 2000.0f); maxStep = std::fmax(maxStep, o - prev); prev = o; }
    CHECK(maxStep <= 20.0f + 1e-3f && std::fabs(o - 800.0f) < 1e-3f, "custom slew 2000 us/s reaches 800 us in 0.4 s");
  }

  // Slew limit
  {
    float o = 0, maxStep = 0, prev = 0;
    for (int k = 0; k < 100; k++) { slewTo(o, 150.0f, 0.01f); maxStep = std::fmax(maxStep, o - prev); prev = o; }
    CHECK(maxStep <= SLEW_LIMIT_US_PER_S * 0.01f + 1e-4f && std::fabs(o - 150.0f) < 1e-3f, "slew <= 600 us/s and reaches target");
  }

  // Gravity round trip (outer = roll convention)
  {
    float gx, gy, gz, r, p;
    gravityFromRollPitch(12.0f, -20.0f, gx, gy, gz);
    tiltAngles(gx, gy, gz, true, r, p);
    CHECK(std::fabs(r - 12.0f) < 1e-3f && std::fabs(p + 20.0f) < 1e-3f, "gravity <-> roll/pitch round trip");
  }

  // Exact leveling for both gimbal orders, large combined tilt
  for (bool outerRoll : {true, false}) {
    float worst = 0, worstWrong = 0;
    for (float a : {-25.0f, -10.0f, 0.0f, 15.0f, 25.0f})
      for (float b : {-25.0f, -5.0f, 0.0f, 10.0f, 25.0f}) {
        M h = outerRoll ? mul(ry(b), rx(a)) : mul(rx(a), ry(b));      // handle attitude
        float g[3] = {h.a[2][0], h.a[2][1], h.a[2][2]};              // gravity in handle frame = R^T z
        float r, p, rw, pw;
        tiltAngles(g[0], g[1], g[2], outerRoll, r, p);
        tiltAngles(g[0], g[1], g[2], !outerRoll, rw, pw);
        M s = outerRoll ? mul(h, mul(rx(-r), ry(-p))) : mul(h, mul(ry(-p), rx(-r)));
        M sw = outerRoll ? mul(h, mul(rx(-rw), ry(-pw))) : mul(h, mul(ry(-pw), rx(-rw)));
        worst = std::fmax(worst, tiltOf(s));
        worstWrong = std::fmax(worstWrong, tiltOf(sw));
      }
    char msg[120];
    std::snprintf(msg, sizeof msg, "outer=%s: spoon level within %.4f deg up to 25/25 deg (wrong order setting: %.2f deg)",
                  outerRoll ? "roll" : "pitch", worst, worstWrong);
    CHECK(worst < 0.05f, msg);   // 0.03 deg = float rounding seen through acos
  }

  std::printf(failures ? "\n%d FAILED\n" : "\nALL PASSED\n", failures);
  return failures ? 1 : 0;
}
