// ============================================================================
//  ble_config.h - configuration over Bluetooth LE for the Android app
//  ---------------------------------------------------------------------------
//  The display stays a BLE client (central) of the VESC Express and the BMS,
//  and is at the same time a GATT server (peripheral) for the phone. The
//  server only advertises while config mode is on (triple click).
//
//  Service  d1f0a000-5b3e-4c8a-9e21-7a4f00d5f0e1
//    CONFIG d1f0a001-...  read    JSON, all settings (same keys as SET)
//    STATUS d1f0a002-...  read    JSON {"vesc":{...},"bms":{...},"scan":0|1}
//    SET    d1f0a003-...  write   "wheel=280&pole=15&..." (url-encoded form)
//                         notify  reply text ("Saved!" or the error)
//    CMD    d1f0a004-...  write   "scan" | "brake_test" | "reset_odo"
//                         notify  one JSON object per notification:
//                                 scan:  {"n":..,"a":..,"r":..,"j":0|1,"v":0|1} per
//                                        device, then {"scan_end":<count>}
//                                 other: {"ok":"..."} or {"err":"..."}
//
//  Writes arrive in the NimBLE host task; they are only queued here and
//  loop() takes them, so all settings code keeps running in loop() alone.
//  The phone must request a large MTU (the app asks for 247): notifications
//  are cut to MTU - 3 bytes.
// ============================================================================
#pragma once
#include <Arduino.h>

void ble_cfg_begin(void);                 // after NimBLEDevice::init(), before any client connects
void ble_cfg_set_active(bool on);         // advertising on/off; off also drops the phone
bool ble_cfg_phone_connected(void);

bool ble_cfg_take_set(String &body);      // loop(): next SET write, if any
bool ble_cfg_take_cmd(String &cmd);       // loop(): next CMD write, if any

void ble_cfg_reply_set(const String &msg);     // notify on SET
void ble_cfg_notify_cmd(const String &json);   // notify on CMD (any task)
void ble_cfg_update(const String &configJson, const String &statusJson);   // read values
