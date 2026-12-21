// Earthworm Jim HD Recompiled's launcher: TRG Launcher 3.0 (one game). Everything specific to the port is here.
//
// Portable: the launcher, the game and everything they write stay in the launcher's folder (Windows) or in an
// EarthwormJimHD folder beside the AppImage (Linux). Under RecompLauncher everything goes in its data folder
// instead, and its --prepare and --play modes are used (recomplauncher.json).

#include <trg/launcher3.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace {

using trg::launcher3::ExtraSection;
using trg::launcher3::ExtraToggle;
using trg::launcher3::ExtraChoice;
using trg::launcher3::ExtraText;
using trg::launcher3::GameInfo;
using trg::launcher3::InstallSource;
using trg::launcher3::OtherProject;

constexpr const char* kRaw = "https://raw.githubusercontent.com/TekRantGaming/";

// Other TekRantGaming projects. Battlefield 1943 Reborn and King Kong first, always; the rest are shuffled each time
// the launcher starts (ProjectConfig::other_projects_pinned).
std::vector<OtherProject> OtherProjects() {
  static const std::string base = kRaw;
  // Art from each repo's own docs/steam folder (kept alive by these strings for the whole run).
  static const std::string whopping_wide = base + "whopping-recompilation-collection/main/docs/steam/wide.png",
                           whopping_hero = base + "whopping-recompilation-collection/main/docs/steam/hero.png",
                           cnr_wide = base + "cartoon-network-racing-recompiled/main/docs/steam/wide.png",
                           cnr_hero = base + "cartoon-network-racing-recompiled/main/docs/steam/hero.png",
                           muppet_wide = base + "muppet-racemania-recompiled/main/docs/steam/wide.png",
                           muppet_hero = base + "muppet-racemania-recompiled/main/docs/steam/hero.png",
                           trials_wide = base + "Trials-ReVolution-Collection/main/docs/steam/wide.png",
                           trials_hero = base + "Trials-ReVolution-Collection/main/docs/steam/hero.png",
                           birds_wide = base + "angry-birds-re-hatched-collection/main/docs/steam/wide.png",
                           birds_hero = base + "angry-birds-re-hatched-collection/main/docs/steam/hero.png",
                           okx_wide = base + "outpost-kaloki-x-recompiled/main/docs/steam/wide.png",
                           okx_hero = base + "outpost-kaloki-x-recompiled/main/docs/steam/hero.png",
                           avp_header = base + "avp-evolution-pc-edition/main/docs/images/header.jpg";
  const std::vector<OtherProject>& trg = trg::hub::TrgProjects();
  auto from_trg = [&](const char* repo) {
    for (const OtherProject& p : trg)
      if (std::string(p.repo) == repo) return p;
    return OtherProject{repo, "TekRantGaming", repo, "", ""};
  };
  return {
      // Pinned, in this order.
      // Its SteamGridDB art (Battlefield 1943, game 5248468): the wide Reborn grid and the game's hero.
      {"Battlefield 1943 Reborn", "TekRantGaming", "Battlefield-1943-Reborn",
       "https://cdn2.steamgriddb.com/grid/ebd0afd3781bb3e963025fae35e53ffd.png",
       "https://cdn2.steamgriddb.com/hero/aa826555e21b7c95a06600456effd501.png"},
      from_trg("king-kong-recompiled"),
      // Shuffled.
      {"AVP Evolution PC Edition", "TekRantGaming", "avp-evolution-pc-edition", avp_header.c_str(),
       avp_header.c_str()},
      {"The Whopping Recompilation Collection", "TekRantGaming", "whopping-recompilation-collection",
       whopping_wide.c_str(), whopping_hero.c_str()},
      {"Cartoon Network Racing Recompiled", "TekRantGaming", "cartoon-network-racing-recompiled", cnr_wide.c_str(),
       cnr_hero.c_str()},
      {"Muppet RaceMania Recompiled", "TekRantGaming", "muppet-racemania-recompiled", muppet_wide.c_str(),
       muppet_hero.c_str()},
      {"Trials ReVolution Collection", "TekRantGaming", "Trials-ReVolution-Collection", trials_wide.c_str(),
       trials_hero.c_str()},
      {"Angry Birds Re-Hatched Collection", "TekRantGaming", "angry-birds-re-hatched-collection",
       birds_wide.c_str(), birds_hero.c_str()},
      {"Outpost Kaloki X Recompiled", "TekRantGaming", "outpost-kaloki-x-recompiled", okx_wide.c_str(),
       okx_hero.c_str()},
      from_trg("south-park-tower-defense-recompiled"),
      from_trg("point-blank-recompiled"),
      from_trg("simpsons-wrestling-recompiled"),
  };
}

