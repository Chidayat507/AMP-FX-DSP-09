#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include "preset.h"
#include "preset_store.h"

// ===== PINOUT LCD 2.8" SPI TFT (Shared SPI dengan SD Card) =====
#define TFT_SCK     12
#define TFT_MOSI    11
#define TFT_MISO    13
#define TFT_CS      10
#define TFT_DC       9
#define TFT_RST      8
#define TFT_BL      14
#define TOUCH_CS    15

class LGFX_DSP09 : public lgfx::LGFX_Device {
  lgfx::Panel_ILI9341 _panel;
  lgfx::Bus_SPI       _bus;
  lgfx::Light_PWM     _light;
  lgfx::Touch_XPT2046 _touch;

public:
  LGFX_DSP09() {
    // Konfigurasi Bus SPI (HSPI/FSPI)
    {
      auto cfg = _bus.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read  = 16000000;
      cfg.spi_3wire  = false;
      cfg.use_lock   = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = TFT_SCK;
      cfg.pin_mosi = TFT_MOSI;
      cfg.pin_miso = TFT_MISO;
      cfg.pin_dc   = TFT_DC;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }

    // Konfigurasi Panel ILI9341 (320x240 landscape)
    {
      auto cfg = _panel.config();
      cfg.pin_cs           = TFT_CS;
      cfg.pin_rst          = TFT_RST;
      cfg.pin_busy         = -1;
      cfg.panel_width      = 240;
      cfg.panel_height     = 320;
      cfg.offset_rotation  = 0;
      cfg.readable         = true;
      cfg.invert           = false;
      cfg.rgb_order        = false;
      cfg.dlen_16bit       = false;
      cfg.bus_shared       = true; // Penting karena berbagi bus dengan SD Card!
      _panel.config(cfg);
    }

    // Konfigurasi Backlight PWM
    {
      auto cfg = _light.config();
      cfg.pin_bl      = TFT_BL;
      cfg.invert      = false;
      cfg.freq        = 44100;
      cfg.pwm_channel = 7;
      _light.config(cfg);
      _panel.setLight(&_light);
    }

    // Konfigurasi Touch XPT2046
    {
      auto cfg = _touch.config();
      cfg.x_min      = 300;
      cfg.x_max      = 3900;
      cfg.y_min      = 300;
      cfg.y_max      = 3900;
      cfg.pin_int    = -1;
      cfg.bus_shared = true;
      cfg.spi_host   = SPI2_HOST;
      cfg.freq       = 2500000;
      cfg.pin_sclk   = TFT_SCK;
      cfg.pin_mosi   = TFT_MOSI;
      cfg.pin_miso   = TFT_MISO;
      cfg.pin_cs     = TOUCH_CS;
      _touch.config(cfg);
      _panel.setTouch(&_touch);
    }

    setPanel(&_panel);
  }
};

static LGFX_DSP09 tft;
static uint8_t lastDrawnPreset = 255;
static uint8_t lastDrawnBypass = 255;
static uint8_t lastDrawnGain   = 255;
static uint8_t lastDrawnLevel  = 255;

inline void initDisplay() {
  if (!lockSpi(300)) return;
  tft.init();
  tft.setRotation(1); // Landscape 320x240
  tft.setBrightness(210);
  tft.fillScreen(0x0843); // Biru gelap
  unlockSpi();
}

