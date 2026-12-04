// ============================================================================
//  vesc_link.cpp - see vesc_link.h
//  ---------------------------------------------------------------------------
//  Transport: Bluetooth LE to the VESC Express (Nordic UART service, as in
//  vesc_express/main/comm_ble.c): write 6E400002, notify 6E400003. The byte
//  stream carries ordinary VESC packets.
//
//  VESC packet framing:  0x02 len  payload  crc16  0x03       (len < 256)
//                        0x03 lenH lenL payload crc16 0x03
//  crc16 = CRC-16/XMODEM over the payload, big-endian.
//  All multi-byte values are big-endian.
// ============================================================================
#include "vesc_link.h"
#include "bms_jbd.h"          // ble_connect_lock()
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <math.h>

// ---- VESC command IDs (datatypes.h, firmware 5.x / 6.x) ----
#define COMM_FW_VERSION        0
#define COMM_GET_VALUES        4
#define COMM_FORWARD_CAN      34
#define COMM_SET_MCCONF_TEMP  48
#define COMM_PING_CAN         62
#define COMM_GET_MCCONF_TEMP  91       // fw 5.3+; older firmware simply does not answer

#define HW_TYPE_VESC           0     // motor controller (Express reports 2 = custom module)

// ---- timings, tuned for a fast comeback after the VESC is switched on ----
#define POLL_MS            100
#define RX_SILENCE_MS     2000       // no bytes at all -> drop the link and reconnect
#define CONNECT_MS        3000       // one connection attempt (Express advertises every ~0.1 s)
#define RETRY_MS           300       // pause between attempts (lets the BMS task in)
#define REDETECT_MS       2000
#define SUPERVISION_10MS   200       // link loss detected after 2 s of silence (BLE default 4-6 s)
#define ACK_TIMEOUT_MS     250
#define VESC2_STALE_MS     600

// ---------------------------------------------------------------------------
//  Shared state (task <-> loop), guarded by mux
// ---------------------------------------------------------------------------
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static VescLinkConfig_t cfg;
static volatile bool    cfgChanged = false;
static volatile bool    enabled    = false;

static Telemetry_t   outPkt;
static volatile bool    outNew     = false;
static volatile bool    linkUp     = false;     // BLE + at least VESC 1 known
static volatile bool    idle       = true;      // task holds no NimBLE objects

static LimitProfile_t   limReq;
static volatile uint32_t limReqGen = 0;
static volatile bool    limResReady = false, limResOk = false;

static char  stMsg[64]   = "idle";
static char  stFound[240] = "";
static int16_t stIds[2]  = { -1, -1 };

static void setMsg(const char *m) { portENTER_CRITICAL(&mux); strlcpy(stMsg, m, sizeof stMsg); portEXIT_CRITICAL(&mux); }

// ---------------------------------------------------------------------------
//  Task-private state
// ---------------------------------------------------------------------------
static const NimBLEUUID UUID_NUS_SVC("6E400001-B5A3-F393-E0A9-E50E24DCCA9E");
static const NimBLEUUID UUID_NUS_RX ("6E400002-B5A3-F393-E0A9-E50E24DCCA9E");   // we write
static const NimBLEUUID UUID_NUS_TX ("6E400003-B5A3-F393-E0A9-E50E24DCCA9E");   // it notifies

static NimBLEClient               *cl  = nullptr;
static NimBLERemoteCharacteristic *wch = nullptr;

// Notifications arrive in the NimBLE host task -> small ring buffer -> our task.
static portMUX_TYPE rbMux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t      rb[1024];
static volatile uint16_t rbHead = 0, rbTail = 0;

static void onNotify(NimBLERemoteCharacteristic *, uint8_t *d, size_t n, bool)
{
    portENTER_CRITICAL(&rbMux);
    for (size_t i = 0; i < n; i++) {
        const uint16_t nx = (rbHead + 1) % sizeof rb;
        if (nx == rbTail) break;                 // full: drop, the parser resyncs
        rb[rbHead] = d[i];
        rbHead = nx;
    }
    portEXIT_CRITICAL(&rbMux);
}

static bool bleUp(void) { return cl && cl->isConnected() && wch; }

static uint8_t    rxb[600];
static size_t     rxn = 0;
static uint32_t   lastRxMs = 0;
static int16_t    ids[2] = { -1, -1 };
static uint32_t   seq = 0;

