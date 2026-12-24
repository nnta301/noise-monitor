#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <time.h>
#include "noise_alert.h"
#include "noise_telemetry.h"
#if __has_include("config.local.h")
#include "config.local.h"
#else
#include "config.example.h"
#endif
// Defaults keep an existing config.local.h valid. Set the pin to -1 to disable.
#ifndef NOISE_LED_PIN
#define NOISE_LED_PIN 25
#endif
#ifndef NOISE_LED_LEVEL
#define NOISE_LED_LEVEL 170
#endif
#ifndef NOISE_ALERT_MEDIAN
#define NOISE_ALERT_MEDIAN 65
#endif

static_assert(NOISE_SAMPLE_PERIOD_US >= 100 && NOISE_SAMPLE_PERIOD_US <= 10000,
              "Choose a sampling period between 100 and 10000 us");
static_assert(NOISE_CLIP_LOW >= 0 && NOISE_CLIP_HIGH <= 4095 &&
              NOISE_CLIP_LOW < NOISE_CLIP_HIGH, "Invalid clipping thresholds");

static_assert(NOISE_LED_PIN == -1 || NOISE_LED_PIN == 25 || NOISE_LED_PIN == 26,
              "The alert LED needs a DAC pin (25 or 26), or -1 to disable it");
static_assert(NOISE_LED_LEVEL >= 0 && NOISE_LED_LEVEL <= 255, "Invalid LED level");
static_assert(NOISE_ALERT_MEDIAN > 0 && NOISE_ALERT_MEDIAN <= 4095,
              "Invalid alert threshold");

QueueHandle_t batches;
char bootId[37];
String deviceId;

// Dim with a steady DAC voltage: PWM edges could couple into the microphone
// signal, raise the reading, and keep the alert on.
static void setLed(bool on) {
  if (NOISE_LED_PIN >= 0) dacWrite(NOISE_LED_PIN, on ? NOISE_LED_LEVEL : 0);
}

static int64_t currentSyncedEpochSec() {
  const time_t now = time(nullptr);
  return now >= 1700000000 ? static_cast<int64_t>(now) : 0;
}

// Serialize once per packet so every resend has identical content.
static bool serializeBatch(const noise::Batch& batch, String& body, bool& synced) {
  StaticJsonDocument<2048> json;
  char isoBuf[25];
  const char* measuredAtIso = nullptr;
  if (batch.measuredEpochSec >= 1700000000) {
    const time_t t = static_cast<time_t>(batch.measuredEpochSec);
    struct tm utc;
    if (gmtime_r(&t, &utc) != nullptr &&
        strftime(isoBuf, sizeof(isoBuf), "%Y-%m-%dT%H:%M:%SZ", &utc) > 0) {
      measuredAtIso = isoBuf;
    }
  }
  synced = measuredAtIso != nullptr;
  noise::fillTelemetry(json, batch, deviceId.c_str(), bootId, NOISE_TIMEZONE, measuredAtIso);
  body = "";
  return !json.overflowed() && serializeJson(json, body) > 0;
}

static noise::Delivery postBatch(const noise::Batch& batch, const String& body,
                                 bool synced, unsigned attempt) {
  // This initial transport is explicitly for a local HTTP test network.
  // HTTPS needs certificate provisioning before Internet deployment.
  const String endpoint(NOISE_ENDPOINT);
  if (!endpoint.startsWith("http://")) {
    Serial.println("network configuration error: local HTTP endpoint required");
    return noise::Delivery::kReject;
  }
  WiFiClient client;
  HTTPClient http;
  http.useHTTP10(true);
  http.setConnectTimeout(2000);
  http.setTimeout(5000);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  if (!http.begin(client, endpoint)) {
    Serial.println("network initialization failure");
    return noise::Delivery::kReject;
  }
  http.addHeader("Content-Type", "application/json");
  if (strlen(NOISE_DEVICE_KEY)) http.addHeader("X-Device-Key", NOISE_DEVICE_KEY);
  const int status = http.POST(body);
  bool acknowledged = false;
  if (status == 202) {
    StaticJsonDocument<512> response;
    // Parse from the bounded response document without retaining the body.
    const auto error = deserializeJson(response, http.getStream());
    acknowledged = !error && noise::matchesAcknowledgement(
        response.as<JsonVariantConst>(), batch, deviceId.c_str(), bootId);
  }
  Serial.printf("network sequence=%llu sync=%s attempt=%u http_status=%d acknowledged=%s\n",
                batch.sequence, synced ? "synced" : "monotonic", attempt,
                status, acknowledged ? "true" : "false");
  http.end();
  return noise::classifyDelivery(status, acknowledged);
}

