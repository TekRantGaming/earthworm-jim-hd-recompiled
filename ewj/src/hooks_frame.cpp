// Frame rate cap, frame counter and guest frame rate log.
//
// sub_82C211F8 is the title's D3D swap routine (it builds the swap packet and
// calls VdSwap), so it runs once per presented game frame.
//
// The game paces itself: main() (0x82BEEA48) reads a millisecond clock, skips
// the frame while less than the minimum frame time at 0x8384465C has passed (16
// ms, set at startup: about 62.5 FPS), then runs the game's update with the
// elapsed milliseconds (0x838D27C8). Game logic runs on that delta, so a smaller
// minimum lets it run above 60 at the right speed; LimitFrameRate does the exact
// pacing, and the log shows game time against wall time to prove it.
//
// ewj.frame_rate: 0 is no cap.

#include "hooks_frame.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <rex/logging/logger.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#include "settings.h"
#include "shader_prepare.h"

namespace ewj {
namespace {

using Clock = std::chrono::steady_clock;
constexpr uint32_t kMinFrameMsAddr = 0x8384465C;
constexpr uint32_t kFrameDeltaAddr = 0x838D27C8;

uint32_t Load32(const uint8_t* base, uint32_t a) {
  return uint32_t(base[a]) << 24 | uint32_t(base[a + 1]) << 16 | uint32_t(base[a + 2]) << 8 | base[a + 3];
}

std::mutex g_mutex;
Clock::time_point g_window_start = Clock::now();
uint64_t g_window_frames = 0;
double g_window_game_ms = 0;
std::atomic<float> g_fps{0.0f};

void LogGuestFrame(int32_t delta_ms) {
  std::lock_guard lock(g_mutex);
  ++g_window_frames;
  g_window_game_ms += std::max<int32_t>(0, delta_ms);
  const auto now = Clock::now();
  const double elapsed = std::chrono::duration<double>(now - g_window_start).count();
  if (elapsed < 1.0) return;
  g_fps = float(g_window_frames / elapsed);
  static int seconds = 0;
  if (++seconds % 5 == 0)  // every 5 s: frame rate, and game time against wall time (1.000 is the right speed)
    REXLOG_INFO("EWJ: guest {:.1f} FPS, game time x{:.3f} of wall time", g_window_frames / elapsed,
                g_window_game_ms / (elapsed * 1000.0));
  g_window_start = now;
  g_window_frames = 0;
  g_window_game_ms = 0;
}

// At or below 60 the game's own 16 ms; above it, the largest whole millisecond
// count that still allows the chosen rate (1 for no cap).
void ApplyGameFrameCap(uint8_t* base) {
  const int fps = PreparingShaders() ? 0 : Settings().frame_rate.Get();
  const uint32_t min_ms = fps > 0 && fps <= 60 ? 16 : fps > 0 ? uint32_t(std::max(1, 1000 / fps)) : 1;
  const uint32_t current = Load32(base, kMinFrameMsAddr);
  if (current == min_ms || current == 0) return;  // 0: main() has not set it up yet
  uint8_t* p = base + kMinFrameMsAddr;
  p[0] = uint8_t(min_ms >> 24);
  p[1] = uint8_t(min_ms >> 16);
  p[2] = uint8_t(min_ms >> 8);
  p[3] = uint8_t(min_ms);
}

// A high resolution waitable timer for the bulk of the wait, then a short spin.
void LimitFrameRate() {
  const int fps = Settings().frame_rate.Get();
  static Clock::time_point next{};
  if (fps <= 0 || PreparingShaders()) {
    next = {};
    return;
  }
  const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / fps));
  const auto now = Clock::now();
  if (next == Clock::time_point{} || now - next > period) {
    next = now + period;  // first frame, or fell behind: resync
    return;
  }
#if defined(_WIN32)
  static HANDLE timer =
      CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  const auto coarse = next - now - std::chrono::microseconds(500);
  if (timer && coarse > Clock::duration::zero()) {
    LARGE_INTEGER due;
    due.QuadPart = -std::chrono::duration_cast<std::chrono::nanoseconds>(coarse).count() / 100;
    SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
    WaitForSingleObject(timer, INFINITE);
  }
#else
  const auto coarse = next - now - std::chrono::microseconds(1000);
  if (coarse > Clock::duration::zero()) std::this_thread::sleep_for(coarse);
#endif
  while (Clock::now() < next) std::this_thread::yield();
  next += period;
}

}  // namespace

float GuestFps() { return g_fps.load(); }

}  // namespace ewj

REX_EXTERN(__imp__sub_82C211F8);
REX_HOOK_RAW(sub_82C211F8) {
  ewj::ApplyGameFrameCap(base);
  ewj::LimitFrameRate();
  ewj::LogGuestFrame(int32_t(ewj::Load32(base, ewj::kFrameDeltaAddr)));
  ewj::OnGuestFrame();  // shader_prepare.cpp
  __imp__sub_82C211F8(ctx, base);
}
