// RiverGuard - BOAT FIRMWARE, ESP32-S3 (+ optional Raspberry Pi trash detector on USB; no sonars, no servo)
// Parts: A7670G 4G, NEO-8M GPS, INA219, MPU6050, HMC5883L compass, 2x brushless ESC.
//
// 2026-11-30: added PICK mode (follow floating trash seen by the Pi detector) and the Pi link v2.
//   The Pi sends one JSON line ~10x per second on the native USB port (format: PI_LINK_V2.md):
//     {"v":2,"seq":812,"st":"ok","brg":-12.4,"age":240,"tid":7,"sz":0.085,"cf":0.71}
//   The Pi only SUGGESTS a direction. All safety stays here: stop / drive / go / rth always win,
//   PICK stops the motors when Pi messages stop (PI_TIMEOUT_MS) or are too old (PI_MAX_AGE_MS),
//   and holds after PICK_LOST_HOLD_MS, MAX_PICK_MIN, too far from home, or low battery.
//   Lines on USB that don't start with '{' are still text commands (Serial Monitor).
// Board: Arduino "ESP32S3 Dev Module", Flash 16MB, PSRAM OPI, USB CDC On Boot: Enabled. Serial 115200.
// Libraries (Library Manager): TinyGPSPlus, ESP32Servo (v3.x).
// Pins and settings: config.h (pins from the KiCad schematic).
//
// MODES
//   IDLE        motors stopped (power-on mode)
//   MANUAL      joystick on the Wi-Fi dashboard (stops if no command for 1 s)
//   GO_TO_B / WAIT_AT_B / RETURN_HOME   GPS trip A -> B -> wait -> A (set home, pin B on the map)
//   CAL_HAND / CAL_SPIN                 compass calibration (saved)
//   HOLD        stopped after a trip / failsafe
//   PICK        steer toward the trash the Pi sees (command "pick"; leave with stop / drive / go / rth)
// NO obstacle avoidance (no sonars in this build). Watch the boat.
//
// COMMANDS (same words from Serial Monitor, the dashboard, and 4G MQTT topic TOPIC_CMD):
//   stop | drive <l> <r> | home | target <lat> <lon> | go | rth | calh | cals | speed <10-50> | wait <min> | pick
//
// LINKS
//   Wi-Fi  : dashboard at the IP printed on Serial (or AP "RiverGuard" -> http://192.168.4.1)
//   4G     : A7670G MQTT on its own core. Boot wait 20 s, then telemetry every 5 s.
//
// FIRST TEST: PROPS OFF, boat on a stand.
//   1. Serial Monitor: check "HMC5883L OK", "MPU6050 OK", "INA219 OK", GPS sats rising, "4G: MQTT connected".
//   2. Dashboard joystick: both motors spin the right way?

#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <TinyGPSPlus.h>
#include <ESP32Servo.h>
#include "config.h"
#include "dashboard_page.h"

#define HMC_ADDR 0x1E
#define QMC_ADDR 0x0D            // QMC5883L: the chip on most GY-271 / HW-290 boards sold today
#define MPU_ADDR 0x68
#define INA_ADDR 0x40

// ======================= types (before any function) =======================
struct Motor { Servo esc; int cur = 0, target = 0; unsigned long neutralUntil = 0; };
enum Mode { IDLE, MANUAL, CAL_HAND, CAL_SPIN, GO_B, WAIT_B, RETURN_A, HOLD, PICK };
const char* modeName[] = {"IDLE", "MANUAL", "CAL_HAND", "CAL_SPIN", "GO_TO_B", "WAIT_AT_B", "RETURN_HOME", "HOLD", "PICK"};

// ======================= objects =======================
TinyGPSPlus gps;
Preferences prefs;
Motor motL, motR;   // not ML / MR: the ESP32-S3 core defines MR as a CPU register macro
#if USE_WIFI
WebServer server(80);
#endif

// ======================= state =======================
Mode mode = IDLE;
unsigned long modeStart = 0;
String lastMsg = "ready";
const char* action = "";

// manual
int manL = 0, manR = 0;
unsigned long lastManual = 0;

// trip
double homeLat = 0, homeLon = 0, tgtLat = 0, tgtLon = 0;
bool homeSet = false, tgtSet = false;
int cruisePct = 30, waitMin = 5;
float distToGoal = -1, bearingToGoal = 0;
unsigned long lastFixMs = 0;

// compass / IMU / power
int16_t mx, my, mz, xMin, xMax, yMin, yMax;
bool compassOk = false, compassCal = false, mpuOk = false, inaOk = false;
float heading = 0, roll = 0, pitch = 0, inaV = 0, inaA = 0;

char ipStr[16] = "-";               // boat's Wi-Fi IP, also sent to the Pi (so you can find the page)
char lineBuf[256]; int lineLen = 0;   // 256: Pi JSON lines are ~90 chars
bool lineOverflow = false;            // too-long line: drop everything until the next newline

// Raspberry Pi link (see PI_LINK_V2.md)
struct PiMsg {
  long seq = -1;
  char st[8] = "none";      // ok | none | blocked | cam | stop
  bool hasBrg = false;
  float brg = 0;            // deg from the camera axis, + = right (before PI_BEARING_SIGN)
  long age = 0;             // ms from frame capture to sending, measured on the Pi
  long tid = -1;            // target id, changes when the Pi switches to another object
  float sz = 0;             // box width / frame width (NOT a distance)
  float cf = 0;             // detector confidence (uncalibrated)
};
PiMsg pi;
unsigned long piRxMs = 0;   // when the last valid, new message arrived
uint32_t piRx = 0, piBad = 0, piStale = 0;

// PICK state
unsigned long pickLastSeenMs = 0;   // last time a usable target was steered to
float pickLastSz = 0;               // its size, for the "coast into the net" rule
float pickErr = 0;                  // last steering error (deg, + = right)