// Players coming from v0.9.x (one program that was launcher and game, its saves in Documents). v0.9.x's updater
// installs this release over the v0.9.x folder: it copies the program files beside earthworm_jim_hd.exe in the new
// zip (this launcher) and restarts it; the launcher then downloads the game program from packages-v<version>. Some
// players unzip v2 where v0.9.x was instead. Once, before the launcher starts (never under RecompLauncher, whose
// data folder is its own):
//  - v0.9.x's installed game (game\ beside the program) moves to games\earthworm_jim_hd\game;
//  - v0.9.x's settings file moves beside the game, with the settings v2 renamed written under their new names (the
//    game reads the rest as they are, ewj/src/settings.cpp);
//  - v0.9.x's saves (the profile's game progress) and achievements are COPIED in from its user folder
//    (Documents\earthworm_jim_hd on Windows, ~/.local/share/earthworm_jim_hd on Linux), which is only read, when
//    this copy has none of its own;
//  - v0.9.x's leftover program files (its old exe kept as .old, rexruntime.dll, rexgpu-xenos.dll) go.
// What happened is written to v0-import.txt beside the game.
namespace fs = std::filesystem;

fs::path V1UserFolder() {
  // Test aid: a stand-in for the v0.9.x user folder, so the migration can be tested without the real one.
  if (const char* test = std::getenv("EWJ_TEST_V09_USER_FOLDER"); test && *test) return fs::u8path(test);
#if defined(_WIN32)
  PWSTR docs = nullptr;
  fs::path out;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs)) && docs)
    out = fs::path(docs) / "earthworm_jim_hd";
  CoTaskMemFree(docs);
  return out;
#else
  // v0.9.x's SDK kept it in the XDG data folder (XDG_DATA_HOME, else ~/.local/share).
  if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) return fs::path(xdg) / "earthworm_jim_hd";
  const char* home = std::getenv("HOME");
  return home && *home ? fs::path(home) / ".local" / "share" / "earthworm_jim_hd" : fs::path();
#endif
}

// The game keeps its progress in the profile's title settings: user/584109E2/profile/User/63E83FF*.
bool HasSaves(const fs::path& user) {
  std::error_code ec;
  return fs::exists(user / "584109E2" / "profile", ec);
}

// v0.9.x's settings file, moved beside the game with what v2 renamed under its new name. Everything else stays as
// it was (the game reads the old flat names). The launcher's own v0.9.x settings (it is a separate program now)
// and the trial switch (the full game is always on) are left out.
void MoveSettings(const fs::path& from, const fs::path& to) {
  std::ifstream in(from, std::ios::binary);
  std::map<std::string, std::string> kept;
  std::vector<std::string> order;
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const auto eq = line.find('=');
    if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
    std::string key = line.substr(0, eq), value = line.substr(eq + 1);
    key.erase(key.find_last_not_of(" \t") + 1);
    value.erase(0, value.find_first_not_of(" \t"));
    if (key == "ewj_launcher" || key == "ewj_skip_launcher" || key == "ewj_updates" || key == "license_mask" ||
        key == "ewj_render_quality" || key.rfind("ewj_invert_ls", 0) == 0 || key.rfind("ewj_map_dpad", 0) == 0)
      continue;
    if (key == "ewj_camera_sensitivity") key = "ewj_stick_sensitivity";
    else if (key == "ewj_invert_rs_x") key = "ewj_invert_x";
    else if (key == "ewj_invert_rs_y") key = "ewj_invert_y";
    else if (key.rfind("ewj_map_", 0) == 0) key = "ewj_remap_" + key.substr(8);
    else if (key == "ewj_vibration_strength") key = "ewj_vibration";
    else if (key == "ewj_vibration") {  // v0.9.x: on or off; v2: a strength
      if (value != "false") continue;
      value = "0";
    }
    if (key == "ewj_vibration" && kept.count(key) && kept[key] == "0") continue;  // off wins over a strength
    if (!kept.count(key)) order.push_back(key);
    kept[key] = value;
  }
  in.close();
  std::ofstream out(to, std::ios::binary | std::ios::trunc);
  out << "# Earthworm Jim HD settings (moved in from v0.9.x)\n";
  for (const std::string& key : order) out << key << " = " << kept[key] << "\n";
  out.close();
  std::error_code ec;
  if (out) fs::remove(from, ec);
}

