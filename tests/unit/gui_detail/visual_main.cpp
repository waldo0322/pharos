// SPDX-License-Identifier: MIT
// Hidden-window visual check of TARGET-DETAIL (CH13 13.2.11): the shell's pieces (hidden Win32 window that is never
// shown, D3D11 host, built-in fonts, apply_style, PNG writer) draw the screen from synthetic record stores in replay
// form (complete stores, display-time cut) at several display times, in the operator and the analyst view, in
// English, with the mouse over a plot for the exact read-out. Frames go to PNG files for a person to look
// at; the machine checks are: every frame drawn and written, the TRUTH flag only in the analyst view, Ctrl+C over a
// point copies the exact CSV text of a cell, Home and F are taken.
//
//   gui_detail_visual <output folder>      exit 0 pass, 4 fail
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "implot.h"
#include "imgui_internal.h"   // the child windows, to scroll them like a person would
#include "implot_internal.h"  // the plot rectangles, to put the mouse over the first plot

#include "detail_fixture.hpp"
#include "gui/app/d3d_host.hpp"
#include "gui/app/gui_fonts.hpp"
#include "gui/app/png_writer.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/window.hpp"
#include "gui/model/shell_actions.hpp"
#include "gui/panels/detail/target_detail_panel.hpp"

namespace {

using namespace sim::gui;

class RecordingActions final : public ShellActions {
 public:
  void raise(GuiEvent, const UserEventArgs&) override {}
  void set_speed(std::int64_t) override {}
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<sim::TrackId>, std::vector<std::int64_t>) override {}
  void open_screen(ScreenId) override {}
  void copy_text(std::string exact) override { copied.push_back(std::move(exact)); }
  std::vector<std::string> copied;
};

struct Frame {
  std::string name;
  bool truth = false;
  sim::Time t_disp = 0;
  std::vector<sim::TrackId> tracks;
  std::vector<std::int64_t> targets;
  bool hover = false;
  bool capped = false;  // live stores at a small GuiParams::history_max_looks: the history notice of 13.3b.6
  bool scroll_bottom = false;  // the detail windows scrolled to their last plots
};

// Scrolls every detail child window ("…/TARGET-DETAIL/<id>…") to its end, as a person would with the scroll bar.
void scroll_detail_windows_to_end() {
  ImGuiContext& g = *ImGui::GetCurrentContext();
  for (ImGuiWindow* w : g.Windows) {
    if ((w->Flags & ImGuiWindowFlags_ChildWindow) != 0 && std::strstr(w->Name, "TARGET-DETAIL/") != nullptr) {
      ImGui::SetScrollY(w, w->ScrollMax.y);
    }
  }
}

struct Checks {
  int failures = 0;
  void operator()(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "pass" : "FAIL", what.c_str());
    if (!ok) ++failures;
  }
};

