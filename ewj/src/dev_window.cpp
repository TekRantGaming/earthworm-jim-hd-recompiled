// Test aid (test builds only): EWJ_DEV_OFFSCREEN keeps the game's window out of the way of whoever uses the PC while
// a test runs. The window is never activated and stays off the taskbar, and it is either placed far off every
// monitor (1) or cloaked by the compositor where it is (2: invisible, but still drawn, so PrintWindow can read it).
// Ignored unless the variable is set.

#include "dev_window.h"

#include <cstdlib>

#if defined(_WIN32) && EWJ_DEV_AIDS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>

namespace ewj {
namespace {

HHOOK g_hook = nullptr;
bool g_cloak = false;
constexpr int kOffscreen = -32000 + 4000;  // well past any monitor, still a valid position

LRESULT CALLBACK KeepAway(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR) {
  if (msg == WM_WINDOWPOSCHANGING && !g_cloak) {
    auto* pos = reinterpret_cast<WINDOWPOS*>(lparam);
    pos->flags |= SWP_NOACTIVATE;
    pos->flags &= ~UINT(SWP_NOMOVE);
    pos->x = kOffscreen;
    pos->y = kOffscreen;
  } else if (msg == WM_WINDOWPOSCHANGING) {
    reinterpret_cast<WINDOWPOS*>(lparam)->flags |= SWP_NOACTIVATE | SWP_NOZORDER;
  } else if (msg == WM_MOUSEACTIVATE) {
    return MA_NOACTIVATE;
  }
  return DefSubclassProc(hwnd, msg, wparam, lparam);
}

LRESULT CALLBACK OnCbt(int code, WPARAM wparam, LPARAM lparam) {
  if (code == HCBT_CREATEWND) {
    auto* create = reinterpret_cast<CBT_CREATEWNDW*>(lparam);
    if (create && create->lpcs && !(create->lpcs->style & WS_CHILD) && create->lpcs->hwndParent != HWND_MESSAGE) {
      create->lpcs->dwExStyle |= WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
      create->lpcs->dwExStyle &= ~DWORD(WS_EX_APPWINDOW);
      if (g_cloak) {
        const BOOL on = TRUE;
        DwmSetWindowAttribute(reinterpret_cast<HWND>(wparam), DWMWA_CLOAK, &on, sizeof(on));
      } else {
        create->lpcs->x = kOffscreen;
        create->lpcs->y = kOffscreen;
      }
      SetWindowSubclass(reinterpret_cast<HWND>(wparam), KeepAway, 2, 0);
    }
  } else if (code == HCBT_ACTIVATE || code == HCBT_SETFOCUS) {
    return 1;  // never take the foreground or the keyboard from the person at the PC
  }
  return CallNextHookEx(g_hook, code, wparam, lparam);
}

}  // namespace

void KeepWindowsOffscreenForTests() {
  const char* env = std::getenv("EWJ_DEV_OFFSCREEN");
  if (!env || (*env != '1' && *env != '2') || g_hook) return;
  g_cloak = *env == '2';
  g_hook = SetWindowsHookExW(WH_CBT, OnCbt, nullptr, GetCurrentThreadId());
}

}  // namespace ewj
#else
namespace ewj {
void KeepWindowsOffscreenForTests() {}
}  // namespace ewj
#endif
