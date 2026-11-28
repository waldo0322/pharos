// SPDX-License-Identifier: MIT
// src/world/target/target_sim.cpp (sim_world). ITargetSim over the aircraft truths of a run (CH05 5.1 - 5.9).
#include "world/target/target_sim.hpp"

#include <algorithm>
#include <cmath>

#include "core/errors.hpp"
#include "core/geo/geo_internal.hpp"

namespace sim::world::target {

TargetSim::TargetSim(const TargetSimConfig& cfg, std::vector<AircraftTargetSpec> targets, Findings& findings) : cfg_(cfg) {
  std::sort(targets.begin(), targets.end(),
            [](const AircraftTargetSpec& a, const AircraftTargetSpec& b) { return a.id < b.id; });
  for (std::size_t i = 1; i < targets.size(); ++i)
    if (targets[i].id == targets[i - 1].id)
      core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, -1, "INTERNAL", "TargetId {} given twice",
                           targets[i].id);
  targets_.reserve(targets.size());
  ids_.reserve(targets.size());
  for (AircraftTargetSpec& spec : targets) {
    if (!(spec.t_spawn_us >= 0 && spec.t_spawn_us < cfg.t_scn_end_us))
      core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, -1, "INTERNAL",
                           "target {} spawns at {} us outside [0, T_end)", spec.id, spec.t_spawn_us);
    ids_.push_back(spec.id);
    Target tg;
    tg.id = spec.id;
    tg.t_spawn_us = spec.t_spawn_us;
    tg.life_us = spec.life_us;
    tg.t_stop_us = truth_stop_us(spec.t_spawn_us, spec.life_us, cfg.t_scn_end_us);  // EQ-05-059
    // 5.1a.1: the grid ends at t_end^decl = min(t_spawn + L_decl, t_scn_end) = t_stop for an aircraft.
    tg.air = std::make_unique<AircraftTruth>(cfg.aircraft, cfg.geo.site, cfg.geo.earth, spec.motion, tg.t_spawn_us,
                                             tg.t_stop_us, cfg.build);
    tg.air->report(findings, spec.id);
    tg.rcs = std::move(spec.rcs);
    if (!(tg.rcs.declared_m2 >= 0.0))
      add_finding(findings, kRuleCfgRange, Severity::Error, spec.id, -1,
                  Msg() << "target.rcs_mean_m2 = " << tg.rcs.declared_m2 << " is negative (CH05 5.10)");
    if (!(spec.cue_range_m > 0.0)) {
      add_finding(findings, kRuleCfgRequired, Severity::Error, spec.id, -1,
                  Msg() << "target.cue_range_m is missing (CH05 5.9.2)");
    } else {
      // A target without a time of EQ-05-060 gets no cue. Its warning W-NOCUE is written by scenario interpretation;
      // the run does not write it again (CH05 5.9.2).
      const AircraftTruth& air = *tg.air;
      const std::optional<Time> t_cue = scan_cue_time(cfg.geo, cfg.cue, [&air](Time t) { return air.query_enu(t).p; },
                                                      tg.t_spawn_us, tg.t_stop_us, spec.cue_range_m);
      if (t_cue) {
        const Vec<3> p = air.query_enu(*t_cue).p;
        tg.cue = CueEvent{spec.id, *t_cue,
                          make_cue(cfg.geo, cfg.cue, p, *t_cue, cfg.master, cfg.run, spec.id, spec.class_id, cfg.cue_slot)};
      }
    }
    targets_.push_back(std::move(tg));
  }
}

std::uint32_t TargetSim::target_count() const { return static_cast<std::uint32_t>(targets_.size()); }

const TargetSim::Target& TargetSim::find(TargetId id, Time t_us) const {
  const auto it = std::lower_bound(targets_.begin(), targets_.end(), id, [](const Target& t, TargetId x) { return t.id < x; });
  if (it == targets_.end() || it->id != id)
    core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, t_us, "INTERNAL", "unknown TargetId {}", id);
  return *it;
}

const AircraftTruth& TargetSim::aircraft(TargetId id) const { return *find(id, -1).air; }

Kin TargetSim::state_enu(const Target& tg, Time t_us) const {
  // 5.1.3: before t_spawn the values of t_spawn, from t_stop on the values of t_stop (ADR-0047)
  return tg.air->query_enu(std::clamp(t_us, tg.t_spawn_us, tg.t_stop_us));
}

TruthStateEnu TargetSim::query_enu(TargetId id, Time t_us) const {
  const Target& tg = find(id, t_us);
  const Kin k = state_enu(tg, t_us);
  TruthStateEnu s{};
  s.t_us = t_us;  // the requested query time
  s.target_id = id;
  s.cls = TargetClass::AIRCRAFT;  // every target is an aircraft (CH05 5.1.1)
  s.alive = tg.t_spawn_us <= t_us && t_us < tg.t_stop_us;
  s.p_enu_m = k.p;
  s.v_enu_mps = k.v;
  s.a_enu_mps2 = k.a;
  s.rcs_mean_m2 = mean_rcs(tg.rcs);
  return s;
}

TruthState TargetSim::query(TargetId id, Time t_us) const {
  // Aircraft truth is integrated in site ENU (5.2.1); the ECEF values come from EQ-04-007 (5.1.2), the rotation of
  // the earth-fixed site applied to velocity and acceleration as they are (CH04 4.6). rcs_mean_m2 is the one of
  // query_enu, so the two views give the same bits.
  const TruthStateEnu e = query_enu(id, t_us);
  TruthState s{};
  s.t_us = t_us;
  s.target_id = id;
  s.cls = e.cls;
  s.alive = e.alive;
  s.p_ecef_m = geo::enu_to_ecef(cfg_.geo.site, e.p_enu_m);
  s.v_ecef_mps = geo::rot_enu_to_ecef(cfg_.geo.site, e.v_enu_mps);
  s.a_ecef_mps2 = geo::rot_enu_to_ecef(cfg_.geo.site, e.a_enu_mps2);
  s.rcs_mean_m2 = e.rcs_mean_m2;
  return s;
}

Lifetime TargetSim::lifetime(TargetId id) const {
  const Target& tg = find(id, -1);
  return Lifetime{tg.t_spawn_us, tg.t_stop_us};
}

std::optional<CueEvent> TargetSim::cue(TargetId id) const { return find(id, -1).cue; }

std::optional<TruthEndPlan> TargetSim::truth_end(TargetId id) const {
  const Target& tg = find(id, -1);
  return plan_truth_end(tg.t_spawn_us, tg.life_us, cfg_.t_scn_end_us);
}

}  // namespace sim::world::target
