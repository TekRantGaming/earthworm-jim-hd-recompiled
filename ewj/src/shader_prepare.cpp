// Shaders: built on the player's own PC, checked at every start, built again when damaged.
//
// ReXGlue keeps every shader and pipeline the game has used in app.cache_root (shaders/shareable/584109E2.xsh and
// 584109E2.<path>.<api>.xpso) and compiles all of them for the graphics card when the game starts. Nothing of the
// game's ships with the port, so the store is made here:
//
//  1. A new version deletes the cache once, before the renderer opens it: the cache's own version file differs
//     (or is missing) and the folder goes.
//  2. The launcher's shader screen starts the game with --ewj_prepare_shaders=true --ewj_shader_progress=<file>
//     (and a throwaway save folder, a small window: launcher/src/project.cpp). The game deletes the old store,
//     starts muted and plays a fixed walk through its menus, the opening comic and the first level (WarmupScript,
//     about 104 seconds): every shader and pipeline the game uses is made then, on this PC, for this graphics card.
//  3. After the renderer has closed the store (FinishShaderCache), the game writes shaders/shader-manifest.txt:
//       <file> <length> <FNV-1a 64 of that many first bytes, hex>
//     The store only grows (records are added at the end), so a longer file still matches. The launcher counts
//     the shaders as ready only while the manifest matches (GameInfo::verifies_shaders) and builds them again
//     before Play otherwise; this start does the same check first and deletes a store that does not match, so a
//     damaged store is never read (and no manifest is written after that run, so the launcher builds them all
//     before the next Play). Every other clean exit writes the manifest again, covering what play added.
//
// The progress file the launcher reads (rewritten whole through a temporary file):
//   state = running | done | failed
//   stage = <what is happening now>
//   done = <n>
//   total = <n>
//   message = <why it failed, in words for the player>
//   step = <label>;<done>;<total>      one per step, in order

#include "shader_prepare.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#endif
#include <iterator>

#include <rex/app/app.h>
#include <rex/logging/logger.h>
#include <rex/path_settings.h>

#include "settings.h"

namespace ewj {
namespace fs = std::filesystem;

namespace {

// The warm-up (2026-12-03): the logos, New Game, Normal, the opening comic page by page, then the first level with
// infinite health and lives (cheats.cpp), running, jumping, shooting and whipping. Measured: 12 shaders and 11
// pipelines, all built by 60 s; two more minutes of the first level added none. Times count from the game's first
// controller read. Anything it misses is made the first time it is drawn, once.
constexpr const char* kWarmup =
    "6:start;10:a;14:a;18:a;24:a;26:a;28:a;30:a;32:a;34:a;36:a;38:a;40:a;42:a;44:a;46:a;48:a;50:a;52:a;54:a;56:a;"
    "58:a;60:a;62:dpad_right;62.4:x;62.7:a;63:dpad_right;63.4:x;63.2:b;64:dpad_right;64.4:x;64.7:a;65:dpad_right;"
    "65.4:x;66:dpad_right;66.4:x;66.7:a;67:dpad_right;67.4:x;68:dpad_right;68.4:x;68.7:a;69:dpad_right;69.4:x;"
    "70:dpad_right;70.4:x;70.7:a;70.2:b;71:dpad_right;71.4:x;72:dpad_right;72.4:x;72.7:a;73:dpad_right;73.4:x;"
    "74:dpad_right;74.4:x;74.7:a;75:dpad_right;75.4:x;76:dpad_right;76.4:x;76.7:a;77:dpad_right;77.4:x;77.2:b;"
    "78:dpad_right;78.4:x;78.7:a;79:dpad_right;79.4:x;80:dpad_right;80.4:x;80.7:a;81:dpad_right;81.4:x;"
    "82:dpad_right;82.4:x;82.7:a;83:dpad_right;83.4:x;84:dpad_right;84.4:x;84.7:a;84.2:b;85:dpad_right;85.4:x;"
    "86:dpad_right;86.4:x;86.7:a;87:dpad_right;87.4:x;88:dpad_right;88.4:x;88.7:a;89:dpad_right;89.4:x;"
    "90:dpad_right;90.4:x;90.7:a;91:dpad_right;91.4:x;91.2:b;92:dpad_right;92.4:x;92.7:a;93:dpad_right;93.4:x;"
    "94:dpad_right;94.4:x;94.7:a;95:dpad_right;95.4:x;96:dpad_right;96.4:x;96.7:a;97:dpad_right;97.4:x;"
    "98:dpad_right;98.4:x;98.7:a;98.2:b;99:dpad_right;99.4:x;100:dpad_right;100.4:x;100.7:a";
constexpr int kWarmupSeconds = 104;  // the last press, and time for what it opens to draw
constexpr int kIdleSeconds = 15;    // without the throwaway save folder: the title screen only (no presses)

class ProgressFile {
 public:
  void Step(std::string label, uint64_t total = 1) {
    std::lock_guard lock(mutex_);
    for (StepState& s : steps_) s.done = s.total;
    steps_.push_back({std::move(label), 0, total});
    WriteLocked("running");
  }
  void Advance(uint64_t done) {
    std::lock_guard lock(mutex_);
    if (steps_.empty() || steps_.back().done == done) return;
    steps_.back().done = std::min(done, steps_.back().total);
    WriteLocked("running");
  }
  void Done() {
    std::lock_guard lock(mutex_);
    for (StepState& s : steps_) s.done = s.total;
    WriteLocked("done");
  }
  void Failed(std::string message) {
    std::lock_guard lock(mutex_);
    message_ = std::move(message);
    WriteLocked("failed");
  }

