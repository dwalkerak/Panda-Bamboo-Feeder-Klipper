// Decode the two filament switches on the hub's shared analog signal.
#pragma once

#include <stdint.h>

namespace hub {

enum class State { kUnavailable, kEmpty, kExternal, kMain, kBoth };
enum class Source { kNone, kLocal, kRemote, kDirect };

struct Reading {
  State state;
  Source source;
};

constexpr State fromSensors(bool main, bool ext) {
  return main ? (ext ? State::kBoth : State::kMain) : (ext ? State::kExternal : State::kEmpty);
}

struct TimedReading {
  static constexpr uint32_t kTimeoutMs = 2000;

  void refresh(State reading, uint32_t now) {
    last_ms_ = now;
    state_ = reading;
  }

  State state(uint32_t now) {
    if (now - last_ms_ >= kTimeoutMs) state_ = State::kUnavailable;
    return state_;
  }

 private:
  uint32_t last_ms_ = 0;
  State state_ = State::kUnavailable;
};

// Only a changed sample proves that the physical feeder is still publishing. Klipper can
// continue returning its last stored sample indefinitely after the feeder disconnects.
struct RemoteReading {
  void observe(uint32_t sample, State reading, uint32_t now) {
    if (!seen_) {
      seen_ = true;  // The first response might be cached, so use it only as a baseline.
    } else if (sample != sample_) {
      reading_.refresh(reading, now);
    }
    sample_ = sample;
  }

  State state(uint32_t now) { return reading_.state(now); }

 private:
  bool seen_ = false;
  uint32_t sample_ = 0;
  TimedReading reading_;
};

inline State decode(uint32_t mv) {
  // GPIO4 measured 1208 mV (both), 1498 mV (external) and 2177 mV (empty).
  // Main-only is provisionally estimated at ~1630 mV by interpolating the
  // connector's 1543 mV reading between the external-only and empty readings.
  // Only report the hub when GPIO4 is in the expected signal range.
  if (mv < 1100 || mv > 2300) return State::kUnavailable;
  if (mv < 1353) return State::kBoth;
  if (mv < 1564) return State::kExternal;
  if (mv < 1904) return State::kMain;
  return State::kEmpty;
}

constexpr bool externalPresent(State state) {
  return state == State::kExternal || state == State::kBoth;
}

constexpr bool mainPresent(State state) {
  return state == State::kMain || state == State::kBoth;
}

}  // namespace hub
