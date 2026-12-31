// SPDX-License-Identifier: MIT
// The PPI and the B-scope drawn in a Dear ImGui context without a window: the range they open with, the length of a
// beam as drawn and under the mouse, what they show when the next run has another range, and the time that they name
// beside a selected record.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cfloat>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <imgui.h>
#include <imgui_internal.h>
#include <implot.h>
#include <implot_internal.h>

#include "gui/display/draw/symbols.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/geo/scene.hpp"
#include "gui/panels/geo/scope_panel.hpp"
#include "unit/gui_geo/world.hpp"
#include "unit/gui_tables/imgui_headless.hpp"

#if defined(GUI_GEO_HAVE_PPI)
namespace sim::gui::panels {
std::unique_ptr<Panel> make_ppi_panel();
}
#endif

using namespace sim::gui;
using namespace sim::gui::geoview;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using sim::Vec;

namespace {

// Far ends of the receive windows of dwells of 1.0 and 2.0 ms with a pulse of 93.6 us, in km.
constexpr double kShortWindowKm = 135.865942;
constexpr double kLongWindowKm = 285.762171;
constexpr sim::Time kNow = 10'000'000;

// A run with dwells of 1.0 to 2.0 ms. North of the radar lie track 1 at 40 km and track 2 at 100 km, and a beam of
// track 3 points there.
geo_test::World run_with_target_at(double range_km) {
  geo_test::World w;
  w.rs.radar.r_max_m = 1000.0 * kShortWindowKm;
  w.rs.radar.r_max_long_m = 1000.0 * kLongWindowKm;
  w.rs.target_range_max_m = 1000.0 * range_km;
  const auto table = geo_test::beamwidth_table();
  w.rs.radar.bw_two_way_b.assign(table.begin(), table.end());
  w.rs.radar.bw_two_way_e.assign(table.begin(), table.end());
  w.ds.gui.track_predict = TrackPredict::NONE;
  w.add_track(1, sim::TrackStatus::CONFIRMED, InitPhase::NONE, Vec<3>{{0, 40'000, 0}}, Vec<3>{{0, 0, 0}}, kNow);
  w.add_track(2, sim::TrackStatus::CONFIRMED, InitPhase::NONE, Vec<3>{{0, 100'000, 0}}, Vec<3>{{0, 0, 0}}, kNow);
  w.add_dwell(kNow - 100'000, "TRACK", 3, 90'000, 0.0, 0.0);
  w.wedges = {Wedge{kNow - 100'000, 90'000, 0.0, 0.0, false}};
  return w;
}

struct PlotContext {
  PlotContext() { ImPlot::CreateContext(); }
  ~PlotContext() { ImPlot::DestroyContext(); }
};

struct Screen {
  explicit Screen(std::unique_ptr<Panel> p) : panel(std::move(p)) {}
  tt::HeadlessImGui ui{1000.0f, 800.0f};
  PlotContext plot;
  tt::RecordingActions actions;
  Strings str;
  std::unique_ptr<Panel> panel;

  void frame(const geo_test::World& w) {
    const ViewModel vm = w.view(kNow);
    ui.frame([&] {
      PanelContext ctx{vm, str, actions, ScreenId::PPI};
      panel->draw(ctx);
    });
  }
  void home(const geo_test::World& w) {
    const ViewModel vm = w.view(kNow);
    PanelContext ctx{vm, str, actions, ScreenId::PPI};
    REQUIRE(panel->on_shortcut(PanelShortcut::FIT, ctx));
  }
  void wheel(const geo_test::World& w, float notches) {
    ui.mouse_at(500.0f, 400.0f);
    frame(w);
    ImGui::GetIO().AddMouseWheelEvent(0.0f, notches);
    frame(w);
    frame(w);
  }
  // The track that a click on the display selects.
  std::optional<sim::TrackId> click(const geo_test::World& w, double x, double y) {
    actions.selections.clear();
    ui.mouse_at(static_cast<float>(x), static_cast<float>(y));
    frame(w);
    ui.mouse_button(true);
    frame(w);
    ui.mouse_button(false);
    frame(w);
    if (actions.selections.empty() || actions.selections.back().size() != 1) return std::nullopt;
    return actions.selections.back().front();
  }
};

#if defined(GUI_GEO_HAVE_PPI)
// Scale of the PPI from the marks of tracks 1 and 2, which clicks on the vertical through the radar find.
struct Scale {
  double px_per_km = 0.0;
  double radar_row = 0.0;
  double row(double range_km) const { return radar_row - range_km * px_per_km; }
};

Scale scale_of(Screen& s, const geo_test::World& w) {
  double sum[3]{};
  int hits[3]{};
  for (double y = 60.0; y < 780.0; y += 2.0) {
    if (const auto id = s.click(w, 500.0, y); id && *id <= 2) {
      sum[*id] += y;
      ++hits[*id];
    }
  }
  REQUIRE(hits[1] > 0);
  REQUIRE(hits[2] > 0);
  const double at_40 = sum[1] / hits[1], at_100 = sum[2] / hits[2];
  const double px_per_km = (at_40 - at_100) / 60.0;
  return {px_per_km, at_40 + 40.0 * px_per_km};
}

// Upper end of the beam's filled sector in the last frame.
double beam_end_row(const geo_test::World& w) {
  display::BeamwidthTables tables;
  REQUIRE(tables.assign(w.rs.radar));
  GeoScene scene;
  build_scene(w.view(kNow), SceneOptions{GeoScreen::PPI, PpiRangeAxis::SLANT, LayerSet::defaults(GeoScreen::PPI)},
              tables, scene);
  REQUIRE(scene.wedges.size() == 1);
  const ImU32 color = display::im_color(scene.wedges.front().color, scene.wedges.front().alpha.fill);
  float top = FLT_MAX;
  for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists)
    for (const ImDrawVert& v : list->VtxBuffer)
      if (v.col == color) top = std::min(top, v.pos.y);
  REQUIRE(top < FLT_MAX);
  return top;
}
#endif

double b_scope_top_km() {
  ImPlotContext& plots = *ImPlot::GetCurrentContext();
  REQUIRE(plots.Plots.GetBufSize() == 1);
  return plots.Plots.GetByIndex(0)->YAxis(0).Range.Max;
}

}  // namespace

#if defined(GUI_GEO_HAVE_PPI)
TEST_CASE("The PPI and its beams reach 150 km with near targets and the longest dwell's window with far ones",
          "[gui_geo][panel]") {
  struct Case {
    double target_km, range_km, on_beam_km;
  };
  double px_per_km[3]{};
  int i = 0;
  for (const Case c : {Case{100.0, 150.0, 120.0}, Case{140.0, 150.0, 120.0}, Case{250.0, kLongWindowKm, 250.0}}) {
    CAPTURE(c.target_km);
    const geo_test::World w = run_with_target_at(c.target_km);
    Screen s(panels::make_ppi_panel());
    s.frame(w);
    const Scale k = scale_of(s, w);
    CHECK_THAT((k.radar_row - beam_end_row(w)) / k.px_per_km, WithinRel(c.range_km, 0.03));
    CHECK(s.click(w, 500.0, k.row(c.on_beam_km)) == 3);
    CHECK(s.click(w, 500.0, k.row(0.97 * c.range_km)) == 3);
    CHECK_FALSE(s.click(w, 500.0, k.row(1.03 * c.range_km)));
    px_per_km[i++] = k.px_per_km;
  }
  CHECK(px_per_km[1] == px_per_km[0]);
  CHECK_THAT(px_per_km[0] / px_per_km[2], WithinRel(kLongWindowKm / 150.0, 0.03));
}

TEST_CASE("The PPI fits the range of the next run until the user zooms", "[gui_geo][panel]") {
  const geo_test::World near_run = run_with_target_at(100.0), far_run = run_with_target_at(250.0);
  Screen s(panels::make_ppi_panel());
  s.frame(near_run);
  const Scale first = scale_of(s, near_run);
  const Scale fitted = scale_of(s, far_run);
  CHECK_THAT(first.px_per_km / fitted.px_per_km, WithinRel(kLongWindowKm / 150.0, 0.03));

  s.wheel(far_run, 1.0f);
  const Scale zoomed = scale_of(s, far_run);
  CHECK(zoomed.px_per_km > 1.1 * fitted.px_per_km);
  const Scale kept = scale_of(s, near_run);
  CHECK_THAT(kept.px_per_km, WithinRel(zoomed.px_per_km, 0.03));
  CHECK_THAT(kept.radar_row, WithinAbs(zoomed.radar_row, 5.0));

  s.home(near_run);
  CHECK_THAT(scale_of(s, near_run).px_per_km, WithinRel(first.px_per_km, 0.03));
}
#endif

TEST_CASE("The B-scope reaches 150 km with near targets and the longest dwell's window with far ones",
          "[gui_geo][panel]") {
  for (const auto& [target_km, range_km] :
       {std::pair{100.0, 150.0}, std::pair{140.0, 150.0}, std::pair{250.0, kLongWindowKm}}) {
    CAPTURE(target_km);
    const geo_test::World w = run_with_target_at(target_km);
    Screen s(make_scope_panel(GeoScreen::B_SCOPE));
    for (int i = 0; i < 3; ++i) s.frame(w);
    CHECK_THAT(b_scope_top_km(), WithinAbs(range_km, 1e-6));
  }
}

TEST_CASE("The B-scope fits the range of the next run until the user zooms", "[gui_geo][panel]") {
  const geo_test::World near_run = run_with_target_at(100.0), far_run = run_with_target_at(250.0);
  Screen s(make_scope_panel(GeoScreen::B_SCOPE));
  for (int i = 0; i < 3; ++i) s.frame(near_run);
  for (int i = 0; i < 3; ++i) s.frame(far_run);
  CHECK_THAT(b_scope_top_km(), WithinAbs(kLongWindowKm, 1e-6));

  s.wheel(far_run, 1.0f);
  const double zoomed = b_scope_top_km();
  CHECK(zoomed < kLongWindowKm - 1.0);
  for (int i = 0; i < 3; ++i) s.frame(near_run);
  CHECK(b_scope_top_km() == zoomed);

  s.home(near_run);
  for (int i = 0; i < 3; ++i) s.frame(near_run);
  CHECK_THAT(b_scope_top_km(), WithinAbs(150.0, 1e-6));
}

TEST_CASE("The map of a run that ended after its last snapshot names the time of that snapshot", "[gui_geo][panel]") {
  // An error of the policy ended the run. The map holds the snapshot of 10 s, not one of the end.
  const geo_test::World w = run_with_target_at(100.0);
  SnapshotHeader head;
  head.t_us = kNow;
  InspectedRecord record;
  record.job = 7;
  record.inspected = 9'500'000;
  const auto text = [&](std::unique_ptr<Panel> panel, GuiState state, Boundary boundary) {
    Screen s(std::move(panel));
    RunInspection inspection;
    inspection.select(record);
    dynamic_cast<RunObservation&>(*s.panel).investigation = &inspection;
    head.boundary = boundary;
    ViewModel vm = w.view(kNow);
    vm.head = &head;
    vm.state = state;
    std::string drawn;
    s.ui.frame([&] {
      PanelContext ctx{vm, s.str, s.actions, ScreenId::PPI};
      ImGui::LogToBuffer(0);
      s.panel->draw(ctx);
      drawn = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return drawn;
  };
  const auto check = [&](auto make) {
    const std::string selected = " · Selected: Job 7, at 9.500 s";
    CHECK(text(make(), GuiState::ABORTED, Boundary::INSTANT)
              .find("Map at 10.000 s, the last update before the run ended" + selected) != std::string::npos);
    for (const GuiState state : {GuiState::ABORTED, GuiState::FINISHED})
      CHECK(text(make(), state, Boundary::END).find("Map at end of run (10.000 s)" + selected) != std::string::npos);
    CHECK(text(make(), GuiState::PAUSED, Boundary::INSTANT).find("Map at 10.000 s (current time)" + selected) !=
          std::string::npos);
  };
  check([] { return make_scope_panel(GeoScreen::B_SCOPE); });
#if defined(GUI_GEO_HAVE_PPI)
  check([] { return panels::make_ppi_panel(); });
#endif
}
