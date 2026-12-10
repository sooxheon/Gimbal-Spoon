// Easier Eat / 온결 스푼 - SG92R x2 (2-axis gimbal) + MPU6050 on the HANDLE
// Board: ESP32-C3 SuperMini -> "ESP32C3 Dev Module", USB CDC On Boot: Enabled
// Core : esp32 by Espressif Systems 3.x (no external libraries)
//
// What the board does by itself (no phone needed)
//   - Keeps the spoon at the attitude recorded at setup (feedforward from the handle sensor).
//     This runs automatically after power-on, once the team has saved the setup on /test.
//   - Measures hand tremor (Hz, g) and whether the spoon is being held/moved.
// What the phone adds
//   - Team app at http://192.168.4.1/ : meal records, live tremor, sensitivity.
//   - Setup page at http://192.168.4.1/test : servo test, axis/sign, scale, reference, save.
//
// Safety design
//   - Auto leveling runs only when axis/sign and reference are set (saved setup).
//   - Pauses (PWM off) while the /test page is open, when put down and still for 60 s,
//     when the handle is tilted > 60 deg or > 30 deg from the reference, or when the IMU fails.
//   - Spoon correction is limited to +-75 deg and 180 deg/s (MAX_CORRECTION_DEG, MAX_SPEED_DEG_S),
//     and the left-right servo (servo 1) to +-50 deg (SERVO1_MAX_CORRECTION_DEG) so it never presses
//     the spoon against the frame (0.6.2: a servo was damaged that way).
//   - Servo protection (0.6.3): if a servo has been held at a large angle (> 60 deg) for 2 s, e.g.
//     pressed against the frame or put down tilted, it is relaxed (no pulses) until the needed
//     correction is below 50 deg again. Normal leveling and the full angle range are unchanged.
//   - /test output modes (servo test, center, 20 s test) still need the page's heartbeat.
//   - Eating angle (0.6.1, app setting): the leveling code is unchanged. Only after it has written the
//     servos, eatStep() lets the servo of the eating direction go back to center while the handle is
//     tipped to the recorded eating angle (spoon then moves with the handle like a normal spoon).
//     Nothing happens until an angle is recorded; auto leveling only, not the /test 20 s test.
//   - Turning the power switch off is the real "off". Keep it within reach.
// This is a prototype. It is NOT validated tremor cancellation or a medical device.

#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "ControlMath.h"
#include "Tremor.h"
#include "WebFiles.h"

#if defined(ESP_ARDUINO_VERSION_MAJOR) && (ESP_ARDUINO_VERSION_MAJOR < 3)
#error "Install 'esp32 by Espressif Systems' 3.x or newer (Boards Manager)."
#endif

// ===================== Settings you may change =====================
#define USE_CAPTIVE_PORTAL 1   // 1: phone shows the app right after joining Wi-Fi
const char *FW_VERSION = "0.6.3-eat";
const char *AP_SSID = "Team1_GimbalSpoon";
const char *AP_PASS = "Team1_2026";   // >= 8 chars. If changed, regenerate the QR codes.
const char *AP_IP_STR = "192.168.4.1";
const int BATTERY_PLACEHOLDER_PCT = 82;   // no battery sensing circuit yet: fixed display value

// Pins as wired in the team's circuit (ESP32-C3 SuperMini, USB up: right column 5V G 3.3 4 3 2 1 0,
// left column 5 6 7 8 9 10 20 21).
const int PIN_SERVO1 = 4;
const int PIN_SERVO2 = 3;
// MPU6050 I2C pins: the firmware searches every pair of these free pins until the sensor answers.
// The circuit uses SDA = GPIO9, SCL = GPIO8 (tried first). Any other free pins also work.
// Not used: GPIO3/4 (servos), GPIO18/19 (USB).
const int I2C_FREE_PINS[] = {9, 8, 20, 21, 6, 7, 5, 10, 0, 1, 2};
const int I2C_FREE_PIN_COUNT = sizeof(I2C_FREE_PINS) / sizeof(I2C_FREE_PINS[0]);
const uint32_t I2C_HZ = 100000;      // 100 kHz: tolerant of longer wires inside the handle

const int PULSE_CENTER_US = 1500;
const int PULSE_MIN_US = 600;        // absolute hard limits for any command (SG92R about +-80 deg)
const int PULSE_MAX_US = 2400;       // if a servo buzzes or hits its end stop, narrow these
const int TEST_OFFSET_US = 60;
const float MAX_CORRECTION_DEG = 75.0f;   // largest spoon correction per axis (frame allows ~90 deg)
const float MAX_SPEED_DEG_S = 180.0f;     // fastest spoon correction speed
const float SERVO1_MAX_CORRECTION_DEG = 50.0f;   // left-right servo (servo 1): smaller limit, keeps the spoon off the frame
// Servo protection: long holds at a large angle (pressing on the frame) relax that servo.
const float PROTECT_DEG = 60.0f;              // servo angle from center that counts as "large"
const uint32_t PROTECT_HOLD_MS = 2000;        // held that long -> relax the servo
const float PROTECT_RESUME_DEG = 50.0f;       // resume when the needed correction is below this

const uint32_t SAMPLE_US = 10000;            // 100 Hz sensor / control period
const uint32_t SERVO_TEST_MS = 4000;
const uint32_t SESSION_MS = 20000;           // /test 20 s control test
const uint32_t HEARTBEAT_TIMEOUT_MS = 2500;  // /test output modes
const uint32_t TEST_PAGE_HOLD_MS = 3000;     // auto leveling paused while /test pings arrive
const float STALL_LIMIT_S = 0.080f;
const float ABS_TILT_LIMIT_DEG = 85.0f;      // handle tilt (near 90 deg the angles become unreliable)
const float CAL_TILT_LIMIT_DEG = 45.0f;      // handle tilt allowed at calibration
const float DELTA_LIMIT_DEG = 80.0f;         // handle change from reference (above MAX_CORRECTION_DEG)
const float RESUME_DELTA_DEG = 70.0f;        // auto leveling resumes below this
const float START_DELTA_LIMIT_DEG = 10.0f;   // /test 20 s test must start near the reference

const uint32_t AUTO_BOOT_MS = 1000;          // settle before auto leveling starts
const uint32_t REST_AFTER_MS = 60000;        // still this long -> servos rest
const float STILL_DPS = 1.5f;                // below: not moving
const float WAKE_DPS = 3.0f;                 // above: moving again
const float IN_USE_DPS = 4.0f;               // above for 1 s: spoon is held and used
const uint32_t IN_USE_ON_MS = 1000, IN_USE_OFF_STILL_MS = 5000;

const float THRESHOLD_MIN = 0.2f, THRESHOLD_MAX = 3.0f, THRESHOLD_DEFAULT = 0.8f;
const float SCALE_MIN = 4.0f, SCALE_MAX = 20.0f, SCALE_DEFAULT = 9.0f;  // spoon deg per 100 us

// Eating angle (app setting): pause the leveling of the eating direction while the handle is tipped this far.
const float EAT_ANGLE_MIN_DEG = 20.0f, EAT_ANGLE_MAX_DEG = 60.0f;   // recorded eating angle (handle tilt)
const float EAT_MARGIN_DEG = 5.0f;           // pause starts 5 deg before the recorded angle
const float EAT_HYST_DEG = 5.0f;             // ... and ends 5 deg below that
const float EAT_FADE_IN_S = 0.3f;            // leveling -> paused
const float EAT_FADE_OUT_S = 0.25f;          // paused -> leveling again

