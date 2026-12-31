#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <Update.h>
#include <ESPAsyncWebServer.h>
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "preset.h"
#include "preset_store.h"
#include "audio_dsp.h"

// ===== PINOUT SPI SD CARD (Shared SPI dengan LCD 2.8") =====
#define SPI_SCK    12
#define SPI_MOSI   11
#define SPI_MISO   13
#define SD_CS       4

// ===== KONFIGURASI WI-FI AP =====
static const char* AP_SSID = "AMP-FX-DSP09";
static const char* AP_PASS = "12345678";

// ===== SHARED GLOBALS (dirujuk oleh preset_store.h & audio_dsp.h) =====
SemaphoreHandle_t g_spiMutex = nullptr;
volatile uint8_t g_activePresetIdx = 0;
volatile bool g_audioMuted = false;

static AsyncWebServer server(80);
static AsyncWebSocket ws("/ws");

struct RuntimeStatus {
  bool sdMounted = false;
  uint8_t loadedPresets = 0;
  bool psramReady = false;
  const char* lastMsg = "READY";
} statusInfo;

static void broadcastState() {
  uint8_t idx = g_activePresetIdx % MAX_PRESETS;
  const FxPreset& p = presetBank[idx];

  JsonDocument doc;
  doc["preset"]  = idx;
  doc["name"]    = p.name;
  doc["bypass"]  = (p.bypass != 0);
  doc["gain"]    = p.gain;
  doc["master"]  = p.level;
  doc["bpm"]     = p.bpm;
  doc["delayMs"] = p.delayMs;
  doc["delayFb"] = p.delayFb;
  doc["delayMx"] = p.delayMix;
  doc["sd"]      = statusInfo.sdMounted;
  doc["psram"]   = statusInfo.psramReady;
  doc["msg"]     = statusInfo.lastMsg;

  String json;
  serializeJson(doc, json);
  ws.textAll(json);
}

// ===== OTA UPDATE DARI SD CARD (/firmware.bin) =====
static bool updateFromSD(const char* path = "/firmware.bin") {
  if (!statusInfo.sdMounted) return false;
  if (!lockSpi(500)) return false;

  File fw = SD.open(path, FILE_READ);
  if (!fw || fw.isDirectory() || fw.size() == 0) {
    if (fw) fw.close();
    unlockSpi();
    return false;
  }

  size_t fwSize = fw.size();
  g_audioMuted = true;
  vTaskDelay(pdMS_TO_TICKS(50));

  Serial.printf("OTA SD mulai: %s (%u bytes)\n", path, (unsigned)fwSize);
  if (!Update.begin(fwSize)) {
    Serial.printf("Update.begin gagal: %s\n", Update.errorString());
    fw.close();
    unlockSpi();
    g_audioMuted = false;
    return false;
  }

  size_t written = Update.writeStream(fw);
  fw.close();

  bool ok = (written == fwSize) && Update.end(true);
  if (ok) {
    SD.remove("/firmware.bak");
    SD.rename(path, "/firmware.bak");
    unlockSpi();
    Serial.println("OTA SD SUKSES! Restart...");
    delay(400);
    ESP.restart();
    return true;
  }

  Serial.printf("OTA SD gagal: %s\n", Update.errorString());
  unlockSpi();
  g_audioMuted = false;
  return false;
}

