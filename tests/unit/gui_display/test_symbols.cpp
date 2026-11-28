// SPDX-License-Identifier: MIT
// Symbol tables (13.4.2) and the pixel geometry of the shared primitives, plus a headless run of every drawing
// function into an ImDrawList (no window, no ImGui context: the draw list only needs its shared data).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <pharos/geo.hpp>

#include "core/constants.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/display/geometry.hpp"
#include "gui/display/predict.hpp"
#include "gui/display/symbol_style.hpp"

using namespace sim::gui::display;
using sim::TrackStatus;
using sim::gui::InitPhase;
using sim::gui::JobKindCode;
using sim::gui::Theme;

namespace {

bool inside(Vec2d p, Vec2d min, Vec2d max) {
  constexpr double e = 1e-9;
  return p.x >= min.x - e && p.x <= max.x + e && p.y >= min.y - e && p.y <= max.y + e;
}

double len(const Segment& s) { return std::hypot(s.b.x - s.a.x, s.b.y - s.a.y); }

struct DrawFixture {
  ImDrawListSharedData shared;
  ImDrawList dl;
  DrawFixture() : dl(&shared) {
    shared.SetCircleTessellationMaxError(0.30f);
    shared.ClipRectFullscreen = ImVec4(-8192.0f, -8192.0f, 8192.0f, 8192.0f);
    dl._ResetForNewFrame();
    dl._SetPixelDensity(1.0f);  // a window sets this when ImGui runs; 0 would drop every line
    dl.PushClipRectFullScreen();
  }
  int vertices() const { return dl.VtxBuffer.Size; }
};

}  // namespace

TEST_CASE("13.4.2 track glyphs: shape and fill tell the states apart without colour", "[gui_display]") {
  CHECK(track_glyph(TrackStatus::INIT, InitPhase::ACQUIRE, 0) == TrackGlyph::INIT_ACQUIRE);
  CHECK(track_glyph(TrackStatus::INIT, InitPhase::CONFIRMING, 0) == TrackGlyph::INIT_CONFIRMING);
  CHECK(track_glyph(TrackStatus::INIT, InitPhase::NONE, 0) == TrackGlyph::INIT_ACQUIRE);
  CHECK(track_glyph(TrackStatus::CONFIRMED, InitPhase::NONE, 0) == TrackGlyph::CONFIRMED);
  CHECK(track_glyph(TrackStatus::CONFIRMED, InitPhase::NONE, 2) == TrackGlyph::COASTING);
  CHECK(track_glyph_style(TrackGlyph::INIT_ACQUIRE).color == Color::ORANGE);
  CHECK(track_glyph_style(TrackGlyph::INIT_CONFIRMING).color == Color::YELLOW);
  CHECK(track_glyph_style(TrackGlyph::CONFIRMED).color == Color::SKY_BLUE);
  CHECK(track_glyph_style(TrackGlyph::COASTING).color == Color::SKY_BLUE);
  CHECK(track_glyph_style(TrackGlyph::ENDED).color == Color::GREY_60);
  // REQ-GUI-016: no two glyphs share (shape, fill).
  std::set<std::pair<int, bool>> seen;
  for (TrackGlyph g : {TrackGlyph::INIT_ACQUIRE, TrackGlyph::INIT_CONFIRMING, TrackGlyph::CONFIRMED,
                       TrackGlyph::COASTING, TrackGlyph::ENDED}) {
    const GlyphStyle s = track_glyph_style(g);
    CHECK(seen.insert({static_cast<int>(s.shape), s.filled}).second);
  }
  CHECK(track_label(12, TrackGlyph::CONFIRMED, 0, "") == "12");
  CHECK(track_label(12, TrackGlyph::COASTING, 3, "") == "12 m3");
  CHECK(track_label(12, TrackGlyph::ENDED, 0, "MISSES") == "12 MISSES");
}

TEST_CASE("13.4.2 timeline table: colour twins and the stacking order", "[gui_display]") {
  CHECK(timeline_styles_in_enum_order());
  CHECK(timeline_style(TimelineMark::TRACK).color == Color::SKY_BLUE);
  CHECK(timeline_style(TimelineMark::INIT).letter == "I");
  CHECK(timeline_style(TimelineMark::CONFIRM).letter == "C");
  CHECK(timeline_style(TimelineMark::SEARCH).letter == "S");
  CHECK(timeline_style(TimelineMark::STOP_DECISION).letter == "DEC");
  CHECK(timeline_style(TimelineMark::RESERVED).pattern == Pattern::HATCH_BACK);
  CHECK(timeline_style(TimelineMark::LATE).letter == "!");
  CHECK(kind_mark(JobKindCode::CONFIRM) == TimelineMark::CONFIRM);
  CHECK(kind_color(JobKindCode::SEARCH) == Color::BLUISH_GREEN);
  CHECK(kind_color(JobKindCode::TRACK) == timeline_style(TimelineMark::TRACK).color);
  // REQ-GUI-016: marks with the same colour differ by pattern or letter.
  for (std::size_t i = 0; i < kTimelineStyles.size(); ++i) {
    for (std::size_t j = i + 1; j < kTimelineStyles.size(); ++j) {
      const TimelineStyle& a = kTimelineStyles[i];
      const TimelineStyle& b = kTimelineStyles[j];
      if (a.color == b.color) CHECK((a.pattern != b.pattern || a.letter != b.letter));
    }
  }
}

