// Earthworm Jim HD for PC: the Xbox Live Arcade game, recompiled with the
// ReXGlue SDK v0.12.0.
//
// TRG Launcher 3.0 (../launcher) installs the player's game, prepares the
// shaders and starts this program with
//   --ewj_from_launcher=true --app.root=<games/earthworm_jim_hd> --game_data_root=<.../game>
// It also runs on its own: the settings file, saves, logs and shader cache stay
// in one folder either way (paths.cpp).

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <rex/app/title_app.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/logger.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

#include "achievement_chime.h"
#include "achievements_export.h"
#include "dev_window.h"
#include "generated/default/earthworm_jim_hd_init.h"
#include "hotkeys.h"
#include "imports.h"
#include "paths.h"
#include "online.h"
#include "prompts.h"
#include "players.h"
#include "settings.h"
#include "shader_prepare.h"

namespace {

// Exit codes the launchers explain to the player (recomplauncher.json exit_codes).
constexpr rex::i32 kExitNoGameFiles = 4;
constexpr rex::i32 kExitWrongVersion = 6;

std::filesystem::path SettingPath(rex::SettingsRegistry& registry, std::string_view name) {
  auto s = registry.Find(name);
  return s && *s ? std::filesystem::path((*s)->GetText()) : std::filesystem::path();
}

// The port (its hooks and the addresses in overrides.toml) is made for one exact default.xex: the Xbox Live Arcade
// release, version 1.0.0.11.
constexpr uint64_t kXexSize = 26726400;
constexpr uint32_t kXexCrc32 = 0xD6366187;

uint32_t Crc32(const std::filesystem::path& file) {
  static const auto table = [] {
    std::vector<uint32_t> t(256);
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[i] = c;
    }
    return t;
  }();
  std::ifstream f(file, std::ios::binary);
  uint32_t crc = 0xFFFFFFFFu;
  char buf[1 << 16];
  while (f.read(buf, sizeof buf) || f.gcount() > 0) {
    for (std::streamsize i = 0; i < f.gcount(); ++i) crc = table[(crc ^ uint8_t(buf[i])) & 0xFF] ^ (crc >> 8);
  }
  return crc ^ 0xFFFFFFFFu;
}

}  // namespace

class EarthwormJimHdApp : public rex::app::TitleApp {
 public:
  // The generated image with the imports the port answers itself (imports.h).
  EarthwormJimHdApp() : TitleApp("earthworm_jim_hd", ewj::ImageWithOverrides(kPPCImageConfig)) {}

 protected:
  rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    ewj::HideWindowsFromStart();
    ewj::KeepWindowsOffscreenForTests();
    if (auto r = settings.Register(ewj::Settings()); !r) return r;
    ewj::RegisterAliases(settings);
    ewj::ApplyPortableRoot(settings);
    if (auto r = ewj::ApplyPortDefaults(settings); !r) return r;
    ewj::ApplyDerived(settings);
    registry_ = &settings;
    return TitleApp::OnConfigure(settings);
  }

  // The SDK asks for the requirements once the command line and the settings file are read, just before the graphics
  // module loads: the first moment Steam can start with the player's Online setting and still hook its overlay into
  // the renderer. (It is asked once earlier, before OnConfigure, when nothing is settled.)
  rex::AppSysRequirements GetRequirements() const override {
    if (registry_) ewj::PrepareOnline();
    return TitleApp::GetRequirements();
  }

  rex::Result<void> OnInit() override {
    if (auto r = TitleApp::OnInit(); !r) return r;
    REXLOG_INFO("EWJ: Earthworm Jim HD {} (ReXGlue {})", EWJ_VERSION, "0.12.0");
    const std::filesystem::path game = SettingPath(*registry_, "title.game_root");
    std::error_code ec;
    const std::filesystem::path xex = game / "default.xex";
    if (game.empty() || !std::filesystem::exists(xex, ec)) {
#if defined(__ANDROID__)
      Refuse(kExitNoGameFiles, "Game files needed",
             "Earthworm Jim HD needs your own copy of the game. Set it up with the launcher on a PC, then copy the "
             "contents of its games/earthworm_jim_hd/game folder to "
             "Android/data/com.tekrantgaming.earthwormjimhd/files/game on this device (over USB).");
#else
      Refuse(kExitNoGameFiles, "Game files needed",
             "Earthworm Jim HD needs your own copy of the game. Start it from its launcher and install your Xbox "
             "Live Arcade package there.");
#endif
      return {};
    }
    const uint64_t size = std::filesystem::file_size(xex, ec);
    if (size != kXexSize || Crc32(xex) != kXexCrc32) {
      Refuse(kExitWrongVersion, "A different version of the game",
             "This port is made for the Xbox Live Arcade release of Earthworm Jim HD, version 1.0.0.11. The "
             "installed game is another version.");
      return {};
    }
    if (!GetUI().IsHeadless()) {
      ewj::StyleAchievementPopUp(GetUI());
      ewj::AddHotkeys(GetUI(), *registry_);
    }
    ewj::PrepareShaderCache();
    if (ewj::PreparingShaders()) {
      (void)registry_->SetText("apu.mute", "true");  // the shader screen is silent
      ewj::BeginShaderPreparation();
    }
    return {};
  }

  rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    // Test aid: EWJ_DUMP_IMAGE=<file> writes the loaded image (0x82000000 onwards) for analysis
    // (tools/find_missing_funcs.py). Test builds only.
