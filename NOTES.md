# Earthworm Jim HD: Xbox 360 static recompilation

Toolchain: [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk) v0.12.0 (prebuilt, in `tools/rexglue/<platform>`).
Build: VS 2022 Build Tools with Clang, CMake, Ninja (Linux: clang-20 in Ubuntu 24.04 or WSL). Launcher:
[TRG Launcher](https://github.com/TekRantGaming/trg-launcher) 3.0 as a submodule (`third_party/trg-launcher`,
branch `portable-and-recomplauncher`), its own program (`launcher/`).

## Game
- Package: XBLA STFS `LIVE` file `584109E2/000D0000/8510D3A1...` (supply your own)
- Title ID `584109E2`, version 1.0.0.11, built 2010-04-27 (Gameloft). XEX is devkit-key encrypted.
- Contents: `default.xex` (26 MB), `data*.dat` (18 archives, 206 MB), `data/sounds/xbox/*.xwb` (XACT wave banks,
  186 MB), achievement/avatar art (`1.png`-`12.png`, `ArcadeInfo.xml`, `EWJ_icon.png`, `feathered_EWJ_banner.png`).
- No title update and no DLC exist.

## Quick start
```
setup.ps1 -Package <path to your LIVE package>   # SDK + extract + codegen (-Linux: the Linux SDK too)
ewj\build.bat ewj-release                         # the game (ewj-relwithdebinfo: with the test aids below)
launcher\build.bat Release                        # the launcher
tools\make_release.ps1 -Version 2.0.0             # dist\v2.0.0: the players' zip and the packages release
```
Linux, in Linux or WSL after `setup.ps1 -Linux`: `tools/linux/build_linux.sh`, then
`tools/linux/build_appimage.sh 2.0.0 <appimagetool>` (AppImage and `.tar.xz` in `dist/linux`, glibc 2.38).

## Layout
| Path | What |
|---|---|
| `ewj/` | The game: ReXGlue project (`assets/` = junction to `game/`, `generated/` = recompiled C++) |
| `ewj/overrides.toml`, `switch_tables.toml`, `missing_funcs.toml` | Hand-made and generated analysis fixes |
| `ewj/src/` | Hooks and host code (below) |
| `launcher/` | The launcher (TRG Launcher 3.0): `src/project.cpp` holds this port's `ProjectConfig` and `GameInfo` |
| `recomplauncher.json` | RecompLauncher's description of the port (validated against its schema) |
| `tools/make_release.ps1`, `tools/linux/` | Release packaging, Linux builds, AppImage, tests (`test_wsl.sh`, `ally/`) |
| `tools/check_exe.py` | The launcher exe's antivirus-friendly build checks (playbook chapter 10) |
| `tools/make_art.py`, `tools/make_ico.py` | `docs/steam` art for Add to Steam; the launcher's icon |
| `tools/extract_stfs.ps1`, `tools/StfsExtract.cs` | STFS extractor (no Python needed) |
| `tools/dump_image/`, `tools/ppcdis.py`, `tools/find_*.py`, `seed_unresolved.py` | Analysis helpers (below) |
| `tools/patch_setjmp.cmake` | Post-codegen fix for setjmp/longjmp via veneers (the build runs it after every codegen) |

## Version 2.0 (ReXGlue SDK v0.12, TRG Launcher 3.0)
- **Game as a `rex::app::TitleApp`** (`src/main.cpp`): `OnConfigure` hides the warm-up's window, registers the
  port's settings (`src/settings.*`, scope `ewj`, with `ewj_<name>` and v0.11 flat-name aliases so v0.9.x config
  files still read) and points `app.root` at the portable folder; `OnInit` refuses any `default.xex` but the
  supported one (26,726,400 bytes, CRC32 `D6366187`; exit codes 4 missing, 6 wrong); `OnTitleLaunch` listens for
  achievements and writes the list for the launcher; `OnRelease` writes the shader manifest.
