// SPDX-License-Identifier: MIT
// PPI screen (CH13 13.2.5): the plan position indicator on the window draw list (ImPlot has no polar plot, 13.1.2).
// North up, east right (00 0.9). Plot coordinates EQ-13-014 with the SLANT or GROUND range axis, pixels EQ-13-015.
// The eleven layers of the 13.2.5 table, each with its toggle; wheel zoom about the cursor, drag pan (left or right
// button), Home fits the field of view, F follows the selected track; a click selects (13.2.0), the mouse read-out
// shows the nearest record row (13.4.4) and Ctrl+C copies it.
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>

#include "gui/app/panel.hpp"
#include "gui/display/colors.hpp"
#include "gui/display/coords.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/display_labels.hpp"
#include "gui/panels/geo/draw.hpp"
#include "gui/panels/geo/interact.hpp"
#include "gui/panels/geo/scene.hpp"
#include "gui/panels/geo/view.hpp"

namespace sim::gui {
namespace {

namespace gv = geoview;
using display::Color;
using display::im_color;
using gv::Layer;
using gv::Vec2d;

constexpr double kWheelZoom = 1.2;    // zoom factor per wheel notch
constexpr double kRingMinPx = 8.0;    // rings closer than this on screen are thinned (every m-th ring)
constexpr float kClickSlopPx = 4.0f;  // a press that moves less than this is a click, not a drag

Color line_color(Theme t) noexcept { return t == Theme::LIGHT ? Color::GREY_40 : display::kRingColor; }

ImVec2 iv(Vec2d p) noexcept { return ImVec2(static_cast<float>(p.x), static_cast<float>(p.y)); }


class PpiPanel final : public RunObservation {
 public:
  void draw(PanelContext& ctx) override;
  Restore bookmark() override {
    return remember(st_.layers, st_.follow, st_.fit_pending, cam_, axis_, moved_, fit_w_, fit_h_, fit_range_m_);
  }
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override { return st_.shortcut(k, ctx); }

 private:
  std::vector<gv::LabelItem> static_layers(ImDrawList* dl, const ViewModel& vm, const gv::Canvas& c,
                                           const gv::DrawStyle& ds, const Strings& str) const;

