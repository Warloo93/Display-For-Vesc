// ============================================================================
//  bms_jbd.cpp - see bms_jbd.h
//  ---------------------------------------------------------------------------
//  Request:  DD A5 <reg> 00 <chk_hi> <chk_lo> 77     chk = 0x10000 - (reg + len)
//  Response: DD <reg> <status> <len> <data...> <chk_hi> <chk_lo> 77
//            chk = 0x10000 - sum(status, len, data); arrives split over
//            several 20-byte notifications.
// ============================================================================
#include "bms_jbd.h"
#include <NimBLEDevice.h>

#define POLL_MS          500     // basic info (voltage, current, SoC, temps)
#define CELL_EVERY         4     // cell voltages every 4th poll = 2 s
#define CONNECT_MS      5000
#define RETRY_MS        3000

static const NimBLEUUID UUID_SVC((uint16_t)0xFF00), UUID_RX((uint16_t)0xFF01), UUID_TX((uint16_t)0xFF02);
static const NimBLEUUID UUID_NUS("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");   // VESC Express (scan label only)

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static char     tMac[18] = "";
static volatile bool targetChanged = false;
static volatile bool enabled = false;
static volatile bool connected = false;
static char     stMsg[48] = "idle";

static BmsData_t data;          // published (mux)
static BmsData_t work;          // assembled by the notify callback
static bool      haveBasic = false, haveCells = false;

// ---- frame assembly (NimBLE host task) ----
static uint8_t  fr[128];
static size_t   frn = 0;

static void setMsg(const char *m) { portENTER_CRITICAL(&mux); strlcpy(stMsg, m, sizeof stMsg); portEXIT_CRITICAL(&mux); }
static uint16_t u16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

static void parseFrame(const uint8_t *f, size_t n)
{
    const uint8_t reg = f[1], status = f[2], len = f[3];
    if (status != 0 || n != (size_t)len + 7) return;
    uint16_t sum = 0;
    for (size_t i = 2; i < 4 + (size_t)len; i++) sum += f[i];
    if ((uint16_t)(0x10000 - sum) != u16(f + 4 + len)) return;
    const uint8_t *d = f + 4;

    if (reg == 0x03 && len >= 23) {
        work.pack_v    = u16(d + 0) / 100.0f;
        // bit 7 of the FET byte marks high-current boards that count in 100 mA
        work.current_a = (int16_t)u16(d + 2) * ((d[20] & 0x80) ? 0.1f : 0.01f);
        work.remain_ah = u16(d + 4) / 100.0f;            // 10 mAh units
        work.full_ah   = u16(d + 6) / 100.0f;
        work.soc       = (int8_t)d[19];
        const uint8_t ntc = d[22];
        float t = 0; int k = 0;
        for (uint8_t i = 0; i < ntc && 23 + 2 * i + 1 < len; i++, k++)
            t += (u16(d + 23 + 2 * i) - 2731) / 10.0f;
        work.temp_c = k ? t / k : NAN;
        haveBasic = true;
    } else if (reg == 0x04) {
        uint8_t c = len / 2;
        if (c > BMS_MAX_CELLS) c = BMS_MAX_CELLS;
        for (uint8_t i = 0; i < c; i++) work.cell_mv[i] = u16(d + 2 * i);
        work.cells = c;
        haveCells = true;
    } else {
        return;
    }
    if (haveBasic && haveCells) {
        work.ms = millis();
        portENTER_CRITICAL(&mux);
        data = work;
        portEXIT_CRITICAL(&mux);
    }
}

static void onNotify(NimBLERemoteCharacteristic *, uint8_t *p, size_t n, bool)
{
    for (size_t i = 0; i < n; i++) {
        const uint8_t b = p[i];
        if (frn == 0 && b != 0xDD) continue;                 // wait for a start byte
        if (frn >= sizeof fr) { frn = 0; continue; }
        fr[frn++] = b;
        if (frn >= 4 && frn == (size_t)fr[3] + 7) {
            if (fr[frn - 1] == 0x77) parseFrame(fr, frn);
            frn = 0;
        }
    }
}

static bool writeReq(NimBLERemoteCharacteristic *tx, uint8_t reg)
{
    const uint16_t chk = (uint16_t)(0x10000 - reg);
    const uint8_t q[7] = { 0xDD, 0xA5, reg, 0x00, (uint8_t)(chk >> 8), (uint8_t)chk, 0x77 };
    return tx->writeValue(q, sizeof q, !tx->canWriteNoResponse());
}

static volatile bool idle = true;

// NimBLE runs one connection attempt at a time: the BMS, the VESC link and
// the config-page scan take turns through this lock.
SemaphoreHandle_t ble_connect_lock(void)
{
    static SemaphoreHandle_t m = xSemaphoreCreateMutex();
    return m;
}

// Stored MACs carry no address type: try public first, then random, and
// remember the one that worked. While the BMS is out of reach every attempt
// holds the shared lock for CONNECT_MS, so trying both types each time would
// keep the VESC link waiting twice as long.
#define ADDR_UNKNOWN 0xFF
static uint8_t addrType = ADDR_UNKNOWN;          // task only

static bool ble_connect_any(NimBLEClient *c, const char *mac)
{
    xSemaphoreTake(ble_connect_lock(), portMAX_DELAY);
    bool ok;
    if (addrType != ADDR_UNKNOWN) {
        ok = c->connect(NimBLEAddress(std::string(mac), addrType));
    } else {
        ok = c->connect(NimBLEAddress(std::string(mac), BLE_ADDR_PUBLIC));
        if (ok) addrType = BLE_ADDR_PUBLIC;
        else if ((ok = c->connect(NimBLEAddress(std::string(mac), BLE_ADDR_RANDOM)))) addrType = BLE_ADDR_RANDOM;
    }
    xSemaphoreGive(ble_connect_lock());
    return ok;
}

