// PC simulation of the ESP32 sketch: fake MPU6050 on the HANDLE, fake servos,
// a 3-D two-axis gimbal model, and hand tremor. Checks API, auto leveling, tremor,
// web file serving and safety stops. It does NOT replace a test on the real board.
// Build & run (from the repository folder, after tools/build_web_files.py):
//   g++ -std=c++17 -I tests/host_sim/stubs -I firmware/Easier_Eat_SG92R_Web tests/host_sim/test_firmware_sim.cpp -o sim && ./sim
#include "Arduino.h"
#include "Wire.h"
#include "WiFi.h"
#include "WebServer.h"
#include "Preferences.h"
#include <random>

uint64_t g_fakeUs = 0;
FakeSerial Serial;
std::map<int, uint32_t> g_ledcDuty;
FakeMpu g_mpu;
TwoWire Wire;
WiFiClass WiFi;
std::map<std::string, float> g_prefs;

#include "Easier_Eat_SG92R_Web.ino"

// ---------------- 3-D model ----------------
struct M3 { double a[3][3]; };
M3 mul(const M3 &x, const M3 &y) { M3 r{}; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) for (int k = 0; k < 3; k++) r.a[i][j] += x.a[i][k] * y.a[k][j]; return r; }
M3 tr(const M3 &x) { M3 r{}; for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r.a[i][j] = x.a[j][i]; return r; }
M3 rx(double d) { double c = cos(d / 57.29577951), s = sin(d / 57.29577951); return M3{{{1, 0, 0}, {0, c, -s}, {0, s, c}}}; }
M3 ry(double d) { double c = cos(d / 57.29577951), s = sin(d / 57.29577951); return M3{{{c, 0, s}, {0, 1, 0}, {-s, 0, c}}}; }
M3 rz(double d) { double c = cos(d / 57.29577951), s = sin(d / 57.29577951); return M3{{{c, -s, 0}, {s, c, 0}, {0, 0, 1}}}; }

struct Plant {
  double hRoll = 0, hPitch = 0, hYaw = 0;   // handle attitude (what the hand does), ZYX
  double tremHz = 0, tremDeg = 0, tremG = 0; // hand tremor: rotation amplitude and linear acceleration
  double servoOff[2] = {0, 0};
  int axis1 = 0, axis2 = 1, outer = 1, trueSign1 = -1, trueSign2 = 1;
  double degPerUs = 0.09, tau = 0.06, t = 0;
  float gyroBias[3] = {1.5f, -0.8f, 0.3f};
  float noiseDps = 0.05f;
  double trem() const { return tremDeg * sin(2 * 3.14159265 * tremHz * t); }
  M3 handle() const { return mul(rz(hYaw), mul(ry(hPitch), rx(hRoll + trem()))); }
  M3 joint(int axis, double deg) const { return axis == 0 ? rx(deg) : ry(deg); }
  M3 spoon() const {
    M3 j1 = joint(axis1, trueSign1 * degPerUs * servoOff[0]);
    M3 j2 = joint(axis2, trueSign2 * degPerUs * servoOff[1]);
    return outer == 1 ? mul(handle(), mul(j1, j2)) : mul(handle(), mul(j2, j1));
  }
  double spoonTilt() const { return acos(fmin(1.0, spoon().a[2][2])) * 57.29577951; }
  double handleTilt() const { return acos(fmin(1.0, handle().a[2][2])) * 57.29577951; }
} plant;
std::mt19937 rng(1);
bool testPagePing = false;
uint32_t lastPing = 0;
M3 prevHandle = plant.handle();

int pulseFromDuty(int pin) { return (int)lroundf(g_ledcDuty[pin] * 20000.0f / 16384.0f); }
bool pwmOn() { return g_ledcDuty[PIN_SERVO1] || g_ledcDuty[PIN_SERVO2]; }

