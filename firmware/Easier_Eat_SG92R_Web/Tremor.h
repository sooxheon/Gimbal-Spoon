#pragma once
#include <cmath>

// Hand-tremor estimate from the HANDLE accelerometer (no Arduino dependency, PC-testable).
//  - 2.5 Hz high-pass per axis removes gravity and slow, intended arm movement.
//  - Intensity [g] = RMS of the high-passed acceleration vector over the last 2 s.
//  - Frequency [Hz] = strongest 3-12 Hz component (Goertzel, Hann window) of the busiest axis.
//  - A new estimate every 0.5 s. Frequency is 0 when there is no clear tremor.
// These numbers are for display/records. They are not clinically validated.
namespace spoon {

class TremorMeter {
 public:
  static constexpr int N = 200;            // 2 s window at 100 Hz
  static constexpr int HOP = 50;           // new estimate every 0.5 s
  static constexpr int WARMUP = 100;       // samples ignored after reset (filter settling)
  static constexpr float FS = 100.0f;
  static constexpr float F_MIN = 3.0f, F_STEP = 0.25f;
  static constexpr int BINS = 37;          // 3.0 ... 12.0 Hz
  static constexpr float MIN_G = 0.01f;    // weaker than this -> "no clear tremor"

  void begin() {
    const float PI_F = 3.14159265f;
    float w0 = 2 * PI_F * 2.5f / FS, c = std::cos(w0), alpha = std::sin(w0) / (2 * 0.7071f);
    float a0 = 1 + alpha;
    b0_ = (1 + c) / 2 / a0; b1_ = -(1 + c) / a0; b2_ = b0_;
    a1_ = -2 * c / a0; a2_ = (1 - alpha) / a0;
    for (int k = 0; k < BINS; k++) coef_[k] = 2 * std::cos(2 * PI_F * (F_MIN + k * F_STEP) / FS);
    for (int i = 0; i < N; i++) win_[i] = 0.5f - 0.5f * std::cos(2 * PI_F * i / (N - 1));
    reset();
  }

  void reset() {
    for (int a = 0; a < 3; a++) z1_[a] = z2_[a] = 0;
    pos_ = count_ = since_ = 0;
    warm_ = WARMUP;
    hz_ = g_ = 0;
  }

  // Add one sample [g]. Returns true when a new estimate is ready.
  bool add(float ax, float ay, float az) {
    const float x[3] = {ax, ay, az};
    for (int a = 0; a < 3; a++) {
      float y = b0_ * x[a] + z1_[a];
      z1_[a] = b1_ * x[a] - a1_ * y + z2_[a];
      z2_[a] = b2_ * x[a] - a2_ * y;
      buf_[a][pos_] = y;
    }
    if (warm_ > 0) { warm_--; return false; }
    pos_ = (pos_ + 1) % N;
    if (count_ < N) count_++;
    if (++since_ < HOP || count_ < N) return false;
    since_ = 0;
    compute();
    return true;
  }

  float hz() const { return hz_; }
  float g() const { return g_; }

 private:
  void compute() {
    float energy[3] = {0, 0, 0};
    for (int a = 0; a < 3; a++)
      for (int i = 0; i < N; i++) energy[a] += buf_[a][i] * buf_[a][i];
    g_ = std::sqrt((energy[0] + energy[1] + energy[2]) / N);
    int k = 0;
    for (int a = 1; a < 3; a++) if (energy[a] > energy[k]) k = a;

    float p[BINS], sum = 0;
    for (int b = 0; b < BINS; b++) {
      float s1 = 0, s2 = 0, c = coef_[b];
      for (int i = 0; i < N; i++) {
        float s = buf_[k][(pos_ + i) % N] * win_[i] + c * s1 - s2;
        s2 = s1; s1 = s;
      }
      p[b] = s1 * s1 + s2 * s2 - c * s1 * s2;
      sum += p[b];
    }
    int m = 0;
    for (int b = 1; b < BINS; b++) if (p[b] > p[m]) m = b;
    float delta = 0;
    if (m > 0 && m < BINS - 1) {
      float den = p[m - 1] - 2 * p[m] + p[m + 1];
      if (den < 0) delta = 0.5f * (p[m - 1] - p[m + 1]) / den;
    }
    bool clear = g_ >= MIN_G && p[m] > 3.0f * (sum / BINS);
    hz_ = clear ? F_MIN + (m + delta) * F_STEP : 0.0f;
  }

  float b0_ = 0, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0;
  float z1_[3] = {0, 0, 0}, z2_[3] = {0, 0, 0};
  float buf_[3][N] = {};
  float coef_[BINS] = {};
  float win_[N] = {};
  int pos_ = 0, count_ = 0, since_ = 0, warm_ = WARMUP;
  float hz_ = 0, g_ = 0;
};

}  // namespace spoon
