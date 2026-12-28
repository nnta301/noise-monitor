#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sntp.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <atomic>
#include <sys/time.h>
#include <time.h>
#include "noise_alert.h"
#include "noise_baseline.h"
#include "noise_backlog.h"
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
#ifndef NOISE_ALERT_AUTO
#define NOISE_ALERT_AUTO true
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

// The system clock survives a software reset, so a plausible time is not proof
// of synchronization. Trust it only after NTP has answered during this boot.
static std::atomic<bool> clockSynced{false};
static void onTimeSync(struct timeval*) { clockSynced = true; }

static int64_t epochNowMs() {
  struct timeval now;
  gettimeofday(&now, nullptr);
  return static_cast<int64_t>(now.tv_sec) * 1000 + now.tv_usec / 1000;
}

static int64_t currentSyncedEpochSec() {
  return clockSynced ? epochNowMs() / 1000 : 0;
}

// One file per chunk: written once, then deleted after delivery.
struct FlashStore {
  static String path(uint32_t id) {
    char name[16];
    snprintf(name, sizeof(name), "/q/%08lx", static_cast<unsigned long>(id));
    return name;
  }
  bool begin() {
    ready = LittleFS.begin(true) && (LittleFS.exists("/q") || LittleFS.mkdir("/q"));
    return ready;
  }
  std::vector<uint32_t> list() {
    std::vector<uint32_t> ids;
    if (!ready) return ids;
    File directory = LittleFS.open("/q");
    for (File file = directory.openNextFile(); file; file = directory.openNextFile())
      ids.push_back(strtoul(file.name(), nullptr, 16));
    std::sort(ids.begin(), ids.end());
    return ids;
  }
  bool write(uint32_t id, const uint8_t* data, size_t length) {
    if (!ready) return false;
    File file = LittleFS.open(path(id), "w");
    if (!file) return false;
    const bool complete = file.write(data, length) == length;
    file.close();
    return complete;
  }
  size_t read(uint32_t id, uint8_t* data, size_t capacity) {
    File file = LittleFS.open(path(id), "r");
    return file ? file.read(data, capacity) : 0;
  }
  void remove(uint32_t id) { if (ready) LittleFS.remove(path(id)); }
  bool ready = false;
};
FlashStore flashStore;

// Serialize once per packet so every resend has identical content.
static bool serializeBatch(const noise::StoredBatch& stored, String& body, bool& synced) {
  const noise::Batch& batch = stored.batch;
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
  noise::fillTelemetry(json, batch, deviceId.c_str(), stored.bootId, NOISE_TIMEZONE, measuredAtIso);
  body = "";
  return !json.overflowed() && serializeJson(json, body) > 0;
}

static noise::Delivery postBatch(const noise::StoredBatch& stored, const char* source) {
  const noise::Batch& batch = stored.batch;
  String body;
  bool synced = false;
  if (!serializeBatch(stored, body, synced)) {
    Serial.printf("network serialization failure sequence=%llu\n", batch.sequence);
    return noise::Delivery::kReject;
  }
  const String endpoint(NOISE_ENDPOINT);
#ifdef NOISE_CA_CERT
  // Only a server certificate signed by this CA is accepted.
  static_assert(sizeof(NOISE_CA_CERT) > 1, "NOISE_CA_CERT is empty");
  const bool endpointValid = endpoint.startsWith("https://");
  WiFiClientSecure client;
  client.setCACert(NOISE_CA_CERT);
  client.setHandshakeTimeout(10);
#else
  // Plain HTTP is for a trusted local test network only.
  const bool endpointValid = endpoint.startsWith("http://");
  WiFiClient client;
#endif
  if (!endpointValid) {
    Serial.println("network configuration error: use https:// with NOISE_CA_CERT, else http://");
    return noise::Delivery::kReject;
  }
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
        response.as<JsonVariantConst>(), batch, deviceId.c_str(), stored.bootId);
  }
  Serial.printf("network sequence=%llu sync=%s source=%s http_status=%d acknowledged=%s\n",
                batch.sequence, synced ? "synced" : "monotonic", source,
                status, acknowledged ? "true" : "false");
  http.end();
  return noise::classifyDelivery(status, acknowledged);
}

// Packets measured before the first NTP answer of this boot can still be dated.
static void fillMissingTime(noise::StoredBatch& stored) {
  if (stored.batch.measuredEpochSec == 0 && clockSynced && strcmp(stored.bootId, bootId) == 0)
    stored.batch.measuredEpochSec = noise::resolveEpochSec(
        stored.batch.measuredMs, esp_timer_get_time() / 1000, epochNowMs());
}