 private:
  struct StepState {
    std::string label;
    uint64_t done, total;
  };

  void WriteLocked(const char* state) {
    const std::string& name = Settings().shader_progress.Get();
    const fs::path file = fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(name.data()), name.size()));
    fs::path tmp = file;
    tmp += ".tmp";
    {
      std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
      const StepState* cur = steps_.empty() ? nullptr : &steps_.back();
      f << "state = " << state << "\n";
      // Once done, no count: the steps count seconds, not shaders, and the launcher shows a count it is given as
      // "<n> ready" on Home (0 shows "Ready").
      const bool done = std::string_view(state) == "done";
      if (cur)
        f << "stage = " << cur->label << "\ndone = " << (done ? 0 : cur->done) << "\ntotal = " << (done ? 0 : cur->total)
          << "\n";
      if (!message_.empty()) f << "message = " << message_ << "\n";
      for (const StepState& s : steps_) f << "step = " << s.label << ";" << s.done << ";" << s.total << "\n";
    }
    std::error_code ec;
    fs::rename(tmp, file, ec);  // replaces the old file in one step
  }

  std::mutex mutex_;
  std::vector<StepState> steps_;
  std::string message_;
};

ProgressFile& Progress() {
  static ProgressFile p;
  return p;
}

fs::path CacheRoot() { return REX_PATHS().cache_root.Get(); }
fs::path ShaderFolder() {
  const fs::path cache = CacheRoot();
  return cache.empty() ? fs::path() : cache / "shaders";
}
fs::path StoreFolder() { return ShaderFolder() / "shareable"; }
fs::path ManifestPath() { return ShaderFolder() / "shader-manifest.txt"; }
// The save folder the launcher gives the warm-up, so it never touches the player's saves (launcher/src/project.cpp).
fs::path WarmupUserFolder() { return CacheRoot() / "shader-warmup"; }

// The warm-up draws in a window nobody sees: the launcher's shader screen shows the progress. Hidden as soon as the
// window exists, and again whenever anything shows it (the renderer keeps drawing into a hidden window).
bool SDLCALL HideShownWindow(void*, SDL_Event* event) {
  if (event->type == SDL_EVENT_WINDOW_SHOWN)
    if (SDL_Window* window = SDL_GetWindowFromID(event->window.windowID)) SDL_HideWindow(window);
  return true;
}

// Any window still showing once the game runs (the watch catches every later one).
void HideWarmupWindow() {
  int count = 0;
  if (SDL_Window** windows = SDL_GetWindows(&count)) {
    for (int i = 0; i < count; ++i) SDL_HideWindow(windows[i]);
    SDL_free(windows);
  }
  REXLOG_INFO("EWJ: warm-up window hidden ({} window(s))", count);
}

bool SamePath(const fs::path& a, const fs::path& b) {
  std::error_code ec;
  if (fs::exists(a, ec) && fs::exists(b, ec)) return fs::equivalent(a, b, ec);
  return a.lexically_normal() == b.lexically_normal();
}

// FNV-1a 64 of the first `length` bytes; false when the file is shorter. The launcher's shaders.cpp matches it.
bool HashPrefix(const fs::path& file, uint64_t length, uint64_t* out) {
  std::ifstream f(file, std::ios::binary);
  if (!f) return false;
  uint64_t h = 0xcbf29ce484222325ull, left = length;
  char buf[65536];
  while (left > 0) {
    const std::streamsize want = std::streamsize(std::min<uint64_t>(left, sizeof buf));
    f.read(buf, want);
    if (f.gcount() != want) return false;
    for (std::streamsize i = 0; i < want; ++i) {
      h ^= uint8_t(buf[i]);
      h *= 0x100000001b3ull;
    }
    left -= uint64_t(want);
  }
  *out = h;
  return true;
}

