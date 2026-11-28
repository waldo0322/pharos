// SPDX-License-Identifier: MIT
// Visual check of the RESOURCES screen (CH13 13.2.9): a hidden window (created without WS_VISIBLE and never shown, so
// it takes no focus from the desktop user), the screen drawn alone in a full-size window with the shell's style and
// fonts over (a) the synthetic demo run at a few times, (b) the same run FINISHED with its summary.csv, in the
// operator and the analyst view, and (c) the shell's fake run source paused at 12 s, in English, each frame
// written as a PNG. Machine checks: every PNG is written and is not blank, and the window was never shown.
//
//   pu_gui_resources_visual <output folder>      exit 0 pass, 4 a check failed, 2 usage, 1 no window or device
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

#include <cfloat>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "implot.h"

#include "gui/app/d3d_host.hpp"
#include "gui/app/gui_fonts.hpp"
#include "gui/app/panel.hpp"
#include "gui/app/png_writer.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/window.hpp"
#include "gui/model/engine_session.hpp"
#include "gui/model/fake_run.hpp"
#include "gui/model/shell_actions.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/resources/resources_panel.hpp"
#include "gui/wall_clock.hpp"
#include "unit/gui_resources/scene.hpp"

namespace {

using namespace sim::gui;
using sim::Time;
using sim::TrackId;

constexpr int kLogicalW = 1100;
constexpr int kLogicalH = 1250;

struct ComScope {
  ComScope() : ok(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {}
  ~ComScope() {
    if (ok) CoUninitialize();
  }
  bool ok;
};

struct Actions final : ShellActions {
  void raise(GuiEvent, const UserEventArgs&) override {}
  void set_speed(std::int64_t) override {}
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<TrackId>, std::vector<std::int64_t>) override {}
  void open_screen(ScreenId) override {}
  void copy_text(std::string s) override { copied = std::move(s); }
  std::string copied;
};

class Harness {
 public:
  bool init() {
    enable_per_monitor_dpi();
    if (!window_.create(L"PHAROS RESOURCES visual check", kLogicalW, kLogicalH, false)) return false;
    if (!host_.create(window_.hwnd())) return false;
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    ImFont* font = build_screen_font(load_font_resource(kResBaseFont), load_font_resource(kResHangulFont));
    if (font == nullptr) return false;
    io.FontDefault = font;
    dpi_ = window_.dpi();
    apply_style(dpi_, 1.0, Theme::DARK);
    ImGui_ImplWin32_Init(window_.hwnd());
    ImGui_ImplDX11_Init(host_.device(), host_.context());
    ready_ = true;
    return true;
  }
  ~Harness() {
    if (ready_) {
      ImGui_ImplDX11_Shutdown();
      ImGui_ImplWin32_Shutdown();
      ImPlot::DestroyContext();
      ImGui::DestroyContext();
    }
    host_.destroy();
    window_.destroy();
  }
  bool shown() const { return window_.visible(); }
  float scale() const { return static_cast<float>(dpi_ / 96.0); }

  // One frame of the screen alone; with out set, the frame is read back. Returns the TRUTH-badge flag.
  bool frame(Panel& p, const ViewModel& vm, const Strings& str, Actions& act, std::optional<ImVec2> mouse,
             std::vector<std::uint8_t>* out = nullptr, unsigned* w = nullptr, unsigned* h = nullptr) {
    window_.pump();
    if (window_.events().resize_w != 0 && window_.events().resize_h != 0) {
      host_.resize(window_.events().resize_w, window_.events().resize_h);
      window_.events().resize_w = window_.events().resize_h = 0;
    }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(mouse ? mouse->x : -FLT_MAX, mouse ? mouse->y : -FLT_MAX);
    ImGui::NewFrame();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    const std::string title = std::string(str.tr("panel.resources.title")) + "###RESOURCES";
    ImGui::Begin(title.c_str(), nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings);
    PanelContext ctx{vm, str, act, ScreenId::RESOURCES, scale(), false};
    p.draw(ctx);
    if (ctx.truth_drawn) {   // a stand-in for the shell's TRUTH badge (13.3.2), top right of the screen
      const ImVec2 wp = ImGui::GetWindowPos();
      const ImVec2 ws = ImGui::GetWindowSize();
      ImGui::GetForegroundDrawList()->AddText(ImVec2(wp.x + ws.x - 70.0f * scale(), wp.y + 4.0f * scale()),
                                              IM_COL32(255, 255, 255, 255), "TRUTH");
    }
    ImGui::End();
    ImGui::Render();
    const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};
    host_.begin_frame(clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    bool ok = true;
    if (out != nullptr) ok = host_.read_back(out, w, h);
    host_.present(0);
    (void)ok;
    return ctx.truth_drawn;
  }

