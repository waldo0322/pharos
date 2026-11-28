// SPDX-License-Identifier: MIT
// Visual check of the GANTT screen (CH13 13.2.7): a hidden window (created without WS_VISIBLE and never shown, so it
// takes no focus from the desktop user), the screen drawn alone in a full-size window with the shell's style and fonts
// over (a) the synthetic demo scene with every marker kind and (b) the shell's fake run source paused at a few times,
// in English, each frame written as a PNG. Machine checks: every PNG is written and is not blank.
//
//   pu_gui_gantt_visual <output folder>      exit 0 pass, 4 a check failed, 2 usage, 1 no window or device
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
#include <cstdlib>
#include <filesystem>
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
#include "gui/display/draw/symbols.hpp"
#include "gui/display/symbol_style.hpp"
#include "gui/model/engine_session.hpp"
#include "gui/model/fake_run.hpp"
#include "gui/model/shell_actions.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/gantt/gantt_panel.hpp"
#include "gui/wall_clock.hpp"
#include "unit/gui_gantt/scene.hpp"

namespace {

using namespace sim::gui;
using sim::Time;
using sim::TrackId;

constexpr int kLogicalW = 1280;
constexpr int kLogicalH = 600;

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
    if (!window_.create(L"PHAROS GANTT visual check", kLogicalW, kLogicalH, false)) return false;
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

  // One frame of the screen alone; with out set, the frame is read back.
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
    const std::string title = std::string(str.tr("panel.gantt.title")) + "###GANTT";
    ImGui::Begin(title.c_str(), nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoSavedSettings);
    PanelContext ctx{vm, str, act, ScreenId::GANTT, static_cast<float>(dpi_ / 96.0), false};
    p.draw(ctx);
    ImGui::End();
    ImGui::Render();
    const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};
    host_.begin_frame(clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    bool ok = true;
    if (out != nullptr) ok = host_.read_back(out, w, h);
    host_.present(0);
    return ok;
  }
  float scale() const { return static_cast<float>(dpi_ / 96.0); }

 private:
  MainWindow window_;
  D3dHost host_;
  unsigned dpi_ = 96;
  bool ready_ = false;
};

struct Shot {
  std::string name;
  GanttRows rows = GanttRows::KIND;
  Time half_window = 5'000'000;
  std::vector<TrackId> selection;
  bool hover = false;          // find a look under the mouse and show its read-out
};

struct Checks {
  int failures = 0;
  void operator()(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
  }
};

// Draws one shot, writes <out>/gantt_<name>_en.png.
void capture(Harness& hx, const Shot& shot, const ViewModel& vm, const std::filesystem::path& out, Checks& check) {
  const Strings str;
  Actions act;
  std::unique_ptr<Panel> p = panels::make_gantt_panel();
  for (int i = 0; i < 3; ++i) hx.frame(*p, vm, str, act, std::nullopt);
  std::optional<ImVec2> mouse;
  if (shot.hover) {
    const ImU32 color = display::im_color(display::timeline_style(display::TimelineMark::TRACK).color);
    std::vector<ImVec2> candidates;
    const ImDrawData* data = ImGui::GetDrawData();
    for (int list = 0; list < data->CmdListsCount; ++list) {
      const auto& vertices = data->CmdLists[list]->VtxBuffer;
      for (int i = 0; i + 3 < vertices.Size; ++i) {
        const auto* quad = &vertices[i];
        if (quad[0].col != color || quad[1].col != color || quad[2].col != color || quad[3].col != color) continue;
        const auto a = quad[0].pos;
        const auto z = quad[2].pos;
        if (quad[1].pos.y == a.y && quad[3].pos.x == a.x && z.x > a.x && z.y > a.y) {
          candidates.emplace_back((a.x + z.x) * 0.5f, (a.y + z.y) * 0.5f);
        }
      }
    }
    PanelContext ctx{vm, str, act, ScreenId::GANTT, hx.scale(), false};
    for (const auto point : candidates) {
      hx.frame(*p, vm, str, act, point);
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      hx.frame(*p, vm, str, act, point);
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      hx.frame(*p, vm, str, act, point);
      if (p->on_shortcut(PanelShortcut::COPY, ctx) && act.copied.rfind("job_id", 0) == 0 &&
          act.copied.find("\tTRACK\t") != std::string::npos) {
        mouse = point;
        break;
      }
    }
    check(mouse.has_value(), shot.name + ": clicking a painted tracking job selects its recorded values");
    if (mouse) {
      const auto selected = act.copied;
      act.copied.clear();
      hx.frame(*p, vm, str, act, std::nullopt);
      check(p->on_shortcut(PanelShortcut::COPY, ctx) && act.copied == selected,
            shot.name + ": the same selected job copies after the pointer leaves");
    }
  }
  hx.frame(*p, vm, str, act, mouse);
  std::vector<std::uint8_t> px;
  unsigned w = 0;
  unsigned h = 0;
  const bool read = hx.frame(*p, vm, str, act, mouse, &px, &w, &h);
  const std::filesystem::path file = out / ("gantt_" + shot.name + "_en.png");
  const std::string err = read ? write_png_bgra(utf8_from_wide(file.wstring()), px, w, h) : "read-back failed";
  check(err.empty(), "PNG " + utf8_from_wide(file.filename().wstring()) + (err.empty() ? "" : ": " + err));
  std::size_t lit = 0;  // pixels brighter than the clear colour and the window background
  for (std::size_t i = 0; i + 3 < px.size(); i += 4) {
    if (px[i] > 60 || px[i + 1] > 60 || px[i + 2] > 60) ++lit;
  }
  check(lit > px.size() / 4 / 100, shot.name + ": the frame is not blank (" + std::to_string(lit) +
                                       " lit pixels)");
}

