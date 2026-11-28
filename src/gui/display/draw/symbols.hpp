// SPDX-License-Identifier: MIT
// Symbol primitives that several screens draw (13.4.2, 13.4.3): track, truth and detection symbols, the beam wedge
// with its gate, rings, dotted lines, hatches, the beam-switch dots, timeline bars and markers, all as functions over
// an ImDrawList. Colours come from colors.hpp only. Rules applied here, so screens need not repeat them:
// - symbols drawn over wedges get a 1 px DARK_BG border (bordered = true);
// - in LIGHT every filled symbol and bar gets a 1 px TEXT_LIGHT outline (rule 2);
// - no blinking: every function draws a fixed mark (rule 4).
// Sizes are pixels already multiplied by the screen scale (PanelContext::scale). Text labels are not drawn here: the
// caller writes them with a text colour (text_allowed), so a VERMILLION mark never gets VERMILLION letters.
#pragma once

#include <span>
#include <string_view>

#include <imgui.h>

#include "gui/display/colors.hpp"
#include "gui/display/coords.hpp"
#include "gui/display/geometry.hpp"
#include "gui/display/symbol_style.hpp"

namespace sim::gui::display {

// ImGui colour of a token with opacity alpha in [0, 1].
ImU32 series_color(Color color, Theme theme);
ImU32 im_color(Color c, double alpha = 1.0) noexcept;
inline ImVec2 im_vec(Vec2d p) noexcept { return ImVec2(static_cast<float>(p.x), static_cast<float>(p.y)); }

struct SymbolStyle {
  Theme theme = Theme::DARK;
  float radius_px = 5.0f;     // half size of the symbol
  float line_px = 1.5f;       // outline thickness
  bool bordered = false;      // drawn over a wedge: 1 px DARK_BG border
};

// 13.4.2 track symbols; selected adds the 2 px WHITE outer ring.
void draw_track_symbol(ImDrawList* dl, ImVec2 c, TrackGlyph g, const SymbolStyle& s, bool selected);
// Truth target '+' (WHITE on DARK, BLACK on LIGHT); f1_lost adds the VERMILLION ring of an F1-lost truth.
void draw_truth_symbol(ImDrawList* dl, ImVec2 c, const SymbolStyle& s, bool f1_lost);
// C-SCOPE detection: a small dot (filled for detections a track used, outline otherwise) and the
// +-1 sigma cross with arm lengths sigma_x_px, sigma_y_px.
void draw_detection(ImDrawList* dl, ImVec2 c, float sigma_x_px, float sigma_y_px, bool filled, const SymbolStyle& s);

// Thin dotted line (track-truth link, clamp line): dashes of on_px separated by off_px.
void draw_dotted_line(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness, float on_px = 2.0f,
                      float off_px = 3.0f);
void draw_dotted_polyline(ImDrawList* dl, std::span<const Vec2d> pts, bool closed, ImU32 col, float thickness,
                          float on_px = 2.0f, float off_px = 3.0f);

// PPI range ring (solid) or receive-window ring (dotted) of plot radius rho_m, over the full circle.
void draw_ppi_ring(ImDrawList* dl, const PpiView& v, double rho_m, bool dotted, Theme t, float thickness = 1.0f);

// Beam wedge (EQ-13-017) from the origin to max_range_m in the colour of its job kind with the 13.4.2 opacities;
// running = the dwell of the running look (thick WHITE outline). The gate ring piece is drawn on top.
void draw_wedge(ImDrawList* dl, const PpiView& v, const WedgeGeometry& w, double max_range_m, Color kind,
                WedgeAlpha a, bool running, Theme t);
void draw_gate(ImDrawList* dl, const PpiView& v, const WedgeGeometry& w, Color kind, double outline_alpha, Theme t);

// Hatches and dots clipped to [min, max] (spacing in pixels).
void draw_hatch(ImDrawList* dl, ImVec2 min, ImVec2 max, Hatch h, ImU32 col, float spacing_px, float thickness = 1.0f);
void draw_dots(ImDrawList* dl, ImVec2 min, ImVec2 max, ImU32 col, float spacing_px, float dot_radius_px = 1.0f);

// A beam-timeline bar of mark m over [min, max] with its pattern (fill, hatch, cross hatch, dots, 2 px outline,
// thin bar), the LIGHT outline, and nothing else; letters: bar_letter below.
void draw_timeline_bar(ImDrawList* dl, ImVec2 min, ImVec2 max, TimelineMark m, Theme t);
void draw_release_span(ImDrawList* dl, ImVec2 min, ImVec2 max, Theme theme,
                       bool release_visible = true, bool deadline_visible = true);
// Point markers of the timeline (clamp triangle, decision diamond, discard cross) centred on c.
void draw_timeline_marker(ImDrawList* dl, ImVec2 c, TimelineMark m, float radius_px, Theme t);
// The letter of a bar (I, C, S, DEC, COOL, RSV, !) centred in [min, max] in TEXT_LIGHT when it fits and the bar
// colour allows letters (rule 5). Needs the current ImGui font (call inside a frame). Returns whether it was drawn.
bool draw_bar_letter(ImDrawList* dl, ImVec2 min, ImVec2 max, std::string_view letter, Color bar_color);

// An error ellipse already in pixels: polygon outline of the given points (scopes: ellipse_vertex through ImPlot).
void draw_ellipse_outline(ImDrawList* dl, std::span<const ImVec2> pts, ImU32 col, float thickness = 1.0f);

}  // namespace sim::gui::display
