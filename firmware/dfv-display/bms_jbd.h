// ============================================================================
//  bms_jbd.h - JBD / Xiaoxiang smart BMS over Bluetooth LE (NimBLE).
//  ---------------------------------------------------------------------------
//  Service 0xFF00, notify 0xFF01, write 0xFF02. Polls "basic info" (0x03) twice a
//  second and "cell voltages" (0x04) every 2 s from a background task. Connecting is
//  blocking in NimBLE, so it never runs in loop(). The BMS (and the VESC
//  Express) are picked in the Android app (Bluetooth scan) or typed there.
// ============================================================================
#pragma once
#include <Arduino.h>

#define BMS_MAX_CELLS 32

typedef struct {
  uint8_t  cells;
  uint16_t cell_mv[BMS_MAX_CELLS];
  float    pack_v;
  float    current_a;     // + charge, - discharge (BMS sign convention)
  int8_t   soc;           // %, -1 unknown
  float    temp_c;        // average of the BMS NTCs
  float    remain_ah;     // remaining capacity (BMS coulomb counter)
  float    full_ah;       // nominal / full capacity
  uint32_t ms;            // millis() of the last complete update
} BmsData_t;

void   bms_begin(const char *mac);            // "" = no BMS; NimBLEDevice::init() first
void   bms_set_target(const char *mac);
void   bms_set_enabled(bool en);              // false = drop the link and stay idle
bool   bms_idle(void);                        // true once disabled and NimBLE objects released
bool   bms_get(BmsData_t *out, uint32_t max_age_ms);     // true = fresh data copied
String bms_status_json(void);
int    ble_scan(uint32_t ms, void (*onDev)(const String &json));   // blocking; returns the device count

// shared with vesc_link.cpp: one BLE connection attempt (or scan) at a time
SemaphoreHandle_t ble_connect_lock(void);
