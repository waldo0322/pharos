// SPDX-License-Identifier: MIT
#include "gui/display/draw/symbols.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/constants.hpp"

namespace sim::gui::display {

namespace {

constexpr float kHatchSpacingPx = 4.0f;
constexpr float kDotSpacingPx = 3.0f;
constexpr float kArcStepPx = 4.0f;

ImVec2 add(ImVec2 a, float dx, float dy) noexcept { return ImVec2(a.x + dx, a.y + dy); }

bool light(Theme t) noexcept { return t == Theme::LIGHT; }

// The colour drawn under a symbol: the DARK_BG border over wedges, the TEXT_LIGHT outline in LIGHT, or none (0).
ImU32 edge_color(const SymbolStyle& s) noexcept {
  if (light(s.theme)) return im_color(kLightOutlineColor);
  if (s.bordered) return im_color(kSymbolBorderColor);
  return 0;
}

void stroke_line(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, ImU32 edge, float w) {
  if (edge != 0) dl->AddLine(a, b, edge, w + 2.0f);
  dl->AddLine(a, b, col, w);
}

// Polyline in pixel coordinates.
void polyline(ImDrawList* dl, const std::vector<Vec2d>& pts, ImU32 col, float w, bool closed) {
  if (pts.size() < 2) return;
  std::vector<ImVec2> p;
  p.reserve(pts.size());
  for (const Vec2d& q : pts) p.push_back(im_vec(q));
  dl->AddPolyline(p.data(), static_cast<int>(p.size()), col, w, closed ? ImDrawFlags_Closed : ImDrawFlags_None);
}

void convex_fill(ImDrawList* dl, const std::vector<Vec2d>& pts, ImU32 col) {
  if (pts.size() < 3) return;
  std::vector<ImVec2> p;
  p.reserve(pts.size());
  for (const Vec2d& q : pts) p.push_back(im_vec(q));
  dl->AddConvexPolyFilled(p.data(), static_cast<int>(p.size()), col);
}

Color ring_color(Theme t) noexcept { return light(t) ? Color::GREY_40 : kRingColor; }

}  // namespace

ImU32 im_color(Color c, double alpha) noexcept {
  const Rgb8 v = rgb(c);
  const double a = std::clamp(alpha, 0.0, 1.0);
  const int a8 = static_cast<int>(std::lround(a * 255.0));
  return IM_COL32(v.r, v.g, v.b, a8);
}

ImU32 series_color(Color color, Theme theme) {
  // Compute once per theme. Both light plot and lane backgrounds are at least as bright as the panel.
  static const auto light_palette = [] {
    std::array<ImU32,kColorCount> palette{};
    const auto background = luminance(rgb(panel_background(Theme::LIGHT)));
    for (std::size_t i = 0; i < palette.size(); ++i) {
      auto value = rgb(static_cast<Color>(i));
      while (contrast_ratio(luminance(value), background) < 3.1) {
        value = {static_cast<std::uint8_t>(value.r * .95), static_cast<std::uint8_t>(value.g * .95),
                 static_cast<std::uint8_t>(value.b * .95)};
      }
      palette[i] = IM_COL32(value.r,value.g,value.b,255);
    }
    return palette;
  }();
  return theme == Theme::LIGHT ? light_palette[static_cast<std::size_t>(color)] : im_color(color);
}

void draw_track_symbol(ImDrawList* dl, ImVec2 c, TrackGlyph g, const SymbolStyle& s, bool selected) {
  const GlyphStyle gs = track_glyph_style(g);
  const ImU32 col = im_color(gs.color);
  const ImU32 edge = edge_color(s);
  const float r = s.radius_px;
  const float w = s.line_px;
  switch (gs.shape) {
    case GlyphShape::SQUARE:
    case GlyphShape::SQUARE_DOT: {
      const ImVec2 lo = add(c, -r, -r);
      const ImVec2 hi = add(c, r, r);
      if (edge != 0) dl->AddRect(lo, hi, edge, 0.0f, ImDrawFlags_None, w + 2.0f);
      dl->AddRect(lo, hi, col, 0.0f, ImDrawFlags_None, w);
      if (gs.shape == GlyphShape::SQUARE_DOT) {
        const float rd = std::max(1.0f, 0.3f * r);
        if (edge != 0) dl->AddCircleFilled(c, rd + 1.0f, edge);
        dl->AddCircleFilled(c, rd, col);
      }
      break;
    }
    case GlyphShape::CIRCLE:
      if (gs.filled) {
        if (edge != 0) dl->AddCircleFilled(c, r + 1.0f, edge);
        dl->AddCircleFilled(c, r, col);
      } else {
        if (edge != 0) dl->AddCircle(c, r, edge, 0, w + 2.0f);
        dl->AddCircle(c, r, col, 0, w);
      }
      break;
    case GlyphShape::CROSS_X:
      stroke_line(dl, add(c, -r, -r), add(c, r, r), col, edge, w);
      stroke_line(dl, add(c, -r, r), add(c, r, -r), col, edge, w);
      break;
    case GlyphShape::PLUS:
      stroke_line(dl, add(c, -r, 0.0f), add(c, r, 0.0f), col, edge, w);
      stroke_line(dl, add(c, 0.0f, -r), add(c, 0.0f, r), col, edge, w);
      break;
  }
  if (selected) {
    // SPEC-GAP: 13.4.2 gives WHITE for DARK only; LIGHT uses BLACK (a LIGHT line colour, rule 2).
    dl->AddCircle(c, r + 2.0f + 0.5f * kSelectedRingPx, im_color(truth_symbol_color(s.theme)), 0, kSelectedRingPx);
  }
}

void draw_truth_symbol(ImDrawList* dl, ImVec2 c, const SymbolStyle& s, bool f1_lost) {
  const ImU32 col = im_color(light(s.theme) ? Color::GREY_40 : truth_symbol_color(s.theme));
  const float r = s.radius_px;
  const float width = s.line_px;
  stroke_line(dl, add(c, -r, 0.0f), add(c, r, 0.0f), col, 0, width);
  stroke_line(dl, add(c, 0.0f, -r), add(c, 0.0f, r), col, 0, width);
  if (f1_lost) {
    dl->AddCircle(c, r + 2.0f, im_color(kF1RingColor), 0, s.line_px);
  }
}

void draw_detection(ImDrawList* dl, ImVec2 c, float sigma_x_px, float sigma_y_px, bool filled, const SymbolStyle& s) {
  const ImU32 col = im_color(kDetectionColor);
  const ImU32 edge = edge_color(s);
  const float rd = std::max(1.5f, 0.4f * s.radius_px);
  stroke_line(dl, add(c, -sigma_x_px, 0.0f), add(c, sigma_x_px, 0.0f), col, edge, 1.0f);
  stroke_line(dl, add(c, 0.0f, -sigma_y_px), add(c, 0.0f, sigma_y_px), col, edge, 1.0f);
  if (filled) {
    if (edge != 0) dl->AddCircleFilled(c, rd + 1.0f, edge);
    dl->AddCircleFilled(c, rd, col);
  } else {
    if (edge != 0) dl->AddCircle(c, rd, edge, 0, 3.0f);
    dl->AddCircle(c, rd, col, 0, 1.0f);
  }
}

void draw_dotted_line(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness, float on_px, float off_px) {
  for (const Segment& s : dash_segments(Vec2d{a.x, a.y}, Vec2d{b.x, b.y}, on_px, off_px)) {
    dl->AddLine(im_vec(s.a), im_vec(s.b), col, thickness);
  }
}

void draw_dotted_polyline(ImDrawList* dl, std::span<const Vec2d> pts, bool closed, ImU32 col, float thickness,
                          float on_px, float off_px) {
  const std::vector<Vec2d> p(pts.begin(), pts.end());
  for (const Segment& s : dash_polyline(p, closed, on_px, off_px)) dl->AddLine(im_vec(s.a), im_vec(s.b), col, thickness);
}

void draw_ppi_ring(ImDrawList* dl, const PpiView& v, double rho_m, bool dotted, Theme t, float thickness) {
  if (!(rho_m > 0.0)) return;
  const ImU32 col = im_color(ring_color(t));
  if (!dotted) {
    const Vec2d o = to_screen(v, Vec2d{0.0, 0.0});
    dl->AddCircle(im_vec(o), static_cast<float>(rho_m * v.kappa_px_per_m), col, 0, thickness);
    return;
  }
  std::vector<Vec2d> arc = ppi_arc(v, rho_m, 0.0, constants::TWO_PI, kArcStepPx);
  if (!arc.empty()) arc.pop_back();  // the closing point equals the first
  draw_dotted_polyline(dl, arc, true, col, thickness);
}

void draw_wedge(ImDrawList* dl, const PpiView& v, const WedgeGeometry& w, double max_range_m, Color kind,
                WedgeAlpha a, bool running, Theme t) {
  const std::vector<Vec2d> sector = ppi_sector(v, max_range_m, w.alpha_lo_rad, w.alpha_hi_rad, kArcStepPx);
  convex_fill(dl, sector, im_color(kind, a.fill));
  if (running) {
    polyline(dl, sector, im_color(light(t) ? Color::BLACK : kRunningOutlineColor), 2.5f, true);
  } else {
    polyline(dl, sector, im_color(kind, a.outline), 1.0f, true);
  }
  draw_gate(dl, v, w, kind, running ? 1.0 : a.outline, t);
}

void draw_gate(ImDrawList* dl, const PpiView& v, const WedgeGeometry& w, Color kind, double outline_alpha, Theme t) {
  const RingPiece p = ppi_ring_piece(v, w.gate_lo_m, w.gate_hi_m, w.alpha_lo_rad, w.alpha_hi_rad, kArcStepPx);
  const ImU32 fill = im_color(kind, 0.5 * outline_alpha);
  for (std::size_t i = 0; i + 1 < p.inner.size(); ++i) {
    dl->AddQuadFilled(im_vec(p.inner[i]), im_vec(p.inner[i + 1]), im_vec(p.outer[i + 1]), im_vec(p.outer[i]), fill);
  }
  std::vector<Vec2d> outline = p.inner;
  outline.insert(outline.end(), p.outer.rbegin(), p.outer.rend());
  if (light(t)) polyline(dl, outline, im_color(kLightOutlineColor, outline_alpha), 2.0f, true);
  polyline(dl, outline, im_color(kind, outline_alpha), 1.0f, true);
}

void draw_hatch(ImDrawList* dl, ImVec2 min, ImVec2 max, Hatch h, ImU32 col, float spacing_px, float thickness) {
  for (const Segment& s : hatch_segments(Vec2d{min.x, min.y}, Vec2d{max.x, max.y}, h, spacing_px)) {
    dl->AddLine(im_vec(s.a), im_vec(s.b), col, thickness);
  }
}

void draw_dots(ImDrawList* dl, ImVec2 min, ImVec2 max, ImU32 col, float spacing_px, float dot_radius_px) {
  for (const Vec2d& p : dot_grid(Vec2d{min.x, min.y}, Vec2d{max.x, max.y}, spacing_px)) {
    dl->AddCircleFilled(im_vec(p), dot_radius_px, col, 6);
  }
}

void draw_release_span(ImDrawList* dl, ImVec2 min, ImVec2 max, Theme theme,
                       bool release_visible, bool deadline_visible) {
  draw_timeline_bar(dl, min, max, TimelineMark::PENDING, theme);
  const auto ink = im_color(light(theme) ? Color::GREY_40 : timeline_style(TimelineMark::PENDING).color);
  if (release_visible) dl->AddLine(min, {min.x, max.y}, ink);
  if (deadline_visible) dl->AddLine({max.x, min.y}, max, ink);
}

void draw_timeline_bar(ImDrawList* dl, ImVec2 min, ImVec2 max, TimelineMark m, Theme t) {
  const TimelineStyle& st = timeline_style(m);
  const ImU32 col = series_color(st.color, t);
  const ImU32 outline = im_color(kLightOutlineColor);
  switch (st.pattern) {
    case Pattern::FILL:
      dl->AddRectFilled(min, max, col);
      if (light(t) && max.x - min.x >= 4.f) dl->AddRect(min, max, outline);
      break;
    case Pattern::HATCH_FORWARD:
    case Pattern::HATCH_BACK: {
      const Hatch h = st.pattern == Pattern::HATCH_FORWARD ? Hatch::FORWARD : Hatch::BACK;
      draw_hatch(dl, min, max, h, col, kHatchSpacingPx, 1.0f);
      dl->AddRect(min, max, light(t) ? outline : col);
      break;
    }
    case Pattern::DOTS:
      draw_dots(dl, min, max, col, kDotSpacingPx, 0.75f);
      if (light(t)) dl->AddRect(min, max, outline);
      break;
    case Pattern::OUTLINE_2PX:
      dl->AddRect(min, max, col, 0.0f, ImDrawFlags_None, 2.0f);
      break;
    case Pattern::THIN_BAR: {
      const float cy = 0.5f * (min.y + max.y);
      const ImVec2 lo(min.x, cy - 1.0f);
      const ImVec2 hi(max.x, cy + 1.0f);
      dl->AddRectFilled(lo, hi, im_color(light(t) ? Color::GREY_40 : st.color));
      break;
    }
    case Pattern::TRIANGLE_DOWN:
    case Pattern::DIAMOND:
    case Pattern::SLASHED_CIRCLE: {
      const ImVec2 c(0.5f * (min.x + max.x), 0.5f * (min.y + max.y));
      draw_timeline_marker(dl, c, m, 0.5f * std::min(max.x - min.x, max.y - min.y), t);
      break;
    }
  }
}

void draw_timeline_marker(ImDrawList* dl, ImVec2 c, TimelineMark m, float radius_px, Theme t) {
  const TimelineStyle& st = timeline_style(m);
  const ImU32 col = series_color(st.color, t);
  const ImU32 outline = im_color(kLightOutlineColor);
  const float r = std::max(1.0f, radius_px);
  if (m == TimelineMark::LATE) {
    const ImU32 ink = im_color(body_text(t));
    dl->AddRect({c.x-r,c.y-r}, {c.x+r,c.y+r}, col, 0.f, ImDrawFlags_None, 2.f);
    dl->AddLine({c.x,c.y-r*.58f}, {c.x,c.y+r*.10f}, ink, std::max(1.f, r*.24f));
    dl->AddCircleFilled({c.x,c.y+r*.53f}, std::max(.7f, r*.13f), ink);
    return;
  }
  switch (st.pattern) {
    case Pattern::TRIANGLE_DOWN: {
      const ImVec2 a = add(c, -r, -r), b = add(c, r, -r), d = add(c, 0.0f, r);
      dl->AddTriangleFilled(a, b, d, col);
      if (light(t)) dl->AddTriangle(a, b, d, outline);
      break;
    }
    case Pattern::DIAMOND: {
      const ImVec2 a = add(c, 0.0f, -r), b = add(c, r, 0.0f), d = add(c, 0.0f, r), e = add(c, -r, 0.0f);
      dl->AddQuadFilled(a, b, d, e, col);
      if (light(t)) dl->AddQuad(a, b, d, e, outline);
      break;
    }
    case Pattern::SLASHED_CIRCLE: {
      const ImU32 edge = light(t) ? outline : 0;
      const float d = r * .7071f;
      dl->AddCircle(c, r, col, 0, 1.5f);
      stroke_line(dl, add(c, -d, d), add(c, d, -d), col, edge, 1.5f);
      break;
    }
    default:
      draw_timeline_bar(dl, add(c, -r, -r), add(c, r, r), m, t);
      break;
  }
}

bool draw_bar_letter(ImDrawList* dl, ImVec2 min, ImVec2 max, std::string_view letter, Color bar_color) {
  if (letter.empty() || !bar_letter_allowed(bar_color)) return false;
  const char* b = letter.data();
  const char* e = letter.data() + letter.size();
  const ImVec2 size = ImGui::CalcTextSize(b, e);
  if (size.x + 2.0f > max.x - min.x || size.y > max.y - min.y) return false;
  const ImVec2 pos(0.5f * (min.x + max.x - size.x), 0.5f * (min.y + max.y - size.y));
  dl->AddText(pos, im_color(kBarLetterColor), b, e);
  return true;
}

void draw_ellipse_outline(ImDrawList* dl, std::span<const ImVec2> pts, ImU32 col, float thickness) {
  if (pts.size() < 3) return;
  dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), col, thickness, ImDrawFlags_Closed);
}

}  // namespace sim::gui::display
