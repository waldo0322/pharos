// SPDX-License-Identifier: MIT
#include "gui/app/gui_main.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi.h>
#include <objbase.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <vector>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "implot.h"

#include "app/platform/platform.hpp"
#include "gui/app/d3d_host.hpp"
#include "gui/app/gui_fonts.hpp"
#include "gui/app/png_writer.hpp"
#include "gui/app/self_test.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/window.hpp"
#include "gui/model/demo_services.hpp"
#include "gui/model/shell_core.hpp"

namespace sim::gui {

namespace {

constexpr std::int64_t kHiddenFramePeriodUs = 16667;  // the hidden window has no vsync: pace frames here (13.3b.9)

struct ComScope {
  ComScope() : ok(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {}
  ~ComScope() {
    if (ok) CoUninitialize();
  }
  bool ok;
};

std::filesystem::path path_from_utf8(const std::string& s) { return std::filesystem::path(wide_from_utf8(s)); }

class ShellSelfTestScript final : public IGuiScript {
 public:
  explicit ShellSelfTestScript(std::string png) : png_(std::move(png)) {}
  void before_draw(ShellCore& core) override { test_.before_draw(core); }
  std::string after_draw(ShellCore& core, const ShellUi& ui, ImFont* font) override {
    if (!test_.after_draw(core, ui, font)) return {};
    return png_.empty() ? std::string("-") : png_;
  }
  void captured(const std::string&, const std::string& error) override { test_.captured(error); }
  bool done() const override { return test_.done(); }
  int report(const ShellCore& core, const ShellUi& ui, bool window_never_shown, bool session_first_run_ok,
             const std::string& session_detail) override {
    return test_.report(core, ui, window_never_shown, session_first_run_ok, session_detail);
  }

 private:
  SelfTest test_;
  std::string png_;
};

}  // namespace

int gui_main(const GuiLaunch& launch) {
  const ComScope com;
  enable_per_monitor_dpi();
  std::unique_ptr<ShellSelfTestScript> shell_test =
      launch.self_test ? std::make_unique<ShellSelfTestScript>(launch.png) : nullptr;
  IGuiScript* script = shell_test ? shell_test.get() : launch.script;
  const bool hidden = script != nullptr;

  // <install_root>/gui/ holds layout.ini and session.toml (13.1.5); a script uses a fresh folder of its own. The root
  // is the executable's (platform::deploy_root, the one lookup of every product executable).
  std::filesystem::path install_root = platform::deploy_root();
  if (install_root.empty()) install_root = L".";
  std::filesystem::path gui_dir = install_root / L"gui";
  if (launch.self_test) {
    const std::filesystem::path png = path_from_utf8(launch.png);
    gui_dir = png.parent_path() / (png.stem().wstring() + L"_gui");
  } else if (script != nullptr) {
    gui_dir = path_from_utf8(launch.script_dir) / L"gui";
  }
  std::error_code ec;
  std::filesystem::create_directories(gui_dir, ec);
  const std::filesystem::path session_path = gui_dir / L"session.toml";
  for (int attempt = 0; hidden && !launch.resume_script_session && attempt < 10 && std::filesystem::exists(session_path, ec); ++attempt) {
    std::filesystem::remove(session_path, ec);  // first run: no session file (an indexer may hold it a moment)
    if (std::filesystem::exists(session_path, ec)) Sleep(20);
  }

  SessionLoad loaded = load_session_file(session_path);
  if (launch.font_scale) loaded.session.font_scale = std::min(2.0, static_cast<double>(*launch.font_scale));
  if (launch.out_root) loaded.session.out_root = *launch.out_root;
  bool session_ok = true;
  std::string session_detail;
  if (loaded.rewrite) {
    const std::string err = save_session_file(session_path, loaded.session);
    if (hidden) {  // 13.6.2: defaults, a new file that reads back the same
      const SessionLoad back = load_session_file(session_path);
      session_ok = err.empty() && !loaded.found && back.found &&
                   back.problems.empty() && back.session == loaded.session;
      session_detail = err.empty() ? "session.toml written" : err;
    }
  }

  MainWindow window;
  const auto scripted_dpi = hidden ? launch.script_dpi : std::nullopt;
  if (!window.create(L"PHAROS", launch.width, launch.height, !hidden, scripted_dpi.has_value())) {
    std::fputs("E-RES WINDOW_CREATE\n", stderr);
    return 1;
  }
  D3dHost host;
  if (!host.create(window.hwnd())) {
    std::fputs("E-RES D3D11_DEVICE\n", stderr);
    return 1;
  }

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImPlot::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable;  // 13.3.6, 13.2.0
  io.LogFilename = nullptr;  // no hidden files in the working folder (13.1.5)
  const std::string ini_path = utf8_from_wide((gui_dir / L"layout.ini").wstring());
  io.IniFilename = hidden ? nullptr : ini_path.c_str();
  ImFont* font = build_screen_font(load_font_resource(kResBaseFont), load_font_resource(kResHangulFont));
  if (font == nullptr) {
    std::fputs("E-RES GUI_FONTS\n", stderr);
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
    return 1;
  }
  io.FontDefault = font;
  unsigned dpi = scripted_dpi.value_or(window.dpi());
  apply_style(dpi, loaded.session.font_scale, loaded.session.theme);
  ImGui_ImplWin32_Init(window.hwnd());
  ImGui_ImplDX11_Init(host.device(), host.context());

  // Services: the caller's set (the editor and run_one on the engine thread), else the demo set.
  SteadyWallClock clock;
  std::unique_ptr<IGuiServices> services =
      launch.services ? launch.services(loaded.session)
                      : std::make_unique<DemoServices>(loaded.session.validate_debounce_us, loaded.session.out_root);
  auto core = std::make_unique<ShellCore>(clock, services->editor(), services->launcher(), services->replay(),
                                          loaded.session);
  services->attach(*core);
  core->set_stand_in_services(services->stand_ins());
  for (const std::string& p : loaded.problems) core->notice(core->strings().fmt("status.session_problem", {{"text", p}}));
  const bool layout_saved = !hidden && std::filesystem::exists(gui_dir / L"layout.ini", ec);
  ShellUi ui(*core, window.hwnd(), hidden, layout_saved);
  if (script) {
    ui.script_explorer = launch.script_explorer;
    ui.results_picker = [script] { return script->pick_results_folder(); };
    ui.save_picker = [script] { return script->pick_scenario_destination(); };
  }

  std::int64_t next_frame = clock.now_us() + kHiddenFramePeriodUs;
  bool occluded = false;
  unsigned startup_layout_passes = 0;
  bool ever_visible = window.visible();
  bool ever_foreground = GetForegroundWindow() == window.hwnd();
  const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};

