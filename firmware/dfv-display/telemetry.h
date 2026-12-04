// ============================================================================
//  telemetry.h - the telemetry record the backend works on.
//  Same fields as the old ESP-NOW bridge packet, so the odometer / speed /
//  brake-light / link-loss logic in the .ino is unchanged. It is now filled by
//  vesc_link.cpp from the VESC Express.
// ============================================================================
#pragma once
#include <stdint.h>

typedef struct {
  uint32_t seq;
  float tempMosfet1;        // VESC 1 controller temp, degC
  float tempMotor1;         // hub motor 1 temp, degC
  float tempMosfet2;        // VESC 2 controller temp
  float tempMotor2;         // hub motor 2 temp
  float inpVoltage;         // pack voltage, V (from VESC 1)
  float rpm;                // ERPM (VESC 1)
  float avgInputCurrent1;   // battery-side current, VESC 1, A
  float avgInputCurrent2;   // battery-side current, VESC 2, A
  int32_t tachometerAbs;    // VESC 1
  int32_t tachometer;       // VESC 1, used for the odometer
} Telemetry_t;

// Speed / power cap of the active mode (limit ON or NO LIMIT), applied to
// every VESC as a temporary (not stored) motor configuration. It can only be
// stricter than the VESC's own settings.
typedef struct {
  float maxErpm;            // ERPM equivalent of the max speed
  float maxWatt;            // max battery power of the whole scooter, W (split between the VESCs)
} LimitProfile_t;
