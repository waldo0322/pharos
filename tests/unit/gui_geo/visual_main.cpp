// SPDX-License-Identifier: MIT
// Visual check of PPI, B-SCOPE and C-SCOPE (CH13 13.2.5, 13.2.6) without a person: a hidden window that is never
// shown and never takes focus (13.3b.9 hidden_window), the fake run source run to a few end times, the three screens
// drawn side by side through their Panel interface as the shell draws them, and one PNG per screen and case under
// --out. Cases: English analyst view with the mouse on the selected track (read-out tooltip, Ctrl+C),
// operator view, the GROUND range axis, and the fake run exactly as it publishes (no beamwidth table).
//
// The fake run source has no beamwidth tables, no detections and no F1 state. The augmented cases
// add them on the render side only: the CH06 two-way table (BLAIR-PI with the radar unit), DET
// rows near the dwell aims of the last 5 s, and one F1-lost binding. Exit code 0 when every machine check passes.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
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

#include <pharos/geo.hpp>

#include "gui/app/d3d_host.hpp"
#include "gui/app/gui_fonts.hpp"
#include "gui/app/panel.hpp"
#include "gui/app/png_writer.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/window.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/model/engine_session.hpp"
#include "gui/model/fake_run.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/geo/draw.hpp"
#include "gui/panels/geo/scene.hpp"
#include "gui/panels/geo/view.hpp"
#include "unit/gui_geo/world.hpp"

namespace sim::gui::panels {
std::unique_ptr<Panel> make_ppi_panel();
std::unique_ptr<Panel> make_b_scope_panel();
std::unique_ptr<Panel> make_c_scope_panel();
}  // namespace sim::gui::panels

namespace {

using namespace sim::gui;
using sim::Time;

struct RecordingActions final : ShellActions {
  void raise(GuiEvent, const UserEventArgs&) override {}
  void set_speed(std::int64_t) override {}
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<sim::TrackId> t, std::vector<std::int64_t> g) override {
    tracks = std::move(t);
    targets = std::move(g);
  }
  void open_screen(ScreenId) override {}
  void copy_text(std::string exact) override { copied = std::move(exact); }
  std::vector<sim::TrackId> tracks;
  std::vector<std::int64_t> targets;
  std::string copied;
};

struct Case {
  const char* name;
  bool truth;
  bool augment;
  Time t_end_us;
  PpiRangeAxis axis;
  bool hover;  // mouse on the selected track of the PPI, then Ctrl+C
};

