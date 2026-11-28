// SPDX-License-Identifier: MIT
// Hidden-window check of the RUN-CONTROL screen (CH13 13.2.4): the shell core with the demo editor and the fake run
// source goes through EMPTY, READY, RUNNING at x10, PAUSED after a step, FINISHED, a rerun with its verdict, ABORTED
// after a confirmed Stop, and READY with the existing-folder question; at each point the screen is drawn alone in the
// window and the frame is written as PNG. The window is created hidden and never
// shown, so it takes no focus from the desktop user (as the shell's self-test).
//
//   pu_gui_runctl_visual <output folder>      exit 0: every state reached and every PNG written; 4 otherwise
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "implot.h"

#include "gui/app/d3d_host.hpp"
#include "gui/app/gui_fonts.hpp"
#include "gui/app/png_writer.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/window.hpp"
#include "gui/model/demo_services.hpp"
#include "gui/model/shell_core.hpp"
#include "gui/panels/runctl/run_control_panel.hpp"

using namespace sim::gui;

namespace {

constexpr int kLogicalW = 500;
constexpr int kLogicalH = 760;
constexpr std::int64_t kFrameUs = 16667;
constexpr int kPhaseFrames = 60 * 60;  // a phase that takes longer than about a minute fails

struct Harness {
  MainWindow window;
  D3dHost host;
  SteadyWallClock clock;
  DemoEditor editor{150000};
  FakeLauncher launcher{[] {
    FakeRunConfig c;
    c.t_end_us = 60'000'000;
    return c;
  }()};
  NoReplay replay;
  Session session;
  std::unique_ptr<ShellCore> core;
  std::unique_ptr<Panel> panel = panels::make_run_control_panel();
  std::filesystem::path out;
  unsigned dpi = 96;
  int failures = 0;
  int written = 0;