// heading history, so a bearing from an older frame is corrected for the turn since then
const int HH = 32;                  // 32 x 50 ms = 1.6 s
float hHist[HH]; unsigned long hTime[HH]; int hIdx = 0;

// 4G (shared with the LTE task on core 0)
QueueHandle_t cmdQueue;
portMUX_TYPE teleMux = portMUX_INITIALIZER_UNLOCKED;
char teleBuf[1000];
volatile int lteStage = 0;           // 0 off, 1 booting, 2 network, 3 MQTT up
volatile int lteCsq = -1;
const char* lteName[] = {"off", "booting", "4G ok, no MQTT", "MQTT up"};

void command(const String& c, const String& a1, const String& a2);

// ======================= helpers =======================
// lastMsg goes into the status JSON (page, 4G, Pi): never let quotes, backslashes or control characters in.
void say(const String& s) {
  String m = s;
  for (unsigned i = 0; i < m.length(); i++) {
    char ch = m[i];
    if (ch == '"') m.setCharAt(i, '\'');
    else if (ch == '\\' || (unsigned char)ch < 32) m.setCharAt(i, ' ');
  }
  if (m.length() > 80) m = m.substring(0, 80);
  lastMsg = m;
  Serial.println(">> " + m);
}

// A typed USB command only has letters, digits, spaces, '.', '-' (e.g. "drive -40 40", "target 11.55 104.92").
// Anything else on the USB line (the firmware's own output echoed back by the Pi at boot, half lines) is ignored,
// so a scrap like "go / rth ..." from the startup text can never start a trip.
bool plainCommandLine(const char* s) {
  int n = 0;
  for (; s[n]; n++) {
    char ch = s[n];
    if (!(isalnum((unsigned char)ch) || ch == ' ' || ch == '.' || ch == '-')) return false;
  }
  return n > 0 && n <= 40;
}
float wrap360(float d) { while (d < 0) d += 360; while (d >= 360) d -= 360; return d; }
float wrap180(float d) { d = wrap360(d); return d > 180 ? d - 360 : d; }
bool fixOk() { return gps.location.isValid() && gps.location.age() < 2000; }

void setMode(Mode m) {
  mode = m; modeStart = millis();
}

// ======================= motors =======================
const int NEUTRAL_US = CAR_ESC ? 1500 : 1000;
const int SPAN_US    = CAR_ESC ? 500 : 1000;
int clampPct(int p) { return constrain(p, CAR_ESC ? -MAX_PCT : 0, MAX_PCT); }
void setMotors(int l, int r) { motL.target = clampPct(l); motR.target = clampPct(r); }

// 1% per 20 ms ramp, 300 ms at neutral before reversing
void stepMotor(Motor& m) {
  if (millis() < m.neutralUntil) { m.esc.writeMicroseconds(NEUTRAL_US); return; }
  int before = m.cur;
  if ((m.cur > 0 && m.target < 0) || (m.cur < 0 && m.target > 0)) {   // stop first
    m.cur += (m.cur > 0) ? -1 : 1;
  } else if (m.cur < m.target) m.cur++;
  else if (m.cur > m.target) m.cur--;
  if (before != 0 && m.cur == 0 && m.target != 0) m.neutralUntil = millis() + REVERSE_PAUSE_MS;
  m.esc.writeMicroseconds(NEUTRAL_US + m.cur * SPAN_US / 100);
}

// ======================= I2C sensors =======================
void wr(uint8_t a, uint8_t reg, uint8_t v) { Wire.beginTransmission(a); Wire.write(reg); Wire.write(v); Wire.endTransmission(); }
bool rd(uint8_t a, uint8_t reg, uint8_t* b, uint8_t n) {
  Wire.beginTransmission(a); Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(a, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) b[i] = Wire.read();
  return true;
}
bool present(uint8_t a) { Wire.beginTransmission(a); return Wire.endTransmission() == 0; }

// ---- I2C diagnostics: "i2c" lists devices on PIN_SDA/PIN_SCL, "i2c all" tries other pin pairs ----
const char* i2cName(uint8_t a) {
  switch (a) {
    case 0x1E: return "HMC5883L compass";
    case 0x0D: return "QMC5883L compass";
    case 0x77: return "BMP180 pressure (HW-290, not used)";
    case 0x68: case 0x69: return "MPU6050";
    case 0x40: case 0x41: case 0x44: case 0x45: return "INA219";
    default: return "?";
  }
}
int i2cList(bool print) {
  int n = 0;
  for (uint8_t a = 0x08; a < 0x78; a++) {
    if (present(a)) { n++; if (print) Serial.printf("  0x%02X  %s\n", a, i2cName(a)); }
  }
  return n;
}
void i2cDiag(bool all) {
  if (mode != IDLE && mode != HOLD) { say("i2c: only in IDLE / HOLD"); return; }
  Serial.printf("I2C on SDA %d / SCL %d:\n", PIN_SDA, PIN_SCL);
  if (i2cList(true) == 0) Serial.println("  no device found");
  if (!all) return;
  // Skips: ESC pins (motors), USB 19/20, flash/PSRAM 26-37, strapping 0/3/45/46, UART0 43/44, GPS/4G 15-18.
  const int pins[] = {1, 2, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14, 21, 38, 39, 40, 41, 47, 48};
  const int np = sizeof(pins) / sizeof(pins[0]);
  Serial.println("Trying other SDA/SCL pairs (takes up to ~1 min; press RST afterwards)...");
  int hits = 0;
  for (int i = 0; i < np; i++) for (int j = 0; j < np; j++) {
    if (i == j || pins[i] == PIN_ESC_LEFT || pins[i] == PIN_ESC_RIGHT ||
        pins[j] == PIN_ESC_LEFT || pins[j] == PIN_ESC_RIGHT) continue;
    Wire.end();
    Wire.begin(pins[i], pins[j], 100000);
    Wire.setTimeOut(5);
    bool hit = present(0x1E) || present(0x0D) || present(0x68) || present(0x69) || present(0x40);
    if (hit) { hits++; Serial.printf("SDA %d / SCL %d:\n", pins[i], pins[j]); i2cList(true); }
  }
  Serial.println(hits ? "Done. Put the SDA/SCL pair above into config.h (PIN_SDA / PIN_SCL), upload again."
                      : "Done. No sensor on any pair: check 3.3 V / GND to the modules and the wires.");
  Wire.end();
  Wire.begin(PIN_SDA, PIN_SCL, 100000);
  say("I2C scan done - press RST to restart cleanly");
}

