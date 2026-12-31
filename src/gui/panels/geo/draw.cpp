// SPDX-License-Identifier: MIT
#include "gui/app/map_legend.hpp"
#include "gui/model/display_text.hpp"
#include "gui/panels/geo/draw.hpp"
#include "gui/panels/runctl/disclosure_button.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include <implot.h>
#include <pharos/geo.hpp>

#include "core/constants.hpp"
#include "gui/display/display_labels.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/display/draw/text_cell.hpp"
#include "gui/display/geometry.hpp"

namespace sim::gui::geoview {

namespace {

using display::Color;
using display::im_color;

constexpr float kArcStepPx = 4.0f;
constexpr double kTrailAlpha = 0.7;
constexpr double kTruthTrailAlpha = 0.5;
constexpr int kMinReadoutRows = 12;
ImVec2 iv(Vec2d p) noexcept { return ImVec2(static_cast<float>(p.x), static_cast<float>(p.y)); }

Color running_outline(Theme t) noexcept { return t == Theme::LIGHT ? Color::BLACK : display::kRunningOutlineColor; }

void polyline(ImDrawList* dl, std::span<const Vec2d> pts, ImU32 col, float w, bool closed) {
  if (pts.size() < 2) return;
  std::vector<ImVec2> p;
  p.reserve(pts.size());
  for (const Vec2d& q : pts) p.push_back(iv(q));
  dl->AddPolyline(p.data(), static_cast<int>(p.size()), col, w, closed ? ImDrawFlags_Closed : ImDrawFlags_None);
}

void convex_fill(ImDrawList* dl, std::span<const Vec2d> pts, ImU32 col) {
  if (pts.size() < 3) return;
  std::vector<ImVec2> p;
  p.reserve(pts.size());
  for (const Vec2d& q : pts) p.push_back(iv(q));
  dl->AddConvexPolyFilled(p.data(), static_cast<int>(p.size()), col);
}

std::vector<Vec2d> to_px(const PixelMap& map, std::span<const Vec2d> data) {
  std::vector<Vec2d> out;
  out.reserve(data.size());
  for (const Vec2d& d : data) out.push_back(map.px(d));
  return out;
}

// 13.4.6: the 64 vertices are made in data coordinates; on the PPI the EQ-13-015 map of those vertices is the
// rotation by -phi in pixels (equal axis scales, y flipped), on the scopes it is ImPlot's axis transform.
std::vector<Vec2d> ellipse_px(const PixelMap& map, const display::Ellipse& e) {
  std::vector<Vec2d> out;
  out.reserve(display::kScopeEllipseVertices);
  for (int j = 0; j < display::kScopeEllipseVertices; ++j) out.push_back(map.px(display::ellipse_vertex(e, j)));
  return out;
}

// EQ-13-017 footprint: the axis-aligned ellipse about the aim with the two half beamwidths, 64 vertices in (B, E) deg.
std::vector<Vec2d> footprint_px(const PixelMap& map, const display::Footprint& f) {
  std::vector<Vec2d> out;
  out.reserve(display::kScopeEllipseVertices);
  for (int j = 0; j < display::kScopeEllipseVertices; ++j) {
    const double s = constants::TWO_PI * j / display::kScopeEllipseVertices;
    const Vec2d v{f.centre_deg.x + f.semi_b_deg * std::cos(s), f.centre_deg.y + f.semi_e_deg * std::sin(s)};
    out.push_back(map.px(v));
  }
  return out;
}

Color glyph_color(display::TrackGlyph g) noexcept { return display::track_glyph_style(g).color; }

void rect(ImDrawList* dl, Vec2d a, Vec2d b, ImU32 fill, ImU32 outline, float w) {
  const ImVec2 lo(static_cast<float>(std::min(a.x, b.x)), static_cast<float>(std::min(a.y, b.y)));
  const ImVec2 hi(static_cast<float>(std::max(a.x, b.x)), static_cast<float>(std::max(a.y, b.y)));
  if (fill != 0) dl->AddRectFilled(lo, hi, fill);
  if (outline != 0) dl->AddRect(lo, hi, outline, 0.0f, ImDrawFlags_None, w);
}

ImU32 wedge_outline(const WedgeItem& w, Theme t) noexcept {
  return t == Theme::LIGHT ? display::series_color(w.color, t) : im_color(w.color, w.running ? 1. : w.alpha.outline);
}

float wedge_outline_px(const WedgeItem& w, const DrawStyle& st) noexcept {
  return (w.running ? 2.5f : 1.0f) * st.scale;
}

}  // namespace

ImVec2 PixelMap::im(Vec2d data) const { return iv(px(data)); }

Vec2d PpiMap::px(Vec2d data) const { return display::to_screen(v_, data); }

Vec2d PlotMap::px(Vec2d data) const {
  const ImVec2 p = ImPlot::PlotToPixels(data.x, data.y);
  return Vec2d{p.x, p.y};
}

Box draw_label(ImDrawList* dl, Vec2d at_px, std::string_view text, Color color) {
  const ImVec2 size = ImGui::CalcTextSize(text.data(), text.data() + text.size());
  dl->AddRectFilled(iv({at_px.x - 1, at_px.y}), iv({at_px.x + size.x + 1, at_px.y + size.y}), ImGui::GetColorU32(ImGuiCol_WindowBg, .9f));
  dl->AddText(iv(at_px), im_color(color), text.data(), text.data() + text.size());
  return Box{at_px.x, at_px.y, at_px.x + size.x, at_px.y + size.y};
}

void place_labels(ImDrawList* dl, std::span<const LabelItem> items, const Box& bounds, std::vector<Box>& occupied, bool adjust) {
  for (const LabelItem& l : items) {
    const ImVec2 size = ImGui::CalcTextSize(l.text.c_str());
    for (const int offset : {0, -1, 1}) {
      const double y = l.at.y + offset * size.y;
      const Box b = clamp_box(Box{l.at.x, y, l.at.x + size.x, y + size.y}, bounds);
      if (box_free(b, occupied)) {
        draw_label(dl, Vec2d{b.x0, b.y0}, l.text, l.color);
        occupied.push_back(b);
        break;
      }
      if (!adjust) break;
    }
  }
}

void draw_marks(ImDrawList* dl, const GeoScene& scene, const PixelMap& map, const LayerSet& layers, GeoScreen s,
                bool truth_shown, const DrawStyle& st, const Box& bounds, std::vector<Box>& occupied,
                std::vector<PickTarget>& picks) {
  draw_marks(dl, scene, map, layers, s, truth_shown, st, bounds, occupied, picks, {});
}

void draw_marks(ImDrawList* dl, const GeoScene& scene, const PixelMap& map, const LayerSet& layers, GeoScreen s,
                bool truth_shown, const DrawStyle& st, const Box& bounds, std::vector<Box>& occupied,
                std::vector<PickTarget>& picks, std::span<const LabelItem> boundaries) {
  const auto drawn = [&](Layer l) { return layer_drawn(layers, l, s, truth_shown); };
  const display::SymbolStyle sym{st.theme, st.symbol_px(), st.line_px(), !scene.wedges.empty()};
  const float thin = std::max(1.0f, st.scale);

  if (drawn(Layer::TRAIL)) {
    for (const TrackMark& m : scene.tracks) {
      const std::vector<Vec2d> pts = thin_trail(to_px(map, m.trail));
      polyline(dl, pts, im_color(glyph_color(m.glyph), kTrailAlpha), thin, false);
    }
  }
  if (drawn(Layer::ELLIPSE)) {
    for (const TrackMark& m : scene.tracks) {
      if (!m.ellipse) continue;
      polyline(dl, ellipse_px(map, *m.ellipse), im_color(glyph_color(m.glyph)), thin, true);
    }
  }
  const bool truth = drawn(Layer::TRUTH);
  if (truth) {
    if (drawn(Layer::TRAIL)) {
      for (const TruthMark& m : scene.truth) {
        const std::vector<Vec2d> pts = thin_trail(to_px(map, m.trail));
        polyline(dl, pts, im_color(display::truth_symbol_color(st.theme), kTruthTrailAlpha), thin, false);
      }
    }
  }
  std::vector<LabelItem> search_letters;
  if (drawn(Layer::DETECTIONS)) {
    for (std::size_t i = 0; i < scene.detections.size(); ++i) {
      const DetMark& d = scene.detections[i];
      const Vec2d c = map.px(d.pos);
      const Vec2d cx = map.px(Vec2d{d.pos.x + d.sigma_b_deg, d.pos.y});
      const Vec2d cy = map.px(Vec2d{d.pos.x, d.pos.y + d.sigma_e_deg});
      display::draw_detection(dl, iv(c), static_cast<float>(std::fabs(cx.x - c.x)),
                              static_cast<float>(std::fabs(cy.y - c.y)), d.filled, sym);
      if (d.selected) dl->AddCircle(iv(c), st.pick_px(), ImGui::GetColorU32(ImGuiCol_PlotHistogram), 0, 2 * st.scale);
      if (d.search) {  // letter S beside search detections, in a text colour
        search_letters.push_back(LabelItem{Vec2d{c.x + 3.0 * st.scale, c.y}, "S", display::muted_text(st.theme)});
      }
      picks.push_back(PickTarget{PickKind::DETECTION, i, c});
    }
  }
  if (drawn(Layer::VELOCITY)) {
    for (const TrackMark& m : scene.tracks) {
      if (m.ended || !m.leader_end) continue;
      dl->AddLine(map.im(m.pos), map.im(*m.leader_end), im_color(glyph_color(m.glyph)), thin);
    }
  }
  const auto mouse = ImGui::GetMousePos();
  const double radius = sym.radius_px + 3.0 * st.scale;
  auto under_pointer = [&](Vec2d p) {
    return ImGui::IsWindowHovered() && std::hypot(mouse.x - p.x, mouse.y - p.y) <= radius;
  };
  std::vector<LabelItem> selected_labels, track_labels;
  {
    // Live tracks come first in the scene, then the ended ones; labels go in TrackId order over both (13.2.5).
    std::vector<std::size_t> order(scene.tracks.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&scene](std::size_t a, std::size_t b) { return scene.tracks[a].id < scene.tracks[b].id; });
    std::stable_partition(order.begin(), order.end(), [&](auto i) { return !scene.tracks[i].selected; });
    const double h = ImGui::GetTextLineHeight();
    for (const std::size_t i : order) {
      const TrackMark& m = scene.tracks[i];
      if (!drawn(Layer::TRACKS) && !m.selected) continue;
      const Vec2d c = map.px(m.pos);
      display::draw_track_symbol(dl, iv(c), m.glyph, sym, m.selected);
      picks.push_back(PickTarget{PickKind::TRACK, i, c});
      if (c.x < bounds.x0 || c.x > bounds.x1 || c.y < bounds.y0 || c.y > bounds.y1) continue;
      // Reserve the selected ID before placing longer end-reason labels.
      auto& labels = m.selected || under_pointer(c) ? selected_labels : track_labels;
      std::string text = m.ended ? std::to_string(m.id) : m.label;
      labels.push_back({{c.x + sym.radius_px + 3.0 * st.scale, c.y - sym.radius_px - h},
                        std::move(text),
                        m.ended && !m.selected ? display::muted_text(st.theme) : display::body_text(st.theme)});
    }
  }
  std::vector<LabelItem> truth_labels;
  if (truth) {
    for (const LinkLine& k : scene.links) {
      display::draw_dotted_line(dl, map.im(k.a), map.im(k.b), im_color(display::kTrackTruthLineColor), thin,
                                2.0f * st.scale, 3.0f * st.scale);
    }

    std::optional<std::int64_t> linked_hover;
    if (drawn(Layer::TRACKS)) {
      const auto link = std::find_if(scene.links.begin(), scene.links.end(),
          [&](const LinkLine& item) { return under_pointer(map.px(item.a)); });
      if (link != scene.links.end()) linked_hover = link->target;
    }
    for (std::size_t i = 0; i < scene.truth.size(); ++i) {
      const TruthMark& m = scene.truth[i];
      const Vec2d c = map.px(m.pos);
      display::draw_truth_symbol(dl, iv(c), sym, m.f1_lost);
      if (m.selected) {
        dl->AddCircle(iv(c), sym.radius_px + 4.0f * st.scale, im_color(display::truth_symbol_color(st.theme)), 0,
                      display::kSelectedRingPx * st.scale);
      }
      picks.push_back(PickTarget{PickKind::TRUTH, i, c});
      if (!m.selected && !m.selected_track && linked_hover != m.target_id && !under_pointer(c)) continue;
      const std::string text = m.label;
      truth_labels.push_back(LabelItem{Vec2d{c.x + sym.radius_px + 3.0 * st.scale, c.y + 1.0 * st.scale}, text,
                                       display::body_text(st.theme)});
    }
  }
  place_labels(dl, selected_labels, bounds, occupied);
  place_labels(dl, boundaries, bounds, occupied, true);
  place_labels(dl, track_labels, bounds, occupied);
  place_labels(dl, truth_labels, bounds, occupied);
  place_labels(dl, search_letters, bounds, occupied);
}