void MigrateFromV1() {
  if (const char* rl = std::getenv("RECOMPLAUNCHER"); rl && *rl) return;
  fs::path v1, game;
#if defined(_WIN32)
  wchar_t exe[MAX_PATH];
  if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return;
  v1 = fs::path(exe).parent_path();
  game = v1 / "games" / "earthworm_jim_hd";
#else
  const char* appimage = std::getenv("APPIMAGE");
  if (!appimage || !*appimage) return;  // only the AppImage had a v0.9.x
  v1 = fs::path(appimage).parent_path();
  game = v1 / "EarthwormJimHD" / "games" / "earthworm_jim_hd";
#endif
  std::error_code ec;
  const fs::path report = game / "v0-import.txt";
  if (fs::exists(report, ec)) return;
  std::string done;
  // The installed game and the settings.
  if (fs::exists(v1 / "game" / "default.xex", ec) && !fs::exists(game / "game", ec)) {
    fs::create_directories(game, ec);
    fs::rename(v1 / "game", game / "game", ec);
    if (!ec) {
      done += "game files moved from " + (v1 / "game").u8string() + "\n";
      // v0.9.x's launcher kept the achievement pictures it drew in the game folder: not the game's files.
      fs::remove_all(game / "game" / "achievements", ec);
    }
  }
  if (fs::exists(v1 / "earthworm_jim_hd.toml", ec) && !fs::exists(game / "earthworm_jim_hd.toml", ec)) {
    fs::create_directories(game, ec);
    MoveSettings(v1 / "earthworm_jim_hd.toml", game / "earthworm_jim_hd.toml");
    if (fs::exists(game / "earthworm_jim_hd.toml", ec))
      done += "settings moved from " + (v1 / "earthworm_jim_hd.toml").u8string() + "\n";
  }
  // Saves and achievements: copied, the v0.9.x folder is left as it is.
  const fs::path from = V1UserFolder(), user = game / "user";
  if (!from.empty() && fs::exists(from / "584109E2", ec) && !HasSaves(user)) {
    fs::create_directories(user / "584109E2", ec);
    fs::copy(from / "584109E2", user / "584109E2", fs::copy_options::recursive | fs::copy_options::skip_existing,
             ec);
    done += (ec ? "could not copy " : "saves copied from ") + (from / "584109E2").u8string() + "\n";
    const fs::path ach = from / "achievements" / "584109E2.toml";
    if (fs::exists(ach, ec)) {
      fs::create_directories(user / "achievements", ec);
      fs::copy_file(ach, user / "achievements" / "584109E2.toml", fs::copy_options::skip_existing, ec);
      done += (ec ? "could not copy " : "achievements copied from ") + ach.u8string() + "\n";
    }
  }
#if defined(_WIN32)
  // v0.9.x's program files, only where v0.9.x's runtime shows it was there.
  if (fs::exists(v1 / "rexruntime.dll", ec)) {
    for (const char* f : {"earthworm_jim_hd.exe.old", "rexruntime.dll", "rexgpu-xenos.dll", "rexruntime.dll.old",
                          "rexgpu-xenos.dll.old", "README.txt.old", "fpe.log"})
      if (fs::remove(v1 / f, ec)) done += std::string("removed v0.9.x's ") + f + "\n";
  }
#endif
  if (done.empty() && !fs::exists(game, ec)) return;  // nothing from v0.9.x, and nothing set up yet: look again later
  fs::create_directories(game, ec);
  std::ofstream(report) << "Earthworm Jim HD Recompiled " PROJECT_VERSION ": moving in from v0.9.x\n"
                        << (done.empty() ? std::string("nothing from v0.9.x found\n") : done);
}

