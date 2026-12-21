# Earthworm Jim HD: the game, recompiled from the Xbox Live Arcade executable by
# the ReXGlue SDK v0.12. The launcher is a separate project (../launcher) that
# installs the player's files and starts this program.

cmake_minimum_required(VERSION 3.25)
project(earthworm_jim_hd VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(rexglue 0.12.0 REQUIRED CONFIG)
rexglue_project(earthworm_jim_hd OUTPUT_DIR generated/default)

# setjmp/longjmp are only called through long-branch veneers, which codegen does
# not see through: tools/patch_setjmp.cmake rewrites those calls after every
# codegen (NOTES.md). setup.ps1 runs it; this runs it in the build's codegen step
# too, so a regenerate during a build never drops the fix. It is idempotent.
add_custom_command(
    OUTPUT "${CMAKE_CURRENT_SOURCE_DIR}/generated/default/codegen.build.stamp"
    APPEND
    COMMAND ${CMAKE_COMMAND} "-DGENERATED=${CMAKE_CURRENT_SOURCE_DIR}/generated/default"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/../tools/patch_setjmp.cmake")

# Hooks and host code. OBJECT, never STATIC: an archive drops the strong hook
# symbols because the generated code already defines the weak ones.
set(EWJ_HOST_SOURCES
    src/settings.cpp
    src/paths.cpp
    src/hooks_input.cpp
    src/hooks_frame.cpp
    src/launcher_link.cpp
    src/shader_prepare.cpp
    src/achievement_chime.cpp
    src/achievements_export.cpp
    src/hotkeys.cpp
    src/cheats.cpp
    src/live_fix.cpp
    src/profile_fix.cpp
    src/dev_window.cpp
    src/imports.cpp
    src/players.cpp
)
add_library(earthworm_jim_hd_common OBJECT ${EWJ_HOST_SOURCES})
rexglue_setup_host_library(earthworm_jim_hd_common)
# SDL3 is the SDK's own (SDL3.dll / libSDL3.so ship with it): the achievement chime's sound on Linux, and hiding the
# window of the shader warm-up (shader_prepare.cpp).
if(TARGET SDL3::SDL3-shared)
  target_link_libraries(earthworm_jim_hd_common PRIVATE SDL3::SDL3-shared)
elseif(TARGET SDL3::SDL3)
  target_link_libraries(earthworm_jim_hd_common PRIVATE SDL3::SDL3)
else()
  message(FATAL_ERROR "The SDK's SDL3 target is missing")
endif()
if(WIN32)
  target_link_libraries(earthworm_jim_hd_common PRIVATE comctl32 dwmapi)  # SetWindowSubclass (shader_prepare.cpp); dev_window.cpp
endif()
target_compile_definitions(earthworm_jim_hd_common PRIVATE EWJ_VERSION="${PROJECT_VERSION}"
  EWJ_DEV_AIDS=$<CONFIG:RelWithDebInfo>)  # test aids (EWJ_DEV_INPUT, EWJ_DUMP_IMAGE) in test builds only

if(WIN32)
  add_executable(earthworm_jim_hd WIN32 src/main.cpp src/game.rc)
else()
  add_executable(earthworm_jim_hd src/main.cpp)
  # Libraries shipped beside the program (AppImage, tarball, RecompLauncher's unpacked folder).
  set_target_properties(earthworm_jim_hd PROPERTIES BUILD_RPATH "$ORIGIN;$ORIGIN/lib" INSTALL_RPATH "$ORIGIN;$ORIGIN/lib")
endif()
# earthworm_jim_hd_game: the launcher is earthworm_jim_hd (launcher/CMakeLists.txt), the name players start.
set_target_properties(earthworm_jim_hd PROPERTIES OUTPUT_NAME earthworm_jim_hd_game)
rexglue_setup_target(earthworm_jim_hd)
target_link_libraries(earthworm_jim_hd PRIVATE earthworm_jim_hd_common)
target_compile_definitions(earthworm_jim_hd PRIVATE EWJ_VERSION="${PROJECT_VERSION}" EWJ_DEV_AIDS=$<CONFIG:RelWithDebInfo>)
string(REPLACE "." "," _ewj_commas "${PROJECT_VERSION}")
if(WIN32)
  set_source_files_properties(src/game.rc PROPERTIES COMPILE_DEFINITIONS "EWJ_VERSION_COMMAS=${_ewj_commas},0")
endif()
