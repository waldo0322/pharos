// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/target_api.hpp (sim_world). The truth types and the query interface of the target simulation, as
// declared in the CH02 2.4.2 code block (fields of CH05 5.1.2, meaning of the values CH05 5.1.3). This header is their
// declaration site; src/world/world_api.hpp includes it and declares nothing of its own (CH02 2.4.2).

#include <cstdint>
#include <optional>
#include <span>

#include <pharos/types.hpp>

#include "core/messages.hpp"  // Cue (CH05 5.9.2); no truth
#include "world/ids.hpp"

namespace sim::world {

using core::Cue;

struct TruthState {        // ECEF (EQ-05-001); fields as declared in CH05 5.1.2
  Time t_us;               // the requested query time
  TargetId target_id;
  TargetClass cls;
  bool alive;              // t_spawn <= t < t_stop (CH05 5.9)
  Vec<3> p_ecef_m;         // position, ECEF
  Vec<3> v_ecef_mps;       // velocity relative to ECEF
  Vec<3> a_ecef_mps2;      // kinematic acceleration, ECEF
  double rcs_mean_m2;      // mean RCS at t_us (CH05 MDL-TGT-RCSMEAN-v1)
};

struct TruthStateEnu {     // site ENU view of the same state (CH05 5.1.2)
  Time t_us; TargetId target_id; TargetClass cls; bool alive;
  Vec<3> p_enu_m, v_enu_mps, a_enu_mps2; double rcs_mean_m2; };

struct CueEvent { TargetId target; Time t_us; Cue cue; };                  // Cue has no TargetId; cue.cue_id links the two
struct Lifetime { Time t_spawn_us; Time t_stop_us; };   // CH05 5.1.3

class ITargetSim {         // CH05; truth is a pure function of (TargetId, t)
 public:
  virtual ~ITargetSim() = default;
  virtual std::uint32_t target_count() const = 0;
  // TargetIds are not contiguous (CH10 EQ-10-006): callers iterate this span, never 0 .. target_count() - 1 (5.1.3).
  virtual std::span<const TargetId> target_ids() const = 0;        // every scenario target, strictly ascending, fixed
                                                                   // for the run; includes targets not yet spawned or
                                                                   // already ended (callers filter by lifetime)
  virtual TruthState query(TargetId, Time t_us) const = 0;         // CH05 5.1.3; may fill a run-local grid cache
  virtual TruthStateEnu query_enu(TargetId, Time t_us) const = 0;  // site ENU view of the same state
  virtual Lifetime lifetime(TargetId) const = 0;                   // known at TRUTH_SPAWN (CH03 3.3.2)
  virtual std::optional<CueEvent> cue(TargetId) const = 0;         // at most one cue per target (CH05 5.9.2);
                                                                   // cue.cue_id is set by RunContext (2.3.2a)
};

}  // namespace sim::world
