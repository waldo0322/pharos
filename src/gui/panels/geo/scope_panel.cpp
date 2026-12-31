// SPDX-License-Identifier: MIT
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/geo/scope_panel.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <implot.h>
#include <pharos/geo.hpp>

#include "gui/display/colors.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/display_labels.hpp"
#include "gui/panels/geo/draw.hpp"
#include "gui/panels/geo/interact.hpp"
#include "gui/panels/geo/scene.hpp"
#include "gui/panels/geo/view.hpp"

namespace sim::gui::geoview {

namespace {

using display::Color;
using display::im_color;

constexpr float kClickSlopPx = 4.0f;
constexpr int kMaxScopeRings = 512;

Color line_color(Theme t) noexcept { return t == Theme::LIGHT ? Color::GREY_40 : display::kRingColor; }


class ScopePanel final : public RunObservation {
 public:
  explicit ScopePanel(GeoScreen s) : st_(s) {}
  void draw(PanelContext& ctx) override;
  Restore bookmark() override {
    return [this, limits = last_, restore = remember(st_.layers, st_.follow, st_.fit_pending, fitted_)] {
      restore();
      restored_limits_ = limits;
    };
  }
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override { return st_.shortcut(k, ctx); }

 private:
  std::vector<LabelItem> static_layers(ImDrawList* dl, const ViewModel& vm, const DrawStyle& ds) const;