// True when every line of the manifest still matches; `why` says what did not.
bool ManifestMatches(std::string* why) {
  std::ifstream m(ManifestPath());
  if (!m) {
    *why = "no manifest";
    return false;
  }
  std::string line;
  int files = 0;
  while (std::getline(m, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream in(line);
    std::string name, hash_text;
    uint64_t length = 0, hash = 0;
    if (!(in >> name >> length >> hash_text) || name.find("..") != std::string::npos) {
      *why = "an unreadable manifest line";
      return false;
    }
    if (!HashPrefix(ShaderFolder() / fs::u8path(name), length, &hash) ||
        std::strtoull(hash_text.c_str(), nullptr, 16) != hash) {
      *why = name + " is damaged or missing";
      return false;
    }
    ++files;
  }
  if (files == 0) *why = "an empty manifest";
  return files > 0;
}

void WriteManifest() {
  std::error_code ec;
  std::ostringstream text;
  text << "# Earthworm Jim HD " << EWJ_VERSION << ": shader store check (file, length, FNV-1a 64 of that many bytes)\n";
  int files = 0;
  for (const auto& e : fs::directory_iterator(StoreFolder(), ec)) {
    if (!e.is_regular_file(ec)) continue;
    const uint64_t size = e.file_size(ec);
    uint64_t hash = 0;
    if (ec || size == 0 || !HashPrefix(e.path(), size, &hash)) continue;
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(hash));
    text << "shareable/" << e.path().filename().string() << " " << size << " " << hex << "\n";
    ++files;
  }
  if (files == 0) {  // nothing to vouch for: the launcher then builds the shaders before the next Play
    fs::remove(ManifestPath(), ec);
    return;
  }
  fs::path tmp = ManifestPath();
  tmp += ".tmp";
  std::ofstream(tmp, std::ios::binary | std::ios::trunc) << text.str();
  fs::rename(tmp, ManifestPath(), ec);
  REXLOG_INFO("EWJ: shader manifest written ({} files)", files);
}

void DeleteStore() {
  std::error_code ec;
  fs::remove_all(StoreFolder(), ec);
  fs::remove(ManifestPath(), ec);
  fs::create_directories(StoreFolder(), ec);
}

std::atomic<bool> g_preparing{false};
std::atomic<bool> g_store_reset{false};  // a damaged store was deleted at this start
std::atomic<bool> g_failed{false};
std::atomic<bool> g_with_presses{false};
std::atomic<int64_t> g_first_frame_ms{-1};

int64_t NowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

}  // namespace

bool PreparingShaders() {
  return Settings().prepare_shaders.Get() && !Settings().shader_progress.Get().empty();
}

const char* WarmupScript() { return PreparingShaders() && g_with_presses ? kWarmup : nullptr; }

void PrepareShaderCache() {
  const fs::path folder = ShaderFolder();
  if (folder.empty()) return;
  std::error_code ec;
  const fs::path marker = folder / "ewj-version.txt";

  // 1. A cache from another version (or with no marker) is deleted once.
  std::string have;
  if (std::ifstream in(marker); in) std::getline(in, have);
  if (have != EWJ_VERSION) {
    uintmax_t removed = 0;
    if (fs::exists(folder, ec)) removed = fs::remove_all(folder, ec);
    if (removed) REXLOG_INFO("EWJ: the shader cache from {} deleted ({} files) for version {}",
                             have.empty() ? "an unknown version" : have, removed, EWJ_VERSION);
    fs::create_directories(StoreFolder(), ec);
    std::ofstream(marker) << EWJ_VERSION << "\n";
  }

  // 2. Building them: from nothing, so nothing damaged is kept.
  if (PreparingShaders()) {
    DeleteStore();
    return;
  }

  // 3. Playing: a store that no longer matches its manifest is deleted before the renderer reads it. The game then
  //    builds what it draws as it goes (and the launcher prepares them all again before the next Play).
  bool any = false;
  for (const auto& e : fs::directory_iterator(StoreFolder(), ec)) any |= e.is_regular_file(ec);
  if (!any) return;
  std::string why;
  if (fs::exists(ManifestPath(), ec) && !ManifestMatches(&why)) {
    REXLOG_WARN("EWJ: the shader store does not match its manifest ({}): deleted, it is built again", why);
    DeleteStore();
    g_store_reset = true;
  }
}