trg::launcher3::ProjectConfig EarthwormJimHD() {
  trg::launcher3::ProjectConfig p;
  p.name = "Earthworm Jim HD Recompiled";
  p.id = "earthworm_jim_hd_recompiled";
  p.version = PROJECT_VERSION;  // from CMake
  p.window_title = "Earthworm Jim HD Recompiled " PROJECT_VERSION;
  p.home_line = "Groovy! The 16-bit classic, redrawn in HD";
  p.about =
      "Earthworm Jim HD for PC, a native recompilation of the Xbox Live Arcade game made with the ReXGlue SDK. It "
      "needs your own copy of the game.";
  p.made_by = "Gameloft for Interplay, 2010";
  p.region = "World";
  // No built in logo: the single game Home draws the game's logo art (game.art_logo), and pictures packed inside the
  // exe count against it with antivirus scores.

  // Art: SteamGridDB, game 5268510 (Earthworm Jim HD).
  GameInfo game = {
      "earthworm_jim_hd", "Earthworm Jim HD", "earthworm_jim_hd_game.exe", "EarthwormJimHDGame", 0x584109E2,
      ImVec4(0.55f, 0.80f, 0.22f, 1.0f), "A super suit, a pocket rocket and one very groovy worm.",
      InstallSource::kPackage, 5268510, "https://cdn2.steamgriddb.com/grid/8dc370db271ef582493a28ebc4b3684f.png",
      "https://cdn2.steamgriddb.com/hero/6fdb8f7d90e975d5d19959a0fcebf123.png",
      "https://cdn2.steamgriddb.com/logo/bd988b0e7b1fdfeb2f7f883fd067887b.png", "1.0.0.11",
      "8510D3A10187458FD69203D1E4067E736923865658", "455,823,360 bytes", "AA089F0456B8992E0A364503F0D1E20A7AC3FD76",
      "92B73EB34215AC5A3C819FFB531A9C0F", "9A9F54EC",
      nullptr,  // the package has no media ID
      "about 450 MB"};

  // No title update and no DLC exist for the game.
  // The game opens windowed until the player picks fullscreen (ewj/src/settings.cpp, as v0.9.x did).
  game.fullscreen_default = false;
  game.console_frame_rate = 60;  // the game caps itself at 16 ms a frame (NOTES.md, Frame rate)
  game.prepares_shaders = true;
  // Built on the player's PC (nothing of the game ships): the game plays a short walk through its menus and into the
  // first level with a throwaway save folder in a small window, then writes a manifest the launcher checks before
  // every Play (ewj/src/shader_prepare.cpp).
  game.verifies_shaders = true;
  game.shader_args = {"--app.user_root={dir}/cache/shader-warmup", "--ui.fullscreen=false", "--ui.window_width=640",
                      "--ui.window_height=360"};

  // The game's own rows, as v0.9.x had them: the frame counter (ewj/src/hotkeys.cpp), the runtime's 2x MSAA and the
  // system language that picks the package's text; then the cheats (ewj/src/cheats.cpp), all off by default.
  game.extra_sections = {
      ExtraSection{"Display", nullptr,
                   {ExtraToggle{"Frame counter", "Shows the game's frame rate in the corner. F2 shows and hides it "
                                "while you play.", "show_fps", false}}},
      ExtraSection{"Graphics", nullptr,
                   {ExtraToggle{"Multisampling", "Real 2x MSAA wherever the game asks the Xbox 360 graphics chip for "
                                "it.", "native_2x_msaa", false, true}}},
      ExtraSection{"Language", nullptr, {},
                   {ExtraChoice{"Language", "The language of the game's text and menus.", "user_language", "1",
                                {{"1", "English"},
                                 {"3", "Deutsch"},
                                 {"5", "Espa\xC3\xB1ol"},
                                 {"4", "Fran\xC3\xA7" "ais"},
                                 {"6", "Italiano"},
                                 {"2", "Japanese"}},
                                true}}},
      // Button prompts (ewj/src/prompts.cpp): the menus show key caps with the bound keys for keyboard players.
      ExtraSection{"Keyboard and mouse", nullptr, {},
                   {ExtraChoice{"Button prompts", "The button pictures in the game's menus. Automatic: your keys "
                                "after you press a key, Xbox buttons after you use a controller.",
                                "button_prompts", "auto",
                                {{"auto", "Automatic"}, {"xbox", "Xbox"}, {"keyboard", "Keyboard"}}}}},
      ExtraSection{"Online",
                   "Play the game's Xbox LIVE co-op with up to three friends. Host from Xbox LIVE in the game's menu "
                   "(Create Match), and your friends join with Quick Match or Custom Match. For co-op on one PC, "
                   "connect up to four controllers: each one is a player.",
                   {},
                   {ExtraChoice{"Online play", "How the game's Xbox LIVE menu reaches other players. Steam: friends "
                                "join through Steam invites (Steam must be running; it shows you playing Spacewar). "
                                "Direct connection: the host shares their address.",
                                "online", "off",
                                {{"off", "Off"}, {"steam", "Steam"}, {"ip", "Direct connection"}}}},
                   {ExtraText{"Host address", "Direct connection: the host's IP address or name, with :port if it "
                              "is not 27015. Leave it empty to host or search your own network.",
                              "online_address", "", 64, ".-_:[]", "Empty"},
                    ExtraText{"Your name", "The name other players see. Empty: your Steam name, or Player.",
                              "online_name", "", 15, " -_.", "Empty"},
                    ExtraText{"Port", "Direct connection: the UDP port the host listens on. The host's router must "
                              "forward it to their PC for players outside their network.",
                              "online_port", "27015", 5, "", nullptr, true}}},
      ExtraSection{"Cheats",
                   "Cheats work in Jim's platform levels and can be turned on and off before you press Play. "
                   "Achievements can still be unlocked with cheats on.",
                   {
                       ExtraToggle{"Infinite health",
                                   "Hits no longer drain Jim's health. Pits and other instant deaths still count.",
                                   "cheat_health", false},
                       ExtraToggle{"Infinite lives", "Jim keeps his lives when he dies, so it is never Game Over.",
                                   "cheat_lives", false},
                       ExtraToggle{"Infinite ammo", "The plasma gun never runs low.", "cheat_ammo", false},
                       ExtraToggle{"Rapid fire", "The plasma gun fires three times as fast.", "cheat_rapid_fire",
                                   false},
                       ExtraToggle{"High jump", "Jim jumps higher.", "cheat_high_jump", false},
                       ExtraToggle{"Fast run", "Jim runs half as fast again.", "cheat_fast_run", false},
                   }},
  };
  p.games = {game};

  // Releases: vX holds the launcher, packages-vX the files it installs (launcher2/README.md).
  p.repo = "TekRantGaming/earthworm-jim-hd-recompiled";
  p.packages_tag_prefix = "packages-v";
  p.launcher_zip = "EarthwormJimHD";
  p.launcher_exe = "earthworm_jim_hd";  // the name v0.9.x had (launcher/CMakeLists.txt)
  p.linux_data_folder = "EarthwormJimHD";

  // The game side (ewj/src): settings start with ewj_, --ewj_from_launcher=true turns on return to launcher.
  p.setting_prefix = "ewj_";
  p.from_launcher_flag = "--ewj_from_launcher=true";
  p.test_background_env = "EWJ_TEST_BACKGROUND";
  p.release_server_env = "EWJ_RELEASE_SERVER";
  p.features.render_quality = false;      // no upscaler modes in this port
  p.features.achievement_toasts = false;  // the SDK's own achievement pop up...
  p.features.achievement_chime = true;    // ...with the TRG chime (ewj/src/achievement_chime.cpp)
  p.features.output_resolution = false;   // Window size and Render resolution rows
  p.features.upscaler = false;            // SDK v0.12 has no FSR or NIS (present_effect is gone)

  p.discord_url = "https://discord.gg/8eakYSvBZS";
  p.steam_art_base = std::string(kRaw) + "earthworm-jim-hd-recompiled/main/docs/steam/";
  p.other_projects = OtherProjects();
  p.other_projects_pinned = 2;

  p.portable = true;
  p.recomplauncher = true;
  return p;
}

}  // namespace

int main(int argc, char** argv) {
  MigrateFromV1();
  return trg::launcher3::Run(EarthwormJimHD(), argc, argv);
}