- **Codegen on v0.12**: the analyzer now finds veneers, C++ thunks, tail-call targets and the second copy of the
  register helpers by itself, so `veneer_funcs.toml`, `thunk_funcs.toml`, `tailcall_funcs.toml` and the
  `__restgprlr` overrides (with `src/abi_helpers.cpp`) are gone. Still needed:
  - the setjmp/longjmp patch: v0.12 resolves only one-instruction `b` thunks, and these veneers are
    `lis/addi/mtctr/bctr`. v0.12 emits some of the calls as `REX_MUSTTAIL return sub_<veneer>(ctx, base);`, which
    `patch_setjmp.cmake` now rewrites too (50 call sites in all);
  - the 217 `switch_tables.toml` entries (without them: `ILLEGAL_INSTRUCTION` at table `0x82AAFE70` right after
    the profile read);
  - splits for code v0.12 sees inside other functions: the stack probe `0x83257A60` (4 bytes) and `0x83257A64`
    (a veneer target), thunks at `0x82DC1650`/`0x82DC1660` and `0x83255948`/`0x83255980`, and the three memcpy
    entries `0x83251388`/`0x832513DC`/`0x83251400`.
- **Hooks**: `sub_82BEFD18`/`sub_82BEFD28` (XInputGetState/SetState) in `src/hooks_input.cpp`: remapping,
  deadzone, right-stick inversion and speed, vibration, the warm-up's scripted presses and Back+Start (or Esc on Windows) back
  to the launcher (`src/launcher_link.cpp`). `sub_82C211F8` (swap) in `src/hooks_frame.cpp`: frame cap and pacing
  (section below). `sub_82F34B50` in `src/profile_fix.cpp`: the profile read (XUID `B13EBABEBABEBABE`, unwritten
  title settings read as present and empty; v0.12 no longer lets a title reach the profile object). Leaderboard
  enumerators in `src/live_fix.cpp`. Cheats in `src/cheats.cpp`.
- **Portable**: everything (config, saves under `user/584109E2`, achievements, logs, shader cache) lives in
  `games/earthworm_jim_hd` beside the launcher; under RecompLauncher in its data folder; on Linux in an
  `EarthwormJimHD` folder beside the AppImage, with `XDG_CACHE_HOME` pointed inside it for the driver caches.
- **Shaders built on the player's PC** (`src/shader_prepare.cpp`): `--ewj_prepare_shaders` runs the game with a
  throwaway save folder and plays the menus and the start of the first level (`kWarmup`, 104 s). The window never
  shows: a `WH_CBT` hook subclasses every top-level window as it is created and strips `SWP_SHOWWINDOW`, and an SDL
  event watch hides it on Linux (0 visible samples at 5 ms in 20 starts and a full run). It builds 12 shaders and
  11 graphics pipelines; 8 minutes of scripted play in the first level added none. After the store closes the game
  writes `shader-manifest.txt` (length and FNV-1a 64 of each file); the launcher reruns the warm-up when it no
  longer matches. When done the progress file reports no count, so Home shows "Ready", not the warm-up's seconds.
- **Achievements for the launcher** (`src/achievements_export.cpp`): the list and icons out of the title's XDBF
  into `game/achievements` on the first run (12 achievements, 200 G).
