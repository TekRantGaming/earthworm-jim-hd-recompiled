#pragma once

namespace ewj {

// Test aid (test builds only): with EWJ_DEV_OFFSCREEN=1 the game's windows open off screen, never activated and off
// the taskbar (dev_window.cpp). Call before the window is created.
void KeepWindowsOffscreenForTests();

}  // namespace ewj