void upload(void*) {
  WiFi.mode(WIFI_STA);
  // Modem sleep delays traffic; this device is mains powered.
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  sntp_set_time_sync_notification_cb(onTimeSync);
  uint64_t reconnectAt = 0;
  bool ntpConfigured = false, healthy = true;
  noise::Backlog<FlashStore> backlog(flashStore);
  backlog.begin();
  if (!backlog.empty()) Serial.printf("backlog restored chunks=%u\n", backlog.chunks());
  noise::StoredBatch live, old;
  for (;;) {
    const bool connected = WiFi.status() == WL_CONNECTED;
    if (!connected && esp_timer_get_time() >= reconnectAt) {
      WiFi.begin(NOISE_WIFI_SSID, NOISE_WIFI_PASSWORD);
      reconnectAt = esp_timer_get_time() + 10000000ULL;
    }
    if (connected && !ntpConfigured) {
      configTime(0, 0, "pool.ntp.org", "time.google.com", "time.nist.gov");
      ntpConfigured = true;
    }
    // New packets always go first, so the dashboard stays current while an
    // earlier outage is being filled in.
    if (xQueueReceive(batches, &live.batch, pdMS_TO_TICKS(100)) == pdTRUE) {
      strlcpy(live.bootId, bootId, sizeof(live.bootId));
      noise::Delivery result = noise::Delivery::kRetry;
      if (connected) {
        fillMissingTime(live);
        // After a failure one probe per packet keeps up with new measurements.
        const unsigned attempts = healthy ? 3 : 1;
        for (unsigned i = 0; i < attempts && result == noise::Delivery::kRetry; ++i) {
          if (i) vTaskDelay(pdMS_TO_TICKS(1000));
          result = postBatch(live, "live");
        }
      }
      healthy = result != noise::Delivery::kRetry;
      if (result == noise::Delivery::kReject) {
        Serial.printf("network upload rejected; dropped sequence=%llu\n", live.batch.sequence);
      } else if (result == noise::Delivery::kRetry) {
        backlog.push(live);
        Serial.printf("backlog stored sequence=%llu ram=%u chunks=%u dropped=%lu\n",
                      live.batch.sequence, backlog.inRam(), backlog.chunks(),
                      static_cast<unsigned long>(backlog.dropped()));
      }
      continue;
    }
    if (!connected || !healthy || !backlog.front(old)) continue;
    fillMissingTime(old);
    const auto result = postBatch(old, "backlog");
    if (result == noise::Delivery::kRetry) {
      healthy = false;
      continue;
    }
    if (result == noise::Delivery::kReject)
      Serial.printf("network upload rejected; dropped sequence=%llu\n", old.batch.sequence);
    backlog.pop();
    if (backlog.empty()) Serial.println("backlog empty");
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
  static noise::Baseline baseline;  // too large for this task's stack
  batch.alertThreshold = alert.threshold();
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
        if (NOISE_ALERT_AUTO && baseline.update(feature))
          Serial.printf("baseline level=%d threshold=%d\n", baseline.level(),
                        baseline.threshold());
        const bool wasActive = alert.active();
        if (alert.update(feature) != wasActive) {
          setLed(alert.active());
          Serial.printf("alert state=%s loud_seconds=%u threshold=%d\n",
                        alert.active() ? "on" : "off", alert.loudSeconds(),
                        alert.threshold());
        }
        second = noise::Second{};
        window = 0;
        if (slot == noise::kBatchSeconds) {
          if (xQueueSend(batches, &batch, 0) != pdTRUE)
            Serial.printf("network queue full; dropped sequence=%llu\n", batch.sequence);
          ++batch.sequence;
          // Changed only between batches, so one value describes a whole packet.
          if (baseline.ready()) alert.setThreshold(baseline.threshold());
          batch.alertThreshold = alert.threshold();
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
  // Formatting blocks both cores, so prepare flash before sampling starts.
  if (!flashStore.begin()) Serial.println("Flash backlog unavailable; using RAM only");
  analogReadResolution(12);
  analogSetPinAttenuation(NOISE_ADC_PIN, ADC_11db);
  batches = xQueueCreate(noise::kUploadQueueLength, sizeof(noise::Batch));
  if (!batches) { Serial.println("Queue allocation failed"); return; }
  // Classic dual-core ESP32: networking cannot block the measurement task.
  if (xTaskCreatePinnedToCore(upload, "upload", 12288, nullptr, 1, nullptr, 0) != pdPASS ||
      xTaskCreatePinnedToCore(sample, "sample", 6144, nullptr, 2, nullptr, 1) != pdPASS) {
    Serial.println("Task allocation failed; restarting");
    ESP.restart();
  }
}

void loop() { delay(1000); }