- **Coming from v0.9.x** (`launcher/src/project.cpp`, `MigrateFromV1`): v0.9.6's updater picks v2.0.0 (its zip
  name still matches) and copies the top-level files; the new launcher then moves `game/` and the toml into
  `games/earthworm_jim_hd`, renames the changed keys, copies saves from `Documents\earthworm_jim_hd\584109E2`
  (Linux: `~/.local/share/earthworm_jim_hd`) when there are none yet, removes the old DLLs and writes
  `v0-import.txt`. The game program itself then comes from `packages-v2.0.0` (the launcher's own download).
  `EWJ_TEST_V09_USER_FOLDER` points the save copy at a test folder.
- **Launcher rows from the game**: `GameInfo::extra_sections` gives Language (`user_language`), Frame counter,
  Multisampling (`native_2x_msaa`) and the Cheats page; `features.upscaler = false` (v0.12 has no FSR or NIS);
  `console_frame_rate = 60`; `fullscreen_default = false`.

## Version 2.1 (issues #11, #13, #14, #15)
- **Local co-op for up to four** (`src/players.cpp`, `src/imports.cpp`): players 2 to 4 get a local profile
  while their controller is connected (sign-in state, XUID, name, privileges, their own title settings in
  `user/584109E2/local_players`), so the game's Local Lobby takes them. The port answers those Xam imports itself
  through `EWJ_OVERRIDE_IMPORT` / `WrapImport` over a copy of the generated import mappings.
- **Online co-op in the game's Xbox LIVE menus** (`src/online.cpp`, `net_link.h`, `net_udp.cpp`,
  `net_steam.cpp`): the game's own XSession and XNet calls (create, search, join, the QoS and
  the datagrams between consoles) run over a `net::Link`. Each player is a fake Xbox address to the game; packets
  go between them unchanged. `ewj_online` picks it: `off`, `steam` or `ip`.
  - **Direct connection** (`net_udp.cpp`): plain UDP on `ewj_online_port` (27015). The host listens; with
    `ewj_online_address` empty a search broadcasts on the local network, otherwise it asks that address.
  - **Steam** (`net_steam.cpp`): `steam_api64.dll` / `libsteam_api.so` are loaded at run time (Spacewar, app 480,
    set through `SteamAppId`/`SteamGameId`, so no `steam_appid.txt`). The host makes a friends-only lobby carrying
    its session advert. A search lists friends' lobbies; packets use ISteamNetworkingMessages, with callbacks
    dispatched by hand. The lobby's "Invite Friends" (the game calls `XamShowFriendsUI`) opens Steam's invite
    window; an accepted invite (`GameLobbyJoinRequested_t` or `+connect_lobby`) becomes the game's own
    invite notification. Session requests are accepted only from lobby members, peers and friends; others wait, and
    stale lobby calls are abandoned and left. Steam starts early, in `GetRequirements`, so the overlay can hook the
    renderer.
  - Tested: four players on one PC through loopback, a LAN search, and a Windows host with a Linux (ROG Ally)
    player over Wi-Fi, all playing level 1 in sync. Steam was tested as host on one account (lobby, invite window);
    joining needs a second account, so that path was checked by review only.
  - The pump thread stops before the title unloads (`OnRun` in `main.cpp`), the link after (`OnRelease`).
- **Button prompts for the keyboard** (`src/prompts.cpp`, `ewj_button_prompts` auto/xbox/keyboard): the soft key
  bar, the pause menu and "Press Start to skip" draw `datagb.dat:data/2d/fonts/botton.tga` (276x84, frames `GK_A`,
  `GK_B`, `GK_X`, `GK_Y`, `GK_START`, `GK_BACK` (the Start picture mirrored), `GK_LTRT`, `GK_RB`, `GK_R`).
  `x360pad.tga` is in memory too, but it is only the controls picture. The game keeps `botton.tga` as a linear ARGB
  texture (pitch 1280 bytes, at `0xFE634000` in every run so far), so the thread finds it by its pixels. It draws
  key caps over the icons, with the bound key from `hid.keybind_*`: letters in the game's own font
  (`font_Cartoonist_Kooky`), and symbols for Space, Enter, Backspace, Tab and the arrows. Nothing is shipped:
  everything is drawn from the player's files at start.
  - The texture is read only to the title, so the pixels go in through the physical mapping (virtual base +
    4 GiB; the E0 view is 0x1000 further on), then `GuestMemory::Protect` read/write over the pages fires the SDK's
    invalidation, and the GPU reads the texture again. The pages' old protection is put back.
  - Every read and write of the title's memory goes through `ReadProcessMemory`/`WriteProcessMemory` on
    Windows (`process_vm_readv`/`writev` on Linux). A page the game frees between the check and the copy then fails
    the copy instead of crashing the game (a plain memcpy did that once in testing). The thread stops before the
    title unloads.
  - Auto follows the last device: an SDL event watch (keys, pad buttons, axes) and XInput polling on Windows. With
    no controller connected it starts on the keyboard.
  - The in-level weapon hint "RB" (`lv_common/bonus__m_0000.tga`) is block compressed in memory, so it stays as it
    is.