// The fake run at maximum speed to its end; the session keeps the END snapshot and the record stores.
bool run_fake_to_end(EngineSession& s, Time t_end) {
  FakeRunConfig cfg;
  cfg.t_end_us = t_end;
  cfg.observer.speed_pm = 0;
  s.start([cfg](EngineChannels& ch) { return run_fake(ch, cfg); }, cfg.gui, false);
  std::vector<SystemEvent> ev;
  for (int i = 0; i < 600000; ++i) {
    ev.clear();
    if (s.poll_snapshot(ev)) {
      ev.clear();
      s.poll_done(GuiState::RUNNING, ev);
      return s.outcome() != nullptr && s.snapshot() != nullptr;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return false;
}

// Render-side additions of the augmented cases (see the file comment).
struct Augment {
  RunStatic rs;
  RecordStores stores;
  std::vector<EvalTrackRow> eval;
};

void augment(const ViewModel& vm, Augment& a) {
  a.rs = *vm.rs;
  const std::array<double, 601> table = geo_test::beamwidth_table();
  a.rs.radar.bw_two_way_b.assign(table.begin(), table.end());
  a.rs.radar.bw_two_way_e.assign(table.begin(), table.end());
  a.stores = *vm.stores;
  const RecordStore& dw = a.stores[Ring::DWELL];
  const Time t = vm.t_disp_us;
  std::uint64_t seq = a.stores[Ring::DET].last_seq();
  int search_n = 0;
  for (std::size_t i = geoview::lower_bound_time(dw, t - geoview::kDetectionWindowUs); i < dw.size(); ++i) {
    const Cell* d = dw.row(i);
    const std::string kind(a.stores.strings.text(d[geoview::col::kDwellKind]));
    const bool search = kind == "SEARCH";
    if (search && (search_n++ % 25) != 0) continue;
    std::vector<Cell> c = geo_test::empty_row(Ring::DET);
    const double b = cell_as_float(d[11]) + (search ? 0.004 : 0.0015 * std::sin(0.37 * static_cast<double>(i)));
    const double e = cell_as_float(d[12]) + (search ? 0.006 : -0.001);
    c[0] = cell_int(0);
    c[1] = cell_uint(seq + 1);
    c[2] = d[1];
    c[6] = d[6];
    if (!cell_empty(d[7])) c[7] = d[7];
    c[10] = d[13];
    c[14] = cell_float(e);
    c[15] = cell_float(b);
    c[16] = cell_float(sim::geo::deg_to_rad(0.25));
    c[17] = cell_float(sim::geo::deg_to_rad(0.18));
    c[23] = cell_string(geo_test::intern(a.stores, search ? "NONE" : "OWN"));
    if (!search && !cell_empty(d[7])) c[24] = d[7];
    a.stores[Ring::DET].append(++seq, c.data());
  }
  // Posterior columns for the LOOK rows (the fake writes none): the bound target's newest TRUTH record at or before
  // t_term, 40 m off, so that trails and ended tracks have positions. Fake TrackIds equal their TargetIds.
  const RecordStore& tr = a.stores[Ring::TRUTH];
  const RecordStore& lk = a.stores[Ring::LOOK];
  const int term = kRingTimeColumn[ring_index(Ring::LOOK)];
  RecordStore looks;
  looks.reset(Ring::LOOK, 0);
  for (std::size_t i = 0; i < lk.size(); ++i) {
    std::vector<Cell> row(lk.row(i), lk.row(i) + kRingColumns[ring_index(Ring::LOOK)]);
    if (!cell_empty(row[geoview::col::kLookTrack])) {
      const std::int64_t id = cell_as_int(row[geoview::col::kLookTrack]);
      const Time t_term = cell_as_int(row[term]);
      std::size_t j = geoview::upper_bound_time(tr, t_term);
      for (int n = 0; j > 0 && n < 256; ++n) {
        const Cell* c = tr.row(--j);
        if (cell_as_int(c[geoview::col::kTruthTarget]) != id) continue;
        row[geoview::col::kLookPost] = cell_int(t_term);
        for (int k = 0; k < 3; ++k) {
          const double off = k < 2 ? 40.0 * std::sin(0.9 * static_cast<double>(i) + k) : 0.0;
          row[static_cast<std::size_t>(geoview::col::kLookXe + k)] =
              cell_float(cell_as_float(c[geoview::col::kTruthPe + k]) + off);
        }
        break;
      }
    }
    looks.append(lk.seq(i), row.data());
  }
  a.stores[Ring::LOOK] = looks;
  a.eval.assign(vm.eval_tracks.begin(), vm.eval_tracks.end());
  if (!a.eval.empty()) a.eval.back().f1_lost = true;
}

void truth_badge(float scale) {  // as the shell draws it (13.3.2)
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

struct Screen {
  ScreenId id;
  const char* title_key;
  const char* token;
  std::unique_ptr<Panel> panel;
  ImVec2 pos, size;
  bool truth_drawn = false;
};

std::string crop_png(const std::string& path, const std::vector<std::uint8_t>& bgra, unsigned w, unsigned h, ImVec2 pos,
                     ImVec2 size) {
  const unsigned x0 = static_cast<unsigned>(std::max(0.0f, pos.x));
  const unsigned y0 = static_cast<unsigned>(std::max(0.0f, pos.y));
  const unsigned cw = std::min(w - x0, static_cast<unsigned>(size.x));
  const unsigned ch = std::min(h - y0, static_cast<unsigned>(size.y));
  std::vector<std::uint8_t> out(static_cast<std::size_t>(cw) * ch * 4);
  for (unsigned y = 0; y < ch; ++y) {
    std::copy_n(bgra.data() + (static_cast<std::size_t>(y0 + y) * w + x0) * 4, static_cast<std::size_t>(cw) * 4,
                out.data() + static_cast<std::size_t>(y) * cw * 4);
  }
  return write_png_bgra(path, out, cw, ch);
}

// Read the plot background drawn by the panel so the pointer follows the track when header text wraps.
std::optional<geoview::Canvas> painted_canvas(const ImDrawList& dl) {
  const ImU32 bg = display::im_color(display::plot_background(Theme::DARK));
  for (int i = 0; i + 3 < dl.VtxBuffer.Size; ++i) {
    const ImDrawVert* v = &dl.VtxBuffer[i];
    if (v[0].col == bg && v[1].col == bg && v[2].col == bg && v[3].col == bg &&
        v[0].pos.y == v[1].pos.y && v[0].pos.x == v[3].pos.x &&
        v[2].pos.x > v[0].pos.x && v[2].pos.y > v[0].pos.y) {
      return geoview::Canvas{v[0].pos.x, v[0].pos.y, v[2].pos.x - v[0].pos.x, v[2].pos.y - v[0].pos.y};
    }
  }
  return std::nullopt;
}

std::optional<ImVec2> ppi_track_px(const ViewModel& vm, const geoview::Canvas& c, sim::TrackId id) {
  geoview::GeoScene scene;
  geoview::LayerSet layers = geoview::LayerSet::defaults(geoview::GeoScreen::PPI);
  display::BeamwidthTables bw;
  bw.assign(vm.rs->radar);
  geoview::build_scene(vm, geoview::SceneOptions{geoview::GeoScreen::PPI, vm.gui->ppi_range_axis, layers}, bw, scene);
  const geoview::PpiCamera cam = geoview::fit_camera(c, vm.rs->radar.alpha_f_rad, vm.rs->radar.b_max_rad,
                                             vm.gui->ppi_max_range_m);
  for (const geoview::TrackMark& m : scene.tracks) {
    if (m.id != id) continue;
    const geoview::Vec2d p = display::to_screen(geoview::ppi_view(cam, c), m.pos);
    return ImVec2(static_cast<float>(p.x), static_cast<float>(p.y));
  }
  return std::nullopt;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  std::filesystem::path out_dir = L"gui_geo_visual";
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::wstring(argv[i]) == L"--out") out_dir = argv[i + 1];
  }
  std::error_code ec;
  std::filesystem::create_directories(out_dir, ec);
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  enable_per_monitor_dpi();
  MainWindow window;
  if (!window.create(L"PHAROS gui_geo visual check", 1600, 900, false)) return 1;
  D3dHost host;
  if (!host.create(window.hwnd())) return 1;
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
  const float scale = static_cast<float>((dpi == 0 ? 96u : dpi) / 96.0);
  apply_style(dpi, 1.0, Theme::DARK);
  ImGui_ImplWin32_Init(window.hwnd());
  ImGui_ImplDX11_Init(host.device(), host.context());

  const Case cases[] = {
      {"en_analyst_12s", true, true, 12'000'000, PpiRangeAxis::SLANT, true},
      {"en_operator_50s", false, true, 50'000'000, PpiRangeAxis::SLANT, false},
      {"en_ground_30s", true, true, 30'000'000, PpiRangeAxis::GROUND, false},
      {"en_fake_plain_30s", true, false, 30'000'000, PpiRangeAxis::SLANT, false},
  };
  int failures = 0;
  const auto check = [&failures](bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) ++failures;
  };
  const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};
  std::uint64_t epoch = 1;

  for (const Case& k : cases) {
    SteadyWallClock clock;
    EngineSession session(clock);
    if (!run_fake_to_end(session, k.t_end_us)) {
      check(false, std::string(k.name) + ": fake run reached its end");
      continue;
    }
    DisplayState ds;
    ds.gui.ppi_range_axis = k.axis;
    ds.truth_shown = k.truth;
    ds.selection.tracks = {2};
    ds.gui_epoch = epoch++;
    ViewModel vm;
    LiveViewBuilder builder;
    builder.build(vm, session.snapshot(), session.stores(), false, clock.now_us(), ds, GuiState::FINISHED);
    Augment aug;
    if (k.augment) {
      augment(vm, aug);
      vm.rs = &aug.rs;
      vm.stores = &aug.stores;
      vm.eval_tracks = aug.eval;
    }
    Strings str;
    RecordingActions actions;
    std::vector<Screen> screens;
    screens.push_back({ScreenId::PPI, "panel.ppi.title", "PPI", panels::make_ppi_panel(), {}, {}});
    screens.push_back({ScreenId::B_SCOPE, "panel.b_scope.title", "B-SCOPE", panels::make_b_scope_panel(), {}, {}});
    screens.push_back({ScreenId::C_SCOPE, "panel.c_scope.title", "C-SCOPE", panels::make_c_scope_panel(), {}, {}});

    std::optional<geoview::Canvas> canvas;
    for (int frame = 0; frame < 8; ++frame) {
      ImGui_ImplDX11_NewFrame();
      ImGui_ImplWin32_NewFrame();
      const ImVec2 d = io.DisplaySize;
      screens[0].pos = ImVec2(0, 0);
      screens[0].size = ImVec2(std::floor(d.x * 0.5f), d.y);
      screens[1].pos = ImVec2(screens[0].size.x, 0);
      screens[1].size = ImVec2(d.x - screens[0].size.x, std::floor(d.y * 0.5f));
      screens[2].pos = ImVec2(screens[0].size.x, screens[1].size.y);
      screens[2].size = ImVec2(screens[1].size.x, d.y - screens[1].size.y);
      if (k.hover && frame >= 3 && canvas) {
        if (const std::optional<ImVec2> m = ppi_track_px(vm, *canvas, 2)) io.AddMousePosEvent(m->x, m->y);
        if (frame == 4 || frame == 5) io.AddMouseButtonEvent(ImGuiMouseButton_Left, frame == 4);  // a click
      } else {
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);  // no mouse over the window
      }
      ImGui::NewFrame();
      for (Screen& s : screens) {
        ImGui::SetNextWindowPos(s.pos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(s.size, ImGuiCond_Always);
        const std::string name = std::string(str.tr(s.title_key)) + "###" + s.token;
        if (ImGui::Begin(name.c_str(), nullptr,
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                             ImGuiWindowFlags_NoSavedSettings)) {
          PanelContext ctx{vm, str, actions, s.id, scale, false};
          s.panel->draw(ctx);
          if (s.id == ScreenId::PPI && k.hover) canvas = painted_canvas(*ImGui::GetWindowDrawList());
          s.truth_drawn = ctx.truth_drawn;
          if (ctx.truth_drawn) truth_badge(scale);
        }
        ImGui::End();
      }
      ImGui::Render();
      host.begin_frame(clear);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      if (frame == 7) {
        std::vector<std::uint8_t> px;
        unsigned w = 0, h = 0;
        const bool got = host.read_back(&px, &w, &h);
        check(got, std::string(k.name) + ": back buffer read");
        for (const Screen& s : screens) {
          if (!got) break;
          std::string tok(s.token);
          for (char& ch : tok) ch = ch == '-' ? '_' : static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
          const std::filesystem::path file = out_dir / (std::string("gui_geo_") + k.name + "_" + tok + ".png");
          const std::string err = crop_png(utf8_from_wide(file.wstring()), px, w, h, s.pos, s.size);
          check(err.empty(), std::string(k.name) + ": wrote " + utf8_from_wide(file.filename().wstring()) +
                                 (err.empty() ? "" : " (" + err + ")"));
        }
      }
      host.present(0);
    }
    // REQ-GUI-022 / 033: the TRUTH badge follows the truth display on every geographic screen.
    for (const Screen& s : screens) {
      check(s.truth_drawn == k.truth, std::string(k.name) + ": " + s.token + " truth element drawn = " +
                                          (k.truth ? "yes" : "no"));
    }
    if (k.hover) {
      PanelContext ctx{vm, str, actions, ScreenId::PPI, scale, false};
      const bool handled = screens[0].panel->on_shortcut(PanelShortcut::COPY, ctx);
      check(handled && actions.copied.find("track_id\t2\n") != std::string::npos,
            std::string(k.name) + ": Ctrl+C on the hovered track copies its LOOK record");
      // 13.2.0: the click selects track 2 and, in the analyst view, its bound target (fake: TargetId 2).
      check(actions.tracks == std::vector<sim::TrackId>{2} && actions.targets == std::vector<std::int64_t>{2},
            std::string(k.name) + ": a click on track 2 selects TrackId 2 and TargetId 2");
    }
    session.reset();
  }
  check(!window.visible() && GetForegroundWindow() != window.hwnd(), "window never shown, never in the foreground");

  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImPlot::DestroyContext();
  ImGui::DestroyContext();
  host.destroy();
  window.destroy();
  CoUninitialize();
  std::printf("%s: %d failure(s)\n", failures == 0 ? "PASS" : "FAIL", failures);
  return failures == 0 ? 0 : 4;
}
