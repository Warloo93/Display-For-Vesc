// ============================================================================
//  DFV Scooter Display - Waveshare ESP32-S3-Zero + ILI9488 320x480 + LVGL 9
//  ---------------------------------------------------------------------------
//  Direct links, no ESP-NOW bridge any more:
//    * VESC Express over Bluetooth LE (vesc_link.cpp) - both motor controllers are
//      read through CAN forwarding; the limit profile is applied to each VESC
//      as a temporary (not stored) motor configuration.
//    * JBD / Xiaoxiang BMS over Bluetooth LE (bms_jbd.cpp) - cells, SoC, temp.
//  Both are picked in the Android app (ble_config.cpp): a triple click turns
//  on config mode, the display then advertises as "DFV Display" for 2 minutes
//  (kept while the phone is connected). The VESC and BMS links stay up in
//  config mode. No WiFi at all.
//
//  Odometer, speed, brake light, limit retry, link-loss and button logic are
//  the previous firmware's, unchanged; telemetry now comes from vesc_link
//  instead of the ESP-NOW receive callback.
//
//  Board: ESP32S3 Dev Module, Flash 4MB, PSRAM: QSPI PSRAM,
//         Partition: Huge APP (3MB No OTA/1MB SPIFFS), USB CDC On Boot: Enabled.
//  Core:  Arduino-ESP32 3.x.  Libraries: lvgl 9.5 (+ lv_conf.h), LovyanGFX 1.x
//         (display pins in lcd_config.h), NimBLE-Arduino 2.x.
//
//  THREADING: the VESC and BMS tasks and brakeTimerCb never touch LVGL.
//  The UI is fed from loop() only.
// ============================================================================

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <EEPROM.h>              // only used once, for the legacy migration
#include "esp_timer.h"
#include "ui.h"
#include "telemetry.h"
#include "vesc_link.h"
#include "bms_jbd.h"
#include "ble_config.h"

// ===== Pins =====
// (display: lcd_config.h - SCLK 12, MOSI 11, CS 10, DC 9, RST 8, BL 7)
#define FUNK_BUTTON_PIN   4
#define BUTTON_PIN_16     16     // reserved, not read yet
#define BUTTON_PIN_17     17     // reserved, not read yet
#define BRAKE_LIGHT_PIN   5

Telemetry_t rxPkt{};          // latest telemetry, loop()-owned
uint32_t       lastPktMs = 0;

// Latest BMS reading. While it is fresh, voltage, battery current and the
// peak power come from the BMS; otherwise from the VESCs.
BmsData_t      bmsNow{};
bool           bmsFresh  = false;

// ===== Standby screen (VESC off, BMS connected) =====
#define STANDBY_AFTER_MS  3000   // no VESC telemetry this long (and BMS fresh) -> battery screen
#define CHARGE_MIN_A      0.3f   // BMS charge current above this = charging

// ===== Defaults (must match the fallbacks used in loadSettings) =====
#define DEF_WHEEL_MM      280
#define DEF_POLE_PAIRS     15
#define DEF_BRIGHT_PCT     50
#define DEF_FLASH_HZ       10
#define DEF_SPEED_LIMIT    25   // km/h while the limit is on (fail safe: a fresh board limits)
#define DEF_LIMIT_WATT   1000   // W while the limit is on (whole scooter)
#define DEF_NL_SPEED      200   // km/h without limit  } the top of the range = no extra cap,
#define DEF_NL_WATT    100000   // W without limit     }   the VESC's own settings rule
#define MAX_SPEED_KMH     200
#define MAX_WATT       100000

// ===== Settings / state =====
int  wheel_diameter             = DEF_WHEEL_MM;   // mm
int  motor_pole_pairs           = DEF_POLE_PAIRS;
int  base_bright_percent        = DEF_BRIGHT_PCT;
int  flash_hz                   = DEF_FLASH_HZ;
int  speed_limit_kmh            = DEF_SPEED_LIMIT; // limit ON:  max speed
long limit_watt                 = DEF_LIMIT_WATT;  // limit ON:  max power, whole scooter
int  nl_speed_kmh               = DEF_NL_SPEED;    // NO LIMIT:  max speed
long nl_watt                    = DEF_NL_WATT;     // NO LIMIT:  max power, whole scooter

VescLinkConfig_t vcfg{};          // VESC Express BLE address / CAN IDs
char    bmsMac[18] = "";          // JBD BMS BLE address, "" = none

bool    limitActive   = true;   // always start with limit ON
uint8_t currentPage   = 0;      // 0 main, 1 ride stats, 2 battery
bool    configMode    = false;  // phone app may connect (advertising)

float startup_total_km    = 0.0f;
float trip                = 0.0f;
float total_km            = 0.0f;
float last_saved_total_km = 0.0f;
bool  odoDirty            = false;

// Link / limit state
bool     vescOnline      = false;
bool     haveTelemetry   = false;   // a valid packet has been seen since boot
uint8_t  validPktCount   = 0;
bool     tachoPrimed     = false;
uint32_t stoppedSinceMs  = 0;

// ===== Persistent storage (NVS) =====
Preferences prefs;
#define NVS_NAMESPACE   "dfv"
#define K_WHEEL         "wheel"
#define K_POLES         "poles"
#define K_TOTALKM       "totalkm"
#define K_SCREEN        "screen"     // uint8 page 0..2 (was a bool; same NVS type)
#define K_BRIGHT        "bright"
#define K_FLASHHZ       "flashhz"
#define K_MIGRATED      "migrated"
#define K_VMAC          "vmac"
#define K_CAN1          "can1"
#define K_CAN2          "can2"
#define K_BMSMAC        "bmsmac"
#define K_SLIMIT        "slimit"
#define K_LWATT         "lwatt"
#define K_NLSPEED       "nlspeed"
#define K_NLWATT        "nlwatt"