void step(double dtS) {
  int pins[2] = {PIN_SERVO1, PIN_SERVO2};
  for (int i = 0; i < 2; i++)
    if (g_ledcDuty[pins[i]]) plant.servoOff[i] += ((pulseFromDuty(pins[i]) - 1500) - plant.servoOff[i]) * dtS / plant.tau;
  plant.t += dtS;
  M3 h = plant.handle();
  M3 rel = mul(tr(prevHandle), h);
  prevHandle = h;
  double w[3] = {(rel.a[2][1] - rel.a[1][2]) / (2 * dtS), (rel.a[0][2] - rel.a[2][0]) / (2 * dtS), (rel.a[1][0] - rel.a[0][1]) / (2 * dtS)};
  std::normal_distribution<float> n(0, plant.noiseDps);
  double lin = plant.tremG * sin(2 * 3.14159265 * plant.tremHz * plant.t);
  g_mpu.ax = (float)(h.a[2][0] + 0.6 * lin); g_mpu.ay = (float)(h.a[2][1] + 0.8 * lin); g_mpu.az = (float)h.a[2][2];
  g_mpu.gx = (float)(w[0] * 57.29577951) + plant.gyroBias[0] + n(rng);
  g_mpu.gy = (float)(w[1] * 57.29577951) + plant.gyroBias[1] + n(rng);
  g_mpu.gz = (float)(w[2] * 57.29577951) + plant.gyroBias[2] + n(rng);
  g_fakeUs += (uint64_t)(dtS * 1e6);
  if (testPagePing && millis() - lastPing >= 400) { lastPing = millis(); server.request(HTTP_POST, "/api/ping"); }
  loop();
}
void run(double seconds, std::function<void(double)> each = nullptr) {
  int n = (int)(seconds * 1000);
  for (int i = 0; i < n; i++) { if (each) each(i / 1000.0); step(0.001); }
}

// ---------------- helpers ----------------
int failures = 0;
void check(bool c, const std::string &m) { std::printf("%s %s\n", c ? "ok  " : "FAIL", m.c_str()); if (!c) failures++; }
std::string jget(const std::string &b, const std::string &k) {
  auto i = b.find("\"" + k + "\":"); if (i == std::string::npos) return "";
  i += k.size() + 3; size_t j = i;
  if (b[i] == '"') { j = b.find('"', i + 1); return b.substr(i + 1, j - i - 1); }
  while (j < b.size() && b[j] != ',' && b[j] != '}') j++;
  return b.substr(i, j - i);
}
FakeResponse post(const std::string &p, std::map<std::string, std::string> a = {}) { return server.request(HTTP_POST, p, a); }
FakeResponse get(const std::string &p, const std::string &host = "192.168.4.1") { return server.request(HTTP_GET, p, {}, host); }
FakeResponse state() { return get("/api/state"); }
float jf(const std::string &k) { return std::stof(jget(state().body, k)); }
std::string js(const std::string &k) { return jget(state().body, k); }
void hold(double r = 0, double p = 0) {
  plant.hRoll = r; plant.hPitch = p; plant.hYaw = 0; plant.tremDeg = plant.tremG = 0;
  prevHandle = plant.handle(); run(1.0);
}
void reboot() {  // fresh RAM, same flash
  mechanicsSet = calibrated = calibrating = false; mode = MODE_OFF; testPingSeen = false; pinSearchDone = false; i2cSda = i2cScl = -1; accelGain = 1.0f;
  estimatorReady = false; inUse = false; stillMs = busyMs = 0; motionDps = 0;
  gyroBias[0] = gyroBias[1] = gyroBias[2] = 0; eatOn = true; eatAxis = -1; eatDir = 0; eatAngleDeg = 0; g_ledcDuty.clear(); plant.servoOff[0] = plant.servoOff[1] = 0;
  setup();
}
const std::map<std::string, std::string> RIGHT = {{"swap", "0"}, {"sign1", "-1"}, {"sign2", "1"}, {"outer", "1"}};
char msg[220];
bool st_find(const std::string &s, const char *x) { return s.find(x) != std::string::npos; }