void demo_shots(Harness& hx, const std::filesystem::path& out, Checks& check) {
  struct DemoShot {
    Shot shot;
    Time t_disp;
  };
  const std::vector<DemoShot> shots{
      {{"demo_kind_bars", GanttRows::KIND, 150'000, {1}, false}, 2'000'000},
      {{"demo_kind_hover", GanttRows::KIND, 150'000, {}, true}, 2'000'000},
      {{"demo_beam_bars", GanttRows::BEAM, 40'000, {}, false}, 2'000'000},
      {{"demo_track_bars", GanttRows::TRACK, 150'000, {1, 2, 4}, false}, 2'000'000},
      {{"demo_kind_agg", GanttRows::KIND, 5'000'000, {}, false}, 2'900'000},
      {{"demo_beam_agg", GanttRows::BEAM, 1'500'000, {}, false}, 2'900'000},
  };
  for (const DemoShot& d : shots) {
    gantt_test::Scene s(1000, 100);
    gantt_test::make_demo_scene(s, 3'000'000, d.t_disp);
    s.gui.gantt_rows = d.shot.rows;
    s.gui.gantt_window_past_us = d.shot.half_window;
    s.gui.gantt_window_future_us = d.shot.half_window;
    s.selection.tracks = d.shot.selection;
    const ViewModel vm = s.view(d.t_disp);
    capture(hx, d.shot, vm, out, check);
  }
}

// The shell's fake run source at x20, paused at about t_pause.
void fake_shot(Harness& hx, const Shot& shot, Time t_pause, const std::filesystem::path& out, Checks& check) {
  SteadyWallClock clock;
  EngineSession session(clock);
  FakeRunConfig cfg;
  cfg.t_end_us = 60'000'000;
  cfg.observer.speed_pm = 20'000;  // x20: the pause lands within a few hundred ms of t_pause
  session.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, false);
  std::vector<SystemEvent> ev;
  bool paused_sent = false;
  bool done = false;
  for (int i = 0; i < 200'000 && !done; ++i) {
    done = session.poll_snapshot(ev);
    const Snapshot* sn = session.snapshot();
    if (sn != nullptr && !paused_sent && sn->head.t_us >= t_pause) {
      session.send(Command{CommandKind::PAUSE, 0, StepFilter::ANY});
      paused_sent = true;
    }
    if (sn != nullptr && paused_sent && sn->head.run_state == RunState::PAUSED) break;
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  for (int i = 0; i < 20; ++i) {  // take the last publications of the pause
    session.poll_snapshot(ev);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  DisplayState ds;
  ds.gui = cfg.gui;
  ds.gui.gantt_rows = shot.rows;
  ds.gui.gantt_window_past_us = shot.half_window;
  ds.gui.gantt_window_future_us = shot.half_window;
  ds.gui_epoch = 1;
  ds.selection.tracks = shot.selection;
  LiveViewBuilder builder;
  ViewModel vm;
  builder.build(vm, session.snapshot(), session.stores(), false, clock.now_us(), ds, GuiState::PAUSED);
  check(vm.source == ViewSource::LIVE && vm.t_disp_us >= t_pause,
        shot.name + ": fake run paused at t_disp = " + std::to_string(vm.t_disp_us) + " us");
  capture(hx, shot, vm, out, check);
  session.reset();
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  if (_set_FMA3_enable(0) != 0) return 1;
  SetConsoleOutputCP(CP_UTF8);
  if (argc != 2) {
    std::fputs("usage: pu_gui_gantt_visual <output folder>\n", stderr);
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
  fake_shot(hx, Shot{"fake_kind_agg_12s", GanttRows::KIND, 5'000'000, {}, false},
            12'000'000, out, check);
  fake_shot(hx, Shot{"fake_track_3s", GanttRows::TRACK, 5'000'000, {1, 2}, false}, 3'000'000, out,
            check);
  fake_shot(hx, Shot{"fake_kind_bars_20s", GanttRows::KIND, 200'000, {}, false}, 20'000'000, out,
            check);
  check(!hx.shown(), "the window was never shown");
  std::printf("%s: %d failed checks; frames in %s\n", check.failures == 0 ? "PASS" : "FAIL", check.failures,
              utf8_from_wide(out.wstring()).c_str());
  return check.failures == 0 ? 0 : 4;
}
