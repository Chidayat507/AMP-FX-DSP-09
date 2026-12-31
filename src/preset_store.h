#pragma once
#include <Arduino.h>
#include <SD.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "preset.h"

extern SemaphoreHandle_t g_spiMutex;
FxPreset presetBank[MAX_PRESETS];

inline String presetPath(uint8_t idx) {
  char buf[24];
  snprintf(buf, sizeof(buf), "/presets/P%02d.fx", idx);
  return String(buf);
}

inline void initDefaultPresets() {
  for (uint8_t i = 0; i < MAX_PRESETS; i++) {
    memset(&presetBank[i], 0, sizeof(FxPreset));
    if (i == 0) {
      snprintf(presetBank[i].name, sizeof(presetBank[i].name), "GreatPedal");
    } else {
      snprintf(presetBank[i].name, sizeof(presetBank[i].name), "Preset %02d", i);
    }
    presetBank[i].gain = 50;
    presetBank[i].level = 75;
    presetBank[i].high = 55;
    presetBank[i].mid = 50;
    presetBank[i].low = 55;
    presetBank[i].comp = 30;
    presetBank[i].gate = 25;
    presetBank[i].delayMs = 320;
    presetBank[i].delayFb = 35;
    presetBank[i].delayMix = 25;
    presetBank[i].bpm = 120;
    presetBank[i].bypass = 0;
  }
}

inline bool lockSpi(TickType_t timeoutMs = 150) {
  if (!g_spiMutex) return true;
  return xSemaphoreTake(g_spiMutex, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

inline void unlockSpi() {
  if (g_spiMutex) xSemaphoreGive(g_spiMutex);
}

inline bool savePresetSD(uint8_t idx) {
  if (idx >= MAX_PRESETS) return false;
  if (!lockSpi()) return false;

  bool ok = false;
  if (!SD.exists("/presets")) SD.mkdir("/presets");
  File f = SD.open(presetPath(idx), FILE_WRITE);
  if (f) {
    size_t w = f.write(reinterpret_cast<const uint8_t*>(&presetBank[idx]), sizeof(FxPreset));
    f.close();
    ok = (w == sizeof(FxPreset));
  }

  unlockSpi();
  return ok;
}

inline bool loadPresetSD(uint8_t idx) {
  if (idx >= MAX_PRESETS) return false;
  if (!lockSpi()) return false;

  bool ok = false;
  File f = SD.open(presetPath(idx), FILE_READ);
  if (f && !f.isDirectory() && f.size() == sizeof(FxPreset)) {
    size_t r = f.read(reinterpret_cast<uint8_t*>(&presetBank[idx]), sizeof(FxPreset));
    ok = (r == sizeof(FxPreset));
    presetBank[idx].name[sizeof(presetBank[idx].name) - 1] = '\0';
  }
  if (f) f.close();

  unlockSpi();
  return ok;
}

inline uint8_t loadAllPresetsSD() {
  uint8_t loaded = 0;
  for (uint8_t i = 0; i < MAX_PRESETS; i++) {
    if (loadPresetSD(i)) loaded++;
  }
  return loaded;
}