template <typename Draw>
void beam_stroke(const WedgeItem& w, const DrawStyle& st, Draw draw) {
  const float width = wedge_outline_px(w, st);
  if (w.selected)
    draw(ImGui::GetColorU32(ImGuiCol_PlotHistogram), width + display::kSelectedRingPx * st.scale);
  draw(w.selected ? display::series_color(w.color, st.theme) : wedge_outline(w, st.theme), width);
}

void draw_ppi_wedges(ImDrawList* dl, const GeoScene& scene, const display::PpiView& v, double max_range_m,
                     const DrawStyle& st) {
  for (const WedgeItem& w : scene.wedges) {
    if (w.has_width) {
      const std::vector<Vec2d> sector =
          display::ppi_sector(v, max_range_m, w.geo.alpha_lo_rad, w.geo.alpha_hi_rad, kArcStepPx);
      convex_fill(dl, sector, im_color(w.color, w.alpha.fill));
      beam_stroke(w, st, [&](ImU32 color, float width) { polyline(dl, sector, color, width, true); });
    } else {  // no beamwidth table: the aim line
      const Vec2d o = display::to_screen(v, Vec2d{0.0, 0.0});
      const Vec2d e = display::to_screen(v, display::ppi_polar(max_range_m, w.geo.alpha_lo_rad));
      beam_stroke(w, st, [&](ImU32 color, float width) { dl->AddLine(iv(o), iv(e), color, width); });
    }
  }
}