uint8_t compassChip = 0;   // HMC_ADDR, QMC_ADDR or 0 (none found)

// HW-290 / GY-87: the compass hangs behind the MPU6050 and is only visible on the bus with the MPU in
// "bypass" mode (USER_CTRL I2C master off, INT_PIN_CFG bypass on). Harmless with separate boards.
void compassSetup() {
  if (mpuOk) { wr(MPU_ADDR, 0x6A, 0x00); wr(MPU_ADDR, 0x37, 0x02); delay(10); }
  if (present(HMC_ADDR)) {
    compassChip = HMC_ADDR;
    wr(HMC_ADDR, 0x00, 0x70); wr(HMC_ADDR, 0x01, 0x20); wr(HMC_ADDR, 0x02, 0x00);
  } else if (present(QMC_ADDR)) {
    compassChip = QMC_ADDR;
    wr(QMC_ADDR, 0x0B, 0x01);   // SET/RESET period
    wr(QMC_ADDR, 0x09, 0x1D);   // continuous, 200 Hz, 8 gauss, oversampling 512
  } else compassChip = 0;
  compassOk = compassChip != 0;
}

void readCompass() {
  uint8_t b[6];
  if (compassChip == QMC_ADDR) {                       // QMC5883L: X, Y, Z little-endian from 0x00
    if (!rd(QMC_ADDR, 0x00, b, 6)) { compassOk = false; return; }
    mx = (int16_t)((b[1] << 8) | b[0]);  my = (int16_t)((b[3] << 8) | b[2]);  mz = (int16_t)((b[5] << 8) | b[4]);
  } else {                                             // HMC5883L: X, Z, Y big-endian from 0x03
    if (!compassChip || !rd(HMC_ADDR, 0x03, b, 6)) { compassOk = false; return; }
    mx = (b[0] << 8) | b[1];  mz = (b[2] << 8) | b[3];  my = (b[4] << 8) | b[5];
    if (mx == -4096 || my == -4096) { compassOk = false; return; }
  }
  compassOk = true;
  if (mode == CAL_HAND || mode == CAL_SPIN) {
    xMin = min(xMin, mx); xMax = max(xMax, mx); yMin = min(yMin, my); yMax = max(yMax, my);
  }
  float x = mx, y = my;
  if (compassCal) {
    x = (mx - (xMax + xMin) / 2.0f) / max(1.0f, (xMax - xMin) / 2.0f);
    y = (my - (yMax + yMin) / 2.0f) / max(1.0f, (yMax - yMin) / 2.0f);
  }
  float h = atan2(y, x) * 180 / PI;
  if (HEADING_MIRROR) h = -h;
  heading = wrap360(h + HEADING_OFFSET);   // flat boat, no tilt compensation (MPU accel X suspect)
}

void readMpu() {             // roll/pitch for the dashboard only (not used for steering)
  if (!mpuOk) return;
  uint8_t b[6];
  if (!rd(MPU_ADDR, 0x3B, b, 6)) return;
  float ax = (int16_t)((b[0] << 8) | b[1]) / 16384.0, ay = (int16_t)((b[2] << 8) | b[3]) / 16384.0,
        az = (int16_t)((b[4] << 8) | b[5]) / 16384.0;
  roll  = atan2(ay, az) * 180 / PI;
  pitch = atan2(-ax, sqrt(ay * ay + az * az)) * 180 / PI;
}

void readIna() {
  if (!inaOk) return;
  uint8_t b[2];
  if (rd(INA_ADDR, 0x02, b, 2)) inaV = (((b[0] << 8) | b[1]) >> 3) * 0.004f;
  if (rd(INA_ADDR, 0x01, b, 2)) inaA = (int16_t)((b[0] << 8) | b[1]) * 0.00001f / INA_SHUNT_OHM;
}
int batPct() {
  if (!INA_ON_BATTERY || !inaOk || inaV < 1) return -1;
  return constrain((int)((inaV / BAT_CELLS - 3.3f) / (4.2f - 3.3f) * 100), 0, 100);
}

// ======================= saved data =======================
void saveCal()  { prefs.putShort("xmin", xMin); prefs.putShort("xmax", xMax); prefs.putShort("ymin", yMin); prefs.putShort("ymax", yMax); prefs.putBool("cal", true); }
void saveHome() { prefs.putDouble("hlat", homeLat); prefs.putDouble("hlon", homeLon); prefs.putBool("home", true); }
void loadSaved() {
  compassCal = prefs.getBool("cal", false);
  if (compassCal) { xMin = prefs.getShort("xmin"); xMax = prefs.getShort("xmax"); yMin = prefs.getShort("ymin"); yMax = prefs.getShort("ymax"); }
  homeSet = prefs.getBool("home", false);
  if (homeSet) { homeLat = prefs.getDouble("hlat"); homeLon = prefs.getDouble("hlon"); }
}

// ======================= Serial / 4G text commands =======================
// "go", "target 11.5 104.9", "drive 50 50" ...
void textCommand(char* s) {
  if (!s[0]) return;
  String line(s), w[3];
  line.trim();
  for (int i = 0; i < 3 && line.length(); i++) {
    int sp = line.indexOf(' ');
    w[i] = sp < 0 ? line : line.substring(0, sp);
    line = sp < 0 ? "" : line.substring(sp + 1);
    line.trim();
  }
  command(w[0], w[1], w[2]);
}

