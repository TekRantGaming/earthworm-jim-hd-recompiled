// Android entry point (feasibility build). SDL's Java activity (SDLActivity) loads libmain.so and calls
// SDL_main on its own thread. This prepares what the SDK's Android paths need, then runs the game's usual entry
// (main.cpp's main, compiled as ewj_main for Android) with the folders an Android app may use:
//   <app files>/data   the SDK's root (settings, saves, logs, shader cache)
//   <app files>/game   the player's game files (put there with adb push for now)
// <app files> is the app's own folder on shared storage, /sdcard/Android/data/<package>/files.
#include <SDL3/SDL.h>
#include <SDL3/SDL_system.h>

#include <android/log.h>

#include <rex/memory/virtual_memory.h>
#include <rex/platform/thread.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

int ewj_main(int argc, char** argv);

extern "C" __attribute__((visibility("default"))) int SDL_main(int argc, char* argv[]) {
  rex::platform::AndroidInitialize();
  rex::memory::AndroidInitialize();
  // Landscape only, either way up. Without this SDL picks the orientation from the window size.
  SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");

  const char* external = SDL_GetAndroidExternalStoragePath();
  const std::filesystem::path files = external ? external : SDL_GetAndroidInternalStoragePath();
  std::error_code ec;
  std::filesystem::create_directories(files / "data", ec);
  std::filesystem::create_directories(files / "game", ec);
  __android_log_print(ANDROID_LOG_INFO, "EWJ", "app files: %s", files.c_str());

  std::vector<std::string> args;
  args.emplace_back(argc > 0 && argv[0] ? argv[0] : "earthworm_jim_hd");
  args.push_back("--app.root=" + (files / "data").string());
  args.push_back("--game_data_root=" + (files / "game").string());
  args.push_back("--fullscreen=true");
  // Phones often lack geometry shaders and wireframe fill; the SDK has fallbacks for both but requires them by
  // default (desktop parity).
  args.push_back("--vulkan.require_geometry_shader=false");
  args.push_back("--vulkan.require_fill_mode_non_solid=false");
  for (int i = 1; i < argc; ++i) args.emplace_back(argv[i]);
  // Android has no command line: an optional args.txt beside data/ and game/ adds options, one per line.
  if (std::ifstream extra(files / "args.txt"); extra) {
    for (std::string line; std::getline(extra, line);) {
      while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
      if (!line.empty()) args.push_back(line);
    }
  }
  std::vector<char*> raw;
  for (auto& a : args) raw.push_back(a.data());
  raw.push_back(nullptr);
  const int result = ewj_main(static_cast<int>(args.size()), raw.data());

  rex::memory::AndroidShutdown();
  rex::platform::AndroidShutdown();
  return result;
}
