// SPDX-License-Identifier: MIT
// GUI entry of CH02 Algorithm 2.4 (GUI_MAIN): window, Direct3D 11, Dear ImGui docking and ImPlot, fonts, per-monitor
// DPI, session.toml and layout.ini under <install_root>/gui/, the services of the window, the frame loop with the
// 13.3b.10 order.
//
// The services come from the caller: the program on the engine passes the factory of app::GuiEngineServices
// (app/run_launcher.hpp: scenario editor, run launcher on run_one); without a factory the window runs the demo set
// (demo editor, fake run source), which the pilot program pharos_gui and the shell's self-test use.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

struct ImFont;

namespace sim::gui {

class IGuiServices;
class ShellCore;
class ShellUi;
struct Session;

// A script that drives the shell in a hidden window, one frame at a time (never shown, never takes the focus): the
// shell's self-test and the engine self-test of unit gui_engine. It stands in for --gui-script (13.3b.9) until the
// script runner exists.
class IGuiScript {
 public:
  virtual ~IGuiScript() = default;
  virtual void before_draw(ShellCore& core) = 0;   // raises this frame's events
  // After the screens of the frame were drawn: a non-empty UTF-8 path asks for this frame as a PNG file.
  virtual std::string after_draw(ShellCore& core, const ShellUi& ui, ImFont* font) = 0;
  virtual void captured(const std::string& png, const std::string& error) = 0;   // error empty: written
  virtual bool done() const = 0;
  // Return a script-selected destination from the corresponding native picker.
  virtual std::optional<std::string> pick_scenario_destination() { return {}; }
  virtual std::optional<std::string> pick_results_folder() { return {}; }
  // Prints the checks; returns the process exit code (0 pass, 4 fail).
  virtual int report(const ShellCore& core, const ShellUi& ui, bool window_never_shown, bool session_first_run_ok,
                     const std::string& session_detail) = 0;
};

using GuiServicesFactory = std::function<std::unique_ptr<IGuiServices>(const Session&)>;

struct GuiLaunch {
  // The shell's self-test: hidden window, a fixed script through the shell with the demo services and the fake run
  // source, one frame written to png, machine checks; exit 0 pass, 4 fail.
  bool self_test = false;
  std::string png;                    // UTF-8
  std::optional<double> font_scale;   // overrides session.font_scale
  // The services of the window; empty: the demo set.
  GuiServicesFactory services;
  // A caller's script (hidden window as for the self-test); script_dir (UTF-8) holds its fresh gui/ folder.
  IGuiScript* script = nullptr;
  std::string script_dir;
  bool script_explorer = false;  // Open the actual Windows folder for an explicit native acceptance check.
  std::optional<std::string> out_root;   // overrides session.out_root (scripts)
  bool resume_script_session = false;     // reopen the same isolated preferences in a later test process
  std::optional<unsigned> script_dpi;    // hidden captures at a fixed pixel size and render DPI
  int width = 1280;                      // initial client size in 96-DPI pixels
  int height = 760;
};

int gui_main(const GuiLaunch& launch);

}  // namespace sim::gui
