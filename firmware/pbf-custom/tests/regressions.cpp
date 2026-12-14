#include "settings.h"
#include "config.h"
#include "moonraker.h"
#include "usb_lease.h"
#include "io.h"
#include "ui.h"
#include "motor.h"
#include <cerrno>
#include <cstdarg>
#include <math.h>
#include <iostream>
#include <vector>

int checks = 0;
void check(bool passed, const char *scenario) {
  ++checks;
  if (!passed) { std::cerr << "FAIL: " << scenario << '\n'; std::exit(1); }
}

namespace settings {
Settings current;
constexpr size_t kNameMax = 12, kSensorMax = 64;
struct Guard { ~Guard() {} };
int saves = 0;
bool moving_at_save = false;
void sanitize(Settings &s);
void save() {
  moving_at_save = motor::isMoving();
  ++saves;
  sanitize(current);
}
Settings &get() { return current; }
void print(Print &) {}
#include "settings_under_test.inc"
}

namespace moonraker {
Snapshot value;
hub::State remote_hub_value = hub::State::kUnavailable;
std::vector<std::string> scripts;
uint32_t idle_ack = 0;
bool moving_at_idle_ack = false;
Snapshot snapshot() { return value; }
bool isPrinting() { return value.fresh && value.print_state == PrintState::kPrinting; }
hub::State remoteHubState() { return remote_hub_value; }
void sendGcode(const char *script, bool) { scripts.push_back(script); }
void notify(const char *, const char *) {}
void acknowledgeIdle(uint32_t generation) {
  idle_ack = generation;
  moving_at_idle_ack = motor::isMoving();
}
#include "moonraker_under_test.inc"
bool automationAllowed() { return automationAllowed(snapshot()); }
}
namespace stats {
int unload_jams = 0;
void addUnloadJam() { ++unload_jams; }
}
namespace peer_hub {
String source_address;
hub::State value = hub::State::kUnavailable;
hub::State state(const String &address) {
  return address == source_address ? value : hub::State::kUnavailable;
}
}
namespace motor {
bool moving = false;
bool isMoving() { return moving; }
bool driverOk() { return true; }
void stop() { moving = false; }
void halt() { moving = false; }
void release() { moving = false; }
void setCurrentMa(uint16_t, uint16_t) {}
float moveDistanceMm() { return 10; }
int moves = 0;
Dir move_dir = Dir::kFeed;
void run(Dir dir, float) { move_dir = dir; moving = true; }
float move_mm = 0, move_speed = 0;
void moveMm(Dir dir, float mm, float speed) {
  ++moves; move_dir = dir; move_mm = mm; move_speed = speed; moving = true;
}
}
namespace io {
Sensors value{true, true, false, false};
const Sensors &sensors() { return value; }
hub::State hub_value = hub::State::kUnavailable;
hub::State hubState() { return hub_value; }
std::vector<KeyEvent> events;
KeyEvent nextKey() {
  if (events.empty()) return KeyEvent::kNone;
  auto e = events.front(); events.erase(events.begin()); return e;
}
void beep(uint8_t, uint16_t, uint16_t) {}
bool alarm_active = false;
void alarm(bool active) { alarm_active = active; }
bool keyUpDown() { return false; }
bool keyBackDown() { return false; }
}
namespace ui {
bool menu_active = false;
bool menuActive() { return menu_active; }
void menuOpen() { menu_active = true; }
MenuAction menuKey(io::KeyEvent) { return MenuAction::kNone; }
#include "ui_under_test.inc"
}

enum class State { kReady, kFree, kFeeding, kStaged, kInserting, kPreload, kLoading,
                   kUnloading, kFollowing, kInsertWait, kUnloaded, kStuck, kError,
                   kStandby, kEmpty, kTailOut, kNoDriver };
enum class PtestPhase { kOff, kHeat };
enum class BtestPhase { kOff, kDrain, kParkRefill };
State state = State::kReady;
struct BufferResumePoint {
  bool valid = false;
  float feeder_pos = 0;
  float extruder_pos = 0;
};
BufferResumePoint buffer_resume;
uint16_t buf_cycles = 0;
float buf_cycle_mm = 0;
uint32_t buf_cycle_comb_edges = 0, buf_window_ms = 0, buf_last_cycle_ms = 0;
constexpr uint32_t kBufSummaryMs = 60000, kBufQuietMs = 30000;
PtestPhase ptest_phase = PtestPhase::kOff;
BtestPhase btest_phase = BtestPhase::kOff;
String ptest_msg, btest_msg, message;
float ptest_old_target = 0;
bool full_test = false, manual_hold = false, free_blocked = true;
bool free_from_k1 = false, free_from_retract = false;
bool up_click_pending = false, back_click_pending = false;
bool up_stop_press = false, up_click_stopped = false;
bool swallow_up = false, swallow_back = false, web_hold = false, web_hold_refused = false;
bool unload_from_click = false, back_convert_pending = false, follow_blocked_by_key = false;
uint32_t up_click_ms = 0, back_click_ms = 0, unload_click_ms = 0;
constexpr uint32_t kDoubleClickMs = 450, kClickToHoldMs = 2000;
constexpr uint32_t kFollowMaxAgeMs = 700, kFollowCommandTimeoutMs = 60000;
bool follow_command_armed = false;
uint32_t follow_command_started_ms = 0;
float follow_recent_mm = 0;
constexpr float kFollowStartMmS = 3, kFollowMaxSpeed = 60;
using motor::Dir;
using std::max;
using std::min;
State follow_return = State::kReady;
float follow_start_pos = 0;
uint32_t topup_block_until_ms = 0, free_quiet_ms = 0, free_until_ms = 60000, last_wake_ms = 0;
constexpr float kFollowStopMmS = 0.5f;
constexpr uint32_t kFreeQuietMs = 3000;
const Settings &cfg() { return settings::get(); }
const char *pn() { return "Printer"; }
const char *tr(const char *zh, const char *) { return zh; }
uint32_t topUpBlockRemainingMs(uint32_t) { return 0; }
std::string last_log;
void logf(const char *format, ...) {
  char text[160];
  va_list args;
  va_start(args, format);
  vsnprintf(text, sizeof(text), format, args);
  va_end(args);
  last_log = text;
}
bool canFree() { return !moonraker::isPrinting(); }
void enterFree(const String &, bool from) { state = State::kFree; free_from_k1 = from; }
void exitFree(const String &, bool block) { state = State::kReady; free_blocked = block; }
bool ptestActive() { return ptest_phase != PtestPhase::kOff; }
bool btestActive() { return btest_phase != BtestPhase::kOff; }
bool testActive() { return ptestActive() || btestActive(); }
bool btestOwnsMotor() { return btestActive() && btest_phase != BtestPhase::kParkRefill; }
void startPressureTest() {} void startBufferTest() {} void startFullTest() {}
void applyPressure() {}
void applyMovePressure() {}
void trackBufferResume(State next);
void enter(State s, const String &msg = "") {
  trackBufferResume(s);
  state = s;
  message = msg;
}
void enterAlarm(State s, const String &msg) { enter(s, msg); }
void settle() { enter(io::value.in2 ? State::kReady : State::kEmpty); }
void exitStandby(const String &) { enter(State::kReady); }
int loads = 0, unloads = 0, holds = 0;
bool distance_move_is_local = false;
void startLoad(float, bool, bool from_key = false) {
  ++loads; state = State::kLoading; motor::moving = true; distance_move_is_local = from_key;
}
bool unload_runout = false;
bool unload_at_hub = false, manual_standby = false;
uint32_t manual_buffer_reset = 0, runout_event = 0;
bool runout_used_known = false, runout_waiting_for_gear = false, refill_assist = false, tail_passed = false;
float runout_used = 0;
const char *unload_result = "";
void startUnload(float, bool, bool from_key = false, bool runout = false, bool stop_at_hub = false) {
  ++unloads; state = State::kUnloading; motor::moving = true; distance_move_is_local = from_key;
  unload_runout = runout;
  unload_at_hub = stop_at_hub;
}
io::Sensors prev{};
constexpr uint32_t kInsertTimeoutMs = 15000;
uint32_t state_since = 0;
void startInsert() { state = State::kInserting; motor::moving = true; }
void startPreload() { state = State::kPreload; motor::moving = true; }
void preloadDone() {}
void startKeyHold(bool) { ++holds; manual_hold = true; motor::moving = true; }
float test_pos = 0;
float pos() { return test_pos; }
float load_start_pos = 0, load_count_start_pos = 0, load_target_mm = 0;
bool load_soft_phase = false, load_hub_pending = false;
hub::Source load_hub_source = hub::Source::kNone;
constexpr float kSoftLoadMm = 40, kSoftLoadSpeed = 8;
float unload_start_pos = 0, unload_limit_mm = 0, unload_gear_pos = 0;
bool unload_full = false, unload_from_loaded = false, unload_past_gear = false;
enum class HubUnloadPhase { kBypass, kWaiting, kExtra };
HubUnloadPhase hub_unload_phase = HubUnloadPhase::kBypass;
hub::Source hub_unload_source = hub::Source::kNone;
bool hub_unload_in2_armed = false;
uint16_t hub_unload_extra_mm = 0;
constexpr float kUnloadExtraMm = 15, kUnloadMarginMm = 300, kUnloadLearnExtraMm = 20;
void fullTestFinish(bool, const char *, const String &) {}
void testResultFinish(bool, const char *, const String &) {}
bool heater_off = false;
bool printerHeaterOff() { return heater_off; }
bool relaxing = false;
uint8_t relax_count = 0;
uint32_t relax_wait_ms = 0;
float relax_start_pos = 0;
constexpr float kRelaxSpeed = 10, kRelaxMarginMm = 6;
constexpr uint32_t kRelaxSettleMs = 2000;
constexpr uint8_t kRelaxMax = 3;
#include "feeder_under_test.inc"