// ===== WEBSOCKET HANDLER =====
static void onWsEvent(AsyncWebSocket* srv, AsyncWebSocketClient* client,
                      AwsEventType type, void* arg, uint8_t* data, size_t len) {
  (void)srv;
  (void)arg;

  if (type == WS_EVT_CONNECT) {
    broadcastState();
  } else if (type == WS_EVT_DATA) {
    JsonDocument doc;
    if (deserializeJson(doc, data, len) != DeserializationError::Ok) return;

    uint8_t idx = g_activePresetIdx % MAX_PRESETS;
    if (doc["preset"].is<int>()) {
      idx = (uint8_t)constrain(doc["preset"].as<int>(), 0, MAX_PRESETS - 1);
      g_activePresetIdx = idx;
    }

    FxPreset& p = presetBank[idx];
    if (doc["bypass"].is<bool>())  p.bypass   = doc["bypass"].as<bool>() ? 1 : 0;
    if (doc["gain"].is<int>())    p.gain     = (uint8_t)constrain(doc["gain"].as<int>(), 0, 100);
    if (doc["master"].is<int>())  p.level    = (uint8_t)constrain(doc["master"].as<int>(), 0, 100);
    if (doc["bpm"].is<int>())     p.bpm      = (uint8_t)constrain(doc["bpm"].as<int>(), 40, 240);
    if (doc["delayMs"].is<int>()) p.delayMs  = (uint16_t)constrain(doc["delayMs"].as<int>(), 80, 1000);
    if (doc["delayFb"].is<int>()) p.delayFb  = (uint8_t)constrain(doc["delayFb"].as<int>(), 0, 85);
    if (doc["delayMx"].is<int>()) p.delayMix = (uint8_t)constrain(doc["delayMx"].as<int>(), 0, 100);

    if (doc["name"].is<const char*>()) {
      strlcpy(p.name, doc["name"].as<const char*>(), sizeof(p.name));
    }

    const char* cmd = doc["cmd"] | "";
    if (strcmp(cmd, "prev") == 0) {
      g_activePresetIdx = (idx == 0) ? (MAX_PRESETS - 1) : (idx - 1);
      statusInfo.lastMsg = "PREV";
    } else if (strcmp(cmd, "next") == 0) {
      g_activePresetIdx = (idx + 1) % MAX_PRESETS;
      statusInfo.lastMsg = "NEXT";
    } else if (strcmp(cmd, "save") == 0) {
      statusInfo.lastMsg = savePresetSD(g_activePresetIdx) ? "SAVED SD" : "SAVE ERR";
    } else if (strcmp(cmd, "sd_update") == 0) {
      statusInfo.lastMsg = "OTA SD...";
      broadcastState();
      updateFromSD("/firmware.bin");
    }

    broadcastState();
  }
}

