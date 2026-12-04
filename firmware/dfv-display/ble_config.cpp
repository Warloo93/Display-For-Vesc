// ============================================================================
//  ble_config.cpp - see ble_config.h
// ============================================================================
#include "ble_config.h"
#include <NimBLEDevice.h>

#define UUID_SVC    "d1f0a000-5b3e-4c8a-9e21-7a4f00d5f0e1"
#define UUID_CONFIG "d1f0a001-5b3e-4c8a-9e21-7a4f00d5f0e1"
#define UUID_STATUS "d1f0a002-5b3e-4c8a-9e21-7a4f00d5f0e1"
#define UUID_SET    "d1f0a003-5b3e-4c8a-9e21-7a4f00d5f0e1"
#define UUID_CMD    "d1f0a004-5b3e-4c8a-9e21-7a4f00d5f0e1"

#define ADV_NAME    "DFV Display"

static NimBLEServer         *srv    = nullptr;
static NimBLECharacteristic *chCfg  = nullptr, *chSt = nullptr, *chSet = nullptr, *chCmd = nullptr;
static volatile bool         active = false;

// ---- inbox: one slot per characteristic, copied without allocating ----
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static char  setBuf[513];  static volatile bool setNew = false;
static char  cmdBuf[33];   static volatile bool cmdNew = false;

static void stash(char *dst, size_t cap, volatile bool &flag, const NimBLEAttValue &v)
{
    size_t n = v.length();
    if (n >= cap) n = cap - 1;
    portENTER_CRITICAL(&mux);
    memcpy(dst, v.data(), n);
    dst[n] = 0;
    flag = true;
    portEXIT_CRITICAL(&mux);
}

static bool take(char *src, size_t cap, volatile bool &flag, String &out)
{
    if (!flag) return false;
    char tmp[513];
    portENTER_CRITICAL(&mux);
    memcpy(tmp, src, cap);
    flag = false;
    portEXIT_CRITICAL(&mux);
    tmp[cap - 1] = 0;
    out = tmp;
    return true;
}

// Diagnostic: is our service really in the GATT table the phone will see?
static void logGatt(const char *where)
{
    static const NimBLEUUID svc(UUID_SVC);
    uint16_t h = 0;
    const int rc = ble_gatts_find_svc(svc.getBase(), &h);
    Serial.printf("[CFG] %s: DFV service %s (handle %u, rc %d)\n", where, rc == 0 ? "registered" : "MISSING", h, rc);
}

class ChrCb : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &) override {
        if (!active) return;                       // config mode only
        if (c == chSet)      stash(setBuf, sizeof setBuf, setNew, c->getValue());
        else if (c == chCmd) stash(cmdBuf, sizeof cmdBuf, cmdNew, c->getValue());
    }
};

class SrvCb : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer *, NimBLEConnInfo &ci) override {
        Serial.printf("[CFG] phone connected %s\n", ci.getAddress().toString().c_str());
        logGatt("connect");
        // A phone is on: stop advertising so nobody else can join.
        NimBLEDevice::getAdvertising()->stop();
    }
    void onDisconnect(NimBLEServer *, NimBLEConnInfo &, int reason) override {
        Serial.printf("[CFG] phone disconnected (reason %d)\n", reason);
        if (active) NimBLEDevice::getAdvertising()->start();
    }
    void onMTUChange(uint16_t mtu, NimBLEConnInfo &) override {
        Serial.printf("[CFG] MTU %u\n", mtu);
    }
};

static ChrCb chrCb;


void ble_cfg_begin(void)
{
    srv = NimBLEDevice::createServer();
    srv->setCallbacks(new SrvCb());
    srv->advertiseOnDisconnect(false);             // SrvCb decides

    NimBLEService *s = srv->createService(UUID_SVC);
    chCfg = s->createCharacteristic(UUID_CONFIG, NIMBLE_PROPERTY::READ);
    chSt  = s->createCharacteristic(UUID_STATUS, NIMBLE_PROPERTY::READ);
    chSet = s->createCharacteristic(UUID_SET,    NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY);
    chCmd = s->createCharacteristic(UUID_CMD,    NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY);
    chSet->setCallbacks(&chrCb);
    chCmd->setCallbacks(&chrCb);
    chCfg->setValue("{}");
    chSt->setValue("{}");
    // Register the GATT table before any connection. NimBLE-Arduino before 2.5
    // (no NimBLECppVersion.h) only registers services that were start()ed one
    // by one; from 2.5 on NimBLEServer::start() does it and Service::start() is
    // deprecated.
#ifndef NIMBLE_CPP_VERSION_MAJOR
    s->start();
#endif
    srv->start();
    logGatt("boot");

    NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
    adv->enableScanResponse(true);                 // 128-bit UUID in the advert, name in the scan response
    adv->addServiceUUID(UUID_SVC);
    adv->setName(ADV_NAME);
}

void ble_cfg_set_active(bool on)
{
    active = on;
    NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
    if (on) {
        logGatt("config on");
        if (!srv->getConnectedCount()) adv->start();
    } else {
        adv->stop();
        for (uint16_t h : srv->getPeerDevices()) srv->disconnect(h);
    }
    Serial.printf("[CFG] config mode %s\n", on ? "ON (advertising)" : "OFF");
}

bool ble_cfg_phone_connected(void) { return srv && srv->getConnectedCount() > 0; }

bool ble_cfg_take_set(String &body) { return take(setBuf, sizeof setBuf, setNew, body); }
bool ble_cfg_take_cmd(String &cmd)  { return take(cmdBuf, sizeof cmdBuf, cmdNew, cmd); }

void ble_cfg_reply_set(const String &msg)
{
    if (ble_cfg_phone_connected()) chSet->notify((const uint8_t *)msg.c_str(), msg.length());
}

void ble_cfg_notify_cmd(const String &json)
{
    if (ble_cfg_phone_connected()) chCmd->notify((const uint8_t *)json.c_str(), json.length());
}

void ble_cfg_update(const String &configJson, const String &statusJson)
{
    chCfg->setValue((const uint8_t *)configJson.c_str(), configJson.length());
    chSt->setValue((const uint8_t *)statusJson.c_str(), statusJson.length());
}