namespace logbuf {
void line(const char *) {}
void appendJsonString(String &out, const char *s) { out = out + "\"" + s + "\""; }
}
struct Server {
  std::vector<std::pair<String, String>> fields;
  int status = 0;
  int args() { return (int)fields.size(); }
  String argName(int i) { return fields[i].first; }
  String arg(int i) { return fields[i].second; }
  void send(int code, const char *, const String &) { status = code; }
} server;
void handleSettingsGet() { server.status = 200; }
#include "net_under_test.inc"

void settingsCases() {
  settings::current = Settings();
  for (bool persist : {false, true}) {
    for (const char *bad : {"-1", "65536", "999999999999999999999999", "", "abc", "12mm", "1.5"}) {
      auto old = settings::get().load_mm;
      int saves = settings::saves;
      check(!settings::set("load_mm", bad, persist), "reject invalid integer");
      check(settings::get().load_mm == old && settings::saves == saves, "rejection preserves value and flash");
    }
    check(!settings::set("pressure", "-1", persist), "negative pressure does not select L10");
    check(!settings::set("pressure", "257", persist), "8-bit overflow is rejected before narrowing");
    for (const char *bad : {"nan", "NaN", "inf", "-inf", "1e999", "250junk", "", "49", "1001"}) {
      check(!settings::set("steps_mm", bad, persist), "reject invalid floating-point setting");
      check(settings::get().steps_per_mm == 250, "invalid float preserves calibration");
    }
  }
  for (const char *good : {"1", "10000", " 650 "})
    check(settings::set("load_mm", good, false), "accept valid distances and whitespace");
  check(settings::get().load_mm == 650, "valid distance applied before persistence");
  check(settings::set("steps_mm", "261.25", false), "fractional calibration accepted");
  check(settings::get().steps_per_mm == 261.25f, "fractional calibration retained");
  check(settings::set("nofeed_mm", "0", false), "zero disables no-feed watch");
  check(!settings::set("nofeed_mm", "1", false), "no-feed threshold gap rejected");
  check(settings::set("nofeed_mm", "30", false), "no-feed minimum accepted");
  check(settings::set("pause_on_stuck", "0", false) &&
            !settings::get().pause_on_stuck && settings::get().notify_on_stuck,
        "turning off jam pause leaves jam notifications enabled");
  check(settings::set("notify_on_stuck", "0", false) &&
            settings::set("pause_on_stuck", "1", false) &&
            settings::get().pause_on_stuck && !settings::get().notify_on_stuck,
        "jam pause can be enabled independently of notifications");
  settings::set("notify_on_stuck", "1", false);
  check(settings::set("english", "1", false) && settings::get().english, "English can be chosen");
  check(settings::set("english", "0", false) && !settings::get().english, "and Chinese again");
  check(settings::set("move_level", "0", false), "zero move level keeps inheritance");
  check(settings::set("printer_port", "65535", false), "port upper bound accepted");
  check(!settings::set("printer_port", "65536", false), "overflowing port rejected");
  check(settings::validate("load_mm", "900") && settings::get().load_mm == 650,
        "validation does not mutate live settings");
  check(!settings::validate("not_a_setting", "1"), "unknown setting rejected");
  settings::get().steps_per_mm = NAN;
  settings::save();
  check(settings::get().steps_per_mm == 250, "stored non-finite calibration repaired");

  settings::current = Settings();
  int saves = settings::saves;
  server.fields = {{"pressure", "9"}, {"load_mm", "-1"}};
  handleSettingsPost();
  check(server.status == 400 && settings::get().pressure_level == 7 && settings::saves == saves,
        "invalid web batch rejected without partial changes or flash writes");
  server.fields = {{"pressure", "9"}, {"load_mm", "700"}};
  handleSettingsPost();
  check(server.status == 200 && settings::get().pressure_level == 9 && settings::get().load_mm == 700,
        "valid web batch applied");
  check(settings::saves == saves + 1, "valid web batch persists once");

  check(settings::get().moonraker_poll_interval_ms == 250, "Moonraker polling defaults to 250 ms");
  server.fields = {{"moonraker_poll_interval_ms", "500"}};
  handleSettingsPost();
  check(server.status == 200 && settings::get().moonraker_poll_interval_ms == 500,
        "Moonraker polling interval is configurable through the settings API");
  for (const char *bad : {"49", "1001"}) {
    server.fields = {{"moonraker_poll_interval_ms", bad}};
    handleSettingsPost();
    check(server.status == 400 && settings::get().moonraker_poll_interval_ms == 500,
          "out-of-range polling intervals keep the previous value");
  }

  check(settings::get().moonraker_post_retry_ms == 2000, "telemetry retry defaults to 2000 ms");
  server.fields = {{"moonraker_post_retry_ms", "4000"}};
  handleSettingsPost();
  check(server.status == 200 && settings::get().moonraker_post_retry_ms == 4000,
        "telemetry retry delay is configurable through the settings API");
  for (const char *bad : {"99", "60001"}) {
    server.fields = {{"moonraker_post_retry_ms", bad}};
    handleSettingsPost();
    check(server.status == 400 && settings::get().moonraker_post_retry_ms == 4000,
          "out-of-range retry delays keep the previous value");
  }

  check(settings::get().moonraker_post_timeout_ms == 1000, "telemetry read timeout defaults to 1000 ms");
  server.fields = {{"moonraker_post_timeout_ms", "1500"}};
  handleSettingsPost();
  check(server.status == 200 && settings::get().moonraker_post_timeout_ms == 1500,
        "telemetry read timeout is configurable through the settings API");
  for (const char *bad : {"99", "5001"}) {
    server.fields = {{"moonraker_post_timeout_ms", bad}};
    handleSettingsPost();
    check(server.status == 400 && settings::get().moonraker_post_timeout_ms == 1500,
          "out-of-range read timeouts keep the previous value");
  }

  check(!settings::get().feed_distance_from_hub_main && !settings::get().stop_unload_at_hub_main &&
            settings::get().hub_main_unload_extra_mm == 80, "hub controls default to off with 80 mm extra");
  server.fields = {{"feed_distance_from_hub_main", "true"}, {"stop_unload_at_hub_main", "1"},
                   {"hub_main_unload_extra_mm", "35"}};
  handleSettingsPost();
  check(server.status == 200 && settings::get().feed_distance_from_hub_main &&
            settings::get().stop_unload_at_hub_main && settings::get().hub_main_unload_extra_mm == 35,
        "hub controls accepted through the settings API");
  server.fields = {{"stop_unload_at_hub_main", "0"}, {"hub_main_unload_extra_mm", "1001"}};
  handleSettingsPost();
  check(server.status == 400 && settings::get().stop_unload_at_hub_main &&
            settings::get().hub_main_unload_extra_mm == 35,
        "out-of-range hub retraction rejects the whole settings request");

  check(!settings::get().macro_link_enabled && settings::get().macro_link_name == "pbf",
        "Macro Link defaults to disabled with the pbf name");
  server.fields = {{"macro_link_enabled", "true"}, {"macro_link_name", "  RIGHT_2  "}};
  handleSettingsPost();
  check(server.status == 200 && settings::get().macro_link_enabled &&
            settings::get().macro_link_name == "right_2",
        "Macro Link settings are applied and the name is normalized");
  for (const char *bad : {"", "_RIGHT", "2RIGHT", "RIGHT SIDE", "RIGHT\nPAUSE",
                          "ABCDEFGHIJKLMNOPQRSTUVWXYZ"}) {
    server.fields = {{"macro_link_enabled", "false"}, {"macro_link_name", bad}};
    handleSettingsPost();
    check(server.status == 400 && settings::get().macro_link_enabled &&
              settings::get().macro_link_name == "right_2",
          "invalid feeder name rejects the whole batch");
  }
}

