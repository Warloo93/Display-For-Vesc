// ============================================================================
//  ui.h - LVGL 9 UI for the DFV scooter display (ESP32-S3-Zero, ILI9488 320x480)
//  ---------------------------------------------------------------------------
//  The only interface between the backend (.ino) and the screen. The backend
//  never touches an LVGL object.
//
//  THREADING: LVGL is not thread-safe. Call every function here from loop()
//  only - never from onDataRecv(), onDataSent() or the brake esp_timer.
// ============================================================================
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define UI_PAGE_COUNT   3
#define UI_CELL_COUNT   21

typedef struct {
    // ---- live telemetry (page 1 + 3) ----
    bool    have_telemetry;   // false until the first valid packet ever -> "--"
    bool    link_up;          // false -> speed/power show 0 and are dimmed
    bool    limit_active;     // false -> NO LIMIT banner
    float   speed_kmh;
    float   power_w;          // negative = regen
    float   volts;
    float   current_a;        // battery side, avgInputCurrent1 + 2
    float   temp_vesc1, temp_vesc2;   // controller (mosfet) temps
    float   temp_hub1,  temp_hub2;    // motor temps
    float   odo_km;
    float   trip_km;

    // ---- ride stats (page 2) ----
    uint32_t ride_s;
    float   peak_speed_kmh;
    float   peak_power_w;
    float   peak_vesc1, peak_vesc2;
    float   peak_hub1,  peak_hub2;

    // ---- BMS (page 3) - only valid if a BMS packet arrived recently ----
    bool     bms_valid;
    uint8_t  cell_count;                 // <= UI_CELL_COUNT
    uint16_t cell_mv[UI_CELL_COUNT];
    float    pack_temp_c;           // NAN = BMS has no sensor
    int8_t   soc_pct;               // BMS state of charge, -1 = unknown -> from voltage

    // ---- standby screen (VESC off, BMS connected) ----
    bool     charging;              // BMS sees charge current
    float    full_in_min;           // minutes to full charge, NAN = unknown
} ui_data_t;

void    ui_init(uint8_t start_page);          // display + LVGL + pages; call BEFORE WiFi / BLE start
void    ui_tick(void);                        // every loop() pass
void    ui_set_data(const ui_data_t *d);      // ~10 Hz from loop(); diffed inside
void    ui_next_page(void);                   // next page (instant); in standby: battery <-> BMS
void    ui_set_standby(bool on);              // VESC off + BMS on: battery screen instead of the ride pages
bool    ui_standby(void);
void    ui_set_page(uint8_t page);            // instant, for boot restore
uint8_t ui_current_page(void);                // ride page (0..2), also while in standby
void    ui_overlay(const char *msg, uint32_t ms);   // AP MODE / NORMAL MODE toast
void    ui_print_mem(void);                   // heap + LVGL pool to Serial (debug)