// Legacy EEPROM map, referenced only by migrateFromEeprom()
#define OLD_EEPROM_SIZE         256
#define OLD_ADDR_WHEEL            0
#define OLD_ADDR_POLE             4
#define OLD_ADDR_TOTAL_KM        12
#define OLD_ADDR_SCREEN          24
#define OLD_ADDR_BASE_BRIGHT     28
#define OLD_ADDR_FLASH_HZ        29

// Odometer is flushed every full km, and opportunistically whenever the
// scooter has been standing still for a few seconds.
const float    ODO_SAVE_EACH_KM  = 1.0f;
const uint32_t ODO_PARKED_MS     = 3000;
const float    PARKED_SPEED_KMH  = 0.5f;

// ===== Ride stats (page 2) - reset at every boot =====
const float RIDE_MOVING_KMH = 2.0f;     // ride time counts while faster than this
float    speed_kmh       = 0.0f;
float    max_speed       = 0.0f;
float    battery_power   = 0.0f;
float    max_power       = 0.0f;
float    max_mosfet1 = 0, max_mosfet2 = 0, max_motor1 = 0, max_motor2 = 0;
uint32_t ride_ms         = 0;
int32_t  last_tachometer = 0;

// ===== FUNK button (single / triple / long press) =====
const unsigned long DEBOUNCE_MS           = 40;
const unsigned long LONG_PRESS_MS         = 5000;
const unsigned long MULTI_CLICK_WINDOW_MS = 600;   // same feel as the old firmware

// ===== Display refresh =====
const uint32_t UI_DATA_MS = 100;        // ui_set_data() rate; lv_timer_handler runs every loop

// ===== Link supervision =====
const uint32_t LINK_TIMEOUT_MS = 1000;
const uint32_t BMS_MAX_AGE_MS  = 5000;

// ===== Config mode (Android app over BLE) =====
const uint32_t CONFIG_IDLE_MS   = 120000;   // config mode ends after 2 min without a phone
const uint32_t CONFIG_UPDATE_MS = 1000;     // CONFIG / STATUS read values refresh
uint32_t configIdleSince = 0;
static volatile bool scanBusy = false;

// ===== Limit profile delivery =====
bool     limitDirty          = true;   // a profile needs to reach the VESCs
uint8_t  limitAttempts       = 0;
uint32_t lastLimitSendMs     = 0;
uint32_t lastLimitRefreshMs  = 0;
const uint32_t LIMIT_RETRY_FAST_MS = 250;
const uint32_t LIMIT_RETRY_SLOW_MS = 2000;
const uint32_t LIMIT_REFRESH_MS    = 5000;   // periodic re-assert, cheap insurance

// ===== Forward declarations =====
void toggleConfigMode();
void sendLimitProfile(bool enable);

// ============================================================================
//  Brake light
// ============================================================================
static esp_timer_handle_t brake_timer = nullptr;
static volatile bool brake_pwm_on = false;
static bool flash_running = false;

// "Brake light test" button of the app: flash for a few seconds.
const uint32_t BRAKE_TEST_MS = 3000;
static bool     brakeTest      = false;
static uint32_t brakeTestStart = 0;

static inline uint8_t brightToDuty(int percent) {
  return (uint8_t)map(constrain(percent, 0, 100), 0, 100, 0, 255);
}
static inline void applyBrakeBase() {
  ledcWrite(BRAKE_LIGHT_PIN, brightToDuty(base_bright_percent));
}

void brakeTimerCb(void*) {
  brake_pwm_on = !brake_pwm_on;
  ledcWrite(BRAKE_LIGHT_PIN, brake_pwm_on ? 255 : 0);
}

void startBrakeFlash(uint32_t hz) {
  hz = constrain(hz, (uint32_t)1, (uint32_t)50);
  if (brake_timer) { esp_timer_stop(brake_timer); esp_timer_delete(brake_timer); brake_timer = nullptr; }
  const uint64_t half_period_us = 1000000ULL / (hz * 2ULL);
  esp_timer_create_args_t args = {};
  args.callback        = &brakeTimerCb;
  args.dispatch_method = ESP_TIMER_TASK;
  args.name            = "brake_flash";
  if (esp_timer_create(&args, &brake_timer) == ESP_OK) {
    brake_pwm_on = false;
    ledcWrite(BRAKE_LIGHT_PIN, 0);
    esp_timer_start_periodic(brake_timer, half_period_us);
    flash_running = true;
  }
}

void stopBrakeFlash() {
  if (brake_timer) {
    esp_timer_stop(brake_timer);
    esp_timer_delete(brake_timer);
    brake_timer = nullptr;
  }
  brake_pwm_on  = false;
  flash_running = false;
  applyBrakeBase();
}

// ============================================================================
//  Telemetry validation + limit profile
// ============================================================================
bool isPacketValid(const Telemetry_t& p) {
  if (!isfinite(p.inpVoltage) || p.inpVoltage < 5.0f || p.inpVoltage > 100.0f) return false;
  if (!isfinite(p.rpm)) return false;
  if (!isfinite(p.tempMosfet1) || !isfinite(p.tempMotor1)) return false;
  if (!isfinite(p.tempMosfet2) || !isfinite(p.tempMotor2)) return false;
  if (!isfinite(p.avgInputCurrent1) || !isfinite(p.avgInputCurrent2)) return false;
  return true;
}