int main() {
  g_prefs.clear();
  setup();
  run(0.5);

  // --- boot without saved setup ---
  check(!pwmOn() && js("level") == "1" && js("levelText") == "설정 필요", "fresh board: no pulses, auto leveling waits for setup");
  check(WiFi.maxClients == 1 && js("battery") == "82" && js("fw") == "0.6.3-eat", "1 Wi-Fi client, placeholder battery 82, fw 0.6.3-eat");
  check(js("imu") == "true" && Wire.sda == 9 && Wire.scl == 8, "sensor found on the circuit's pins (SDA GPIO9, SCL GPIO8)");
  check(PIN_SERVO1 == 4 && PIN_SERVO2 == 3, "servo pins match the circuit (GPIO4, GPIO3)");

  // --- web files ---
  auto app = get("/");
  check(app.code == 200 && app.gzip && app.type.find("text/html") == 0 && app.cache == "no-cache", "GET / -> team app (gzip, no-cache)");
  check(get("/test").code == 302 && get("/test").location == "/test/", "/test redirects to /test/");
  auto testIdx = get("/test/");
  check(testIdx.code == 200 && testIdx.gzip, "GET /test/ -> setup page");
  auto font = get("/assets/fonts/Pretendard-subset.woff2");
  check(font.code == 200 && !font.gzip && font.type == "font/woff2" && font.body.size() > 50000 && font.cache == "max-age=86400",
        "font served as woff2 (" + std::to_string(font.body.size()) + " bytes)");
  check(get("/assets/icons/signal-high.svg").code == 200 && get("/device-link.js").code == 200, "icons and device-link.js served");
  check(get("/firmware/x.ino").code == 404 && get("/api/nothing").code == 404, "unknown file / API -> 404");
  auto cap = get("/generate_204", "connectivitycheck.gstatic.com");
  check(cap.code == 302 && cap.location == "http://192.168.4.1/", "captive portal redirects OS check to the app");

  // --- setup on /test (page open = pings) ---
  testPagePing = true; run(0.5);
  check(js("level") == "1", "setup page open, still 'setup needed'");
  check(post("/api/mechanics", RIGHT).code == 200, "axis/sign applied");
  hold(0, 0);
  post("/api/calibrate"); run(0.5);
  check(pulseFromDuty(PIN_SERVO1) == 1500, "calibration centers servos");
  run(2.0);
  check(js("calibrated") == "true" && js("level") == "3", "calibrated; auto paused while setup page is open (점검 중)");
  check(!pwmOn(), "no pulses while setup page is open and idle");
  check(post("/api/save").code == 200 && js("setupSaved") == "true" && g_prefs["mech"] == 1 && g_prefs["cal"] == 1, "save stores axis/sign and reference");

  // --- closing the setup page starts auto leveling (no phone needed) ---
  testPagePing = false; run(4.5);
  check(js("level") == "5" && pwmOn(), "setup page closed -> auto leveling active (작동 중)");
  double n0[3] = {plant.spoon().a[2][0], plant.spoon().a[2][1], plant.spoon().a[2][2]};
  run(3.0, [](double t) { plant.hRoll = 8 * fmin(t / 2, 1.0); plant.hPitch = -6 * fmin(t / 2, 1.0); });
  M3 s = plant.spoon();
  double moved = acos(fmin(1.0, s.a[2][0] * n0[0] + s.a[2][1] * n0[1] + s.a[2][2] * n0[2])) * 57.29577951;
  snprintf(msg, sizeof msg, "no app: slow 8/6 deg tilt -> spoon moved %.2f deg (handle %.1f)", moved, plant.handleTilt());
  check(moved < 1.5 && js("level") == "5", msg);
  run(30.0);
  check(js("level") == "5" && pwmOn(), "keeps leveling beyond 20 s without any phone");

  // --- reboot: starts by itself from saved setup ---
  reboot();
  hold(8, -6);
  run(2.0);
  snprintf(msg, sizeof msg, "after reboot: auto leveling with saved setup, spoon tilt %.2f deg", plant.spoonTilt());
  check(js("level") == "5" && js("setupSaved") == "true" && plant.spoonTilt() < 1.5, msg);

  // --- rest when put down, wake when picked up ---
  run(61.0);
  check(js("level") == "6" && !pwmOn(), "still for 60 s -> servos rest (쉬는 중)");
  run(1.0, [](double t) { plant.hRoll = 8 - 10 * fmin(t, 0.5); });   // lifted: ~10 deg/s
  check(js("level") == "5" && pwmOn(), "picked up -> leveling again");

  // --- large and fast corrections (up to about 75 deg, 180 deg/s) ---
  hold(0, 0);
  run(4.0, [](double t) { plant.hRoll = 45 * fmin(t / 2.0, 1.0); });
  snprintf(msg, sizeof msg, "handle tilted 45 deg sideways -> spoon tilt %.2f deg", plant.spoonTilt());
  check(js("level") == "5" && plant.spoonTilt() < 1.5, msg);
  run(2.0, [](double t) { plant.hRoll = 45 + 15 * fmin(t / 1.0, 1.0); });
  snprintf(msg, sizeof msg, "60 deg sideways -> left-right servo stops at its 50 deg limit (spoon tilt %.1f deg, servo1 %d us)", plant.spoonTilt(), pulse1);
  check(js("level") == "5" && fabs(plant.spoonTilt() - 10.0) < 2.0 && abs(pulse1 - 1500) <= (int)lroundf(50.0f / (scale / 100.0f)) + 1, msg);
  run(4.0, [](double t) { plant.hRoll = 60 - 60 * fmin(t / 2.0, 1.0); plant.hPitch = -50 * fmin(t / 2.0, 1.0); });
  snprintf(msg, sizeof msg, "handle tilted 50 deg forward -> spoon tilt %.2f deg", plant.spoonTilt());
  check(js("level") == "5" && plant.spoonTilt() < 1.5, msg);
  hold(0, 0);
  double peak = 0;
  run(1.5, [&](double t) { plant.hRoll = 30 * fmin(t / 0.3, 1.0); if (t > 0.05) peak = fmax(peak, plant.spoonTilt()); });
  snprintf(msg, sizeof msg, "fast 30 deg tilt in 0.3 s (100 deg/s): spoon peak %.1f deg, settles to %.2f deg", peak, plant.spoonTilt());
  check(peak < 10.0 && plant.spoonTilt() < 1.5, msg);   // brief lag mostly from the servo itself (60 ms model)
  run(2.0, [](double t) { plant.hRoll = 30 + 60 * fmin(t / 0.5, 1.0); });
  check(js("level") == "7" && !pwmOn(), "90 deg -> paused (멈춤)");
  run(2.0, [](double t) { plant.hRoll = 90 - 80 * fmin(t / 0.5, 1.0); });
  check(js("level") == "5" && pwmOn(), "back near reference -> resumes");

  // --- tremor measurement and 'in use' ---
  hold(0, 0); run(6.0);
  check(js("inUse") == "false" && jf("tremorHz") == 0, "lying still -> not in use, no tremor");
  plant.tremHz = 5.0; plant.tremDeg = 0.4; plant.tremG = 0.12;
  run(4.0);
  snprintf(msg, sizeof msg, "5 Hz hand tremor -> %.2f Hz, %.3f g, inUse %s", jf("tremorHz"), jf("tremorG"), js("inUse").c_str());
  check(fabsf(jf("tremorHz") - 5.0f) < 0.3f && jf("tremorG") > 0.05f && js("inUse") == "true", msg);
  peak = 0;
  run(2.0, [&](double) { peak = fmax(peak, plant.spoonTilt()); });
  snprintf(msg, sizeof msg, "while trembling (0.4 deg handle wobble) spoon stays within %.2f deg", peak);
  check(peak < 1.0, msg);
  plant.tremDeg = plant.tremG = 0; run(7.0);
  check(js("inUse") == "false", "put down -> not in use after 5 s still");

  // --- settings from the app ---
  check(post("/api/settings", {{"threshold", "0.3"}, {"persist", "1"}}).code == 200 && g_prefs["threshold"] == 0.3f && jf("savedThreshold") == 0.3f,
        "app sensitivity (0.3) applied and stored");
  check(post("/api/settings", {{"autoLevel", "0"}}).code == 200 && js("level") == "0", "auto leveling off -> 꺼짐");
  run(0.2);
  check(!pwmOn() && g_prefs["auto"] == 0, "off is stored and pulses stop");
  post("/api/settings", {{"autoLevel", "1"}}); run(1.5);
  check(js("level") == "5", "auto leveling on again");
  check(post("/api/settings", {{"autoLevel", "2"}}).code == 400 && post("/api/settings", {}).code == 400, "invalid settings -> 400");

  // --- /test tools still work and pause auto ---
  testPagePing = true; run(0.5);
  check(js("level") == "3" && !pwmOn(), "setup page opened again -> auto paused");
  post("/api/mode", {{"mode", "1"}});
  run(0.5); int a = pulseFromDuty(PIN_SERVO1);
  run(1.5); int b = pulseFromDuty(PIN_SERVO1);
  check(a == 1500 && b == 1560 && g_ledcDuty[PIN_SERVO2] == 0, "servo 1 test still works (1500 -> 1560 us)");
  run(2.2);
  check(js("mode") == "0" && !pwmOn(), "servo test ends, auto stays paused while page is open");
  post("/api/mode", {{"mode", "3"}});
  testPagePing = false; run(3.0);
  check(js("mode") == "0" && st_find(js("status"), "웹 연결 끊김"), "test output mode still stops without heartbeat");
  run(1.5);
  check(js("level") == "5", "page closed -> auto resumes");

  // --- stall and sensor loss in auto mode ---
  g_fakeUs += 100000; loop(); run(0.2);
  check(js("level") == "5" && pwmOn(), "one slow loop (100 ms) -> skipped, keeps leveling");
  g_mpu.present = false; run(0.1);
  check(js("level") == "2" && !pwmOn(), "sensor lost -> pulses off (센서 확인 필요)");
  g_mpu.present = true; run(4.0);
  check(js("imu") == "true" && js("level") == "5", "sensor back -> auto leveling resumes");

  // --- sensor wiring variants and diagnostics ---
  g_mpu.wiredSda = 8; g_mpu.wiredScl = 9; reboot(); run(0.5);
  check(js("imu") == "true" && Wire.sda == 8 && Wire.scl == 9, "SDA/SCL wires swapped -> still found");
  g_mpu.wiredSda = 20; g_mpu.wiredScl = 21; reboot(); run(0.5);
  check(js("imu") == "true" && Wire.sda == 20 && Wire.scl == 21, "sensor soldered to GPIO20/21 -> found by pin search");
  g_mpu.wiredSda = 9; g_mpu.wiredScl = 8; g_mpu.who = 0x31; reboot(); run(0.5);
  check(js("imu") == "true", "unusual WHO_AM_I (0x31) but valid data -> sensor accepted");
  g_mpu.who = 0x68; g_mpu.present = false; reboot(); run(0.5);
  check(js("imu") == "false" && st_find(js("imuError"), "I2C 응답 없음"), "no sensor -> reason shown: " + js("imuError"));
  g_mpu.present = true; run(11.0);
  check(js("imu") == "true", "sensor plugged in later -> found automatically (search every 10 s)");
  post("/api/settings", {{"threshold", "0.3"}, {"persist", "1"}});

  // --- a sensor that reads 1.15 g at rest (common on clone chips) ---
  g_mpu.accelScale = 1.15f; g_prefs.erase("cal"); reboot();
  testPagePing = true; post("/api/mechanics", RIGHT); hold(0, 0);
  post("/api/calibrate"); run(2.5);
  check(js("calibrated") == "true" && st_find(js("status"), "1.15g"), "accel 1.15 g at rest -> calibrated and corrected: " + js("status"));
  run(1.0);
  check(fabsf(accelMag - 1.0f) < 0.02f, "after calibration the sensor reads 1 g");
  post("/api/save"); testPagePing = false; run(4.5);
  check(js("level") == "5", "auto leveling works with the corrected sensor");
  reboot(); run(2.0);
  check(fabsf(accelGain - 1.0f / 1.15f) < 0.01f && js("level") == "5", "correction is saved and used after reboot");
  run(61.0);
  check(js("level") == "6", "still detection works (rests after 60 s)");
  g_mpu.accelScale = 1.0f; g_prefs.erase("cal"); reboot();
  testPagePing = true; post("/api/mechanics", RIGHT); hold(0, 0); post("/api/calibrate"); run(2.5); post("/api/save"); testPagePing = false; run(4.5);

  // --- servo protection (0.6.3): long holds at a large angle relax the servo, full range kept ---
  {
    hold(0, 0); run(1.0);
    run(1.5, [](double t) { plant.hPitch = -70 * fmin(t / 0.5, 1.0); });
    snprintf(msg, sizeof msg, "70 deg forward for 1 s -> still corrected with the full range (spoon %.2f deg, servo2 %d us)", plant.spoonTilt(), pulse2);
    check(pulse2 > 0 && plant.spoonTilt() < 1.5 && !protectOn[1], msg);
    run(1.2);
    snprintf(msg, sizeof msg, "held at 70 deg for 2 s -> vertical servo relaxed (servo2 %d us), left-right still on (servo1 %d us)", pulse2, pulse1);
    check(protectOn[1] && pulse2 == 0 && g_ledcDuty[PIN_SERVO2] == 0 && pulse1 > 0, msg);
    run(1.0);
    check(protectOn[1] && g_ledcDuty[PIN_SERVO2] == 0, "stays relaxed while the handle stays at 70 deg (no pulses)");
    run(2.0, [](double t) { plant.hPitch = -70 + 40 * fmin(t / 0.5, 1.0); });
    snprintf(msg, sizeof msg, "handle back to 30 deg -> servo works again (spoon %.2f deg)", plant.spoonTilt());
    check(!protectOn[1] && pulse2 > 0 && plant.spoonTilt() < 1.5, msg);
    run(4.0, [](double t) { for (int k = 0; k < 4; k++) if (t > k && t < k + 0.6) { plant.hPitch = -68; return; } plant.hPitch = -30; });
    check(!protectOn[1], "short trips to 68 deg (0.6 s each) never trigger the protection");
    hold(0, 0); run(1.0);
  }

  // --- eating angle (0.6.1): leveling unchanged; only pauses the eating direction at the recorded angle ---
  {
    auto pitchResidual = []() { M3 s = plant.spoon(); return asin(fmax(-1.0, fmin(1.0, -s.a[2][0]))) * 57.29577951; };
    auto rollResidual = []() { M3 s = plant.spoon(); return atan2(s.a[2][1], s.a[2][2]) * 57.29577951; };
    auto learn = []() { return post("/api/eat", {{"action", "learn"}}); };
    // Values left by the 0.7.x test versions are ignored
    g_prefs["sax"] = 1; g_prefs["sdir"] = -1; g_prefs["sscoop"] = 30.0f; g_prefs["sang"] = 12.0f;
    reboot(); run(2.0);
    check(js("eatSet") == "false" && js("eating") == "false", "nothing recorded (old test values ignored)");
    run(2.0, [](double t) { plant.hPitch = -40 * fmin(t, 1.0); });
    snprintf(msg, sizeof msg, "not recorded: 40 deg forward fully leveled (spoon %.2f deg)", plant.spoonTilt());
    check(plant.spoonTilt() < 1.5, msg);
    hold(0, -12); run(2.0);
    auto small = learn();
    check(small.code == 409 && st_find(small.body, "20~60"), "12 deg -> refused (record 20-60 deg)");
    hold(0, -70); run(2.0);
    check(learn().code == 409, "70 deg -> refused");
    hold(0, -40); run(2.0);   // let the angle estimate settle after the jump
    check(learn().code == 200 && js("eatSet") == "true" && jf("eatAngle") == 40.0f && jf("eatStart") == 35.0f &&
          g_prefs["eax"] == 1 && g_prefs["eang"] == 40.0f, "tipped 40 deg like eating -> angle 40 recorded, pause from 35 deg");
    hold(0, 0); run(1.0);
    check(js("eating") == "false" && plant.spoonTilt() < 1.5, "normal posture -> full leveling");
    run(2.0, [](double t) { plant.hPitch = -30 * fmin(t / 0.8, 1.0); });
    snprintf(msg, sizeof msg, "forward 30 deg (below 35) -> still fully leveled (spoon %.2f deg)", plant.spoonTilt());
    check(js("eating") == "false" && plant.spoonTilt() < 1.5, msg);
    run(2.0, [](double t) { plant.hPitch = -30 - 10 * fmin(t / 0.6, 1.0); });
    snprintf(msg, sizeof msg, "at the eating angle 40 deg -> forward leveling paused, spoon moves with the handle (%.1f deg)", pitchResidual());
    check(js("eating") == "true" && fabsf(fabsf(pitchResidual()) - 40.0) < 2.0 && fabsf(jf("eatTilt") - 40.0f) < 2.0f, msg);
    run(1.0, [](double t) { plant.hRoll = 15 * fmin(t / 0.5, 1.0); });
    snprintf(msg, sizeof msg, "while eating, left-right is still leveled (roll left %.2f deg)", rollResidual());
    check(fabsf(rollResidual()) < 2.0, msg);
    plant.hRoll = 0; prevHandle = plant.handle(); run(0.5);
    run(2.0, [](double t) { plant.hPitch = -40 + 40 * fmin(t / 0.8, 1.0); });
    snprintf(msg, sizeof msg, "lifted back -> full leveling again (spoon %.2f deg)", plant.spoonTilt());
    check(js("eating") == "false" && plant.spoonTilt() < 1.5, msg);
    run(2.0, [](double t) { plant.hPitch = 40 * fmin(t, 1.0); });
    check(js("eating") == "false" && plant.spoonTilt() < 1.5, "tilting the other way -> normal leveling");
    hold(0, 0);
    check(post("/api/eat", {{"action", "off"}}).code == 200 && g_prefs["eon"] == 0, "eating angle off (stored)");
    run(2.0, [](double t) { plant.hPitch = -40 * fmin(t, 1.0); });
    check(js("eating") == "false" && plant.spoonTilt() < 1.5, "off -> 40 deg fully leveled");
    hold(0, 0);
    post("/api/eat", {{"action", "on"}});
    reboot(); run(2.0);
    check(js("eatSet") == "true" && js("eatOn") == "true" && jf("eatAngle") == 40.0f, "after reboot the angle is kept");
    run(2.0, [](double t) { plant.hPitch = -40 * fmin(t, 1.0); });
    check(js("level") == "5" && js("eating") == "true", "after reboot it works without the phone");
    hold(0, 0);
    testPagePing = true; run(0.5);
    post("/api/mode", {{"mode", "4"}, {"confirmed", "1"}});
    run(2.0, [](double t) { plant.hPitch = -40 * fmin(t, 1.0); });
    snprintf(msg, sizeof msg, "/test 20 s test is untouched (always full leveling, spoon %.2f deg)", plant.spoonTilt());
    check(js("mode") == "4" && js("eating") == "false" && plant.spoonTilt() < 1.5, msg);
    post("/api/stop"); hold(0, 0);
    check(post("/api/eat", {{"action", "forget"}}).code == 200 && js("eatSet") == "false" && g_prefs["eang"] == 0, "record forgotten (app reset)");
    check(post("/api/eat", {{"action", "x"}}).code == 400, "unknown action -> 400");
    testPagePing = false; run(4.5);
  }

  // --- reboot keeps app sensitivity ---
  reboot(); run(0.5);
  check(fabsf(jf("threshold") - 0.3f) < 1e-4f && js("autoLevel") == "true", "after reboot: stored sensitivity 0.3 and auto on");

  std::printf(failures ? "\n%d FAILED\n" : "\nALL PASSED\n", failures);
  return failures ? 1 : 0;
}
