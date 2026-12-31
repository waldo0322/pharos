// SPDX-License-Identifier: MIT
// Visual check of the table screens TRACKS and EVENTS (unit gui_tables): a hidden window, never shown and never in
// the foreground, draws the screens as the shell docks them and writes frames as PNG files for a person to inspect.
//
//   gui_tables_visual <prefix>      writes <prefix>_<frame>.png; exit 0 when every frame and check passed, 4 if not
//
// Frames: (1) a synthetic scene that fills every column (all statuses, ended rows, evaluator rows, events of every
// source), in the operator and the analyst view, in English, and the EDIT validation mode; (2) the fake
// run source of gui_shell on a real engine thread, paused at three times of the run.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <math.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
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
#include "gui/model/engine_session.hpp"
#include "gui/model/fake_run.hpp"
#include "gui/model/screen_id.hpp"
#include "gui/panels/tables/events_panel.hpp"
#include "gui/panels/tables/tracks_panel.hpp"
#include "gui/wall_clock.hpp"
#include "unit/gui_tables/imgui_headless.hpp"
#include "unit/gui_tables/table_fixtures.hpp"

using namespace sim::gui;
using namespace sim::gui::tables;
using sim::Time;
using sim::TrackStatus;

namespace {

constexpr double kDeg = 3.14159265358979323846 / 180.0;

// ENU position of range r, face-relative bearing b and elevation e (alpha_f = 0), for the synthetic scene only.
std::array<double, 3> enu(double r, double b_deg, double e_deg) {
  const double b = b_deg * kDeg, e = e_deg * kDeg;
  return {r * std::cos(e) * std::sin(b), r * std::cos(e) * std::cos(b), r * std::sin(e)};
}

void synthetic_scene(tt::Fixture& f) {
  f.rs.scenario_id = "SCN-TABLES-DEMO";
  f.gui.console_level = ConsoleLevel::L3;  // the L3 W-MONODOMAIN rows show the SENSOR column rule too
  const Time t = 42'000'000;
  for (sim::TrackId id = 1; id <= 22; ++id) {
    const double r = 18'000.0 + 5'300.0 * id;
    const double b = -48.0 + 4.4 * id;
    const double e = 1.0 + 0.35 * (id % 6);
    const TrackStatus st = id <= 4 ? TrackStatus::INIT : TrackStatus::CONFIRMED;
    const InitPhase ph = id <= 2 ? InitPhase::ACQUIRE : (id <= 4 ? InitPhase::CONFIRMING : InitPhase::NONE);
    const int misses = (id % 7 == 0) ? 2 : (id % 5 == 0 ? 1 : 0);
    const std::array<double, 3> v{120.0 + id, -80.0 + 3.0 * id, id % 3 == 0 ? -40.0 : 0.0};
    TrackRow& k = f.add_track(id, st, ph, misses, enu(r, b, e), v, id % 4 == 0 ? "fighter" : "aircraft");
    k.t_last_look_us = t - 120'000 * id;
    k.nis_last = 0.4 + 0.37 * id;
    if (id > 2) {
      k.has_pending = true;
      k.pending = PendingRow{t + 50'000 * id, t + 400'000 + 90'000 * (id % 9) - (id == 9 ? 900'000 : 0), 2};
      f.add_unstarted(id, static_cast<std::uint64_t>(900 + id), k.pending.release_us, k.pending.deadline_us, 2'000);
    }
    f.add_look({.track = id, .start_us = k.t_last_look_us, .end_us = k.t_last_look_us + 2'000,
                .rel_deadline_us = 1'000'000 + 250'000 * (id % 3), .p_exist = id == 6 ? 0.99996 : 0.55 + 0.02 * id,
                .pd_hat = 0.62 + 0.015 * id, .truth_target = static_cast<std::int64_t>(id + 100),
                .aim_b_bw = 0.05 * std::sin(0.9 * id), .aim_e_bw = -0.03 * std::cos(1.3 * id),
                .accel = id % 4 == 0 ? 2.5 + 0.3 * id : 0.04 * id});
    f.add_eval(id, id % 8 == 0 ? kNoTargetId : static_cast<std::int64_t>(id + 100), id == 11, id == 11 ? t - 3'250'000 : -1);
  }
  f.add_look({.track = 30, .start_us = t - 2'500'000, .end_us = t - 2'498'000, .x = enu(95'000.0, 31.0, 2.0),
              .v = {150.0, 20.0, 0.0}, .nis = 6.2, .p_exist = 0.08, .cons_miss = 4, .truth_target = 140});
  f.add_ended(30, t - 1'500'000, "TRACK_DELETE", "EXISTENCE");
  f.add_ended(31, t - 600'000, "COVERAGE_EXIT", "FOV_ANGLE");
  f.add_unstarted(9, 900, t - 900'000, t - 300'000);  // late

  // Events of every source, as CH12 12.3.2 fills them.
  using E = tt::EventSpec;
  f.add_event(E{.t_us = 0, .event = "RUN_START", .source = "ENGINE", .tag = "SCN-TABLES-DEMO"});
  f.add_event(E{.t_us = 0, .event = "CFG_WARNING", .source = "ENGINE", .reason = "CFG_HIGHLOAD", .code = "W-HIGHLOAD",
                .tag = "scenario"});
  for (int i = 0; i < 40; ++i) {
    const Time ti = 500'000 + 1'000'000 * i;
    const std::int64_t tr = 1 + i % 22;
    switch (i % 8) {
      case 0: f.add_event(E{.t_us = ti, .event = "TRUTH_SPAWN", .source = "TARGET_SIM", .qclass = 1, .target = 100 + tr,
                            .tag = "aircraft", .f1 = 2.0 + 0.5 * i}); break;
      case 1: f.add_event(E{.t_us = ti, .event = "CUE", .source = "TARGET_SIM", .qclass = 5, .target = 100 + tr,
                            .i1 = i, .f1 = 40'000.0 + 2'500.0 * i, .f2 = (0.4 - 0.02 * i), .f3 = 0.03}); break;
      case 2: f.add_event(E{.t_us = ti, .event = "TRACK_INIT", .source = "TRACK_MGMT", .qclass = 5, .track = tr,
                            .reason = "CUE", .i1 = i - 1}); break;
      case 3: f.add_event(E{.t_us = ti, .event = "TRACK_CONFIRM", .source = "TRACK_MGMT", .qclass = 5, .track = tr,
                            .tag = "M-OF-N", .f1 = 0.93}); break;
      case 4: f.add_event(E{.t_us = ti, .event = "DEADLINE_MISS", .source = "DISPATCHER", .track = tr,
                            .job = static_cast<std::uint64_t>(300 + i), .i1 = 1'250 + 37 * i, .i2 = ti - 1'250}); break;
      case 5: f.add_event(E{.t_us = ti, .event = "WARNING", .source = "SENSOR",
                            .job = static_cast<std::uint64_t>(400 + i), .det = static_cast<std::uint64_t>(50 + i),
                            .code = "W-MONODOMAIN", .tag = "MDL-RAD-MONOPULSE-v1"}); break;
      case 6: f.add_event(E{.t_us = ti, .event = "WARNING", .source = "EVALUATOR", .target = 100 + tr,
                            .track = tr, .code = "W-NEESPD"}); break;
      default: f.add_event(E{.t_us = ti, .event = "STOP_START", .source = "DISPATCHER", .reason = "DECISION",
                             .i1 = ti + 15'000}); break;
    }
  }
  f.add_event(E{.t_us = t - 1'500'000, .event = "TRACK_DELETE", .source = "TRACK_MGMT", .track = 30,
                .reason = "EXISTENCE", .i1 = 4, .f1 = 0.08, .f2 = 412.5, .f3 = 1.7});
  f.add_event(E{.t_us = t - 600'000, .event = "COVERAGE_EXIT", .source = "TRACK_MGMT", .track = 31,
                .reason = "FOV_ANGLE", .f1 = 148'000.0, .f2 = 1.05, .f3 = 0.04});
  f.add_event(E{.t_us = t - 100'000, .event = "PLUGIN_ERROR", .source = "PLUGIN", .reason = "BAD_ARGUMENT",
                .code = "E-PLG", .tag = "on_look_complete:request_look", .i1 = 0});
  f.selection.tracks = {6};
}

std::vector<ValidationMessage> sample_messages() {
  return {
      {"E-CFG", "CFG_RANGE", "scn_tables_demo.toml:14:1", "radar.peak_power_w", "-1.0", "value outside [0, inf)"},
      {"E-CFG", "CFG_TARGET_LATE_CUE", "target[ac 3]#3@15000000", "target[ac3].cue.t_us", "15000000",
       "the cue comes after the target entered coverage"},
      {"W-HIGHLOAD", "CFG_HIGHLOAD", "registry", "-", "-", "nominal load above 1.0 for 12.5 s"},
      {"W-UNCUED", "CFG_UNCUED", "<unsaved>:22:1", "target[bm1]", "-", "target is never cued"},
  };
}

class Harness {
 public:
  bool init(int width = 1800, int height = 760, Theme theme = Theme::DARK) {
    if (!window_.create(L"PHAROS tables check", width, height, false)) return false;
    if (!host_.create(window_.hwnd())) return false;
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    font_ = build_screen_font(load_font_resource(kResBaseFont), load_font_resource(kResHangulFont));
    if (font_ == nullptr) return false;
    io.FontDefault = font_;
    dpi_ = window_.dpi();
    apply_style(dpi_, 1.0, theme);
    ImGui_ImplWin32_Init(window_.hwnd());
    ImGui_ImplDX11_Init(host_.device(), host_.context());
    return true;
  }
  ~Harness() {
    if (ImGui::GetCurrentContext() != nullptr) {
      ImGui_ImplDX11_Shutdown();
      ImGui_ImplWin32_Shutdown();
      ImPlot::DestroyContext();
      ImGui::DestroyContext();
    }
  }
  bool shown_ever() const noexcept { return shown_; }
  float scale() const noexcept { return static_cast<float>(dpi_ / 96.0); }

  // Draws frames of body; writes the last one to path when path is not empty. Returns "" or the failure.
  std::string frames(int n, const std::function<void()>& body, const std::string& path) {
    for (int i = 0; i < n; ++i) {
      window_.pump();
      ImGui_ImplDX11_NewFrame();
      ImGui_ImplWin32_NewFrame();
      ImGui::NewFrame();
      body();
      ImGui::Render();
      const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};
      host_.begin_frame(clear);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      if (i == n - 1 && !path.empty()) {
        std::vector<std::uint8_t> px;
        unsigned w = 0, h = 0;
        if (!host_.read_back(&px, &w, &h)) return "back buffer read-back failed";
        const std::string err = write_png_bgra(path, px, w, h);
        if (!err.empty()) return err;
      }
      host_.present(0);
      shown_ = shown_ || window_.visible() || GetForegroundWindow() == window_.hwnd();
      Sleep(5);
    }
    return {};
  }

 private:
  MainWindow window_;
  D3dHost host_;
  ImFont* font_ = nullptr;
  unsigned dpi_ = 96;
  bool shown_ = false;
};

// A screen window as the shell opens it ("<title>###<SCREEN-ID>") at a given place, with the TRUTH badge of 13.3.2.
bool screen_window(ScreenId id, const Strings& str, ImVec2 pos, ImVec2 size, float scale,
                   const std::function<bool(PanelContext&)>& draw, const ViewModel& vm, ShellActions& act) {
  const ScreenInfo& info = screen_info(id);
  const std::string name = std::string(str.tr(info.title_key)) + "###" + std::string(info.token);
  ImGui::SetNextWindowPos(pos);
  ImGui::SetNextWindowSize(size);
  bool truth = false;
  if (ImGui::Begin(name.c_str(), nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse)) {
    PanelContext ctx{vm, str, act, id, scale, false};
    draw(ctx);
    truth = ctx.truth_drawn;
    if (truth) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const ImVec2 wp = ImGui::GetWindowPos();
      const ImVec2 ws = ImGui::GetWindowSize();
      const ImVec2 ts = ImGui::CalcTextSize("TRUTH");
      const float pad = 4.0f * scale;
      const float top = wp.y + ImGui::GetFrameHeight() + pad;
      const ImVec2 a(wp.x + ws.x - ts.x - 3.0f * pad - ImGui::GetStyle().ScrollbarSize, top);
      const ImVec2 b(a.x + ts.x + 2.0f * pad, top + ts.y + pad);
      dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_FrameBg));
      dl->AddRect(a, b, ImGui::GetColorU32(ImGuiCol_Text), 0.0f, 0, std::max(1.0f, scale));
      dl->AddText(ImVec2(a.x + pad, a.y + pad * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), "TRUTH");
    }
  }
  ImGui::End();
  return truth;
}

int failures = 0;
void check(bool ok, const std::string& what) {
  std::printf("  [%s] %s\n", ok ? "pass" : "FAIL", what.c_str());
  if (!ok) ++failures;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  _set_FMA3_enable(0);
  SetConsoleOutputCP(CP_UTF8);
  if (argc == 6 && std::wstring_view(argv[1]) == L"--slack") {
    const int width = _wtoi(argv[3]), height = _wtoi(argv[4]);
    if (width <= 0 || height <= 0) return 2;
    const Theme theme = std::wstring_view(argv[5]) == L"light" ? Theme::LIGHT : Theme::DARK;
    Harness harness;
    if (!harness.init(width, height, theme)) return 1;
    tt::Fixture fixture;
    synthetic_scene(fixture);
    constexpr Time now = 30'150'000;
    fixture.rs.t_sw_us = 0;
    fixture.rs.t_d_us = 1'000;
    for (int i = 0; i < 2; ++i) {
      auto& track = fixture.tracks[i];
      track.has_pending = true;
      track.pending = PendingRow{now, 32'125'680, static_cast<std::int8_t>(i == 0 ? 2 : 0)};
      if (i == 0) fixture.add_unstarted(track.id, 950, now, 32'125'680, 2'000);
    }
    TracksPanel tracks;
    Strings strings;
    tt::RecordingActions actions;
    const auto error = harness.frames(6, [&] {
      const auto vm = fixture.view(now, false, GuiState::PAUSED, now);
      screen_window(ScreenId::TRACKS, strings, {}, ImGui::GetIO().DisplaySize, harness.scale(),
          [&](PanelContext& ctx) { ctx.theme = theme; tracks.draw(ctx); return true; }, vm, actions);
    }, utf8_from_wide(argv[2]));
    return error.empty() && !harness.shown_ever() ? 0 : 4;
  }
  if (argc != 2) {
    std::fputs("usage: gui_tables_visual <output prefix>\n", stderr);
    return 2;
  }
  const std::string prefix = utf8_from_wide(argv[1]);
  Harness h;
  if (!h.init()) {
    std::fputs("E-RES window, device or fonts\n", stderr);
    return 1;
  }
  const float sc = h.scale();
  const ImVec2 full(1800.0f * sc, 760.0f * sc);
  std::printf("GUI_TABLES_VISUAL prefix=%s scale=%.2f\n", prefix.c_str(), sc);

  // (1) Synthetic scene.
  tt::Fixture f;
  synthetic_scene(f);
  tt::RecordingActions act;
  for (const bool truth : {false, true}) {
    Strings str;
    TracksPanel tracks;
    EventsPanel events;
    const std::string tag = std::string(truth ? "analyst" : "operator") + "_en";
    std::int64_t wall = 0;
    bool tb = false, eb = false;
    std::string err = h.frames(6, [&] {
      wall += 300'000;
      const ViewModel vm = f.view(42'000'000, truth, GuiState::PAUSED, wall);
      tb = screen_window(ScreenId::TRACKS, str, ImVec2(0, 0), full, sc,
                         [&](PanelContext& c) { tracks.draw(c); return true; }, vm, act);
    }, prefix + "_tracks_" + tag + ".png");
    check(err.empty(), "TRACKS " + tag + " frame written " + err);
    check(!tb, "TRACKS " + tag + ": the five default columns contain only radar observations");
    check(tracks.model().rows().size() == 24, "TRACKS " + tag + ": 22 live and 2 ended rows");
    err = h.frames(6, [&] {
      wall += 300'000;
      const ViewModel vm = f.view(42'000'000, truth, GuiState::PAUSED, wall);
      eb = screen_window(ScreenId::EVENTS, str, ImVec2(0, 0), full, sc,
                         [&](PanelContext& c) { events.draw(c); return true; }, vm, act);
    }, prefix + "_events_" + tag + ".png");
    check(err.empty(), "EVENTS " + tag + " frame written " + err);
    check(eb == truth, "EVENTS " + tag + ": TRUTH badge exactly in the analyst view");
    check(events.index().size() == (truth ? 45u : 35u), "EVENTS " + tag + ": " + std::to_string(events.index().size()) +
                                                            " rows (the operator view hides 10 truth and evaluator rows)");
  }
  {  // EDIT: validation messages
    const std::vector<ValidationMessage> msgs = sample_messages();
    Strings str;
    ValidationMessagesView view;
    const ViewModel vm = f.view(0, false, GuiState::EDIT, 0);
    const std::string err = h.frames(5, [&] {
      screen_window(ScreenId::EVENTS, str, ImVec2(0, 0), ImVec2(full.x, full.y * 0.5f), sc,
                    [&](PanelContext& c) { view.draw(c, msgs); return true; }, vm, act);
    }, prefix + "_validation_en.png");
    check(err.empty(), "EVENTS validation mode frame written " + err);
  }

  // (2) The fake run source on an engine thread, paused at three times.
  SteadyWallClock clock;
  EngineSession session(clock);
  FakeRunConfig cfg;
  cfg.t_end_us = 70'000'000;
  cfg.observer.speed_pm = 40'000;  // x40
  session.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, false);
  DisplayState ds;
  ds.apply_gui(cfg.gui);
  LiveViewBuilder builder;
  TracksPanel tracks;
  EventsPanel events;
  std::vector<SystemEvent> sys;
  int captured = 0;
  const std::array<Time, 3> stops{10'000'000, 30'000'000, 60'000'000};
  bool paused = false;
  for (int frame = 0; frame < 20'000 && captured < 3; ++frame) {
    sys.clear();
    const bool done = session.poll_snapshot(sys);
    const Snapshot* sn = session.snapshot();
    if (sn != nullptr && !paused && sn->head.t_us >= stops[static_cast<std::size_t>(captured)]) {
      session.send(Command{CommandKind::PAUSE});
      paused = true;
    }
    if (paused && sn != nullptr && sn->head.run_state == RunState::PAUSED) {
      Strings str;
      ds.truth_shown = captured == 2;
      const std::string name = prefix + "_fake_t" + std::to_string(stops[static_cast<std::size_t>(captured)] / 1'000'000) + ".png";
      ViewModel vm;
      const std::string err = h.frames(6, [&] {
        builder.build(vm, session.snapshot(), session.stores(), false, clock.now_us(), ds, GuiState::PAUSED);
        screen_window(ScreenId::TRACKS, str, ImVec2(0, 0), ImVec2(full.x, full.y * 0.55f), sc,
                      [&](PanelContext& c) { tracks.draw(c); return true; }, vm, act);
        screen_window(ScreenId::EVENTS, str, ImVec2(0, full.y * 0.55f), ImVec2(full.x, full.y * 0.45f), sc,
                      [&](PanelContext& c) { events.draw(c); return true; }, vm, act);
      }, name);
      Time last_look = -1;
      for (const TrackRow& k : vm.tracks) last_look = std::max(last_look, k.t_last_look_us);
      check(err.empty(), "fake run frame at t_disp = " + std::to_string(vm.t_disp_us) + " us written " + err);
      check(last_look >= 0 && last_look <= vm.t_disp_us,
            "fake run: the last look start shown (" + std::to_string(last_look) + " us) is not after t_disp");
      check(!tracks.model().rows().empty() && events.index().size() > 0,
            "fake run: " + std::to_string(tracks.model().rows().size()) + " track rows, " +
                std::to_string(events.index().size()) + " event rows");
      ++captured;
      session.send(Command{CommandKind::RESUME});
      paused = false;
    } else {
      h.frames(1, [] {}, {});
    }
    if (done) break;
  }
  check(captured == 3, "fake run paused and captured at 10 s, 30 s and 60 s");
  session.send(Command{CommandKind::STOP});
  for (int i = 0; i < 2000; ++i) {
    sys.clear();
    if (session.poll_snapshot(sys)) {
      session.poll_done(GuiState::RUNNING, sys);
      break;
    }
    Sleep(2);
  }
  session.reset();
  check(!h.shown_ever(), "the window was never shown and never took the foreground");
  std::printf("RESULT %s\n", failures == 0 ? "PASS" : "FAIL");
  return failures == 0 ? 0 : 4;
}
