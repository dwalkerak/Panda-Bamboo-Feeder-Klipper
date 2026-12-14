#pragma once

#include <stdint.h>

namespace usb_link {

// Unsigned elapsed time keeps the lease valid across the millis() wrap.
struct Lease {
  static constexpr uint32_t kHeartbeatIntervalMs = 5000;
  static constexpr uint32_t kIdleTimeoutMs = 30000;
  static constexpr uint32_t kProbeMs = 5000;

  uint32_t token = 0;
  uint32_t last_request = 0;
  uint32_t challenge = 0;
  uint32_t last_probe = 0;

  bool authorizes(uint32_t presented, uint32_t now) const {
    return token && presented == token && !expired(now);
  }

  bool renew(uint32_t presented, uint32_t now) {
    if (!authorizes(presented, now)) return false;
    last_request = now;
    return true;
  }

  bool expired(uint32_t now) const {
    return token && now - last_request >= kIdleTimeoutMs;
  }

  bool canOpen(uint32_t presented, uint32_t now) const {
    return !token && challenge && presented == challenge && now - last_probe < kProbeMs;
  }

  void open(uint32_t new_token, uint32_t now) {
    token = new_token;
    last_request = now;
    challenge = 0;
  }
};

}  // namespace usb_link