#if EWJ_DEV_AIDS
    if (const char* dump = std::getenv("EWJ_DUMP_IMAGE"); dump && *dump) {
      const rex::u8* image = title.GetMembase().GetBase() + kPPCImageConfig.image_base;
      std::ofstream(dump, std::ios::binary).write(reinterpret_cast<const char*>(image), kPPCImageConfig.image_size);
      REXLOG_INFO("EWJ: image written to {}", dump);
    }
#endif
    // Never released: the achievement manager goes with the title (TitleApp's final OnStop, before any hook of
    // ours) and drops its callbacks then, so unregistering afterwards would reach a manager that is gone.
    if (!achievements_) achievements_ = new rex::ScopeGuard(ewj::ListenForAchievements(title.GetAchievementManager()));
    ewj::ExportAchievements(title, SettingPath(*registry_, "title.game_root"));  // for the launcher's list
    ewj::StartLocalPlayers(title);
    ewj::StartOnline(title);
    ewj::StartButtonPrompts(title, *registry_, SettingPath(*registry_, "title.game_root"));
    return TitleApp::OnTitleLaunch(title);
  }

  // The game's own Exit Game (and a return to the dashboard) closes the program, back to the launcher or the desktop.
  // The SDK would ask "Title exited: Restart / Exit" in a small window that only a mouse could answer on Linux
  // (issue #13). A failure (unreadable data, a system error) still gets the SDK's prompt.
  void OnTitleExit(rex::kernel::TitleExitReason reason) override {
    if (reason == rex::kernel::TitleExitReason::kNormalExit || reason == rex::kernel::TitleExitReason::kHardExit) {
      REXLOG_INFO("EWJ: the game exited; closing");
      rex::app::RequestShutdown(0);
      return;
    }
    TitleApp::OnTitleExit(reason);
  }

  // The title runs until it exits or shutdown is requested; then it unloads (TitleApp::OnStop), and nothing of ours
  // may touch its memory after that.
  void OnRun() override {
    TitleApp::OnRun();
    ewj::StopButtonPrompts();
    ewj::StopOnlinePump();
  }

  // After the renderer has closed its shader store: the manifest the launcher checks (shader_prepare.cpp).
  void OnRelease() override {
    TitleApp::OnRelease();
    ewj::StopOnline();
    ewj::FinishShaderCache();
  }

 private:
  void Refuse(rex::i32 code, std::string_view heading, std::string_view body) {
    REXLOG_WARN("EWJ: {}: {}", heading, body);
    if (!ewj::Settings().from_launcher.Get() && !ewj::PreparingShaders())
      GetUI().ShowMessage(rex::MessageType::kError, heading, body);
    rex::app::RequestShutdown(code);
  }

  rex::SettingsRegistry* registry_ = nullptr;
  rex::ScopeGuard* achievements_ = nullptr;
};

REX_TITLE_APP(EarthwormJimHdApp)