const int CAL_SAMPLES = 200;                 // ~2 s at 100 Hz
const float CAL_GYRO_STD_LIMIT_DPS = 3.0f;   // larger -> "moved during calibration"
const float COMP_ALPHA = 0.98f;              // complementary filter (gyro weight)
// ===================================================================

enum Mode { MODE_OFF = 0, MODE_TEST1 = 1, MODE_TEST2 = 2, MODE_CENTER = 3, MODE_CONTROL = 4 };
enum Axis { AXIS_ROLL = 0, AXIS_PITCH = 1 };
enum Level { LV_DISABLED = 0, LV_NEED_SETUP, LV_NO_IMU, LV_TEST, LV_BOOT, LV_ACTIVE, LV_REST, LV_SUSPEND };
// Types used in function parameters must be declared before the first function:
// Arduino IDE inserts automatic function prototypes there.
struct ImuSample { float ax, ay, az, gx, gy, gz; };
enum CtlResult { CTL_OK = 0, CTL_TILT, CTL_DELTA };

const char *LEVEL_TEXT[] = {"꺼짐", "설정 필요", "센서 확인 필요", "점검 중", "준비 중", "작동 중", "쉬는 중", "멈춤 (기울기 큼)"};

const float kRad2Deg = spoon::RAD2DEG;
const float kDeg2Rad = spoon::DEG2RAD;
const uint32_t LEDC_FREQ = 50;
const uint8_t LEDC_BITS = 14;

WebServer server(80);
DNSServer dns;
Preferences prefs;
IPAddress apIP(192, 168, 4, 1);
spoon::TremorMeter tremor;

// ----- sensor / estimator (angles in the "outer = roll" convention) -----
bool imuOk = false;
uint8_t whoAmI = 0;
int i2cSda = -1, i2cScl = -1;           // I2C pins in use (found at start)
uint8_t mpuAddr = 0x68;                // 0x68 (AD0 -> GND) or 0x69, found at start
char imuError[160] = "";                // why the sensor failed (serial monitor and /test page)
bool estimatorReady = false;
float rollDeg = 0, pitchDeg = 0;
float gyroBias[3] = {0, 0, 0};
float accelMag = 1.0f;
float accelGain = 1.0f;                // corrects sensors that read e.g. 1.15 g at rest (set at calibration)
char calMsg[160] = "";

// ----- motion / use -----
float motionDps = 0;                         // smoothed gyro magnitude
uint32_t stillMs = 0, busyMs = 0;
bool inUse = false;

// ----- calibration (reference) -----
bool calibrated = false, calibrating = false;
int calCount = 0;
double calSum[6], calSq[3];
float refGravity[3] = {0, 0, 1};             // handle gravity direction at calibration

// ----- settings -----
float threshold = THRESHOLD_DEFAULT, savedThreshold = THRESHOLD_DEFAULT;
float scale = SCALE_DEFAULT, savedScale = SCALE_DEFAULT;
bool mechanicsSet = false, swapAxes = false;
int sign1 = 1, sign2 = 1, outerServo = 1;
bool autoLevel = true;
bool setupSaved = false;                     // mechanics + reference stored in flash
bool eatOn = true;                           // eating angle switch
int eatAxis = -1, eatDir = 0;                // eating direction (axis 0 roll / 1 pitch, sign), -1 = not recorded
float eatAngleDeg = 0;                       // recorded eating angle
bool eatActive = false;                      // handle is at the eating angle now
float eatBlend = 0;                          // 0 = normal leveling, 1 = eating direction paused
uint32_t eatLastMs = 0;
bool protectOn[2] = {false, false};          // servo relaxed by the protection
uint32_t protectHoldMs[2] = {0, 0}, protectLastMs = 0;
char eatMsg[160] = "";

// ----- output -----
int mode = MODE_OFF;
uint32_t modeStartMs = 0, lastPingMs = 0, lastTestPingMs = 0;
bool testPingSeen = false;
int pulse1 = 0, pulse2 = 0;                  // 0 = no pulses
float outUs[2] = {0, 0};
int level = LV_NEED_SETUP;
uint32_t levelSinceMs = 0, resumeOkMs = 0;

// ----- timing / status -----
uint32_t lastSampleUs = 0, lastImuRetryMs = 0, lastStatusMs = 0, lastPinSearchMs = 0;
bool pinSearchDone = false;
float sampleMsAvg = 10.0f;
const char *lastMsg = "출력 꺼짐";

// ===================== Axis helpers =====================
static int axisOfServo(int servo) {          // servo: 1 or 2
  if (servo == 1) return swapAxes ? AXIS_PITCH : AXIS_ROLL;
  return swapAxes ? AXIS_ROLL : AXIS_PITCH;
}
static bool outerIsRoll() { return axisOfServo(outerServo) == AXIS_ROLL; }

// Current handle angles in the convention that matches the gimbal order.
static void handleAngles(float &r, float &p) {
  float gx, gy, gz;
  spoon::gravityFromRollPitch(rollDeg, pitchDeg, gx, gy, gz);
  spoon::tiltAngles(gx, gy, gz, outerIsRoll(), r, p);
}
static void referenceAngles(float &r, float &p) {
  spoon::tiltAngles(refGravity[0], refGravity[1], refGravity[2], outerIsRoll(), r, p);
}

// ===================== Servo output =====================
static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static uint32_t dutyFor(int us) {
  return (uint32_t)(((uint64_t)us * (1ULL << LEDC_BITS) + 10000ULL) / 20000ULL);
}

// Servo protection (see protectStep): a relaxed servo gets no pulses during auto leveling.
static bool servoRelaxed(int pin) {
  if (level != LV_ACTIVE || mode != MODE_OFF || calibrating) return false;
  return (pin == PIN_SERVO1 && protectOn[0]) || (pin == PIN_SERVO2 && protectOn[1]);
}

static void writeServo(int pin, int &store, int us) {
  if (us <= 0 || servoRelaxed(pin)) { ledcWrite(pin, 0); store = 0; return; }
  us = clampi(us, PULSE_MIN_US, PULSE_MAX_US);
  ledcWrite(pin, dutyFor(us));
  store = us;
}

static void pwmOff() {
  writeServo(PIN_SERVO1, pulse1, 0);
  writeServo(PIN_SERVO2, pulse2, 0);
  outUs[0] = outUs[1] = 0;
}

static void outputsOff() {
  mode = MODE_OFF;
  pwmOff();
}

static void stopOutput(const char *reason) {
  bool wasRunning = (mode != MODE_OFF);
  outputsOff();
  lastMsg = reason;
  if (wasRunning) { Serial.print("[STOP] "); Serial.println(reason); }
}

static void cancelCalibration(const char *reason) {
  if (!calibrating) return;
  calibrating = false;
  pwmOff();
  lastMsg = reason;
}

// ===================== MPU6050 =====================
static bool mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(mpuAddr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static bool mpuRead(uint8_t reg, uint8_t *buf, int n) {
  Wire.beginTransmission(mpuAddr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)mpuAddr, n) != n) return false;
  for (int i = 0; i < n; i++) buf[i] = (uint8_t)Wire.read();
  return true;
}