// ---- Pi JSON lines: tiny readers for the Pi's flat one-line messages (no extra library) ----
const char* jsonVal(const char* s, const char* key) {      // pointer just after "key":
  char k[16];
  snprintf(k, sizeof k, "\"%s\":", key);
  const char* p = strstr(s, k);
  return p ? p + strlen(k) : nullptr;
}
bool jLong(const char* s, const char* key, long& out) {
  const char* p = jsonVal(s, key);
  if (!p || !(isdigit((unsigned char)*p) || *p == '-')) return false;
  out = strtol(p, nullptr, 10);
  return true;
}
bool jFloat(const char* s, const char* key, float& out) {
  const char* p = jsonVal(s, key);
  if (!p || strncmp(p, "null", 4) == 0) return false;
  char* e;
  float v = strtof(p, &e);
  if (e == p || v != v || fabsf(v) > 1e6f) return false;   // not a number, NaN or absurd
  out = v;
  return true;
}
bool jStr(const char* s, const char* key, char* out, size_t n) {
  const char* p = jsonVal(s, key);
  if (!p || *p != '"') return false;
  p++;
  const char* q = strchr(p, '"');
  if (!q || (size_t)(q - p) >= n) return false;
  memcpy(out, p, q - p);
  out[q - p] = 0;
  return true;
}

void piHandleLine(const char* s) {
  long v = 0, seq;
  char st[8];
  if (!jLong(s, "v", v) || v != PI_PROTO_V || !jLong(s, "seq", seq) || !jStr(s, "st", st, sizeof st)) {
    piBad++;                                      // boot noise, half lines, old v1 messages
    return;
  }
  if (strcmp(st, "ok") && strcmp(st, "none") && strcmp(st, "blocked") && strcmp(st, "cam") && strcmp(st, "stop")) {
    piBad++;
    return;
  }
  if (pi.seq >= 0 && seq == pi.seq) { piStale++; return; }   // repeated message is not a heartbeat
  // seq going down = the Pi program restarted: accepted.
  pi.seq = seq;
  strcpy(pi.st, st);
  pi.hasBrg = jFloat(s, "brg", pi.brg);
  long age = 0, tid = -1;
  pi.age = jLong(s, "age", age) ? age : 100000;    // missing age = treat as too old
  pi.tid = jLong(s, "tid", tid) ? tid : -1;
  if (!jFloat(s, "sz", pi.sz)) pi.sz = 0;
  if (!jFloat(s, "cf", pi.cf)) pi.cf = 0;
  piRxMs = millis();
  piRx++;
}

// Pi messages arrive in time and the Pi has not said it is stopping.
bool piAlive() {
  return PI_LINK_ENABLED && piRx > 0 && millis() - piRxMs <= PI_TIMEOUT_MS && strcmp(pi.st, "stop") != 0;
}
const char* piState() {
  if (!PI_LINK_ENABLED) return "off";
  if (piRx == 0) return "none";
  return piAlive() ? "ok" : "lost";
}

void pushHeading() { hHist[hIdx] = heading; hTime[hIdx] = millis(); hIdx = (hIdx + 1) % HH; }
float headingAgo(unsigned long ms) {             // compass heading about `ms` ago (nearest sample)
  unsigned long want = millis() - ms, bestD = 0xFFFFFFFFUL;
  float best = heading;
  for (int i = 0; i < HH; i++) {
    if (hTime[i] == 0) continue;
    unsigned long d = hTime[i] > want ? hTime[i] - want : want - hTime[i];
    if (d < bestD) { bestD = d; best = hHist[i]; }
  }
  return best;
}

void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (lineLen && !lineOverflow) {
        lineBuf[lineLen] = 0;
        if (lineBuf[0] == '{') { if (PI_LINK_ENABLED) piHandleLine(lineBuf); }
        else if (plainCommandLine(lineBuf)) textCommand(lineBuf);
        else piBad++;                                   // echo / noise: ignored
      }
      lineLen = 0;
      lineOverflow = false;
    }
    else if (lineOverflow) {}                           // still inside a too-long line: ignore
    else if (lineLen < (int)sizeof(lineBuf) - 1) lineBuf[lineLen++] = c;
    else { lineLen = 0; lineOverflow = true; piBad++; } // never run the tail of a long line as a command
  }
}

// ======================= commands =======================
void command(const String& c0, const String& a1, const String& a2) {
  String c = c0; c.toLowerCase();
  if (c == "stop") { setMode(IDLE); say("STOP"); }
  else if (c == "drive") {
    if (mode == CAL_HAND || mode == CAL_SPIN) return;
    if (mode != MANUAL) { setMode(MANUAL); say("MANUAL"); }
    lastManual = millis();
    manL = a1.toInt() * MAX_PCT / 100; manR = a2.toInt() * MAX_PCT / 100;
  }
  else if (c == "home") {
    if (!fixOk()) { say("No GPS fix - can't set home"); return; }
    homeLat = gps.location.lat(); homeLon = gps.location.lng(); homeSet = true; saveHome();
    say("Home A set");
  }
  else if (c == "target") { tgtLat = a1.toDouble(); tgtLon = a2.toDouble(); tgtSet = true; say("Target B set"); }
  else if (c == "go") {
    if (!homeSet) { say("Set home A first"); return; }
    if (!tgtSet)  { say("Pin B first"); return; }
    if (!compassCal) { say("Calibrate the compass first"); return; }
    if (!fixOk()) { say("No GPS fix"); return; }
    setMode(GO_B); say("GOING TO B");
  }
  else if (c == "rth") {
    if (!homeSet) { say("No home set"); return; }
    if (!compassCal) { say("Calibrate the compass first"); return; }
    setMode(RETURN_A); say("RETURNING HOME");
  }
  else if (c == "calh" || c == "cals") {
    xMin = yMin = 32767; xMax = yMax = -32768;
    if (c == "calh") { setMode(CAL_HAND); say("CAL: turn the boat 2-3 full circles (20 s)"); }
    else { setMode(CAL_SPIN); say("CAL: spinning 20 s"); }
  }
  else if (c == "speed") { cruisePct = constrain(a1.toInt(), 10, MAX_PCT); say("Auto speed " + String(cruisePct) + "%"); }
  else if (c == "wait")  { waitMin = constrain(a1.toInt(), 0, 30); say("Wait at B " + String(waitMin) + " min"); }
  else if (c == "i2c") { String a = a1; a.toLowerCase(); i2cDiag(a == "all"); }
  else if (c == "pick") {
    if (mode == CAL_HAND || mode == CAL_SPIN) return;
    if (!PI_LINK_ENABLED) { say("PICK disabled (PI_LINK_ENABLED 0)"); return; }
    if (!piAlive()) { say("No Pi link - start the detector first"); return; }
    if (INA_ON_BATTERY && inaOk && inaV > 1 && inaV < BAT_RETURN_V) { say("Battery low - no PICK"); return; }
    pickLastSeenMs = 0; pickLastSz = 0; pickErr = 0;
    setMode(PICK); say("PICK: following Pi targets");
  }
  else if (c.length()) say("Unknown command: " + c);
}