TEST_CASE("Hatch lines are clipped exactly to their rectangle", "[gui_display]") {
  const Vec2d lo{10.0, 20.0};
  const Vec2d hi{50.0, 32.0};
  for (Hatch h : {Hatch::FORWARD, Hatch::BACK}) {
    const std::vector<Segment> segs = hatch_segments(lo, hi, h, 4.0);
    CHECK(!segs.empty());
    for (const Segment& s : segs) {
      CHECK(inside(s.a, lo, hi));
      CHECK(inside(s.b, lo, hi));
      const double slope = (s.b.y - s.a.y) / (s.b.x - s.a.x);
      if (h == Hatch::FORWARD) CHECK(std::fabs(slope + 1.0) <= 1e-12);  // '/': y falls as x grows (y down)
      if (h == Hatch::BACK) CHECK(std::fabs(slope - 1.0) <= 1e-12);
      const double c = h == Hatch::BACK ? s.a.x - s.a.y : s.a.x + s.a.y;
      CHECK(std::fabs(c / 4.0 - std::round(c / 4.0)) <= 1e-9);  // absolute grid
    }
  }
  CHECK(hatch_segments(hi, lo, Hatch::FORWARD, 4.0).empty());
  CHECK(hatch_segments(lo, hi, Hatch::FORWARD, 0.0).empty());
}

TEST_CASE("Dotted lines: dash lengths and phase across vertices", "[gui_display]") {
  const std::vector<Segment> d = dash_segments(Vec2d{0.0, 0.0}, Vec2d{12.0, 0.0}, 2.0, 3.0);
  REQUIRE(d.size() == 3);  // [0,2] [5,7] [10,12]
  CHECK(d[0].a.x == 0.0);
  CHECK(d[0].b.x == 2.0);
  CHECK(d[1].a.x == 5.0);
  CHECK(d[2].b.x == 12.0);
  for (const Segment& s : d) CHECK(len(s) <= 2.0 + 1e-12);
  // The phase runs on around a corner: total dash length is the same as on the straight line.
  const std::vector<Segment> c = dash_polyline({Vec2d{0.0, 0.0}, Vec2d{6.0, 0.0}, Vec2d{6.0, 6.0}}, false, 2.0, 3.0);
  double total = 0.0;
  for (const Segment& s : c) total += len(s);
  CHECK(std::fabs(total - 6.0) <= 1e-12);
  CHECK(dash_segments(Vec2d{0.0, 0.0}, Vec2d{0.0, 0.0}, 2.0, 3.0).empty());
  CHECK(dash_segments(Vec2d{0.0, 0.0}, Vec2d{1e9, 0.0}, 0.5, 0.5).size() == kMaxDashes);
}

TEST_CASE("Dot pattern on the absolute grid", "[gui_display]") {
  const std::vector<Vec2d> dots = dot_grid(Vec2d{0.0, 0.0}, Vec2d{9.0, 6.0}, 3.0);
  CHECK(dots.size() == 6);  // x 1.5, 4.5, 7.5; y 1.5, 4.5
  for (const Vec2d& p : dots) CHECK(inside(p, Vec2d{0.0, 0.0}, Vec2d{9.0, 6.0}));
  CHECK(dot_grid(Vec2d{0.0, 0.0}, Vec2d{1e6, 1e6}, 1.0).size() == kMaxDots);
}