// km/h -> electrical RPM with the display's own wheel / pole settings
static float kmhToErpm(float kmh) {
  const float wheelCirc_m = (3.14159265f * (float)wheel_diameter) / 1000.0f;
  return (kmh / 3.6f) / wheelCirc_m * 60.0f * (float)motor_pole_pairs;
}

// Both modes send a max speed and a max power: limit ON its own pair,
// NO LIMIT the other one.
void sendLimitProfile(bool enable) {
  if (!vesc_link_connected()) return;
  const int  kmh  = enable ? speed_limit_kmh : nl_speed_kmh;
  const long watt = enable ? limit_watt      : nl_watt;
  LimitProfile_t p{};
  p.maxErpm = kmhToErpm((float)kmh);
  p.maxWatt = (float)watt;
  vesc_link_send_limit(p);
  Serial.printf("[DISPLAY] sendLimitProfile(%s: %d km/h = %.0f ERPM, %ld W)\n",
                enable ? "LIMIT" : "NO LIMIT", kmh, p.maxErpm, watt);
}

// Marks the limit profile as needing (re)delivery to the VESCs.
static void markLimitDirty() {
  limitDirty      = true;
  limitAttempts   = 0;
  lastLimitSendMs = 0;
}

// ============================================================================
//  Config mode: BLE advertising for the app on/off. The links are not touched.
// ============================================================================
void toggleConfigMode() {
  configMode = !configMode;
  ble_cfg_set_active(configMode);
  if (configMode) {
    configIdleSince = millis();
    ui_overlay("CONFIG MODE", 2000);
  } else {
    if (brakeTest) { brakeTest = false; stopBrakeFlash(); }
    ui_overlay("NORMAL MODE", 2000);
  }
}

// ============================================================================
//  Persistent settings
// ============================================================================
static void saveOdometer(bool force = false) {
  if (!odoDirty && !force) return;
  prefs.putFloat(K_TOTALKM, total_km);
  last_saved_total_km = total_km;
  odoDirty = false;
}

// One-time import of the old EEPROM-emulation sector so an existing odometer
// reading and calibration are not lost when upgrading firmware.
static void migrateFromEeprom() {
  if (prefs.getBool(K_MIGRATED, false)) return;

  Serial.println("[DISPLAY] migrating settings from legacy EEPROM...");
  EEPROM.begin(OLD_EEPROM_SIZE);

  int     w   = EEPROM.readInt(OLD_ADDR_WHEEL);
  int     p   = EEPROM.readInt(OLD_ADDR_POLE);
  float   km  = EEPROM.readFloat(OLD_ADDR_TOTAL_KM);
  uint8_t scr = EEPROM.readByte(OLD_ADDR_SCREEN);
  uint8_t br  = EEPROM.readByte(OLD_ADDR_BASE_BRIGHT);
  uint8_t fhz = EEPROM.readByte(OLD_ADDR_FLASH_HZ);

  if (w >= 150 && w <= 700)          prefs.putInt(K_WHEEL, w);
  if (p >= 1 && p <= 50)             prefs.putInt(K_POLES, p);
  if (isfinite(km) && km >= 0 && km < 1000000.0f) prefs.putFloat(K_TOTALKM, km);
  if (scr <= 1)                      prefs.putUChar(K_SCREEN, scr);
  if (br <= 100)                     prefs.putUChar(K_BRIGHT, br);
  if (fhz >= 1 && fhz <= 50)         prefs.putUChar(K_FLASHHZ, fhz);

  prefs.putBool(K_MIGRATED, true);
  EEPROM.end();
  Serial.printf("[DISPLAY] migration done (odo=%.1f km)\n", isfinite(km) ? km : 0.0f);
}

void loadSettings() {
  prefs.begin(NVS_NAMESPACE, false);
  migrateFromEeprom();

  wheel_diameter   = prefs.getInt(K_WHEEL, DEF_WHEEL_MM);
  motor_pole_pairs = prefs.getInt(K_POLES, DEF_POLE_PAIRS);
  total_km         = prefs.getFloat(K_TOTALKM, 0.0f);
  // putBool() stores a u8, so a value written by the old 2-screen firmware
  // reads back as 0/1 here.
  currentPage      = prefs.getUChar(K_SCREEN, 0);
  base_bright_percent         = prefs.getUChar(K_BRIGHT, DEF_BRIGHT_PCT);
  flash_hz                    = prefs.getUChar(K_FLASHHZ, DEF_FLASH_HZ);
  speed_limit_kmh             = prefs.getUChar(K_SLIMIT, DEF_SPEED_LIMIT);
  limit_watt                  = prefs.getLong(K_LWATT, DEF_LIMIT_WATT);
  nl_speed_kmh                = prefs.getUChar(K_NLSPEED, DEF_NL_SPEED);
  nl_watt                     = prefs.getLong(K_NLWATT, DEF_NL_WATT);

  // Clamp everything, in case a stored value is out of range.
  if (wheel_diameter   < 150 || wheel_diameter   > 700) wheel_diameter   = DEF_WHEEL_MM;
  if (motor_pole_pairs < 1   || motor_pole_pairs > 50)  motor_pole_pairs = DEF_POLE_PAIRS;
  if (!isfinite(total_km) || total_km < 0)              total_km = 0.0f;
  if (currentPage >= UI_PAGE_COUNT)                     currentPage = 0;
  if (base_bright_percent < 0 || base_bright_percent > 100) base_bright_percent = DEF_BRIGHT_PCT;
  if (flash_hz < 1 || flash_hz > 50)                    flash_hz = DEF_FLASH_HZ;
  if (speed_limit_kmh < 5 || speed_limit_kmh > MAX_SPEED_KMH) speed_limit_kmh = DEF_SPEED_LIMIT;
  if (limit_watt < 100 || limit_watt > MAX_WATT)        limit_watt = DEF_LIMIT_WATT;
  if (nl_speed_kmh < 5 || nl_speed_kmh > MAX_SPEED_KMH) nl_speed_kmh = DEF_NL_SPEED;
  if (nl_watt < 100 || nl_watt > MAX_WATT)              nl_watt = DEF_NL_WATT;   // also the old 1.5 MW default

  // Connections
  memset(&vcfg, 0, sizeof vcfg);
  prefs.getString(K_VMAC,  vcfg.mac, sizeof vcfg.mac);
  vcfg.can1 = prefs.getShort(K_CAN1, -1);
  vcfg.can2 = prefs.getShort(K_CAN2, -1);
  prefs.getString(K_BMSMAC, bmsMac, sizeof bmsMac);

  startup_total_km    = total_km;
  last_saved_total_km = total_km;
  odoDirty            = false;
}