typedef struct { float tfet, tmot, iin, rpm, vin; int32_t tacho, tachoAbs; uint32_t ms; bool have; } vesc_vals_t;
static vesc_vals_t vv[2];
static uint32_t rxCnt[2] = { 0, 0 }, rxOther = 0;   // GET_VALUES replies (debug, written by the task only)

// Each VESC's own limits, read with COMM_GET_MCCONF_TEMP. "No limit" restores
// exactly these, so the display never overwrites what is configured in VESC
// Tool. Kept per CAN ID. `touched` = this VESC has ACKed a profile from us: from
// then on it may hold our temporary limit, so it is never read (again).
typedef struct { int16_t id; bool valid, touched; float minScale, maxScale, minErpm, maxErpm, minDuty, maxDuty, wattMin, wattMax; } vesc_lim_t;
static vesc_lim_t orig[2] = { { -1 }, { -1 } };

// ---------------------------------------------------------------------------
//  Remembered details (NVS namespace "vlink2"), so a reconnect skips the slow
//  parts: the address type that worked (no failed 3 s attempt with the wrong
//  one) and the CAN IDs (no 2.5 s COMM_PING_CAN walk over every ID).
// ---------------------------------------------------------------------------
typedef struct {
    char    mac[18];
    uint8_t atype;        // 0 unknown, 1 public, 2 random
    int16_t id0, id1;     // CAN IDs found by the last full scan
} link_cache_t;
static link_cache_t nv;
static Preferences  nvp;

static void cacheLoad(void)
{
    memset(&nv, 0, sizeof nv);
    nv.id0 = nv.id1 = -1;
    nvp.begin("vlink2", false);
    if (nvp.isKey("c")) nvp.remove("c");              // written by the old detection: scan once more
    if (nvp.getBytesLength("c2") == sizeof nv) nvp.getBytes("c2", &nv, sizeof nv);
}

static void cacheSave(const link_cache_t &n)
{
    if (memcmp(&n, &nv, sizeof nv) == 0) return;      // flash is written only on change
    nv = n;
    nvp.putBytes("c2", &nv, sizeof nv);
}

// Connect by MAC: the remembered address type first, then the other one.
static bool bleConnect(NimBLEClient *c, const char *mac)
{
    if (strcmp(nv.mac, mac) != 0) {                   // another Express: forget everything
        link_cache_t n; memset(&n, 0, sizeof n);
        strlcpy(n.mac, mac, sizeof n.mac); n.id0 = n.id1 = -1;
        cacheSave(n);
    }
    const uint8_t first = nv.atype == 2 ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
    const uint8_t other = first == BLE_ADDR_PUBLIC ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
    xSemaphoreTake(ble_connect_lock(), portMAX_DELAY);
    uint8_t used = first;
    bool ok = c->connect(NimBLEAddress(std::string(mac), first));
    if (!ok && nv.atype == 0) { used = other; ok = c->connect(NimBLEAddress(std::string(mac), other)); }
    xSemaphoreGive(ble_connect_lock());
    if (ok) {
        link_cache_t n = nv;
        n.atype = used == BLE_ADDR_RANDOM ? 2 : 1;
        cacheSave(n);
    }
    return ok;
}