TEST_CASE("PPI arcs, sectors and gate pieces through the view", "[gui_display]") {
  const PpiView v{640.0, 400.0, 0.0, 75000.0, 0.004};
  const double a0 = sim::geo::deg_to_rad(29.0);
  const double a1 = sim::geo::deg_to_rad(31.0);
  const std::vector<Vec2d> arc = ppi_arc(v, 100000.0, a0, a1, 4.0);
  REQUIRE(arc.size() >= 2);
  const Vec2d o = to_screen(v, Vec2d{0.0, 0.0});
  for (const Vec2d& p : arc) CHECK(std::fabs(std::hypot(p.x - o.x, p.y - o.y) - 400.0) <= 1e-9);  // 100 km x 0.004
  for (std::size_t i = 1; i < arc.size(); ++i) {
    CHECK(std::hypot(arc[i].x - arc[i - 1].x, arc[i].y - arc[i - 1].y) <= 4.0 + 1e-9);
  }
  const std::vector<Vec2d> sector = ppi_sector(v, 150000.0, a0, a1, 4.0);
  CHECK(sector.front().x == o.x);
  CHECK(sector.front().y == o.y);
  const RingPiece g = ppi_ring_piece(v, 119225.0, 120775.0, a0, a1, 4.0);
  CHECK(g.inner.size() == g.outer.size());
  CHECK(std::fabs(std::hypot(g.inner[0].x - o.x, g.inner[0].y - o.y) - 119225.0 * 0.004) <= 1e-9);
  CHECK(std::fabs(std::hypot(g.outer[0].x - o.x, g.outer[0].y - o.y) - 120775.0 * 0.004) <= 1e-9);
  CHECK(arc_steps(0.0, 4.0) == 1);
  CHECK(arc_steps(1e12, 4.0) == 512);
}

TEST_CASE("Every primitive draws into a headless ImDrawList", "[gui_display]") {
  DrawFixture f;
  ImDrawList* dl = &f.dl;
  const ImVec2 c(100.0f, 100.0f);
  int before = f.vertices();
  for (Theme t : {Theme::DARK, Theme::LIGHT}) {
    for (bool bordered : {false, true}) {
      SymbolStyle s;
      s.theme = t;
      s.bordered = bordered;
      for (TrackGlyph g : {TrackGlyph::INIT_ACQUIRE, TrackGlyph::INIT_CONFIRMING, TrackGlyph::CONFIRMED,
                           TrackGlyph::COASTING, TrackGlyph::ENDED}) {
        draw_track_symbol(dl, c, g, s, false);
        CHECK(f.vertices() > before);
        before = f.vertices();
        draw_track_symbol(dl, c, g, s, true);
        CHECK(f.vertices() > before);
        before = f.vertices();
      }
      draw_truth_symbol(dl, c, s, true);
      draw_detection(dl, c, 6.0f, 3.0f, true, s);
      draw_detection(dl, c, 6.0f, 3.0f, false, s);
      CHECK(f.vertices() > before);
      before = f.vertices();
    }
  }
  const PpiView v{640.0, 400.0, 0.0, 75000.0, 0.004};
  WedgeGeometry w;
  w.alpha_lo_rad = sim::geo::deg_to_rad(29.0);
  w.alpha_hi_rad = sim::geo::deg_to_rad(31.0);
  w.gate_lo_m = 119225.0;
  w.gate_hi_m = 120775.0;
  draw_wedge(dl, v, w, 150000.0, kind_color(JobKindCode::TRACK), wedge_alpha(0, 16), false, Theme::DARK);
  draw_wedge(dl, v, w, 150000.0, kind_color(JobKindCode::SEARCH), wedge_alpha(0, 16), true, Theme::LIGHT);
  draw_ppi_ring(dl, v, 50000.0, false, Theme::DARK);
  draw_ppi_ring(dl, v, 50000.0, true, Theme::DARK);
  draw_dotted_line(dl, ImVec2(0.0f, 0.0f), ImVec2(50.0f, 50.0f), im_color(kTrackTruthLineColor), 1.0f);
  CHECK(f.vertices() > before);
  before = f.vertices();
  for (std::size_t i = 0; i < kTimelineMarkCount; ++i) {
    const TimelineMark m = static_cast<TimelineMark>(i);
    for (Theme t : {Theme::DARK, Theme::LIGHT}) {
      draw_timeline_bar(dl, ImVec2(10.0f, 10.0f), ImVec2(60.0f, 22.0f), m, t);
      draw_timeline_marker(dl, ImVec2(30.0f, 30.0f), m, 4.0f, t);
    }
    INFO("mark " << i);
    CHECK(f.vertices() > before);
    before = f.vertices();
  }
  std::vector<ImVec2> poly;
  for (int j = 0; j < kScopeEllipseVertices; ++j) {
    const double s = sim::constants::TWO_PI * j / kScopeEllipseVertices;
    poly.emplace_back(static_cast<float>(100.0 + 20.0 * std::cos(s)), static_cast<float>(100.0 + 10.0 * std::sin(s)));
  }
  draw_ellipse_outline(dl, poly, im_color(Color::SKY_BLUE));
  CHECK(f.vertices() > before);
  // Colour packing: token RGB with the alpha byte.
  CHECK(im_color(Color::ORANGE) == IM_COL32(0xE6, 0x9F, 0x00, 0xFF));
  CHECK(im_color(Color::SKY_BLUE, 0.25) == IM_COL32(0x56, 0xB4, 0xE9, 64));
  CHECK(im_color(Color::WHITE, 0.0) == IM_COL32(0xFF, 0xFF, 0xFF, 0));
}