// ============================================================================
//  App protocol (the SET payload is the old web form: key=value&...)
// ============================================================================
static String urlDecode(const String& s) {
  String o; o.reserve(s.length());
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '+') o += ' ';
    else if (c == '%' && i + 2 < s.length()) {
      char h[3] = { s[i + 1], s[i + 2], 0 };
      o += (char)strtol(h, nullptr, 16);
      i += 2;
    } else o += c;
  }
  return o;
}

// Matches a key only at a parameter boundary, so "wheel" cannot be found
// inside e.g. "front_wheel". Returns false if the key is absent.
static bool formGet(const String& body, const String& key, String& out) {
  const String needle = key + "=";
  int from = 0;
  while (true) {
    int s = body.indexOf(needle, from);
    if (s < 0) return false;
    if (s == 0 || body.charAt(s - 1) == '&') {
      int vs = s + needle.length();
      int e  = body.indexOf('&', vs);
      if (e < 0) e = body.length();
      out = urlDecode(body.substring(vs, e));
      out.trim();
      return true;
    }
    from = s + 1;
  }
}

// "aa:bb:cc:dd:ee:ff" or "AA-BB-..." -> "AA:BB:CC:DD:EE:FF"; "" stays "" (= none)
static bool normMac(String v, char out[18]) {
  v.trim(); v.toUpperCase(); v.replace("-", ":");
  if (!v.length()) { out[0] = 0; return true; }
  if (v.length() != 17) return false;
  for (int i = 0; i < 17; i++) {
    const char c = v[i];
    if (i % 3 == 2) { if (c != ':') return false; }
    else if (!isxdigit((unsigned char)c)) return false;
  }
  strlcpy(out, v.c_str(), 18);
  return true;
}

static String saveMsg;   // reply to the last SET (address errors are reported)

static void applySettings(const String& body) {
  saveMsg = "Saved!";
  String v;
  bool limitChanged = false, linkChanged = false, bmsChanged = false;

  if (formGet(body, "wheel", v)) { int w = v.toInt(); if (w >= 150 && w <= 700 && w != wheel_diameter) { wheel_diameter = w; prefs.putInt(K_WHEEL, w); limitChanged = true; } }
  if (formGet(body, "pole", v))  { int p = v.toInt(); if (p >= 1 && p <= 50 && p != motor_pole_pairs) { motor_pole_pairs = p; prefs.putInt(K_POLES, p); limitChanged = true; } }
  if (formGet(body, "base_bright", v) && v.length()) {   // empty field: keep (toInt() would give 0)
    int b = v.toInt();
    if (b >= 0 && b <= 100) {
      base_bright_percent = b;
      prefs.putUChar(K_BRIGHT, (uint8_t)b);
      if (!flash_running) applyBrakeBase();
    }
  }
  if (formGet(body, "flash_hz", v)) {
    int f = v.toInt();
    if (f >= 1 && f <= 50) {
      flash_hz = f;
      prefs.putUChar(K_FLASHHZ, (uint8_t)f);
      if (flash_running) startBrakeFlash(flash_hz);
    }
  }
  if (formGet(body, "slimit", v))  { int s = v.toInt();  if (s >= 5 && s <= MAX_SPEED_KMH && s != speed_limit_kmh) { speed_limit_kmh = s; prefs.putUChar(K_SLIMIT, (uint8_t)s); limitChanged = true; } }
  if (formGet(body, "lwatt", v))   { long w = v.toInt(); if (w >= 100 && w <= MAX_WATT && w != limit_watt)         { limit_watt = w; prefs.putLong(K_LWATT, w); limitChanged = true; } }
  if (formGet(body, "nlspeed", v)) { int s = v.toInt();  if (s >= 5 && s <= MAX_SPEED_KMH && s != nl_speed_kmh)    { nl_speed_kmh = s; prefs.putUChar(K_NLSPEED, (uint8_t)s); limitChanged = true; } }
  if (formGet(body, "nlwatt", v))  { long w = v.toInt(); if (w >= 100 && w <= MAX_WATT && w != nl_watt)            { nl_watt = w; prefs.putLong(K_NLWATT, w); limitChanged = true; } }

  // Odometer: only when a value was typed (the field is empty by default)
  if (formGet(body, "odo", v) && v.length()) {
    float km = v.toFloat();
    if (km >= 0 && km < 1000000.0f) {
      startup_total_km = km; trip = 0; total_km = km;
      odoDirty = true; saveOdometer(true);
    }
  }

  // ---- VESC Express ----
  if (formGet(body, "vmac", v)) {
    char m[18];
    if (!normMac(v, m)) saveMsg = "VESC Express address is not valid (AA:BB:CC:DD:EE:FF) - not saved.";
    else if (strcmp(m, vcfg.mac)) { strlcpy(vcfg.mac, m, sizeof vcfg.mac); prefs.putString(K_VMAC, vcfg.mac); linkChanged = true; }
  }
  // an empty CAN field means automatic, not ID 0
  if (formGet(body, "can1", v)) { int c = v.length() ? v.toInt() : -1; if (c >= -1 && c <= 253 && c != vcfg.can1) { vcfg.can1 = c; prefs.putShort(K_CAN1, c); linkChanged = true; } }
  if (formGet(body, "can2", v)) { int c = v.length() ? v.toInt() : -1; if (c >= -1 && c <= 253 && c != vcfg.can2) { vcfg.can2 = c; prefs.putShort(K_CAN2, c); linkChanged = true; } }

  // ---- BMS ----
  if (formGet(body, "bms", v)) {
    char m[18];
    if (!normMac(v, m)) saveMsg = "BMS address is not valid (AA:BB:CC:DD:EE:FF) - not saved.";
    else if (strcmp(m, bmsMac)) { strlcpy(bmsMac, m, sizeof bmsMac); prefs.putString(K_BMSMAC, bmsMac); bmsChanged = true; }
  }

  if (linkChanged)  vesc_link_configure(vcfg);          // reconnects with the new settings
  if (bmsChanged)   bms_set_target(bmsMac);
  if (limitChanged) markLimitDirty();                   // re-assert with the new values
}