// ======================= control (20 Hz) =======================
// GPS: drive toward (lat,lon). Returns true when arrived.
bool navigate(double lat, double lon, int& thr, int& turn) {
  distToGoal    = TinyGPSPlus::distanceBetween(gps.location.lat(), gps.location.lng(), lat, lon);
  bearingToGoal = TinyGPSPlus::courseTo(gps.location.lat(), gps.location.lng(), lat, lon);
  if (distToGoal < ARRIVE_M) return true;
  float err = wrap180(bearingToGoal - heading);          // + = goal to the right
  thr  = distToGoal < SLOW_M ? cruisePct * 6 / 10 : cruisePct;
  turn = constrain((int)(KP_NAV * err), -cruisePct, cruisePct) * TURN_SIGN;
  if (fabs(err) > SPIN_ERR) thr = 0;                     // big error: turn in place first
  return false;
}

void control() {
  unsigned long now = millis();
  int thr = 0, turn = 0;
  action = "";

  switch (mode) {
    case MANUAL:
      if (now - lastManual > MANUAL_TIMEOUT_MS) { setMode(IDLE); say("Manual timeout - stop"); break; }
      thr = (manL + manR) / 2; turn = (manL - manR) / 2; action = "manual";
      break;
    case CAL_HAND: case CAL_SPIN:
      if (mode == CAL_SPIN) turn = CAL_SPIN_PCT;
      if (now - modeStart > CAL_MS) {
        if (xMax - xMin > 100 && yMax - yMin > 100) { compassCal = true; saveCal(); say("Compass calibrated + saved"); }
        else say("CAL FAILED - turn more / check compass");
        setMode(IDLE); turn = 0;
      }
      break;
    case WAIT_B:
      if (now - modeStart > (unsigned long)waitMin * 60000UL) { setMode(RETURN_A); say("Wait done, returning home"); }
      break;
    case GO_B: case RETURN_A:
      if (!fixOk()) {
        if (now - lastFixMs > GPS_LOST_MS) { setMode(HOLD); say("GPS LOST - stopped, holding"); }
        action = "waiting for GPS";
        break;
      }
      if (now - modeStart > (unsigned long)MAX_TRIP_MIN * 60000UL) { setMode(HOLD); say("TRIP TIMEOUT - stopped"); break; }
      if (INA_ON_BATTERY && inaOk && mode == GO_B && inaV > 1 && inaV < BAT_RETURN_V) { setMode(RETURN_A); say("LOW BATTERY - returning home"); break; }
      if (mode == GO_B) {
        if (navigate(tgtLat, tgtLon, thr, turn)) {
          thr = turn = 0;
          if (waitMin > 0) { setMode(WAIT_B); say("Arrived at B, waiting " + String(waitMin) + " min"); }
          else { setMode(RETURN_A); say("Arrived at B, returning home"); }
        }
      } else if (navigate(homeLat, homeLon, thr, turn)) { thr = turn = 0; setMode(HOLD); say("HOME - trip done"); }
      action = "navigating";
      break;
    case PICK: {
      // --- hard limits first ---
      if (now - modeStart > (unsigned long)MAX_PICK_MIN * 60000UL) { setMode(HOLD); say("PICK TIMEOUT - holding"); break; }
      if (INA_ON_BATTERY && inaOk && inaV > 1 && inaV < BAT_RETURN_V) {
        if (homeSet && compassCal && fixOk()) { setMode(RETURN_A); say("LOW BATTERY - returning home"); }
        else { setMode(HOLD); say("LOW BATTERY - holding"); }
        break;
      }
      if (PICK_MAX_DIST_M > 0 && homeSet && fixOk() &&
          TinyGPSPlus::distanceBetween(gps.location.lat(), gps.location.lng(), homeLat, homeLon) > PICK_MAX_DIST_M) {
        setMode(HOLD); say("PICK: too far from home - holding"); break;
      }
      // --- Pi link ---
      if (strcmp(pi.st, "stop") == 0) { setMode(HOLD); say("Pi detector stopped - holding"); break; }
      if (!piAlive()) {
        if (now - piRxMs > PICK_LOST_HOLD_MS) { setMode(HOLD); say("PI LINK LOST - holding"); break; }
        action = "pick: Pi link lost, motors off";
        break;                                           // thr = turn = 0
      }
      long ageMs = pi.age + (long)(now - piRxMs);        // frame age now (Pi part + time since arrival)
      bool usable = strcmp(pi.st, "ok") == 0 && pi.hasBrg && pi.age >= 0 && ageMs <= PI_MAX_AGE_MS;
      if (usable) {
        float rel = pi.brg * PI_BEARING_SIGN + CAM_YAW_OFFSET;   // + = right of the bow, at capture time
        float err = rel;
        if (compassOk && compassCal) err = wrap180(headingAgo(ageMs) + rel - heading);  // correct for turning since
        pickErr = err;
        pickLastSeenMs = now;
        pickLastSz = pi.sz;
        thr  = PICK_PCT;
        turn = constrain((int)(KP_PICK * err), -PICK_PCT, PICK_PCT) * TURN_SIGN;
        if (fabs(err) > PICK_SPIN_ERR) thr = 0;          // big error: turn in place first
        action = "pick: steering";
      } else if (strcmp(pi.st, "none") == 0 && pickLastSeenMs && now - pickLastSeenMs < PICK_COAST_MS &&
                 pickLastSz >= PICK_COAST_SIZE) {
        thr = PICK_PCT; turn = 0;                        // big target just left the view (under the bow): finish the scoop
        action = "pick: coasting into net";
      } else {
        action = strcmp(pi.st, "blocked") == 0 ? "pick: camera blocked, motors off"
               : strcmp(pi.st, "cam") == 0     ? "pick: camera error, motors off"
               : strcmp(pi.st, "ok") == 0      ? "pick: target data too old, motors off"
                                               : "pick: no target, waiting";
      }
      break;
    }
    default: break;   // IDLE, HOLD
  }

  setMotors(thr + turn, thr - turn);
}

