// SPDX-License-Identifier: MIT
// src/plugins/mwmr/mwmr.hpp (sim_plugins: sim_plugin_mwmr). ALG-MWMR-v1, the manoeuvre-state revisit and priority
// dispatch rules of the MathWorks managed-radar example (CH09 9.9): one plugin for L1 and L2 (SELECT). L1 classifies
// a track as manoeuvring from the posterior CT (or non-CV) mode probability and requests the next look after 0.25 s
// or 1.25 s (EQ-09-056); L2 chooses the eligible job of the highest priority, with search jobs aged by their waiting
// time (EQ-09-057, EQ-09-058). select_next changes no state.
// The item is experimental: its only variant DOC and every alg.mwmr.* key have the registry class EXPERIMENTAL, a run
// that lists it carries the exploratory reason EXPERIMENTAL_VARIANT (CH10 10.1.6), and no standard preset, scenario
// or campaign uses it (CH09 9.9).
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include <pharos/plugin_api.hpp>

namespace sim::plugins::mwmr {

class MwmrPlugin final : public plugin::IPlugin, public plugin::IRevisitPolicy, public plugin::IDispatchPolicy {
 public:
  // The lowest version with every hook and action used (request_look, report_decision, select_next, the L1 hooks;
  // CH08 8.6.5).
  static constexpr plugin::ApiVersion kApiRequired{1, 0};
  static plugin::MayChangeMask requires_may_change_of(const plugin::ParamSet&) { return 0; }   // CH09 9.1.3

  MwmrPlugin();
  const plugin::PluginMeta& meta() const override { return meta_; }
  void init(plugin::InitContext& ctx, const plugin::ParamSet& params) override;
  plugin::IRevisitPolicy* l1() override { return this; }
  plugin::IDispatchPolicy* l2() override { return this; }

  // L1
  void on_track_confirmed(plugin::L1Context& ctx, const TrackView& v) override;
  void on_look_complete(plugin::L1Context& ctx, const LookOutcome& o, const plugin::JobView& job) override;
  void on_track_deleted(plugin::L1Context& ctx, TrackId id, EndReason reason) override;
  // L2
  std::optional<JobId> select_next(plugin::L2SelectContext& ctx, std::span<const plugin::JobView> eligible,
                                   Time now) override;

  enum class TrackType : std::uint8_t { NON_MANEUVERING = 0, MANEUVERING = 1 };
  // EQ-09-056: the type of a track for the posterior mode probabilities of its view.
  [[nodiscard]] TrackType classify(const TrackView& v) const;
  // EQ-09-056: T_man or T_non.
  [[nodiscard]] Time interval_of(TrackType t) const;
  // EQ-09-057, EQ-09-058: p(J) at time now.
  [[nodiscard]] double priority(const plugin::JobView& j, Time now) const;

 private:
  struct TrackState {
    JobId job = 0;                                     // job of the last successful request
    TrackType job_type = TrackType::NON_MANEUVERING;   // its type (job_type of 9.9.2)
    TrackType last_type = TrackType::NON_MANEUVERING;  // type of the last decision (last_type of 9.9.2)
  };
  void decide_and_request(plugin::L1Context& ctx, const TrackView& v, Time s_ref, bool confirmation);
  [[nodiscard]] TrackType type_of_track_job(const plugin::JobView& j) const;

  Time t_man_us_ = 0;          // alg.mwmr.revisit_man_us
  Time t_non_us_ = 0;          // alg.mwmr.revisit_non_us
  double prob_th_ = 0.0;       // alg.mwmr.maneuver_prob_th
  bool non_cv_ = false;        // alg.mwmr.maneuver_mode = NON-CV
  double p_search_ = 0.0;      // alg.mwmr.prio_search
  double p_confirm_ = 0.0;     // alg.mwmr.prio_confirm
  double p_man_ = 0.0;         // alg.mwmr.prio_track_man
  double p_non_ = 0.0;         // alg.mwmr.prio_track_non
  double p_step_ = 0.0;        // alg.mwmr.prio_search_step
  Time age_step_us_ = 1;       // alg.mwmr.age_step_us
  bool track_first_ = true;    // alg.mwmr.search_select = TRACK-FIRST
  std::map<TrackId, TrackState> tracks_;   // ordered map: deterministic iteration (REQ-ALG-002)
  std::string variant_;
  std::array<plugin::DecisionKindDecl, 1> decisions_;
  plugin::PluginMeta meta_;
};

std::unique_ptr<MwmrPlugin> make();

}  // namespace sim::plugins::mwmr
