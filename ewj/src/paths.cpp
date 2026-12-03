// Where the game keeps everything it writes: one folder, never the player's
// AppData, Documents or ~/.config (the port is portable).
//
// The SDK keeps its config file, logs, saves (app.user_root) and shader cache
// (app.cache_root, set in settings.cpp) under app.root, which defaults to the
// program's own folder. That is right on Windows, where the launcher puts the
// game in games/earthworm_jim_hd/ beside itself. Two cases need another folder:
//
//  - RecompLauncher passes RECOMPLAUNCHER_DATA ({install}/recompdata), the one
//    place it moves, backs up and keeps through updates. On Linux the program
//    is in {install}/usr/bin, which every update replaces.
//  - A Linux AppImage runs from a read only mount; the SDK would fall back to
//    ~/.config. The data goes in a folder beside the AppImage instead (or,
//    unpacked, in the folder AppRun names as APPDIR).
//
// TRG Launcher always passes --app.root, which wins over both (command line).

#include "paths.h"

#include <cstdlib>
#include <filesystem>
#include <string>

#include <rex/logging/logger.h>

namespace ewj {
namespace {

std::string Env(const char* name) {
  const char* v = std::getenv(name);
  return v && *v ? std::string(v) : std::string();
}

}  // namespace

std::filesystem::path PortableRoot() {
  namespace fs = std::filesystem;
  if (const std::string data = Env("RECOMPLAUNCHER_DATA"); !data.empty())
    return fs::path(data) / "games" / "earthworm_jim_hd";
#if !defined(_WIN32)
  if (const std::string appimage = Env("APPIMAGE"); !appimage.empty())
    return fs::path(appimage).parent_path() / "EarthwormJimHD" / "games" / "earthworm_jim_hd";
  // Unpacked (the tarball): AppRun sets APPDIR to the folder; the data goes in it, as the launcher's does.
  if (const std::string appdir = Env("APPDIR"); !appdir.empty())
    return fs::path(appdir) / "EarthwormJimHD" / "games" / "earthworm_jim_hd";
#endif
  return {};  // the SDK's default: the program's folder
}

void ApplyPortableRoot(rex::SettingsRegistry& registry) {
  const std::filesystem::path root = PortableRoot();
  if (root.empty()) return;
  std::error_code ec;
  std::filesystem::create_directories(root, ec);
  // Title layer: an --app.root from the launcher still wins.
  if (auto r = registry.SetText(rex::SettingLayer::kTitle, "app.root", root.generic_string()); !r)
    REXLOG_WARN("EWJ: could not use {} as the data folder", root.generic_string());
}

}  // namespace ewj