  gv::ScreenState st_{gv::GeoScreen::PPI};
  PpiRangeAxis axis_ = PpiRangeAxis::SLANT;
  gv::PpiCamera cam_;
  bool moved_ = false;       // the user zoomed, panned or followed since the last fit
  double fit_w_ = 0.0, fit_h_ = 0.0;  // canvas size of the last fit
  double fit_range_m_ = 0.0;          // MapRanges::fit_m of the last fit
};

// FOV edges, range rings and receive-window rings (13.2.5). Returns their labels (km text,
// receive-window limits). Selected track IDs get first choice, then boundaries and other track labels.
std::vector<gv::LabelItem> PpiPanel::static_layers(ImDrawList* dl, const ViewModel& vm, const gv::Canvas& c,
                                                   const gv::DrawStyle& ds, const Strings& str) const {
  const RunStatic& rs = *vm.rs;
  const GuiParams& g = vm.gui != nullptr ? *vm.gui : rs.gui;
  const gv::MapRanges ranges = gv::map_ranges(rs, g);
  const display::PpiView v = gv::ppi_view(cam_, c);
  const auto drawn = [&](Layer l) { return gv::layer_drawn(st_.layers, l, gv::GeoScreen::PPI, vm.truth_shown); };
  const ImU32 line = im_color(line_color(ds.theme));
  const float thin = std::max(1.0f, ds.scale);
  const double af = rs.radar.alpha_f_rad;
  const double h = ImGui::GetTextLineHeight();
  const Color text = display::muted_text(ds.theme);
  std::vector<gv::LabelItem> labels;
  // A label is written only where its ring is on screen (place_labels keeps it inside the canvas).
  const auto on_canvas = [&c](Vec2d p) { return p.x >= c.x0 && p.x <= c.x0 + c.w && p.y >= c.y0 && p.y <= c.y0 + c.h; };

  if (drawn(Layer::FOV)) {
    const Vec2d o = display::to_screen(v, Vec2d{0.0, 0.0});
    for (const double side : {-1.0, 1.0}) {
      const Vec2d e = display::to_screen(v, display::ppi_polar(ranges.fit_m, af + side * rs.radar.b_max_rad));
      dl->AddLine(iv(o), iv(e), line, thin);
      if (side > 0) for (double part : {.65, .4, .2}) {
        const Vec2d anchor{o.x + part * (e.x-o.x), o.y + part * (e.y-o.y)};
        if (on_canvas(anchor)) { labels.push_back({anchor, "Field of view", text}); break; }
      }
    }
  }
  if (drawn(Layer::RECEIVE_WINDOW)) {
    const std::pair<double, const char*> rings[] = {{rs.radar.r_min_m, str.tr("geo.note.minimum")},
                                                    {ranges.window_m, str.tr("geo.note.maximum")}};
    for (const auto& [rho, name] : rings) {
      if (!(rho > 0.0)) continue;
      display::draw_ppi_ring(dl, v, rho, true, ds.theme, thin);
      // The receive-window ring is drawn around the full plot. Its visible arc may lie outside the field of view.
      for (int sample = 0; sample < 72; ++sample) {
        const double side = rho == ranges.window_m ? 1.0 : -1.0;
        const double angle = af + side * (rs.radar.b_max_rad + .04) + sample * std::numbers::pi / 36;
        const Vec2d p = display::to_screen(v, display::ppi_polar(rho, angle));
        if (on_canvas(p)) {
          labels.push_back({Vec2d{p.x + 3.0 * ds.scale, p.y}, name, text});
          break;
        }
      }
    }
  }
  if (drawn(Layer::RANGE_RINGS)) {
    for (const double rho : gv::ring_radii(cam_, c, g.ppi_ring_step_m, kRingMinPx * ds.scale)) {
      display::draw_ppi_ring(dl, v, rho, false, ds.theme, thin);
      const Vec2d p = display::to_screen(v, display::ppi_polar(rho, af - rs.radar.b_max_rad - 0.04));
      if (!on_canvas(p)) continue;
      labels.push_back({Vec2d{p.x + 3.0 * ds.scale, p.y - h},
                        plain_number(rho / 1000.0) + " km", text});
    }
  }
  return labels;
}

void PpiPanel::draw(PanelContext& ctx) {
  // The workspace's viewpoint widget is drawn immediately before this projection.
  auto vm = ctx.vm;
  if (ctx.navigation && run_slot == 1) vm.truth_shown = ctx.navigation->frame().view.truth_shown;
  if (st_.sync(vm)) axis_ = (vm.gui != nullptr ? *vm.gui : GuiParams{}).ppi_range_axis;
  if (vm.rs == nullptr) {
    if (vm.state != GuiState::STARTING) ImGui::TextDisabled("%s", ctx.str.tr("geo.note.no_run"));
    return;
  }
  const RunStatic& rs = *vm.rs;
  const GuiParams& g = vm.gui != nullptr ? *vm.gui : rs.gui;
  const gv::DrawStyle ds{ctx.theme, ctx.scale};
  ImGui::PushID(this);

  const bool compact_controls = ctx.scale >= 1.5f;
  if (compact_controls && ImGui::Button("Map settings")) ImGui::OpenPopup("##map_settings");
  if (!compact_controls || ImGui::BeginPopup("##map_settings")) {
    gv::toolbar(st_, ctx);
    const auto axis_label = [&](PpiRangeAxis axis) { return ctx.str.tr(axis == PpiRangeAxis::SLANT ? "geo.note.direct" : "geo.note.ground"); };
    const float width = ImGui::CalcTextSize(axis_label(PpiRangeAxis::GROUND)).x + ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().FramePadding.x;
    if (ImGui::GetItemRectMax().x + width + ImGui::CalcTextSize("Range axis").x + 20 * ctx.scale <
        ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(ctx.str.tr("geo.toolbar.axis"));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(width);
    if (ui::value_combo("##axis", axis_label(axis_))) {
      for (auto axis : {PpiRangeAxis::SLANT, PpiRangeAxis::GROUND}) {
        if (ImGui::Selectable(axis_label(axis), axis == axis_)) axis_ = axis;
        ImGui::SetItemTooltip("%s", ctx.str.tr(axis == PpiRangeAxis::SLANT ? "geo.note.direct_tip" : "geo.note.ground_tip"));
      }
      ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("%s", ctx.str.tr("geo.toolbar.axis_tip"));
    if (draw_map_viewpoint) draw_map_viewpoint();
    if (compact_controls) ImGui::EndPopup();
  }
  gv::map_status(st_, vm, investigation, ctx.str);
  if (draw_map_viewpoint) vm.truth_shown = ctx.navigation->frame().view.truth_shown;

  gv::build_scene(vm, gv::SceneOptions{gv::GeoScreen::PPI, axis_, st_.layers}, st_.bw, st_.scene);
  st_.mark_record(vm, investigation);
  const std::vector<std::string> notes = gv::note_lines(st_.scene, st_.layers, gv::GeoScreen::PPI, st_.bw.ok(),
                                                        ctx.str);

  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const ImVec2 size(std::max(avail.x, 64.0f), std::max(avail.y - geoview::legend_height(avail.x, ctx.scale, gv::GeoScreen::PPI, ctx.str), 64.0f));
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##ppi_canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const bool hovered = ImGui::IsItemHovered();
  const bool active = ImGui::IsItemActive();
  const bool released = ImGui::IsItemDeactivated();
  ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);  // the wheel zooms the plot, it does not scroll the window
  const gv::Canvas c{p0.x, p0.y, size.x, size.y};
  const ImGuiIO& io = ImGui::GetIO();
  const Vec2d mouse{io.MousePos.x, io.MousePos.y};

  const gv::MapRanges ranges = gv::map_ranges(rs, g);
  // Home fits the field of view; until the user moves the view, a docking or window resize or another run's range
  // fits it again.
  if (st_.fit_pending || (!moved_ && (c.w != fit_w_ || c.h != fit_h_ || ranges.fit_m != fit_range_m_))) {
    cam_ = gv::fit_camera(c, rs.radar.alpha_f_rad, rs.radar.b_max_rad, ranges.fit_m);
    st_.fit_pending = false;
    moved_ = false;
    fit_w_ = c.w;
    fit_h_ = c.h;
    fit_range_m_ = ranges.fit_m;
  }
  if (hovered && io.MouseWheel != 0.0f) {
    cam_ = gv::zoom_camera(cam_, c, mouse, std::pow(kWheelZoom, io.MouseWheel));
    moved_ = true;
  }
  if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Left) || ImGui::IsMouseDragging(ImGuiMouseButton_Right))) {
    cam_ = gv::pan_camera(cam_, Vec2d{io.MouseDelta.x, io.MouseDelta.y});
    moved_ = true;
    st_.follow = false;  // a manual pan ends following
  }
  if (st_.follow && vm.selection != nullptr) {
    if (const std::optional<Vec2d> p = gv::follow_point(st_.scene, *vm.selection)) {
      cam_ = gv::centre_camera(cam_, *p);
      moved_ = true;
    }
  }
  const display::PpiView v = gv::ppi_view(cam_, c);

  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 p1(p0.x + size.x, p0.y + size.y);
  dl->PushClipRect(p0, p1, true);
  dl->AddRectFilled(p0, p1, im_color(display::plot_background(ds.theme)));
  const std::vector<gv::LabelItem> static_labels = static_layers(dl, vm, c, ds, ctx.str);
  const auto drawn = [&](Layer l) { return gv::layer_drawn(st_.layers, l, gv::GeoScreen::PPI, vm.truth_shown); };
  if (drawn(Layer::WEDGES)) gv::draw_ppi_wedges(dl, st_.scene, v, ranges.beam_m, ds);
  if (drawn(Layer::GATE) && st_.scene.gate) gv::draw_ppi_gate(dl, *st_.scene.gate, v, ds);
  const gv::Box bounds{c.x0, c.y0, c.x0 + c.w, c.y0 + c.h};
  std::vector<gv::Box> occupied;
  gv::draw_marks(dl, st_.scene, gv::PpiMap(v), st_.layers, gv::GeoScreen::PPI, vm.truth_shown, ds, bounds, occupied,
                 st_.picks, static_labels);
  dl->PopClipRect();

