#include "settings.h"

#include <string>
#include <utility>

#include <rex/logging/logger.h>
#include <rex/utility.h>

namespace ewj {

EwjSettings& Settings() {
  static EwjSettings settings;
  return settings;
}

void RegisterAliases(rex::SettingsRegistry& registry) {
  // The port's own keys, as the launcher writes them (setting_prefix "ewj_").
  for (const auto* s : Settings().GetOwnedSettings()) {
    std::string name = s->GetName();  // "ewj.frame_rate"
    const auto dot = name.find('.');
    const std::string member = dot == std::string::npos ? name : name.substr(dot + 1);
    registry.AddAlias("ewj_" + member, "ewj." + member);
  }
  // SDK settings the launcher writes under their pre v0.11 names that v0.12 no
  // longer knows (the rest, such as fullscreen and keybind_a, it still does).
  static const std::pair<const char*, const char*> kOld[] = {
      {"resolution_scale", "ewj.resolution_scale"},
      {"swap_post_effect", "gpu.xenos.swap_post_effect"},
      {"anisotropic_override", "gpu.anisotropic_override"},
      {"present_letterbox", "gpu.xenos.present_letterbox"},
      {"vsync", "gpu.vsync"},
      {"d3d12_allow_variable_refresh_rate_and_tearing", "gpu.d3d12.allow_tearing"},
      {"vulkan_allow_present_mode_immediate", "gpu.vulkan.allow_present_mode_immediate"},
      {"vulkan_allow_present_mode_mailbox", "gpu.vulkan.allow_present_mode_mailbox"},
      {"vulkan_allow_present_mode_fifo_relaxed", "gpu.vulkan.allow_present_mode_fifo_relaxed"},
      {"native_2x_msaa", "gpu.xenos.native_2x_msaa"},
      {"license_mask", "kernel.license_mask"},
      {"user_language", "kernel.user_language"},
      {"gpu_allow_invalid_fetch_constants", "gpu.xenos.allow_invalid_fetch_constants"},
      {"async_shader_compilation", "gpu.xenos.async_shader_compilation"},
      {"present_effect", ""},  // removed in v0.12 (bilinear is the only scaler)
  };
  for (const auto& [old_name, new_name] : kOld) registry.AddAlias(old_name, new_name);
}

rex::Result<void> ApplyPortDefaults(rex::SettingsRegistry& registry) {
  using rex::SettingLayer;
  static const std::pair<const char*, const char*> kDefaults[] = {
      // XBLA games shipped as trials unlocked by buying them: the full game.
      {"kernel.license_mask", "1"},
      // The window's title: the game, Recompiled, the version.
      {"ui.title", "Earthworm Jim HD Recompiled " EWJ_VERSION},
      // Windowed, so a first start or a test run never covers the screen.
      {"ui.fullscreen", "false"},
      // Prepared shaders are kept beside the game (portable), under cache/.
      {"app.cache_root", "{app.root}/cache"},
      // Wait for a shader the first time it is seen rather than skipping the
      // draw: nothing goes missing (v0.9 port notes: objects vanished or turned
      // into silhouettes), and the cache makes it a one time pause.
      {"gpu.xenos.async_shader_compilation", "false"},
      // The game binds real textures (valid address, format and size) whose fetch
      // constant type field is 0, "invalid". The console samples them anyway; the
      // runtime otherwise unbinds them (11,540 warnings in a 9 minute play test).
      {"gpu.xenos.allow_invalid_fetch_constants", "true"},
      // The game paces itself by real elapsed time; submitting at every primary
      // buffer end stalled it to about 27 ms a frame (v0.9 port notes).
      {"gpu.d3d12.submit_on_primary_buffer_end", "false"},
      {"gpu.vulkan.submit_on_primary_buffer_end", "false"},
      // The game is 720p: report that whatever the window size, so letterboxing
      // keeps its shape (the v0.9.x fix, now the SDK's own default kept explicit).
      {"ui.video_mode_width", "1280"},
      {"ui.video_mode_height", "720"},
      // Guest vsync only paces the emulated console (60 Hz vblank and coarse
      // sleeps in GPU waits); the frame rate cap (hooks_frame.cpp) paces the game.
      {"gpu.vsync", "false"},
  };
  for (const auto& [name, value] : kDefaults) {
    if (auto r = registry.SetText(SettingLayer::kTitle, name, value); !r) {
      REXLOG_WARN("EWJ: could not set the default {} = {}", name, value);
    }
  }
  return {};
}

void ApplyDerived(rex::SettingsRegistry& registry) {
  // One draw scale for both axes, as the launcher's Resolution row writes it.
  static rex::ScopeGuard watch = Settings().resolution_scale.Bind([&registry](const i32& scale) {
    if (scale <= 0) return;
    const std::string text = std::to_string(scale);
    (void)registry.SetText(rex::SettingLayer::kFile, "gpu.resolution_scale_x", text);
    (void)registry.SetText(rex::SettingLayer::kFile, "gpu.resolution_scale_y", text);
  });
}

}  // namespace ewj
