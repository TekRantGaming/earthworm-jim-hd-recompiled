## Downloads

- **Windows:** EarthwormJimHD-v2.0.0-windows-x64.zip
- **Linux and Steam Deck:** EarthwormJimHD-v2.0.0-linux-x86_64.AppImage (or the `.tar.xz` of the same files)
- Already playing v0.9.x? Update from inside the launcher. Your game files, settings and saves are kept.

No game files are included: you need your own Earthworm Jim HD Xbox Live Arcade package (title ID `584109E2`, version 1.0.0.11). Getting started is in the [README](https://github.com/TekRantGaming/earthworm-jim-hd-recompiled#readme).

A rebuild on the ReXGlue SDK v0.12.0 with the new TekRantGaming launcher.

### New
- **TRG Launcher v3**: a new home screen made for a controller as much as a mouse, with guided **Set up**, **Settings**, **Saves and install**, **Add to Steam** and one-click updates.
- **No shader stutter**: the game's shaders are built on your PC, for your graphics card, straight after setup (under two minutes, out of sight: the game window doesn't appear). They are checked before every start and built again if anything has damaged them.
- **Fully portable**: everything (game files, settings, saves, logs, caches) stays in the folder you unzip, or beside the AppImage on Linux. Nothing goes in AppData, Documents or your home folder.
- **Achievements in the launcher**: all 12, with their pictures and which ones you have, plus the chime that plays with each pop-up (sound and volume in the launcher's settings).
- **RecompLauncher** support (`recomplauncher.json` is in the release).
- **Linux**: a `.tar.xz` of the same files alongside the AppImage. Needs glibc 2.38 or newer (Ubuntu 24.04, Fedora 39, SteamOS 3.6, Bazzite).
- Kept from v0.9.x and now in the new launcher: the **language** (six), the **cheats**, the **frame counter** (<kbd>F2</kbd>), **2x MSAA**, frame rates up to 240 or no limit, and render resolution up to 6x.
- The window is titled **Earthworm Jim HD Recompiled 2.0.0**, and the launcher and game have their icon and version information.
- The licences of everything the port is built from are in the `licenses` folders.

### Changed
- The render quality presets (Supersample to Ultra Performance) are gone: ReXGlue SDK v0.12 has no upscalers to go with them. **Render resolution** (up to 6x) sets the size directly.
- The launcher is now its own program, `earthworm_jim_hd.exe`; the game is `games\earthworm_jim_hd\earthworm_jim_hd_game.exe`. To get back to the launcher from the game, hold **Back and Start** (or <kbd>Esc</kbd> on Windows).

### Coming from v0.9.x
Update from the v0.9.x launcher as usual: it installs v2.0 into the same folder and the new launcher starts. It moves your v0.9.x game files and settings in, copies your saves from `Documents\earthworm_jim_hd` (on Linux from `~/.local/share/earthworm_jim_hd`; the old copy is left as it was) and downloads the new game program (about 30 MB) once. Then it builds the shaders and you can play.

You can also download v2.0 fresh: unzip it to a new folder and run **Set up**.

### Antivirus false positives
<!-- Filled in after the scans: the result, and the links for earthworm_jim_hd.exe and the Windows zip. -->

Clean scans for this release:
- earthworm_jim_hd.exe: [VirusTotal](https://www.virustotal.com/gui/file/514188319aa14253c11bf0ec68d5fdb99db5736bf7d8cc66bf1c8ead52c95311?nocache=1), [Kaspersky OpenTIP](https://opentip.kaspersky.com/514188319AA14253C11BF0EC68D5FDB99DB5736BF7D8CC66BF1C8EAD52C95311/?tab=upload)
- EarthwormJimHD-v2.0.0-windows-x64.zip: [VirusTotal](https://www.virustotal.com/gui/file/e1fc77ac4c26deb90e820f306e81e9e6001cdb79b5c9545a9c806a1a8655756e?nocache=1)

### SHA-256
- `EarthwormJimHD-v2.0.0-windows-x64.zip`: `e1fc77ac4c26deb90e820f306e81e9e6001cdb79b5c9545a9c806a1a8655756e`
- `EarthwormJimHD-v2.0.0-linux-x86_64.AppImage`: `d6b04d980054564f19c88e399f8287af3fe34a4a66f061b2c93334527196120d`
- `EarthwormJimHD-v2.0.0-linux-x86_64.tar.xz`: `1b872c85f1545fb6cf597119fa717aaa0b40db66b7f3bcbc0c1eb8372516363d`

The same hashes are in `SHA256SUMS.txt` in the release.

Bug reports and news: [TekRantGaming Discord](https://discord.gg/8eakYSvBZS)
