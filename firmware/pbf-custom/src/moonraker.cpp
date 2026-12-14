#include "moonraker.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>

#include <atomic>
#include <vector>

#include "logbuf.h"
#include "settings.h"

namespace moonraker {
namespace {

constexpr uint32_t kStaleMs = 3000;
constexpr uint32_t kHttpTimeoutMs = 1500;
constexpr uint32_t kGcodeTimeoutMs = 15000;  // PAUSE waits for the moves to finish
constexpr uint32_t kStatusConnectTimeoutMs = 1000;
constexpr uint32_t kHubHeartbeatMs = 1000;
constexpr size_t kGcodeLen = 200;
constexpr const char *kQuery =
    "/printer/objects/query?print_stats=state,filament_used&webhooks=state"
    "&motion_report=live_extruder_velocity,live_position"
    "&extruder=temperature,target,can_extrude";
// Only appended once the objects are known to exist. Current Klipper answers an unknown object
// with nulls, but that is not promised anywhere, and asking for nothing is cheaper anyway.
constexpr const char *kPbfQuery = "&gcode_macro%20PBF=mode";
constexpr const char *kDisplayQuery = "&display_status=message";
constexpr const char *kObjectList = "/printer/objects/list";
constexpr uint32_t kProbeMs = 60000;  // re-check this often while something is missing
constexpr uint32_t kMacroProbeMs = 5000;
constexpr const char *kMacroStatusObject = "gcode_macro _PBF_STATUS";
constexpr const char *kMarker = "PBF:";
// Printers name their sensors freely, so the list of what exists comes from the printer, and the
// setting (or a guess, see pickSensor) picks one. Only switch sensors: a filament_motion_sensor
// reports "not detected" from boot until the filament moves, which would read as an empty
// extruder and stop the buffer from topping up.
constexpr const char *kSensorTypes[] = {"filament_switch_sensor "};

struct GcodeItem {
  char script[kGcodeLen];
  bool quiet;
  uint32_t selection_generation;
};

enum SensorBit : uint32_t {
  kSampled = 1 << 0,
  kInlet = 1 << 1,
  kGear = 1 << 2,
  kHubAvailable = 1 << 3,
  kHub = 1 << 4,
  kExt = 1 << 5,
  kBuffer = 1 << 6,
  kMotor = 1 << 7,
};

struct SensorField {
  const char *name;
  SensorBit bit;
  bool needs_hub;
};

constexpr SensorField kSensorFields[] = {
    {"inlet", kInlet, false}, {"gear", kGear, false}, {"hub", kHub, true},
    {"ext", kExt, true}, {"buffer", kBuffer, false}, {"motor", kMotor, false},
};

std::atomic<uint32_t> reported_sensors{0};
std::atomic<const char *> reported_action_state{nullptr};
std::atomic<uint32_t> idle_generation{0};
bool macro_link_present = false;
uint32_t macro_probe_ms = 0;
String sensor_variable;
String info_variable;

struct TelemetryPost {
  uint32_t last_ms = 0;
  bool failed = false;
};
TelemetryPost sensor_post;
TelemetryPost info_post;

SemaphoreHandle_t lock = nullptr;
QueueHandle_t gcode_queue = nullptr;
Snapshot shared;              // guarded by lock
std::atomic<bool> usb_active{false};
Snapshot usb_printer;          // guarded by lock
hub::TimedReading usb_hub;    // guarded by lock
uint32_t usb_printer_ms = 0;
struct UsbGcode {
  uint32_t id;
  char script[kGcodeLen];
};
constexpr size_t kUsbQueueSize = 4;
UsbGcode usb_queue[kUsbQueueSize];
size_t usb_head = 0;
size_t usb_count = 0;
uint32_t usb_next_id = 0;
hub::RemoteReading remote_hub; // guarded by lock
String remote_hub_source;      // task only
uint32_t last_ok_ms = 0;      // guarded by lock
bool was_fresh = false;       // task only
bool macro_present = false;   // task only: [gcode_macro PBF] is in the printer config
bool display_present = false; // task only: display_status is queryable (M117 marker channel)
bool probed = false;
uint32_t probe_ms = 0;
String probed_sensor_setting; // task only: the sensor setting the last probe resolved
String sensor_obj;            // task only: the sensor being polled, "" = none
String extra_query;           // task only: the parts of the query that are safe to ask for
String sensors_json = "{\"found\":[],\"active\":\"\"}";  // guarded by lock
Link link_cfg;                // task only: copied from the settings once per loop
uint8_t poll_fails = 0;
std::atomic<int> gcode_pending{0};  // queued + in flight

PrintState parseState(const char *s) {
  if (!s) return PrintState::kUnknown;
  if (!strcmp(s, "standby")) return PrintState::kStandby;
  if (!strcmp(s, "printing")) return PrintState::kPrinting;
  if (!strcmp(s, "paused")) return PrintState::kPaused;
  if (!strcmp(s, "complete")) return PrintState::kComplete;
  if (!strcmp(s, "cancelled")) return PrintState::kCancelled;
  if (!strcmp(s, "error")) return PrintState::kError;
  return PrintState::kUnknown;
}

const char *pname() { return link_cfg.name.c_str(); }

String baseUrl() { return "http://" + link_cfg.host + ":" + String(link_cfg.port); }

// Every request goes through here so the API key rides along. HTTPClient drops added headers at
// end(), so it has to be added each time.
bool openRequest(HTTPClient &http, const String &path, uint32_t timeout_ms) {
  if (usb_active.load()) return false;
  http.setTimeout(timeout_ms);
  if (!http.begin(baseUrl() + path)) return false;
  if (link_cfg.api_key.length()) http.addHeader("X-Api-Key", link_cfg.api_key);
  return true;
}

// Moonraker answers 401/403 when it neither trusts the feeder's address nor gets a valid key.
// Say once what to do about it; a working poll clears it again.
volatile int auth_code = 0;

void noteHttpCode(int code) {
  if (code != 401 && code != 403) return;
  if (auth_code != code) {
    logbuf::logf("%s: Moonraker refused the feeder (HTTP %d): %s", pname(), code,
                 link_cfg.api_key.length()
                     ? "the API key in the settings is wrong"
                     : "set its API key in the settings, or add the feeder's IP to "
                       "[authorization] trusted_clients in moonraker.conf");
  }
  auth_code = code;
}

String urlEncode(const String &v) {
  String out;
  for (size_t i = 0; i < v.length(); i++) {
    char c = v[i];
    if (isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.') {
      out += c;
    } else {
      char hex[4];
      snprintf(hex, sizeof(hex), "%%%02X", (uint8_t)c);
      out += hex;
    }
  }
  return out;
}

// Every filament sensor in the printer's object list, in config order.
std::vector<String> findSensors(const String &body) {
  std::vector<String> found;
  int at = 0;
  while ((at = body.indexOf("\"filament_", at)) >= 0) {
    at++;  // past the quote
    for (const char *type : kSensorTypes) {
      if (!body.startsWith(type, at)) continue;
      int end = body.indexOf('"', at);
      if (end > at) found.push_back(body.substring(at, end));
      break;
    }
  }
  return found;
}

String shortName(const String &obj) {
  int sp = obj.indexOf(' ');
  return sp < 0 ? obj : obj.substring(sp + 1);
}

// The setting names a sensor (with or without its type), says "none", or is empty: then guess.
// A sensor at the toolhead is the one that knows the filament reached the extruder, and
// toolhead boards are usually configured after the frame, so the last one listed wins.
String pickSensor(const std::vector<String> &found, const String &setting) {
  if (setting == "none" || found.empty()) return "";
  if (setting.length()) {
    for (const String &obj : found) {
      if (obj.equalsIgnoreCase(setting) || shortName(obj).equalsIgnoreCase(setting)) return obj;
    }
    return "";
  }
  for (const char *hint : {"toolhead", "extruder", "nozzle", "head", "tool"}) {
    for (const String &obj : found) {
      String n = shortName(obj);
      n.toLowerCase();
      if (n.indexOf(hint) >= 0) return obj;
    }
  }
  return found.back();
}

// The printer config can change at any Klipper restart, so this is a plain substring check on
// the object list rather than something cached forever.
void probeObjects(HTTPClient &http) {
  if (!openRequest(http, kObjectList, kHttpTimeoutMs)) return;
  int code = http.GET();
  noteHttpCode(code);
  bool ok = code == 200;
  String body = ok ? http.getString() : String();
  http.end();
  if (!ok) return;  // printer not answering yet: try again on the next loop
  probed = true;
  probe_ms = millis();
  bool macro = body.indexOf("\"gcode_macro PBF\"") >= 0;
  bool disp = body.indexOf("\"display_status\"") >= 0;
  std::vector<String> found = findSensors(body);
  String sensor = pickSensor(found, link_cfg.sensor);
  static bool sensor_logged = false;
  bool sensor_news = !sensor_logged || sensor != sensor_obj || link_cfg.sensor != probed_sensor_setting;
  sensor_logged = true;
  if (macro != macro_present || disp != display_present) {
    logbuf::logf("%s: unload signal: M117 marker %s, [gcode_macro PBF] %s", pname(),
                 disp ? "on" : "unavailable", macro ? "found" : "not in the printer config");
  }
  probed_sensor_setting = link_cfg.sensor;
  macro_present = macro;
  display_present = disp;
  sensor_obj = sensor;
  extra_query = String(macro ? kPbfQuery : "") + (disp ? kDisplayQuery : "");
  if (sensor.length()) extra_query += "&" + urlEncode(sensor) + "=filament_detected";
  if (sensor_news) {
    String names;
    for (const String &obj : found) names += (names.length() ? ", " : "") + shortName(obj);
    if (sensor.length()) {
      logbuf::logf("%s: filament sensor \"%s\" (%s; found: %s)", pname(), shortName(sensor).c_str(),
                   link_cfg.sensor.length() ? "chosen in the settings" : "picked automatically",
                   names.c_str());
    } else if (link_cfg.sensor == "none") {
      logbuf::logf("%s: filament sensor not used (turned off in the settings)", pname());
    } else if (link_cfg.sensor.length()) {
      logbuf::logf("%s: filament sensor \"%s\" not found (found: %s)", pname(),
                   link_cfg.sensor.c_str(), names.length() ? names.c_str() : "none");
    } else {
      logbuf::logf("%s: no filament sensor found, loads stop by distance only", pname());
    }
  }
  String json = "{\"found\":[";
  for (size_t i = 0; i < found.size(); i++) {
    if (i) json += ',';
    logbuf::appendJsonString(json, shortName(found[i]).c_str());
  }
  json += "],\"active\":";
  logbuf::appendJsonString(json, shortName(sensor).c_str());
  json += '}';
  xSemaphoreTake(lock, portMAX_DELAY);
  sensors_json = json;
  xSemaphoreGive(lock);
}

// M117 PBF:FREE releases the gear; M117 PBF:FOLLOW asks the feeder to mirror positive and
// negative K1 E motion. Tokens are case-insensitive because hand-written G-code commonly uses
// lower case.
// Read with strstr so a prefix such as Mobileraker's own "$MR$:" does not hide the marker.
bool startsWithNoCase(const char *value, const char *token) {
  while (*token) {
    char a = *value++;
    char b = *token++;
    if (a >= 'a' && a <= 'z') a -= 'a' - 'A';
    if (b >= 'a' && b <= 'z') b -= 'a' - 'A';
    if (a != b) return false;
  }
  return true;
}

const char *findNoCase(const char *value, const char *token) {
  for (; *value; ++value) {
    if (startsWithNoCase(value, token)) return value;
  }
  return nullptr;
}

uint8_t markerMode(const char *msg) {
  if (!msg) return 0;
  const char *p = findNoCase(msg, kMarker);
  if (!p) return 0;
  p += strlen(kMarker);
  if (startsWithNoCase(p, "FREE")) return 1;
  if (startsWithNoCase(p, "FOLLOW")) return 2;
  return 0;
}

bool queryStatus(HTTPClient &http, const String &query, JsonDocument &doc) {
  if (!openRequest(http, query, kHttpTimeoutMs)) return false;
  int code = http.GET();
  noteHttpCode(code);
  if (code != 200) {
    http.end();
    return false;
  }
  auth_code = 0;
  DeserializationError err = deserializeJson(doc, http.getString());
  http.end();
  return !err && doc["result"]["status"].is<JsonObject>();
}

bool poll(HTTPClient &http, bool require_selection) {
  JsonDocument doc;
  if (!queryStatus(http, String(kQuery) + extra_query, doc)) return false;
  JsonObjectConst st = doc["result"]["status"];
  Snapshot snap;
  snap.fresh = true;
  snap.klippy_ready = strcmp(st["webhooks"]["state"] | "", "ready") == 0;
  if (require_selection && !snap.klippy_ready) return false;
  snap.print_state = parseState(st["print_stats"]["state"] | "");
  snap.filament_used = st["print_stats"]["filament_used"] | 0.0f;
  snap.extruder_velocity = st["motion_report"]["live_extruder_velocity"] | 0.0f;
  snap.extruder_pos = st["motion_report"]["live_position"][3] | 0.0f;
  if (sensor_obj.length()) {
    JsonVariantConst sensor = st[sensor_obj]["filament_detected"];
    snap.ext_sensor_present = !sensor.isNull();
    snap.ext_sensor = sensor | false;
  }
  snap.nozzle_temp = st["extruder"]["temperature"] | 0.0f;
  snap.nozzle_target = st["extruder"]["target"] | 0.0f;
  snap.nozzle_known = !st["extruder"]["target"].isNull();
  snap.can_extrude = st["extruder"]["can_extrude"] | false;
  snap.pbf_macro = macro_present;
  snap.pbf_display = display_present;
  // Klipper stores the variable as whatever literal the config or SET_GCODE_VARIABLE gave it,
  // so read it as a number and round: "1" and "1.0" both mean the same thing.
  float mode = st["gcode_macro PBF"]["mode"] | 0.0f;
  uint8_t macro_mode = (uint8_t)constrain((int)lroundf(mode), 0, 255);
  uint8_t marker_mode = markerMode(st["display_status"]["message"] | "");
  snap.pbf_from_m117 = marker_mode != 0;
  // Either channel is enough, so whichever one the G-code uses works without a setting.
  snap.pbf_mode = marker_mode ? marker_mode : macro_mode;
  xSemaphoreTake(lock, portMAX_DELAY);
  PrintState before = shared.print_state;
  snap.selection_generation = shared.selection_generation;
  snap.selection_ready = require_selection;
  shared = snap;
  last_ok_ms = millis();
  xSemaphoreGive(lock);
  if (before != snap.print_state) {
    logbuf::logf("%s: print state %s -> %s", pname(), printStateName(before),
                 printStateName(snap.print_state));
  }
  return true;
}

int postGcode(HTTPClient &http, const char *script, uint32_t timeout_ms) {
  if (!openRequest(http, "/printer/gcode/script", timeout_ms)) return 0;
  http.addHeader("Content-Type", "application/json");
  JsonDocument body;
  body["script"] = script;
  String payload;
  serializeJson(body, payload);
  int code = http.POST(payload);
  http.end();
  return code;
}

bool sensorsMatch(JsonObjectConst sensors, uint32_t sample) {
  for (const SensorField &field : kSensorFields) {
    const JsonVariantConst value = sensors[field.name];
    if (field.needs_hub && !(sample & kHubAvailable)) {
      if (!value.is<JsonVariantConst>() || !value.isNull()) return false;
    } else if (!value.is<bool>() || value.as<bool>() != bool(sample & field.bit)) {
      return false;
    }
  }
  return true;
}

String sensorStatusScript(const String &name, uint32_t sample, uint32_t now) {
  String script = "PBF_SET NAME=" + name + " VARIABLE=sensors VALUE=\"{";
  bool first = true;
  for (const SensorField &field : kSensorFields) {
    if (!first) script += ',';
    first = false;
    script += '\'';
    script += field.name;
    script += "':";
    if (field.needs_hub && !(sample & kHubAvailable)) {
      script += "None";
    } else {
      script += sample & field.bit ? "True" : "False";
    }
  }
  if (sample & kHubAvailable) script += ",'hub_sample':" + String(now);
  script += "}\"";
  return script;
}

String infoStatusScript(const String &name, const String &address, const char *state, bool active) {
  return "PBF_SET NAME=" + name + " VARIABLE=info VALUE=\"{'address':'" + address +
         "','state':'" + state + "','active':" + (active ? "True" : "False") + "}\"";
}

void postTelemetry(HTTPClient &http, TelemetryPost &post, const char *field, const String &script) {
  const uint32_t interval = post.failed ? link_cfg.post_retry_ms : link_cfg.poll_interval_ms;
  if (millis() - post.last_ms < interval) return;
  // The Moonraker task owns both telemetry posts. This call returns after HTTP cleanup,
  // so the next post cannot overlap this one on the feeder.
  const int code = postGcode(http, script.c_str(), link_cfg.post_timeout_ms);
  post.last_ms = millis();
  if (code != 200 && !post.failed) {
    logbuf::logf("%s: PBF_SET %s update for %s failed (HTTP %d)", pname(),
                 field, link_cfg.macro_link_name.c_str(), code);
  }
  post.failed = code != 200;
}

void postSensorStatus(HTTPClient &http, JsonObjectConst sensors) {
  const uint32_t sample = reported_sensors.load(std::memory_order_relaxed);
  if (!(sample & kSampled) || sensors.isNull()) return;
  const uint32_t now = millis();
  const bool heartbeat_due = (sample & kHubAvailable) && now - sensor_post.last_ms >= kHubHeartbeatMs;
  if (!heartbeat_due && sensorsMatch(sensors, sample)) return;
  postTelemetry(http, sensor_post, "sensors", sensorStatusScript(link_cfg.macro_link_name, sample, now));
}

void postInfoStatus(HTTPClient &http, JsonObjectConst info, bool active) {
  const char *state = reported_action_state.load(std::memory_order_relaxed);
  const IPAddress ip = WiFi.localIP();
  if (!state || ip == IPAddress(0, 0, 0, 0)) return;
  const String address = ip.toString();
  const JsonVariantConst acknowledged = info["active"];
  if (address == (info["address"] | "") && !strcmp(state, info["state"] | "") &&
      acknowledged.is<bool>() && acknowledged.as<bool>() == active) return;
  postTelemetry(http, info_post, "info",
                infoStatusScript(link_cfg.macro_link_name, address, state, active));
}

void revokeSelection(bool reset = false) {
  xSemaphoreTake(lock, portMAX_DELAY);
  if (shared.selection_ready || reset) {
    uint32_t generation = shared.selection_generation + 1;
    shared = Snapshot();
    shared.selection_generation = generation;
    last_ok_ms = 0;
  }
  xSemaphoreGive(lock);
}

void discardGcode() {
  GcodeItem item;
  while (xQueueReceive(gcode_queue, &item, 0) == pdTRUE) gcode_pending--;
}

bool discoverMacroLink(HTTPClient &http) {
  if (macro_link_present) return true;
  if (millis() - macro_probe_ms < kMacroProbeMs) return false;
  macro_probe_ms = millis();
  if (!openRequest(http, kObjectList, kHttpTimeoutMs)) return false;
  const int code = http.GET();
  noteHttpCode(code);
  const String body = code == 200 ? http.getString() : String();
  http.end();
  macro_link_present = body.indexOf("\"gcode_macro PBF_SET\"") >= 0 &&
                       body.indexOf("\"gcode_macro _PBF_STATUS\"") >= 0;
  return macro_link_present;
}

bool physicalHubConnected() {
  return (reported_sensors.load(std::memory_order_relaxed) & kHubAvailable) != 0;
}

bool pollMacroLink(HTTPClient &http, JsonDocument &doc, bool read_remote_hub) {
  if (!discoverMacroLink(http)) return false;
  String query = "/printer/objects/query?webhooks=state&gcode_macro%20_PBF_STATUS=selected," +
                 sensor_variable + "," + info_variable;
  if (read_remote_hub) query += ",hub_sensors";
  if (queryStatus(http, query, doc)) {
    return strcmp(doc["result"]["status"]["webhooks"]["state"] | "", "ready") == 0;
  }
  macro_link_present = false;
  return false;
}

void updateRemoteHub(JsonObjectConst report) {
  const char *source = report["source"] | "";
  const JsonVariantConst sample = report["sample"];
  const JsonVariantConst main = report["hub"];
  const JsonVariantConst ext = report["ext"];
  const bool valid = *source && link_cfg.macro_link_name != source &&
                     sample.is<uint32_t>() && main.is<bool>() && ext.is<bool>();
  const bool source_changed = remote_hub_source != source;
  remote_hub_source = source;
  xSemaphoreTake(lock, portMAX_DELAY);
  if (!valid || source_changed) remote_hub = hub::RemoteReading();
  if (valid) {
    remote_hub.observe(sample.as<uint32_t>(), hub::fromSensors(main.as<bool>(), ext.as<bool>()), millis());
  }
  xSemaphoreGive(lock);
}

void sendQueuedGcode(HTTPClient &http, bool one_only) {
  GcodeItem item;
  while (xQueueReceive(gcode_queue, &item, 0) == pdTRUE) {
    if (one_only && item.selection_generation != snapshot().selection_generation) {
      gcode_pending--;
      continue;
    }
    int code = postGcode(http, item.script, kGcodeTimeoutMs);
    if (!item.quiet || code != 200) {
      logbuf::logf("%s: sent \"%s\" -> HTTP %d", pname(), item.script, code);
    }
    gcode_pending--;
    if (one_only) break;  // re-check selection between commands
  }
}

void task(void *) {
  HTTPClient http;
  http.setReuse(true);
  HTTPClient status_http;
  status_http.setConnectTimeout(kStatusConnectTimeoutMs);
  for (;;) {
    if (usb_active.load()) {
      http.end();
      status_http.end();
      discardGcode();
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    Link cfg = settings::link();
    const bool printer_changed = cfg.host != link_cfg.host || cfg.port != link_cfg.port;
    if (printer_changed) {
      macro_present = display_present = false;
      sensor_obj = "";
      extra_query = "";
    }
    if (printer_changed || cfg.macro_link_name != link_cfg.macro_link_name) {
      if (!cfg.macro_link_name.isEmpty() || !link_cfg.macro_link_name.isEmpty()) {
        revokeSelection(true);
        discardGcode();
      }
      probed = false;
      macro_link_present = false;
      macro_probe_ms = millis() - kMacroProbeMs;
      sensor_variable = cfg.macro_link_name + "_sensors";
      info_variable = cfg.macro_link_name + "_info";
      sensor_post = TelemetryPost();
      info_post = TelemetryPost();
      sensor_post.last_ms = info_post.last_ms = millis() - cfg.poll_interval_ms;
      updateRemoteHub(JsonObjectConst());
    }
    link_cfg = std::move(cfg);
    const bool macro_link = !link_cfg.macro_link_name.isEmpty();
    const bool read_remote_hub = link_cfg.remote_hub_enabled && macro_link &&
                                 !link_cfg.direct_hub && !physicalHubConnected();
    if (!read_remote_hub && !remote_hub_source.isEmpty()) updateRemoteHub(JsonObjectConst());
    if (!link_cfg.enabled || link_cfg.host.isEmpty() || WiFi.status() != WL_CONNECTED) {
      if (macro_link) {
        revokeSelection();
        discardGcode();
      }
      vTaskDelay(pdMS_TO_TICKS(1000));
      continue;
    }
    if (macro_link) {
      const Snapshot previous = snapshot();
      if (previous.selection_ready && !previous.fresh) {
        revokeSelection();
        discardGcode();
      }
      JsonDocument doc;
      const bool linked = pollMacroLink(http, doc, read_remote_hub);
      const JsonObjectConst status = doc["result"]["status"][kMacroStatusObject];
      if (read_remote_hub && !physicalHubConnected()) {
        if (linked) updateRemoteHub(status["hub_sensors"]);
      } else if (!remote_hub_source.isEmpty()) {
        updateRemoteHub(JsonObjectConst());
      }
      const JsonObjectConst sensors = status[sensor_variable];
      const JsonObjectConst info = status[info_variable];
      const JsonVariantConst active = info["active"];
      const bool configured = linked && !sensors.isNull() && !info.isNull();
      const bool selected = configured && link_cfg.macro_link_name == (status["selected"] | "");
      const bool active_confirmed = active.is<bool>() && active.as<bool>();
      if (!selected || !active_confirmed) {
        revokeSelection();
        discardGcode();
      }
      if (configured) {
        // Claim active before allowing motion. Report idle only after the feeder loop
        // has applied the current revocation and stopped the motor.
        if (selected || idle_generation.load() == snapshot().selection_generation) {
          postInfoStatus(status_http, info, selected);
        }
        postSensorStatus(status_http, sensors);
      }
      if (!selected || !active_confirmed) {
        probed = false;  // legacy object discovery resumes only when selected
        vTaskDelay(pdMS_TO_TICKS(link_cfg.poll_interval_ms));
        continue;
      }
    } else {
      sendQueuedGcode(http, false);
    }

    bool missing = !(macro_present && display_present) ||
                   (sensor_obj.isEmpty() && link_cfg.sensor != "none");
    if (!probed || link_cfg.sensor != probed_sensor_setting ||
        (missing && millis() - probe_ms > kProbeMs)) {
      probeObjects(http);
    }
    bool ok = poll(http, macro_link);
    if (macro_link) {
      if (ok) sendQueuedGcode(http, true);
      else {
        revokeSelection();
        discardGcode();
      }
    }
    // A query naming a macro the printer no longer has fails outright, which would take the
    // whole link down. Two failures in a row: drop back to the plain query and look again.
    if (ok) {
      poll_fails = 0;
    } else if (!extra_query.isEmpty() && ++poll_fails >= 2) {
      logbuf::logf("%s: query failed twice, asking the printer what it has again", pname());
      macro_present = display_present = probed = false;
      sensor_obj = "";
      extra_query = "";
      poll_fails = 0;
    }
    bool fresh = snapshot().fresh;
    if (fresh != was_fresh) {
      logbuf::logf("%s: %s (%s)", pname(), fresh ? "connected" : "connection lost",
                   baseUrl().c_str());
      was_fresh = fresh;
      if (fresh) probed = false;  // Klipper may have restarted with a different config
    }
    vTaskDelay(pdMS_TO_TICKS(ok ? link_cfg.poll_interval_ms : 1000));
  }
}

}  // namespace

void begin() {
  lock = xSemaphoreCreateMutex();
  gcode_queue = xQueueCreate(4, sizeof(GcodeItem));
  xTaskCreatePinnedToCore(task, "moonraker", 8192, nullptr, 1, nullptr, 0);
}

Snapshot snapshot() {
  xSemaphoreTake(lock, portMAX_DELAY);
  const bool wired = usb_active.load();
  Snapshot s = wired ? usb_printer : shared;
  const uint32_t updated = wired ? usb_printer_ms : last_ok_ms;
  s.age_ms = updated ? millis() - updated : UINT32_MAX;
  s.fresh = updated && s.age_ms < kStaleMs;
  xSemaphoreGive(lock);
  return s;
}

bool isPrinting() {
  Snapshot s = snapshot();
  return s.fresh && s.print_state == PrintState::kPrinting;
}

bool automationAllowed() {
  return automationAllowed(snapshot());
}

bool automationAllowed(const Snapshot &s) {
  if (s.via_usb) {
    return s.selection_ready && s.klippy_ready && s.fresh && s.print_state != PrintState::kUnknown;
  }
  const Settings &cfg = settings::get();
  return !cfg.macro_link_enabled || (cfg.k1_enabled && s.selection_ready && s.fresh);
}

void setUsbActive(bool active) {
  xSemaphoreTake(lock, portMAX_DELAY);
  const PrintState last_state = active ? shared.print_state : usb_printer.print_state;
  usb_printer = Snapshot();
  usb_printer.via_usb = true;
  usb_printer.print_state = last_state;
  usb_printer_ms = 0;
  usb_hub = hub::TimedReading();
  if (!active) {
    const uint32_t next_generation = shared.selection_generation + 1;
    shared = Snapshot();
    shared.selection_generation = next_generation;
    shared.print_state = last_state;
    last_ok_ms = 0;
    remote_hub = hub::RemoteReading();
  }
  discardUsbGcode();
  discardGcode();
  usb_active.store(active);
  xSemaphoreGive(lock);
}

void updateUsbPrinter(const Snapshot &printer, hub::State remote) {
  xSemaphoreTake(lock, portMAX_DELAY);
  const PrintState last_state = usb_printer.print_state;
  usb_printer = printer;
  usb_printer.via_usb = true;
  if (!printer.klippy_ready && printer.print_state == PrintState::kUnknown) {
    usb_printer.print_state = last_state;
  }
  usb_printer_ms = millis();
  usb_hub.refresh(remote, usb_printer_ms);
  xSemaphoreGive(lock);
}

bool peekUsbGcode(uint32_t &id, const char *&script) {
  if (!usb_count) return false;
  id = usb_queue[usb_head].id;
  script = usb_queue[usb_head].script;
  return true;
}

bool acknowledgeUsbGcode(uint32_t id) {
  if (!usb_count || usb_queue[usb_head].id != id) return false;
  usb_head = (usb_head + 1) % kUsbQueueSize;
  --usb_count;
  return true;
}

void discardUsbGcode() { usb_head = usb_count = 0; }

void acknowledgeIdle(uint32_t generation) { idle_generation.store(generation); }

void reportSensors(bool inlet, bool gear, hub::State hub_state, bool buffer_full, bool motor_ok) {
  uint32_t sample = kSampled;
  if (inlet) sample |= kInlet;
  if (gear) sample |= kGear;
  if (hub_state != hub::State::kUnavailable) sample |= kHubAvailable;
  if (hub::mainPresent(hub_state)) sample |= kHub;
  if (hub::externalPresent(hub_state)) sample |= kExt;
  if (buffer_full) sample |= kBuffer;
  if (motor_ok) sample |= kMotor;
  reported_sensors.store(sample, std::memory_order_relaxed);
}

void reportActionState(const char *state) {
  reported_action_state.store(state, std::memory_order_relaxed);
}

hub::State remoteHubState() {
  if (usb_active.load()) {
    xSemaphoreTake(lock, portMAX_DELAY);
    const auto reading = usb_hub.state(millis());
    xSemaphoreGive(lock);
    return reading;
  }
  const Settings &cfg = settings::get();
  if (!cfg.macro_link_enabled || !cfg.k1_enabled || !cfg.remote_hub_address.isEmpty() ||
      physicalHubConnected()) {
    return hub::State::kUnavailable;
  }
  xSemaphoreTake(lock, portMAX_DELAY);
  const hub::State state = remote_hub.state(millis());
  xSemaphoreGive(lock);
  return state;
}

void sendGcode(const char *script, bool quiet) {
  const Snapshot s = snapshot();
  if (!automationAllowed(s)) return;
  if (s.via_usb) {
    if (usb_count == kUsbQueueSize) {
      logbuf::line("printer: USB G-code queue full, dropped");
      return;
    }
    auto &item = usb_queue[(usb_head + usb_count) % kUsbQueueSize];
    item.id = ++usb_next_id;
    snprintf(item.script, sizeof(item.script), "%s", script);
    ++usb_count;
    return;
  }
  if (!gcode_queue || !settings::get().k1_enabled) return;
  GcodeItem item;
  strncpy(item.script, script, kGcodeLen - 1);
  item.script[kGcodeLen - 1] = '\0';
  item.quiet = quiet;
  item.selection_generation = s.selection_generation;
  gcode_pending++;
  if (xQueueSend(gcode_queue, &item, 0) != pdTRUE) {
    gcode_pending--;
    logbuf::line("printer: G-code queue full, dropped");
  }
}

bool gcodeBusy() { return usb_active.load() ? usb_count > 0 : gcode_pending > 0; }

String sensorsJson() {
  xSemaphoreTake(lock, portMAX_DELAY);
  String s = sensors_json;
  xSemaphoreGive(lock);
  return s;
}

void notify(const char *title, const char *body) {
  char script[kGcodeLen];
  snprintf(script, sizeof(script), "M117 $MR$:%s|%s", title, body);
  sendGcode(script);
}

const char *printStateName(PrintState s) {
  switch (s) {
    case PrintState::kStandby: return "standby";
    case PrintState::kPrinting: return "printing";
    case PrintState::kPaused: return "paused";
    case PrintState::kComplete: return "complete";
    case PrintState::kCancelled: return "cancelled";
    case PrintState::kError: return "error";
    default: return "unknown";
  }
}

String statusText() {
  const Snapshot s = snapshot();
  if (s.via_usb) {
    if (!s.fresh || !s.klippy_ready) return "USB: waiting for printer";
    if (!s.selection_ready) return "USB: feeder not selected";
    return String("USB: ") + printStateName(s.print_state);
  }
  if (!settings::get().k1_enabled) return "off";
  if (!automationAllowed(s)) {
    return auth_code ? "unauthorized" : "feeder not selected";
  }
  if (!s.fresh) return auth_code ? "unauthorized" : "not connected";
  return String(printStateName(s.print_state)) + (s.klippy_ready ? "" : " (klippy not ready)");
}

}  // namespace moonraker