  std::optional<gv::PickTarget> hit;
  if (hovered) {
    hit = gv::nearest_pick(st_.picks, mouse, ds.pick_px());
    if (!hit && drawn(Layer::WEDGES)) {
      hit = gv::wedge_pick(gv::GeoScreen::PPI, st_.scene, display::from_screen(v, mouse), mouse, ranges.beam_m);
    }
  }
  const float slop = kClickSlopPx * ctx.scale;
  const bool clicked = released && hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                       io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < slop * slop;
  st_.interact(ctx, hit, clicked, io.KeyCtrl, *this);
  if (st_.scene.truth_drawn) ctx.truth_drawn = true;
  const auto lo = display::from_screen(v, {c.x0, c.y0 + c.h});
  const auto hi = display::from_screen(v, {c.x0 + c.w, c.y0});
  gv::draw_legend(st_.scene, st_.layers, gv::GeoScreen::PPI, vm.truth_shown, ds, ctx.str,
                  {std::min(lo.x,hi.x),std::min(lo.y,hi.y),std::max(lo.x,hi.x),std::max(lo.y,hi.y)}, ranges, rs.radar);
  ImGui::PopID();
}

}  // namespace

namespace panels {
std::unique_ptr<Panel> make_ppi_panel() { return std::make_unique<PpiPanel>(); }
}  // namespace panels

}  // namespace sim::gui