void cleanupCases() {
  using moonraker::PrintState;
  settings::current = Settings();
  for (auto ps : {PrintState::kPrinting, PrintState::kPaused}) {
    for (bool fresh : {false, true}) {
      moonraker::value = {};
      moonraker::value.print_state = ps;
      moonraker::value.fresh = fresh;
      moonraker::value.nozzle_target = 220;
      moonraker::scripts.clear();
      ptest_phase = PtestPhase::kHeat;
      state = State::kFeeding;
      motor::moving = true;
      ptestEnd("print took over", false, "k1_printing");
      check(moonraker::scripts.empty(), "pressure cleanup does not override active print, including stale status");
      check(!ptestActive() && !motor::moving && state == State::kReady, "local pressure test still stops");
      btest_phase = BtestPhase::kDrain;
      motor::moving = true;
      btestEnd("print took over", false, "k1_printing");
      check(moonraker::scripts.empty() && !btestActive() && !motor::moving, "buffer cleanup leaves printer motor alone");
    }
    moonraker::value.fresh = true;
    check(std::string(testRefusal()) == "k1_printing", "printing and paused jobs refuse new tests");
  }
  moonraker::value.print_state = PrintState::kStandby;
  ptest_phase = PtestPhase::kHeat;
  moonraker::scripts.clear();
  ptestEnd("normal finish", true, "");
  check(moonraker::scripts == std::vector<std::string>{"M104 S0", "SET_STEPPER_ENABLE STEPPER=extruder ENABLE=0"},
        "idle test still restores nozzle target and releases printer motor");
}

void menuCases() {
  settings::current = Settings();
  for (bool lock : {false, true}) {
    settings::get().lock_printing = lock;
    moonraker::value.print_state = moonraker::PrintState::kPrinting;
    ui::menu_active = false;
    io::events = {io::KeyEvent::kBothLong};
    handleKeys();
    check(!ui::menuActive(), "printing refuses menu regardless of optional move lock");
    ui::menuOpen();
    back_click_pending = true;
    int saves = settings::saves;
    handleKeys();
    check(!ui::menuActive() && settings::saves == saves + 1 && !back_click_pending,
          "print arriving with menu open closes and saves without a key event");
  }
  moonraker::value.print_state = moonraker::PrintState::kStandby;
  io::events = {io::KeyEvent::kBothLong};
  handleKeys();
  check(ui::menuActive(), "idle menu still opens");
  ui::menuClose();
}

void freeCases() {
  settings::current = Settings();
  moonraker::value = {};
  state = State::kReady;
  free_blocked = true;
  freeTick(1000);
  check(free_blocked, "boot without a snapshot does not arm FREE");
  auto &s = moonraker::value;
  s.fresh = s.klippy_ready = s.pbf_display = true;
  s.print_state = moonraker::PrintState::kStandby;
  s.pbf_mode = 1;
  freeTick(1001);
  check(state == State::kReady && free_blocked, "residual FREE on first snapshot is ignored");
  s.pbf_mode = 0;
  freeTick(1002);
  check(!free_blocked, "valid cleared marker arms FREE");
  s.pbf_mode = 1;
  freeTick(1003);
  check(state == State::kFree, "new FREE after clear releases gear");
  s.fresh = false;
  freeTick(1004);
  check(state == State::kReady && free_blocked, "disconnect grips gear and latches block");
  s.fresh = true;
  freeTick(1005);
  check(state == State::kReady && free_blocked, "same FREE after reconnect does not release again");
  s.pbf_mode = 0;
  s.klippy_ready = false;
  freeTick(1006);
  check(free_blocked, "Klippy not ready cannot clear block");
  s.klippy_ready = true;
  s.pbf_display = false;
  freeTick(1007);
  check(free_blocked, "missing signal objects cannot clear block");
  s.pbf_display = true;
  freeTick(1008);
  s.pbf_mode = 1;
  freeTick(1009);
  check(state == State::kFree, "clear then fresh request works after reconnect");
  free_until_ms = 1010;
  freeTick(1011);
  check(state == State::kReady && free_blocked, "timeout grips and blocks same marker");
  s.fresh = false;
  freeTick(1012);
  s.fresh = true;
  freeTick(1013);
  check(state == State::kReady && free_blocked, "disconnect cannot undo timeout/manual latch");
}

void resetKeys(State initial) {
  settings::current = Settings();
  moonraker::value = {};
  moonraker::value.fresh = true;
  moonraker::value.print_state = moonraker::PrintState::kStandby;
  io::value = {true, true, false, false};
  state = initial;
  buffer_resume = {};
  ptest_phase = PtestPhase::kOff;
  btest_phase = BtestPhase::kOff;
  up_click_pending = back_click_pending = up_stop_press = up_click_stopped = false;
  swallow_up = swallow_back = manual_hold = web_hold = web_hold_refused = false;
  unload_from_click = back_convert_pending = follow_blocked_by_key = follow_command_armed = false;
  motor::moving = io::alarm_active = false;
  follow_return = State::kReady;
  loads = unloads = holds = 0;
  test_now = 10000;
}

void upTap() {
  handleKey(io::KeyEvent::kUpDown);
  test_now += 50;
  handleKey(io::KeyEvent::kUpShort);
  test_now += 100;
}

void followCommandCases() {
  resetKeys(State::kStaged);
  io::value.in2 = true;
  settings::current.retract_sync = false;
  moonraker::value = {};
  check(!cmdFollow().isEmpty() && !motor::moving, "follow requires a live printer link");

  moonraker::value.fresh = moonraker::value.klippy_ready = true;
  moonraker::value.age_ms = 0;
  moonraker::value.print_state = moonraker::PrintState::kPrinting;
  check(!cmdFollow().isEmpty() && !motor::moving, "follow cannot start during a print");
  moonraker::value.print_state = moonraker::PrintState::kPaused;
  check(cmdFollow().isEmpty() && follow_command_armed, "follow arms in STAGED while paused");
  check(serviceFollowCommand(io::value, millis(), true) && !motor::moving && state == State::kStaged,
        "armed follow waits for extrusion and owns the idle state");

  moonraker::value.extruder_velocity = 10;
  check(serviceFollowCommand(io::value, millis(), true) && state == State::kFollowing &&
            motor::moving && motor::move_dir == Dir::kFeed,
        "follow mirrors positive extrusion without a marker or retract sync");

  moonraker::value.age_ms = kFollowMaxAgeMs + 1;
  check(serviceFollowCommand(io::value, millis(), true) && !follow_command_armed &&
            !motor::moving && state == State::kStaged, "stale motion data stops and disarms follow");

  moonraker::value.age_ms = 0;
  moonraker::value.extruder_velocity = -10;
  check(cmdFollow().isEmpty() && serviceFollowCommand(io::value, millis(), true) &&
            motor::moving && motor::move_dir == Dir::kRetract, "follow also mirrors retraction");
  cmdStop();
  check(!follow_command_armed && !motor::moving && state == State::kReady,
        "general Stop halts active follow and settles from the filament sensors");

  startLoad(100, true);
  cmdStop();
  check(!motor::moving, "the general Stop command still halts an unrelated load");

  state = State::kStaged;
  check(cmdFollow().isEmpty(), "follow can be armed again after Stop");
  check(!serviceFollowCommand(io::value, millis() + kFollowCommandTimeoutMs, true) &&
            !follow_command_armed && !motor::moving, "an idle follow command automatically expires");

  state = State::kFree;
  moonraker::value.extruder_velocity = 0;
  check(cmdFollow().isEmpty() && state == State::kReady, "follow grips a previously released gear");
  check(!serviceFollowCommand(io::value, millis(), false) && !follow_command_armed,
        "deselection disarms a waiting follow command");

  state = State::kStaged;
  check(cmdFollow().isEmpty(), "follow can be armed before a general stop");
  cmdStop();
  check(!follow_command_armed && !motor::moving && state == State::kReady,
        "general Stop clears follow and still settles from the filament sensors");
}

void alarmRecoveryCases() {
  using io::KeyEvent;
  for (State alarm_state : {State::kStuck, State::kError}) {
    resetKeys(alarm_state);
    io::alarm_active = true;
    back_click_pending = back_convert_pending = true;
    upTap();
    test_now += kDoubleClickMs + 1;
    serviceClicks();
    check(state == State::kStaged && !io::alarm_active && !motor::moving && loads == 0 &&
              unloads == 0 && !back_click_pending && !back_convert_pending,
          "first UP tap clears the alarm into STAGED without starting a pending move");
    upTap();
    check(loads == 1 && state == State::kLoading, "next UP tap starts a full recovery load");

    resetKeys(alarm_state);
    io::alarm_active = true;
    handleKey(KeyEvent::kBackDown);
    handleKey(KeyEvent::kBackShort);
    test_now += kDoubleClickMs + 1;
    serviceClicks();
    check(state == State::kStaged && !io::alarm_active && !motor::moving && unloads == 0,
          "first BACK tap clears the alarm into STAGED without moving");
    handleKey(KeyEvent::kBackDown);
    handleKey(KeyEvent::kBackShort);
    test_now += kDoubleClickMs + 1;
    serviceClicks();
    check(unloads == 1 && loads == 0 && state == State::kUnloading,
          "next BACK tap starts a retract rather than a feed");

    resetKeys(alarm_state);
    io::alarm_active = true;
    cmdStop();
    check(state == State::kStaged && !io::alarm_active && !motor::moving,
          "general Stop clears the same alarm into STAGED");
  }

  resetKeys(State::kStuck);
  io::value = {};
  io::alarm_active = true;
  cmdStop();
  check(state == State::kEmpty && !io::alarm_active, "an empty feeder settles after alarm clear");
}