void draw_ppi_gate(ImDrawList* dl, const WedgeItem& g, const display::PpiView& v, const DrawStyle& st) {
  if (g.has_width) {
    display::draw_gate(dl, v, g.geo, g.color, 1.0, st.theme);
    return;
  }
  const Vec2d a = display::to_screen(v, display::ppi_polar(g.geo.gate_lo_m, g.geo.alpha_lo_rad));
  const Vec2d b = display::to_screen(v, display::ppi_polar(g.geo.gate_hi_m, g.geo.alpha_lo_rad));
  dl->AddLine(iv(a), iv(b), im_color(g.color), 4.0f * st.scale);
}

void draw_bscope_wedges(ImDrawList* dl, const GeoScene& scene, const PixelMap& map, double max_range_m,
                        const DrawStyle& st) {
  const double top = max_range_m / 1000.0;
  for (const WedgeItem& w : scene.wedges) {
    const double lo = sim::geo::rad_to_deg(w.geo.b_lo_rad);
    const double hi = sim::geo::rad_to_deg(w.geo.b_hi_rad);
    if (w.has_width) {
      const auto a = map.px(Vec2d{lo, 0.0}), b = map.px(Vec2d{hi, top});
      rect(dl, a, b, im_color(w.color, w.alpha.fill), 0, 0);
      beam_stroke(w, st, [&](ImU32 color, float width) { rect(dl, a, b, 0, color, width); });
    } else {
      beam_stroke(w, st, [&](ImU32 color, float width) { dl->AddLine(map.im(Vec2d{lo, 0.0}), map.im(Vec2d{lo, top}), color, width); });
    }
  }
}

void draw_bscope_gate(ImDrawList* dl, const WedgeItem& g, const PixelMap& map, const DrawStyle& st) {
  const double lo = sim::geo::rad_to_deg(g.geo.b_lo_rad);
  const double hi = sim::geo::rad_to_deg(g.geo.b_hi_rad);
  const double r0 = g.geo.gate_lo_m / 1000.0;
  const double r1 = g.geo.gate_hi_m / 1000.0;
  if (g.has_width) {
    const Vec2d a = map.px(Vec2d{lo, r0});
    const Vec2d b = map.px(Vec2d{hi, r1});
    if (st.theme == Theme::LIGHT) rect(dl, a, b, 0, im_color(display::kLightOutlineColor), 2.0f * st.scale);
    rect(dl, a, b, im_color(g.color, 0.5), im_color(g.color), st.scale);
  } else {
    dl->AddLine(map.im(Vec2d{lo, r0}), map.im(Vec2d{lo, r1}), im_color(g.color), 4.0f * st.scale);
  }
}

void draw_cscope_footprints(ImDrawList* dl, const GeoScene& scene, const PixelMap& map, const DrawStyle& st) {
  for (const WedgeItem& w : scene.wedges) {
    if (w.has_width && w.footprint.semi_b_deg > 0.0 && w.footprint.semi_e_deg > 0.0) {
      const std::vector<Vec2d> pts = footprint_px(map, w.footprint);
      convex_fill(dl, pts, im_color(w.color, w.alpha.fill));
      beam_stroke(w, st, [&](ImU32 color, float width) { polyline(dl, pts, color, width, true); });
    } else {  // no beamwidth table: a small cross at the aim
      const ImVec2 c = map.im(w.footprint.centre_deg);
      const float r = 4.0f * st.scale;
      beam_stroke(w, st, [&](ImU32 color, float width) {
        dl->AddLine({c.x - r, c.y}, {c.x + r, c.y}, color, width);
        dl->AddLine({c.x, c.y - r}, {c.x, c.y + r}, color, width);
      });
    }
  }
}

