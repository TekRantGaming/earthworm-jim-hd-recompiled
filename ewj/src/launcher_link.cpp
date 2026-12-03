// Back to the launcher: holding Back and Start together on a controller for a
// second (or, on Windows, Esc for a second and a half) closes the game, and the
// launcher comes back when it exits. Only when the launcher started the game
// (--ewj_from_launcher=true). Called from the XInputGetState hook (hooks_input.cpp),
// which the game polls many times a second.

#include "launcher_link.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <atomic>
#include <chrono>

#include <rex/app/app.h>
#include <rex/logging/logger.h>

#include "settings.h"

namespace ewj {
namespace {

using Clock = std::chrono::steady_clock;

#if defined(_WIN32)
bool EscHeld() {
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  return pid == GetCurrentProcessId() && (GetAsyncKeyState(VK_ESCAPE) & 0x8000);
}
#else
bool EscHeld() { return false; }  // a controller hold on Linux and the Steam Deck
#endif

// How long a condition has held, or zero when it is not held.
struct Held {
  bool down = false;
  Clock::time_point since;
  double Seconds(bool now_down) {
    const Clock::time_point now = Clock::now();
    if (now_down && !down) since = now;
    down = now_down;
    return down ? std::chrono::duration<double>(now - since).count() : 0.0;
  }
};

}  // namespace

void ReturnToLauncherTick(uint32_t user, bool connected, uint16_t buttons) {
  if (!Settings().from_launcher.Get()) return;
  static std::atomic<bool> closing{false};
  static Held pad[4], key;
  if (closing) return;
  bool go = false;
  if (user < 4) {
    constexpr uint16_t kStartBack = 0x0010 | 0x0020;  // XINPUT_GAMEPAD_START | XINPUT_GAMEPAD_BACK
    go = pad[user].Seconds(connected && (buttons & kStartBack) == kStartBack) >= 1.0;
  }
  if (user == 0) go = go || key.Seconds(EscHeld()) >= 1.5;
  if (!go || closing.exchange(true)) return;
  REXLOG_INFO("EWJ: back to the launcher");
  rex::app::RequestShutdown(0);
}

}  // namespace ewj