// ======================= status JSON (dashboard + 4G) =======================
void buildStatus(char* buf, size_t n) {
  long waitLeft = 0;
  if (mode == WAIT_B) waitLeft = max(0L, (long)waitMin * 60L - (long)((millis() - modeStart) / 1000));
  snprintf(buf, n,
    "{\"mode\":\"%s\",\"act\":\"%s\",\"fix\":%s,\"lat\":%.7f,\"lon\":%.7f,\"sats\":%d,\"hdop\":%.1f,\"spd\":%.1f,"
    "\"hdg\":%.0f,\"cmp\":%s,\"cal\":%s,\"roll\":%.0f,\"pitch\":%.0f,"
    "\"ina\":%s,\"v\":%.2f,\"a\":%.2f,\"batP\":%d,"
    "\"lte\":\"%s\",\"csq\":%d,"
    "\"home\":%s,\"hlat\":%.7f,\"hlon\":%.7f,\"tgt\":%s,\"tlat\":%.7f,\"tlon\":%.7f,"
    "\"dist\":%.1f,\"brg\":%.0f,\"wait\":%ld,\"waitMin\":%d,\"speed\":%d,\"l\":%d,\"r\":%d,\"up\":%lu,"
    "\"pi\":\"%s\",\"pst\":\"%s\",\"pbrg\":%.1f,\"page\":%ld,\"perr\":%.0f,\"msg\":\"%s\"}",
    modeName[mode], action, fixOk() ? "true" : "false", gps.location.lat(), gps.location.lng(),
    (int)gps.satellites.value(), gps.hdop.hdop(), gps.speed.kmph(),
    heading, compassOk ? "true" : "false", compassCal ? "true" : "false", roll, pitch,
    inaOk ? "true" : "false", inaV, inaA, batPct(),
    lteName[lteStage], lteCsq,
    homeSet ? "true" : "false", homeLat, homeLon, tgtSet ? "true" : "false", tgtLat, tgtLon,
    (mode == GO_B || mode == RETURN_A) ? distToGoal : -1.0f, bearingToGoal, waitLeft, waitMin, cruisePct,
    motL.cur, motR.cur, millis() / 1000,
    piState(), piRx ? pi.st : "none", pi.hasBrg ? pi.brg : 0.0f, piRx ? pi.age : -1L, pickErr,
    lastMsg.c_str());
}

// ======================= Wi-Fi dashboard =======================
#if USE_WIFI
void handleCmd() {
  String c = server.arg("c");
  if (c == "drive") command(c, server.arg("l"), server.arg("r"));
  else if (c == "target") command(c, server.arg("lat"), server.arg("lon"));
  else if (c == "speed") command(c, server.arg("p"), "");
  else if (c == "wait") command(c, server.arg("m"), "");
  else command(c, "", "");
  server.send(200, "text/plain", lastMsg);
}
void handleStatus() {
  static char buf[sizeof(teleBuf)];
  buildStatus(buf, sizeof(buf));
  server.send(200, "application/json", buf);
}
void startWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Connecting to Wi-Fi");
  unsigned long t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 15000) { delay(500); Serial.print("."); }
  if (WiFi.status() == WL_CONNECTED) {
    WiFi.localIP().toString().toCharArray(ipStr, sizeof ipStr);
    Serial.printf("\nDashboard: http://%s  or  http://%s.local\n", ipStr, MDNS_NAME);
  }
  else {
    // Own hotspot as a backup, and keep trying WIFI_SSID in the background (wifiRetry() in loop):
    // an iPhone hotspot is often invisible to new devices until its settings screen is opened.
    WiFi.mode(strlen(WIFI_SSID) ? WIFI_AP_STA : WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASS);
    strcpy(ipStr, "192.168.4.1");
    Serial.printf("\nHotspot not found. Join Wi-Fi \"%s\" (pass %s), open http://192.168.4.1\n", AP_SSID, AP_PASS);
    if (strlen(WIFI_SSID)) { WiFi.begin(WIFI_SSID, WIFI_PASS); Serial.println("Still trying the hotspot every 30 s"); }
  }
  if (MDNS.begin(MDNS_NAME)) MDNS.addService("http", "tcp", 80);   // http://riverguard-boat.local
  server.on("/", []() { server.send_P(200, "text/html", PAGE); });
  server.on("/cmd", handleCmd);
  server.on("/status", handleStatus);
  server.begin();
}

