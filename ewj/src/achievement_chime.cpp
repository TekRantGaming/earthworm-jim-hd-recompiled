// Achievement unlocks, as in the other TRG ports: the SDK's own pop up, shaped like the Xbox 360's (a rounded
// pill), and the TRG chime with it (from trg-launcher's game_side/shared/achievement_toast.cpp, made in code, no
// sound file). The launcher's Achievements section sets ewj_achievement_sound and ewj_achievement_volume.
//
// SDK v0.12 draws the pop up itself and has no way yet to replace it or to hand a title a texture for the icon,
// so the TRG pop up of v1.x (drawn by the port) waits for that; the chime and the shape need neither.

#include "achievement_chime.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#else
#include <SDL3/SDL.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include <rex/logging/logger.h>
#include <rex/ui/style.h>
#include <rex/ui/ui_system.h>
#include <rex/xam/achievement_manager.h>

#include "settings.h"

namespace ewj {
namespace {

constexpr double kPi = 3.14159265358979323846;

// The chime: a soft low swell, then a rising pair of bell tones with a short echo (16 bit mono WAV in memory).
std::vector<uint8_t> MakeChimeWav(float volume) {
  constexpr int kRate = 44100;
  std::vector<float> mix(size_t(kRate * 1.6), 0.0f);
  auto bell = [&](double start, double freq, double gain, double decay) {
    const size_t s0 = size_t(start * kRate);
    for (size_t i = s0; i < mix.size(); ++i) {
      const double t = double(i - s0) / kRate;
      const double env = std::min(1.0, t / 0.006) * std::exp(-t / decay);
      const double v = std::sin(2 * kPi * freq * t) + 0.45 * std::sin(2 * kPi * freq * 2.0 * t) * std::exp(-t / 0.15) +
                       0.18 * std::sin(2 * kPi * freq * 3.01 * t) * std::exp(-t / 0.08);
      mix[i] += float(gain * env * v);
    }
  };
  bell(0.00, 392.00, 0.22, 0.30);
  bell(0.02, 783.99, 0.55, 0.40);
  bell(0.13, 1174.66, 0.60, 0.55);
  bell(0.13, 1567.98, 0.18, 0.30);
  const size_t delay = size_t(0.17 * kRate);
  for (size_t i = mix.size(); i-- > delay;) mix[i] += 0.28f * mix[i - delay];
  float peak = 1e-6f;
  for (float v : mix) peak = std::max(peak, std::abs(v));
  const float scale = 0.70f * std::clamp(volume, 0.0f, 1.0f) / peak;
  const uint32_t data_bytes = uint32_t(mix.size() * 2);
  std::vector<uint8_t> wav(44 + data_bytes);
  auto put32 = [&](size_t o, uint32_t v) { std::memcpy(&wav[o], &v, 4); };
  auto put16 = [&](size_t o, uint16_t v) { std::memcpy(&wav[o], &v, 2); };
  std::memcpy(&wav[0], "RIFF", 4);
  put32(4, 36 + data_bytes);
  std::memcpy(&wav[8], "WAVEfmt ", 8);
  put32(16, 16);
  put16(20, 1);
  put16(22, 1);
  put32(24, kRate);
  put32(28, kRate * 2);
  put16(32, 2);
  put16(34, 16);
  std::memcpy(&wav[36], "data", 4);
  put32(40, data_bytes);
  for (size_t i = 0; i < mix.size(); ++i)
    put16(44 + i * 2, uint16_t(int16_t(std::clamp(mix[i] * scale, -1.0f, 1.0f) * 32767.0f)));
  return wav;
}

std::mutex g_mutex;

void PlayChime() {
  if (!Settings().achievement_sound.Get()) return;
  std::lock_guard lock(g_mutex);
  // PlaySound reads the memory while it plays, so the buffer stays alive until the volume changes.
  static std::vector<uint8_t> wav;
  static int wav_volume = -1;
  const int volume = std::clamp(Settings().achievement_volume.Get(), 0, 100);
  if (volume == 0) return;
  if (volume != wav_volume) {
#if defined(_WIN32)
    PlaySoundW(nullptr, nullptr, 0);
#endif
    wav = MakeChimeWav(volume / 100.0f);
    wav_volume = volume;
  }
#if defined(_WIN32)
  PlaySoundW(reinterpret_cast<LPCWSTR>(wav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
#else
  // SDL's audio (the game's own sound is SDL's too), on a stream of its own: the samples after the WAV header.
  static SDL_AudioStream* stream = [] {
    if (!SDL_WasInit(SDL_INIT_AUDIO)) SDL_InitSubSystem(SDL_INIT_AUDIO);
    const SDL_AudioSpec spec{SDL_AUDIO_S16LE, 1, 44100};  // as MakeChimeWav writes it
    return SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
  }();
  if (!stream) return;
  SDL_ClearAudioStream(stream);
  SDL_PutAudioStreamData(stream, wav.data() + 44, int(wav.size() - 44));
  SDL_ResumeAudioStreamDevice(stream);
#endif
}

}  // namespace

void StyleAchievementPopUp(rex::ui::IUISystem& ui) {
  rex::ui::Style& style = ui.GetStyle();
  // The Xbox 360's achievement pop up: a wide pill.
  style.metrics.toast_width = 360;
  style.metrics.toast_height = 64;
  style.metrics.toast_rounding = 32;
  style.metrics.toast_stack_height = 80;
}

rex::ScopeGuard ListenForAchievements(rex::xam::IAchievementManager& achievements) {
  return achievements.RegisterNotificationCallback([](const rex::xam::AchievementEvent& event) {
    REXLOG_INFO("EWJ: achievement unlocked: {}", event.achievement.label);
    PlayChime();
  });
}

}  // namespace ewj