// JSON of every setting, same keys as the SET form. Read by the app.
static String jsonStr(const char* s) {
  String o = "\"";
  for (; *s; s++) { if (*s == '"' || *s == '\\') o += '\\'; if ((uint8_t)*s >= 0x20) o += *s; }
  return o + "\"";
}

static String configJson() {
  String j; j.reserve(320);
  j  = "{\"wheel\":"      + String(wheel_diameter);
  j += ",\"pole\":"       + String(motor_pole_pairs);
  j += ",\"base_bright\":"+ String(base_bright_percent);
  j += ",\"flash_hz\":"   + String(flash_hz);
  j += ",\"slimit\":"     + String(speed_limit_kmh);
  j += ",\"lwatt\":"      + String(limit_watt);
  j += ",\"nlspeed\":"    + String(nl_speed_kmh);
  j += ",\"nlwatt\":"     + String(nl_watt);
  j += ",\"odo\":"        + String(total_km, 1);
  j += ",\"vmac\":"       + jsonStr(vcfg.mac);
  j += ",\"can1\":"       + String(vcfg.can1);
  j += ",\"can2\":"       + String(vcfg.can2);
  j += ",\"bms\":"        + jsonStr(bmsMac);
  j += ",\"limit_on\":"   + String(limitActive ? 1 : 0);
  return j + "}";
}

static String statusJson() {
  return "{\"vesc\":" + vesc_link_status_json() + ",\"bms\":" + bms_status_json() +
         ",\"scan\":" + (scanBusy ? "1" : "0") + "}";
}

static void refreshAppValues() {
  if (ESP.getMaxAllocHeap() < 4096) return;     // the JSON strings need heap
  ble_cfg_update(configJson(), statusJson());
}

// Bluetooth scan in its own task: it blocks for 5 s (longer if a link is just
// trying to connect), loop() must keep the gauge and the button running.
static void scanDev(const String &json) {
  ble_cfg_notify_cmd(json);
  vTaskDelay(pdMS_TO_TICKS(15));              // do not flood the notify buffers
}
static void scanTask(void*) {
  const int n = ble_scan(5000, scanDev);
  ble_cfg_notify_cmd("{\"scan_end\":" + String(n) + "}");
  scanBusy = false;
  vTaskDelete(nullptr);
}

static void handleAppCommand(const String& cmd) {
  Serial.printf("[CFG] cmd '%s'\n", cmd.c_str());
  if (cmd == "scan") {
    if (scanBusy) { ble_cfg_notify_cmd("{\"err\":\"scan already running\"}"); return; }
    scanBusy = true;
    if (xTaskCreatePinnedToCore(scanTask, "ble_scan", 6144, nullptr, 1, nullptr, 0) != pdPASS) {
      scanBusy = false;
      ble_cfg_notify_cmd("{\"err\":\"no memory for the scan\"}");
    }
  } else if (cmd == "brake_test") {
    startBrakeFlash(flash_hz);                 // loop() ends it after BRAKE_TEST_MS
    brakeTest      = true;
    brakeTestStart = millis();
    ble_cfg_notify_cmd("{\"ok\":\"flashing 3 s\"}");
  } else if (cmd == "reset_odo") {
    startup_total_km = 0; trip = 0; total_km = 0; last_saved_total_km = 0;
    odoDirty = false;
    prefs.putFloat(K_TOTALKM, 0.0f);
    ble_cfg_notify_cmd("{\"ok\":\"Odometer reset\"}");
  } else {
    ble_cfg_notify_cmd("{\"err\":\"unknown command\"}");
  }
}