static bool i2cPresent(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

static bool tryI2cPins(int sda, int scl) {
  if (i2cSda >= 0) Wire.end();
  Wire.begin(sda, scl, I2C_HZ);
  Wire.setTimeOut(10);
  i2cSda = sda;
  i2cScl = scl;
  return i2cPresent(0x68) || i2cPresent(0x69);
}

// Find the pins the sensor is wired to (every pair of free pins, circuit pins first).
// Returns true when a device answers at 0x68 or 0x69.
static bool findI2cPins() {
  pinSearchDone = true;
  lastPinSearchMs = millis();
  for (int i = 0; i < I2C_FREE_PIN_COUNT; i++)
    for (int j = 0; j < I2C_FREE_PIN_COUNT; j++)
      if (i != j && tryI2cPins(I2C_FREE_PINS[i], I2C_FREE_PINS[j])) return true;
  tryI2cPins(I2C_FREE_PINS[0], I2C_FREE_PINS[1]);   // back to the circuit's pins
  return false;
}

static void i2cScan() {
  Serial.print("I2C devices:");
  int found = 0;
  for (uint8_t a = 1; a < 127; a++) {
    if (i2cPresent(a)) { Serial.printf(" 0x%02X", a); found++; }
  }
  Serial.println(found ? "" : " none");
}

static bool imuRead(ImuSample &m) {
  uint8_t b[14];
  if (!mpuRead(0x3B, b, 14)) return false;
  auto w = [&](int i) { return (int16_t)((b[i] << 8) | b[i + 1]); };
  m.ax = w(0) / 8192.0f * accelGain;  m.ay = w(2) / 8192.0f * accelGain;  m.az = w(4) / 8192.0f * accelGain;
  m.gx = w(8) / 65.5f;    m.gy = w(10) / 65.5f;   m.gz = w(12) / 65.5f;
  return true;
}

static bool knownImuId(uint8_t id) {
  // MPU6050 0x68, MPU6500 0x70, MPU9250 0x71, MPU9255 0x73, common clones 0x72 0x98 0x19 0x12
  const uint8_t ids[] = {0x68, 0x70, 0x71, 0x72, 0x73, 0x98, 0x19, 0x12};
  for (uint8_t k : ids) if (id == k) return true;
  return false;
}

static bool imuFail(const char *why) {
  snprintf(imuError, sizeof imuError, "%s", why);
  return false;
}

// Each step reports what failed (serial monitor and /test page), so wiring problems are easy to find.
static bool imuInit() {
  bool here = i2cSda >= 0 && (i2cPresent(0x68) || i2cPresent(0x69));
  // A full pin search takes about 0.5 s, so repeat it only every 10 s.
  if (!here && (!pinSearchDone || (uint32_t)(millis() - lastPinSearchMs) >= 10000)) here = findI2cPins();
  if (!here) return imuFail("I2C 응답 없음 (모든 핀 조합 확인): 센서 SDA·SCL 선과 보드 납땜, 센서 LED 확인");
  mpuAddr = i2cPresent(0x68) ? 0x68 : 0x69;
  uint8_t id = 0;
  if (!mpuRead(0x75, &id, 1)) return imuFail("WHO_AM_I 읽기 실패: 선 접촉 확인");
  whoAmI = id;
  mpuWrite(0x6B, 0x80);                        // device reset (some chips do not acknowledge this write)
  delay(100);
  bool woke = false;
  for (int i = 0; i < 3 && !woke; i++) { woke = mpuWrite(0x6B, 0x01); if (!woke) delay(10); }  // wake, PLL
  if (!woke) return imuFail("센서 깨우기 실패: 선 접촉·전원 확인");
  delay(10);
  const uint8_t cfg[4][2] = {{0x19, 9},       // 1 kHz / (1+9) = 100 Hz
                             {0x1A, 4},       // DLPF: accel ~21 Hz, gyro ~20 Hz
                             {0x1B, 0x08},    // gyro  +-500 dps (65.5 LSB/dps)
                             {0x1C, 0x08}};   // accel +-4 g   (8192 LSB/g)
  for (int i = 0; i < 4; i++) {
    uint8_t back = 0xFF;
    if (!mpuWrite(cfg[i][0], cfg[i][1]) || !mpuRead(cfg[i][0], &back, 1) || back != cfg[i][1]) {
      char why[160];
      snprintf(why, sizeof why, "설정 확인 실패 (레지스터 0x%02X): 선 접촉 또는 센서 종류 확인", cfg[i][0]);
      return imuFail(why);
    }
  }
  delay(30);
  ImuSample m;
  if (!imuRead(m)) return imuFail("측정값 읽기 실패: 선 접촉 확인");
  float a = sqrtf(m.ax * m.ax + m.ay * m.ay + m.az * m.az);
  if (a < 0.5f || a > 1.5f) {
    char why[160];
    snprintf(why, sizeof why, "가속도 %.2fg (정상 약 1g): 센서 종류·전원 확인", a);
    return imuFail(why);
  }
  imuError[0] = '\0';
  return true;
}

static void logImu(const char *when) {
  Serial.printf("[IMU] %s: %s, SDA GPIO%d SCL GPIO%d, address 0x%02X, WHO_AM_I 0x%02X%s%s\n", when, imuOk ? "OK" : "NOT READY",
                i2cSda, i2cScl, mpuAddr, whoAmI,
                (whoAmI && !knownImuId(whoAmI)) ? " (not a usual MPU6050 ID - check the chip)" : "",
                imuOk ? "" : (String(" -> ") + imuError).c_str());
}

// ===================== Settings storage =====================
static float loadSetting(const char *key, float def, float lo, float hi) {
  float v = prefs.getFloat(key, def);
  if (!isfinite(v) || v < lo || v > hi) v = def;
  return roundf(v * 10.0f) / 10.0f;
}

static void loadAll() {
  threshold = savedThreshold = loadSetting("threshold", THRESHOLD_DEFAULT, THRESHOLD_MIN, THRESHOLD_MAX);
  scale = savedScale = loadSetting("scale", SCALE_DEFAULT, SCALE_MIN, SCALE_MAX);
  autoLevel = prefs.getBool("auto", true);
  bool mech = prefs.getBool("mech", false);
  int sw = prefs.getInt("swap", 0), s1 = prefs.getInt("sign1", 1), s2 = prefs.getInt("sign2", 1), ou = prefs.getInt("outer", 1);
  if (mech && (sw == 0 || sw == 1) && (s1 == 1 || s1 == -1) && (s2 == 1 || s2 == -1) && (ou == 1 || ou == 2)) {
    swapAxes = sw == 1; sign1 = s1; sign2 = s2; outerServo = ou; mechanicsSet = true;
  }
  if (prefs.getBool("cal", false)) {
    float g[3] = {prefs.getFloat("refx", 0), prefs.getFloat("refy", 0), prefs.getFloat("refz", 1)};
    float n = sqrtf(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
    if (isfinite(n) && n > 0.5f && n < 1.5f) {
      for (int i = 0; i < 3; i++) refGravity[i] = g[i] / n;
      gyroBias[0] = prefs.getFloat("bx", 0); gyroBias[1] = prefs.getFloat("by", 0); gyroBias[2] = prefs.getFloat("bz", 0);
      float ag = prefs.getFloat("ag", 1.0f);
      accelGain = (isfinite(ag) && ag > 0.6f && ag < 1.6f) ? ag : 1.0f;
      calibrated = true;
    }
  }
  setupSaved = mechanicsSet && calibrated;
}

// ===================== Calibration =====================
static void startCalibration() {
  calibrating = true;
  calibrated = false;
  calCount = 0;
  for (int i = 0; i < 6; i++) calSum[i] = 0;
  for (int i = 0; i < 3; i++) calSq[i] = 0;
  // Servos at center so the spoon sits in its mechanical middle while the user levels it.
  writeServo(PIN_SERVO1, pulse1, PULSE_CENTER_US);
  writeServo(PIN_SERVO2, pulse2, PULSE_CENTER_US);
  lastMsg = "영점 설정 중";
}

static void finishCalibration() {
  calibrating = false;
  pwmOff();
  const double n = calCount;
  float mean[6];
  for (int i = 0; i < 6; i++) mean[i] = (float)(calSum[i] / n);
  float maxStd = 0;
  for (int i = 0; i < 3; i++) {
    double var = calSq[i] / n - (double)mean[3 + i] * mean[3 + i];
    float sd = var > 0 ? (float)sqrt(var) : 0;
    if (sd > maxStd) maxStd = sd;
  }
  float amag = sqrtf(mean[0] * mean[0] + mean[1] * mean[1] + mean[2] * mean[2]);
  float r, p;
  spoon::tiltAngles(mean[0], mean[1], mean[2], true, r, p);

  if (maxStd > CAL_GYRO_STD_LIMIT_DPS) {
    snprintf(calMsg, sizeof calMsg, "영점 실패: 움직임이 감지되었습니다 (흔들림 %.1f°/s). 2초간 정지 후 다시 시도하세요.", maxStd);
  } else if (amag < 0.7f || amag > 1.3f) {
    snprintf(calMsg, sizeof calMsg, "영점 실패: 가속도 %.2fg (정상 약 1g). 센서 고정·전원을 확인하세요.", amag);
  } else if (fabsf(r) > CAL_TILT_LIMIT_DEG || fabsf(p) > CAL_TILT_LIMIT_DEG) {
    snprintf(calMsg, sizeof calMsg, "영점 실패: 손잡이 기울기 45° 초과 (Roll %.0f°, Pitch %.0f°). 센서를 평평하게 붙이세요.", r, p);
  } else {
    gyroBias[0] = mean[3]; gyroBias[1] = mean[4]; gyroBias[2] = mean[5];
    for (int i = 0; i < 3; i++) refGravity[i] = mean[i] / amag;
    accelGain /= amag;                         // this sensor now reads 1 g at rest
    rollDeg = r; pitchDeg = p;
    estimatorReady = true;
    calibrated = true;
    snprintf(calMsg, sizeof calMsg, "영점 설정 완료 (가속도 %.2fg → 1g 보정) · 저장하면 자동 보정에 사용됩니다", amag);
  }
  lastMsg = calMsg;
  Serial.printf("[CAL] %s | roll %.1f pitch %.1f, gyro std %.2f dps, accel %.2f g\n", calMsg, r, p, maxStd, amag);
}

// ===================== Sensor update =====================
static void updateMotion(const ImuSample &m, float dt) {
  float gx = m.gx - gyroBias[0], gy = m.gy - gyroBias[1], gz = m.gz - gyroBias[2];
  float mag = sqrtf(gx * gx + gy * gy + gz * gz);
  motionDps += (mag - motionDps) * fminf(1.0f, dt / 0.2f);
  bool still = motionDps < STILL_DPS && fabsf(accelMag - 1.0f) < 0.03f;
  uint32_t dms = (uint32_t)(dt * 1000.0f);
  stillMs = still ? stillMs + dms : 0;
  busyMs = motionDps > IN_USE_DPS ? busyMs + dms : 0;
  if (busyMs >= IN_USE_ON_MS) inUse = true;
  if (stillMs >= IN_USE_OFF_STILL_MS) inUse = false;
  // Slowly track gyro drift while the spoon lies still (not during calibration).
  if (stillMs > 2000 && !calibrating) {
    gyroBias[0] += 0.002f * (m.gx - gyroBias[0]);
    gyroBias[1] += 0.002f * (m.gy - gyroBias[1]);
    gyroBias[2] += 0.002f * (m.gz - gyroBias[2]);
  }
}

static void sampleImu(float dt) {
  ImuSample m;
  if (!imuRead(m)) {
    imuOk = false;
    estimatorReady = false;
    bool wasCalibrating = calibrating;
    cancelCalibration("센서 읽기 실패: 영점 설정 취소");
    if (mode != MODE_OFF) stopOutput("센서 읽기 실패로 정지");
    else if (!wasCalibrating) lastMsg = "센서 읽기 실패";
    tremor.reset();
    return;
  }
  accelMag = sqrtf(m.ax * m.ax + m.ay * m.ay + m.az * m.az);
  tremor.add(m.ax, m.ay, m.az);
  updateMotion(m, dt);
  if (calibrating) {
    const float v[6] = {m.ax, m.ay, m.az, m.gx, m.gy, m.gz};
    for (int i = 0; i < 6; i++) calSum[i] += v[i];
    for (int i = 0; i < 3; i++) calSq[i] += (double)v[3 + i] * v[3 + i];
    if (++calCount >= CAL_SAMPLES) { finishCalibration(); return; }
  }
  float ar, ap;
  spoon::tiltAngles(m.ax, m.ay, m.az, true, ar, ap);
  if (!estimatorReady || dt > 0.1f) {
    rollDeg = ar; pitchDeg = ap; estimatorReady = true;
    return;
  }
  // Gyro: Euler-angle rates (correct also when the handle is pitched and turned sideways).
  float p = m.gx - gyroBias[0], q = m.gy - gyroBias[1], r = m.gz - gyroBias[2];
  float sr = sinf(rollDeg * kDeg2Rad), cr = cosf(rollDeg * kDeg2Rad);
  float tp = tanf(fminf(fmaxf(pitchDeg, -80.0f), 80.0f) * kDeg2Rad);
  float rollRate = p + (q * sr + r * cr) * tp;
  float pitchRate = q * cr - r * sr;
  // Trust the accelerometer less while the hand accelerates (|a| far from 1 g).
  float a = (accelMag > 0.85f && accelMag < 1.15f) ? COMP_ALPHA : 1.0f;
  rollDeg = a * (rollDeg + rollRate * dt) + (1 - a) * ar;
  pitchDeg = a * (pitchDeg + pitchRate * dt) + (1 - a) * ap;
}

// ===================== Leveling (shared by auto mode and the /test 20 s test) =====================
static void handleDelta(float delta[2], float &absMax) {
  float hr, hp, rr, rp;
  handleAngles(hr, hp);
  referenceAngles(rr, rp);
  delta[0] = hr - rr;
  delta[1] = hp - rp;
  absMax = fmaxf(fabsf(hr), fabsf(hp));
}

static int controlStep(float dt) {
  float delta[2], absMax;
  handleDelta(delta, absMax);
  if (absMax > ABS_TILT_LIMIT_DEG) return CTL_TILT;
  if (fabsf(delta[0]) > DELTA_LIMIT_DEG || fabsf(delta[1]) > DELTA_LIMIT_DEG) return CTL_DELTA;
  float degPerUs = scale / 100.0f;
  // Degree limits -> pulse limits for this servo scale, never beyond the pulse range.
  int pulseRoom = (PULSE_CENTER_US - PULSE_MIN_US < PULSE_MAX_US - PULSE_CENTER_US) ? PULSE_CENTER_US - PULSE_MIN_US : PULSE_MAX_US - PULSE_CENTER_US;
  float limitUs = fminf(MAX_CORRECTION_DEG / degPerUs, (float)pulseRoom);
  float slewUs = MAX_SPEED_DEG_S / degPerUs;
  float limit1Us = fminf(limitUs, SERVO1_MAX_CORRECTION_DEG / degPerUs);   // left-right servo
  for (int s = 1; s <= 2; s++) {
    int sign = (s == 1) ? sign1 : sign2;
    float wanted = sign * spoon::compensationUs(delta[axisOfServo(s)], threshold, degPerUs, (s == 1) ? limit1Us : limitUs);
    spoon::slewTo(outUs[s - 1], wanted, dt, slewUs);
  }
  writeServo(PIN_SERVO1, pulse1, PULSE_CENTER_US + (int)lroundf(outUs[0]));
  writeServo(PIN_SERVO2, pulse2, PULSE_CENTER_US + (int)lroundf(outUs[1]));
  return CTL_OK;
}

// ===================== Eating angle (added on top of the leveling, which is unchanged) =====================
static void loadEat() {
  eatOn = prefs.getBool("eon", true);
  int ax = prefs.getInt("eax", -1), dir = prefs.getInt("edir", 0);
  float ang = prefs.getFloat("eang", 0);
  if ((ax == 0 || ax == 1) && (dir == 1 || dir == -1) && isfinite(ang) && ang >= EAT_ANGLE_MIN_DEG && ang <= EAT_ANGLE_MAX_DEG) {
    eatAxis = ax; eatDir = dir; eatAngleDeg = ang;
  }
}

static bool eatReady() { return eatOn && eatAxis >= 0 && calibrated; }

// Handle tilt toward the recorded eating direction (deg, + = toward eating).
static float eatTilt() {
  if (eatAxis < 0 || !calibrated) return 0;
  float delta[2], absMax;
  handleDelta(delta, absMax);
  return eatDir * delta[eatAxis];
}

// Called right after controlStep() in auto leveling. controlStep() is not changed and keeps
// computing the full correction (outUs). This only rewrites the pulse of the servo that turns the
// spoon in the eating direction: from the full correction toward center while eating.
static void eatStep(float dt) {
  uint32_t now = millis();
  if (!eatReady() || (uint32_t)(now - eatLastMs) > 100) { eatBlend = 0; eatActive = false; }   // fresh start
  eatLastMs = now;
  if (!eatReady()) return;
  float tilt = eatTilt();
  float start = eatAngleDeg - EAT_MARGIN_DEG;
  if (!eatActive && tilt >= start) eatActive = true;
  else if (eatActive && tilt < start - EAT_HYST_DEG) eatActive = false;
  float step = dt / (eatActive ? EAT_FADE_IN_S : EAT_FADE_OUT_S);
  eatBlend = spoon::clampf(eatBlend + (eatActive ? step : -step), 0.0f, 1.0f);
  if (eatBlend <= 0) return;                   // normal leveling: pulses from controlStep() stay
  for (int s = 1; s <= 2; s++) {
    if (axisOfServo(s) != eatAxis) continue;
    int us = PULSE_CENTER_US + (int)lroundf((1.0f - eatBlend) * outUs[s - 1]);
    if (s == 1) writeServo(PIN_SERVO1, pulse1, us);
    else writeServo(PIN_SERVO2, pulse2, us);
  }
}

// ===================== Servo protection (after the leveling, which is unchanged) =====================
// Runs after controlStep() and eatStep(). Looks at the pulse each servo actually got.
// controlStep() keeps computing outUs while a servo is relaxed; writeServo() just sends no pulses.
// A servo held more than PROTECT_DEG from center for PROTECT_HOLD_MS gets no pulses (relaxes) until
// the correction the leveling wants (outUs) is back below PROTECT_RESUME_DEG.
static void protectStep(float dt) {
  uint32_t now = millis();
  if ((uint32_t)(now - protectLastMs) > 100) {   // fresh start after a pause
    protectOn[0] = protectOn[1] = false;
    protectHoldMs[0] = protectHoldMs[1] = 0;
  }
  protectLastMs = now;
  float degPerUs = scale / 100.0f;
  for (int s = 1; s <= 2; s++) {
    int i = s - 1;
    if (!protectOn[i]) {
      int pulse = (s == 1) ? pulse1 : pulse2;
      float servoDeg = pulse > 0 ? fabsf((float)(pulse - PULSE_CENTER_US)) * degPerUs : 0.0f;
      protectHoldMs[i] = servoDeg > PROTECT_DEG ? protectHoldMs[i] + (uint32_t)(dt * 1000.0f) : 0;
      if (protectHoldMs[i] >= PROTECT_HOLD_MS) {
        protectOn[i] = true;
        Serial.printf("[PROTECT] servo %d held over %.0f deg for %lu s -> relaxed\n", s, PROTECT_DEG, (unsigned long)(PROTECT_HOLD_MS / 1000));
      }
    } else if (fabsf(outUs[i]) * degPerUs < PROTECT_RESUME_DEG) {
      protectOn[i] = false;
      protectHoldMs[i] = 0;
      Serial.printf("[PROTECT] servo %d back to normal\n", s);
    }
    if (protectOn[i]) {                         // stop now; writeServo() keeps it off while relaxed
      if (s == 1) writeServo(PIN_SERVO1, pulse1, 0);
      else writeServo(PIN_SERVO2, pulse2, 0);
    }
  }
}

static bool testSessionActive(uint32_t nowMs) {
  return mode != MODE_OFF || calibrating || (testPingSeen && (uint32_t)(nowMs - lastTestPingMs) < TEST_PAGE_HOLD_MS);
}

static void setLevel(int lv, uint32_t nowMs) {
  if (lv == level) return;
  bool mayTouchOutputs = (mode == MODE_OFF && !calibrating);
  if (level == LV_ACTIVE && mayTouchOutputs) pwmOff();
  if (lv == LV_ACTIVE) outUs[0] = outUs[1] = 0;
  level = lv;
  levelSinceMs = nowMs;
  resumeOkMs = 0;
  Serial.printf("[AUTO] %s\n", LEVEL_TEXT[lv]);
}

static void updateAutoLevel(uint32_t nowMs, float dt, bool stalled) {
  if (!autoLevel) return setLevel(LV_DISABLED, nowMs);
  if (!mechanicsSet || !calibrated) return setLevel(LV_NEED_SETUP, nowMs);
  if (!imuOk || !estimatorReady) return setLevel(LV_NO_IMU, nowMs);
  if (testSessionActive(nowMs)) return setLevel(LV_TEST, nowMs);
  if (level != LV_BOOT && level != LV_ACTIVE && level != LV_REST && level != LV_SUSPEND) setLevel(LV_BOOT, nowMs);

  switch (level) {
    case LV_BOOT:
      if ((uint32_t)(nowMs - levelSinceMs) >= AUTO_BOOT_MS) setLevel(LV_ACTIVE, nowMs);
      break;
    case LV_ACTIVE: {
      if (stillMs >= REST_AFTER_MS) { setLevel(LV_REST, nowMs); break; }
      if (stalled) break;                       // hold the last command for this period
      int r = controlStep(dt);
      if (r != CTL_OK) setLevel(LV_SUSPEND, nowMs);
      else {
        eatStep(dt);                            // eating angle (does nothing until an angle is recorded)
        protectStep(dt);                        // relax a servo held at a large angle for too long
      }
      break;
    }
    case LV_REST:
      if (motionDps > WAKE_DPS || fabsf(accelMag - 1.0f) > 0.05f) setLevel(LV_ACTIVE, nowMs);
      break;
    case LV_SUSPEND: {
      float delta[2], absMax;
      handleDelta(delta, absMax);
      bool ok = absMax < ABS_TILT_LIMIT_DEG - 5 && fabsf(delta[0]) < RESUME_DELTA_DEG && fabsf(delta[1]) < RESUME_DELTA_DEG;
      if (!ok) resumeOkMs = 0;
      else if ((resumeOkMs += (uint32_t)(dt * 1000.0f)) >= 500) setLevel(LV_ACTIVE, nowMs);
      break;
    }
  }
}

// ===================== /test output modes =====================
static void updateTestOutputs(uint32_t nowMs, float dt, bool stalled) {
  uint32_t el = nowMs - modeStartMs;
  switch (mode) {
    case MODE_TEST1:
    case MODE_TEST2: {
      if (el >= SERVO_TEST_MS) { stopOutput("서보 시험 완료 · 출력 꺼짐"); break; }
      int p = (el >= 1000 && el < 3000) ? PULSE_CENTER_US + TEST_OFFSET_US : PULSE_CENTER_US;
      if (mode == MODE_TEST1) writeServo(PIN_SERVO1, pulse1, p);
      else writeServo(PIN_SERVO2, pulse2, p);
      break;
    }
    case MODE_CENTER:
      if (el >= SESSION_MS) { stopOutput("20초 경과로 자동 정지"); break; }
      writeServo(PIN_SERVO1, pulse1, PULSE_CENTER_US);
      writeServo(PIN_SERVO2, pulse2, PULSE_CENTER_US);
      break;
    case MODE_CONTROL: {
      if (el >= SESSION_MS) { stopOutput("20초 경과로 자동 정지"); break; }
      if (stalled) { stopOutput("제어 주기 지연(80ms 초과)으로 정지"); break; }
      if (!imuOk || !estimatorReady) { stopOutput("센서 오류로 정지"); break; }
      int r = controlStep(dt);
      if (r == CTL_TILT) stopOutput("손잡이 기울기 85° 초과로 정지");
      else if (r == CTL_DELTA) stopOutput("영점 대비 손잡이 변화 80° 초과로 정지");
      break;
    }
    default:
      break;
  }
}

// ===================== HTTP API =====================
static float finiteOr0(float v) { return isfinite(v) ? v : 0.0f; }

static void sendState() {
  const int code = 200;
  char status[180];
  uint32_t el = millis() - modeStartMs;
  uint32_t total = (mode == MODE_TEST1 || mode == MODE_TEST2) ? SERVO_TEST_MS : SESSION_MS;
  uint32_t remaining = (mode == MODE_OFF || el >= total) ? 0 : total - el;
  switch (mode) {
    case MODE_TEST1: snprintf(status, sizeof status, "서보 1 시험 중"); break;
    case MODE_TEST2: snprintf(status, sizeof status, "서보 2 시험 중"); break;
    case MODE_CENTER: snprintf(status, sizeof status, "두 서보 중앙 유지 중 · 남은 %lu초", (unsigned long)((remaining + 999) / 1000)); break;
    case MODE_CONTROL: snprintf(status, sizeof status, "보정 시험 중 · 남은 %lu초", (unsigned long)((remaining + 999) / 1000)); break;
    default:
      if (calibrating) snprintf(status, sizeof status, "영점 설정 중 · 서보 중앙 · 움직이지 마세요");
      else snprintf(status, sizeof status, "%s", lastMsg);
  }
  float hr, hp, rr = 0, rp = 0;
  handleAngles(hr, hp);
  if (calibrated) referenceAngles(rr, rp);
  float eTilt = eatTilt();
  bool eatingNow = eatReady() && eatBlend > 0 && level == LV_ACTIVE;
  char json[1500];
  snprintf(json, sizeof json,
           "{\"fw\":\"%s\",\"imu\":%s,\"imuError\":\"%s\",\"whoami\":%u,\"status\":\"%s\",\"mode\":%d,\"remainingMs\":%lu,"
           "\"roll\":%.2f,\"pitch\":%.2f,\"refRoll\":%.2f,\"refPitch\":%.2f,\"dRoll\":%.2f,\"dPitch\":%.2f,"
           "\"calibrated\":%s,\"calibrating\":%s,\"threshold\":%.1f,\"savedThreshold\":%.1f,"
           "\"scale\":%.1f,\"savedScale\":%.1f,\"sampleMs\":%.1f,\"p1\":%d,\"p2\":%d,"
           "\"swap\":%d,\"sign1\":%d,\"sign2\":%d,\"outer\":%d,\"mechanicsSet\":%s,"
           "\"autoLevel\":%s,\"setupSaved\":%s,\"level\":%d,\"levelText\":\"%s\","
           "\"inUse\":%s,\"motion\":%.1f,\"tremorHz\":%.2f,\"tremorG\":%.3f,"
           "\"eatOn\":%s,\"eatSet\":%s,\"eatAngle\":%.0f,\"eatStart\":%.0f,\"eatTilt\":%.1f,\"eating\":%s,"
           "\"battery\":%d,\"batteryMeasured\":false}",
           FW_VERSION, imuOk ? "true" : "false", imuError, whoAmI, status, mode, (unsigned long)remaining,
           finiteOr0(hr), finiteOr0(hp), rr, rp,
           calibrated ? finiteOr0(hr - rr) : 0.0f, calibrated ? finiteOr0(hp - rp) : 0.0f,
           calibrated ? "true" : "false", calibrating ? "true" : "false", threshold, savedThreshold,
           scale, savedScale, finiteOr0(sampleMsAvg), pulse1, pulse2,
           swapAxes ? 1 : 0, sign1, sign2, outerServo, mechanicsSet ? "true" : "false",
           autoLevel ? "true" : "false", setupSaved ? "true" : "false", level, LEVEL_TEXT[level],
           inUse ? "true" : "false", finiteOr0(motionDps), finiteOr0(tremor.hz()), finiteOr0(tremor.g()),
           eatOn ? "true" : "false", eatAxis >= 0 ? "true" : "false", eatAngleDeg, eatAngleDeg - EAT_MARGIN_DEG, finiteOr0(eTilt),
           eatingNow ? "true" : "false",
           BATTERY_PLACEHOLDER_PCT);
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json", json);
}

static void sendError(int code, const char *msg) {
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "text/plain; charset=utf-8", msg);
}

static bool parseFloatArg(const char *name, float &out) {
  if (!server.hasArg(name)) return false;
  String s = server.arg(name);
  const char *c = s.c_str();
  char *end = nullptr;
  float v = strtof(c, &end);
  if (end == c || *end != '\0' || !isfinite(v)) return false;
  out = v;
  return true;
}

static bool parseIntArg(const char *name, int &out) {
  if (!server.hasArg(name)) return false;
  String s = server.arg(name);
  const char *c = s.c_str();
  char *end = nullptr;
  long v = strtol(c, &end, 10);
  if (end == c || *end != '\0') return false;
  out = (int)v;
  return true;
}

static void handleState() { sendState(); }

// Heartbeat of the /test page. While it arrives, auto leveling pauses.
static void handlePing() {
  lastPingMs = millis();
  lastTestPingMs = lastPingMs;
  testPingSeen = true;
  sendState();
}

static void handleStop() {
  lastPingMs = millis();
  stopOutput("사용자 중지 요청 · 출력 꺼짐");
  cancelCalibration("사용자 중지 요청 · 영점 설정 취소");
  sendState();
}

// threshold / scale / autoLevel. Applied immediately. persist=1 also stores threshold/scale.
// autoLevel is always stored (device preference).
static void handleSettings() {
  bool hasT = server.hasArg("threshold"), hasS = server.hasArg("scale"), hasA = server.hasArg("autoLevel");
  if (!hasT && !hasS && !hasA) return sendError(400, "threshold, scale 또는 autoLevel 값이 필요합니다.");
  float t = threshold, s = scale;
  int a = autoLevel ? 1 : 0;
  if (hasT && (!parseFloatArg("threshold", t) || t < THRESHOLD_MIN - 1e-4f || t > THRESHOLD_MAX + 1e-4f)) {
    return sendError(400, "반응 임계값은 0.2~3.0° 범위입니다.");
  }
  if (hasS && (!parseFloatArg("scale", s) || s < SCALE_MIN - 1e-4f || s > SCALE_MAX + 1e-4f)) {
    return sendError(400, "서보 각도 계수는 4.0~20.0°/100μs 범위입니다.");
  }
  if (hasA && (!parseIntArg("autoLevel", a) || (a != 0 && a != 1))) return sendError(400, "autoLevel은 0 또는 1입니다.");
  threshold = roundf(t * 10.0f) / 10.0f;
  scale = roundf(s * 10.0f) / 10.0f;
  if (hasA && (a == 1) != autoLevel) {
    autoLevel = (a == 1);
    prefs.putBool("auto", autoLevel);
    if (!autoLevel) setLevel(LV_DISABLED, millis());   // stop pulses right away
  }
  if (server.arg("persist") == "1") {
    if (hasT && threshold != savedThreshold) { prefs.putFloat("threshold", threshold); savedThreshold = threshold; }
    if (hasS && scale != savedScale) { prefs.putFloat("scale", scale); savedScale = scale; }
  }
  sendState();
}

// Saves everything set on /test: threshold, scale, axis/sign, reference + gyro bias.
static void handleSave() {
  if (mode != MODE_OFF || calibrating) return sendError(409, "출력을 멈춘 상태에서 저장하세요.");
  prefs.putFloat("threshold", threshold);
  prefs.putFloat("scale", scale);
  savedThreshold = threshold;
  savedScale = scale;
  if (mechanicsSet) {
    prefs.putInt("swap", swapAxes ? 1 : 0); prefs.putInt("sign1", sign1); prefs.putInt("sign2", sign2);
    prefs.putInt("outer", outerServo); prefs.putBool("mech", true);
  }
  if (calibrated) {
    prefs.putFloat("refx", refGravity[0]); prefs.putFloat("refy", refGravity[1]); prefs.putFloat("refz", refGravity[2]);
    prefs.putFloat("bx", gyroBias[0]); prefs.putFloat("by", gyroBias[1]); prefs.putFloat("bz", gyroBias[2]);
    prefs.putFloat("ag", accelGain);
    prefs.putBool("cal", true);
  }
  setupSaved = mechanicsSet && calibrated;
  lastMsg = setupSaved ? "저장 완료 · 전원을 켜면 자동으로 수평 보정이 작동합니다"
                       : "임계값·계수만 저장됨 · 자동 보정에는 축·방향 적용과 영점이 필요합니다";
  sendState();
}

// Eating angle: action=learn (tip the spoon the way you eat, then record), on, off, forget. Stored right away.
static void handleEat() {
  String a = server.arg("action");
  if (a == "learn") {
    if (!imuOk || !estimatorReady) return sendError(409, "센서가 연결되지 않았습니다.");
    if (!calibrated) return sendError(409, "영점 설정을 먼저 하세요.");
    float delta[2], absMax;
    handleDelta(delta, absMax);
    int ax = fabsf(delta[0]) >= fabsf(delta[1]) ? AXIS_ROLL : AXIS_PITCH;
    float d = delta[ax], mag = fabsf(d);
    if (mag < EAT_ANGLE_MIN_DEG - 0.5f || mag > EAT_ANGLE_MAX_DEG + 0.5f) {
      char e[180];
      snprintf(e, sizeof e, "지금 손잡이가 %.0f° 숙여져 있습니다. 밥을 뜰 때처럼 %.0f~%.0f° 사이로 숙인 채로 기록하세요.",
               mag, EAT_ANGLE_MIN_DEG, EAT_ANGLE_MAX_DEG);
      return sendError(409, e);
    }
    eatAxis = ax;
    eatDir = d > 0 ? 1 : -1;
    eatAngleDeg = roundf(spoon::clampf(mag, EAT_ANGLE_MIN_DEG, EAT_ANGLE_MAX_DEG));
    eatOn = true;
    prefs.putInt("eax", eatAxis); prefs.putInt("edir", eatDir); prefs.putFloat("eang", eatAngleDeg); prefs.putBool("eon", true);
    snprintf(eatMsg, sizeof eatMsg, "식사 각도 기록: %s %+.0f° · %.0f° 넘게 숙이면 그 방향 보정을 잠시 멈춥니다",
             ax == AXIS_ROLL ? "Roll" : "Pitch", d, eatAngleDeg - EAT_MARGIN_DEG);
  } else if (a == "on" || a == "off") {
    eatOn = (a == "on");
    prefs.putBool("eon", eatOn);
    snprintf(eatMsg, sizeof eatMsg, "식사 각도 %s", eatOn ? "켜짐" : "꺼짐");
  } else if (a == "forget") {
    eatAxis = -1; eatDir = 0; eatAngleDeg = 0;
    prefs.putInt("eax", -1); prefs.putInt("edir", 0); prefs.putFloat("eang", 0);
    snprintf(eatMsg, sizeof eatMsg, "식사 각도 기록을 지웠습니다");
  } else {
    return sendError(400, "action은 learn, on, off, forget 중 하나입니다.");
  }
  lastMsg = eatMsg;
  Serial.printf("[EAT] %s\n", eatMsg);
  sendState();
}

static void handleMechanics() {
  int sw, s1, s2, ou;
  if (!parseIntArg("swap", sw) || !parseIntArg("sign1", s1) || !parseIntArg("sign2", s2) || !parseIntArg("outer", ou) ||
      (sw != 0 && sw != 1) || (s1 != 1 && s1 != -1) || (s2 != 1 && s2 != -1) || (ou != 1 && ou != 2)) {
    return sendError(400, "축·방향 값이 올바르지 않습니다 (swap=0/1, sign=1/-1, outer=1/2).");
  }
  if (mode != MODE_OFF) stopOutput("축·방향 변경으로 출력 정지");
  swapAxes = (sw == 1);
  sign1 = s1;
  sign2 = s2;
  outerServo = ou;
  mechanicsSet = true;
  lastMsg = "축·방향 적용됨 (저장 전)";
  sendState();
}

static void handleCalibrate() {
  if (!imuOk) return sendError(409, "센서가 연결되지 않아 영점을 설정할 수 없습니다. 배선을 확인하세요.");
  if (calibrating) return sendError(409, "이미 영점 설정 중입니다.");
  stopOutput("영점 설정을 위해 출력 정지");
  lastPingMs = millis();
  startCalibration();
  sendState();
}

static void handleMode() {
  int m;
  if (!parseIntArg("mode", m) || m < 0 || m > 4) return sendError(400, "mode는 0~4입니다.");
  if (calibrating) return sendError(409, "영점 설정이 끝난 뒤 시도하세요.");
  if (m == MODE_OFF) { stopOutput("출력 꺼짐"); return sendState(); }
  if (m == MODE_CONTROL) {
    if (server.arg("confirmed") != "1") return sendError(409, "센서 위치와 축·방향 확인이 필요합니다.");
    if (!imuOk) return sendError(409, "센서가 연결되지 않았습니다.");
    if (!mechanicsSet) return sendError(409, "축·방향 적용을 먼저 하세요.");
    if (!calibrated) return sendError(409, "영점 설정을 먼저 하세요.");
    float delta[2], absMax;
    handleDelta(delta, absMax);
    if (fabsf(delta[0]) > START_DELTA_LIMIT_DEG || fabsf(delta[1]) > START_DELTA_LIMIT_DEG) {
      return sendError(409, "손잡이가 영점 자세에서 10° 이상 벗어나 있습니다. 영점 자세 가까이에서 시작하세요.");
    }
  }
  if (level == LV_ACTIVE) setLevel(LV_TEST, millis());
  outputsOff();
  mode = m;
  modeStartMs = millis();
  lastPingMs = modeStartMs;
  Serial.printf("[MODE] %d\n", m);
  sendState();
}

// ----- static web files (team app at /, setup page at /test/) -----
static const WebFile *findFile(const char *path) {
  for (int i = 0; i < WEB_FILE_COUNT; i++)
    if (strcmp(WEB_FILES[i].path, path) == 0) return &WEB_FILES[i];
  return nullptr;
}

static bool serveFile(String path) {
  if (path == "/test") {
    server.sendHeader("Location", "/test/", true);
    server.send(302, "text/plain", "");
    return true;
  }
  if (path.endsWith("/")) path += "index.html";
  const WebFile *f = findFile(path.c_str());
  if (!f) return false;
  bool page = strstr(f->mime, "html") || strstr(f->mime, "javascript") || strstr(f->mime, "css");
  server.sendHeader("Cache-Control", page ? "no-cache" : "max-age=86400");
  if (f->gz) server.sendHeader("Content-Encoding", "gzip");
  server.send_P(200, f->mime, (PGM_P)f->data, f->len);
  return true;
}

static void handleNotFound() {
  String uri = server.uri();
  if (uri.startsWith("/api/")) return sendError(404, "Unknown device API.");
#if USE_CAPTIVE_PORTAL
  // OS connectivity checks (other host names) are redirected to the app.
  String host = server.hostHeader();
  if (host != AP_IP_STR && host != String(AP_IP_STR) + ":80") {
    server.sendHeader("Location", String("http://") + AP_IP_STR + "/", true);
    server.send(302, "text/plain", "");
    return;
  }
#endif
  if (!serveFile(uri)) sendError(404, "Not found");
}

// One status line every 3 s on the serial monitor (115200).
static void printStatus() {
  if (imuOk) {
    float hr, hp;
    handleAngles(hr, hp);
    Serial.printf("[STATUS] IMU OK (SDA GPIO%d SCL GPIO%d%s) | handle roll %.1f pitch %.1f | accel %.2f g | calibrated %s | auto leveling: %s | servo %d %d us | tremor %.1f Hz %.3f g%s\n",
                  i2cSda, i2cScl, (i2cSda == 9 && i2cScl == 8) ? "" : ", not the circuit's 9/8 - fine", hr, hp, accelMag, calibrated ? "yes" : "no", LEVEL_TEXT[level], pulse1, pulse2, tremor.hz(), tremor.g(), inUse ? " | in use" : "");
  } else {
    Serial.printf("[STATUS] IMU NOT READY (SDA GPIO%d SCL GPIO%d): %s | ", i2cSda, i2cScl, imuError[0] ? imuError : "-");
    i2cScan();
  }
}

// ===================== Setup / loop =====================
void setup() {
  Serial.begin(115200);
  for (uint32_t t0 = millis(); !Serial && millis() - t0 < 2000;) delay(10);   // let the serial monitor reconnect

  // Output OFF before anything else.
  ledcAttach(PIN_SERVO1, LEDC_FREQ, LEDC_BITS);
  ledcAttach(PIN_SERVO2, LEDC_FREQ, LEDC_BITS);
  pwmOff();

  prefs.begin("easiereat", false);
  loadAll();
  loadEat();
  tremor.begin();

  imuOk = imuInit();
  i2cScan();
  logImu("start");

  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_SSID, AP_PASS, 1, 0, 1);   // max 1 client: avoids two controllers
  // ESP32-C3 SuperMini boards often have unstable Wi-Fi at full TX power.
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
#if USE_CAPTIVE_PORTAL
  dns.start(53, "*", apIP);
#endif

  server.on("/api/state", HTTP_GET, handleState);
  server.on("/api/ping", HTTP_POST, handlePing);
  server.on("/api/stop", HTTP_POST, handleStop);
  server.on("/api/settings", HTTP_POST, handleSettings);
  server.on("/api/save", HTTP_POST, handleSave);
  server.on("/api/mechanics", HTTP_POST, handleMechanics);
  server.on("/api/calibrate", HTTP_POST, handleCalibrate);
  server.on("/api/mode", HTTP_POST, handleMode);
  server.on("/api/eat", HTTP_POST, handleEat);
  server.onNotFound(handleNotFound);
  server.begin();

  lastSampleUs = micros();
  level = LV_NEED_SETUP;
  levelSinceMs = millis();
  lastMsg = !imuOk ? "센서 연결 실패 · 배선 확인 (2초마다 재시도)"
            : setupSaved ? "저장된 설정으로 자동 수평 보정을 시작합니다"
                         : "설정 필요 · /test 페이지에서 축·방향 적용, 영점, 저장을 해주세요";
  Serial.printf("\nEasier Eat firmware %s (sensor on handle)\nWi-Fi: %s / %s\nApp: http://%s  Setup: http://%s/test\n"
                "Saved setup: %s, auto leveling: %s\nThreshold %.1f deg, scale %.1f deg/100us\n",
                FW_VERSION, AP_SSID, AP_PASS, AP_IP_STR, AP_IP_STR,
                setupSaved ? "yes" : "no", autoLevel ? "on" : "off", threshold, scale);
  logImu("start");
}

