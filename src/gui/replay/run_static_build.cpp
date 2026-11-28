// SPDX-License-Identifier: MIT
#include "gui/replay/run_static_build.hpp"

#include <charconv>
#include <cmath>
#include <string_view>
#include <system_error>

#include <pharos/geo.hpp>

namespace sim::gui::replay {

using serial::TomlValue;
using serial::Value;

namespace {

const TomlValue* at(const TomlValue& c, std::string_view path) { return c.find_path(path); }

std::int64_t int_at(const TomlValue& c, std::string_view path, std::int64_t def) {
  const TomlValue* v = at(c, path);
  return v != nullptr && v->is_int() ? v->as_int() : def;
}

double real_at(const TomlValue& c, std::string_view path, double def) {
  const TomlValue* v = at(c, path);
  if (v == nullptr) return def;
  if (v->is_float()) return v->as_float();
  if (v->is_int()) return static_cast<double>(v->as_int());
  return def;
}

const std::string* text_at(const TomlValue& c, std::string_view path) {
  const TomlValue* v = at(c, path);
  return v != nullptr && v->is_string() ? &v->as_string() : nullptr;
}

std::vector<double> reals_at(const TomlValue& c, std::string_view path) {
  std::vector<double> out;
  const TomlValue* v = at(c, path);
  if (v == nullptr || !v->is_array()) return out;
  for (const TomlValue& e : v->as_array()) {
    if (e.is_float()) out.push_back(e.as_float());
    else if (e.is_int()) out.push_back(static_cast<double>(e.as_int()));
  }
  return out;
}

const std::string* json_text(const Value& v, std::string_view a, std::string_view b) {
  const Value* m = v.find(a);
  if (m == nullptr) return nullptr;
  m = m->find(b);
  return m != nullptr && m->is_string() ? &m->as_string() : nullptr;
}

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

constexpr IntKey kGuiInts[] = {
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
constexpr RealKey kGuiReals[] = {
    {"gui.gantt.min_px_per_dwell", &GuiParams::gantt_min_px_per_dwell},
    {"gui.ppi.max_range_m", &GuiParams::ppi_max_range_m},
    {"gui.ppi.ring_step_m", &GuiParams::ppi_ring_step_m},
    {"gui.ppi.vel_leader_s", &GuiParams::ppi_vel_leader_s},
    {"gui.track.ellipse_prob", &GuiParams::track_ellipse_prob},
    {"gui.text_refresh_hz", &GuiParams::text_refresh_hz},
};
constexpr BoolKey kGuiBools[] = {
    {"gui.pacing.start_paused", &GuiParams::pacing_start_paused},
    {"gui.truth.show", &GuiParams::truth_show},
    {"gui.truth.extrapolate", &GuiParams::truth_extrapolate},
};

}  // namespace

RunIdentity run_identity(const Value& m) {
  RunIdentity id;
  if (const std::string* s = json_text(m, "run", "scenario_id")) id.scenario_id = *s;
  if (const std::string* s = json_text(m, "run", "master_seed")) {
    std::int64_t v = 0;
    const auto r = std::from_chars(s->data(), s->data() + s->size(), v);
    if (r.ec == std::errc{} && r.ptr == s->data() + s->size()) id.master_seed = v;
  }
  if (const Value* run = m.find("run"); run != nullptr) {
    if (const Value* ri = run->find("run_index"); ri != nullptr && ri->is_int()) {
      id.run_index = static_cast<std::uint32_t>(ri->as_int());
    }
  }
  if (const std::string* s = json_text(m, "run", "run_id")) id.run_rel_path = *s;
  if (const std::string* s = json_text(m, "run", "policy_name")) id.policy_name = *s;
  if (const std::string* s = json_text(m, "log", "level")) id.log_level = *s;
  if (const Value* f = m.find("flags"); f != nullptr) {
    if (const Value* r = f->find("exploratory_reasons"); r != nullptr && r->is_array()) {
      for (const Value& e : r->as_array()) {
        if (e.is_string()) id.exploratory_reasons.push_back(e.as_string());
      }
    }
  }
  return id;
}

GuiParams gui_params_from_config(const TomlValue& c) {
  GuiParams p;
  for (const IntKey& k : kGuiInts) {
    if (const TomlValue* v = at(c, k.path); v != nullptr && v->is_int()) p.*k.member = v->as_int();
  }
  for (const RealKey& k : kGuiReals) p.*k.member = real_at(c, k.path, p.*k.member);
  for (const BoolKey& k : kGuiBools) {
    if (const TomlValue* v = at(c, k.path); v != nullptr && v->is_bool()) p.*k.member = v->as_bool();
  }
  if (const std::string* s = text_at(c, "gui.console.level")) {
    p.console_level = *s == "L1" ? ConsoleLevel::L1 : *s == "L3" ? ConsoleLevel::L3 : ConsoleLevel::L2;
  }
  if (const std::string* s = text_at(c, "gui.gantt.rows")) {
    p.gantt_rows = *s == "BEAM" ? GanttRows::BEAM : *s == "TRACK" ? GanttRows::TRACK : GanttRows::KIND;
  }
  if (const std::string* s = text_at(c, "gui.ppi.range_axis")) {
    p.ppi_range_axis = *s == "GROUND" ? PpiRangeAxis::GROUND : PpiRangeAxis::SLANT;
  }
  if (const std::string* s = text_at(c, "gui.track.predict")) {
    p.track_predict = *s == "NONE" ? TrackPredict::NONE : TrackPredict::CV;
  }
  return p;
}

RunStatic run_static_without_models(const RunIdentity& id, const TomlValue& c, const TomlValue& scenario) {
  RunStatic rs;
  rs.scenario_id = id.scenario_id;
  rs.master_seed = id.master_seed;
  rs.run_index = id.run_index;
  rs.run_rel_path = id.run_rel_path;
  rs.policy_name = id.policy_name;
  rs.log_level = id.log_level;
  rs.exploratory_reasons = id.exploratory_reasons;

  rs.t_end_us = int_at(c, "run.end_us", 0);
  rs.t_d_us = int_at(c, "radar.dwell_time_us", 1000);
  rs.k_max = static_cast<std::int32_t>(int_at(c, "radar.max_dwells_per_look", 5));
  rs.t_min_us = int_at(c, "radar.min_set_interval_us", 100000);
  rs.t_sw_us = int_at(c, "radar.beam_switch_us", 0);

  const std::int64_t wf = int_at(c, "radar.waveform.id", 8);
  const std::vector<double> tau = reals_at(c, "radar.waveform.tau_e_s");
  if (wf >= 1 && static_cast<std::size_t>(wf) <= tau.size()) rs.radar.tau_e_us = tau[static_cast<std::size_t>(wf - 1)] * 1e6;
  rs.radar.gate_half_m = real_at(c, "radar.range.track_gate_half_m", 0.0);
  rs.radar.b_max_rad = geo::deg_to_rad(real_at(c, "geo.fov.b_max_deg", 60.0));
  rs.radar.e_max_rad = geo::deg_to_rad(real_at(c, "geo.fov.eb_max_deg", 60.0));
  rs.radar.e_b_rad = geo::deg_to_rad(real_at(c, "site.face_tilt_deg", 0.0));
  rs.radar.alpha_f_rad = geo::deg_to_rad(real_at(c, "site.face_azimuth_deg", 0.0));

  rs.site.lat_rad = geo::deg_to_rad(real_at(c, "site.lat_deg", 0.0));
  rs.site.lon_rad = geo::deg_to_rad(real_at(c, "site.lon_deg", 0.0));
  rs.site.h_m = real_at(c, "site.height_m", 0.0);

  if (const std::string* v = text_at(c, "models.MDL-RRM-SEARCH-v1")) rs.search.variant = *v;

  if (const TomlValue* classes = at(c, "track_class"); classes != nullptr && classes->is_table()) {
    for (const serial::TomlMember& m : classes->as_table()) {
      if (!m.value.is_table()) continue;
      rs.classes.push_back(ClassStatic{m.key, real_at(m.value, "weight", 1.0),
                                       static_cast<std::int32_t>(int_at(m.value, "dwells", 1))});
    }
  }
  rs.tau_del = real_at(c, "track_mgmt.exist.tau_del", 0.0);

  if (const TomlValue* targets = scenario.find("target"); targets != nullptr && targets->is_array()) {
    for (const TomlValue& t : targets->as_array()) {
      if (!t.is_table()) continue;
      TargetStatic ts;
      ts.target_id = int_at(t, "id", 0);
      if (const std::string* s = text_at(t, "track_class")) ts.cls = *s;
      if (const std::string* s = text_at(t, "label"); s != nullptr && !s->empty()) {
        ts.label = *s;
      } else if (const std::string* n = text_at(t, "name")) {
        ts.label = *n;
      }
      ts.t_spawn_us = int_at(t, "spawn_us", -1);
      ts.t_end_us = int_at(t, "end_us", -1);
      rs.targets.push_back(std::move(ts));
    }
  }

  if (const TomlValue* models = at(c, "models"); models != nullptr && models->is_table()) {
    for (const serial::TomlMember& m : models->as_table()) {
      if (m.value.is_string()) rs.models.push_back(ModelStatic{m.key, m.value.as_string()});
    }
  }
  // SPEC-GAP: the plug-in metadata of 13.2.3 (layers, counter names) comes from the plug-in registration table of
  // the build, which sim_app holds; only the ALG IDs and variants of the configuration are filled here.
  if (const TomlValue* plugins = at(c, "policy.plugins"); plugins != nullptr && plugins->is_array()) {
    for (const TomlValue& p : plugins->as_array()) {
      if (!p.is_string()) continue;
      PluginStatic ps;
      ps.alg_id = p.as_string();
      for (const ModelStatic& m : rs.models) {
        if (m.id == ps.alg_id) ps.variant = m.variant;
      }
      rs.plugins.push_back(std::move(ps));
    }
  }

  rs.rt_quantiles = reals_at(c, "evaluation.rt.quantiles");
  rs.maneuver_thr_mps2 = reals_at(c, "evaluation.acc.maneuver_thr_mps2");
  rs.gui = gui_params_from_config(c);
  return rs;
}

}  // namespace sim::gui::replay