void BeginShaderPreparation() {
  if (!PreparingShaders()) return;
  g_preparing = true;
  // The presses only with the throwaway save folder: the warm-up starts a game, which must never reach the
  // player's own saves.
  g_with_presses = SamePath(REX_PATHS().user_root.Get(), WarmupUserFolder());
  const int seconds = g_with_presses ? kWarmupSeconds : kIdleSeconds;
  REXLOG_INFO("EWJ: building shaders ({}, {} s)", g_with_presses ? "menu walk" : "title screen only", seconds);
  Progress().Step("Starting the game");
  HideWarmupWindow();
  std::thread([seconds] {
    const int64_t start = NowMs();
    // A start that never draws (no window, a driver error) must not leave the shader screen waiting for ever.
    while (g_first_frame_ms < 0) {
      if (NowMs() - start > 5 * 60 * 1000) {
        g_failed = true;
        Progress().Failed("The game did not start drawing. Play anyway: the shaders are made as you play.");
        rex::app::RequestShutdown(2);
        return;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    Progress().Step("Building shaders for your graphics card", uint64_t(seconds));
    for (;;) {
      const int64_t elapsed = (NowMs() - g_first_frame_ms) / 1000;
      Progress().Advance(uint64_t(std::max<int64_t>(0, elapsed)));
      if (elapsed >= seconds) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    REXLOG_INFO("EWJ: shader warm-up finished");
    rex::app::RequestShutdown(0);  // FinishShaderCache reports done once the store is closed
  }).detach();
}

// --ewj_prepare_shaders=true (or ewj.prepare_shaders), as the launcher passes it: on Windows the value is quoted
// ("true"), on Linux each argument stands alone.
bool WarmupOnCommandLine() {
#if defined(_WIN32)
  std::string line;
  for (const wchar_t* c = GetCommandLineW(); *c; ++c) line += *c < 128 ? char(*c) : '?';
#else
  std::ifstream f("/proc/self/cmdline", std::ios::binary);
  std::string line((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
#endif
  line.erase(std::remove(line.begin(), line.end(), '"'), line.end());
  return line.find("prepare_shaders=true") != std::string::npos;
}

#if defined(_WIN32)
// Windows: the SDK creates its window hidden and then shows it (before OnInit). Hiding it from SDL's shown event
// still leaves it visible for a few milliseconds (a 5 ms visibility sampler caught it in 7 of 8 starts). So a CBT
// hook on this thread, which creates the window, subclasses it as it is created, and the subclass takes the show
// out of every position change: the window is never visible, and the renderer still draws into it.
HHOOK g_cbt_hook = nullptr;

LRESULT CALLBACK NeverShow(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR) {
  if (msg == WM_WINDOWPOSCHANGING) reinterpret_cast<WINDOWPOS*>(lparam)->flags &= ~UINT(SWP_SHOWWINDOW);
  return DefSubclassProc(hwnd, msg, wparam, lparam);
}

LRESULT CALLBACK OnCreateWindow(int code, WPARAM wparam, LPARAM lparam) {
  if (code == HCBT_CREATEWND) {
    const auto* create = reinterpret_cast<CBT_CREATEWNDW*>(lparam);
    // Top level windows only (not child or message only windows).
    if (create && create->lpcs && !(create->lpcs->style & WS_CHILD) && create->lpcs->hwndParent != HWND_MESSAGE)
      SetWindowSubclass(reinterpret_cast<HWND>(wparam), NeverShow, 1, 0);
  }
  return CallNextHookEx(g_cbt_hook, code, wparam, lparam);
}
#endif

void HideWindowsFromStart() {
  if (!WarmupOnCommandLine()) return;
#if defined(_WIN32)
  g_cbt_hook = SetWindowsHookExW(WH_CBT, OnCreateWindow, nullptr, GetCurrentThreadId());
#endif
  // Called synchronously inside SDL's show call: everywhere else (Linux) the window is hidden as SDL shows it.
  SDL_AddEventWatch(HideShownWindow, nullptr);
}

void OnGuestFrame() {
  if (!g_preparing || g_first_frame_ms >= 0) return;
  int64_t none = -1;
  g_first_frame_ms.compare_exchange_strong(none, NowMs());
}

void FinishShaderCache() {
  if (ShaderFolder().empty()) return;
  // After a damaged store was deleted, what this run built is only part of it: no manifest, so the launcher
  // builds them all before the next Play.
  if (g_store_reset) {
    REXLOG_INFO("EWJ: no shader manifest written: the launcher builds the shaders again before the next Play");
    return;
  }
  WriteManifest();
  if (!g_preparing || g_failed) return;
  std::error_code ec;
  if (g_with_presses) fs::remove_all(WarmupUserFolder(), ec);  // the warm-up's throwaway saves
  std::string why;
  if (!ManifestMatches(&why)) {
    Progress().Failed("No shaders were made (" + why + "). Play anyway: they are made as you play.");
    return;
  }
  Progress().Done();
  REXLOG_INFO("EWJ: shaders prepared");
}

}  // namespace ewj