void keyCases() {
  for (State initial : {State::kLoading, State::kUnloading, State::kFollowing, State::kReady}) {
    for (bool paused : {false, true}) {
      resetKeys(initial);
      if (paused) moonraker::value.print_state = moonraker::PrintState::kPaused;
      motor::moving = true;
      if (initial == State::kReady) manual_hold = web_hold = true;
      upTap();
      check(!motor::moving, "first UP press immediately stops a manual move");
      check(up_click_pending && up_click_stopped, "stop click counts toward double UP");
      if (initial == State::kReady) check(web_hold_refused, "old web keep-alive cannot restart stopped move");
      upTap();
      check(state == State::kStaged && !motor::moving && !manual_hold && !web_hold,
            "two UP taps during feed/retract/follow/hold reach STAGED");
      test_now += 1000;
      serviceClicks();
      check(state == State::kStaged && loads == 0 && unloads == 0, "no delayed load after double UP");
    }
  }
  resetKeys(State::kUnloading);
  motor::moving = true;
  upTap();
  test_now += kDoubleClickMs + 1;
  serviceClicks();
  check(!up_click_pending && loads == 0 && !motor::moving, "single stop never becomes a load after timeout");

  resetKeys(State::kReady);
  upTap(); upTap();
  check(state == State::kStaged, "existing READY double click still stages");

  resetKeys(State::kStaged);
  upTap();
  check(loads == 1 && state == State::kLoading, "ordinary STAGED single UP still loads immediately");

  resetKeys(State::kLoading);
  motor::moving = true;
  handleKey(io::KeyEvent::kUpDown);
  test_now += 650;
  handleKey(io::KeyEvent::kUpHoldStart);
  handleKey(io::KeyEvent::kUpHoldEnd);
  check(!up_stop_press && !up_click_pending && holds == 0, "long stopping press cannot count as double click or manual hold");

  resetKeys(State::kLoading);
  motor::moving = true;
  handleKey(io::KeyEvent::kUpDown);
  handleKey(io::KeyEvent::kBackDown);
  // io.cpp suppresses the individual release events after a two-key combination.
  serviceClicks();
  check(!up_stop_press && !swallow_up && !up_click_pending,
        "two-key gesture with suppressed release cannot leave buffer waiting forever");

  resetKeys(State::kReady);
  moonraker::value.print_state = moonraker::PrintState::kPrinting;
  upTap(); upTap();
  check(state == State::kReady && !up_click_pending, "double UP cannot pause buffer during a locked print");

  resetKeys(State::kUnloading);
  motor::moving = true;
  upTap();
  moonraker::value.print_state = moonraker::PrintState::kPrinting;
  serviceClicks();
  check(!up_click_pending && !up_stop_press, "print takeover clears pending stop gesture without a key event");

  resetKeys(State::kFollowing);
  motor::moving = true;
  moonraker::value.pbf_mode = 2;
  moonraker::value.extruder_velocity = 5;
  upTap(); upTap();
  check(!maybeStartFollowing() && state == State::kStaged, "same printer move cannot undo manual STAGED");
  moonraker::value.extruder_velocity = 0;
  check(!maybeStartFollowing(), "printer stop rearms follow without movement");
  moonraker::value.extruder_velocity = -5;
  check(maybeStartFollowing(), "next printer move can follow normally");
}

void beginUnload(float limit, bool full, bool from_loaded) {
  settings::current = Settings();
  io::value = {true, true, false, false};
  state = State::kUnloading;
  motor::moving = true;
  unload_start_pos = test_pos = 0;
  unload_limit_mm = limit;
  unload_full = full;
  unload_from_loaded = from_loaded;
  unload_past_gear = false;
  unload_runout = false;
  io::hub_value = hub::State::kUnavailable;
  armHubUnload();
}

void unloadTo(float moved, bool in2) {
  io::value.in2 = in2;
  test_pos = -moved;
  updateUnloading(io::value);
}

void unloadCases() {
  beginUnload(520, true, false);
  unload_runout = true;
  check(!settings::get().stop_unload_at_in2, "configured IN2 stop is off for the runout override test");
  unloadTo(125, true);
  check(motor::moving, "runout continues while IN2 detects filament");
  unloadTo(126, false);
  check(state == State::kUnloaded && !motor::moving && message == "stopped at IN2",
        "runout halts on the first cleared IN2 sample without the normal extra pull");
  beginUnload(520, true, false);
  unload_runout = true;
  unloadTo(520, true);
  check(state == State::kStaged && !motor::moving && std::string(unload_result) == "distance_limit",
        "runout reports a retryable distance limit when IN2 has not cleared");
  settings::current = Settings();
  settings::get().unload_mm = 300;
  settings::get().unload_measured_mm = 500;
  check(fullUnloadLimit() == 520, "a longer learned unload includes the 20 mm margin");
  settings::get().unload_mm = 2000;
  check(fullUnloadLimit() == 2000, "a short learned unload honors the configured retract distance");
  settings::get().unload_measured_mm = 2500;
  settings::get().lock_move_distance = true;
  check(fullUnloadLimit() == 2000, "locked distances use the configured retract distance even when the learned distance is longer");
  settings::get().lock_move_distance = false;
  settings::get().unload_measured_mm = 0;
  settings::get().load_mm = 100;
  check(fullUnloadLimit() == 2000, "a short estimated unload honors the configured retract distance");
  settings::get().unload_mm = 300;
  check(fullUnloadLimit() == settings::get().preload_mm + pathMm() + kUnloadMarginMm,
        "unmeasured path keeps the estimate");

  beginUnload(520, true, false);
  unloadTo(510, true);
  unloadTo(511, false);  // the tip clears the gear 9 mm short of the limit
  unloadTo(521, false);
  check(state == State::kUnloading && motor::moving, "limit does not cut the pull past the gear short");
  unloadTo(526, false);
  check(state == State::kUnloaded && !motor::moving && message == "pull out or reload",
        "full unload still finishes 15 mm past the gear");

  beginUnload(520, true, false);
  settings::get().stop_unload_at_in2 = true;
  unloadTo(511, false);
  check(state == State::kUnloaded && !motor::moving && message == "stopped at IN2",
        "optional IN2 stop bypasses the original 15 mm pull");

  beginUnload(520, true, false);
  int jams = stats::unload_jams;
  unloadTo(519, true);
  check(state == State::kUnloading && motor::moving, "no jam before the limit");
  unloadTo(520, true);
  check(state == State::kError && !motor::moving && stats::unload_jams == jams + 1,
        "tip still in the gear at the limit is a jam");

  beginUnload(1000, true, true);
  settings::get().unload_mm = 450;
  settings::get().unload_measured_mm = 500;
  unloadTo(480, false);
  check(settings::get().unload_measured_mm == 480 && fullUnloadLimit() == 500,
        "unload from the printer relearns the limit");

  beginUnload(1000, true, true);
  settings::get().stop_unload_at_in2 = true;
  settings::get().unload_mm = 450;
  settings::get().unload_measured_mm = 500;
  int saves_before_unload = settings::saves;
  unloadTo(480, false);
  check(settings::saves == saves_before_unload + 1 && !settings::moving_at_save,
        "optional IN2 stop halts the motor before saving the learned distance");
  check(settings::get().unload_measured_mm == 480 && fullUnloadLimit() == 500,
        "optional IN2 stop still learns the unload limit");

  beginUnload(600, false, false);
  unloadTo(600, true);
  check(state == State::kStaged && !motor::moving, "distance unload still stops at its distance");
  test_pos = 0;
}

