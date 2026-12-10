#pragma once
#include <cmath>

// Pure math (no Arduino dependency) so it can be unit-tested on a PC.
//
// Sensor on the HANDLE: the sensor does not see the servo motion, so there is no
// feedback loop. The spoon is turned by the opposite of the handle's tilt change
// (feedforward). A wrong sign makes the spoon tilt more instead of less, but it
// cannot wind up or oscillate the way a feedback loop can.
namespace spoon {

// Defaults for the PC tests. The firmware passes its own limits (degrees -> us) to the functions below.
constexpr float OUTPUT_LIMIT_US = 150.0f;      // max offset from center pulse [us]
constexpr float SLEW_LIMIT_US_PER_S = 600.0f;  // max change of the offset [us/s]
constexpr float DEG2RAD = 0.01745329252f;
constexpr float RAD2DEG = 57.29577951f;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : (x > hi ? hi : x); }

// Deadband that subtracts the threshold, so the command does not jump at the edge.
inline float deadzone(float e, float threshold) {
  if (std::fabs(e) <= threshold) return 0;
  return e > 0 ? e - threshold : e + threshold;
}

// Spoon rotation needed (relative to the handle) for one axis, in pulse-us.
// deltaDeg: handle angle now minus handle angle at calibration.
// degPerUs: how far the spoon turns per microsecond of pulse (servo + linkage).
// Positive result = turn the spoon in the + direction of that axis.
inline float compensationUs(float deltaDeg, float thresholdDeg, float degPerUs, float limitUs = OUTPUT_LIMIT_US) {
  float q = -deadzone(deltaDeg, thresholdDeg);
  return clampf(q / degPerUs, -limitUs, limitUs);
}

// Move output toward wanted, at most slewUsPerS.
inline float slewTo(float &output, float wanted, float dt, float slewUsPerS = SLEW_LIMIT_US_PER_S) {
  float step = slewUsPerS * dt;
  output += clampf(wanted - output, -step, step);
  return output;
}

// Handle tilt from a gravity vector (sensor frame, Z up when level).
// The convention depends on which servo is mounted directly on the handle (outer axis):
//  outer = roll  -> handle = Ry(pitch) * Rx(roll): roll = atan2(gy, gz), pitch = atan2(-gx, sqrt(gy^2+gz^2))
//  outer = pitch -> handle = Rx(roll) * Ry(pitch): roll = atan2(gy, sqrt(gx^2+gz^2)), pitch = atan2(-gx, gz)
// With the matching convention, turning outer by -angle and inner by -angle levels the spoon exactly.
inline void tiltAngles(float gx, float gy, float gz, bool outerIsRoll, float &rollDeg, float &pitchDeg) {
  if (outerIsRoll) {
    rollDeg = std::atan2(gy, gz) * RAD2DEG;
    pitchDeg = std::atan2(-gx, std::sqrt(gy * gy + gz * gz)) * RAD2DEG;
  } else {
    rollDeg = std::atan2(gy, std::sqrt(gx * gx + gz * gz)) * RAD2DEG;
    pitchDeg = std::atan2(-gx, gz) * RAD2DEG;
  }
}

// Gravity direction for roll/pitch given in the "outer = roll" convention.
inline void gravityFromRollPitch(float rollDeg, float pitchDeg, float &gx, float &gy, float &gz) {
  float r = rollDeg * DEG2RAD, p = pitchDeg * DEG2RAD;
  gx = -std::sin(p);
  gy = std::sin(r) * std::cos(p);
  gz = std::cos(r) * std::cos(p);
}

}  // namespace spoon
