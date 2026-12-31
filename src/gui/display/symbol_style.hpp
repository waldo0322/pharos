// SPDX-License-Identifier: MIT
// Symbols and states of CH13 13.4.2 as data: the geographic symbol table (track, truth, detection, wedge, rings) and
// the beam-timeline kind and marker table, whose order is also the stacking order. Every colour meaning has a shape,
// pattern or letter twin (REQ-GUI-016), so the tables below never differ in colour alone. Drawing: draw/symbols.hpp.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <pharos/track_view.hpp>  // TrackStatus
#include <pharos/types.hpp>

#include "gui/display/colors.hpp"
#include "gui/model/snapshot.hpp"  // InitPhase, JobKindCode

namespace sim::gui::display {

enum class TrackGlyph : std::uint8_t {
  INIT_ACQUIRE,     // square, outline only, ORANGE
  INIT_CONFIRMING,  // square with a centre dot, outline only, YELLOW
  CONFIRMED,        // circle, filled, SKY_BLUE (consecutive misses 0)
  COASTING,         // circle, outline only, SKY_BLUE, label m<misses>
  ENDED,            // x, GREY_60, label end-reason token (while fading, GuiParams::track_ended_fade_us)
};

enum class GlyphShape : std::uint8_t { SQUARE, SQUARE_DOT, CIRCLE, CROSS_X, PLUS };

struct GlyphStyle {
  GlyphShape shape;
  bool filled;
  Color color;
};

constexpr GlyphStyle track_glyph_style(TrackGlyph g) noexcept {
  switch (g) {
    case TrackGlyph::INIT_ACQUIRE: return {GlyphShape::SQUARE, false, Color::ORANGE};
    case TrackGlyph::INIT_CONFIRMING: return {GlyphShape::SQUARE_DOT, false, Color::YELLOW};
    case TrackGlyph::CONFIRMED: return {GlyphShape::CIRCLE, true, Color::SKY_BLUE};
    case TrackGlyph::COASTING: return {GlyphShape::CIRCLE, false, Color::SKY_BLUE};
    case TrackGlyph::ENDED: return {GlyphShape::CROSS_X, false, Color::GREY_60};
  }
  return {GlyphShape::CIRCLE, true, Color::SKY_BLUE};
}

// The glyph of a live track. An INIT track without a phase (InitPhase::NONE, e.g. a replay row before its first
// posterior row) is drawn as ACQUIRE.
constexpr TrackGlyph track_glyph(TrackStatus status, InitPhase phase, std::int32_t consecutive_misses) noexcept {
  if (status == TrackStatus::CONFIRMED) return consecutive_misses >= 1 ? TrackGlyph::COASTING : TrackGlyph::CONFIRMED;
  return phase == InitPhase::CONFIRMING ? TrackGlyph::INIT_CONFIRMING : TrackGlyph::INIT_ACQUIRE;
}

// 13.4.2 label column: "<TrackId>", "<TrackId> m<misses>" while coasting, "<TrackId> <end reason>" when ended.
std::string track_label(TrackId id, TrackGlyph g, std::int32_t consecutive_misses, std::string_view end_reason);

// Other geographic symbols (13.4.2).
inline constexpr Color kSelectedRingColor = Color::WHITE;      // selected track: symbol plus a 2 px outer ring
inline constexpr float kSelectedRingPx = 2.0f;
inline constexpr Color kF1RingColor = Color::VERMILLION;       // F1-lost truth: + and ring, label "F1" in a text colour
inline constexpr Color kTrackTruthLineColor = Color::GREY_60;  // track-truth link: thin dotted line
inline constexpr Color kDetectionColor = Color::REDDISH_PURPLE;  // C-SCOPE detection: dot and +-1 sigma cross
inline constexpr Color kRingColor = Color::MUTED_DARK;         // FOV edges, range rings (solid), receive window (dotted)
inline constexpr Color kRunningOutlineColor = Color::WHITE;    // running dwell: thick white outline

// The colour of a job kind: wedge fill and timeline bar (CH12 task_kind codes).
constexpr Color kind_color(JobKindCode k) noexcept {
  switch (k) {
    case JobKindCode::TRACK: return Color::SKY_BLUE;
    case JobKindCode::INIT: return Color::ORANGE;
    case JobKindCode::CONFIRM: return Color::YELLOW;
    case JobKindCode::SEARCH: return Color::BLUISH_GREEN;
  }
  return Color::SKY_BLUE;
}

// Beam-timeline kinds and markers (13.4.2 second table).
enum class TimelineMark : std::uint8_t {
  TRACK,
  INIT,
  CONFIRM,
  SEARCH,
  STOP_DECISION,
  RESERVED,
  SWITCH,           // beam switch t_sw
  LATE,             // late look
  CLAMP,
  DECISION_REPORT,
  DISCARD,          // discarded or cancelled job; the letter is the reason token
  PENDING,          // pending job, release to deadline
  OVERDUE,          // pending job past its deadline
};
inline constexpr std::size_t kTimelineMarkCount = 13;

enum class Pattern : std::uint8_t {
  FILL,
  HATCH_FORWARD,  // '/'
  HATCH_BACK,     // '\'
  DOTS,
  OUTLINE_2PX,
  TRIANGLE_DOWN,
  DIAMOND,
  SLASHED_CIRCLE,
  THIN_BAR,
};

struct TimelineStyle {
  TimelineMark mark;
  Color color;
  Pattern pattern;
  std::string_view letter;  // "" for none; DISCARD shows its reason token instead
};

// Table order = stacking order (13.4.2).
inline constexpr std::array<TimelineStyle, kTimelineMarkCount> kTimelineStyles{{
    {TimelineMark::TRACK, Color::SKY_BLUE, Pattern::FILL, ""},
    {TimelineMark::INIT, Color::ORANGE, Pattern::FILL, "I"},
    {TimelineMark::CONFIRM, Color::YELLOW, Pattern::FILL, "C"},
    {TimelineMark::SEARCH, Color::BLUISH_GREEN, Pattern::FILL, "S"},
    {TimelineMark::STOP_DECISION, Color::GREY_60, Pattern::HATCH_FORWARD, "DEC"},
    {TimelineMark::RESERVED, Color::BLUISH_GREEN, Pattern::HATCH_BACK, "RSV"},
    {TimelineMark::SWITCH, Color::GREY_60, Pattern::DOTS, ""},
    {TimelineMark::LATE, Color::VERMILLION, Pattern::OUTLINE_2PX, "!"},
    {TimelineMark::CLAMP, Color::REDDISH_PURPLE, Pattern::TRIANGLE_DOWN, ""},
    {TimelineMark::DECISION_REPORT, Color::WHITE, Pattern::DIAMOND, ""},
    {TimelineMark::DISCARD, Color::VERMILLION, Pattern::SLASHED_CIRCLE, ""},
    {TimelineMark::PENDING, Color::MUTED_DARK, Pattern::THIN_BAR, ""},
    {TimelineMark::OVERDUE, Color::VERMILLION, Pattern::HATCH_FORWARD, ""},
}};

constexpr bool timeline_styles_in_enum_order() noexcept {
  for (std::size_t i = 0; i < kTimelineStyles.size(); ++i) {
    if (static_cast<std::size_t>(kTimelineStyles[i].mark) != i) return false;
  }
  return true;
}
static_assert(timeline_styles_in_enum_order());

constexpr const TimelineStyle& timeline_style(TimelineMark m) noexcept {
  return kTimelineStyles[static_cast<std::size_t>(m)];
}

constexpr TimelineMark kind_mark(JobKindCode k) noexcept {
  switch (k) {
    case JobKindCode::TRACK: return TimelineMark::TRACK;
    case JobKindCode::INIT: return TimelineMark::INIT;
    case JobKindCode::CONFIRM: return TimelineMark::CONFIRM;
    case JobKindCode::SEARCH: return TimelineMark::SEARCH;
  }
  return TimelineMark::TRACK;
}

// 13.4.3 rule 5: letters on a bar are TEXT_LIGHT; a BLUE bar carries none (3.3564 < 4.5).
constexpr bool bar_letter_allowed(Color bar) noexcept { return bar != Color::BLUE; }

}  // namespace sim::gui::display