void upload(void*) {
  WiFi.mode(WIFI_STA);
  // Modem sleep delays traffic; this device is mains powered.
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  uint64_t reconnectAt = 0;
  bool ntpConfigured = false;
  noise::Batch batch;
  String body;
  bool pending = false, synced = false;
  unsigned attempt = 0;
  for (;;) {
    if (WiFi.status() != WL_CONNECTED && esp_timer_get_time() >= reconnectAt) {
      WiFi.begin(NOISE_WIFI_SSID, NOISE_WIFI_PASSWORD);
      reconnectAt = esp_timer_get_time() + 10000000ULL;
    }
    if (WiFi.status() == WL_CONNECTED && !ntpConfigured) {
      configTime(0, 0, "pool.ntp.org", "time.google.com", "time.nist.gov");
      ntpConfigured = true;
    }
    if (!pending) {
      if (xQueueReceive(batches, &batch, pdMS_TO_TICKS(100)) != pdTRUE) continue;
      if (!serializeBatch(batch, body, synced)) {
        Serial.printf("network serialization failure sequence=%llu\n", batch.sequence);
        continue;
      }
      pending = true;
      attempt = 0;
    }
    if (noise::uploadExpired(batch, esp_timer_get_time() / 1000)) {
      Serial.printf("network upload expired; dropped sequence=%llu attempts=%u\n",
                    batch.sequence, attempt);
      pending = false;
      continue;
    }
    if (WiFi.status() != WL_CONNECTED) {
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    const auto result = postBatch(batch, body, synced, ++attempt);
    if (result == noise::Delivery::kRetry) {
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    if (result == noise::Delivery::kReject)
      Serial.printf("network upload rejected; dropped sequence=%llu\n", batch.sequence);
    pending = false;
  }
}

void sample(void*) {
  noise::Batch batch;
  uint64_t windowStart = esp_timer_get_time();
  batch.measuredMs = windowStart / 1000;
  batch.measuredEpochSec = currentSyncedEpochSec();
  uint64_t nextSample = windowStart;
  noise::Second second;
  noise::SustainedAlert alert(NOISE_ALERT_MEDIAN);
  unsigned window = 0, slot = 0;
  for (;;) {
    const uint64_t now = esp_timer_get_time();
    // Close every elapsed slot before taking a new reading. Missed windows
    // remain missing instead of compressing a scheduling pause into the past.
    while (now >= windowStart + noise::kWindowUs) {
      second.finishWindow();
      windowStart += noise::kWindowUs;
      if (++window == noise::kWindows) {
        auto feature = second.finish();
        batch.features[slot++] = feature;
        Serial.printf("sensor samples=%u invalid=%u clipped=%u windows=%u median=%d peak=%d flag=%s\n",
                      feature.samples, feature.invalid, feature.clipped, feature.windows,
                      feature.median, feature.peak, feature.flag);
        const bool wasActive = alert.active();
        if (alert.update(feature) != wasActive) {
          setLed(alert.active());
          Serial.printf("alert state=%s loud_seconds=%u threshold=%d\n",
                        alert.active() ? "on" : "off", alert.loudSeconds(),
                        NOISE_ALERT_MEDIAN);
        }
        second = noise::Second{};
        window = 0;
        if (slot == noise::kBatchSeconds) {
          if (xQueueSend(batches, &batch, 0) != pdTRUE)
            Serial.printf("network queue full; dropped sequence=%llu\n", batch.sequence);
          ++batch.sequence;
          batch.measuredMs = windowStart / 1000;
          batch.measuredEpochSec = currentSyncedEpochSec();
          slot = 0;
        }
      }
    }
    if (now >= nextSample) {
      second.sample(analogRead(NOISE_ADC_PIN), NOISE_CLIP_LOW, NOISE_CLIP_HIGH);
      nextSample = now + NOISE_SAMPLE_PERIOD_US;
    }
    // Yield regularly to the RTOS without waiting on networking.
    vTaskDelay(1);
  }
}

void setup() {
  Serial.begin(115200);
  if (!NOISE_HARDWARE_CONFIRMED) {
    Serial.println("Hardware unconfirmed: set config.local.h before sampling");
    return;
  }
  // A short flash at boot confirms the LED wiring.
  setLed(true);
  delay(500);
  setLed(false);
  uint8_t uuid[16];
  esp_fill_random(uuid, sizeof(uuid));
  uuid[6] = (uuid[6] & 0x0f) | 0x40;
  uuid[8] = (uuid[8] & 0x3f) | 0x80;
  snprintf(bootId, sizeof(bootId),
           "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
           uuid[0], uuid[1], uuid[2], uuid[3], uuid[4], uuid[5], uuid[6], uuid[7],
           uuid[8], uuid[9], uuid[10], uuid[11], uuid[12], uuid[13], uuid[14], uuid[15]);
  WiFi.mode(WIFI_STA);
  deviceId = WiFi.macAddress();
  analogReadResolution(12);
  analogSetPinAttenuation(NOISE_ADC_PIN, ADC_11db);
  batches = xQueueCreate(noise::kUploadQueueLength, sizeof(noise::Batch));
  if (!batches) { Serial.println("Queue allocation failed"); return; }
  // Classic dual-core ESP32: networking cannot block the measurement task.
  if (xTaskCreatePinnedToCore(upload, "upload", 8192, nullptr, 1, nullptr, 0) != pdPASS ||
      xTaskCreatePinnedToCore(sample, "sample", 4096, nullptr, 2, nullptr, 1) != pdPASS) {
    Serial.println("Task allocation failed; restarting");
    ESP.restart();
  }
}

void loop() { delay(1000); }
