#pragma once

#include <cstdint>

namespace ewj {

// `user` is the controller slot polled; `buttons` its physical buttons (before
// remapping), valid when `connected`.
void ReturnToLauncherTick(uint32_t user, bool connected, uint16_t buttons);

}  // namespace ewj
