// ============================================================================
//  lcd_config.h - LovyanGFX setup: ILI9488 320x480 over SPI on the
//  Waveshare ESP32-S3-Zero (ESP32-S3FH4R2, 2 MB QSPI PSRAM).
//  ---------------------------------------------------------------------------
//  The display sits on the FSPI IO-MUX pins (10/11/12): only those reach
//  80 MHz, the GPIO matrix tops out around 40 MHz.
// ============================================================================
#pragma once
#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#define TFT_SCLK_PIN  12
#define TFT_MOSI_PIN  11
#define TFT_CS_PIN    10
#define TFT_DC_PIN     9
#define TFT_RST_PIN    8
#define TFT_BL_PIN     7      // backlight, active HIGH

// The S3 divides 80 MHz: 80, 40, 26.7, 20 ... MHz are the real clocks.
// 40 MHz works on practically every ILI9488 module. Try 80000000: if the
// picture stays clean (no stripes, wrong colours or noise) keep it - a full
// screen then takes ~50 ms instead of ~95 ms.
#define TFT_SPI_HZ  40000000

// 0 = portrait, connector on top (6 showed this module mirrored
// left-right). If the picture is mirrored on another module, try 6.
#define LCD_ROTATION   0

class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9488 _panel;
    lgfx::Bus_SPI       _bus;
public:
    LGFX(void) {
        {
            auto cfg = _bus.config();
            cfg.spi_host    = SPI2_HOST;          // FSPI
            cfg.spi_mode    = 0;
            cfg.freq_write  = TFT_SPI_HZ;
            cfg.freq_read   = 16000000;
            cfg.spi_3wire   = false;
            cfg.use_lock    = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk    = TFT_SCLK_PIN;
            cfg.pin_mosi    = TFT_MOSI_PIN;
            cfg.pin_miso    = -1;
            cfg.pin_dc      = TFT_DC_PIN;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg = _panel.config();
            cfg.pin_cs          = TFT_CS_PIN;
            cfg.pin_rst         = TFT_RST_PIN;
            cfg.pin_busy        = -1;
            cfg.panel_width     = 320;
            cfg.panel_height    = 480;
            cfg.offset_x        = 0;
            cfg.offset_y        = 0;
            cfg.offset_rotation = 0;
            cfg.readable        = false;
            cfg.invert          = true;    // = tft.invertDisplay(true) in the old firmware
            cfg.rgb_order       = false;   // BGR, as TFT_BGR in your User_Setup.h
            cfg.dlen_16bit      = false;
            cfg.bus_shared      = false;
            _panel.config(cfg);
        }
        setPanel(&_panel);
    }
};