// Rejoin WIFI_SSID if it was not there at boot or got lost; keep ipStr current (it goes to the Pi and the page).
void wifiRetry() {
  static unsigned long lastTry = 0;
  static bool wasUp = false;
  if (!strlen(WIFI_SSID)) return;
  bool up = WiFi.status() == WL_CONNECTED;
  if (up && !wasUp) {
    WiFi.localIP().toString().toCharArray(ipStr, sizeof ipStr);
    Serial.printf("Wi-Fi joined: dashboard http://%s  or  http://%s.local\n", ipStr, MDNS_NAME);
  }
  if (!up && wasUp) {
    strcpy(ipStr, (WiFi.getMode() & WIFI_AP) ? "192.168.4.1" : "-");
    Serial.println("Wi-Fi lost, retrying");
  }
  wasUp = up;
  if (!up && millis() - lastTry > 30000) {
    lastTry = millis();
    WiFi.begin(WIFI_SSID, WIFI_PASS);   // non-blocking
  }
}
#endif

// ======================= 4G MQTT task (core 0, blocking AT code is fine here) =======================
#if USE_LTE
HardwareSerial lte(2);
volatile bool mqttUp = false;
String lteLine;
bool payloadNext = false;

void lteHandleLine(const String& s) {
  if (LTE_DEBUG && s.length()) Serial.println("LTE< " + s);
  if (payloadNext) {                               // line after +CMQTTRXPAYLOAD = the command text
    payloadNext = false;
    char cmd[100]; s.substring(0, 99).toCharArray(cmd, sizeof(cmd));
    xQueueSend(cmdQueue, cmd, 0);
    return;
  }
  if (s.startsWith("+CMQTTRXPAYLOAD")) payloadNext = true;
  else if (s.startsWith("+CMQTTCONNLOST") || s.startsWith("+CMQTTNONET")) mqttUp = false;
  else if (s.startsWith("+CSQ: ")) lteCsq = s.substring(6).toInt();
}

// Send cmd, return true when `expect` shows up. Every line also goes through lteHandleLine (catches commands).
bool at(const String& cmd, const char* expect, uint32_t timeoutMs) {
  if (cmd.length()) { if (LTE_DEBUG) Serial.println("LTE> " + cmd); lte.println(cmd); }
  uint32_t t = millis();
  while (millis() - t < timeoutMs) {
    while (lte.available()) {
      char c = lte.read();
      if (c == '\n') { lteLine.trim(); String l = lteLine; lteLine = ""; lteHandleLine(l);
                       if (l.indexOf(expect) >= 0) return true;
                       if (l.indexOf("ERROR") >= 0) return false; }
      else if (c != '\r') { lteLine += c; if (expect[0] == '>' && c == '>') { lteLine = ""; return true; } }
    }
    vTaskDelay(1);
  }
  return false;
}
bool atData(const String& cmd, const String& data) {
  if (!at(cmd, ">", 3000)) return false;
  lte.print(data);
  return at("", "OK", 3000);
}
bool lteNetwork() {
  at("AT", "OK", 1000); at("ATE0", "OK", 1000);
  if (!at("AT+CPIN?", "READY", 3000)) { Serial.println("4G: no SIM"); return false; }
  at("AT+CSQ", "OK", 1000);
  at(String("AT+CGDCONT=1,\"IP\",\"") + APN + "\"", "OK", 3000);
  at("AT+CGATT=1", "OK", 10000);
  at("AT+CGACT=1,1", "OK", 10000);
  return at("AT+CGPADDR=1", "+CGPADDR: 1,", 3000);
}
bool mqttConnect() {
  // Clean up a session the module may still hold (it keeps power when only the ESP32 resets).
  // CMQTTSTOP answers "OK" first and "+CMQTTSTOP: 0" when really stopped: wait for that, or START fails.
  at("AT+CMQTTDISC=0,60", "+CMQTTDISC", 3000); at("AT+CMQTTREL=0", "OK", 2000); at("AT+CMQTTSTOP", "+CMQTTSTOP", 5000);
  vTaskDelay(pdMS_TO_TICKS(500));
  if (!at("AT+CMQTTSTART", "+CMQTTSTART: 0", 8000)) return false;
  if (!at(String("AT+CMQTTACCQ=0,\"") + MQTT_ID + "\",0", "OK", 3000)) return false;
  if (!at(String("AT+CMQTTCONNECT=0,\"") + MQTT_BROKER + "\",60,1", "+CMQTTCONNECT: 0,0", 15000)) return false;
  atData(String("AT+CMQTTSUBTOPIC=0,") + strlen(TOPIC_CMD) + ",1", TOPIC_CMD);
  at("AT+CMQTTSUB=0", "+CMQTTSUB: 0,0", 8000);
  return true;
}
bool mqttPublish(const char* topic, const String& payload) {
  if (!atData(String("AT+CMQTTTOPIC=0,") + strlen(topic), topic)) return false;
  if (!atData(String("AT+CMQTTPAYLOAD=0,") + payload.length(), payload)) return false;
  return at("AT+CMQTTPUB=0,0,60", "+CMQTTPUB: 0,0", 10000);
}

void lteTask(void*) {
  lte.begin(LTE_BAUD, SERIAL_8N1, PIN_LTE_RX, PIN_LTE_TX);
  if (PIN_LTE_PWR >= 0) {
    pinMode(PIN_LTE_PWR, OUTPUT);
    digitalWrite(PIN_LTE_PWR, HIGH); vTaskDelay(100);
    digitalWrite(PIN_LTE_PWR, LOW);  vTaskDelay(1200);
    digitalWrite(PIN_LTE_PWR, HIGH);
  }
  lteStage = 1;
  Serial.println("4G: waiting 20 s for A7670G boot");
  vTaskDelay(pdMS_TO_TICKS(20000));
  bool net = false;
  int fails = 0;
  uint32_t lastTele = 0, lastCsq = 0;
  for (;;) {
    if (!net) {
      net = lteNetwork();
      Serial.println(net ? "4G: network OK" : "4G: no network, retry in 10 s");
      if (!net) { lteStage = 1; vTaskDelay(pdMS_TO_TICKS(10000)); continue; }
      lteStage = 2;
    }
    if (!mqttUp) {
      mqttUp = mqttConnect();
      Serial.println(mqttUp ? "4G: MQTT connected" : "4G: MQTT failed, retry in 10 s");
      if (!mqttUp) {
        if (++fails >= 3) {
          // stuck: restart the module itself (clears any old MQTT / data session), then start over
          Serial.println("4G: MQTT failed 3x, restarting the 4G module");
          at("AT+CRESET", "OK", 3000);
          lteStage = 1;
          vTaskDelay(pdMS_TO_TICKS(25000));
          net = false; fails = 0;
          continue;
        }
        lteStage = 2; vTaskDelay(pdMS_TO_TICKS(10000)); continue;
      }
      fails = 0; lteStage = 3;
    }
    at("", "\x01", 100);                             // just read incoming lines (commands)
    if (millis() - lastCsq > 30000) { lastCsq = millis(); at("AT+CSQ", "OK", 1000); }
    if (millis() - lastTele >= TELE_MS) {
      lastTele = millis();
      String payload;
      portENTER_CRITICAL(&teleMux); payload = teleBuf; portEXIT_CRITICAL(&teleMux);
      if (payload.length() && !mqttPublish(TOPIC_TELE, payload)) { Serial.println("4G: publish failed, reconnecting"); mqttUp = false; lteStage = 2; }
    }
  }
}
#endif