  void frame(const std::string& capture = {}) {
    window.pump();
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    core->begin_frame(clock.now_us());
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    const std::string name = std::string(core->strings().tr("panel.run_control.title")) + "###RUN-CONTROL";
    if (ImGui::Begin(name.c_str(), nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                                ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
      PanelContext ctx{core->view(), core->strings(), *core, ScreenId::RUN_CONTROL,
                       static_cast<float>(dpi / 96.0), false};
      panel->draw(ctx);
    }
    ImGui::End();
    core->end_frame();
    ImGui::Render();
    const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};
    host.begin_frame(clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    if (!capture.empty()) {
      std::vector<std::uint8_t> px;
      unsigned w = 0, h = 0;
      const std::filesystem::path file = out / std::filesystem::path(std::u8string(capture.begin(), capture.end()));
      std::string err = "read-back failed";
      if (host.read_back(&px, &w, &h)) err = write_png_bgra(utf8_from_wide(file.wstring()), px, w, h);
      if (err.empty()) {
        ++written;
        std::printf("  wrote %s (%u x %u)\n", capture.c_str(), w, h);
      } else {
        ++failures;
        std::printf("  FAIL %s: %s\n", capture.c_str(), err.c_str());
      }
    }
    host.present(0);
    Sleep(static_cast<DWORD>(kFrameUs / 1000));
  }

  bool until(const char* what, const std::function<bool()>& cond) {
    for (int i = 0; i < kPhaseFrames; ++i) {
      frame();
      if (cond()) return true;
    }
    std::printf("  FAIL: %s not reached (state %s)\n", what, std::string(to_token(core->state())).c_str());
    ++failures;
    return false;
  }
  bool until_state(GuiState s) {
    return until(std::string(to_token(s)).c_str(), [&] { return core->state() == s; });
  }
  // A few frames for the screen to settle, then capture the frame.
  void capture(const std::string& name) {
    for (int i = 0; i < 3; ++i) frame();
    frame("runctl_" + name + "_en.png");
  }
  sim::Time t_last() const { return core->view().head != nullptr ? core->view().head->t_us : -1; }
};

int run(const std::filesystem::path& out_dir) {
  Harness h;
  h.out = out_dir;
  std::error_code ec;
  std::filesystem::create_directories(out_dir, ec);
  enable_per_monitor_dpi();
  if (!h.window.create(L"PHAROS RUN-CONTROL check", kLogicalW, kLogicalH, false) || !h.host.create(h.window.hwnd())) {
    std::puts("FAIL: window or Direct3D 11 device");
    return 4;
  }
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImPlot::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  ImFont* font = build_screen_font(load_font_resource(kResBaseFont), load_font_resource(kResHangulFont));
  if (font == nullptr) {
    std::puts("FAIL: screen font");
    return 4;
  }
  io.FontDefault = font;
  h.dpi = h.window.dpi();
  apply_style(h.dpi, 1.0, Theme::DARK);
  ImGui_ImplWin32_Init(h.window.hwnd());
  ImGui_ImplDX11_Init(h.host.device(), h.host.context());
  h.editor.set_out_root(h.session.out_root);
  h.core = std::make_unique<ShellCore>(h.clock, h.editor, h.launcher, h.replay, h.session);

  std::puts("RUN-CONTROL visual check");
  h.capture("01_empty");
  UserEventArgs open;
  open.path = "scenarios/demo.toml";
  h.core->raise(GuiEvent::OPEN_SCENARIO, open);
  if (h.until_state(GuiState::READY)) h.capture("02_ready");

  h.core->set_speed(10000);
  h.core->raise(GuiEvent::START, {});
  if (h.until_state(GuiState::RUNNING) && h.until("t >= 8 s", [&] { return h.t_last() >= 8'000'000; })) {
    h.capture("03_running");
  }
  h.core->raise(GuiEvent::PAUSE, {});
  h.until("PAUSED header", [&] {
    return h.core->view().head != nullptr && h.core->view().head->run_state == RunState::PAUSED;
  });
  UserEventArgs look;
  look.filter = StepFilter::ANY;
  h.core->raise(GuiEvent::STEP_LOOK, look);
  h.frame();
  if (h.until_state(GuiState::PAUSED)) h.capture("04_paused");

  h.core->set_speed(0);
  h.core->raise(GuiEvent::RESUME, {});
  if (h.until_state(GuiState::FINISHED)) h.capture("05_finished");

  UserEventArgs rerun;
  rerun.choice = UserEventArgs::StartChoice::OVERWRITE;
  h.core->set_speed(100000);
  h.core->raise(GuiEvent::RERUN_SAME, rerun);  // applied at the end of the next frame, so FINISHED is the rerun's
  if (h.until_state(GuiState::FINISHED)) h.capture("06_rerun");

  h.core->raise(GuiEvent::NEXT_SEED, {});
  h.core->set_speed(10000);
  if (h.until_state(GuiState::READY)) {
    h.core->raise(GuiEvent::START, {});
    if (h.until_state(GuiState::RUNNING) && h.until("t >= 5 s", [&] { return h.t_last() >= 5'000'000; })) {
      UserEventArgs stop;
      stop.confirm = UserEventArgs::Answer::YES;
      h.core->raise(GuiEvent::STOP, stop);
      if (h.until_state(GuiState::ABORTED)) h.capture("07_aborted");
    }
  }

  h.core->raise(GuiEvent::BACK_TO_EDIT, {});
  if (h.until_state(GuiState::READY)) {
    h.core->raise(GuiEvent::START, {});  // same (M, rho) again: the fake launcher reports OUTPUT_EXISTS
    if (h.until("existing-folder question", [&] { return h.core->dialog().has_value(); })) h.capture("08_folder_exists");
    h.core->answer_dialog(false);
  }
  h.frame();

  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImPlot::DestroyContext();
  ImGui::DestroyContext();
  h.core->session().reset();
  const bool ok = h.failures == 0 && h.written == 8;
  std::printf("%s: %d PNG written, %d failures, window never shown: %s\n", ok ? "PASS" : "FAIL", h.written,
              h.failures, h.window.visible() ? "no" : "yes");
  return ok && !h.window.visible() ? 0 : 4;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (_set_FMA3_enable(0) != 0) return 1;
  SetConsoleOutputCP(CP_UTF8);
  if (argc != 2) {
    std::fputs("usage: pu_gui_runctl_visual <output folder>\n", stderr);
    return 2;
  }
  const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
  const int rc = run(std::filesystem::path(argv[1]));
  if (com) CoUninitialize();
  return rc;
}
