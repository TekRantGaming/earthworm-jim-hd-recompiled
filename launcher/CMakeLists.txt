# Earthworm Jim HD's launcher: TRG Launcher 3.0 (one game), portable, with RecompLauncher's --prepare and --play.
cmake_minimum_required(VERSION 3.20)
project(ewj_launcher VERSION 2.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(TRG_LAUNCHER_STANDALONE ON CACHE BOOL "" FORCE)
set(TRG_LAUNCHER_2 ON CACHE BOOL "" FORCE)
set(TRG_LAUNCHER_3 ON CACHE BOOL "" FORCE)
set(TRG_LAUNCHER_BUILD_DEMO OFF CACHE BOOL "" FORCE)
set(TRG_LAUNCHER2_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(TRG_LAUNCHER3_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
# SDL2 stays inside the launcher (TRG_LAUNCHER_SDL2_SHARED off): a DLL of our own would be one more unsigned binary
# for Smart App Control, and Defender scored the build with SDL2.dll worse, not better.
set(TRG_LAUNCHER_SDL2_SHARED OFF CACHE BOOL "" FORCE)
# Only the SDL the launcher uses (video, events, game controllers, audio playback): what it never calls is left out
# rather than linked in, so the exe carries no power, haptic, sensor, locale, URL or Direct3D renderer code.
foreach(_off SDL_HAPTIC SDL_POWER SDL_SENSOR SDL_LOCALE SDL_MISC SDL_RENDER SDL_RENDER_D3D SDL_FILESYSTEM)
  set(${_off} OFF CACHE BOOL "" FORCE)
endforeach()
# Built like ordinary release software, which machine learning antivirus scores compare against: Control Flow Guard
# and CET shadow stacks, a PE checksum, and a CodeView debug record naming the PDB (the PDB itself is not shipped).
if(MSVC)
  add_compile_options(/guard:cf /Zi)
  add_link_options(/guard:cf /CETCOMPAT /RELEASE /DEBUG /OPT:REF /OPT:ICF /PDBALTPATH:%_PDB%)
  # Optimised for size (/O1) rather than speed (/O2): the /O2 build of v2.0.0 was flagged by one machine learning
  # scanner (SecureAge, "obfuscated") and the /O1 build of the same code was clean. The launcher is not speed bound.
  set(CMAKE_C_FLAGS_RELEASE "/O1 /Ob1 /DNDEBUG" CACHE STRING "" FORCE)
  set(CMAKE_CXX_FLAGS_RELEASE "/O1 /Ob1 /DNDEBUG" CACHE STRING "" FORCE)
endif()
add_subdirectory(../third_party/trg-launcher trg-launcher)

string(REPLACE "." "," _commas "${PROJECT_VERSION}")
if(WIN32)
  add_executable(earthworm_jim_hd_launcher WIN32 src/project.cpp src/launcher.rc src/launcher.manifest)
else()
  add_executable(earthworm_jim_hd_launcher src/project.cpp)
endif()
target_link_libraries(earthworm_jim_hd_launcher PRIVATE trg::launcher3)
if(WIN32)
  target_link_libraries(earthworm_jim_hd_launcher PRIVATE shell32 ole32)  # v0.9.x's Documents folder (project.cpp)
endif()
# The launcher is the program players start: earthworm_jim_hd(.exe), the name v0.9.x had, so v0.9.x's updater finds it
# (it copies the program files beside earthworm_jim_hd.exe in the new zip, then restarts it) and players' shortcuts
# keep working. The game is earthworm_jim_hd_game (ewj/CMakeLists.txt), which the launcher then downloads.
set_target_properties(earthworm_jim_hd_launcher PROPERTIES OUTPUT_NAME earthworm_jim_hd)
target_compile_definitions(earthworm_jim_hd_launcher PRIVATE PROJECT_VERSION="${PROJECT_VERSION}"
  PROJECT_VERSION_COMMAS=${_commas},0)
if(MSVC)
  target_compile_options(earthworm_jim_hd_launcher PRIVATE /W4 /utf-8 /permissive-)
  target_link_options(earthworm_jim_hd_launcher PRIVATE /ENTRY:mainCRTStartup)
endif()
