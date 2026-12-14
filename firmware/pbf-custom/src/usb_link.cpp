#include "usb_link.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_mac.h>
#include <esp_system.h>

#include "config.h"
#include "feeder.h"
#include "io.h"
#include "logbuf.h"
#include "moonraker.h"
#include "motor.h"
#include "net.h"
#include "settings.h"
#include "stats.h"
#include "usb_lease.h"

namespace usb_link {
namespace {

constexpr const char *kPrefix = "@PBF ";
constexpr uint8_t kProtocolVersion = 1;
Lease lease;
char hardware_id[13] = {};
String pending_reply;
bool had_automation = false;

uint32_t nonce() {
  uint32_t value;
  do { value = esp_random(); } while (!value);
  return value;
}

void closeSession() {
  lease = Lease();
  had_automation = false;
  feeder::onUsbLinkLost();
  moonraker::setUsbActive(false);
  net::setUsbActive(false);
  logbuf::line("usb: host session ended");
}

void publishReply(const JsonDocument &reply) {
  // Logs on the other core may write their text and line ending separately.
  // The leading LF ensures the whole reply starts on its own line.
  String body;
  if (reply.overflowed() || measureJson(reply) > 3000) {
    JsonDocument error;
    error["id"] = reply["id"];
    error["ok"] = false;
    error["error"] = "USB response too large";
    serializeJson(error, body);
  } else {
    serializeJson(reply, body);
  }
  pending_reply = '\n';
  pending_reply += kPrefix;
  pending_reply += body;
  pending_reply += '\n';
}

void refuse(JsonDocument &reply, const char *reason) {
  reply["ok"] = false;
  reply["error"] = reason;
}

bool optionalNumber(JsonObjectConst obj, const char *key, float &value) {
  const auto field = obj[key];
  if (field.isNull()) return true;
  if (!field.is<float>() || !isfinite(field.as<float>())) return false;
  value = field.as<float>();
  return true;
}

bool parsePrinter(JsonObjectConst data, moonraker::Snapshot &printer) {
  const auto selected = data["selected"];
  const auto ready = data["klippy_ready"];
  const auto print_state = data["print_state"];
  if (!selected.is<bool>() || !ready.is<bool>() || !print_state.is<const char *>()) return false;
  printer.selection_ready = selected.as<bool>();
  printer.refill_held = data["refill_held"] | false;
  printer.klippy_ready = ready.as<bool>();
  using State = moonraker::PrintState;
  bool found = false;
  for (const auto state : {State::kUnknown, State::kStandby, State::kPrinting, State::kPaused,
                           State::kComplete, State::kCancelled, State::kError}) {
    if (strcmp(moonraker::printStateName(state), print_state.as<const char *>()) == 0) {
      printer.print_state = state;
      found = true;
      break;
    }
  }
  if (!found ||
      !optionalNumber(data, "extruder_velocity", printer.extruder_velocity) ||
      !optionalNumber(data, "extruder_pos", printer.extruder_pos) ||
      !optionalNumber(data, "filament_used", printer.filament_used) ||
      !optionalNumber(data, "nozzle_temp", printer.nozzle_temp) ||
      !optionalNumber(data, "nozzle_target", printer.nozzle_target)) return false;
  const auto toolhead = data["ext_sensor"];
  const auto can_extrude = data["can_extrude"];
  const auto mode = data["pbf_mode"];
  if ((!toolhead.isNull() && !toolhead.is<bool>()) ||
      (!can_extrude.isNull() && !can_extrude.is<bool>()) ||
      (!mode.isNull() && (!mode.is<uint8_t>() || mode.as<uint8_t>() > 2))) return false;
  printer.ext_sensor_present = toolhead.is<bool>();
  printer.ext_sensor = toolhead.as<bool>();
  printer.can_extrude = can_extrude.as<bool>();
  printer.nozzle_known = data["nozzle_target"].is<float>();
  printer.pbf_macro = !mode.isNull();
  printer.pbf_mode = mode.as<uint8_t>();
  printer.pbf_from_m117 = data["pbf_from_m117"] | false;
  return true;
}

void updatePrinter(JsonObjectConst request, JsonDocument &reply) {
  moonraker::Snapshot printer;
  if (!parsePrinter(request["printer"].as<JsonObjectConst>(), printer)) {
    refuse(reply, "Invalid printer snapshot");
    return;
  }
  const auto remote = request["hub"];
  if (!remote.isNull() && (!remote.is<JsonObjectConst>() ||
                          !remote["main"].is<bool>() || !remote["ext"].is<bool>())) {
    refuse(reply, "Invalid hub snapshot");
    return;
  }
  moonraker::updateUsbPrinter(printer, remote.isNull() ? hub::State::kUnavailable :
      hub::fromSensors(remote["main"].as<bool>(), remote["ext"].as<bool>()));
  if (printer.refill_held) feeder::applyRefillHold();
  reply["refill_held"] = printer.refill_held;
}

void getSettings(JsonDocument &reply) {
  String body;
  settings::appendJson(body);
  body.remove(body.length() - 1);
  body += settings::get().wifi_pass.isEmpty()
      ? ",\"network_settings\":true,\"wifi_pass_set\":false}"
      : ",\"network_settings\":true,\"wifi_pass_set\":true}";
  reply["settings"] = serialized(body);
}

void setSettings(JsonObjectConst values, JsonDocument &reply) {
  if (values.isNull() || values.size() == 0) {
    refuse(reply, "Expected one or more settings");
    return;
  }
  if (motor::isMoving()) {
    refuse(reply, "Wait for the motor to stop before changing settings");
    return;
  }
  const bool change_wifi = values.containsKey("wifi_ssid") || values.containsKey("wifi_pass");
  for (auto item : values) {
    const String name = item.key().c_str();
    const auto value = item.value();
    const String text = value.is<bool>() ? (value.as<bool>() ? "1" : "0") : value.as<String>();
    bool valid;
    if (name == "wifi_ssid" || name == "wifi_pass" || name == "api_key") {
      const JsonString input = value.as<JsonString>();
      const size_t limit = name == "wifi_ssid" ? 32 : name == "wifi_pass" ? 64 : 256;
      valid = value.is<const char *>() && input.size() <= limit &&
              strlen(input.c_str()) == input.size();
      for (size_t i = 0; valid && i < input.size(); ++i) {
        const auto ch = static_cast<unsigned char>(input.c_str()[i]);
        valid = ch >= 32 && ch != 127;
      }
    } else if (name == "hotspot_ssid" || name == "hotspot_password") {
      const JsonString input = value.as<JsonString>();
      valid = value.is<const char *>() && strlen(input.c_str()) == input.size() &&
              settings::validate(name, text);
    } else {
      valid = !value.isNull() && !value.is<JsonObjectConst>() &&
              !value.is<JsonArrayConst>() && settings::validate(name, text);
    }
    if (!valid) {
      refuse(reply, "Invalid setting name or value");
      reply["field"] = name;
      return;
    }
  }
  for (auto item : values) {
    const String name = item.key().c_str();
    if (name == "wifi_ssid" || name == "wifi_pass") continue;
    const auto value = item.value();
    settings::set(name, value.is<bool>() ? (value.as<bool>() ? "1" : "0") :
                  value.as<String>(), false);
  }
  if (change_wifi) {
    const auto &saved = settings::get();
    const String ssid = values["wifi_ssid"] | saved.wifi_ssid;
    const String password = values["wifi_pass"] | saved.wifi_pass;
    settings::setWifi(ssid, password);
  } else {
    settings::save();
  }
  const auto &s = settings::get();
  motor::setCurrentMa(hw::pressureLevelToMa(s.pressure_level), s.hold_ma);
  getSettings(reply);
}

void runAction(JsonObjectConst request, JsonDocument &reply) {
  const String action = request["action"] | "";
  String reason;
  if (action == "stop") {
    feeder::cmdStop();
  } else if (action == "stage" || action == "ready" || action == "standby" ||
             action == "recover" || action == "preload") {
    reason = feeder::cmdChangeState(action);
  } else if (action == "hold_stop") {
    feeder::cmdHoldStop();
  } else if (action == "test_stop") {
    reason = feeder::cmdUsbSetupTest(action);
  } else if (action == "beep") {
    io::testBeep();
  } else if (action == "stats_clear") {
    stats::clear();
  } else if (!moonraker::automationAllowed()) {
    reason = "Select this feeder and send a fresh, ready printer snapshot.";
  } else if (action == "notify_test") {
    feeder::cmdNotifyTest();
  } else if ((action == "feed_dist" || action == "unload_dist" ||
              action == "hold_feed" || action == "hold_retract") &&
             (moonraker::isPrinting() ||
              moonraker::snapshot().print_state == moonraker::PrintState::kPaused)) {
    reason = "Manual feed requires an idle printer.";
  } else if (action == "feed_dist" || action == "unload_dist") {
    const float mm = request["mm"].as<float>();
    if (!request["mm"].is<float>() || !isfinite(mm) || mm < 1 || mm > settings::kMaxMoveMm)
      reason = "Expected a distance between 1 and 10000 mm.";
    else {
      feeder::wakeScreen();
      reason = action == "feed_dist" ? feeder::cmdFeedDistance(mm) : feeder::cmdUnloadDistance(mm);
    }
  } else if (action == "hold_feed" || action == "hold_retract") {
    feeder::wakeScreen();
    reason = feeder::cmdHold(action == "hold_feed");
  } else if (action == "fulltest" || action == "btest" || action == "ptest") {
    feeder::wakeScreen();
    reason = feeder::cmdUsbSetupTest(action);
  } else if (action == "load" || action == "unload" || action == "unload_runout" ||
             action == "unload_hub" || action == "move" ||
             action == "free" || action == "grip" || action == "follow") {
    feeder::wakeScreen();
    if (action == "load") reason = feeder::cmdLoad();
    else if (action == "unload") reason = feeder::cmdUnload();
    else if (action == "unload_runout") reason = feeder::cmdUnload(true);
    else if (action == "unload_hub") reason = feeder::cmdUnload(false, true);
    else if (action == "free") reason = feeder::cmdFree(true);
    else if (action == "grip") reason = feeder::cmdFree(false);
    else if (action == "follow") reason = feeder::cmdFollow();
    else if (!request["mm"].is<float>()) reason = "Expected a numeric move distance.";
    else reason = feeder::cmdMove(request["mm"].as<float>());
  } else {
    reason = "Unknown feeder action.";
  }
  reply["accepted"] = reason.isEmpty();
  reply["reason"] = reason.isEmpty() ? String("Feeder ") + settings::get().macro_link_name +
                                      " performing " + action : reason;
}

}  // namespace

void begin() {
  uint8_t mac[6];
  if (esp_efuse_mac_get_default(mac) != ESP_OK) {
    logbuf::line("usb: unable to read feeder hardware ID");
    return;
  }
  snprintf(hardware_id, sizeof(hardware_id), "%02x%02x%02x%02x%02x%02x",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

bool active() { return lease.token != 0; }

bool readyForFrame() { return pending_reply.isEmpty(); }

void update() {
  if (lease.expired(millis())) closeSession();
  if (active()) {
    const bool allowed = moonraker::automationAllowed();
    if (had_automation && !allowed) {
      feeder::onUsbLinkLost();
      moonraker::discardUsbGcode();
    }
    had_automation = allowed;
  }
  if (!pending_reply.isEmpty() &&
      Serial.availableForWrite() >= static_cast<int>(pending_reply.length())) {
    Serial.write(reinterpret_cast<const uint8_t *>(pending_reply.c_str()), pending_reply.length());
    pending_reply = "";
  }
}

void handleFrame(const char *json) {
  bool restart_after_reply = false;
  JsonDocument message;
  JsonDocument reply;
  if (deserializeJson(message, json, DeserializationOption::NestingLimit(5))) {
    refuse(reply, "Invalid USB frame");
    publishReply(reply);
    return;
  }
  const auto request = message.as<JsonObjectConst>();
  if (!request["id"].is<uint32_t>() || !request["op"].is<const char *>()) {
    refuse(reply, "Expected a numeric id and operation");
    publishReply(reply);
    return;
  }
  const String op = request["op"].as<const char *>();
  reply["id"] = request["id"].as<uint32_t>();
  reply["ok"] = true;
  const uint32_t now = millis();
  const bool authorized = request["session"].is<uint32_t>() &&
                          lease.renew(request["session"].as<uint32_t>(), now);
  if (!hardware_id[0]) {
    refuse(reply, "Hardware ID unavailable");
  } else if (op == "hello") {
    if (!active()) {
      lease.challenge = nonce();
      lease.last_probe = now;
      reply["challenge"] = lease.challenge;
    }
    reply["protocol"] = kProtocolVersion;
    reply["hardware_id"] = hardware_id;
    reply["firmware"] = PBF_FW_VERSION;
    reply["manual_controls"] = true;
    reply["restart_supported"] = true;
    reply["runout_control_supported"] = true;
    static const uint32_t boot_id = esp_random();
    reply["boot_id"] = boot_id;
    reply["diagnostics_supported"] = true;
    reply["state_controls_supported"] = true;
    reply["preload_retry_supported"] = true;
    reply["active"] = active();
    reply["heartbeat_interval_ms"] = Lease::kHeartbeatIntervalMs;
    reply["heartbeat_timeout_ms"] = Lease::kIdleTimeoutMs;
  } else if (op == "open") {
    const auto expected_id = request["hardware_id"].as<JsonString>();
    if (!request["challenge"].is<uint32_t>() ||
        !lease.canOpen(request["challenge"].as<uint32_t>(), now) ||
        expected_id.size() != strlen(hardware_id) ||
        memcmp(expected_id.c_str(), hardware_id, expected_id.size()) != 0 ||
        !request["protocol"].is<uint8_t>() || request["protocol"].as<uint8_t>() != kProtocolVersion) {
      refuse(reply, "USB identity, version or challenge mismatch, or session already open");
    } else if (motor::isMoving()) {
      refuse(reply, "Wait for the motor to stop before opening a USB session");
    } else {
      moonraker::setUsbActive(true);
      if (!net::setUsbActive(true)) {
        moonraker::setUsbActive(false);
        refuse(reply, "Could not turn Wi-Fi off");
      } else {
        lease.open(nonce(), millis());
        reply["session"] = lease.token;
        logbuf::line(settings::get().disable_wifi_on_usb
            ? "usb: host session opened, Wi-Fi suspended"
            : "usb: host session opened, Wi-Fi remains on");
      }
    }
  } else if (!authorized) {
    refuse(reply, "No matching USB session");
  } else if (op == "close") {
    closeSession();
  } else if (op == "printer") {
    updatePrinter(request, reply);
  } else if (op == "status") {
    String body = "{";
    feeder::appendStatusJson(body);
    net::appendStatusJson(body);
    body += '}';
    reply["status"] = serialized(body);
  } else if (op == "log") {
    if (!request["since"].is<uint32_t>()) {
      refuse(reply, "Expected a log cursor");
    } else {
      String lines;
      const uint32_t next = logbuf::appendJsonSince(request["since"].as<uint32_t>(), lines, 10, false);
      reply["next"] = next;
      reply["lines"] = serialized(lines);
    }
  } else if (op == "get_settings") {
    getSettings(reply);
  } else if (op == "set_settings") {
    setSettings(request["settings"].as<JsonObjectConst>(), reply);
  } else if (op == "restart") {
    const auto printer = moonraker::snapshot();
    using PrintState = moonraker::PrintState;
    if (!printer.fresh || !printer.klippy_ready || printer.print_state == PrintState::kUnknown ||
        printer.print_state == PrintState::kPrinting ||
        (printer.print_state == PrintState::kPaused && !(request["fault_recovery"] | false))) {
      refuse(reply, "Wait until the printer is idle before restarting the feeder");
    } else if (!feeder::idleForRestart()) {
      refuse(reply, "Wait for feeder motion and setup tests to finish before restarting");
    } else {
      reply["restarting"] = true;
      restart_after_reply = true;
    }
  } else if (op == "action") {
    runAction(request, reply);
  } else if (op == "gcode_next") {
    uint32_t id;
    const char *script;
    if (moonraker::automationAllowed() && moonraker::peekUsbGcode(id, script)) {
      auto event = reply["event"].to<JsonObject>();
      event["id"] = id;
      event["script"] = script;
    } else {
      reply["event"] = nullptr;
    }
  } else if (op == "gcode_ack") {
    if (!request["event_id"].is<uint32_t>() ||
        !moonraker::acknowledgeUsbGcode(request["event_id"].as<uint32_t>()))
      refuse(reply, "No matching G-code event");
  } else if (op != "heartbeat") {
    refuse(reply, "Unknown USB operation");
  }
  publishReply(reply);
  if (restart_after_reply) {
    // Finish the acknowledgement before rebooting.
    Serial.write(reinterpret_cast<const uint8_t *>(pending_reply.c_str()), pending_reply.length());
    Serial.flush();
    ESP.restart();
  }
}

}  // namespace usb_link
