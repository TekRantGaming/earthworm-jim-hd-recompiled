# Makes one Windows version of Earthworm Jim HD Recompiled, laid out as its two GitHub releases serve it.
#
#   powershell -ExecutionPolicy Bypass -File tools\make_release.ps1 -Version 2.0.0
#   powershell -ExecutionPolicy Bypass -File tools\make_release.ps1 -Version 2.0.1 -Earlier 2.0.0
#
# Build first: ewj\build.bat ewj-release and launcher\build.bat. Writes dist\v<Version>\:
#   EarthwormJimHD-v<Version>-windows-x64.zip     the players' release (tag v<Version>): the portable launcher with
#                                                  the game in games\earthworm_jim_hd and recomplauncher.json on top.
#                                                  Unzip anywhere; everything it writes stays in that folder.
#   packages\                                      the packages release (tag packages-v<Version>, never latest):
#     EarthwormJimHD-v<Version>-windows-x64.zip       the launcher's own update
#     EarthwormJimHDGame-v<Version>-windows-x64.zip   the game's update
#     SHA256SUMS.txt
# Each zip holds update-files.txt (third_party\trg-launcher\tools\make_update_files.py), so an update replaces exactly
# the release's files and never the player's (their game files, settings, saves, logs, caches).
# The Linux AppImage and tarball come from tools/linux/build_appimage.sh and go in both releases too.
param(
  [Parameter(Mandatory)][string]$Version,
  [string]$Earlier = '',
  [string]$Out = ''
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Out) { $Out = Join-Path $root 'dist' }
$tool = Join-Path $root 'third_party\trg-launcher\tools\make_update_files.py'
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$crt = Get-ChildItem "$vs\VC\Redist\MSVC\*\x64\Microsoft.VC143.CRT" -Directory | Sort-Object FullName | Select-Object -Last 1
$crtFiles = 'msvcp140.dll', 'msvcp140_atomic_wait.dll', 'vcruntime140.dll', 'vcruntime140_1.dll'
$gameBuild = Join-Path $root 'ewj\out\build\ewj-release'
$launcherBuild = Join-Path $root 'launcher\build'
# The SDK's modules: loaded by name from beside the game at run time (no import names them, so nothing else would
# notice one missing). Every one ships.
$sdkModules = 'SDL3.dll', 'rexapp.dll', 'rexapu.dll', 'rexapu-sdl3.dll', 'rexbase.dll', 'rexfilesystem.dll', 'rexgpu.dll',
  'rexgpu-xenos-d3d12.dll', 'rexgpu-xenos-vulkan.dll', 'rexgpu-xenos-null.dll', 'rexhid.dll', 'rexhid-sdl3.dll',
  'rexhid-xinput.dll', 'rexkernel.dll', 'rexppc.dll', 'rexui.dll', 'rexui-sdl3.dll', 'rexxam.dll', 'rexxbdm.dll'
# Steam's own library, for online co-op over Steam (loaded at run time; Valve lets games ship it).
$sdkModules += 'steam_api64.dll'

# The versions must agree: the game's CMake project, the launcher's, and this release.
foreach ($f in 'ewj\CMakeLists.txt', 'launcher\CMakeLists.txt') {
  $text = Get-Content (Join-Path $root $f) -Raw
  if ($text -notmatch "VERSION $([regex]::Escape($Version))\b") { throw "$f is not at version $Version" }
}
$readme = Join-Path $Out "stage\README-v$Version.txt"
New-Item -ItemType Directory -Force (Split-Path $readme) | Out-Null
$text = @"
Earthworm Jim HD Recompiled $Version
====================================

Run earthworm_jim_hd.exe. The launcher sets the game up from your own Earthworm Jim HD
Xbox Live Arcade package (title ID 584109E2, version 1.0.0.11), builds its shaders for
your graphics card, and starts it. No game files are included.

Everything it writes (the game's files, settings, saves, logs and caches) stays in this
folder. Hold Back and Start on a controller (or Esc on the keyboard) to go back to the
launcher from the game.

Problems: https://github.com/TekRantGaming/earthworm-jim-hd-recompiled/issues
Earthworm Jim is a trademark of Interplay Entertainment Corp. Earthworm Jim HD is a game by
Gameloft. This project is not affiliated with or endorsed by Interplay, Gameloft or Microsoft.
"@
[IO.File]::WriteAllText($readme, $text.Replace("`r`n", "`n").Replace("`n", "`r`n"))

$parts = @(
  @{ Folder = 'EarthwormJimHD';
     Files = @((Join-Path $launcherBuild 'earthworm_jim_hd.exe'), (Join-Path $root 'recomplauncher.json'), $readme);
     Protect = @('games', 'cache', 'save-backups', 'earthworm_jim_hd_recompiled.txt', 'earthworm_jim_hd_recompiled.prepared') },
  @{ Folder = 'EarthwormJimHDGame'; Id = 'earthworm_jim_hd';
     Files = @(@(Join-Path $gameBuild 'earthworm_jim_hd_game.exe') + ($sdkModules | ForEach-Object { Join-Path $gameBuild $_ }));
     Protect = @('game', 'addons', 'addons.toml', 'user', 'cache', 'logs', 'earthworm_jim_hd.toml', 'shader-progress.txt', 'v0-import.txt') }
)
foreach ($p in $parts) { foreach ($f in $p.Files) { if (-not (Test-Path $f)) { throw "$f is missing: build it first" } } }
# Nothing the SDK put beside the game is left out (a module added in a later SDK must be listed above).
$unlisted = Get-ChildItem $gameBuild -Filter *.dll | Where-Object { $_.Name -notin $sdkModules -and $_.Name -notmatch '^TracyClient' }
if ($unlisted) { throw "Not listed in `$sdkModules: $($unlisted.Name -join ', ')" }

# No test aids in a release (the RelWithDebInfo build has them; ewj-release must not).
$exeText = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes((Join-Path $gameBuild 'earthworm_jim_hd_game.exe')))
if ($exeText -match 'EWJ_DEV_INPUT|EWJ_DUMP_IMAGE') { throw 'earthworm_jim_hd_game.exe still has the test aids: build ewj-release' }
# The launcher built like ordinary release software (playbook chapter 10).
& python.exe (Join-Path $PSScriptRoot 'check_exe.py') (Join-Path $launcherBuild 'earthworm_jim_hd.exe')
if ($LASTEXITCODE -ne 0) { throw 'the launcher exe failed its release checks' }

