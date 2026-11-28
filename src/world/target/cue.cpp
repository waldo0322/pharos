// SPDX-License-Identifier: MIT
// src/world/target/cue.cpp (sim_world). Lifetime (CH05 5.9.1) and MDL-TGT-CUE-v1 (5.9.2).
#include "world/target/cue.hpp"

#include <algorithm>
#include <cmath>

#include <pharos/geo.hpp>

#include "core/errors.hpp"
#include "core/num/bw_table.hpp"
#include "core/rng/key.hpp"
#include "core/time.hpp"

namespace sim::world::target {

Time truth_stop_us(Time t_spawn_us, Time life_us, Time t_scn_end_us) {
  Time t = t_scn_end_us;
  if (life_us >= 0) t = std::min(t, core::time_add_or_abort(t_spawn_us, life_us, t_spawn_us));
  return t;
}

std::optional<TruthEndPlan> plan_truth_end(Time t_spawn_us, Time life_us, Time t_scn_end_us) {
  const Time t_stop = truth_stop_us(t_spawn_us, life_us, t_scn_end_us);
  if (!(t_stop < t_scn_end_us)) return std::nullopt;  // SCENARIO_END handles the target (ADR-0051)
  return TruthEndPlan{t_stop};
}

std::optional<Time> scan_cue_time(const geo::GeoConfig& cfg, const CueParams& prm,
                                  const std::function<Vec<3>(Time)>& pos_enu, Time t_spawn_us, Time t_stop_us,
                                  double r_cue_m) {
  for (Time t = core::grid_ceil(t_spawn_us, 0, kCueGridUs); t >= 0 && t < t_stop_us;
       t = core::time_add_or_abort(t, kCueGridUs, t)) {
    const Vec<3> p = pos_enu(t);
    if (!geo::coverage(cfg, p, prm.tau_e_s, 0.0).inside) continue;  // Cov_s = C(p; tau_e,s, 0) (EQ-04-038)
    // ||p(t) - p_site|| is the slant range r of EQ-04-009, the R that EQ-05-061 rounds (5.9.2).
    if (geo::enu_to_rbe(cfg.site, p).range_m <= r_cue_m) return t;
  }
  return std::nullopt;
}

CueSpacing cue_spacing(const CueParams& prm, const geo::Site& site, double b_rad, double e_rad) {
  if (prm.mode == BeamSpacingMode::DECLARED) return CueSpacing{prm.spacing_rad, prm.spacing_rad};
  if (prm.bw_one_way_b == nullptr || prm.bw_one_way_e == nullptr)
    core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, -1, "INTERNAL",
                         "cue BEAMWIDTH spacing without beamwidth tables");
  return CueSpacing{num::bw_table_read(*prm.bw_one_way_b, b_rad), num::bw_table_read(*prm.bw_one_way_e, e_rad - site.tilt_rad)};
}

CueMeasurement cue_measurement(double r_m, double b_rad, double e_rad, double dr_m, const CueSpacing& sp, rng::Stream& s) {
  const double u1 = s.uniform01();
  const double u2 = s.uniform01();
  CueMeasurement m{};
  m.range_m = dr_m * static_cast<double>(std::llround(r_m / dr_m));  // rd[.]: nearest, half away from zero
  m.bearing_rad = b_rad + sp.s_b_rad * (u1 - 0.5);
  m.elevation_rad = e_rad + sp.s_e_rad * (u2 - 0.5);
  return m;
}

bool cue_pointing_inside(const geo::GeoConfig& cfg, const CueMeasurement& m) {
  // The angle and line-of-sight terms of the coverage test C(p; tau, margin) (EQ-04-038) at the cued position.
  if (!geo::fov_angle_inside(cfg, m.bearing_rad, m.elevation_rad)) return false;
  return geo::los_visible(cfg, geo::rbe_to_enu(cfg.site, geo::Rbe{m.range_m, m.bearing_rad, m.elevation_rad}));
}

core::Cue make_cue(const geo::GeoConfig& cfg, const CueParams& prm, const Vec<3>& p_enu_at_cue, Time t_cue_us,
                   std::uint64_t master, std::uint64_t run, TargetId tid, const ClassId& class_id, rng::DrawSlot* slot) {
  const geo::Rbe rbe = geo::enu_to_rbe(cfg.site, p_enu_at_cue);  // R, B, E of the truth at t_cue (BE)
  rng::Stream s(rng::derive_key(master, run, rng::Purpose::Cue, tid, 0), slot);  // index 0: cue number in the target
  const CueSpacing sp = cue_spacing(prm, cfg.site, rbe.b_rad, rbe.e_rad);
  // The cue stands for the pointing of the search beam that detected the target. A search beam points inside the
  // scan limits and above the horizon, so a draw outside them is redrawn from the same stream: the cued angles are
  // uniform on the part of the cell that lies in coverage. Draws inside coverage are kept, so cues away from the
  // edges are unchanged. The truth angles are inside (t_cue lies in coverage, EQ-05-060), the fallback after
  // kCueMaxDraws draws.
  CueMeasurement m = cue_measurement(rbe.range_m, rbe.b_rad, rbe.e_rad, prm.dr_m, sp, s);
  for (int k = 1; k < kCueMaxDraws && !cue_pointing_inside(cfg, m); ++k)
    m = cue_measurement(rbe.range_m, rbe.b_rad, rbe.e_rad, prm.dr_m, sp, s);
  if (!cue_pointing_inside(cfg, m)) {
    m.bearing_rad = rbe.b_rad;
    m.elevation_rad = rbe.e_rad;
  }
  core::Cue c{};
  c.cue_id = 0;
  c.t_us = t_cue_us;
  c.range_m = m.range_m;
  c.bearing_rad = m.bearing_rad;
  c.elevation_rad = m.elevation_rad;
  c.search_waveform = prm.search_waveform;
  c.class_id = class_id;
  return c;
}

}  // namespace sim::world::target