// ===== WEB MONITOR + OTA WEB =====
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta name="viewport" content="width=device-width,initial-scale=1">
<title>AMP FX DSP-09</title>
<style>
  body{font-family:sans-serif;background:#0b1120;color:#e2e8f0;padding:14px;text-align:center}
  .card{background:#111827;border:1px solid #1f2937;border-radius:12px;padding:14px;max-width:420px;margin:10px auto}
  button,input[type=submit]{background:#0284c7;color:#fff;border:0;padding:9px 13px;border-radius:8px;margin:3px;cursor:pointer}
  input[type=range]{width:92%}
  .row{display:flex;justify-content:center;gap:6px;flex-wrap:wrap}
</style></head><body>
<h3>AMP FX DSP-09 Monitor (100 Presets)</h3>
<div class="card">
  <div>Slot: <b id="p">00</b> — <b id="n">GreatPedal</b></div>
  <div style="font-size:12px;color:#94a3b8;margin:4px 0">
    Bypass: <b id="b">OFF</b> | SD: <b id="sd">-</b> | PSRAM: <b id="ps">-</b> | <span id="msg">READY</span>
  </div>
  <div class="row">
    <button onclick="send({cmd:'prev'})">PREV</button>
    <button onclick="toggleBypass()">BYPASS</button>
    <button onclick="send({cmd:'next'})">NEXT</button>
    <button onclick="send({cmd:'save'})">SAVE SD</button>
  </div>
  <p>Gain: <span id="gv">50</span><br><input type="range" id="gr" min="0" max="100" oninput="send({gain:+this.value})"></p>
  <p>Master: <span id="mv">75</span><br><input type="range" id="mr" min="0" max="100" oninput="send({master:+this.value})"></p>
  <p>Delay Mix: <span id="dv">25</span><br><input type="range" id="dr" min="0" max="100" oninput="send({delayMx:+this.value})"></p>
  <button onclick="send({cmd:'sd_update'})">Update dari SD Card (/firmware.bin)</button>
</div>
<div class="card">
  <h4>OTA Update via Web (.bin)</h4>
  <form method="POST" action="/update" enctype="multipart/form-data">
    <input type="file" name="update" accept=".bin" required><br><br>
    <input type="submit" value="Upload & Flash">
  </form>
</div>
<script>
let st={preset:0,bypass:false,gain:50,master:75,delayMx:25};
const ws=new WebSocket(`ws://${location.host}/ws`);
ws.onmessage=e=>{
  st=JSON.parse(e.data);
  p.textContent=String(st.preset).padStart(2,'0');
  n.textContent=st.name||'Preset';
  b.textContent=st.bypass?'ON':'OFF';
  sd.textContent=st.sd?'OK':'NO';
  ps.textContent=st.psram?'8MB':'NO';
  msg.textContent=st.msg||'';
  gv.textContent=st.gain; gr.value=st.gain;
  mv.textContent=st.master; mr.value=st.master;
  dv.textContent=st.delayMx; dr.value=st.delayMx;
};
function send(o){if(ws.readyState===1)ws.send(JSON.stringify(o));}
function toggleBypass(){send({bypass:!st.bypass});}
</script></body></html>
)rawliteral";

void setup() {
  Serial.begin(115200);
  delay(250);

  g_spiMutex = xSemaphoreCreateMutex();
  statusInfo.psramReady = psramFound();

  initDefaultPresets();

  // Shared SPI + microSD
  SPI.begin(SPI_SCK, SPI_MISO, SPI_MOSI, SD_CS);
  if (lockSpi(500)) {
    statusInfo.sdMounted = SD.begin(SD_CS, SPI, 20000000);
    unlockSpi();
  }

  if (statusInfo.sdMounted) {
    statusInfo.loadedPresets = loadAllPresetsSD();
    bool hasFw = false;
    if (lockSpi(300)) {
      hasFw = SD.exists("/firmware.bin");
      unlockSpi();
    }
    if (hasFw) {
      updateFromSD("/firmware.bin");
    }
  }

  // Audio I2S + PSRAM delay di Core 1
  if (initAudioDSP()) {
    xTaskCreatePinnedToCore(audioDspTask, "audio_dsp", 8192, nullptr, configMAX_PRIORITIES - 2, nullptr, 1);
  } else {
    statusInfo.lastMsg = "I2S ERR";
  }

  // Wi-Fi AP + Web Monitor + OTA Web
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS);
  Serial.printf("AP: %s | IP: %s\n", AP_SSID, WiFi.softAPIP().toString().c_str());

  ws.onEvent(onWsEvent);
  server.addHandler(&ws);

  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    req->send_P(200, "text/html", INDEX_HTML);
  });

  server.on("/update", HTTP_POST,
    [](AsyncWebServerRequest* req) {
      bool ok = !Update.hasError();
      req->send(200, "text/plain", ok ? "Update OK! Restarting..." : "Update GAGAL!");
      if (ok) {
        delay(400);
        ESP.restart();
      } else {
        g_audioMuted = false;
      }
    },
    [](AsyncWebServerRequest* req, String filename, size_t index, uint8_t* data, size_t len, bool final) {
      (void)req;
      (void)filename;
      if (!index) {
        g_audioMuted = true;
        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) Update.printError(Serial);
      }
      if (!Update.hasError() && Update.write(data, len) != len) Update.printError(Serial);
      if (final) {
        if (!Update.end(true)) {
          Update.printError(Serial);
          g_audioMuted = false;
        }
      }
    }
  );

  server.begin();
}

void loop() {
  ws.cleanupClients();
  vTaskDelay(pdMS_TO_TICKS(50));
}
