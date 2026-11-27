// Direct hub polling. Network I/O stays on the peer task, independent of Moonraker.
#pragma once

#include <Arduino.h>

#include "hub.h"

namespace peer_hub {

void begin();
hub::State state(const String &address);

}  // namespace peer_hub
