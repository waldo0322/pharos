// SPDX-License-Identifier: MIT
#include "gui/app/window.hpp"

#include "gui/app/gui_fonts.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "imgui.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace sim::gui {

namespace {

constexpr const wchar_t* kClassName = L"PharosMainWindow";

LRESULT WINAPI wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
  if (ImGui::GetCurrentContext() != nullptr && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wparam, lparam)) return 1;
  auto* ev = reinterpret_cast<WindowEvents*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  switch (msg) {
    case WM_SIZE:
      if (ev != nullptr && wparam != SIZE_MINIMIZED) {
        ev->resize_w = LOWORD(lparam);
        ev->resize_h = HIWORD(lparam);
      }
      return 0;
    case WM_DPICHANGED: {  // per-monitor DPI: take the suggested rectangle, rescale on the next frame
      if (ev != nullptr) ev->new_dpi = HIWORD(wparam);
      const RECT* r = reinterpret_cast<const RECT*>(lparam);
      SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }
    case WM_SYSCOMMAND:
      if ((wparam & 0xFFF0) == SC_KEYMENU) return 0;  // Alt alone does not open the system menu
      break;
    case WM_CLOSE:
      if (ev != nullptr) ev->close_requested = true;
      return 0;
    case WM_DESTROY:
      if (ev != nullptr) ev->destroyed = true;
      PostQuitMessage(0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wparam, lparam);
}

}  // namespace

void enable_per_monitor_dpi() {
  if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) ImGui_ImplWin32_EnableDpiAwareness();
}

std::string utf8_from_wide(const std::wstring& w) {
  if (w.empty()) return {};
  const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<std::size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}

std::wstring wide_from_utf8(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

MainWindow::~MainWindow() { destroy(); }

bool MainWindow::create(const wchar_t* title, int logical_w, int logical_h, bool visible, bool pixel_size) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.style = CS_CLASSDC;
  wc.lpfnWndProc = wnd_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(kResAppIcon));  // null without the resource: the system icon
  wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512) /* IDC_ARROW */);
  wc.lpszClassName = kClassName;
  class_registered_ = RegisterClassExW(&wc) != 0;
  const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
  const auto dpi0 = static_cast<int>(ImGui_ImplWin32_GetDpiScaleForMonitor(primary) * 96.0f + 0.5f);
  RECT rc{0, 0, pixel_size ? logical_w : MulDiv(logical_w, dpi0, 96),
                pixel_size ? logical_h : MulDiv(logical_h, dpi0, 96)};
  AdjustWindowRectExForDpi(&rc, WS_OVERLAPPEDWINDOW, FALSE, 0, static_cast<UINT>(dpi0));
  hwnd_ = CreateWindowExW(0, kClassName, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                          rc.bottom - rc.top, nullptr, nullptr, wc.hInstance, nullptr);
  if (hwnd_ == nullptr) return false;
  SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&events_));
  if (visible) {
    ShowWindow(hwnd_, SW_SHOWDEFAULT);
    UpdateWindow(hwnd_);
  }
  return true;
}

void MainWindow::destroy() {
  if (hwnd_ != nullptr) {
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
  }
  if (class_registered_) {
    UnregisterClassW(kClassName, GetModuleHandleW(nullptr));
    class_registered_ = false;
  }
}

unsigned MainWindow::dpi() const noexcept { return hwnd_ != nullptr ? GetDpiForWindow(hwnd_) : 96u; }

bool MainWindow::visible() const noexcept { return hwnd_ != nullptr && IsWindowVisible(hwnd_) != FALSE; }

bool MainWindow::pump() {
  MSG msg;
  bool alive = true;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
    if (msg.message == WM_QUIT) alive = false;
  }
  return alive;
}

}  // namespace sim::gui