$Out = [IO.Path]::GetFullPath($Out)
$top = Join-Path $Out "v$Version"
if (Test-Path $top) { throw "$top already exists" }
$tag = Join-Path $top 'packages'
New-Item -ItemType Directory -Force $tag | Out-Null
$stageRoot = Join-Path $Out "stage\v$Version"

foreach ($p in $parts) {
  $stage = Join-Path $stageRoot $p.Folder
  New-Item -ItemType Directory -Force $stage | Out-Null
  foreach ($f in $p.Files) { Copy-Item $f $stage }
  if (Test-Path (Join-Path $stage "README-v$Version.txt")) { Rename-Item (Join-Path $stage "README-v$Version.txt") 'README.txt' }
  foreach ($f in $crtFiles) { Copy-Item (Join-Path $crt.FullName $f) $stage }
  # The notices of what each program is built from.
  $lic = Join-Path $stage 'licenses'
  New-Item -ItemType Directory -Force $lic | Out-Null
  if ($p.Folder -eq 'EarthwormJimHD') {
    Copy-Item (Join-Path $root 'third_party\trg-launcher\LICENSE') (Join-Path $lic 'trg-launcher-LICENSE.txt')
    $deps = Join-Path $launcherBuild '_deps'
    Copy-Item (Join-Path $deps 'trg_imgui_src-src\LICENSE.txt') (Join-Path $lic 'imgui-LICENSE.txt')
    Copy-Item (Join-Path $deps 'trg_sdl2_src-src\LICENSE.txt') (Join-Path $lic 'SDL2-LICENSE.txt')
    Copy-Item (Join-Path $deps 'trg_stb-src\LICENSE') (Join-Path $lic 'stb-LICENSE.txt')
  } else {
    Copy-Item (Join-Path $root 'tools\rexglue\win-amd64\licenses\*') $lic -Recurse
  }
  $zip = Join-Path $tag "$($p.Folder)-v$Version-windows-x64.zip"
  $pyArgs = @($tool, 'package', $stage, '--version', $Version, '--zip', $zip, '--asset', "$($p.Folder)-*-windows-x64.zip")
  foreach ($x in $p.Protect) { $pyArgs += @('--protect', $x) }
  if ($Earlier) { $pyArgs += @('--earlier', (Join-Path $Out "v$Earlier\packages\$($p.Folder)-v$Earlier-windows-x64.zip")) }
  $log = & python.exe @pyArgs 2>&1
  if ($LASTEXITCODE -ne 0) { $log | Select-Object -Last 10; throw "packaging $($p.Folder) failed" }
  "{0,-52} {1,6:N1} MB" -f (Split-Path -Leaf $zip), ((Get-Item $zip).Length / 1MB)
}

# The players' zip: the launcher's zip with the game's unpacked into games\earthworm_jim_hd, as the launcher's own
# download would put it (its update list included, so updates work as usual).
$players = Join-Path $stageRoot 'players'
if (Test-Path $players) { Remove-Item -Recurse -Force $players }
Expand-Archive (Join-Path $tag "EarthwormJimHD-v$Version-windows-x64.zip") $players
$unpack = Join-Path $stageRoot 'unpack-game'
if (Test-Path $unpack) { Remove-Item -Recurse -Force $unpack }
Expand-Archive (Join-Path $tag "EarthwormJimHDGame-v$Version-windows-x64.zip") $unpack
$dest = Join-Path $players 'EarthwormJimHD\games\earthworm_jim_hd'
New-Item -ItemType Directory -Force $dest | Out-Null
Copy-Item (Join-Path $unpack 'EarthwormJimHDGame\*') $dest -Recurse
$playersZip = Join-Path $top "EarthwormJimHD-v$Version-windows-x64.zip"
& python.exe (Join-Path $PSScriptRoot 'zip_folder.py') (Join-Path $players 'EarthwormJimHD') $playersZip
if ($LASTEXITCODE -ne 0) { throw 'zipping the players release failed' }
"{0,-52} {1,6:N1} MB  (players: the launcher and the game)" -f (Split-Path -Leaf $playersZip), ((Get-Item $playersZip).Length / 1MB)

# One SHA256SUMS.txt per release, two spaces between hash and name, Windows line ends.
foreach ($dir in $tag, $top) {
  $sums = Get-ChildItem $dir -File | Where-Object { $_.Extension -in '.zip', '.AppImage', '.xz' } | Sort-Object Name | ForEach-Object {
    "$((Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower())  $($_.Name)"
  }
  $sums | Set-Content (Join-Path $dir 'SHA256SUMS.txt') -Encoding ascii
}
"Next: tools/linux/build_appimage.sh $Version, then every file through VirusTotal before anything is published."