// loop(): app requests, config-mode timeout, read values.
static void serviceConfig(uint32_t now) {
  if (!configMode) return;

  const bool phone = ble_cfg_phone_connected();
  if (phone) configIdleSince = now;
  else if ((uint32_t)(now - configIdleSince) >= CONFIG_IDLE_MS) { toggleConfigMode(); return; }

  bool changed = false;
  String in;
  if (ble_cfg_take_set(in)) {
    applySettings(in);
    ble_cfg_reply_set(saveMsg);
    changed = true;
  }
  if (ble_cfg_take_cmd(in)) {
    in.trim();
    handleAppCommand(in);
    changed = true;
  }

  static uint32_t lastUpd = 0;
  static bool     wasPhone = false;
  if (changed || (phone && !wasPhone) || (phone && now - lastUpd >= CONFIG_UPDATE_MS)) {
    lastUpd = now;
    refreshAppValues();
  }
  wasPhone = phone;
}

// ============================================================================
//  Setup
// ============================================================================
void setup() {
  Serial.begin(115200);
  delay(50);
  Serial.println("\n===== DISPLAY BOOT =====");

  pinMode(FUNK_BUTTON_PIN, INPUT_PULLUP);  // GPIO4
  pinMode(BUTTON_PIN_16,   INPUT_PULLUP);  // GPIO16 - reserved
  pinMode(BUTTON_PIN_17,   INPUT_PULLUP);  // GPIO17 - reserved

  pinMode(BRAKE_LIGHT_PIN, OUTPUT);
  ledcAttach(BRAKE_LIGHT_PIN, 5000, 8);
  ledcWrite(BRAKE_LIGHT_PIN, 0);

  loadSettings();

  // Policy: the limit is always ON after a power cycle. It is not stored,
  // so there is nothing to read back and nothing to write here.
  limitActive = true;

  applyBrakeBase();

  // UI first: its DMA draw buffers must be allocated before BLE
  // fragment the internal heap.
  ui_init(currentPage);
  Serial.print("[BOOT] after UI:    "); ui_print_mem();

  NimBLEDevice::init("DFV Display");       // BLE: links (client) + app (server)
  NimBLEDevice::setMTU(247);
  ble_cfg_begin();                         // GATT table before any connection
  vesc_link_begin(vcfg);
  bms_begin(bmsMac);
  vesc_link_set_enabled(true);
  bms_set_enabled(true);
  delay(300);
  Serial.print("[BOOT] after radio: "); ui_print_mem();
  markLimitDirty();

  if (!vcfg.mac[0]) ui_overlay("SETUP 3X CLICK", 4000);

  Serial.printf("[DISPLAY] wheel=%dmm poles=%d odo=%.1fkm bright=%d%% flash=%dHz page=%u\n",
                wheel_diameter, motor_pole_pairs, total_km, base_bright_percent, flash_hz, currentPage);
  Serial.printf("[DISPLAY] limit %d km/h %ld W, no limit %d km/h %ld W\n",
                speed_limit_kmh, limit_watt, nl_speed_kmh, nl_watt);
  Serial.printf("[DISPLAY] VESC Express BLE '%s' CAN %d/%d, BMS BLE '%s'\n",
                vcfg.mac, vcfg.can1, vcfg.can2, bmsMac);
}

// ============================================================================
//  Button handling
// ============================================================================
static void handleButton(unsigned long now) {
  static bool          rawLast       = HIGH;
  static bool          stableState   = HIGH;
  static unsigned long lastRawChange = 0;
  static unsigned long pressStart    = 0;
  static bool          longFired     = false;
  static uint8_t       clickCount    = 0;
  static unsigned long lastClickTime = 0;

  bool raw = digitalRead(FUNK_BUTTON_PIN);   // HIGH = idle (pull-up), LOW = pressed
  if (raw != rawLast) { rawLast = raw; lastRawChange = now; }

  if ((now - lastRawChange) >= DEBOUNCE_MS && raw != stableState) {
    stableState = raw;
    if (stableState == LOW) {
      pressStart = now;
      longFired  = false;
    } else {
      if (!longFired) {
        clickCount++;
        lastClickTime = now;
      }
      longFired  = false;
      pressStart = 0;
    }
  }

  // Long press: toggle the speed/current limit, immediately at 5 s.
  if (stableState == LOW && pressStart && !longFired && (now - pressStart) >= LONG_PRESS_MS) {
    longFired  = true;
    clickCount = 0;

    limitActive = !limitActive;
    markLimitDirty();
    Serial.printf("[DISPLAY] limit -> %s\n", limitActive ? "ON" : "OFF");
  }

  // Resolve the click gesture once the multi-click window closes.
  if (clickCount > 0 && (now - lastClickTime) > MULTI_CLICK_WINDOW_MS) {
    uint8_t clicks = clickCount;
    clickCount = 0;

    if (clicks >= 3) {
      toggleConfigMode();
    } else if (clicks == 1) {
      ui_next_page();                      // in standby: battery <-> BMS page
      if (!ui_standby()) {
        currentPage = ui_current_page();
        prefs.putUChar(K_SCREEN, currentPage);
      }
    }
    // A double click is intentionally ignored (free for future use).
  }
}