void loop() {
  server.handleClient();
#if USE_CAPTIVE_PORTAL
  dns.processNextRequest();
#endif

  uint32_t nowMs = millis();
  if (mode != MODE_OFF && (uint32_t)(nowMs - lastPingMs) > HEARTBEAT_TIMEOUT_MS) stopOutput("웹 연결 끊김(2.5초)으로 정지");
  if (calibrating && (uint32_t)(nowMs - lastPingMs) > HEARTBEAT_TIMEOUT_MS) cancelCalibration("웹 연결 끊김으로 영점 설정 취소");
  if (!imuOk && mode == MODE_OFF && !calibrating && (uint32_t)(nowMs - lastImuRetryMs) > 2000) {
    lastImuRetryMs = nowMs;
    char before[160];
    snprintf(before, sizeof before, "%s", imuError);
    imuOk = imuInit();
    estimatorReady = false;
    if (imuOk) { lastMsg = "센서 다시 연결됨"; tremor.reset(); logImu("connected"); }
    else if (strcmp(before, imuError) != 0) logImu("retry");   // print only when the reason changes
  }

  if ((uint32_t)(nowMs - lastStatusMs) >= 3000) { lastStatusMs = nowMs; printStatus(); }

  uint32_t nowUs = micros();
  uint32_t elapsedUs = nowUs - lastSampleUs;
  if (elapsedUs < SAMPLE_US) return;
  lastSampleUs = nowUs;
  float dt = elapsedUs * 1e-6f;
  sampleMsAvg = 0.9f * sampleMsAvg + 0.1f * (dt * 1000.0f);
  bool stalled = dt > STALL_LIMIT_S;

  if (imuOk) sampleImu(dt);
  nowMs = millis();
  if (mode != MODE_OFF) updateTestOutputs(nowMs, dt, stalled);
  updateAutoLevel(nowMs, dt, stalled);
}