void layer_menu(LayerSet& layers, GeoScreen s, const Strings& str, bool analyst) {
  if (disclosure_button((std::string(str.tr("geo.toolbar.layers")) + "###Layers").c_str())) ImGui::OpenPopup("##geo_layers");
  ImGui::SetItemTooltip("%s", str.tr("geo.toolbar.layers_tip"));
  if (ImGui::BeginPopup("##geo_layers")) {
    for (const LayerInfo& i : kLayers) {
      if (!layer_applies(i.layer, s)) continue;
      bool on = layers.on(i.layer);
      const auto key = layer_label_key(i.layer, s);
      if (i.truth && !analyst) continue;
      const char* reason = nullptr;
      if (i.layer == Layer::LATEST_LOOK && !layers.on(Layer::WEDGES)) reason = str.tr(layer_label_key(Layer::WEDGES, s));
      if (i.layer == Layer::TRACK_END && !layers.on(Layer::TRACKS)) reason = str.tr("geo.layer.tracks");
      if (i.layer == Layer::TRACK_LINK && !layers.on(Layer::TRUTH)) reason = str.tr("geo.layer.truth");
      if (reason) on = false;
      ImGui::BeginDisabled(reason != nullptr);
      if (sim::gui::ui::checkbox(str.tr(key), &on)) layers.set(i.layer, on);
      ImGui::EndDisabled();
      if (reason && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Turn on %s first.", reason);
      else ImGui::SetItemTooltip("%s", s == GeoScreen::B_SCOPE && i.layer == Layer::RANGE_RINGS ?
          "Range rings (km). Equal slant ranges appear as horizontal lines on the B-scope." : str.tr(std::string(key) + "_tip"));
    }
    ImGui::EndPopup();
  }
}

void readout_tooltip(const Readout& r, const Strings&, Theme t, const RunStatic* run) {
  if (!ImGui::BeginTooltip()) return;
  ImGui::TextUnformatted(r.title.c_str());
  ImGui::PushStyleColor(ImGuiCol_Text, display::im_color(display::muted_text(t)));
  if (!r.note.empty()) ImGui::TextUnformatted(r.note.c_str());
  ImGui::PopStyleColor();
  if (!r.lines.empty()) {
    const int n = static_cast<int>(r.lines.size());
    // As many rows as fit in 80 % of the window height, so the table is as narrow as the screen allows.
    const int fit = static_cast<int>(0.8f * ImGui::GetMainViewport()->WorkSize.y /
                                     ImGui::GetTextLineHeightWithSpacing()) - 4;
    const int per_column = std::max(kMinReadoutRows, fit);
    const int pairs = (n + per_column - 1) / per_column;
    const int rows = (n + pairs - 1) / pairs;
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_BordersInnerV;
    if (ImGui::BeginTable("##geo_readout", 2 * pairs, kFlags)) {
      for (int row = 0; row < rows; ++row) {
        ImGui::TableNextRow();
        for (int p = 0; p < pairs; ++p) {
          const int i = p * rows + row;
          ImGui::TableNextColumn();
          if (i < n) {
            ImGui::PushStyleColor(ImGuiCol_Text, display::im_color(display::muted_text(t)));
            const auto label = record_label(r.lines[static_cast<std::size_t>(i)].name, run,
                !r.record_row || r.record_row->first == Ring::DWELL || r.record_row->first == Ring::DET);
            ImGui::TextUnformatted(label.label.data(), label.label.data() + label.label.size());
            ImGui::PopStyleColor();
          }
          ImGui::TableNextColumn();
          if (i < n) {
            const auto& line = r.lines[static_cast<std::size_t>(i)];
            ImGui::TextUnformatted(inspected_value(line.name, line.value, line.unit).c_str());
          }
        }
      }
      ImGui::EndTable();
    }
  }
  ImGui::EndTooltip();
}

std::vector<std::string> note_lines(const GeoScene& scene, const LayerSet& layers, GeoScreen s, bool has_bw,
                                    const Strings& str) {
  std::vector<std::string> out;
  if (layers.on(Layer::TRACKS) && scene.tracks_without_position)
    out.push_back(count_text(scene.tracks_without_position, "track has", "tracks have") + " no recorded position yet.");
  const auto on = [&](Layer l) { return layer_drawn(layers, l, s, false); };
  const bool any_ellipse =
      std::any_of(scene.tracks.begin(), scene.tracks.end(), [](const TrackMark& m) { return m.ellipse.has_value(); });
  if (on(Layer::TRACKS) && !scene.tracks.empty()) {
    out.emplace_back(str.tr("geo.note.estimated_position"));
  }
  if (on(Layer::ELLIPSE) && any_ellipse) out.emplace_back(str.tr("geo.note.uncertainty"));
  if (!has_bw && on(Layer::WEDGES) && !scene.wedges.empty()) out.emplace_back(str.tr("geo.note.no_beamwidth"));
  return out;
}

constexpr const char* kLatestLookKind = "Latest look (color = job kind)";
constexpr const char* kLatestLook = "Latest look";

// Clip the segment parametrically. A line may cross the viewport with both ends off screen.
static bool crosses_view(const Box& box, Vec2d a, Vec2d b) {
  double first = 0., last = 1.;
  auto clip = [&](double start, double end, double lo, double hi) {
    if (end == start) return start >= lo && start <= hi;
    auto near = (lo - start) / (end - start), far = (hi - start) / (end - start);
    if (near > far) std::swap(near, far);
    first = std::max(first, near);
    last = std::min(last, far);
    return first <= last;
  };
  return clip(a.x,b.x,box.x0,box.x1) && clip(a.y,b.y,box.y0,box.y1);
}

static bool visible_beam(const WedgeItem& w, GeoScreen screen, const Box& box, double range, bool gate) {
  if (screen == GeoScreen::C_SCOPE) {
    const auto centre = w.footprint.centre_deg;
    const double dx = centre.x - std::clamp(centre.x, box.x0, box.x1);
    const double dy = centre.y - std::clamp(centre.y, box.y0, box.y1);
    if (!w.has_width || w.footprint.semi_b_deg <= 0 || w.footprint.semi_e_deg <= 0) return dx == 0 && dy == 0;
    return std::hypot(dx / w.footprint.semi_b_deg, dy / w.footprint.semi_e_deg) <= 1.;
  }
  const double near = gate ? w.geo.gate_lo_m : 0., far = gate ? w.geo.gate_hi_m : range;
  if (screen == GeoScreen::B_SCOPE)
    return box.x0 <= sim::geo::rad_to_deg(w.geo.b_hi_rad) && box.x1 >= sim::geo::rad_to_deg(w.geo.b_lo_rad) &&
           box.y0 <= far / 1000. && box.y1 >= near / 1000.;
  const double lo = w.geo.alpha_lo_rad, hi = w.geo.alpha_hi_rad;
  auto ray = [&](double angle) { return crosses_view(box, display::ppi_polar(near,angle), display::ppi_polar(far,angle)); };
  if (ray(lo) || ray(hi)) return true;
  // Between the two boundary rays, angular/radial extrema on a rectangle occur
  // at corners or at the nearest point on an edge to the radar.
  const double xc = std::clamp(0., box.x0, box.x1), yc = std::clamp(0., box.y0, box.y1);
  for (double x : {box.x0, xc, box.x1}) for (double y : {box.y0, yc, box.y1}) {
    const double r = std::hypot(x,y);
    const double angle = std::remainder(std::atan2(x,y) - .5*(hi+lo), 2.*std::numbers::pi);
    if (r >= near && r <= far && std::abs(angle) <= .5*(hi-lo)) return true;
  }
  return false;
}

// Every entry the legend can show on screen s after the two boundary entries, in drawing order. Where two wordings
// alternate, the wider one.
static std::vector<const char*> legend_names(GeoScreen s, const Strings& strings) {
  const auto wider = [](const char* a, const char* b) {
    return ImGui::CalcTextSize(a).x >= ImGui::CalcTextSize(b).x ? a : b;
  };
  std::vector<const char*> names;
  const auto add = [&](Layer layer, const char* name) {
    if (layer_applies(layer, s)) names.push_back(name);
  };
  for (const char* key : {"geo.legend.acquiring", "geo.legend.confirming", "geo.legend.confirmed", "geo.legend.predicting"})
    add(Layer::TRACKS, strings.tr(key));
  add(Layer::TRACK_END, strings.tr("geo.layer.track_end"));
  add(Layer::WEDGES, wider(strings.tr("geo.legend.beam"), strings.tr("geo.legend.beam_unknown")));
  add(Layer::LATEST_LOOK, wider(kLatestLookKind, kLatestLook));
  add(Layer::ELLIPSE, "Error ellipses");
  add(Layer::TRUTH, "Simulated positions");
  add(Layer::DETECTIONS, strings.tr("geo.layer.detections"));
  if (s == GeoScreen::C_SCOPE) add(Layer::FOV, "Radar face tilt");
  add(Layer::GATE, "Range gate");
  add(Layer::VELOCITY, strings.tr("geo.layer.velocity"));
  add(Layer::TRAIL, "Trails");
  add(Layer::TRACK_LINK, "Track–target link");
  return names;
}

// The rows that hold every legend entry of the screen at this width, wrapped by the rule draw_legend places them
// with. The height does not follow what is in view, so the plot above keeps its size while a run plays.
float legend_height(float width, float scale, GeoScreen screen, const Strings& strings) {
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  const float mark = ImGui::GetTextLineHeight() + 2 * scale;
  const auto text = [](const char* name) { return ImGui::CalcTextSize(name).x; };
  int rows = 1;
  float occupied = 0;
  const auto add = [&](float fit, float item) {
    if (occupied > 0 && occupied + gap + fit > width) {
      ++rows;
      occupied = 0;
    }
    occupied += (occupied > 0 ? gap : 0) + item;
  };
  // The boundary entries of ui::map_boundary_legend come first; the second one wraps by its own width test.
  add(mark + text("Field of view"), mark + text("Field of view"));
  if (layer_applies(Layer::RECEIVE_WINDOW, screen))
    add(text("    Min / max range") + 2 * ImGui::GetStyle().FramePadding.x, mark + text("Min / max range"));
  for (const char* name : legend_names(screen, strings)) add(mark + text(name), mark + text(name));
  return (rows + 0.5f) * ImGui::GetTextLineHeightWithSpacing();
}

void draw_legend(const GeoScene& scene, const LayerSet& layers, GeoScreen screen, bool analyst,
                 const DrawStyle& style, const Strings& strings, const Box& visible, const MapRanges& ranges,
                 const RadarStatic& radar) {
  const auto on = [&](Layer layer) { return layer_drawn(layers, layer, screen, analyst); };
  const auto in_view = [&](Vec2d point) {
    return point.x >= visible.x0 && point.x <= visible.x1 && point.y >= visible.y0 && point.y <= visible.y1;
  };
  const auto visible_point = [&](const auto& mark) { return in_view(mark.pos); };
  auto* list = ImGui::GetWindowDrawList();
  const float h = ImGui::GetTextLineHeight();
  const display::SymbolStyle sym{style.theme, style.symbol_px(), style.line_px(), false};
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  // The entries follow what is in view, so their rows change from frame to frame, and the plot above must not.
  // They stay inside the height legend_height reserved, and the legend always ends at the same place.
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const float bottom = origin.y + std::floor(legend_height(ImGui::GetContentRegionAvail().x, style.scale, screen, strings) -
                                             ImGui::GetStyle().ItemSpacing.y);
  bool first = true, full = false;
  auto entry = [&](const char* label, const auto& mark, const std::string& help) {
    if (full) return;
    const float width = h + 2 * style.scale + ImGui::CalcTextSize(label).x;
    if (!first && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right) ImGui::SameLine();
    first = false;
    const auto pos = ImGui::GetCursorScreenPos();
    if (pos.y + h > bottom + 0.5f) {
      full = true;
      return;
    }
    const ImVec2 centre{pos.x + h * .5f, pos.y + h * .5f};
    ImGui::BeginGroup();
    ImGui::Dummy({h, h});
    mark(centre);
    ImGui::SameLine(0, 2 * style.scale);
    if (std::string_view(label).ends_with(" (hidden)")) ImGui::TextDisabled("%s", label);
    else ImGui::TextUnformatted(label);
    ImGui::EndGroup();
    ImGui::SetItemTooltip("%s", help.c_str());
  };
  const auto contains_x = [&](double x) { return x >= visible.x0 && x <= visible.x1; };
  const auto contains_y = [&](double y) { return y >= visible.y0 && y <= visible.y1; };
  const double b = sim::geo::rad_to_deg(radar.b_max_rad);
  bool fov = false, range_limit = false;
  if (screen == GeoScreen::PPI) {
    for (const double sign : {-1., 1.})
      fov |= crosses_view(visible, {0,0}, display::ppi_polar(ranges.fit_m, radar.alpha_f_rad + sign * radar.b_max_rad));
    const double nearest = std::hypot(std::clamp(0., visible.x0, visible.x1), std::clamp(0., visible.y0, visible.y1));
    const double farthest = std::hypot(std::max(std::abs(visible.x0), std::abs(visible.x1)),
                                       std::max(std::abs(visible.y0), std::abs(visible.y1)));
    for (double r : {radar.r_min_m, ranges.window_m}) range_limit |= r > 0. && nearest <= r && r <= farthest;
  } else if (screen == GeoScreen::B_SCOPE) {
    fov = contains_x(-b) || contains_x(b);
    for (double r : {radar.r_min_m, ranges.window_m}) range_limit |= r > 0. && contains_y(r / 1000.);
  } else {
    const double tilt = sim::geo::rad_to_deg(radar.e_b_rad), e = sim::geo::rad_to_deg(radar.e_max_rad);
    fov = contains_y(tilt) || ((contains_x(-b) || contains_x(b)) && visible.y1 >= tilt-e && visible.y0 <= tilt+e) ||
          ((contains_y(tilt-e) || contains_y(tilt+e)) && visible.x1 >= -b && visible.x0 <= b);
  }
  first = !ui::map_boundary_legend(strings, style.scale, on(Layer::FOV) && fov, on(Layer::RECEIVE_WINDOW) && range_limit);
  const bool tracks_on = on(Layer::TRACKS);
  using display::TrackGlyph;
  for (auto [glyph, key] : {std::pair{TrackGlyph::INIT_ACQUIRE, "geo.legend.acquiring"},
        {TrackGlyph::INIT_CONFIRMING, "geo.legend.confirming"}, {TrackGlyph::CONFIRMED, "geo.legend.confirmed"},
        {TrackGlyph::COASTING, "geo.legend.predicting"}, {TrackGlyph::ENDED, "geo.layer.track_end"}}) {
    const auto matches = [&](const TrackMark& mark) {
      return mark.glyph == glyph && (tracks_on || mark.selected) && in_view(mark.pos);
    };
    if (std::any_of(scene.tracks.begin(), scene.tracks.end(), matches))
      entry(strings.tr(key), [&](ImVec2 c) { display::draw_track_symbol(list, c, glyph, sym, false); },
            strings.tr(std::string(key) + "_tip"));
  }
  const auto beam_in_view = [&](const WedgeItem& w) { return visible_beam(w, screen, visible, ranges.beam_m, false); };
  if (on(Layer::WEDGES) && std::any_of(scene.wedges.begin(), scene.wedges.end(), beam_in_view)) {
    const bool known = std::none_of(scene.wedges.begin(), scene.wedges.end(),
        [&](const WedgeItem& w) { return beam_in_view(w) && !w.kind; });
    entry(strings.tr(known ? "geo.legend.beam" : "geo.legend.beam_unknown"), [&](ImVec2 c) {
      list->AddTriangleFilled({c.x-h*.38f,c.y+h*.35f}, {c.x+h*.1f,c.y-h*.4f}, {c.x+h*.4f,c.y-h*.1f}, im_color(display::muted_text(style.theme), .35));
      list->AddTriangle({c.x-h*.38f,c.y+h*.35f}, {c.x+h*.1f,c.y-h*.4f}, {c.x+h*.4f,c.y-h*.1f}, im_color(display::muted_text(style.theme)));
    }, strings.tr(known ? "geo.legend.beam_tip" : "geo.legend.beam_unknown_tip"));
    if (on(Layer::LATEST_LOOK) && beam_in_view(scene.wedges.back())) entry(scene.wedges.back().kind ? kLatestLookKind : kLatestLook, [&](ImVec2 c) {
      list->AddTriangle({c.x-h*.38f,c.y+h*.35f}, {c.x+h*.1f,c.y-h*.4f}, {c.x+h*.4f,c.y-h*.1f}, wedge_outline(scene.wedges.back(), style.theme), wedge_outline_px(scene.wedges.back(), style));
    }, scene.wedges.back().kind ? "The outline is the color of the latest look’s job kind. Older looks fade." : "Gray outline of the latest recorded look. Older looks fade.");
  }
  const auto ellipse = std::find_if(scene.tracks.begin(), scene.tracks.end(), [&](const TrackMark& m) { return in_view(m.pos) && m.ellipse.has_value(); });
  if (on(Layer::ELLIPSE) && ellipse != scene.tracks.end())
    entry("Error ellipses", [&](ImVec2 c) {
      list->AddEllipse(c, {h * .44f, h * .22f}, im_color(glyph_color(ellipse->glyph)), -.4f);
    }, display::ellipse_legend(strings, scene.gamma));
  if (on(Layer::TRUTH) && std::any_of(scene.truth.begin(), scene.truth.end(), visible_point))
    entry("Simulated positions", [&](ImVec2 c) { display::draw_truth_symbol(list, c, sym, false); },
          "Recorded target positions in Analyst view.");
  if (on(Layer::DETECTIONS) && std::any_of(scene.detections.begin(), scene.detections.end(), visible_point))
    entry(strings.tr("geo.layer.detections"), [&](ImVec2 c) { display::draw_detection(list, c, h*.42f, h*.42f, scene.detections.front().filled, sym); },
          "The cross shows angular measurement uncertainty.");
  auto line_entry = [&](const char* label, const char* help, bool dotted = false) {
    entry(label, [&](ImVec2 c) {
      const ImVec2 a{c.x - h * .42f, c.y + h * .15f};
      const ImVec2 b{c.x + h * .42f, c.y - h * .15f};
      const auto color = im_color(display::muted_text(style.theme));
      if (dotted) display::draw_dotted_line(list, a, b, color, style.line_px());
      else list->AddLine(a, b, color, style.line_px());
    }, help);
  };
  if (screen == GeoScreen::C_SCOPE && on(Layer::FOV) && contains_y(sim::geo::rad_to_deg(radar.e_b_rad)))
    line_entry("Radar face tilt", "Elevation the radar face points at, in degrees.", true);
  if (on(Layer::GATE) && scene.gate && visible_beam(*scene.gate, screen, visible, ranges.beam_m, true)) line_entry("Range gate", "Range interval of the current look.");
  if (on(Layer::VELOCITY) && std::any_of(scene.tracks.begin(), scene.tracks.end(),
        [&](const auto& m) { return !m.ended && m.leader_end && crosses_view(visible,m.pos,*m.leader_end); }))
    line_entry(strings.tr("geo.layer.velocity"), "Line from a track in its estimated direction of travel.");
  const auto visible_trail = [&](const auto& m) {
    return std::adjacent_find(m.trail.begin(), m.trail.end(),
        [&](Vec2d a, Vec2d b) { return crosses_view(visible,a,b); }) != m.trail.end();
  };
  if (on(Layer::TRAIL) && (std::any_of(scene.tracks.begin(), scene.tracks.end(), visible_trail) ||
      (on(Layer::TRUTH) && std::any_of(scene.truth.begin(), scene.truth.end(), visible_trail))))
    line_entry("Trails", "Earlier positions of the displayed tracks and targets.");
  if (on(Layer::TRUTH) && on(Layer::TRACK_LINK) && std::any_of(scene.links.begin(), scene.links.end(),
        [&](const auto& link) { return crosses_view(visible, link.a, link.b); }))
    line_entry("Track–target link", "Connection between a track and its simulated target.", true);
  ImGui::SetCursorScreenPos(ImVec2(origin.x, bottom));
  ImGui::Dummy(ImVec2(0, 0));
}

bool ScreenState::sync(const ViewModel& vm) {
  picks.clear();
  if (copy_analyst && !vm.truth_shown) copy.clear();
  if (vm.rs != nullptr) {
    bw.assign(vm.rs->radar);  // 2 x 601 values: cheaper than tracking which run they came from
  } else {
    bw = display::BeamwidthTables{};
  }
  if (epoch == vm.gui_epoch) return false;
  copy.clear();
  epoch = vm.gui_epoch;  // 13.3.1 apply moment: the screen's own choices start again from the defaults
  layers = LayerSet::defaults(screen);
  follow = false;
  fit_pending = true;
  return true;
}

void ScreenState::mark_record(const ViewModel& vm, const RunInspection* inspection) {
  if (inspection && copied_revision != inspection->selection_revision) copy.clear();
  if (!inspection || !inspection->selected || !vm.stores) return;
  const auto& record = *inspection->selected;
  if (record.title == "Track details")
    for (auto& mark : scene.tracks) if (mark.id == record.track) mark.selected = true;
  if (vm.truth_shown && record.aircraft)
    for (auto& mark : scene.truth) if (mark.target_id == *record.aircraft) mark.selected = true;
  if (record.title == "Look details" && record.dwell_start)
    for (auto& wedge : scene.wedges) wedge.selected = wedge.t_us == *record.dwell_start && wedge.track == record.track;
  if (record.record_row && record.record_row->first == Ring::DET) {
    const auto& store = (*vm.stores)[Ring::DET];
    for (auto& mark : scene.detections)
      mark.selected = mark.row < store.size() && store.seq(mark.row) == record.record_row->second;
  }
}

bool ScreenState::shortcut(PanelShortcut k, PanelContext& ctx) {
  switch (k) {
    case PanelShortcut::FIT: fit_pending = true; return true;
    case PanelShortcut::FOLLOW:
      if (!ctx.vm.selection || !follow_point(scene, *ctx.vm.selection)) return false;
      follow = !follow;
      return true;
    case PanelShortcut::COPY:
      if (copy.empty() || (copy_analyst && !ctx.vm.truth_shown)) return false;
      ctx.actions.copy_text(copy);
      return true;
    case PanelShortcut::FILTER: return false;
  }
  return false;
}

void ScreenState::interact(PanelContext& ctx, const std::optional<PickTarget>& hit, bool clicked, bool toggle, RunObservation& pane) {
  const ViewModel& vm = ctx.vm;
  if (hit) {
    const Readout r = make_readout(*hit, vm, scene, ctx.str);
    if (clicked && ctx.navigation) ctx.navigation->remember_location();
    if (clicked && pane.investigation) {
      InspectedRecord record;
      record.title = hit->kind == PickKind::TRACK ? "Track details" : hit->kind == PickKind::TRUTH ? "Target details" :
                     hit->kind == PickKind::DETECTION ? "Detection details" : "Look details";
      record.outcome = hit->kind == PickKind::TRACK || hit->kind == PickKind::TRUTH ? r.note : r.title;
      record.inspected = vm.t_disp_us;
      record.analyst = hit->kind == PickKind::TRUTH;
      record.slot = pane.run_slot;
      if (hit->kind == PickKind::TRACK) {
        const auto& track = scene.tracks[hit->index];
        record.track = track.id;
        if (track.scenario_end) record.outcome = "Track record closed at scenario end.";
      }
      if (hit->kind == PickKind::TRUTH) {
        const auto& target = scene.truth[hit->index];
        record.aircraft = target.target_id;
        const auto& p = target.p_enu.v;
        const auto value = "E " + decimal_text(p[0] / 1000., 3) + " · N " + decimal_text(p[1] / 1000., 3) +
                           " · U " + decimal_text(p[2] / 1000., 3);
        std::string exact;
        constexpr const char* axes[]{"p_e_m", "p_n_m", "p_u_m"};
        for (int i = 0; i < 3; ++i)
          exact += std::string(axes[i]) + "\t" + display::display_copy_text(p[i], "EQ-13-028") + "\n";
        record.fields.push_back({"GUI-estimated position (km)", value, {}, std::move(exact), true});
      }
      if (hit->kind == PickKind::DETECTION) record.track = scene.detections[hit->index].assoc_track;
      if (hit->kind == PickKind::WEDGE) {
        record.track = scene.wedges[hit->index].track;
        record.dwell_start = scene.wedges[hit->index].t_us;
      }
      record.record_row = r.record_row;
      for (const auto& line : r.lines) record.fields.push_back({line.name, line.copyable ? line.value : "Unavailable", std::string(line.unit), {}, line.analyst});
      if (hit->kind == PickKind::WEDGE || hit->kind == PickKind::DETECTION) {
        for (auto& field : record.fields) if (field.name == "run") field.exact_only = true;
        if (hit->kind == PickKind::DETECTION && vm.stores && r.record_row) {
          // A detection records its dwell start and index. Only the matching dwell supplies its finish and total.
          const auto* det = (*vm.stores)[Ring::DET].row(scene.detections[hit->index].row);
          const auto start = det[display::column_index(Ring::DET, "start_us")];
          const auto job = det[display::column_index(Ring::DET, "job_id")];
          const auto& dwells = (*vm.stores)[Ring::DWELL];
          for (std::size_t i = dwells.size(); i > 0; --i) {
            const auto* row = dwells.row(i-1);
            if (cell_empty(start) || cell_empty(job) || row[display::column_index(Ring::DWELL, "start_us")] != start ||
                row[display::column_index(Ring::DWELL, "job_id")] != job) continue;
            for (auto key : {"end_us", "k"}) {
              const auto value = row[display::column_index(Ring::DWELL, key)];
              if (!cell_empty(value)) record.fields.push_back({key, std::to_string(cell_as_int(value)),
                  std::string_view(key) == "k" ? "" : "µs"});
            }
            break;
          }
        }
        auto first = record.fields.begin();
        for (const char* key : {"look_start_us", "idx", "start_us", "end_us", "task_kind"}) {
          auto item = std::find_if(first, record.fields.end(), [&](const auto& field) { return field.name == key; });
          if (item != record.fields.end()) { std::rotate(first, item, item + 1); ++first; }
        }
      }
      pane.investigation->select(std::move(record));
      copied_revision = pane.investigation->selection_revision;
    }
    if (!r.empty()) {
      readout_tooltip(r, ctx.str, ctx.theme, vm.rs);
      if (clicked) { copy = r.copy; copy_analyst = r.truth; }
      if (r.truth) ctx.truth_drawn = true;
    }
  }
  if (clicked) {
    if (!hit && !toggle && pane.investigation) {
      pane.investigation->clear_selection();
      copy.clear();
    }
    const Selection none;
    const Selection& cur = vm.selection != nullptr ? *vm.selection : none;
    SelectionChange c = click_selection(cur, hit, scene, vm.eval_tracks, vm.truth_shown, toggle);
    if (toggle && hit && pane.investigation &&
        ((hit->kind == PickKind::TRACK && std::find(c.tracks.begin(), c.tracks.end(), scene.tracks[hit->index].id) == c.tracks.end()) ||
         (hit->kind == PickKind::TRUTH && std::find(c.targets.begin(), c.targets.end(), scene.truth[hit->index].target_id) == c.targets.end()))) {
      pane.investigation->clear_selection();
      copy.clear();
    }
    if (ctx.navigation) ctx.navigation->select(ctx.navigation->source(), {std::move(c.tracks), std::move(c.targets)});
    else ctx.actions.set_selection(std::move(c.tracks), std::move(c.targets));
  }
}

void map_status(ScreenState& st, const ViewModel& vm, const RunInspection* inspection, const Strings& str) {
  // A record that follows the display time is restamped after the map is drawn, so its time is one frame old here.
  // It has no earlier time to report as long as the previous frame restamped it.
  const std::int64_t previous_wall_us = std::exchange(st.status_wall_us, vm.wall_us);
  const bool followed = inspection && inspection->selected && inspection->selected->restamped_wall_us >= previous_wall_us;
  if (inspection && inspection->selected && !followed && inspection->selected->inspected >= 0 &&
      vm.t_disp_us >= 0 && inspection->selected->inspected != vm.t_disp_us) {
    const auto& record = *inspection->selected;
    const bool ended = vm.state == GuiState::FINISHED || vm.state == GuiState::ABORTED;
    const auto last = last_update(vm);
    const auto map_time = last ? last_update_text(*last, str) :
        ended ? "end of run (" + time_readout(vm.t_disp_us) + ")" : time_readout(vm.t_disp_us) + " (current time)";
    ImGui::TextWrapped("Map at %s · Selected: %s, at %s", map_time.c_str(), inspected_subject(record, vm.rs, ", ").c_str(),
                       time_readout(record.inspected).c_str());
  }
  if (!st.layers.on(Layer::TRACKS)) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Tracks hidden ·");
    ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
    if (ui::link("Show tracks")) st.layers.set(Layer::TRACKS, true);
  }
}

void toolbar(ScreenState& st, const PanelContext& ctx) {
  const auto& str = ctx.str;
  layer_menu(st.layers, st.screen, str, ctx.vm.truth_shown);
  ImGui::SameLine();
  if (ui::ordinary_action(str.tr("geo.toolbar.fit"))) st.fit_pending = true;
  ImGui::SetItemTooltip("%s", str.tr("geo.toolbar.fit_tip"));
  ImGui::SameLine();
  const bool available = ctx.vm.selection && follow_point(st.scene, *ctx.vm.selection).has_value();
  ImGui::BeginDisabled(!available);
  bool checked = available && st.follow;
  if (ui::checkbox(str.tr("geo.toolbar.follow"), &checked)) st.follow = checked;
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", available ? str.tr("geo.toolbar.follow_tip") : "Select a track or target visible in this projection.");
}

}  // namespace sim::gui::geoview