// ---------------------------------------------------------------------------
//  Encoding helpers
// ---------------------------------------------------------------------------
static uint16_t crc16(const uint8_t *d, size_t n)
{
    uint16_t c = 0;
    for (size_t i = 0; i < n; i++) {
        c ^= (uint16_t)d[i] << 8;
        for (int b = 0; b < 8; b++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}
static int16_t  be16(const uint8_t *p) { return (int16_t)((p[0] << 8) | p[1]); }
static int32_t  be32(const uint8_t *p) { return (int32_t)(((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]); }
static void put32(uint8_t *b, int *i, uint32_t v) { b[(*i)++] = v >> 24; b[(*i)++] = v >> 16; b[(*i)++] = v >> 8; b[(*i)++] = v; }

// buffer_get_float32_auto() from the VESC firmware
static float getF32auto(const uint8_t *b, int *i)
{
    const uint32_t res = (uint32_t)be32(b + *i);
    *i += 4;
    int e = (res >> 23) & 0xFF;
    const uint32_t sig_i = res & 0x7FFFFF;
    float sig = 0.0f;
    if (e != 0 || sig_i != 0) {
        sig = (float)sig_i / (8388608.0f * 2.0f) + 0.5f;
        e -= 126;
    }
    if (res & (1U << 31)) sig = -sig;
    return ldexpf(sig, e);
}

// buffer_append_float32_auto() from the VESC firmware
static void putF32auto(uint8_t *b, int *i, float x)
{
    if (fabsf(x) < 1.5e-38f) x = 0.0f;
    int e = 0;
    const float sig = frexpf(x, &e);
    const float sig_abs = fabsf(sig);
    uint32_t sig_i = 0;
    if (sig_abs >= 0.5f) {
        sig_i = (uint32_t)((sig_abs - 0.5f) * 2.0f * 8388608.0f);
        e += 126;
    }
    uint32_t res = ((uint32_t)(e & 0xFF) << 23) | (sig_i & 0x7FFFFF);
    if (sig < 0) res |= 1U << 31;
    put32(b, i, res);
}

static bool sendPayload(const uint8_t *p, size_t n)
{
    uint8_t f[300];
    size_t k = 0;
    if (n + 6 > sizeof f) return false;
    if (n < 256) { f[k++] = 2; f[k++] = (uint8_t)n; }
    else         { f[k++] = 3; f[k++] = n >> 8; f[k++] = n & 0xFF; }
    memcpy(f + k, p, n); k += n;
    const uint16_t c = crc16(p, n);
    f[k++] = c >> 8; f[k++] = c & 0xFF; f[k++] = 3;
    if (!bleUp()) return false;
    // split into ATT-sized chunks (MTU - 3); the Express reassembles the stream
    size_t chunk = cl->getMTU() > 3 ? cl->getMTU() - 3 : 20;
    if (chunk > 180) chunk = 180;
    for (size_t o = 0; o < k; o += chunk) {
        const size_t len = (k - o) < chunk ? (k - o) : chunk;
        if (!wch->writeValue(f + o, len, false)) return false;
    }
    return true;
}

static bool sendFwd(int16_t id, const uint8_t *p, size_t n)
{
    uint8_t b[260];
    if (id < 0 || n + 2 > sizeof b) return false;
    b[0] = COMM_FORWARD_CAN; b[1] = (uint8_t)id;
    memcpy(b + 2, p, n);
    return sendPayload(b, n + 2);
}

// Pull bytes from the socket; returns payload length of one complete, CRC-valid
// packet (copied to `out`), 0 if none is complete yet.
static size_t readPacket(uint8_t *out, size_t cap)
{
    portENTER_CRITICAL(&rbMux);
    size_t got = 0;
    while (rbTail != rbHead && rxn < sizeof rxb) {
        rxb[rxn++] = rb[rbTail];
        rbTail = (rbTail + 1) % sizeof rb;
        got++;
    }
    portEXIT_CRITICAL(&rbMux);
    if (got) lastRxMs = millis();
    while (rxn >= 2) {
        size_t hdr, len;
        if (rxb[0] == 2)                  { hdr = 2; len = rxb[1]; }
        else if (rxb[0] == 3 && rxn >= 3) { hdr = 3; len = ((size_t)rxb[1] << 8) | rxb[2]; }
        else if (rxb[0] == 3)             return 0;
        else { memmove(rxb, rxb + 1, --rxn); continue; }        // resync

        const size_t total = hdr + len + 3;
        if (len == 0 || total > sizeof rxb) { memmove(rxb, rxb + 1, --rxn); continue; }
        if (rxn < total) return 0;

        const uint8_t *pl = rxb + hdr;
        const bool ok = rxb[total - 1] == 3 &&
                        crc16(pl, len) == (uint16_t)((rxb[hdr + len] << 8) | rxb[hdr + len + 1]);
        size_t n = 0;
        if (ok && len <= cap) { memcpy(out, pl, len); n = len; }
        if (ok) { rxn -= total; memmove(rxb, rxb + total, rxn); }
        else    { memmove(rxb, rxb + 1, --rxn); continue; }
        if (n) return n;
    }
    return 0;
}

// ---------------------------------------------------------------------------
//  Telemetry
// ---------------------------------------------------------------------------
static void publish(void)
{
    const vesc_vals_t &a = vv[0], &b = vv[1];
    const bool b_ok = ids[1] >= 0 && b.have && (millis() - b.ms) < VESC2_STALE_MS;

    Telemetry_t p;
    p.seq              = ++seq;
    p.tempMosfet1      = a.tfet;
    p.tempMotor1       = a.tmot;
    p.tempMosfet2      = b.have ? b.tfet : 0.0f;
    p.tempMotor2       = b.have ? b.tmot : 0.0f;
    p.inpVoltage       = a.vin;
    p.rpm              = a.rpm;
    p.avgInputCurrent1 = a.iin;
    p.avgInputCurrent2 = b_ok ? b.iin : 0.0f;    // a silent VESC 2 must not freeze a current
    p.tachometerAbs    = a.tachoAbs;
    p.tachometer       = a.tacho;

    portENTER_CRITICAL(&mux);
    outPkt = p;
    outNew = true;
    portEXIT_CRITICAL(&mux);
}

// COMM_GET_VALUES reply layout (fw 5.x/6.x), offsets into the payload:
//  0 cmd | 1 temp_fet i16/10 | 3 temp_motor i16/10 | 5 avg_motor_current i32/100
//  9 avg_input_current i32/100 | 13 id | 17 iq | 21 duty i16 | 23 rpm i32
//  27 v_in i16/10 | 29..44 Ah/Wh | 45 tachometer i32 | 49 tachometer_abs i32
//  53 fault u8 | 54 pid_pos i32 | 58 controller_id u8
static void onValues(const uint8_t *p, size_t n)
{
    if (n < 59) return;
    const int16_t id = p[58];
    const int slot = (id == ids[0]) ? 0 : (id == ids[1]) ? 1 : -1;
    if (slot < 0) { rxOther++; return; }
    rxCnt[slot]++;
    vesc_vals_t &v = vv[slot];
    v.tfet     = be16(p + 1) / 10.0f;
    v.tmot     = be16(p + 3) / 10.0f;
    v.iin      = be32(p + 9) / 100.0f;
    v.rpm      = (float)be32(p + 23);
    v.vin      = be16(p + 27) / 10.0f;
    v.tacho    = be32(p + 45);
    v.tachoAbs = be32(p + 49);
    v.ms       = millis();
    v.have     = true;
    if (slot == 0) publish();        // VESC 1 paces the telemetry, like the old bridge
}

// Read packets until one with command `cmd` arrives (values replies are
// handled on the way). Returns its length, 0 on timeout / socket loss.
static size_t waitFor(uint8_t cmd, uint8_t *out, size_t cap, uint32_t timeout)
{
    const uint32_t t0 = millis();
    while (millis() - t0 < timeout && bleUp() && enabled) {
        size_t n = readPacket(out, cap);
        if (n) {
            if (out[0] == cmd) return n;
            if (out[0] == COMM_GET_VALUES) onValues(out, n);
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    return 0;
}

// ---------------------------------------------------------------------------
//  CAN discovery: ping the bus through the Express, keep the motor controllers
// ---------------------------------------------------------------------------
// COMM_FW_VERSION through CAN: hardware type of `id`, -1 = no answer.
static int fwHw(uint8_t id, uint8_t *buf, size_t cap, char *name, size_t nameCap)
{
    const uint8_t q = COMM_FW_VERSION;
    sendFwd(id, &q, 1);
    size_t m = waitFor(COMM_FW_VERSION, buf, cap - 1, 800);
    if (name) strlcpy(name, "?", nameCap);
    if (m < 4) return -1;
    buf[m] = 0;
    const char *nm0 = (const char *)buf + 3;
    if (name) strlcpy(name, nm0, nameCap);
    const size_t at = 3 + strlen(nm0) + 1 + 12 + 1 + 1;   // name, uuid, pairing, test_ver
    return at < m ? buf[at] : HW_TYPE_VESC;
}

static void readOrigLimits(uint8_t *buf, size_t cap);
static vesc_lim_t &origFor(int k);

static bool detect(const VescLinkConfig_t &c)
{
    uint8_t buf[300];
    char found[240] = "";
    int16_t motors[8]; int nm = 0;

    // ---- quick path: the IDs from the page or from the last full scan ----
    // A full COMM_PING_CAN walks every CAN ID and takes ~2.5 s; asking the
    // two known controllers directly takes a few ms.
    // The cache is the result of the last full scan with the current page
    // settings (it is cleared when they change), so it already contains a
    // typed ID. A VESC 2 that does not answer yet (still booting) keeps its
    // slot: it is polled and limited as soon as it is there.
    {
        int16_t q0 = -1, q1 = -1;
        if (c.can1 >= 0 && c.can2 >= 0) { q0 = c.can1; q1 = c.can2; }     // both typed on the page
        else if (nv.id0 >= 0)            { q0 = nv.id0; q1 = nv.id1; }     // last full scan
        if (q1 == q0) q1 = -1;
        const int h1 = (q0 >= 0 && fwHw(q0, buf, sizeof buf, NULL, 0) == HW_TYPE_VESC)
                           ? (q1 >= 0 ? fwHw(q1, buf, sizeof buf, NULL, 0) : HW_TYPE_VESC) : 1;
        if (h1 == HW_TYPE_VESC || h1 < 0) {
            ids[0] = q0; ids[1] = q1;
            memset(vv, 0, sizeof vv);
            readOrigLimits(buf, sizeof buf);
            char v2[48] = "";
            if (ids[1] >= 0) snprintf(v2, sizeof v2, ", VESC 2 = %d%s", ids[1], h1 < 0 ? " (no answer yet)" : "");
            snprintf(found, sizeof found, "VESC 1 = %d%s (known IDs, full scan skipped); limits: %s", ids[0], v2,
                     (origFor(0).valid && (ids[1] < 0 || origFor(1).valid)) ? "read from VESC" : "VESC defaults (VESC did not report)");
            portENTER_CRITICAL(&mux);
            strlcpy(stFound, found, sizeof stFound);
            stIds[0] = ids[0]; stIds[1] = ids[1];
            portEXIT_CRITICAL(&mux);
            return true;
        }
    }

    setMsg("scanning CAN bus");
    const uint8_t ping = COMM_PING_CAN;
    sendPayload(&ping, 1);
    const uint32_t tp = millis();
    size_t n = waitFor(COMM_PING_CAN, buf, sizeof buf, 6000);
    uint8_t canIds[32]; int nc = 0;
    for (size_t i = 1; i < n && nc < 32; i++) canIds[nc++] = buf[i];
    Serial.printf("[VESC] CAN ping: %d device(s) in %u ms:", nc, (unsigned)(millis() - tp));
    for (int k = 0; k < nc; k++) Serial.printf(" %u", canIds[k]);
    Serial.println();

    // Controllers that answer COMM_FW_VERSION as a motor controller come first;
    // IDs that do not answer at all are used only if nothing else was found.
    int16_t silent[8]; int ns = 0;
    for (int k = 0; k < nc; k++) {
        char name[24];
        const uint32_t tf = millis();
        const int hw = fwHw(canIds[k], buf, sizeof buf, name, sizeof name);
        Serial.printf("[VESC]   id %u: hw %d '%s' (%u ms)\n", canIds[k], hw, name, (unsigned)(millis() - tf));
        if (hw == HW_TYPE_VESC && nm < 8) motors[nm++] = canIds[k];
        else if (hw < 0 && ns < 8)         silent[ns++] = canIds[k];
        char item[48];
        snprintf(item, sizeof item, "%s%u: %s%s", found[0] ? ", " : "", canIds[k], hw < 0 ? "no answer" : name,
                 hw == HW_TYPE_VESC || hw < 0 ? "" : " (not a motor)");
        strlcat(found, item, sizeof found);
    }
    if (!nm) for (int k = 0; k < ns && nm < 8; k++) motors[nm++] = silent[k];
    if (!nc) strlcpy(found, "no CAN devices answered", sizeof found);

    // Typed IDs first, the automatic slots take the remaining controllers.
    ids[0] = c.can1; ids[1] = c.can2;
    if (ids[1] == ids[0]) ids[1] = -1;
    for (int k = 0; k < nm; k++) {
        if (motors[k] == ids[0] || motors[k] == ids[1]) continue;
        if (ids[0] < 0)      ids[0] = motors[k];
        else if (ids[1] < 0) ids[1] = motors[k];
    }
    // Fewer controllers than the last scan knew, and none that is new: the
    // missing one is still booting (or the CAN ping missed it). Keep the known
    // pair, otherwise it would never be polled or limited again.
    {
        const bool some = ids[0] >= 0 || ids[1] >= 0, all = ids[0] >= 0 && ids[1] >= 0;
        const bool in0 = ids[0] < 0 || ids[0] == nv.id0 || ids[0] == nv.id1;
        const bool in1 = ids[1] < 0 || ids[1] == nv.id0 || ids[1] == nv.id1;
        if (nv.id0 >= 0 && nv.id1 >= 0 && some && !all && in0 && in1) {
            ids[0] = nv.id0; ids[1] = nv.id1;
            strlcat(found, "; one known VESC did not answer, kept from the last scan", sizeof found);
        }
    }
    memset(vv, 0, sizeof vv);
    if (ids[0] >= 0) {                     // remember for the quick path next time
        link_cache_t n = nv; n.id0 = ids[0]; n.id1 = ids[1];
        cacheSave(n);
    }

    readOrigLimits(buf, sizeof buf);
    {
        char item[64];
        snprintf(item, sizeof item, "; limits: %s",
                 (ids[0] < 0 || origFor(0).valid) && (ids[1] < 0 || origFor(1).valid)
                     ? "read from VESC" : "VESC defaults (VESC did not report)");
        strlcat(found, item, sizeof found);
    }

    portENTER_CRITICAL(&mux);
    strlcpy(stFound, found, sizeof stFound);
    stIds[0] = ids[0]; stIds[1] = ids[1];
    portEXIT_CRITICAL(&mux);
    return ids[0] >= 0;
}

// The entry of ids[k]. Entries follow the CAN ID when a VESC moves to the
// other slot (CAN IDs changed on the page), so what is known about it stays.
static vesc_lim_t &origFor(int k)
{
    if (orig[k].id != ids[k]) {
        const vesc_lim_t t = orig[k];
        if (orig[1 - k].id == ids[k]) { orig[k] = orig[1 - k]; orig[1 - k] = t; }    // the two swapped
        else {
            if (t.id >= 0 && t.id == ids[1 - k]) orig[1 - k] = t;                      // still used, in the other slot
            orig[k] = vesc_lim_t{}; orig[k].id = ids[k];
        }
    }
    return orig[k];
}

// Reads the limits of ids[k], unless they are known or the VESC may already
// hold a profile from us.
static void readOrig(int k, uint8_t *buf, size_t cap)
{
    if (ids[k] < 0) return;
    vesc_lim_t &o = origFor(k);
    if (o.valid || o.touched) return;
    const uint8_t q = COMM_GET_MCCONF_TEMP;
    sendFwd(ids[k], &q, 1);
    const size_t m = waitFor(COMM_GET_MCCONF_TEMP, buf, cap, 500);
    if (m >= 1 + 8 * 4) {
        int i = 1;
        o.minScale = getF32auto(buf, &i); o.maxScale = getF32auto(buf, &i);
        o.minErpm  = getF32auto(buf, &i); o.maxErpm  = getF32auto(buf, &i);
        o.minDuty  = getF32auto(buf, &i); o.maxDuty  = getF32auto(buf, &i);
        o.wattMin  = getF32auto(buf, &i); o.wattMax  = getF32auto(buf, &i);
        o.valid = isfinite(o.maxErpm) && o.maxErpm > 0 && o.maxScale > 0 && o.maxDuty > 0;
    }
}

static void readOrigLimits(uint8_t *buf, size_t cap)
{
    for (int k = 0; k < 2; k++) readOrig(k, buf, cap);
}

// ---------------------------------------------------------------------------
//  Limit profile -> COMM_SET_MCCONF_TEMP (temporary, not stored) on each VESC
// ---------------------------------------------------------------------------
static bool applyLimit(const LimitProfile_t &L)
{
    uint8_t buf[300];
    bool all = true;
    const int nVesc = (ids[0] >= 0) + (ids[1] >= 0);
    for (int k = 0; k < 2; k++) {
        if (ids[k] < 0) continue;

        // Its own limits are still unknown (it was booting during detection) and
        // it answers now: read them before the first profile changes them.
        vesc_lim_t &o = origFor(k);
        if (!o.valid && !o.touched && vv[k].have && (millis() - vv[k].ms) < VESC2_STALE_MS)
            readOrig(k, buf, sizeof buf);

        // Base = this VESC's own limits, or the VESC firmware defaults if it did
        // not report them (firmware older than 5.3).
        vesc_lim_t b;
        if (o.valid) b = o;
        else {
            b.minScale = 1.0f; b.maxScale = 1.0f;
            b.minErpm = -100000.0f; b.maxErpm = 100000.0f;
            b.minDuty = 0.005f; b.maxDuty = 0.95f;
            b.wattMin = -1500000.0f; b.wattMax = 1500000.0f;
        }
        // Only ever tighter than the VESC's own config. The power is the total
        // of the scooter, so every VESC gets an equal share.
        const float maxErpm = fminf(b.maxErpm,  L.maxErpm);
        const float minErpm = fmaxf(b.minErpm, -L.maxErpm);
        const float wattMax = fminf(b.wattMax,  L.maxWatt / (float)nVesc);

        uint8_t p[64]; int i = 0;
        p[i++] = COMM_SET_MCCONF_TEMP;
        p[i++] = 0;   // store: no, RAM only - a VESC reboot restores its own config
        p[i++] = 0;   // forward_can: no, every VESC is addressed directly
        p[i++] = 1;   // ack
        p[i++] = 0;   // divide_by_controllers
        putF32auto(p, &i, b.minScale);          // l_current_min_scale (braking untouched)
        putF32auto(p, &i, b.maxScale);          // l_current_max_scale
        putF32auto(p, &i, minErpm);             // l_min_erpm
        putF32auto(p, &i, maxErpm);             // l_max_erpm
        putF32auto(p, &i, b.minDuty);           // l_min_duty
        putF32auto(p, &i, b.maxDuty);           // l_max_duty
        putF32auto(p, &i, b.wattMin);           // l_watt_min (regen untouched)
        putF32auto(p, &i, wattMax);             // l_watt_max

        if (!sendFwd(ids[k], p, i)) { all = false; continue; }
        if (waitFor(COMM_SET_MCCONF_TEMP, buf, sizeof buf, ACK_TIMEOUT_MS)) o.touched = true;
        else all = false;
    }
    return all;
}

static bool sameProfile(const LimitProfile_t &a, const LimitProfile_t &b)
{
    return a.maxErpm == b.maxErpm && a.maxWatt == b.maxWatt;
}

// ---------------------------------------------------------------------------
//  Task
// ---------------------------------------------------------------------------
static void task(void *)
{
    uint32_t lastPoll = 0, lastDetect = 0, doneGen = 0;
    bool detected = false;
    uint8_t buf[300];
    VescLinkConfig_t c;

    for (;;) {
        portENTER_CRITICAL(&mux);
        const bool en = enabled, changed = cfgChanged;
        cfgChanged = false;
        c = cfg;
        portEXIT_CRITICAL(&mux);

        if (!en || changed || !c.mac[0]) {
            if (cl) {                            // release everything NimBLE owns
                if (cl->isConnected()) cl->disconnect();
                NimBLEDevice::deleteClient(cl);
                cl = nullptr; wch = nullptr;
            }
            linkUp = false; detected = false; rxn = 0;
            if (changed) {                       // new page settings: the next connect scans the CAN bus again
                link_cache_t n = nv; n.id0 = n.id1 = -1;
                cacheSave(n);
            }
            idle = true;
            setMsg(!en ? "paused" : (!c.mac[0] ? "no VESC Express address set" : "reconnecting"));
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        idle = false;

        if (!bleUp()) {
            linkUp = false; detected = false; rxn = 0;
            portENTER_CRITICAL(&rbMux); rbHead = 0; rbTail = 0; portEXIT_CRITICAL(&rbMux);
            if (!cl) {
                cl = NimBLEDevice::createClient();
                cl->setConnectTimeout(CONNECT_MS);
                // 15-30 ms interval, no latency, 2 s supervision timeout
                cl->setConnectionParams(12, 24, 0, SUPERVISION_10MS);
            }
            if (cl->isConnected()) cl->disconnect();
            wch = nullptr;
            setMsg("connecting (BLE)");
            const bool ok = bleConnect(cl, c.mac);
            NimBLERemoteService *sv = ok ? cl->getService(UUID_NUS_SVC) : nullptr;
            NimBLERemoteCharacteristic *rx = sv ? sv->getCharacteristic(UUID_NUS_TX) : nullptr;
            NimBLERemoteCharacteristic *w  = sv ? sv->getCharacteristic(UUID_NUS_RX) : nullptr;
            if (!ok || !rx || !w || !rx->subscribe(true, onNotify)) {
                setMsg(ok ? "not a VESC Express (no UART service) - BLE PIN set?" : "VESC Express not found");
                if (cl->isConnected()) cl->disconnect();
                vTaskDelay(pdMS_TO_TICKS(RETRY_MS));
                continue;
            }
            wch = w;
            lastRxMs = millis();
        }

        const uint32_t now = millis();
        if (!detected) {
            if (now - lastDetect < REDETECT_MS && lastDetect) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }
            lastDetect = now;
            detected = detect(c);
            if (!detected) { setMsg("no motor controller found on CAN"); continue; }
            setMsg("connected");
            lastRxMs = millis();
            linkUp = true;
        }

        // ---- limit profile ----
        if (limReqGen != doneGen) {
            portENTER_CRITICAL(&mux);
            const LimitProfile_t L = limReq;
            const uint32_t gen = limReqGen;
            portEXIT_CRITICAL(&mux);
            const bool ok = applyLimit(L);
            doneGen = gen;
            // Report only if this is still the wanted profile (a retry of the same
            // one counts). After a toggle the newer request brings its own result.
            portENTER_CRITICAL(&mux);
            if (sameProfile(L, limReq)) { limResOk = ok; limResReady = true; }
            portEXIT_CRITICAL(&mux);
        }

        // ---- poll ----
        if (millis() - lastPoll >= POLL_MS) {
            lastPoll = millis();
            const uint8_t q = COMM_GET_VALUES;
            sendFwd(ids[0], &q, 1);
            if (ids[1] >= 0) sendFwd(ids[1], &q, 1);
        }

        size_t n;
        while ((n = readPacket(buf, sizeof buf)) > 0)
            if (buf[0] == COMM_GET_VALUES) onValues(buf, n);

        if (millis() - lastRxMs > RX_SILENCE_MS) {
            setMsg("VESC Express stopped answering, reconnecting");
            if (cl && cl->isConnected()) cl->disconnect();
            vTaskDelay(pdMS_TO_TICKS(50));       // the disconnect completes in the NimBLE host task
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// ---------------------------------------------------------------------------
//  Public API
// ---------------------------------------------------------------------------
void vesc_link_begin(const VescLinkConfig_t &c)
{
    cfg = c;
    cacheLoad();
    xTaskCreatePinnedToCore(task, "vesc_link", 6144, NULL, 3, NULL, 0);
}

void vesc_link_configure(const VescLinkConfig_t &c)
{
    portENTER_CRITICAL(&mux);
    cfg = c;
    cfgChanged = true;
    portEXIT_CRITICAL(&mux);
}

void vesc_link_set_enabled(bool en)
{
    enabled = en;
    if (!en) linkUp = false;
}

bool vesc_link_idle(void) { return idle; }

bool vesc_link_connected(void) { return linkUp; }

bool vesc_link_poll(Telemetry_t *out)
{
    if (!outNew) return false;
    portENTER_CRITICAL(&mux);
    *out = outPkt;
    outNew = false;
    portEXIT_CRITICAL(&mux);
    return true;
}

void vesc_link_send_limit(const LimitProfile_t &p)
{
    portENTER_CRITICAL(&mux);
    limReq = p;
    limReqGen = limReqGen + 1;
    limResReady = false;          // an unread result belongs to an earlier request
    portEXIT_CRITICAL(&mux);
}

bool vesc_link_limit_result(bool *ok)
{
    if (!limResReady) return false;
    limResReady = false;
    *ok = limResOk;
    return true;
}

static String jsonEsc(const char *s)
{
    String o;
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') { o += '\\'; o += *s; }
        else if ((uint8_t)*s >= 0x20) o += *s;
    }
    return o;
}

String vesc_link_status_json(void)
{
    char msg[64], found[240]; int16_t a, b;
    portENTER_CRITICAL(&mux);
    strlcpy(msg, stMsg, sizeof msg); strlcpy(found, stFound, sizeof found);
    a = stIds[0]; b = stIds[1];
    portEXIT_CRITICAL(&mux);
    return String("{\"msg\":\"") + jsonEsc(msg) + "\",\"found\":\"" + jsonEsc(found) +
           "\",\"vesc1\":" + a + ",\"vesc2\":" + b + ",\"up\":" + (linkUp ? "true" : "false") +
           ",\"rx\":[" + rxCnt[0] + "," + rxCnt[1] + "," + rxOther + "]}";
}
