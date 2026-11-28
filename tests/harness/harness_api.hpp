// SPDX-License-Identifier: MIT
// tests/harness/harness_api.hpp. The test hook interfaces of CH14 14.5.1 (MDL-VV-HARNESS-v1) and the per-run seam
// object that carries them into a run. Test executables
// only (CH14 14.2.4 rule S6, REQ-VV-009): nothing under src/ includes this header; the run assembler holds a
// `const sim::test::Seams*` only when PHAROS_TEST_HOOKS is defined.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>

#include <pharos/types.hpp>

#include "control/control_api.hpp"       // control::IResourceManager, ITracker, ITrackManager (CH02 2.4.3)
#include "core/services.hpp"             // core::IEventSink, IEvalTap, IRecordSink (CH02 2.4.4)
#include "world/target/target_api.hpp"   // world::ITargetSim and the truth structs (CH02 2.4.2)

namespace sim::test {

using world::TargetId;
using world::TruthState;
using world::TruthStateEnu;

class ITruthOverride {            // replaces ITargetSim::query and query_enu for the listed targets (FIXED-BE, DWNA)
 public:
  virtual ~ITruthOverride() = default;
  virtual bool overrides(TargetId) const = 0;
  virtual TruthState query(TargetId, Time t_us) const = 0;
  virtual TruthStateEnu query_enu(TargetId, Time t_us) const = 0;
  virtual void on_track_look_start(Time look_start_us) = 0;   // DWNA: starts interval j (14.5.1)
};

class IAmplitudeGate {            // ENGINE-LOOP amplitude cut (t_loss)
 public:
  virtual ~IAmplitudeGate() = default;
  virtual bool zero(TargetId, Time dwell_start_us) const = 0;
};

class ITrackInjector {            // TRUTH-POINT / TRUTH-OFFSET with a tracker: one confirmed track, no CUE-LS
 public:
  virtual ~ITrackInjector() = default;
  virtual TrackId inject_confirmed(TargetId, Time t0_us, const Vec<6>& x_enu, const Mat<6, 6>& P, double p_exist) = 0;
};

// What the run assembler hands to a test resource manager in place of member 9 (CH02 2.4.6): the references the
// product ResourceManager receives, minus its configuration (a test double reads its own inputs, CH14 14.6.4).
struct RrmSeamContext {
  core::IEventSink& events;
  control::ITracker& tracker;
  control::ITrackManager& tracks;
  core::IEvalTap& tap;
  core::IRecordSink& bus;
};

// The per-run seams of CH14 MDL-VV-HARNESS-v1: the test fills this object and passes it to the test-only run_one
// overload, and RunContext keeps a const pointer to it. Null pointers and false flags are the release behaviour. The
// replay resource manager of TST-VV-027 enters through make_rrm (empty: the product ResourceManager) with a
// RrmSeamContext, ownership passed to the run.
struct Seams {
  ITruthOverride* truth = nullptr;        // hook 1 of Algorithm 14.7: RunContext member 3 is a TruthOverrideSim
  IAmplitudeGate* amplitude = nullptr;    // hook 2 of Algorithm 14.7: the sensor sets alpha_n = 0 after the draws
  ITrackInjector* injector = nullptr;     // set by the run assembler to track management for TRUTH-POINT runs
  bool gate_bypass = false;               // gate = BYPASS (14.5.7)
  bool imm_mode_dump = false;             // per-mode posterior dump imm_modes.csv (14.5.9)
  std::function<std::unique_ptr<control::IResourceManager>(const RrmSeamContext&)> make_rrm;
};

inline void set_gate_bypass(Seams& s, bool on) noexcept { s.gate_bypass = on; }      // gate = BYPASS (14.5.7)
inline void set_imm_mode_dump(Seams& s, bool on) noexcept { s.imm_mode_dump = on; }  // imm_modes.csv (14.5.9)

// The decorator of hook 1: the target simulation as the sensor, the evaluator and the oracle see it. Targets that
// the override lists get its truth; every other call goes to the scenario's target simulation unchanged. Lifetimes
// and cues stay those of the scenario (the harness changes the truth position only, CH14 14.5.1).
// Base is world::ITargetSim in a run; the template parameter only keeps target_ids() compiling while
// ITargetSim does not declare it yet: the member is instantiated when it is
// called, and once ITargetSim declares it, it overrides it.
template <class Base = world::ITargetSim>
class TruthOverrideSim final : public world::ITargetSim {
 public:
  TruthOverrideSim(const Base& scenario, const ITruthOverride* truth) : base_(scenario), truth_(truth) {}

  std::uint32_t target_count() const override { return base_.target_count(); }
  TruthState query(TargetId id, Time t_us) const override {
    return truth_ != nullptr && truth_->overrides(id) ? truth_->query(id, t_us) : base_.query(id, t_us);
  }
  TruthStateEnu query_enu(TargetId id, Time t_us) const override {
    return truth_ != nullptr && truth_->overrides(id) ? truth_->query_enu(id, t_us) : base_.query_enu(id, t_us);
  }
  world::Lifetime lifetime(TargetId id) const override { return base_.lifetime(id); }
  std::optional<world::CueEvent> cue(TargetId id) const override { return base_.cue(id); }
  std::span<const TargetId> target_ids() const { return base_.target_ids(); }

 private:
  const Base& base_;
  const ITruthOverride* truth_;
};

}  // namespace sim::test