static void task(void *)
{
    NimBLEClient *cl = nullptr;
    NimBLERemoteCharacteristic *tx = nullptr;
    uint32_t lastPoll = 0;
    uint8_t  pollN = 0;

    for (;;) {
        portENTER_CRITICAL(&mux);
        const bool en = enabled, changed = targetChanged;
        targetChanged = false;
        char mac[18]; strlcpy(mac, tMac, sizeof mac);
        portEXIT_CRITICAL(&mux);

        if (!en || changed || !mac[0]) {
            if (cl) {                            // release everything NimBLE owns
                if (cl->isConnected()) cl->disconnect();
                NimBLEDevice::deleteClient(cl);
                cl = nullptr;
            }
            connected = false; tx = nullptr;
            if (changed) addrType = ADDR_UNKNOWN;        // another BMS
            idle = true;
            setMsg(!mac[0] ? "no BMS address set" : (!en ? "paused" : "reconnecting"));
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        idle = false;

        if (!cl) {
            cl = NimBLEDevice::createClient();
            cl->setConnectTimeout(CONNECT_MS);
        }
        if (!cl->isConnected()) {
            connected = false; tx = nullptr;
            setMsg("connecting");
            if (!ble_connect_any(cl, mac)) {
                setMsg("BMS not found");
                vTaskDelay(pdMS_TO_TICKS(RETRY_MS));
                continue;
            }
            NimBLERemoteService *s = cl->getService(UUID_SVC);
            NimBLERemoteCharacteristic *rx = s ? s->getCharacteristic(UUID_RX) : nullptr;
            tx = s ? s->getCharacteristic(UUID_TX) : nullptr;
            if (!rx || !tx || !rx->subscribe(true, onNotify)) {
                setMsg("not a JBD BMS (no FF00 service)");
                cl->disconnect();
                tx = nullptr;
                vTaskDelay(pdMS_TO_TICKS(RETRY_MS));
                continue;
            }
            frn = 0; haveBasic = haveCells = false;
            connected = true;
            setMsg("connected");
        }

        if (millis() - lastPoll >= POLL_MS) {
            lastPoll = millis();
            writeReq(tx, 0x03);
            if (++pollN >= CELL_EVERY) {
                pollN = 0;
                vTaskDelay(pdMS_TO_TICKS(200));    // let the first answer finish
                writeReq(tx, 0x04);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void bms_begin(const char *mac)
{
    strlcpy(tMac, mac ? mac : "", sizeof tMac);
    data.soc = -1;
    xTaskCreatePinnedToCore(task, "bms_jbd", 6144, NULL, 2, NULL, 0);
}

void bms_set_target(const char *mac)
{
    portENTER_CRITICAL(&mux);
    strlcpy(tMac, mac ? mac : "", sizeof tMac);
    targetChanged = true;
    portEXIT_CRITICAL(&mux);
}

void bms_set_enabled(bool en) { enabled = en; }
bool bms_idle(void) { return idle; }

bool bms_get(BmsData_t *out, uint32_t max_age_ms)
{
    portENTER_CRITICAL(&mux);
    *out = data;
    portEXIT_CRITICAL(&mux);
    return out->ms != 0 && (millis() - out->ms) < max_age_ms;
}

String bms_status_json(void)
{
    char msg[48];
    portENTER_CRITICAL(&mux);
    strlcpy(msg, stMsg, sizeof msg);
    const uint8_t cells = data.cells;
    portEXIT_CRITICAL(&mux);
    return String("{\"msg\":\"") + msg + "\",\"up\":" + (connected ? "true" : "false") +
           ",\"cells\":" + cells + "}";
}

static String jsonEsc(const std::string &s)
{
    String o;
    for (char ch : s) {
        if (ch == '"' || ch == '\\') { o += '\\'; o += ch; }
        else if ((uint8_t)ch >= 0x20) o += ch;
    }
    return o;
}

// Blocking scan for the phone app. The links stay up: the scan only waits for
// a connection attempt in progress (shared lock), not for the connections.
// onDev gets one JSON object per device:
//   j = advertises the JBD service, v = advertises the VESC Express UART service.
int ble_scan(uint32_t ms, void (*onDev)(const String &json))
{
    xSemaphoreTake(ble_connect_lock(), portMAX_DELAY);
    NimBLEScan *sc = NimBLEDevice::getScan();
    sc->setActiveScan(true);
    sc->setInterval(100);
    sc->setWindow(50);          // half of the air time stays for the open connections
    NimBLEScanResults res = sc->getResults(ms, false);
    const int count = res.getCount();
    for (int i = 0; i < count; i++) {
        const NimBLEAdvertisedDevice *d = res.getDevice(i);
        String name = jsonEsc(d->getName());
        if (name.length() > 40) name = name.substring(0, 40);
        onDev("{\"n\":\"" + name + "\",\"a\":\"" + String(d->getAddress().toString().c_str()) +
              "\",\"r\":" + String(d->getRSSI()) +
              ",\"j\":" + (d->isAdvertisingService(UUID_SVC) ? "1" : "0") +
              ",\"v\":" + (d->isAdvertisingService(UUID_NUS) ? "1" : "0") + "}");
    }
    sc->clearResults();
    xSemaphoreGive(ble_connect_lock());
    return count;
}
