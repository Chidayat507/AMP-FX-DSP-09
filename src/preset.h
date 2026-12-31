#pragma once
#include <Arduino.h>

#define MAX_PRESETS 100

struct __attribute__((packed)) FxPreset {
  char name[16];      // Nama pendek untuk LCD 2.8" & Web Monitor
  uint8_t gain;       // 0..100
  uint8_t level;      // 0..100
  uint8_t high;       // 0..100
  uint8_t mid;        // 0..100
  uint8_t low;        // 0..100
  uint8_t comp;       // 0..100 (Compressor)
  uint8_t gate;       // 0..100 (Noise Gate)
  int8_t eq[8];       // -12..+12 dB (8-Band EQ)
  uint16_t delayMs;   // 80..1000 ms
  uint8_t delayFb;    // 0..85 %
  uint8_t delayMix;   // 0..100 %
  uint8_t bpm;        // 40..240
  uint8_t bypass;     // 0 = aktif, 1 = bypass
};

extern FxPreset presetBank[MAX_PRESETS];