void hubMotionCases() {
  constexpr auto kEmpty = hub::State::kEmpty;
  constexpr auto kMain = hub::State::kMain;
  constexpr auto kUnavailable = hub::State::kUnavailable;
  const auto beginHubFeed = [](hub::State sensor, bool enabled = true,
                               hub::State remote = hub::State::kUnavailable) {
    settings::current = Settings();
    settings::get().feed_distance_from_hub_main = enabled;
    io::hub_value = sensor;
    moonraker::remote_hub_value = remote;
    load_start_pos = test_pos = 100;
    load_target_mm = 200;
    motor::moves = 0;
    armHubLoad();
    startLoadMove(load_target_mm);
  };

  beginHubFeed(kEmpty);
  test_pos = 130;
  resetLoadAtHub();
  check(load_count_start_pos == 100 && motor::moves == 1, "no hub edge keeps the original feed");
  io::hub_value = kMain;
  resetLoadAtHub();
  check(load_count_start_pos == 130 && load_start_pos == 100 && motor::moves == 2 &&
            load_target_mm == 200 && motor::move_mm == 160 && !load_soft_phase,
        "hub edge resets the counted distance and re-plans the normal fast and slow feed");
  io::hub_value = kEmpty;
  resetLoadAtHub();
  io::hub_value = kMain;
  test_pos = 135;
  resetLoadAtHub();
  check(load_count_start_pos == 130 && motor::moves == 2, "hub feed reset can happen only once");

  for (auto sensor : {kMain, kUnavailable, kEmpty}) {
    beginHubFeed(sensor, sensor != kEmpty);
    io::hub_value = kEmpty;
    resetLoadAtHub();
    io::hub_value = kMain;
    resetLoadAtHub();
    check(motor::moves == 1, "a disabled, initially occupied, or absent hub does not extend a feed");
  }
  beginHubFeed(kEmpty);
  io::hub_value = kUnavailable;
  resetLoadAtHub();
  io::hub_value = kMain;
  resetLoadAtHub();
  check(motor::moves == 1, "a hub that drops out cannot create a feed edge when it returns");
  beginHubFeed(kEmpty);
  test_pos = 300;
  load_soft_phase = true;
  motor::moving = false;
  io::hub_value = kMain;
  resetLoadAtHub();
  check(motor::moves == 1, "a hub edge at the end of a completed feed does not restart it");

  beginHubFeed(kUnavailable, true, kEmpty);
  test_pos = 125;
  moonraker::remote_hub_value = kMain;
  resetLoadAtHub();
  check(load_count_start_pos == 125 && motor::moves == 2, "virtual Hub Main rise resets the feed count");

  beginHubFeed(kUnavailable, true, kEmpty);
  moonraker::remote_hub_value = kUnavailable;
  resetLoadAtHub();
  moonraker::remote_hub_value = kMain;
  resetLoadAtHub();
  check(motor::moves == 1 && !load_hub_pending, "expired virtual hub bypasses the rest of the feed");

  beginHubFeed(kEmpty, true, kMain);
  resetLoadAtHub();
  check(motor::moves == 1 && load_hub_pending, "a physical hub takes priority over virtual readings");
  io::hub_value = kUnavailable;
  resetLoadAtHub();
  check(motor::moves == 1 && !load_hub_pending, "switching hub source cannot trigger an edge");

  const auto beginHubUnload = [](hub::State sensor, uint16_t extra, bool full = true,
                                 bool in2_enabled = true,
                                 hub::State remote = hub::State::kUnavailable) {
    moonraker::remote_hub_value = remote;
    beginUnload(100, full, true);
    settings::get().stop_unload_at_hub_main = true;
    settings::get().hub_main_unload_extra_mm = extra;
    settings::get().stop_unload_at_in2 = in2_enabled;
    io::hub_value = sensor;
    motor::moves = 0;
    armHubUnload();
  };
  beginHubUnload(kMain, 0);
  io::hub_value = kEmpty;
  unloadTo(50, true);
  check(state == State::kStaged && !motor::moving && motor::moves == 0,
        "zero extra halts at Hub Main while the gear still holds filament");

  beginHubUnload(kMain, 30);
  io::hub_value = kEmpty;
  unloadTo(50, true);
  check(motor::moves == 1 && motor::move_dir == Dir::kRetract && motor::move_mm == 30 && motor::moving,
        "hub edge schedules the configured extra retract");
  unloadTo(60, false);
  check(state == State::kUnloaded && !motor::moving && message == "stopped at IN2 after Hub Main",
        "armed IN2 caps the extra retract after a valid hub edge");

  beginHubUnload(kMain, 30, false, false);
  io::hub_value = kEmpty;
  unloadTo(95, true);
  check(motor::move_mm == 30 && motor::moving,
        "hub clearance replaces the remaining unload distance with the configured extra");
  motor::moving = false;
  unloadTo(125, true);
  check(state == State::kStaged && message == "Hub Main extra retraction done",
        "finishing the extra retract stages filament still in the gear");

  for (bool tied : {false, true}) {
    beginHubUnload(kMain, 30);
    settings::get().unload_measured_mm = 80;
    const int saves = settings::saves;
    const int jams = stats::unload_jams;
    if (tied) io::hub_value = kEmpty;
    unloadTo(50, false);
    check(state == State::kError && !motor::moving && motor::moves == 0 &&
              settings::saves == saves && settings::get().unload_measured_mm == 80 &&
              stats::unload_jams == jams + 1,
          "IN2 clearing first or with Hub Main faults without extra retract or calibration");
  }

  for (auto sensor : {kEmpty, kUnavailable, kMain}) {
    beginHubUnload(sensor, 30);
    io::hub_value = sensor == kMain ? kUnavailable : kMain;
    unloadTo(30, true);
    io::hub_value = kEmpty;
    unloadTo(40, true);
    check(state == State::kUnloading && motor::moves == 0,
          "empty or absent at start, or a disconnect while armed, does not create an unload edge");
    unloadTo(50, false);
    check(state == State::kUnloaded && message == "stopped at IN2",
          "unarmed hub unload falls back to existing IN2 logic");
  }
  beginUnload(100, true, false);
  io::hub_value = kMain;
  armHubUnload();
  io::hub_value = kEmpty;
  unloadTo(50, true);
  check(state == State::kUnloading && motor::moving, "disabled hub stop ignores a valid falling edge");

  beginHubUnload(kUnavailable, 0, true, true, kMain);
  moonraker::remote_hub_value = kEmpty;
  unloadTo(50, true);
  check(state == State::kStaged && !motor::moving, "virtual Hub Main can stop an unload immediately");

  beginHubUnload(kUnavailable, 30, true, true, kMain);
  moonraker::remote_hub_value = kEmpty;
  unloadTo(50, true);
  check(motor::moves == 1 && motor::move_mm == 30 && motor::moving,
        "virtual Hub Main clear starts the configured extra retract");
  moonraker::remote_hub_value = kUnavailable;
  unloadTo(55, true);
  check(state == State::kUnloading && motor::moving, "expiry leaves a confirmed extra retract bounded");
  unloadTo(60, false);
  check(state == State::kUnloaded && !motor::moving && message == "stopped at IN2 after Hub Main",
        "IN2 caps extra retraction after a virtual hub edge even after expiry");

  beginHubUnload(kUnavailable, 30, true, true, kMain);
  moonraker::remote_hub_value = kUnavailable;
  unloadTo(30, true);
  moonraker::remote_hub_value = kEmpty;
  unloadTo(40, true);
  check(state == State::kUnloading && motor::moves == 0, "expired virtual hub cannot start extra retraction");
  unloadTo(50, false);
  check(state == State::kUnloaded && message == "stopped at IN2", "expired virtual hub falls back to IN2");
  moonraker::remote_hub_value = kUnavailable;
  test_pos = 0;
}

void resetRelax(bool heater_is_off) {
  settings::current = Settings();
  settings::get().overfeed_mm = 15;
  io::value = {true, true, false, false};  // carriage out: the buffer holds its parked slack
  state = State::kReady;
  ptest_phase = PtestPhase::kOff;
  btest_phase = BtestPhase::kOff;
  manual_hold = web_hold = false;
  motor::moving = false;
  motor::moves = 0;
  heater_off = heater_is_off;
  relaxing = false;
  relax_count = 0;
  test_now = 10000;
  relax_wait_ms = test_now;
  test_pos = 0;
  message = "";
}

void relaxAt(uint32_t dt, bool home, float pulled) {
  test_now += dt;
  io::value.buf_rest = home;
  test_pos = -pulled;
  relaxTick(io::value, test_now);
}

// Starts a relax from a settled, cold, parked buffer and checks that it did start.
void startRelax() {
  int moves = motor::moves;
  relaxAt(kRelaxSettleMs, false, 0);
  check(relaxing && motor::moves == moves + 1, "settled cold buffer starts a relax");
}

