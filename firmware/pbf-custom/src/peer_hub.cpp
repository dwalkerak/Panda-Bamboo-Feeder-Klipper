#include "peer_hub.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include "io.h"
#include "moonraker.h"
#include "settings.h"

namespace peer_hub {
namespace {

constexpr uint32_t kPollMs = 200;
constexpr uint32_t kHttpTimeoutMs = 300;
SemaphoreHandle_t lock = nullptr;
String cached_address;  // guarded by lock
hub::TimedReading cached;  // guarded by lock

hub::State decodeStatus(JsonObjectConst status) {
  const JsonVariantConst main = status["hub"]["main"];
  const JsonVariantConst ext = status["hub"]["ext"];
  if (strcmp(status["hub_source"] | "", "local") != 0 ||
      !main.is<bool>() || !ext.is<bool>()) return hub::State::kUnavailable;
  return hub::fromSensors(main.as<bool>(), ext.as<bool>());
}

void publish(const String &address, hub::State reading, uint32_t sampled_at) {
  xSemaphoreTake(lock, portMAX_DELAY);
  cached_address = address;
  cached.refresh(reading, sampled_at);
  xSemaphoreGive(lock);
}

void poll(HTTPClient &http, const String &address, const JsonDocument &filter) {
  // Age the reading from when the request began. A slow response cannot extend its lease.
  const uint32_t sampled_at = millis();
  if (!http.begin("http://" + address + "/api/status")) return;
  const int code = http.GET();
  const String body = code == HTTP_CODE_OK ? http.getString() : String();
  http.end();
  if (code != HTTP_CODE_OK) return;  // transient errors leave the last reading to expire

  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return;
  if (io::hubState() != hub::State::kUnavailable) {
    publish(address, hub::State::kUnavailable, sampled_at);
  } else {
    // A valid response without a physical hub is an explicit disconnect, including remote peers.
    publish(address, decodeStatus(doc.as<JsonObjectConst>()), sampled_at);
  }
}

void task(void *) {
  HTTPClient http;
  http.setConnectTimeout(kHttpTimeoutMs);
  http.setTimeout(kHttpTimeoutMs);
  http.setReuse(true);
  JsonDocument filter;
  filter["hub_source"] = true;
  filter["hub"]["main"] = true;
  filter["hub"]["ext"] = true;
  String address;
  for (;;) {
    const String configured = moonraker::snapshot().via_usb ? String() : settings::remoteHubAddress();
    if (address != configured) {
      address = configured;
      publish(address, hub::State::kUnavailable, millis());
    }
    if (!address.isEmpty()) {
      if (io::hubState() != hub::State::kUnavailable || address == WiFi.localIP().toString()) {
        publish(address, hub::State::kUnavailable, millis());
      } else if (WiFi.status() == WL_CONNECTED) {
        poll(http, address, filter);
      }
    }
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
}

}  // namespace

void begin() {
  lock = xSemaphoreCreateMutex();
  if (lock) xTaskCreatePinnedToCore(task, "peer_hub", 6144, nullptr, 1, nullptr, 0);
}

hub::State state(const String &address) {
  if (!lock || io::hubState() != hub::State::kUnavailable) return hub::State::kUnavailable;
  xSemaphoreTake(lock, portMAX_DELAY);
  const auto reading = address == cached_address ? cached.state(millis()) : hub::State::kUnavailable;
  xSemaphoreGive(lock);
  return reading;
}

}  // namespace peer_hub
