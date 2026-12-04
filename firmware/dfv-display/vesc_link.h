// ============================================================================
//  vesc_link.h - VESC Express over Bluetooth LE (VESC protocol over the
//  Nordic UART service). Polls both motor controllers through CAN forwarding
//  at 10 Hz. All BLE work happens in a background FreeRTOS task, so a slow
//  connect never freezes the gauge. Every function here is safe from loop().
//  NimBLEDevice::init() must have been called before enabling.
// ============================================================================
#pragma once
#include <Arduino.h>
#include "telemetry.h"

typedef struct {
  char     mac[18];       // VESC Express BLE address "AA:BB:CC:DD:EE:FF", "" = none
  int16_t  can1, can2;    // CAN IDs of VESC 1 / VESC 2, -1 = auto-detect
} VescLinkConfig_t;

void   vesc_link_begin(const VescLinkConfig_t &cfg);    // starts the task (disabled)
void   vesc_link_configure(const VescLinkConfig_t &cfg); // new settings, reconnects
void   vesc_link_set_enabled(bool en);   // false = drop the link and stay idle
bool   vesc_link_idle(void);             // true once disabled and all NimBLE objects released
bool   vesc_link_connected(void);        // BLE up and motor controllers found
bool   vesc_link_poll(Telemetry_t *out);              // true = fresh telemetry

// Limit profile: post it, then poll for the result (true = all VESCs ACKed).
void   vesc_link_send_limit(const LimitProfile_t &p);
bool   vesc_link_limit_result(bool *ok);

String vesc_link_status_json(void);      // for the app (STATUS characteristic)
