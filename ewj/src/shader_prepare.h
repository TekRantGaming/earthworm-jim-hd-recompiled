#pragma once

#include <cstdint>

namespace ewj {

// Started by the launcher's shader screen (--ewj_prepare_shaders, --ewj_shader_progress).
bool PreparingShaders();

// Before the window opens (OnConfigure, before the command line is applied, so it reads the command line itself):
// in prepare mode every window the game shows is hidden at once. The launcher's shader screen is what players see.
void HideWindowsFromStart();

// Before the renderer opens its storage: deletes another version's shader cache, and a store that no longer
// matches its manifest (damaged or partly missing), so it is built again.
void PrepareShaderCache();

// In prepare mode: plays the built-in warm-up (WarmupScript) and reports progress; the game then exits.
void BeginShaderPreparation();

// Once per guest frame (hooks_frame.cpp).
void OnGuestFrame();

// After the renderer has closed its storage (the app's release step): writes the manifest the launcher and the
// next start check, and in prepare mode reports done.
void FinishShaderCache();

// The controller presses the warm-up plays, "seconds:button;..." (hooks_input.cpp reads it in prepare mode).
const char* WarmupScript();

}  // namespace ewj