void relaxCases() {
  resetRelax(false);
  relaxAt(5000, false, 0);
  check(motor::moves == 0 && !relaxing, "heater on: the parked buffer stays as it is");
  heater_off = true;
  relaxAt(100, false, 0);
  relaxAt(kRelaxSettleMs - 200, false, 0);
  check(motor::moves == 0, "heater off: waits for the carriage to settle first");
  relaxAt(200, false, 0);
  check(relaxing && motor::moves == 1 && motor::move_dir == Dir::kRetract &&
            motor::move_mm == 15 + kRelaxMarginMm && motor::move_speed == kRelaxSpeed,
        "pulls back slowly, at most the parking amount + margin");
  relaxAt(500, false, 8);
  check(relaxing && motor::moving && message == "relaxing buffer 8mm", "keeps pulling while out");
  relaxAt(500, true, 14);
  check(!relaxing && !motor::moving && message == "Printer heater off",
        "stops the moment the carriage is home");
  relaxAt(5000, true, 14);
  check(motor::moves == 1, "a home carriage is never pulled further");

  // The end-of-print retract and head moves can push the carriage out again.
  for (int round = 2; round <= kRelaxMax; ++round) {
    relaxAt(100, false, 14);
    check(!relaxing, "a carriage pushed out again settles before the next relax");
    startRelax();
    relaxAt(500, true, 17);
  }
  relaxAt(100, false, 17);
  relaxAt(10000, false, 17);
  check(motor::moves == kRelaxMax && !relaxing, "at most kRelaxMax relaxes per heater-off stretch");
  heater_off = false;
  relaxAt(100, false, 17);
  heater_off = true;
  relaxAt(100, false, 17);
  startRelax();
  check(relax_count == 1, "heating up starts a new stretch");
  heater_off = false;
  relaxAt(100, false, 20);
  check(!relaxing && !motor::moving, "heating again stops a relax at once");

  resetRelax(true);
  startRelax();
  motor::moving = false;  // the whole distance ran out with the carriage still out
  relaxAt(3000, false, 15 + kRelaxMarginMm);
  relaxAt(10000, false, 15 + kRelaxMarginMm);
  check(!relaxing && motor::moves == 1, "a relax that ran its whole distance is not repeated");

  resetRelax(true);
  startRelax();
  motor::moving = false;  // a key press stopped it
  relaxAt(100, false, 5);
  relaxAt(10000, false, 5);
  check(!relaxing && motor::moves == 1, "a relax stopped by a key stays stopped until reheating");

  for (int busy = 0; busy < 4; ++busy) {
    resetRelax(true);
    manual_hold = busy == 0;
    web_hold = busy == 1;
    if (busy == 2) ptest_phase = PtestPhase::kHeat;
    motor::moving = busy == 3;
    relaxAt(10000, false, 0);
    check(motor::moves == 0 && !relaxing, "no relax during manual holds, web holds, tests or own moves");
  }
  resetRelax(true);
  relaxAt(10000, true, 0);
  check(motor::moves == 0, "an empty buffer is left alone");
  test_pos = 0;
}

// READY's message stays on screen through every top-up, so a stale hold text would last a print.
void holdMessageCases() {
  moonraker::value = moonraker::Snapshot();
  heater_off = true;
  message = "Printer heater off";
  endHoldMessage(false);
  check(message == "Printer heater off", "heater message stays while the heater is off");
  heater_off = false;
  endHoldMessage(false);
  check(message == "buffer on", "heater message goes when the printer heats again");
  moonraker::value.fresh = true;
  moonraker::value.print_state = moonraker::PrintState::kPrinting;
  message = "Printer heater off";
  endHoldMessage(false);
  check(message == "Printer printing: buffer on", "a print that heats up says the buffer is on");
  message = "relaxing buffer 8mm";
  endHoldMessage(false);
  check(message == "Printer printing: buffer on", "a relax message goes on reheating too");
  for (const char *anchor : {"waiting for Printer", "Printer extruder empty"}) {
    message = anchor;
    endHoldMessage(false);
    check(message == anchor, "an anchor hold keeps its message until a top-up starts");
    endHoldMessage(true);
    check(message == "Printer printing: buffer on", "a starting top-up ends the anchor message");
  }
  message = "loaded 1040mm (at extruder)";
  endHoldMessage(true);
  check(message == "loaded 1040mm (at extruder)", "other READY messages are left alone");
  moonraker::value = moonraker::Snapshot();
}

void hubCases() {
  const auto checkReading = [](uint32_t mv, bool ext, bool main) {
    const auto decoded = hub::decode(mv);
    check(decoded != hub::State::kUnavailable &&
              hub::externalPresent(decoded) == ext && hub::mainPresent(decoded) == main,
          "hub voltage maps to the expected sensor flags");
  };
  checkReading(1208, true, true);
  checkReading(1498, true, false);
  checkReading(1630, false, true);
  checkReading(2177, false, false);
  check(hub::decode(0) == hub::State::kUnavailable, "zero hub signal is unavailable");
  check(hub::decode(1099) == hub::State::kUnavailable, "hub signal below range is unavailable");
  check(hub::decode(2301) == hub::State::kUnavailable, "hub signal above range is unavailable");
}

void macroSelectionCases() {
  settings::current = Settings();
  const uint32_t old_now = test_now;
  state = State::kReady;
  motor::moving = manual_hold = web_hold = false;
  up_click_pending = back_click_pending = swallow_up = swallow_back = false;
  moonraker::Snapshot selection;
  check(!suspendUnselected(selection), "Macro Link off keeps original movement");
  settings::current.macro_link_enabled = true;
  selection.selection_generation = 7;
  check(suspendUnselected(selection), "Macro Link starts with printer automation inhibited");
  acknowledgeLocalIdle(selection);
  check(moonraker::idle_ack == 7, "an unselected idle feeder acknowledges deselection");
  selection.selection_ready = selection.fresh = true;
  check(!suspendUnselected(selection), "fresh selection allows movement");
  state = State::kFeeding;
  motor::moving = true;
  selection.selection_generation = 8;
  selection.selection_ready = false;
  check(suspendUnselected(selection) && state == State::kReady && !motor::moving,
        "deselection halts printer-driven feeding");
  acknowledgeLocalIdle(selection);
  check(moonraker::idle_ack == 8 && !moonraker::moving_at_idle_ack,
        "deselection acknowledges after halting printer motion");

  state = State::kEmpty;
  prev = {false, false, false, false};
  io::value = {true, false, false, false};
  check(suspendUnselected(selection) && runPreloadState(io::value) &&
            state == State::kInserting && motor::moving, "insertion works while unselected");
  io::value.in2 = true;
  check(suspendUnselected(selection) && motor::moving && runPreloadState(io::value) &&
            state == State::kPreload, "the unselected feeder progresses from insertion to preload");
  motor::moving = false;
  acknowledgeLocalIdle(selection);
  check(moonraker::idle_ack == 0, "a local sequence waits to acknowledge until its final state");
  check(runPreloadState(io::value) && state == State::kStaged, "unselected preload stages filament");

  io::events = {io::KeyEvent::kUpDown, io::KeyEvent::kUpShort};
  handleKeys(false);
  check(state == State::kLoading && motor::moving && suspendUnselected(selection) && motor::moving,
        "the UP button can start and continue a load while unselected");
  acknowledgeLocalIdle(selection);
  check(moonraker::idle_ack == 0, "an unselected feeder does not issue a new idle ack during a key load");

  motor::moving = false;
  state = State::kReady;
  io::events = {io::KeyEvent::kBackDown, io::KeyEvent::kBackShort};
  handleKeys(false);
  test_now += kDoubleClickMs + 1;
  serviceClicks();
  check(state == State::kUnloading && motor::moving && suspendUnselected(selection) && motor::moving,
        "the BACK button can start and continue an unload while unselected");

  state = State::kStaged;
  motor::moving = false;
  io::events = {io::KeyEvent::kBackHoldStart};
  handleKeys(false);
  check(suspendUnselected(selection) && motor::moving && manual_hold,
        "a physical hold continues while unselected");
  io::events = {io::KeyEvent::kBackHoldEnd};
  handleKeys(false);
  check(!motor::moving && !manual_hold, "releasing the physical button stops the hold");

  state = State::kStaged;
  io::value = {true, true, false, false};
  moonraker::value = selection;
  check(cmdLoad() == "Feeder is not selected and active in Klipper." &&
            cmdUnload(false, false) == "Feeder is not selected and active in Klipper." && !motor::moving,
        "an unselected feeder refuses remote load and unload");

  moonraker::value.selection_ready = moonraker::value.fresh = true;
  state = State::kReady;
  check(cmdLoad() == "Filament is already at the printer." && !motor::moving, "remote load in READY is ignored like a physical UP tap");

  state = State::kStaged;
  check(cmdLoad().isEmpty() && state == State::kLoading && motor::moving,
        "remote load starts the same full load as the UP button");
  check(suspendUnselected(selection) && state == State::kLoading && motor::moving,
        "an accepted remote load continues on deselection");
  acknowledgeLocalIdle(selection);
  check(moonraker::idle_ack == 0, "remote load delays the idle acknowledgment while moving");

  selection.selection_ready = true;
  selection.fresh = false;
  check(suspendUnselected(selection) && state == State::kLoading && motor::moving,
        "an accepted remote load continues when Moonraker goes stale");

  motor::moving = false;
  state = State::kReady;
  check(cmdUnload(false, false).isEmpty() && state == State::kUnloading && motor::moving,
        "remote unload starts a full unload");
  check(suspendUnselected(selection) && state == State::kUnloading && motor::moving,
        "an accepted remote unload continues when Moonraker goes stale");
  selection.selection_ready = false;
  check(suspendUnselected(selection) && state == State::kUnloading && motor::moving,
        "an accepted remote unload continues on deselection");

  state = State::kStaged;
  motor::moving = false;
  startLoad(100, false);
  check(suspendUnselected(selection) && !motor::moving,
        "a remote distance feed still halts on deselection");
  test_now = old_now;
  settings::current = Settings();
}

