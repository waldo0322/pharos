// SPDX-License-Identifier: MIT
#include "gui/editor/gui_params_read.hpp"

#include <cstdint>
#include <string_view>

namespace sim::gui::editor {
namespace {

using serial::TomlValue;

struct IntKey {
  std::string_view path;
  std::int64_t GuiParams::*member;
};
struct RealKey {
  std::string_view path;
  double GuiParams::*member;
};
struct BoolKey {
  std::string_view path;
  bool GuiParams::*member;
};

constexpr IntKey kInts[] = {
    {"gui.pacing.speed_permille", &GuiParams::pacing_speed_permille},
    {"gui.pacing.max_lag_us", &GuiParams::pacing_max_lag_us},
    {"gui.snapshot_period_us", &GuiParams::snapshot_period_us},
    {"gui.dwell_ring_size", &GuiParams::dwell_ring_size},
    {"gui.dwell_truth_ring_size", &GuiParams::dwell_truth_ring_size},
    {"gui.look_ring_size", &GuiParams::look_ring_size},
    {"gui.det_ring_size", &GuiParams::det_ring_size},
    {"gui.event_ring_size", &GuiParams::event_ring_size},
    {"gui.eval_ring_size", &GuiParams::eval_ring_size},
    {"gui.truth_ring_size", &GuiParams::truth_ring_size},
    {"gui.truth_trail_every", &GuiParams::truth_trail_every},
    {"gui.history.max_dwells", &GuiParams::history_max_dwells},
    {"gui.history.max_dwell_truth", &GuiParams::history_max_dwell_truth},
    {"gui.history.max_looks", &GuiParams::history_max_looks},
    {"gui.history.max_events", &GuiParams::history_max_events},
    {"gui.history.max_truth", &GuiParams::history_max_truth},
    {"gui.history.max_dets", &GuiParams::history_max_dets},
    {"gui.history.max_eval", &GuiParams::history_max_eval},
    {"gui.gantt.window_past_us", &GuiParams::gantt_window_past_us},
    {"gui.gantt.window_future_us", &GuiParams::gantt_window_future_us},
    {"gui.gantt.max_track_rows", &GuiParams::gantt_max_track_rows},
    {"gui.gantt.max_queue_rows", &GuiParams::gantt_max_queue_rows},
    {"gui.ppi.wedge_count", &GuiParams::ppi_wedge_count},
    {"gui.ppi.trail_us", &GuiParams::ppi_trail_us},
    {"gui.track.ended_fade_us", &GuiParams::track_ended_fade_us},
    {"gui.util_bin_us", &GuiParams::util_bin_us},
    {"gui.series.max_points_per_px", &GuiParams::series_max_points_per_px},
};
constexpr RealKey kReals[] = {
    {"gui.gantt.min_px_per_dwell", &GuiParams::gantt_min_px_per_dwell},
    {"gui.ppi.max_range_m", &GuiParams::ppi_max_range_m},
    {"gui.ppi.ring_step_m", &GuiParams::ppi_ring_step_m},
    {"gui.ppi.vel_leader_s", &GuiParams::ppi_vel_leader_s},
    {"gui.track.ellipse_prob", &GuiParams::track_ellipse_prob},
    {"gui.text_refresh_hz", &GuiParams::text_refresh_hz},
};
constexpr BoolKey kBools[] = {
    {"gui.pacing.start_paused", &GuiParams::pacing_start_paused},
    {"gui.truth.show", &GuiParams::truth_show},
    {"gui.truth.extrapolate", &GuiParams::truth_extrapolate},
};

const std::string* text_at(const TomlValue& c, std::string_view path) {
  const TomlValue* v = c.find_path(path);
  return v != nullptr && v->is_string() ? &v->as_string() : nullptr;
}

}  // namespace

GuiParams gui_params_of(const TomlValue& c) {
  GuiParams p;
  for (const IntKey& k : kInts) {
    if (const TomlValue* v = c.find_path(k.path); v != nullptr && v->is_int()) p.*k.member = v->as_int();
  }
  for (const RealKey& k : kReals) {
    const TomlValue* v = c.find_path(k.path);
    if (v != nullptr && v->is_float()) p.*k.member = v->as_float();
    else if (v != nullptr && v->is_int()) p.*k.member = static_cast<double>(v->as_int());
  }
  for (const BoolKey& k : kBools) {
    if (const TomlValue* v = c.find_path(k.path); v != nullptr && v->is_bool()) p.*k.member = v->as_bool();
  }
  if (const std::string* s = text_at(c, "gui.console.level")) {
    if (*s == "L1") p.console_level = ConsoleLevel::L1;
    else if (*s == "L3") p.console_level = ConsoleLevel::L3;
    else p.console_level = ConsoleLevel::L2;
  }
  if (const std::string* s = text_at(c, "gui.gantt.rows")) {
    if (*s == "BEAM") p.gantt_rows = GanttRows::BEAM;
    else if (*s == "TRACK") p.gantt_rows = GanttRows::TRACK;
    else p.gantt_rows = GanttRows::KIND;
  }
  if (const std::string* s = text_at(c, "gui.ppi.range_axis")) {
    p.ppi_range_axis = *s == "GROUND" ? PpiRangeAxis::GROUND : PpiRangeAxis::SLANT;
  }
  if (const std::string* s = text_at(c, "gui.track.predict")) {
    p.track_predict = *s == "NONE" ? TrackPredict::NONE : TrackPredict::CV;
  }
  return p;
}

}  // namespace sim::gui::editor