 private:
  MainWindow window_;
  D3dHost host_;
  unsigned dpi_ = 96;
  bool ready_ = false;
};

struct Checks {
  int failures = 0;
  void operator()(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
  }
};

// Draws a few frames (the worker gets time to deliver), then writes <out>/resources_<name>_en.png.
void capture(Harness& hx, Panel& p, ViewModel vm, const std::string& name, std::optional<ImVec2> mouse,
             const std::filesystem::path& out, Checks& check) {
  const Strings str;
  Actions act;
  for (int i = 0; i < 6; ++i) {
    vm.wall_us += 300'000;   // past the 4 Hz refresh period of the strings and the hand-over
    hx.frame(p, vm, str, act, mouse);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
  }
  std::vector<std::uint8_t> px;
  unsigned w = 0;
  unsigned h = 0;
  hx.frame(p, vm, str, act, mouse, &px, &w, &h);
  const std::filesystem::path file = out / ("resources_" + name + "_en.png");
  const std::string err = write_png_bgra(utf8_from_wide(file.wstring()), px, w, h);
  check(err.empty(), "PNG " + utf8_from_wide(file.filename().wstring()) + (err.empty() ? "" : ": " + err));
  std::size_t lit = 0;
  for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
    if (px[i] > 60 || px[i + 1] > 60 || px[i + 2] > 60) ++lit;
  }
  check(lit > px.size() / 4 / 100, name + ": the frame is not blank (" + std::to_string(lit) + " lit)");
}

void demo_shots(Harness& hx, const std::filesystem::path& out, Checks& check) {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  resources::SummaryTable table;   // the run's summary.csv, read when the run is FINISHED
  bool finished = false;
  std::unique_ptr<Panel> p = resources::make_resources_panel(
      [&](const ViewModel& v) { return finished && v.state == GuiState::FINISHED ? &table : nullptr; });
  const Strings en{};
  Actions act;
  for (Time t = 100'000; t <= 3'500'000; t += 100'000) {   // the screen follows the run from its start
    run.advance(t);
    ViewModel vm = run.scene.view(t);
    hx.frame(*p, vm, en, act, std::nullopt);
  }
  capture(hx, *p, run.scene.view(3'500'000), "demo_running_3s", std::nullopt, out, check);
  for (Time t = 3'600'000; t <= 7'250'000; t += 100'000) {
    run.advance(t);
    hx.frame(*p, run.scene.view(t), en, act, std::nullopt);
  }
  const float s = hx.scale();
  capture(hx, *p, run.scene.view(7'250'000), "demo_running_7s_hover", ImVec2(330.0f * s, 150.0f * s),
          out, check);
  capture(hx, *p, run.scene.view(7'250'000), "demo_running_7s", std::nullopt, out, check);

  // FINISHED with summary.csv
  run.advance(run.opt.t_end_us);
  const sim::eval::RtValues direct =
      sim::eval::rt_metrics(run.eval_jobs, run.eval_stops, run.eval_blocks, run.eval_clamps, run.eval_tracks,
                            run.params(), run.opt.t_end_us);
  const resources::SummaryParse sp = resources::parse_summary_csv(res_test::summary_csv(direct, run.quantiles));
  check(sp.table.has_value(), "summary.csv of the demo run parses");
  if (sp.table) table = *sp.table;
  finished = true;
  ViewModel end = run.scene.view(run.opt.t_end_us, GuiState::FINALIZING);
  for (int i = 0; i < 4; ++i) {
    end.wall_us += 300'000;
    hx.frame(*p, end, en, act, std::nullopt);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
  }
  end.state = GuiState::FINISHED;
  capture(hx, *p, end, "demo_finished_operator", std::nullopt, out, check);
  run.scene.truth_shown = true;
  ViewModel analyst = run.scene.view(run.opt.t_end_us, GuiState::FINISHED);
  analyst.wall_us = end.wall_us + 5'000'000;
  capture(hx, *p, analyst, "demo_finished_analyst", std::nullopt, out, check);
  check(hx.frame(*p, analyst, en, act, std::nullopt), "analyst view of FINISHED sets the TRUTH badge flag");
}

