// SPDX-License-Identifier: MIT
// pharos_gui.exe: the GUI entry point.
//
//   pharos_gui.exe                                       the GUI (no arguments, CH02 2.5.1)
//   pharos_gui.exe --gui-self-test <png> [--font-scale <x>]
//                                                        hidden-window self-test; exit 0 pass, 4 fail, 2 usage
//
// PILOT-GAP: the product entry point is src/app/main.cpp (target pharos, CH02 2.1.3), which calls gui_main() for the
// GUI and handles --gui-script and --replay; --gui-self-test is pilot-only and stands in for --gui-script.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#include "gui/app/gui_main.hpp"
#include "gui/app/window.hpp"

int wmain(int argc, wchar_t** argv) {
  if (_set_FMA3_enable(0) != 0) {  // first statement (CH02 Algorithm 2.4)
    std::fputs("E-RES FMA3_DISABLE\n", stderr);
    return 1;
  }
  SetConsoleOutputCP(CP_UTF8);
  sim::gui::GuiLaunch launch;
  std::string error;
  for (int i = 1; i < argc && error.empty(); ++i) {
    const std::wstring a = argv[i];
    const bool value = i + 1 < argc;
    if (a == L"--gui-self-test" && value) {
      launch.self_test = true;
      launch.script_dpi = 96;  // The four-region self-test uses the reference client layout.
      launch.width = 1600;
      launch.height = 900;
      launch.png = sim::gui::utf8_from_wide(argv[++i]);
    } else if (a == L"--font-scale" && value) {
      const double f = std::wcstod(argv[++i], nullptr);
      if (!(f >= 0.75 && f <= 2.0)) error = "--font-scale: 0.75 to 2.0";
      launch.font_scale = f;
    } else {
      error = "unknown or incomplete argument: " + sim::gui::utf8_from_wide(a);
    }
  }
  if (!error.empty()) {
    std::fprintf(stderr, "E-CFG CLI %s\n", error.c_str());
    return 2;
  }
  if (!launch.self_test) {
    DWORD ids[2];
    if (GetConsoleProcessList(ids, 2) == 1) FreeConsole();  // started from Explorer: keep only the window (CH02 2.5.7)
  }
  return sim::gui::gui_main(launch);
}
