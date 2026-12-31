// SPDX-License-Identifier: MIT
// Test interfaces exercised by test_harness_api.cpp. Neither Seams nor RrmSeamContext is passed into a run.
// PHAROS_TEST_HOOKS exposes TrackerHooks::gate_bypass in core/test_hooks.hpp and SensorTestHooks
// with an IAmplitudeCut in world/radar/radar_sensor.hpp. Tests supply these hooks directly.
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

// References accepted by the test factory in Seams.
struct RrmSeamContext {
  core::IEventSink& events;
  control::ITracker& tracker;
  control::ITrackManager& tracks;
  core::IEvalTap& tap;
  core::IRecordSink& bus;
};

// Standalone test settings. The run assembler does not read this object.
struct Seams {
  ITruthOverride* truth = nullptr;
  IAmplitudeGate* amplitude = nullptr;
  ITrackInjector* injector = nullptr;
  bool gate_bypass = false;
  bool imm_mode_dump = false;
  std::function<std::unique_ptr<control::IResourceManager>(const RrmSeamContext&)> make_rrm;
};

inline void set_gate_bypass(Seams& s, bool on) noexcept { s.gate_bypass = on; }
inline void set_imm_mode_dump(Seams& s, bool on) noexcept { s.imm_mode_dump = on; }

// TruthOverrideSim decorates a target simulation in the harness test. Targets that
// the override lists get its truth; every other call goes to the scenario's target simulation unchanged. Lifetimes
// and cues stay those of the scenario.
// Target IDs also come from the underlying simulation.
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
