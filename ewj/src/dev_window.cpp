// Test aid (test builds only): EWJ_DEV_OFFSCREEN keeps the game's window out of the way of whoever uses the PC while
// a test runs. The window is never activated, never raised and stays off the taskbar; it is placed far off every
// monitor (1), and also cloaked by the compositor (2: invisible, but still drawn, so PrintWindow can read it).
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
DWORD g_main_thread = 0;
constexpr int kOffscreen = -32000 + 4000;  // well past any monitor, still a valid position

void Cloak(HWND hwnd) {
  const BOOL on = TRUE;
  DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &on, sizeof(on));
}

// Both ways at once: cloaked (when asked) and placed far off every monitor, so a window stays out of sight even if
// one of them does not take; never activated, never raised.
LRESULT CALLBACK KeepAway(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam, UINT_PTR, DWORD_PTR) {
  if (msg == WM_WINDOWPOSCHANGING) {
    auto* pos = reinterpret_cast<WINDOWPOS*>(lparam);
    pos->flags |= SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER;
    pos->flags &= ~UINT(SWP_NOMOVE);
    pos->x = kOffscreen;
    pos->y = kOffscreen;
    if (g_cloak && (pos->flags & SWP_SHOWWINDOW)) Cloak(hwnd);
  } else if (msg == WM_SHOWWINDOW && wparam && g_cloak) {
    Cloak(hwnd);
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
      create->lpcs->dwExStyle &= ~DWORD(WS_EX_APPWINDOW | WS_EX_TOPMOST);
      create->lpcs->x = kOffscreen;
      create->lpcs->y = kOffscreen;
      if (g_cloak) Cloak(reinterpret_cast<HWND>(wparam));
      SetWindowSubclass(reinterpret_cast<HWND>(wparam), KeepAway, 2, 0);
    }
  } else if (code == HCBT_ACTIVATE || code == HCBT_SETFOCUS || code == HCBT_MINMAX) {
    return 1;  // never take the foreground or the keyboard from the person at the PC, never maximise
  }
  return CallNextHookEx(g_hook, code, wparam, lparam);
}

// Windows made on other threads (the hook above covers the thread that makes the game's window): hidden as they
// show, by a thread watching this process's window events.
void CALLBACK OnShow(HWINEVENTHOOK, DWORD, HWND hwnd, LONG object, LONG, DWORD thread, DWORD) {
  if (object != OBJID_WINDOW || !hwnd || GetAncestor(hwnd, GA_ROOT) != hwnd) return;
  if (thread == g_main_thread) return;  // the CBT hook has it
  if (g_cloak) Cloak(hwnd);
  SetWindowPos(hwnd, nullptr, kOffscreen, kOffscreen, 0, 0,
               SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

DWORD WINAPI WatchWindows(void*) {
  SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_SHOW, nullptr, OnShow, GetCurrentProcessId(), 0,
                  WINEVENT_OUTOFCONTEXT);
  MSG msg;
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) DispatchMessageW(&msg);
  return 0;
}

}  // namespace

void KeepWindowsOffscreenForTests() {
  const char* env = std::getenv("EWJ_DEV_OFFSCREEN");
  if (!env || (*env != '1' && *env != '2') || g_hook) return;
  g_cloak = *env == '2';
  g_main_thread = GetCurrentThreadId();
  g_hook = SetWindowsHookExW(WH_CBT, OnCbt, nullptr, g_main_thread);
  if (HANDLE t = CreateThread(nullptr, 0, WatchWindows, nullptr, 0, nullptr)) CloseHandle(t);
}

}  // namespace ewj
#elif EWJ_DEV_AIDS
// Linux: the window is hidden whenever it shows, as the shader warm-up's is (the renderer keeps drawing into it, and
// dev_shots.cpp reads the frames from guest memory).
#include <SDL3/SDL.h>

namespace ewj {
namespace {
bool SDLCALL HideWhenShown(void*, SDL_Event* event) {
  if (event->type == SDL_EVENT_WINDOW_SHOWN)
    if (SDL_Window* window = SDL_GetWindowFromID(event->window.windowID)) SDL_HideWindow(window);
  return true;
}
}  // namespace

void KeepWindowsOffscreenForTests() {
  const char* env = std::getenv("EWJ_DEV_OFFSCREEN");
  if (!env || (*env != '1' && *env != '2')) return;
  SDL_AddEventWatch(HideWhenShown, nullptr);
}
}  // namespace ewj
#else
namespace ewj {
void KeepWindowsOffscreenForTests() {}
}  // namespace ewj
#endif