// Animasi boot sesuai simulasi AMP FX DSP-09
inline void showBootAnimation() {
  const char* steps[] = {
    "Init AD828 Hi-Z Preamp...",
    "Mount PCM1808 / PCM5102A I2S...",
    "Mount uSD SPI (GPIO4)...",
    "Load 100 Guitar Presets...",
    "READY"
  };

  if (!lockSpi(300)) return;
  tft.fillScreen(0x0843);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(0x07FF, 0x0843); // Cyan
  tft.setFont(&fonts::FreeSansBold18pt7b);
  tft.drawString("AMP FX DSP-09", 160, 72);

  tft.drawRoundRect(40, 128, 240, 16, 6, 0x39C7);
  tft.setFont(&fonts::Font2);

  for (int i = 0; i < 5; i++) {
    int barW = ((i + 1) * 236) / 5;
    tft.fillRoundRect(42, 130, barW, 12, 4, 0x051D);
    tft.fillRect(20, 160, 280, 24, 0x0843);
    tft.setTextColor(i == 4 ? 0x07E0 : 0xFFFF, 0x0843);
    tft.drawString(steps[i], 160, 172);
    delay(260);
  }
  unlockSpi();
}

// Update layar hanya jika ada perubahan state (hemat SPI & tidak ganggu audio)
inline void updateMainDisplay(uint8_t idx, bool sdOk, bool psramOk, const char* msg) {
  idx %= MAX_PRESETS;
  const FxPreset& p = presetBank[idx];

  if (idx == lastDrawnPreset && p.bypass == lastDrawnBypass &&
      p.gain == lastDrawnGain && p.level == lastDrawnLevel) {
    return;
  }
  if (!lockSpi(80)) return;

  lastDrawnPreset = idx;
  lastDrawnBypass = p.bypass;
  lastDrawnGain   = p.gain;
  lastDrawnLevel  = p.level;

  tft.fillScreen(0x0843);

  // Header status
  tft.fillRect(0, 0, 320, 26, 0x10A5);
  tft.setTextDatum(ML_DATUM);
  tft.setFont(&fonts::Font2);
  tft.setTextColor(0x07FF, 0x10A5);
  tft.drawString("AMP FX DSP-09", 10, 13);

  tft.setTextDatum(MR_DATUM);
  tft.setTextColor(sdOk ? 0x07E0 : 0xF800, 0x10A5);
  tft.drawString(sdOk ? "SD:OK" : "SD:NO", 250, 13);
  tft.setTextColor(psramOk ? 0x07E0 : 0xFD20, 0x10A5);
  tft.drawString(psramOk ? "8MB" : "NO-PS", 312, 13);

  // Slot & Nama Preset
  char slotBuf[8];
  snprintf(slotBuf, sizeof(slotBuf), "%02d", idx);
  tft.setTextDatum(MC_DATUM);
  tft.setFont(&fonts::FreeSansBold24pt7b);
  tft.setTextColor(0xFFFF, 0x0843);
  tft.drawString(slotBuf, 65, 86);

  tft.setTextDatum(ML_DATUM);
  tft.setFont(&fonts::FreeSansBold12pt7b);
  tft.setTextColor(0x07FF, 0x0843);
  tft.drawString(p.name, 125, 76);

  // Badge Bypass
  uint16_t badgeCol = p.bypass ? 0xF800 : 0x07E0;
  tft.fillRoundRect(125, 98, 92, 24, 5, badgeCol);
  tft.setTextDatum(MC_DATUM);
  tft.setFont(&fonts::Font2);
  tft.setTextColor(0x0000, badgeCol);
  tft.drawString(p.bypass ? "BYPASS" : "ACTIVE", 171, 110);

  // Bar Gain & Master
  tft.setTextDatum(ML_DATUM);
  tft.setTextColor(0xDEFB, 0x0843);
  tft.drawString("GAIN", 18, 152);
  tft.drawRoundRect(74, 144, 190, 14, 4, 0x4208);
  tft.fillRoundRect(76, 146, (p.gain * 186) / 100, 10, 3, 0xFD20);

  tft.drawString("MASTER", 18, 182);
  tft.drawRoundRect(74, 174, 190, 14, 4, 0x4208);
  tft.fillRoundRect(76, 176, (p.level * 186) / 100, 10, 3, 0x07FF);

  // Footer
  tft.fillRect(0, 212, 320, 28, 0x10A5);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(0xFFFF, 0x10A5);
  tft.drawString(msg ? msg : "READY", 160, 226);

  unlockSpi();
}