  for (;;) {
    if (!window.pump() || window.events().destroyed) break;
    if (window.events().close_requested) {
      window.events().close_requested = false;
      core->request_exit();
    }
    if (core->quit() && (script == nullptr || script->done())) break;
    if (!hidden && occluded && host.present(0) == DXGI_STATUS_OCCLUDED) {
      Sleep(10);  // nothing to draw: keep taking snapshots so the engine never waits on the render thread
      core->begin_frame(clock.now_us());
      core->end_frame();
      continue;
    }
    occluded = false;
    if (window.events().new_dpi != 0) {
      dpi = scripted_dpi.value_or(window.events().new_dpi);
      window.events().new_dpi = 0;
      apply_style(dpi, core->session_file().font_scale, core->session_file().theme);
    }
    if (window.events().resize_w != 0 && window.events().resize_h != 0) {
      host.resize(window.events().resize_w, window.events().resize_h);
      window.events().resize_w = window.events().resize_h = 0;
    }

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    core->begin_frame(clock.now_us(), startup_layout_passes == 0);  // 13.3b.10 frame order, then the services
    if (script != nullptr) script->before_draw(*core);
    const auto drawn_state = core->view().state;
    ui.draw(dpi);
    // Docking measures newly opened panes in a hidden frame. Preserve the
    // displayed buffer until the new workspace has something to present.
    const auto& slots = ui.report().visible_slots;
    const bool measuring_run = core->view().state == GuiState::STARTING &&
        (drawn_state != GuiState::STARTING || (ui.workspace() == Workspace::Run && !slots[4]));
    const bool measuring_replay = core->view().state == GuiState::REPLAY &&
        std::none_of(slots.begin(), slots.end(), [](bool visible) { return visible; });
    const bool measuring = (measuring_run || (ui.workspace() == Workspace::Run && measuring_replay)) && startup_layout_passes < 3;
    // A queued close or replacement can release the tables the capture hook reads.
    const std::string capture = script && !measuring ? script->after_draw(*core, ui, font) : std::string();
    core->end_frame();
    if (measuring) {
      ++startup_layout_passes;
      ImGui::EndFrame();
      continue;
    }
    startup_layout_passes = 0;
    ImGui::Render();
    host.begin_frame(clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    if (!capture.empty()) {
      std::string err;
      if (capture != "-") {
        std::vector<std::uint8_t> pixels;
        unsigned w = 0;
        unsigned h = 0;
        err = host.read_back(&pixels, &w, &h) ? write_png_bgra(capture, pixels, w, h) : "back buffer read-back failed";
      }
      script->captured(capture, err);
    }

    const HRESULT hr = host.present(hidden ? 0u : 1u);  // vsync for the visible window
    if (hr == DXGI_STATUS_OCCLUDED) occluded = true;
    if (hidden) {  // 13.3b.9: the hidden window has no vertical synchronization; frames 16 667 us apart
      const std::int64_t wait = next_frame - clock.now_us();
      if (wait > 0) Sleep(static_cast<DWORD>(wait / 1000));
      next_frame += kHiddenFramePeriodUs;
      ever_visible = ever_visible || window.visible();
      ever_foreground = ever_foreground || GetForegroundWindow() == window.hwnd();
    }

    if (ui.style_changed()) apply_style(dpi, core->session_file().font_scale, core->session_file().theme);
    const bool out_root_changed = core->take_session_changed();  // RUN-CONTROL, the existing-folder question
    if (ui.session_changed() || out_root_changed || (core->session_file().recent_files != loaded.session.recent_files)) {
      loaded.session = core->session_file();
      const std::string err = save_session_file(session_path, loaded.session);
      if (!err.empty()) core->notice(core->strings().fmt("status.session_not_written", {{"text", err}}));
    }
    if (script != nullptr && script->done() && !core->quit()) break;  // a failed script ends the run
  }

  int rc = 0;
  if (script != nullptr) rc = script->report(*core, ui, !ever_visible && !ever_foreground, session_ok, session_detail);
  core->session().reset();  // joins a running engine (STOP first)
  core.reset();
  services.reset();         // after the shell: the editor's worker thread stops here
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImPlot::DestroyContext();
  ImGui::DestroyContext();
  host.destroy();
  window.destroy();
  return rc;
}

}  // namespace sim::gui
