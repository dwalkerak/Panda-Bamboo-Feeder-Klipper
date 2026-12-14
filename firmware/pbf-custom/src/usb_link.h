#pragma once

#include <stddef.h>

namespace usb_link {

constexpr size_t kMaxFrame = 2048;  // excluding CR/LF, including the prefix

void begin();
void update();
bool active();
bool readyForFrame();
void handleFrame(const char *json);

}  // namespace usb_link