  ScreenState st_;
  std::optional<AxisLimits> restored_limits_;
  bool fit_first_tracks_ = true;
  AxisLimits last_;  // limits of the previous frame (follow keeps their spans)
  AxisLimits fitted_;  // home limits of the last fit
};

// B-scope: FOV edges, range lines, receive-window lines. C-scope: the B, E frame with the tilt line e_b.
// Returns their labels, placed after the track labels.
std::vector<LabelItem> ScopePanel::static_layers(ImDrawList* dl, const ViewModel& vm, const DrawStyle& ds) const {
  const RunStatic& rs = *vm.rs;
  const GuiParams& g = vm.gui != nullptr ? *vm.gui : rs.gui;
  const GeoScreen s = st_.screen;
  const auto drawn = [&](Layer l) { return layer_drawn(st_.layers, l, s, vm.truth_shown); };
  const PlotMap map;
  const ImU32 line = im_color(line_color(ds.theme));
  const float thin = std::max(1.0f, ds.scale);
  const AxisLimits home = scope_home(s, rs, g);
  const ImVec2 plot_pos = ImPlot::GetPlotPos();
  const ImVec2 plot_size = ImPlot::GetPlotSize();
  const double h = ImGui::GetTextLineHeight();
  const Color text = display::muted_text(ds.theme);
  std::vector<LabelItem> labels;

  if (drawn(Layer::FOV)) {
    if (s == GeoScreen::B_SCOPE) {  // B = +-B_max
      for (const double b : {home.x0, home.x1}) {
        dl->AddLine(map.im(Vec2d{b, std::min(last_.y0, home.y0)}), map.im(Vec2d{b, std::max(last_.y1, home.y1)}), line,
                    thin);
      }
    } else {  // the B, E limits and the tilt line e_b (13.2.6)
      const ImVec2 a = map.im(Vec2d{home.x0, home.y0});
      const ImVec2 b = map.im(Vec2d{home.x1, home.y1});
      dl->AddRect(ImVec2(std::min(a.x, b.x), std::min(a.y, b.y)), ImVec2(std::max(a.x, b.x), std::max(a.y, b.y)), line,
                  0.0f, ImDrawFlags_None, thin);
      const double eb = sim::geo::rad_to_deg(rs.radar.e_b_rad);
      const ImVec2 t0 = map.im(Vec2d{last_.x0, eb});
      const ImVec2 t1 = map.im(Vec2d{last_.x1, eb});
      display::draw_dotted_line(dl, t0, t1, line, thin, 6.0f * ds.scale, 3.0f * ds.scale);
      labels.push_back({Vec2d{plot_pos.x + 4.0 * ds.scale, t0.y - h}, "Radar face tilt", text});
      if (ImPlot::IsPlotHovered() && std::abs(ImGui::GetMousePos().y - t0.y) <= 4 * ds.scale)
        ImGui::SetTooltip("Radar face tilt (°). The dashed line marks the elevation of the face normal.");
    }
  }
  if (s == GeoScreen::B_SCOPE && drawn(Layer::RECEIVE_WINDOW)) {

    const std::pair<double, const char*> lines[] = {{rs.radar.r_min_m, "Min range"},
                                                    {map_ranges(rs, g).window_m, "Max range"}};
    for (const auto& [r, name] : lines) {
      if (!(r > 0.0) || r / 1000.0 < last_.y0 || r / 1000.0 > last_.y1) continue;
      const ImVec2 a = map.im(Vec2d{last_.x0, r / 1000.0});
      const ImVec2 b = map.im(Vec2d{last_.x1, r / 1000.0});
      display::draw_dotted_line(dl, a, b, line, thin, 2.0f * ds.scale, 3.0f * ds.scale);
      const std::string label(name);
      const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
      labels.push_back({Vec2d{plot_pos.x + plot_size.x - ts.x - 4.0 * ds.scale, a.y - h}, label, text});
    }
  }
  return labels;
}

void ScopePanel::draw(PanelContext& ctx) {
  // The workspace's viewpoint widget is drawn immediately before this projection.
  auto vm = ctx.vm;
  if (ctx.navigation && run_slot == 1) vm.truth_shown = ctx.navigation->frame().view.truth_shown;
  if (st_.sync(vm)) fit_first_tracks_ = true;
  if (vm.rs == nullptr) {
    if (vm.state != GuiState::STARTING) ImGui::TextDisabled("%s", ctx.str.tr("geo.note.no_run"));
    return;
  }
  const GeoScreen s = st_.screen;
  const RunStatic& rs = *vm.rs;
  const GuiParams& g = vm.gui != nullptr ? *vm.gui : rs.gui;
  const DrawStyle ds{ctx.theme, ctx.scale};
  ImGui::PushID(this);
  const bool compact_controls = ctx.scale >= 1.5f;
  if (compact_controls && ImGui::Button("Map settings")) ImGui::OpenPopup("##map_settings");
  if (!compact_controls || ImGui::BeginPopup("##map_settings")) {
    toolbar(st_, ctx);
    if (draw_map_viewpoint) draw_map_viewpoint();
    if (compact_controls) ImGui::EndPopup();
  }
  map_status(st_, vm, investigation, ctx.str);
  if (draw_map_viewpoint) vm.truth_shown = ctx.navigation->frame().view.truth_shown;

  build_scene(vm, SceneOptions{s, PpiRangeAxis::SLANT, st_.layers}, st_.bw, st_.scene);
  st_.mark_record(vm, investigation);
  const std::vector<std::string> notes = note_lines(st_.scene, st_.layers, s, st_.bw.ok(), ctx.str);
  const MapRanges ranges = map_ranges(rs, g);
  AxisLimits home = scope_home(s, rs, g);
  if (s == GeoScreen::C_SCOPE && !st_.scene.tracks.empty()) {
    double lo = sim::geo::rad_to_deg(rs.radar.e_b_rad), hi = lo;
    for (const auto& track : st_.scene.tracks) {
      lo = std::min(lo, track.pos.y);
      hi = std::max(hi, track.pos.y);
    }
    home.y0 = 5 * std::floor((lo - 2.5) / 5);
    home.y1 = 5 * std::ceil((hi + 2.5) / 5);
  }
  std::optional<AxisLimits> set;
  // Until the user moves the B-scope, another run's range fits it again.
  const bool new_range = s == GeoScreen::B_SCOPE && last_ == fitted_ && home != fitted_;
  if (st_.fit_pending || new_range || (s == GeoScreen::C_SCOPE && fit_first_tracks_ && !st_.scene.tracks.empty())) {
    set = fitted_ = home;
    fit_first_tracks_ = st_.scene.tracks.empty();
    st_.fit_pending = false;
  } else if (st_.follow && vm.selection != nullptr) {
    if (const std::optional<Vec2d> p = follow_point(st_.scene, *vm.selection)) set = centre_limits(last_, *p);
  }

  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const ImVec2 size(std::max(avail.x, 64.0f), std::max(avail.y - geoview::legend_height(avail.x, ctx.scale, s, ctx.str), 64.0f));
  const auto drawn = [&](Layer l) { return layer_drawn(st_.layers, l, s, vm.truth_shown); };
  ImPlot::PushStyleColor(ImPlotCol_PlotBg, im_color(display::plot_background(ds.theme)));
  const char* x_label = ctx.str.tr("geo.axis.b_deg");
  const char* y_label = ctx.str.tr(s == GeoScreen::B_SCOPE ? K("geo.axis.slant_km") : K("geo.axis.e_deg"));
  if (ImPlot::BeginPlot("##geo_scope", size, ImPlotFlags_NoLegend | ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect)) {
    ImPlot::SetupAxes(x_label, y_label);
    ImPlot::SetupAxesLimits(home.x0, home.x1, home.y0, home.y1, ImPlotCond_Once);
    if (restored_limits_) { set = restored_limits_; restored_limits_.reset(); }
    if (set) ImPlot::SetupAxesLimits(set->x0, set->x1, set->y0, set->y1, ImPlotCond_Always);
    if (s == GeoScreen::B_SCOPE && drawn(Layer::RANGE_RINGS) && g.ppi_ring_step_m > 0) {
      // Let the axis draw the rings, so every visible line has its own range tick.
      const auto bounds = set.value_or(last_.y1 > last_.y0 ? last_ : home);
      const double step = g.ppi_ring_step_m / 1000.0;
      const double capacity = std::max(2.0, std::min<double>(kMaxScopeRings, size.y / (2 * ImGui::GetTextLineHeight())));
      const double spacing = step * std::max(1.0, std::ceil((bounds.y1 - bounds.y0) / (capacity * step)));
      const double first = std::floor(bounds.y0 / spacing) * spacing;
      std::vector<double> ticks;
      for (int i = 0; i < kMaxScopeRings && first + i * spacing <= bounds.y1 + spacing; ++i)
        ticks.push_back(first + i * spacing);
      if (!ticks.empty()) ImPlot::SetupAxisTicks(ImAxis_Y1, ticks.data(), static_cast<int>(ticks.size()));
    }
    const ImPlotRect lim = ImPlot::GetPlotLimits();  // ends the setup of this plot
    last_ = AxisLimits{lim.X.Min, lim.X.Max, lim.Y.Min, lim.Y.Max};

    ImPlot::PushPlotClipRect();
    ImDrawList* dl = ImPlot::GetPlotDrawList();
    const std::vector<LabelItem> static_labels = static_layers(dl, vm, ds);
    const PlotMap map;
    if (drawn(Layer::WEDGES)) {
      if (s == GeoScreen::B_SCOPE) {
        draw_bscope_wedges(dl, st_.scene, map, ranges.beam_m, ds);
      } else {
        draw_cscope_footprints(dl, st_.scene, map, ds);
      }
    }
    if (drawn(Layer::GATE) && st_.scene.gate) draw_bscope_gate(dl, *st_.scene.gate, map, ds);
    const ImVec2 pp = ImPlot::GetPlotPos();
    const ImVec2 ps = ImPlot::GetPlotSize();
    const Box bounds{pp.x, pp.y, pp.x + ps.x, pp.y + ps.y};
    std::vector<Box> occupied;
    draw_marks(dl, st_.scene, map, st_.layers, s, vm.truth_shown, ds, bounds, occupied, st_.picks, static_labels);
    ImPlot::PopPlotClipRect();

    const bool hovered = ImPlot::IsPlotHovered();
    if (hovered && (ImGui::IsMouseDragging(ImGuiMouseButton_Left) || ImGui::GetIO().MouseWheel != 0)) fit_first_tracks_ = false;
    if (hovered && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) st_.follow = false;
    if (ImPlot::IsAxisHovered(ImAxis_X1)) ImGui::SetTooltip("%s", ctx.str.tr("geo.axis.b_deg_tip"));
    if (ImPlot::IsAxisHovered(ImAxis_Y1))
      ImGui::SetTooltip("%s", ctx.str.tr(s == GeoScreen::B_SCOPE ? "geo.axis.slant_km_tip" : "geo.axis.e_deg_tip"));
    const ImGuiIO& io = ImGui::GetIO();
    const Vec2d mouse{io.MousePos.x, io.MousePos.y};
    std::optional<PickTarget> hit;
    if (hovered) {
      hit = nearest_pick(st_.picks, mouse, ds.pick_px());
      if (!hit && drawn(Layer::WEDGES)) {
        const ImPlotPoint q = ImPlot::GetPlotMousePos();
        hit = wedge_pick(s, st_.scene, Vec2d{q.x, q.y}, mouse, ranges.beam_m);
      }
      // A double click acts as Home (ImPlot's own fit has no plotted data to fit to).
      if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) st_.fit_pending = true;
    }
    const float slop = kClickSlopPx * ctx.scale;
    const bool clicked = hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                         io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < slop * slop;
    st_.interact(ctx, hit, clicked, io.KeyCtrl, *this);
    ImPlot::EndPlot();
  }
  ImPlot::PopStyleColor();
  if (st_.scene.truth_drawn) ctx.truth_drawn = true;
  draw_legend(st_.scene, st_.layers, s, vm.truth_shown, ds, ctx.str, {last_.x0,last_.y0,last_.x1,last_.y1}, ranges, rs.radar);
  ImGui::PopID();
}

}  // namespace

std::unique_ptr<Panel> make_scope_panel(GeoScreen s) { return std::make_unique<ScopePanel>(s); }

}  // namespace sim::gui::geoview
