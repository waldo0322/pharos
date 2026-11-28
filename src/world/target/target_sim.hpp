// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/target_sim.hpp (sim_world). The run's target simulation: ITargetSim (CH02 2.4.2, CH05 5.1.3) over
// the aircraft truths of one run, with the mean RCS (5.7), the lifetimes (5.9.1) and the cues (5.9.2).
// It is placed next to the model files in src/world/target/ (CH02 2.10.8). Every target spec is an aircraft whose
// motion the scenario resolver has turned into control channels (CH10 10.3.3).

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/rng.hpp>
#include <pharos/types.hpp>

#include "world/target/aircraft_seg.hpp"
#include "world/target/cue.hpp"
#include "world/target/findings.hpp"
#include "world/target/rcs_mean.hpp"
#include "world/target/target_api.hpp"

namespace sim::world::target {

struct AircraftTargetSpec {
  TargetId id = 0;
  Time t_spawn_us = 0;
  Time life_us = -1;          // L_decl (target.life_us), -1 when not declared
  AircraftMotion motion;      // resolved channels (relative times)
  RcsMeanSpec rcs;            // DECLARED value (5.7.1)
  double cue_range_m = 0.0;   // R_cue; not positive = missing (E-CFG, 5.9.2)
  ClassId class_id{};         // declared track class (scenario metadata, CH07 7.7.2)
};

struct TargetSimConfig {
  geo::GeoConfig geo;                    // site, earth, line of sight (CH04 make_geo_config)
  AircraftModelParams aircraft;          // target_model.aircraft.*
  AircraftBuildOptions build;
  CueParams cue;
  Time t_scn_end_us = 0;                 // T_end (run.end_us)
  std::uint64_t master = 0;              // run.master_seed as uint64 (CH02 2.4.2)
  std::uint64_t run = 0;                 // run index
  rng::DrawSlot* cue_slot = nullptr;     // ledger cell of purpose 9 (CH02 2.7.4)
};

class TargetSim final : public ITargetSim {
 public:
  // Builds every target's truth (one pass over its grid, 5.1a), its lifetime and its cue, and adds the findings of
  // 5.10 to findings (the run reads only whether one is an error). W-NOCUE is not among them (5.9.2).
  TargetSim(const TargetSimConfig& cfg, std::vector<AircraftTargetSpec> targets, Findings& findings);

  std::uint32_t target_count() const override;
  std::span<const TargetId> target_ids() const override { return ids_; }
  TruthState query(TargetId id, Time t_us) const override;
  TruthStateEnu query_enu(TargetId id, Time t_us) const override;
  Lifetime lifetime(TargetId id) const override;
  std::optional<CueEvent> cue(TargetId id) const override;

  // TRUTH_END of the target, if one is to be inserted at its TRUTH_SPAWN (CH03 3.2.4, 3.3.2).
  std::optional<TruthEndPlan> truth_end(TargetId id) const;
  const AircraftTruth& aircraft(TargetId id) const;

 private:
  struct Target {
    TargetId id;
    Time t_spawn_us;
    Time t_stop_us;
    Time life_us;
    std::unique_ptr<AircraftTruth> air;
    RcsMeanSpec rcs;
    std::optional<CueEvent> cue;
  };
  const Target& find(TargetId id, Time t_us) const;
  Kin state_enu(const Target& tg, Time t_us) const;

  TargetSimConfig cfg_;
  std::vector<Target> targets_;  // TargetId ascending
  std::vector<TargetId> ids_;    // the TargetIds of targets_, built once in the constructor
};

}  // namespace sim::world::target