// The shell's fake run source at x20, paused at about 12 s.
void fake_shot(Harness& hx, const std::filesystem::path& out, Checks& check) {
  SteadyWallClock clock;
  EngineSession session(clock);
  FakeRunConfig cfg;
  cfg.t_end_us = 60'000'000;
  cfg.observer.speed_pm = 20'000;
  session.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, false);
  std::unique_ptr<Panel> p = resources::make_resources_panel(nullptr);
  const Strings en{};
  Actions act;
  DisplayState ds;
  ds.gui = cfg.gui;
  ds.gui_epoch = 1;
  LiveViewBuilder builder;
  std::vector<SystemEvent> ev;
  bool paused_sent = false;
  for (int i = 0; i < 200'000; ++i) {
    session.poll_snapshot(ev);
    const Snapshot* sn = session.snapshot();
    if (sn != nullptr && !paused_sent && sn->head.t_us >= 12'000'000) {
      session.send(Command{CommandKind::PAUSE, 0, StepFilter::ANY});
      paused_sent = true;
    }
    if (sn != nullptr && i % 20 == 0) {   // the screen sees the run as it goes (bins, U_nom plug-in view samples)
      ViewModel vm;
      builder.build(vm, sn, session.stores(), false, clock.now_us(), ds, GuiState::RUNNING);
      hx.frame(*p, vm, en, act, std::nullopt);
    }
    if (sn != nullptr && paused_sent && sn->head.run_state == RunState::PAUSED) break;
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  for (int i = 0; i < 20; ++i) {
    session.poll_snapshot(ev);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  ViewModel vm;
  builder.build(vm, session.snapshot(), session.stores(), false, clock.now_us(), ds, GuiState::PAUSED);
  check(vm.source == ViewSource::LIVE && vm.t_disp_us >= 12'000'000,
        "fake run paused at t_disp = " + std::to_string(vm.t_disp_us) + " us");
  capture(hx, *p, vm, "fake_paused_12s", std::nullopt, out, check);
  session.reset();
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (_set_FMA3_enable(0) != 0) return 1;
  SetConsoleOutputCP(CP_UTF8);
  if (argc != 2) {
    std::fputs("usage: pu_gui_resources_visual <output folder>\n", stderr);
    return 2;
  }
  const std::filesystem::path out(argv[1]);
  std::error_code ec;
  std::filesystem::create_directories(out, ec);
  const ComScope com;
  Harness hx;
  if (!hx.init()) {
    std::fputs("E-RES WINDOW_OR_DEVICE\n", stderr);
    return 1;
  }
  Checks check;
  demo_shots(hx, out, check);
  fake_shot(hx, out, check);
  check(!hx.shown(), "the window was never shown");
  std::printf("%s: %d failed checks; frames in %s\n", check.failures == 0 ? "PASS" : "FAIL", check.failures,
              utf8_from_wide(out.wstring()).c_str());
  return check.failures == 0 ? 0 : 4;
}
