#pragma once
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "driver/i2s_std.h"
#include "preset.h"

// Pin I2S (sesuaikan dengan wiring PCM1808 & PCM5102A Anda)
#define I2S_BCLK_PIN    5
#define I2S_LRCK_PIN    6
#define I2S_DOUT_PIN    7   // ESP32-S3 -> PCM5102A DIN
#define I2S_DIN_PIN     16  // PCM1808 DOUT -> ESP32-S3

#define SAMPLE_RATE     48000
#define DMA_FRAMES      128
#define MAX_DELAY_SAMP  (SAMPLE_RATE * 2) // 2 detik delay di 8MB PSRAM

extern SemaphoreHandle_t g_spiMutex;
extern volatile uint8_t g_activePresetIdx;
extern volatile bool g_audioMuted;

static i2s_chan_handle_t tx_chan = nullptr;
static i2s_chan_handle_t rx_chan = nullptr;
static int32_t* delayBufL = nullptr;
static size_t delayWriteIdx = 0;

inline bool initAudioDSP() {
  if (!g_spiMutex) g_spiMutex = xSemaphoreCreateMutex();

  delayBufL = static_cast<int32_t*>(
      heap_caps_malloc(MAX_DELAY_SAMP * sizeof(int32_t), MALLOC_CAP_SPIRAM));
  if (delayBufL) {
    memset(delayBufL, 0, MAX_DELAY_SAMP * sizeof(int32_t));
  }

  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.dma_desc_num = 6;
  chan_cfg.dma_frame_num = DMA_FRAMES;

  if (i2s_new_channel(&chan_cfg, &tx_chan, &rx_chan) != ESP_OK) return false;

  i2s_std_config_t std_cfg = {
    .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
    .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
        I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO),
    .gpio_cfg = {
      .mclk = I2S_GPIO_UNUSED,
      .bclk = static_cast<gpio_num_t>(I2S_BCLK_PIN),
      .ws   = static_cast<gpio_num_t>(I2S_LRCK_PIN),
      .dout = static_cast<gpio_num_t>(I2S_DOUT_PIN),
      .din  = static_cast<gpio_num_t>(I2S_DIN_PIN),
      .invert_flags = { false, false, false },
    },
  };

  if (i2s_channel_init_std_mode(tx_chan, &std_cfg) != ESP_OK) return false;
  if (i2s_channel_init_std_mode(rx_chan, &std_cfg) != ESP_OK) return false;

  i2s_channel_enable(rx_chan);
  i2s_channel_enable(tx_chan);
  return true;
}

inline void audioDspTask(void* param) {
  (void)param;
  static int32_t rxBuf[DMA_FRAMES * 2];
  static int32_t txBuf[DMA_FRAMES * 2];
  size_t bytesRead = 0;
  size_t bytesWritten = 0;

  while (true) {
    if (g_audioMuted || !tx_chan || !rx_chan) {
      vTaskDelay(pdMS_TO_TICKS(5));
      continue;
    }

    if (i2s_channel_read(rx_chan, rxBuf, sizeof(rxBuf), &bytesRead, portMAX_DELAY) == ESP_OK) {
      const FxPreset& p = presetBank[g_activePresetIdx % MAX_PRESETS];
      const float gain = p.gain / 50.0f;
      const float level = p.level / 100.0f;
      const float mix = p.delayMix / 100.0f;
      const float fb = (p.delayFb / 100.0f) * 0.85f;

      size_t delaySamp = static_cast<size_t>((p.delayMs / 1000.0f) * SAMPLE_RATE);
      if (delaySamp >= MAX_DELAY_SAMP) delaySamp = MAX_DELAY_SAMP - 1;

      for (int i = 0; i < DMA_FRAMES; i++) {
        int32_t inL = rxBuf[i * 2];
        int32_t inR = rxBuf[i * 2 + 1];

        if (p.bypass) {
          txBuf[i * 2] = inL;
          txBuf[i * 2 + 1] = inR;
          continue;
        }

        float dry = (inL / 2147483648.0f) * gain;
        dry = tanhf(dry * 1.6f);

        int32_t wet = 0;
        if (delayBufL) {
          size_t readIdx = (delayWriteIdx + MAX_DELAY_SAMP - delaySamp) % MAX_DELAY_SAMP;
          wet = delayBufL[readIdx];
          float fbSample = dry + (wet / 2147483648.0f) * fb;
          delayBufL[delayWriteIdx] = static_cast<int32_t>(tanhf(fbSample) * 2147483648.0f);
          delayWriteIdx = (delayWriteIdx + 1) % MAX_DELAY_SAMP;
        }

        float outL = (dry * (1.0f - mix * 0.5f) + (wet / 2147483648.0f) * mix) * level;
        txBuf[i * 2] = static_cast<int32_t>(constrain(outL, -1.0f, 1.0f) * 2147483647.0f);
        txBuf[i * 2 + 1] = static_cast<int32_t>((inR / 2147483648.0f) * level * 2147483647.0f);
      }

      i2s_channel_write(tx_chan, txBuf, sizeof(txBuf), &bytesWritten, portMAX_DELAY);
    }
  }
}