// ============================================================================
//  Telemetry processing (rxPkt holds the new packet). Returns false for an
//  invalid packet: it does not count as a sign of life from the VESC.
// ============================================================================
static bool processPacket() {
  if (isPacketValid(rxPkt)) {
    if (validPktCount < 255) validPktCount++;
  } else {
    validPktCount = 0;
    return false;                 // do not feed garbage into speed/odometer
  }
  haveTelemetry = true;

  if (!vescOnline && validPktCount >= 3) {
    vescOnline = true;
    Serial.println("[DISPLAY] VESC ONLINE");
    markLimitDirty();
  }

  const float wheelCirc_m = (3.14159265f * (float)wheel_diameter) / 1000.0f;
  const float wheel_rpm   = rxPkt.rpm / (float)motor_pole_pairs;
  speed_kmh               = wheel_rpm * (wheelCirc_m / 60.0f) * 3.6f;

  // Odometer. The first sample after boot (or after a link drop) only
  // establishes the reference, it must never be counted as distance.
  if (!tachoPrimed) {
    last_tachometer = rxPkt.tachometer;
    tachoPrimed = true;
  } else {
    int32_t delta_tacho = rxPkt.tachometer - last_tachometer;
    last_tachometer     = rxPkt.tachometer;
    float delta_km = ((float)delta_tacho / ((float)motor_pole_pairs * 6.0f)) * (wheelCirc_m / 1000.0f);
    // At 100 km/h a 10 Hz packet is ~0.003 km, so anything above 0.5 km is a
    // VESC counter reset or a dropped stretch of packets - resync, do not add.
    if (isfinite(delta_km) && fabsf(delta_km) < 0.5f) {
      trip     += delta_km;
      total_km  = startup_total_km + trip;
      odoDirty  = true;
    }
  }

  battery_power = (rxPkt.avgInputCurrent1 + rxPkt.avgInputCurrent2) * rxPkt.inpVoltage;

  const bool braking = (battery_power < -50.0f);
  if (braking) {
    if (!flash_running) startBrakeFlash(flash_hz);
  } else {
    if (flash_running) stopBrakeFlash();
    else               applyBrakeBase();
  }

  // Ride-stat peaks only count once the link is confirmed.
  if (vescOnline) {
    if (speed_kmh         > max_speed)   max_speed   = speed_kmh;
    if (!bmsFresh && battery_power > max_power) max_power = battery_power;   // BMS has priority
    if (rxPkt.tempMosfet1 > max_mosfet1) max_mosfet1 = rxPkt.tempMosfet1;
    if (rxPkt.tempMosfet2 > max_mosfet2) max_mosfet2 = rxPkt.tempMosfet2;
    if (rxPkt.tempMotor1  > max_motor1)  max_motor1  = rxPkt.tempMotor1;
    if (rxPkt.tempMotor2  > max_motor2)  max_motor2  = rxPkt.tempMotor2;
  }
  return true;
}

// Called when no valid packet has arrived for LINK_TIMEOUT_MS.
static void onLinkLost() {
  Serial.println("[DISPLAY] LINK LOST");
  vescOnline    = false;
  validPktCount = 0;
  tachoPrimed   = false;          // next packet re-primes instead of jumping
  speed_kmh     = 0.0f;           // never show a frozen speed
  battery_power = 0.0f;
  markLimitDirty();               // the VESCs may have rebooted unlimited

  if (flash_running) stopBrakeFlash();
  else               applyBrakeBase();

  saveOdometer();
}

// ============================================================================
//  Limit delivery (retry until every VESC ACKs, then refresh periodically)
// ============================================================================
static void serviceLimitProfile(uint32_t now) {
  if (!vesc_link_connected() || !vescOnline) return;

  bool ok;
  if (vesc_link_limit_result(&ok)) {
    if (ok && limitDirty) {
      limitDirty = false;
      lastLimitRefreshMs = now;
      Serial.printf("[DISPLAY] limit profile ACKed after %u attempt(s)\n", limitAttempts);
    }
  }

  if (limitDirty) {
    uint32_t interval = (limitAttempts < 10) ? LIMIT_RETRY_FAST_MS : LIMIT_RETRY_SLOW_MS;
    if (now - lastLimitSendMs >= interval) {
      lastLimitSendMs = now;
      if (limitAttempts < 255) limitAttempts++;
      sendLimitProfile(limitActive);
    }
    return;
  }

  // Periodic re-assert so a VESC that restarts quietly still gets the profile.
  if (now - lastLimitRefreshMs >= LIMIT_REFRESH_MS) {
    lastLimitRefreshMs = now;
    sendLimitProfile(limitActive);
  }
}