// The top-most plot rectangle of the last frame (the detection-statistic plot of the first window).
std::optional<ImRect> first_plot_rect() {
  ImPlotContext* gp = ImPlot::GetCurrentContext();
  std::optional<ImRect> best;
  for (int i = 0; i < gp->Plots.GetBufSize(); ++i) {
    const ImPlotPlot* p = gp->Plots.GetByIndex(i);
    if (p == nullptr || p->PlotRect.GetWidth() <= 0.0f) continue;
    if (!best || p->PlotRect.Min.y < best->Min.y - 1.0f ||
        (std::abs(p->PlotRect.Min.y - best->Min.y) <= 1.0f && p->PlotRect.Min.x < best->Min.x)) {
      best = p->PlotRect;
    }
  }
  return best;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  Checks check;
  if (argc < 2) {
    std::fputs("usage: gui_detail_visual <output folder>\n", stderr);
    return 2;
  }
  const std::filesystem::path out_dir(argv[1]);
  std::error_code ec;
  std::filesystem::create_directories(out_dir, ec);
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  enable_per_monitor_dpi();

  MainWindow window;
  if (!window.create(L"gui_detail_visual", 1600, 1000, false)) return 1;
  D3dHost host;
  if (!host.create(window.hwnd())) return 1;
  RECT rc{};
  GetClientRect(window.hwnd(), &rc);
  const auto width = static_cast<float>(rc.right - rc.left);
  const auto height = static_cast<float>(rc.bottom - rc.top);
  host.resize(static_cast<unsigned>(width), static_cast<unsigned>(height));

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImPlot::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  ImFont* font = build_screen_font(load_font_resource(kResBaseFont), load_font_resource(kResHangulFont));
  if (font == nullptr) return 1;
  io.FontDefault = font;
  const unsigned dpi = window.dpi();
  apply_style(dpi, 1.0, Theme::DARK);
  ImGui_ImplDX11_Init(host.device(), host.context());
  const float scale = static_cast<float>((dpi == 0 ? 96u : dpi) / 96.0);

  // A 60 s run: target 3 with tracks 12 (k = 2, 4 Hz) and 15 (k = 1, 2 Hz, starts later), target 5 with track 21 (NCI,
  // k = 3, 2 Hz).
  const sim::Time t_end = 60'000'000;
  const std::vector<detail_fixture::SynthTrack> tracks{{12, 3, 1'000'000, 250'000, 236, 2, 7, false},
                                                       {15, 3, 18'000'000, 500'000, 80, 1, 8, false},
                                                       {21, 5, 4'000'000, 500'000, 110, 3, 9, true}};
  detail_fixture::Records rec;
  detail_fixture::synth_run(rec, tracks, t_end);
  detail_fixture::Records capped(300, 1000);
  detail_fixture::synth_run(capped, tracks, t_end);
  const RunStatic rs = detail_fixture::run_static(tracks, t_end);
  const std::vector<TrackRow> live{detail_fixture::track_row(12, sim::TrackStatus::CONFIRMED, "aircraft"),
                                   detail_fixture::track_row(15, sim::TrackStatus::CONFIRMED, "aircraft"),
                                   detail_fixture::track_row(21, sim::TrackStatus::CONFIRMED, "aircraft")};
  const std::vector<EvalTrackRow> eval{EvalTrackRow{12, 3, false, -1, false}, EvalTrackRow{15, 3, false, -1, false},
                                       EvalTrackRow{21, 5, false, -1, false}};
  const GuiParams gui;

  const std::vector<Frame> frames{
      {"operator_en_t30", false, 30'000'000, {12}, {}, false},
      {"operator_en_hover", false, 45'000'000, {12}, {}, true},
      {"operator_en_t15", false, 15'000'000, {12, 21}, {}, false},
      {"analyst_en_t50", true, 50'000'000, {21}, {3}, false},
      {"analyst_en_hover", true, 58'000'000, {12}, {}, true},
      {"operator_en_capped", false, 60'000'000, {21}, {}, false, true},
      {"analyst_en_t50_lower", true, 50'000'000, {21}, {3}, false, false, true},
  };

  std::unique_ptr<Panel> panel = panels::make_target_detail_panel();
  RecordingActions actions;
  Strings strings{};
  std::int64_t wall = 1'000'000;
  const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};
  std::printf("GUI_DETAIL_VISUAL %.0f x %.0f, scale %.2f\n", width, height, scale);

  for (const Frame& f : frames) {
    Selection sel;
    sel.tracks = f.tracks;
    sel.targets = f.targets;
    bool truth_drawn = false;
    std::string png_error = "not written";
    std::optional<ImRect> plot;
    bool copied = false;
    const int n_frames = f.hover ? 12 : 8;
    for (int frame = 0; frame < n_frames; ++frame) {
      window.pump();
      io.DisplaySize = ImVec2(width, height);
      io.DeltaTime = 1.0f / 60.0f;
      if (f.hover && frame >= 4 && plot) {  // the mouse at 60 % of the first plot's width, a third down
        io.AddMousePosEvent(plot->Min.x + 0.6f * plot->GetWidth(), plot->Min.y + 0.35f * plot->GetHeight());
      } else {
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
      }
      ImGui_ImplDX11_NewFrame();
      ImGui::NewFrame();
      if (f.scroll_bottom && frame >= 2) scroll_detail_windows_to_end();
      wall += 400'000;  // > 1 / GuiParams::text_refresh_hz: every frame may refresh its strings
      ViewModel vm;
      vm.source = f.capped ? ViewSource::LIVE : ViewSource::REPLAY;
      vm.state = f.capped ? GuiState::FINISHED : GuiState::REPLAY;
      vm.rs = &rs;
      vm.t_disp_us = f.t_disp;
      vm.wall_us = wall;
      vm.tracks = live;
      vm.eval_tracks = eval;
      vm.stores = f.capped ? &capped.stores : &rec.stores;
      vm.selection = &sel;
      vm.truth_shown = f.truth;
      vm.gui = &gui;
      // The screen window as the shell opens a floating screen: "<title>###TARGET-DETAIL".
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
      ImGui::SetNextWindowSize(ImVec2(width, height));
      const std::string title = std::string(strings.tr("panel.target_detail.title")) + "###TARGET-DETAIL";
      ImGui::Begin(title.c_str(), nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
      PanelContext ctx{vm, strings, actions, ScreenId::TARGET_DETAIL, scale, false};
      panel->draw(ctx);
      truth_drawn = ctx.truth_drawn;
      if (ctx.truth_drawn) {  // the shell's TRUTH badge (13.3.2)
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ts = ImGui::CalcTextSize("TRUTH");
        const float pad = 4.0f * scale;
        const ImVec2 a(wp.x + width - ts.x - 3.0f * pad - ImGui::GetStyle().ScrollbarSize, wp.y + ImGui::GetFrameHeight() + pad);
        const ImVec2 b(a.x + ts.x + 2.0f * pad, a.y + ts.y + pad);
        dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_FrameBg));
        dl->AddRect(a, b, ImGui::GetColorU32(ImGuiCol_Text), 0.0f, 0, std::max(1.0f, scale));
        dl->AddText(ImVec2(a.x + pad, a.y + pad * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), "TRUTH");
      }
      if (f.hover && frame == n_frames - 1) {  // Ctrl+C reaches the focused screen (13.3.6)
        const std::size_t before = actions.copied.size();
        copied = panel->on_shortcut(PanelShortcut::COPY, ctx) && actions.copied.size() == before + 1;
      }
      ImGui::End();
      ImGui::Render();
      host.begin_frame(clear);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      if (frame == n_frames - 1) {
        std::vector<std::uint8_t> px;
        unsigned w = 0;
        unsigned h = 0;
        if (host.read_back(&px, &w, &h)) {
          png_error = write_png_bgra(utf8_from_wide((out_dir / (L"gui_detail_" + std::filesystem::path(f.name).wstring() +
                                                                 L".png")).wstring()),
                                     px, w, h);
        }
      }
      host.present(0);
      if (frame < 4) plot = first_plot_rect();  // the layout settles in the first frames
    }
    check(png_error.empty(), f.name + ": frame written " + png_error);
    check(truth_drawn == f.truth, f.name + ": TRUTH flag " + (truth_drawn ? "set" : "not set"));
    if (f.hover) {
      check(copied, f.name + ": Ctrl+C over a point copied \"" + (actions.copied.empty() ? "" : actions.copied.back()) + "\"");
    }
  }
  {  // Home and F are the screen's shortcuts; Ctrl+F is not.
    ViewModel vm;
    PanelContext ctx{vm, strings, actions, ScreenId::TARGET_DETAIL, scale, false};
    check(panel->on_shortcut(PanelShortcut::FIT, ctx) && panel->on_shortcut(PanelShortcut::FOLLOW, ctx) &&
              !panel->on_shortcut(PanelShortcut::FILTER, ctx),
          "Home and F handled, Ctrl+F left to the shell");
  }
  check(!window.visible(), "the window was never shown");

  ImGui_ImplDX11_Shutdown();
  ImPlot::DestroyContext();
  ImGui::DestroyContext();
  host.destroy();
  window.destroy();
  CoUninitialize();
  std::printf("RESULT %s\n", check.failures == 0 ? "PASS" : "FAIL");
  return check.failures == 0 ? 0 : 4;
}