// ======================= setup / loop =======================
void setup() {
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);   // native USB: never block the control loop when nobody (Pi / PC) reads the port
  delay(1500);
  Serial.println("\n=== RiverGuard boat ===");

  ESP32PWM::allocateTimer(0); ESP32PWM::allocateTimer(1);
  motL.esc.setPeriodHertz(50); motR.esc.setPeriodHertz(50);
  motL.esc.attach(PIN_ESC_LEFT, 1000, 2000); motR.esc.attach(PIN_ESC_RIGHT, 1000, 2000);
  motL.esc.writeMicroseconds(NEUTRAL_US); motR.esc.writeMicroseconds(NEUTRAL_US);
  unsigned long armStart = millis();

  Serial1.begin(9600, SERIAL_8N1, PIN_GPS_RX, PIN_GPS_TX);

  Wire.begin(PIN_SDA, PIN_SCL, 100000);
  mpuOk = present(MPU_ADDR); inaOk = present(INA_ADDR);
  if (mpuOk) { wr(MPU_ADDR, 0x6B, 0x00); wr(MPU_ADDR, 0x1C, 0x00); wr(MPU_ADDR, 0x1A, 0x03); }
  compassSetup();
  Serial.printf("Compass: %s | MPU6050 0x68: %s | INA219 0x40: %s\n",
                compassChip == HMC_ADDR ? "HMC5883L 0x1E OK" : compassChip == QMC_ADDR ? "QMC5883L 0x0D OK" : "NOT FOUND",
                mpuOk ? "OK" : "not found", inaOk ? "OK" : "not found");

  prefs.begin("rg", false);
  loadSaved();
  Serial.printf("Compass cal: %s | Home: %s\n", compassCal ? "saved" : "NOT DONE", homeSet ? "saved" : "not set");

  cmdQueue = xQueueCreate(8, 100);
#if USE_LTE
  xTaskCreatePinnedToCore(lteTask, "lte", 8192, nullptr, 1, nullptr, 0);
#endif
#if USE_WIFI
  startWifi();
#endif
  while (millis() - armStart < ESC_ARM_MS) delay(10);   // ESCs arm at neutral
  Serial.println("Ready. Serial: stop / home / go / rth / calh / cals / speed <n> / wait <min> / pick");
}

void loop() {
#if USE_WIFI
  server.handleClient();
  wifiRetry();
#endif
  while (Serial1.available()) gps.encode(Serial1.read());
  if (fixOk()) lastFixMs = millis();
  readSerial();
  char qc[100];
  while (xQueueReceive(cmdQueue, qc, 0) == pdTRUE) { Serial.printf("4G cmd: %s\n", qc); textCommand(qc); }

  static unsigned long lastCtl = 0, lastStep = 0, lastLog = 0, lastTele = 0, lastPiTele = 0;
  unsigned long now = millis();
  if (now - lastCtl >= 50) { lastCtl = now; readCompass(); pushHeading(); readMpu(); readIna(); control(); }
  if (PI_LINK_ENABLED && now - lastPiTele >= 1000) {   // one JSON line back to the Pi (stored with its recordings)
    lastPiTele = now;
    Serial.printf("{\"src\":\"boat\",\"mode\":\"%s\",\"act\":\"%s\",\"hdg\":%.0f,\"cal\":%d,\"fix\":%d,\"l\":%d,\"r\":%d,"
                  "\"v\":%.2f,\"pi\":\"%s\",\"pi_rx\":%lu,\"pi_bad\":%lu,\"pi_stale\":%lu,\"pi_seq\":%ld,\"perr\":%.0f,\"ip\":\"%s\"}\n",
                  modeName[mode], action, heading, compassCal ? 1 : 0, fixOk() ? 1 : 0, motL.cur, motR.cur, inaV,
                  piState(), (unsigned long)piRx, (unsigned long)piBad, (unsigned long)piStale, pi.seq, pickErr, ipStr);
  }
  if (now - lastStep >= 20) { lastStep = now; stepMotor(motL); stepMotor(motR); }
  if (now - lastTele >= 1000) {                        // snapshot for the 4G task
    lastTele = now;
    static char tb[sizeof(teleBuf)];
    buildStatus(tb, sizeof(tb));
    portENTER_CRITICAL(&teleMux); memcpy(teleBuf, tb, sizeof(teleBuf)); portEXIT_CRITICAL(&teleMux);
  }
  if (now - lastLog >= 500) {                          // debug line
    lastLog = now;
    Serial.printf("[%s] fix:%d sats:%d hdg:%.0f | %.2fV %.2fA | L:%d%% R:%d%% | 4G:%s | Pi:%s %s | %s\n",
                  modeName[mode], fixOk(), (int)gps.satellites.value(), heading, inaV, inaA, motL.cur, motR.cur, lteName[lteStage],
                  piState(), piRx ? pi.st : "-", action);
  }
}