// ============================================================================
//  UI feed (loop() only)
// ============================================================================
static void pushUi(uint32_t now) {
  static ui_data_t d;            // static: keeps the struct off the loop stack
  const BmsData_t &b = bmsNow;

  d.have_telemetry = haveTelemetry;
  d.link_up        = vescOnline;
  d.limit_active   = limitActive;
  d.speed_kmh      = speed_kmh;
  d.power_w        = battery_power;
  // BMS first (its current is + charge / - discharge, the UI wants + discharge)
  d.volts          = bmsFresh ? b.pack_v     : rxPkt.inpVoltage;
  d.current_a      = bmsFresh ? -b.current_a : rxPkt.avgInputCurrent1 + rxPkt.avgInputCurrent2;
  d.temp_vesc1     = rxPkt.tempMosfet1;
  d.temp_vesc2     = rxPkt.tempMosfet2;
  d.temp_hub1      = rxPkt.tempMotor1;
  d.temp_hub2      = rxPkt.tempMotor2;
  d.odo_km         = total_km;
  d.trip_km        = trip;

  d.ride_s         = ride_ms / 1000;
  d.peak_speed_kmh = max_speed;
  d.peak_power_w   = max_power;
  d.peak_vesc1     = max_mosfet1;
  d.peak_vesc2     = max_mosfet2;
  d.peak_hub1      = max_motor1;
  d.peak_hub2      = max_motor2;

  d.bms_valid      = bmsFresh;
  d.cell_count     = b.cells > UI_CELL_COUNT ? UI_CELL_COUNT : b.cells;
  for (int i = 0; i < UI_CELL_COUNT; i++) d.cell_mv[i] = b.cell_mv[i];
  d.pack_temp_c    = b.temp_c;
  d.soc_pct        = (d.bms_valid && b.soc >= 0 && b.soc <= 100) ? b.soc : -1;

  // Charging + time to full from the BMS' own capacity counters. The estimate
  // assumes the present current, so it runs a little long near the end
  // (constant-voltage phase, falling current).
  d.charging       = bmsFresh && b.current_a > CHARGE_MIN_A;
  d.full_in_min    = NAN;
  if (d.charging && b.full_ah > 0.0f && b.remain_ah >= 0.0f) {
    const float missing = b.full_ah - b.remain_ah;
    d.full_in_min = missing > 0.0f ? missing / b.current_a * 60.0f : 0.0f;
  }

  // Standby: VESC gone for STANDBY_AFTER_MS while the BMS still answers
  // (key on but VESC off, or charging). Without a BMS nothing changes.
  static uint32_t vescSeenMs = 0;
  if (vescOnline) vescSeenMs = now;
  ui_set_standby(bmsFresh && !vescOnline &&
                 (uint32_t)(now - vescSeenMs) >= STANDBY_AFTER_MS);

  ui_set_data(&d);
}

// ============================================================================
//  Loop
// ============================================================================
void loop() {
  const uint32_t now = millis();

  handleButton(now);

  // ---- Phone app (config mode) ----
  serviceConfig(now);

  // ---- Brake light test (app) ----
  if (brakeTest && (uint32_t)(now - brakeTestStart) >= BRAKE_TEST_MS) {
    brakeTest = false;
    stopBrakeFlash();
  }

  // ---- BMS: freshness + peak power from the BMS' own V x I ----
  {
    static uint32_t lastBmsMs = 0;
    bmsFresh = bms_get(&bmsNow, BMS_MAX_AGE_MS);
    if (bmsFresh && bmsNow.ms != lastBmsMs) {
      lastBmsMs = bmsNow.ms;
      const float p = -bmsNow.current_a * bmsNow.pack_v;      // + = discharge
      if (isfinite(p) && p > max_power) max_power = p;
    }
  }

  // ---- VESC telemetry ----
  if (vesc_link_poll(&rxPkt) && processPacket()) lastPktMs = now;   // valid packets only
  {
    static bool linkWasUp = false;
    const bool linkUp = (lastPktMs != 0) && ((uint32_t)(now - lastPktMs) < LINK_TIMEOUT_MS);
    if (linkWasUp && !linkUp) onLinkLost();
    linkWasUp = linkUp;
  }
  serviceLimitProfile(now);

  // ---- Ride time: counts while moving ----
  static uint32_t lastRideTick = now;
  if (vescOnline && speed_kmh > RIDE_MOVING_KMH) ride_ms += now - lastRideTick;
  lastRideTick = now;

  // ---- Odometer persistence ----
  if (odoDirty) {
    if (total_km - last_saved_total_km >= ODO_SAVE_EACH_KM) {
      saveOdometer();
    } else if (fabsf(speed_kmh) < PARKED_SPEED_KMH) {
      if (stoppedSinceMs == 0) stoppedSinceMs = now;
      else if (now - stoppedSinceMs >= ODO_PARKED_MS) saveOdometer();
    } else {
      stoppedSinceMs = 0;
    }
  } else {
    stoppedSinceMs = 0;
  }

  // ---- Display ----
  static uint32_t lastUiData = 0;
  if (now - lastUiData >= UI_DATA_MS) {
    lastUiData = now;
    pushUi(now);
  }
  ui_tick();                     // every pass: animations, page slides, flushing

  // ---- Debug ----
  static uint32_t lastDebug = 0;
  if (now - lastDebug >= 3000) {
    lastDebug = now;
    Serial.println("[DISPLAY] --- VESC status ---");
    Serial.printf("VESC1 TempMosfet=%.1f  TempMotor=%.1f\n", rxPkt.tempMosfet1, rxPkt.tempMotor1);
    Serial.printf("VESC2 TempMosfet=%.1f  TempMotor=%.1f\n", rxPkt.tempMosfet2, rxPkt.tempMotor2);
    Serial.printf("Voltage=%.1f V, Speed=%.1f km/h, Power=%.0f W\n", rxPkt.inpVoltage, speed_kmh, battery_power);
    Serial.printf("online=%d valid=%u limit=%s dirty=%d attempts=%u odo=%.2f page=%u config=%d phone=%d\n",
                  vescOnline, validPktCount, limitActive ? "ON" : "OFF",
                  limitDirty, limitAttempts, total_km, currentPage,
                  configMode, ble_cfg_phone_connected());
    ui_print_mem();
    if (ESP.getMaxAllocHeap() > 8192)        // the JSON strings need heap
      Serial.printf("vesc: %s\nbms:  %s\n", vesc_link_status_json().c_str(), bms_status_json().c_str());
  }
}