void remoteHubCases() {
  using hub::State;
  hub::RemoteReading hub;
  check(hub.state(0) == State::kUnavailable, "no network hub sample starts unavailable");
  hub.observe(30, State::kMain, 40);
  hub.observe(30, State::kMain, 200);
  check(hub.state(200) == State::kUnavailable, "repeated cached first sample stays unavailable");
  hub.observe(31, hub::fromSensors(true, false), 240);
  check(hub.state(240) == State::kMain, "changed sample confirms a physical source");
  hub.observe(31, State::kEmpty, 2100);
  check(hub.state(2239) == State::kMain, "same sample neither overwrites nor refreshes the reading");
  check(hub.state(2240) == State::kUnavailable, "remote hub expires two seconds after last change");
  hub.observe(32, hub::fromSensors(false, false), 2300);
  check(hub.state(2300) == State::kEmpty, "a new sample recovers, including both sensors clear");
  hub = hub::RemoteReading();
  hub.observe(32, State::kMain, 3500);
  check(hub.state(3500) == State::kUnavailable, "replacing the source requires a new baseline");
  hub.observe(UINT32_MAX, hub::fromSensors(false, true), UINT32_MAX - 50);
  check(hub.state(100) == State::kExternal, "receiving clock wrap keeps fresh samples");
  hub.observe(0, hub::fromSensors(true, true), 150);
  check(hub.state(150) == State::kBoth, "sample counter wrap counts as a changed reading");
  check(hub.state(2150) == State::kUnavailable, "wrapped reading expires normally");
}

void directHubCases() {
  using hub::Source;
  using hub::State;
  settings::current = Settings();
  check(settings::get().remote_hub_address.isEmpty(), "old settings default to the Klipper hub link");
  check(settings::set("remote_hub_address", " 192.168.1.96 ", false) &&
            settings::get().remote_hub_address == "192.168.1.96",
        "accept and trim a direct feeder IPv4 address");
  for (const char *bad : {"http://192.168.1.96", "192.168.1.96:80", "192.168.1.96/path",
                          "192.168.1.256", "192.168.1", "192..1.96", "192.168.1.096",
                          "192.168.1.96\n192.168.1.98", "peer.local"}) {
    check(!settings::set("remote_hub_address", bad, false) &&
              settings::get().remote_hub_address == "192.168.1.96",
          "reject invalid peer addresses without changing configuration");
  }

  peer_hub::source_address = "192.168.1.96";
  peer_hub::value = State::kExternal;
  moonraker::remote_hub_value = State::kMain;
  auto reading = hubReading(State::kUnavailable);
  check(reading.source == Source::kDirect && reading.state == State::kExternal,
        "the configured direct source works with Macro Link disabled");
  reading = hubReading(State::kEmpty);
  check(reading.source == Source::kLocal && reading.state == State::kEmpty,
        "a local hub takes priority over the direct peer");
  check(settings::set("remote_hub_enabled", "0", false) &&
            settings::get().remote_hub_address == "192.168.1.96" &&
            hubReading(State::kUnavailable).source == Source::kNone,
        "disabling remote hub ignores a direct peer without clearing its address");
  check(hubReading(State::kEmpty).source == Source::kLocal,
        "disabling remote hub keeps the physical hub available");
  const bool was_usb = moonraker::value.via_usb;
  moonraker::value.via_usb = true;
  check(hubReading(State::kUnavailable).source == Source::kNone,
        "disabling remote hub ignores USB shared readings");
  moonraker::value.via_usb = false;
  check(settings::set("remote_hub_address", "", false) &&
            hubReading(State::kUnavailable).source == Source::kNone,
        "disabling remote hub ignores the Klipper shared hub");
  check(settings::set("remote_hub_address", "192.168.1.96", false) &&
            settings::set("remote_hub_enabled", "1", false) &&
            hubReading(State::kUnavailable).source == Source::kDirect,
        "re-enabling remote hub uses the stored peer address");
  moonraker::value.via_usb = true;
  check(hubReading(State::kUnavailable).source == Source::kRemote,
        "re-enabling remote hub restores USB shared readings");
  moonraker::value.via_usb = was_usb;
  settings::get().remote_hub_address = "192.168.1.98";
  reading = hubReading(State::kUnavailable);
  check(reading.source == Source::kNone && reading.state == State::kUnavailable,
        "a changed or stale direct source cannot fall back to cached Klipper values");
  check(settings::set("remote_hub_address", "", false) &&
            hubReading(State::kUnavailable).source == Source::kRemote,
        "clearing the peer restores the configured Klipper hub path");

  hub::TimedReading direct;
  check(direct.state(100) == State::kUnavailable, "the direct cache starts empty");
  direct.refresh(State::kEmpty, 100);
  check(direct.state(100) == State::kEmpty, "the first direct response can be used immediately");
  direct.refresh(State::kEmpty, 1000);
  check(direct.state(2999) == State::kEmpty, "unchanged direct sensor values refresh the lease");
  check(direct.state(3000) == State::kUnavailable, "direct sensor values expire after two seconds");
  direct.refresh(State::kMain, 3100);
  direct.refresh(State::kUnavailable, 3300);
  check(direct.state(3300) == State::kUnavailable, "an explicit peer disconnect clears the reading");
  settings::current = Settings();
  peer_hub::value = moonraker::remote_hub_value = State::kUnavailable;
}

void hotspotSettingsCases() {
  settings::current = Settings();
  check(settings::get().disable_hotspot_on_sta && settings::get().disable_wifi_on_usb,
        "legacy hotspot and USB radio policies remain the defaults");
  check(settings::set("hotspot_ssid", "Feeder Setup", false) &&
            settings::get().hotspot_ssid == "Feeder Setup",
        "custom hotspot name is stored separately from the router SSID");
  check(!settings::set("hotspot_ssid", std::string(33, 'x').c_str(), false) &&
            settings::get().hotspot_ssid == "Feeder Setup",
        "reject a hotspot name over 32 bytes without changing the existing name");
  check(settings::set("hotspot_password", "a valid pass", false) &&
            settings::get().hotspot_password == "a valid pass",
        "accept a custom WPA2 hotspot password");
  for (const char *bad : {"short12", "valid\nnextline", "password\xC3\xA9"}) {
    check(!settings::set("hotspot_password", bad, false) &&
              settings::get().hotspot_password == "a valid pass",
          "reject invalid hotspot passwords without changing the existing password");
  }
  check(!settings::set("hotspot_password", std::string(64, 'x').c_str(), false),
        "reject a hotspot password over 63 bytes");
  check(settings::set("hotspot_password", "", false) && settings::get().hotspot_password.isEmpty(),
        "empty hotspot password restores the factory setting");
  check(settings::set("disable_hotspot_on_sta", "0", false) &&
            settings::set("disable_wifi_on_usb", "0", false) &&
            !settings::get().disable_hotspot_on_sta && !settings::get().disable_wifi_on_usb,
        "both Wi-Fi radio policies can be turned off independently of station settings");
  settings::current = Settings();
}

void restartCases() {
  resetKeys(State::kReady);
  check(idleForRestart(), "an idle feeder can restart");
  for (State active : {State::kInserting, State::kPreload, State::kLoading,
                       State::kUnloading, State::kFollowing}) {
    resetKeys(active);
    check(!idleForRestart(), "an active feeder sequence prevents restart even between moves");
  }
  resetKeys(State::kFeeding);
  motor::moving = true;
  check(!idleForRestart(), "buffer motion prevents a restart");
  resetKeys(State::kReady);
  web_hold = true;
  check(!idleForRestart(), "a held control prevents a restart");
  resetKeys(State::kReady);
  ptest_phase = PtestPhase::kHeat;
  check(!idleForRestart(), "an active setup test prevents restart");
  resetKeys(State::kReady);
}

