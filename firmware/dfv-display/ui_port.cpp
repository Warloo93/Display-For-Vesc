// ============================================================================
//  ui_port.cpp - ILI9488 320x480 over SPI via LovyanGFX, glued to LVGL 9.
//  ---------------------------------------------------------------------------
//  Board: Waveshare ESP32-S3-Zero. Pins and SPI clock: lcd_config.h.
//
//  Speed: the ILI9488 takes 3 bytes per pixel over SPI, so the bus is the
//  bottleneck. To keep it busy all the time:
//    * two draw buffers in internal DMA RAM - LVGL renders the next stripe
//      while the previous one is still going out;
//    * the transfer (RGB565 -> RGB888 conversion + DMA) runs in its own task
//      on core 0, LVGL keeps rendering in loop() on core 1.
//  LVGL's own memory pool lives in PSRAM (lv_conf.h), so the internal RAM is
//  left to WiFi, Bluetooth and these buffers.
// ============================================================================
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "ui_priv.h"
#include "lcd_config.h"

#define BUF_LINES  48                       // 480 / 48 = 10 stripes per full screen
#define BUF_BYTES  (SCR_W * BUF_LINES * 2)  // 30 KB each, two of them

static LGFX          lcd;
static lv_display_t *disp;

struct FlushJob { lv_area_t a; uint8_t *px; };
static QueueHandle_t flushQ;

// core 0: push one stripe, then hand the buffer back to LVGL
static void flush_task(void *)
{
    FlushJob j;
    for (;;) {
        if (xQueueReceive(flushQ, &j, portMAX_DELAY) != pdTRUE) continue;
        const int32_t w = j.a.x2 - j.a.x1 + 1;
        const int32_t h = j.a.y2 - j.a.y1 + 1;
        lcd.startWrite();
        lcd.setAddrWindow(j.a.x1, j.a.y1, w, h);
        // LVGL's RGB565 is native little-endian: swap=true tells LovyanGFX
        // exactly that; it converts to the panel's 3-byte format on the fly.
        lcd.writePixels((const uint16_t *)j.px, w * h, true);
        lcd.endWrite();                      // waits for the last DMA chunk
        lv_display_flush_ready(disp);
    }
}

// core 1 (LVGL): queue the stripe and return at once - LVGL goes on rendering
// into the other buffer and waits by itself before it reuses this one.
static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    (void)d;
    FlushJob j{ *a, px };
    xQueueSend(flushQ, &j, portMAX_DELAY);
}

static uint32_t tick_cb(void) { return millis(); }

static void log_cb(lv_log_level_t level, const char *buf)
{
    (void)level;
    Serial.print(buf);
}

void ui_port_init(void)
{
    pinMode(TFT_BL_PIN, OUTPUT);
    digitalWrite(TFT_BL_PIN, LOW);           // dark until the first frame is drawn

    if (!psramFound())
        Serial.println("[UI] *** PSRAM NOT FOUND - Tools > PSRAM must be 'QSPI PSRAM' ***");

    lcd.init();
    lcd.setRotation(LCD_ROTATION);
    lcd.fillScreen(0x0000);

    lv_init();                               // takes its pool from PSRAM
    lv_tick_set_cb(tick_cb);
    lv_log_register_print_cb(log_cb);

    // Draw buffers: internal DMA-capable RAM, before WiFi / BLE start.
    uint8_t *buf1 = (uint8_t *)heap_caps_malloc(BUF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    uint8_t *buf2 = (uint8_t *)heap_caps_malloc(BUF_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf1) {
        Serial.println("[UI] draw buffer alloc FAILED");
        return;
    }
    if (!buf2) Serial.println("[UI] only one draw buffer (second alloc failed)");

    flushQ = xQueueCreate(1, sizeof(FlushJob));
    // priority 2: below the VESC link (3), so a full-screen push never delays a poll
    xTaskCreatePinnedToCore(flush_task, "lcd_flush", 4096, NULL, 2, NULL, 0);

    disp = lv_display_create(SCR_W, SCR_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_set_buffers(disp, buf1, buf2, BUF_BYTES, LV_DISPLAY_RENDER_MODE_PARTIAL);

    Serial.printf("[UI] SPI %u MHz, PSRAM %u KB, internal free %u B\n",
                  (unsigned)(TFT_SPI_HZ / 1000000), (unsigned)(ESP.getPsramSize() / 1024),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

void ui_print_mem(void)
{
    lv_mem_monitor_t m;
    lv_mem_monitor(&m);
    Serial.printf("[MEM] internal free %u B, largest block %u B, lowest ever %u B | "
                  "PSRAM free %u KB | LVGL pool %u%% used, peak %u B\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)(ESP.getFreePsram() / 1024),
                  (unsigned)m.used_pct, (unsigned)m.max_used);
}

// Called once the pages exist, so the first thing the rider sees is the gauge,
// not a black/garbage panel.
void ui_port_backlight_on(void)
{
    if (disp) lv_refr_now(disp);
    digitalWrite(TFT_BL_PIN, HIGH);
}
