// Keys that work while playing, as in v0.9:
//   F2              shows and hides the frame counter (ewj_show_fps)
//   F11, Alt+Enter  switch between fullscreen and windowed (fullscreen)
// Each is an SDK overlay (a key setting ui.bind.<name>) that never shows: its toggle changes the setting and keeps
// the choice in the game's settings file, so the launcher and the next start agree. The SDK applies ui.fullscreen
// to the window at once.

#include "hotkeys.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include <imgui.h>

#include <rex/input_keys.h>
#include <rex/logging/logger.h>
#include <rex/path_settings.h>
#include <rex/ui/ui_system.h>

#include "hooks_frame.h"
#include "settings.h"

namespace ewj {
namespace {

namespace fs = std::filesystem;

rex::SettingsRegistry* g_registry = nullptr;

// Writes "key = value" into the settings file (replacing the key's line, or adding one), as the launcher writes
// its flat keys.
void KeepInSettingsFile(const std::string& key, const std::string& value) {
  const fs::path file = REX_PATHS().config_file.Get();
  if (file.empty()) return;
  std::ifstream in(file, std::ios::binary);
  std::stringstream out;
  bool found = false;
  for (std::string line; std::getline(in, line);) {
    std::string name = line.substr(0, line.find('='));
    name.erase(name.find_last_not_of(" \t\r") + 1);
    name.erase(0, name.find_first_not_of(" \t"));
    if (!line.empty() && line[0] != '#' && line.find('=') != std::string::npos && name == key) {
      if (!found) out << key << " = " << value << "\n";
      found = true;
      continue;
    }
    out << line << "\n";
  }
  in.close();
  if (!found) out << key << " = " << value << "\n";
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  fs::path tmp = file;
  tmp += ".tmp";
  std::ofstream(tmp, std::ios::binary | std::ios::trunc) << out.str();
  fs::rename(tmp, file, ec);
}

void ToggleFullscreen() {
  if (!g_registry) return;
  auto setting = g_registry->Find("ui.fullscreen");
  const bool on = !(setting && *setting && (*setting)->GetText() == "true");
  (void)g_registry->SetText(rex::SettingLayer::kFile, "ui.fullscreen", on ? "true" : "false");
  KeepInSettingsFile("fullscreen", on ? "true" : "false");
  REXLOG_INFO("EWJ: {} (hotkey)", on ? "fullscreen" : "windowed");
}

void ToggleFrameCounter() {
  const bool on = !Settings().show_fps.Get();
  if (g_registry) (void)g_registry->SetText(rex::SettingLayer::kFile, "ewj.show_fps", on ? "true" : "false");
  KeepInSettingsFile("ewj_show_fps", on ? "true" : "false");
}

// An overlay that never shows: its key runs an action.
class KeyAction final : public rex::ui::DialogBase {
 public:
  explicit KeyAction(void (*action)()) : action_(action) {}
  bool Draw(ImGuiIO&) override { return false; }
  bool NeedsContinuousPaint() const override { return false; }
  bool OnToggle() override {
    action_();
    return true;  // handled, stays hidden
  }

 private:
  void (*action_)();
};

// The frame counter in the top right corner, while ewj_show_fps is on.
class FrameCounter final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& io) override {
    if (!Settings().show_fps.Get()) return true;
    char text[32];
    std::snprintf(text, sizeof text, "%.0f FPS", GuestFps());
    const float scale = std::max(1.0f, io.DisplaySize.y / 1080.0f);
    ImFont* font = ImGui::GetFont();
    const float size = 18.0f * scale;
    const ImVec2 ts = font->CalcTextSizeA(size, 1e9f, 0, text);
    const ImVec2 pad(10 * scale, 5 * scale);
    const ImVec2 p1(io.DisplaySize.x - 14 * scale, 14 * scale + ts.y + pad.y * 2);
    const ImVec2 p0(p1.x - ts.x - pad.x * 2, 14 * scale);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(p0, p1, IM_COL32(7, 10, 22, 190), 8 * scale);
    const float fps = GuestFps();
    const ImU32 color = fps >= 55 ? IM_COL32(139, 213, 80, 255)
                        : fps >= 28 ? IM_COL32(240, 200, 90, 255)
                                    : IM_COL32(240, 110, 90, 255);
    dl->AddText(font, size, ImVec2(p0.x + pad.x, p0.y + pad.y), color, text);
    return true;
  }
};

}  // namespace

void AddHotkeys(rex::ui::IUISystem& ui, rex::SettingsRegistry& registry) {
  g_registry = &registry;
  using rex::KeyChord;
  using rex::KeyModifiers;
  using rex::VirtualKey;
  static const std::array<rex::ui::OverlayConfig, 3> kKeys = {{
      {"ewj_frame_counter", KeyChord{VirtualKey::kF2, KeyModifiers::kNone},
       [](rex::ui::IUISystem&) -> std::unique_ptr<rex::ui::IDialog> {
         return std::make_unique<KeyAction>(&ToggleFrameCounter);
       }},
      {"ewj_fullscreen", KeyChord{VirtualKey::kF11, KeyModifiers::kNone},
       [](rex::ui::IUISystem&) -> std::unique_ptr<rex::ui::IDialog> {
         return std::make_unique<KeyAction>(&ToggleFullscreen);
       }},
      {"ewj_fullscreen_alt", KeyChord{VirtualKey::kReturn, KeyModifiers::kAlt},
       [](rex::ui::IUISystem&) -> std::unique_ptr<rex::ui::IDialog> {
         return std::make_unique<KeyAction>(&ToggleFullscreen);
       }},
  }};
  if (auto r = ui.AddOverlays(kKeys); !r) REXLOG_WARN("EWJ: the F2 and F11 keys are not available");
  ui.AddDialog(std::make_unique<FrameCounter>());
}

}  // namespace ewj