void usbCases() {
  usb_link::Lease lease;
  check(!lease.canOpen(3, 0), "USB open requires a prior hello");
  lease.challenge = 3;
  lease.last_probe = UINT32_MAX - 10;
  check(!lease.canOpen(4, 1), "USB open rejects a different challenge");
  check(lease.canOpen(3, 1), "USB challenge stays valid across time wrap");
  check(!lease.canOpen(3, 5000), "USB open rejects an expired challenge");
  lease.open(5, UINT32_MAX - 10);
  check(!lease.canOpen(3, 1), "USB challenge cannot be reused while session is active");
  check(!lease.authorizes(4, 1), "USB session rejects the wrong token");
  check(lease.authorizes(5, 1), "USB session stays valid across time wrap");
  check(!lease.expired(29988), "USB lease stays open just before 30 seconds");
  check(!lease.renew(4, 29988), "USB request with the wrong token cannot renew the session");
  check(lease.expired(29989), "USB lease expires at the 30-second deadline");
  check(!lease.renew(5, 29989), "USB request at the deadline cannot revive the session");
  lease.open(6, 1000);
  check(lease.renew(6, 26000), "Any request with a valid session token renews the USB lease");
  check(lease.authorizes(6, 31000), "USB request extended the original deadline");
  check(lease.expired(56000), "USB timeout runs from the last authenticated request");

  settings::current = Settings();
  moonraker::Snapshot printer;
  printer.via_usb = true;
  check(!moonraker::automationAllowed(printer), "USB disables automation before printer data");
  printer.selection_ready = printer.klippy_ready = printer.fresh = true;
  check(!moonraker::automationAllowed(printer), "USB cannot move with unknown print state");
  printer.print_state = moonraker::PrintState::kStandby;
  check(moonraker::automationAllowed(printer), "USB enables automation when selected and ready");
  printer.fresh = false;
  check(!moonraker::automationAllowed(printer), "USB rejects stale printer data");
}

void stateControlCases() {
  resetKeys(State::kReady);
  moonraker::value.klippy_ready = true;
  test_pos = 100;
  check(cmdChangeState("stage").isEmpty() && state == State::kStaged && !motor::isMoving(),
        "stage pauses a ready feeder without moving filament");
  test_pos -= 2;
  check(!cmdChangeState("ready").isEmpty() && state == State::kStaged,
        "resume refuses a feeder backed away from its staged position");
  test_pos += 2;
  moonraker::value.ext_sensor_present = true;
  check(!cmdChangeState("ready").isEmpty(), "resume refuses an empty printer sensor");
  moonraker::value.ext_sensor = true;
  check(cmdChangeState("ready").isEmpty() && state == State::kReady && !motor::isMoving(),
        "resume restores buffer control without commanding a load");
  enter(State::kPreload);
  enter(State::kStaged);
  check(!cmdChangeState("ready").isEmpty(), "a preload cannot become READY through the state control");

  for (auto unavailable : {State::kNoDriver, State::kEmpty, State::kLoading, State::kFeeding,
                           State::kUnloading}) {
    enter(unavailable);
    for (auto command : {"stage", "ready", "standby", "recover", "preload"})
      check(!cmdChangeState(command).isEmpty() && state == unavailable,
            "state controls leave protected states alone");
  }
  enter(State::kStandby);
  const auto before_manual_reset = manual_buffer_reset;
  check(cmdChangeState("ready").isEmpty() && state == State::kReady &&
        manual_buffer_reset == before_manual_reset + 1, "explicit READY from standby acknowledges recovery");
  for (auto alarm : {State::kError, State::kStuck}) {
    enter(alarm);
    io::alarm_active = true;
    moonraker::value.print_state = moonraker::PrintState::kPrinting;
    check(!cmdChangeState("recover").isEmpty() && io::alarm_active, "active print blocks recovery");
    moonraker::value.print_state = moonraker::PrintState::kPaused;
    check(cmdChangeState("recover").isEmpty() && state == State::kStaged &&
              !io::alarm_active && !motor::isMoving(),
          "paused print allows alarm recovery to STAGED without motion");
    check(!cmdChangeState("ready").isEmpty(), "alarm recovery does not authorize direct READY");
  }
  enter(State::kError);
  io::value.in1 = io::value.in2 = false;
  check(cmdChangeState("recover").isEmpty() && state == State::kEmpty,
        "alarm recovery without filament settles to EMPTY");

  for (auto mode : {State::kFree, State::kFollowing}) {
    resetKeys(State::kReady);
    moonraker::value.klippy_ready = true;
    moonraker::value.extruder_pos = 90;
    enter(mode);
    moonraker::value.extruder_pos = 80;
    check(!cmdChangeState("ready").isEmpty() && state == mode,
          "READY cannot assume filament is still loaded after printer retraction");
    moonraker::value.extruder_pos = 91;
    moonraker::value.extruder_velocity = 4;
    check(!cmdChangeState("stage").isEmpty() && state == mode,
          "cannot leave FREE or FOLLOW while extruder is moving");
    moonraker::value.extruder_velocity = 0;
    motor::moving = mode == State::kFollowing;
    follow_command_armed = mode == State::kFollowing;
    check(cmdChangeState("stage").isEmpty() && state == State::kStaged &&
              !motor::isMoving() && !follow_command_armed && !free_from_retract,
          "STAGED cleanly leaves either override once the extruder stops");
    check(cmdChangeState("ready").isEmpty() && state == State::kReady,
          "STAGED retains its READY restore point through mode cleanup");
    enter(mode);
    motor::moving = mode == State::kFollowing;
    check(cmdChangeState("ready").isEmpty() && state == State::kReady && !motor::isMoving(),
          "READY directly leaves either override with a valid loaded path");
  }
  resetKeys(State::kInsertWait);
  moonraker::value.klippy_ready = true;
  io::value.in2 = false;
  check(cmdChangeState("preload").isEmpty() && state == State::kInserting && motor::isMoving(),
        "PUSH IN retries the normal gear-grab path with filament at the inlet");
  resetKeys(State::kInsertWait);
  moonraker::value.klippy_ready = true;
  check(cmdChangeState("preload").isEmpty() && state == State::kPreload && motor::isMoving(),
        "PUSH IN with filament already at IN2 starts preload rather than a full load");
  resetKeys(State::kInsertWait);
  moonraker::value.klippy_ready = true;
  io::value.in1 = io::value.in2 = false;
  check(!cmdChangeState("preload").isEmpty() && !motor::isMoving(),
        "preload retry needs filament at the inlet or gear");
}

void refillLogCases() {
  buf_cycles = 1;
  buf_cycle_mm = 9;
  buf_cycle_comb_edges = 7;
  buf_window_ms = 100;
  buf_last_cycle_ms = 400;
  flushBufferSummary(70000);
  check(last_log == "buffer: 1 refill, 9 mm in 0.3 s, comb 7 edges" &&
            buf_cycles == 0 && buf_cycle_mm == 0 && buf_cycle_comb_edges == 0,
        "one refill uses singular and clears the burst counters");
  buf_cycles = 2;
  buf_cycle_mm = 18;
  buf_cycle_comb_edges = 11;
  flushBufferSummary(70000);
  check(last_log == "buffer: 2 refills, 18 mm in 0.3 s, comb 11 edges",
        "multiple refills use plural and report the burst edge total");
}

void runoutHoldCases() {
  using Print = moonraker::PrintState;
  moonraker::value.fresh = true;
  moonraker::value.print_state = Print::kPrinting;
  moonraker::value.filament_used = 80;
  state = State::kFeeding;
  motor::moving = true;
  const auto before = runout_event;
  tail_passed = true;
  enterRunout("filament cleared IN1", true);
  check(state == State::kTailOut && !motor::moving && runout_event == before + 1 &&
        runout_waiting_for_gear && !runout_used_known, "IN1 enters RUNOUT before measuring gear clearance");
  moonraker::value.filament_used = 95;
  recordRunoutGearClear();
  check(runout_used_known && !runout_waiting_for_gear && runout_used == 95,
        "IN2 records printer extrusion separately");
  state = State::kFeeding;
  motor::moving = true;
  applyRefillHold();
  check(state == State::kReady && !motor::moving, "simulation hold stops a buffer refill");
  state = State::kUnloading;
  motor::moving = true;
  applyRefillHold();
  check(motor::moving, "simulation hold permits a commanded unload");
}

int main() {
  settingsCases(); cleanupCases(); menuCases(); freeCases(); keyCases(); alarmRecoveryCases(); followCommandCases(); unloadCases();
  relaxCases(); holdMessageCases(); hubCases(); hubMotionCases(); macroSelectionCases(); remoteHubCases();
  directHubCases(); hotspotSettingsCases(); restartCases(); usbCases();
  stateControlCases(); refillLogCases(); runoutHoldCases();
  std::cout << "PASS: " << checks
            << " regression checks (settings/API, cleanup, menu, FREE, manual keys, unload limit, "
               "cold relax, hold messages, local and remote filament hub, macro selection, USB lease)\n";
}
