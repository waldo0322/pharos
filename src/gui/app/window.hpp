// SPDX-License-Identifier: MIT
// The main window (CH13 13.1.2, 13.1.5): one Win32 window, per-monitor DPI v2, its pending events kept in the window's
// GWLP_USERDATA (CH02 2.4.6: no mutable namespace-scope state in sim_* code). A hidden window is created without
// WS_VISIBLE and never shown, so it takes no focus from the desktop user (self-test, 13.3b.9 hidden_window).
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <string>

struct HWND__;

namespace sim::gui {

struct WindowEvents {
  unsigned resize_w = 0;
  unsigned resize_h = 0;
  unsigned new_dpi = 0;
  bool close_requested = false;  // WM_CLOSE: the shell decides (13.3a.2 exit rules)
  bool destroyed = false;
};

class MainWindow {
 public:
  MainWindow() = default;
  ~MainWindow();
  MainWindow(const MainWindow&) = delete;
  MainWindow& operator=(const MainWindow&) = delete;

  // Logical size in 96-DPI pixels; the window is scaled for the primary monitor's DPI.
  bool create(const wchar_t* title, int logical_w, int logical_h, bool visible, bool pixel_size = false);
  void destroy();
  HWND__* hwnd() const noexcept { return hwnd_; }
  unsigned dpi() const noexcept;
  WindowEvents& events() noexcept { return events_; }
  // Pumps the Win32 messages; false when WM_QUIT arrived.
  bool pump();
  bool visible() const noexcept;

 private:
  HWND__* hwnd_ = nullptr;
  WindowEvents events_;
  bool class_registered_ = false;
};

// Per-monitor DPI v2 for the process (13.1.5); call before the first window.
void enable_per_monitor_dpi();
std::string utf8_from_wide(const std::wstring& w);
std::wstring wide_from_utf8(const std::string& s);
// <install_root> (13.1.5) is platform::deploy_root() (app/platform/platform.hpp), the one root lookup of every
// product executable.

}  // namespace sim::gui