- **No "Title exited" prompt** (`OnTitleExit` in `main.cpp`): Exit Game (a normal or hard exit) closes the program,
  back to the launcher. Only a failure still gets the SDK's Restart/Exit prompt (issue #13: on Linux that small
  window needed a mouse).
- **Start the game straight away** (launcher setting `start_game_directly`, TRG Launcher `141bd2e`): the launcher
  starts hidden and plays once its startup updates are done. Holding Shift, or Back on a controller, shows it
  instead, and so do missing shaders or an update. The same launcher commit has the Linux X11 fullscreen fix
  (issue #13).
- **Test aids** (test builds, `EWJ_DEV_AIDS`): `EWJ_DEV_INPUT` (scripted presses for any player),
  `EWJ_DEV_OFFSCREEN`, `EWJ_DEV_SHOTS` / `EWJ_DEV_SHOTS_DIR` (frames saved from the front buffer at `VdSwap`),
  `EWJ_DEV_LIVE`, `EWJ_DEV_NET_LOOPBACK`, `EWJ_DEV_PROMPTS` ("40:keyboard;70:controller"),
  `EWJ_DEV_PROMPTS_SHEET` (the key cap sheet as a TGA), and `EWJ_DEV_DUMP_PHYSICAL` / `_AT` (a memory dump).
- **Building with Steam**: copy the Steamworks SDK into `tools/steamworks` (`public/steam` and
  `redistributable_bin`; Valve's licence keeps it out of the repository). Without it the build warns and online
  co-op offers the direct connection only.

## Version 0.9.x notes (ReXGlue SDK v0.10)
The sections from here on describe how the port was first made. File names are the ones of the time; the
analysis (image layout, setjmp, jump tables, frame rate, cheats) still holds.

## Image layout (why the analysis needed help)
Code is not only in `.text`:

| Section | Range | Contents |
|---|---|---|
| `.xidata` | `0x826F0000-0x827E55C0` | 58,715 long-branch veneers (`lis r11; addi r11; mtctr r11; bctr`) + C++ thunks |
| `.xidata` | `0x827E55C0-0x82819875` | import thunks |
| `.text` | `0x82819A00-0x83658000` | game code |
| `.embsec_` x8 | `0x83658000-0x8382C467` | more code, a **second identical veneer table**, a second copy of the register save/restore helpers |

- Far calls and function pointers go through veneers, so imports are never `bl`'d directly: e.g. XamInputGetState
  (thunk `0x827E5610`) is reached via veneers `0x826F25E0` / `0x83707360`. `tools/find_callers.py` follows veneers.
- Thread entries and callbacks are veneer addresses (first runtime failure: `XThread::Execute - No function registered
  at 82796560`, a veneer). `find_veneers.py` registers all 117,430 veneers and their targets (`veneer_funcs.toml`).
- C++ this-adjusting thunks (`addi r3,r3,N; b target`, 8 bytes) are packed back to back; the analyzer saw each run as
  one function and resolved one target per codegen pass. `find_thunks.py` -> `thunk_funcs.toml`.
- Tail-call-only targets (`b` without `bl`): seeded from the codegen error list by `seed_unresolved.py` ->
  `tailcall_funcs.toml` (first run: 3003 unresolved branches).
- Register helpers exist twice (`0x829A8DD0..` and `0x83250E20..`). ReXGlue registers only the first copy
  (`detectSaveRestoreHelpers` takes the first pattern match). Tail calls into the second copy's `__restgprlr_N`
  are declared in `overrides.toml` as 4-byte functions (config functions can't overlap) and replaced by correct
  hand-written versions in `src/abi_helpers.cpp` (weak generated symbols are overridden).

- **setjmp/longjmp** (`setjmp_address = 0x83259AE0`, `longjmp_address = 0x832596B0` in overrides.toml) are
  only ever called through veneers (setjmp: `0x827CFFC0`/`0x837E4D40`, longjmp: `0x82728C90`/`0x8373DA10`), so
  ReXGlue never emits ppc_setjmp/ppc_longjmp for them. libjpeg's error handler longjmps: without the fix guest
  registers were restored but the host stack was not (crash: read of guest 0x1A4 in `sub_83391F80`).
  `tools/patch_setjmp.cmake` rewrites the 50 call sites after every codegen (setup.ps1 and the build run it).
- **Jump tables**: ReXGlue sometimes recovers fewer cases than a table has; an index past them hits
  `__builtin_trap` (crash 0xC000001D in `sub_82AAFB28`: table bounded at 32, only case 0 recovered).
  `tools/find_switch_tables.py` reads all 217 tables from the image (absolute `lwzx` tables, inline tables,
  byte/halfword offset tables; bound from `cmplwi`, a `clrlwi` mask, or the function extent) into
  `switch_tables.toml`. Four entries of the 6-bit table at `0x82C062E4` point into the next function and are
  sent to the table's default handler.

- **Texture fetch constants with type 0**: the game binds real textures whose fetch-constant type field is 0
  ("invalid"); the runtime unbound them (11,540 warnings in the first 9-minute playtest). Port default
  `gpu_allow_invalid_fetch_constants = true` (`ApplyPortDefaults`): 0 warnings since.

## Hooks
- `sub_82C211F8` = D3D swap (only caller of VdSwap): FPS counter + frame limiter (`src/frame_stats.cpp`).
- `sub_82BEFD18` = XDK `XInputGetState(user, state)` (tail-calls XamInputGetState(user, 1, state)): remap,
  deadzone, inversion (`src/input_remap.cpp`). `sub_82BEFD28` = XDK `XInputSetState`: vibration strength.

## Frame rate (src/frame_stats.cpp in v0.9, src/hooks_frame.cpp in 2.0)
- The game paces itself: `main()` (`0x82BEEA48`) reads a millisecond clock, skips the frame while less than the
  minimum frame time at `0x8384465C` has passed (16 ms, set at startup -> ~62.5 FPS), then calls the game's update
  with the elapsed milliseconds (`bctrl` at `0x82BEED90`, r4 = delta; also stored at `0x838D27C8`).
- Game logic runs on that delta, so above 60 the port writes a smaller minimum (`1000 / ewj_frame_rate`, 1 for
  unlimited) every frame (`ApplyGameFrameCap`) and `LimitFrameRate()` does the exact pacing. Measured with the
  dev-build trace (sum of the game's deltas vs wall clock): game time x1.000 at 60, 120, 240 and unlimited.
- Main-loop call chain (dev trace): swap `sub_82C211F8` <- `82DA0118` <- `82BEEE18` (main) <- `82BF1EB0` (CRT start).

## Display
- **Letterbox fix**: ReXGlue's `VdQueryVideoMode` follows `window_width/height` when they are set and
  `video_mode_width/height` are not, so a launcher window size (e.g. 800x600) told the game the TV was 4:3; the game
  still draws 16:9 and the presenter stretched it whatever `present_letterbox` said. `PinGuestVideoMode()`
  keeps the guest mode at 1280x720 (clears the registered default so ReXGlue's "non-default" check passes); the
  pinned cvars are never saved or reset.
- Window sizes are 96-DPI units (at 250% scaling 1280x720 opens at 3200x1800 physical).

## Settings file
- `SaveSettings` used to drop any setting overridden on the command line, erasing the player's saved value; it now
  keeps the file's own line for those settings.

## Launcher (src/launcher.cpp)
- `trg::Launcher` embedded in a `rex::ui::ImGuiDialog`, shown from `OnFinalizePaths` (window + ImGui exist,
  runtime not yet built) when `ewj_launcher`, Shift held, or game files missing.
- trg-launcher links the ImGui inside `rexruntime.dll` (`ewj_imgui` INTERFACE target -> `rex::runtime`), so there
  is one ImGui context. `TRG_LAUNCHER_FETCH_DEPS` is off.
- Settings: `trg::CallbackSettings` over ReXGlue cvars, saved to `earthworm_jim_hd.toml` (non-defaults only,
  command-line overrides never saved). `restart_keys` = presenter/window cvars -> relaunch with
  `--ewj_skip_launcher=true`.
- Pages: Play (STFS install with title check `584109E2`), Display, Graphics, Gameplay, Controls, Achievements, About.
- Art only from the player's files: title-screen capture (first play), else the package's own banner; icon =
  `EWJ_icon.png`; achievement names/icons written out of the XEX's XDBF on first run.
- `TRG_LAUNCHER_AUTOPLAY=1` presses PLAY by itself (automated boot tests).

## Playtest 1 (2026-10-06, ~9 min, monitored)
- No crashes; clean exit. ~60 FPS average, 1% lows 45-54 FPS, two hitches over 100 ms.
- Found and fixed: invalid-type texture fetch constants (above).
- Harmless: game probes a file named `image` (game:\ then bare), like `#DefaultFont`; it carries on.
- Shader cache after the session: 4 KB `.xsh`, 1.2 KB `.xpso` (too small for a shader pack yet).

## Status (2026-10-06)
- Boots through the launcher to the intro and into the first level's attract mode; 3-minute soak at 4K/60 FPS with
  no errors. Not yet played with input: menus, levels, saving, achievements, audio quality all untested.
- Known harmless log noise: `update:\` (no title update mounted) and `#DefaultFont` probes fail; the game falls back
  to `game:\`.

## Cheats (issue #1)
- Jim = actor with main vtable 0x82425D00 (ctor sub_82A4CD78; second base at +0x118 with vtable 0x82425CE8).
- Actor::SetHP = sub_82854E00 (vtable +0x80): health +0x254, max +0x284. Hits drain a few points per frame
  (caller 82A4F9C8), regeneration from 82A4F920, death 82A6C2A4, respawn 828525C0.
- Jim's lives +0x340 (taken at respawn), plasma ammo +0x348 (1000 full). Jim's update: sub_82A4F648 (r3 = obj+0x118).
- wormcfg01 parameters are ints loaded into globals by sub_82A58140 at level load (sub_8275F510(name, group)
  returns the value): WORM_SHOOT_INTERVAL 0x838424E4, WORM_RUN_SPEED 0x838945E4, WORM_JUMP_SPEED_Y 0x838945A8, ...
- Found by diffing Jim's object and the globals 0x83830000-0x838E0000 every 30 frames while playing
  (a dev-only hook, removed after use).

## rexruntime.dll rebuilt from source (v0.9.4)
- The official ReXGlue v0.10.0 `rexruntime.dll` (SHA-256 e359209f...) is flagged by ~28/71 AV engines
  (Defender `Wacatac.B!ml`), a heuristic false positive (rexglue/rexglue-sdk#485). Releases from v0.9.4 ship
  one built from the v0.10.0 tag (f5337cdc) instead: SHA-256 e87c3555...
- Build: clone `--branch v0.10.0 --recurse-submodules` to a short path (C:\rexsrc), replace the git symlink
  stubs with copies (libmspack/cabextract/mspack/* etc.; Windows checkouts write them as text files), then
  `cmake --preset win-amd64` and `cmake --build out/build/win-amd64 --config Release --target install`
  with VS 2022 Build Tools' clang. Delete the HKCU\Software\Kitware\CMake\Packages\rexglue entry it registers.
- All 558 rexruntime imports of the game exe are exported by the rebuild (only STL template helpers differ).
- Ship it with the OFFICIAL rexgpu-xenos.dll: the rebuilt xenos plugin aborts at startup (0xc0000409).
- The local SDK copy (tools/rexglue/win-amd64/bin/rexruntime.dll) holds the rebuilt DLL so builds copy it.
