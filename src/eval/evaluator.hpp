// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/evaluator.hpp (sim_eval). The evaluator of CH11 (11.0.3 call routing, 11.1 - 11.9, 11.12 outputs) behind
// eval::IEvaluator. Built by the run assembler as CH02 2.4.6 member 6 from the resolved configuration, the target
// simulation, the tracker's prediction service and the record bus; it draws no random numbers and returns nothing to
// the world, the control software or the plug-ins (REQ-EVL-002).

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include <pharos/types.hpp>

#include "core/num/munkres.hpp"
#include "core/services.hpp"
#include "eval/accuracy.hpp"
#include "eval/assignment.hpp"
#include "eval/eval_config.hpp"
#include "eval/eval_rows.hpp"
#include "eval/evaluator_api.hpp"
#include "eval/judge.hpp"
#include "eval/lost.hpp"
#include "eval/rt_metrics.hpp"
#include "eval/summary.hpp"
#include "world/radar/pattern.hpp"
#include "world/target/target_api.hpp"

namespace sim::eval {

class Evaluator final : public IEvaluator, private IEvalEventSink {
 public:
  Evaluator(const EvaluatorConfig& cfg, const world::ITargetSim& targets, const core::IPredictService& predict,
            core::IRecordSink& bus);
  ~Evaluator() override;
  Evaluator(const Evaluator&) = delete;
  Evaluator& operator=(const Evaluator&) = delete;

  // IEvalReadView
  [[nodiscard]] std::optional<world::TargetId> bound_target(TrackId c) const override;
  [[nodiscard]] TrackEval track_eval(TrackId c) const override;
  [[nodiscard]] TargetEval target_eval(world::TargetId i) const override;

  // IEvaluator
  void on_truth_spawn(world::TargetId i, Time t) override;
  void on_cue(const world::CueEvent& ev) override;
  void on_sidecar(const world::TruthSidecar& s) override;
  void on_eval_tick(Time t) override;
  void check_before_pointing(TrackId c, Time t0, const PredictResult& x, const DwellAim& aim) override;
  void on_track_record(const TrackRecordView& r) override;
  void check_at_termination(TrackId c, Time t, TerminationReason why) override;
  void on_job_record(const JobRecordView& j) override;
  void on_policy_action(TrackId c, Time t, PolicyAction a) override;
  void on_stop(core::StopKind kind, Time start_us, Time end_us) override;
  void on_reserved_block(std::uint64_t block, Time start_us, Time end_us) override;
  void on_clamp(JobId job, Time release_req_us, Time release_us) override;
  void on_decision(std::uint16_t plugin_index, std::uint16_t decision_kind, Time t) override;
  void on_truth_end(world::TargetId i, Time t, world::TruthEndReason why) override;
  void on_scenario_end(Time t_end) override;
  void fill_look_row(JobId job, TrackId track, Time now) override;
  RunEvalSummary finish() override;
  void emit_quant() override;

  // Results of the last finish(), for the run assembler, the GUI and tests.
  [[nodiscard]] const std::vector<TargetResult>& target_results() const noexcept { return results_; }
  [[nodiscard]] const SummaryOut& summary() const noexcept { return summary_; }
  [[nodiscard]] const RtValues& rt_values() const noexcept { return rt_; }

 private:
  struct TargetRt;
  struct TrackRt;
  struct PendingPrepoint;

  void eval_event(const core::records::EvalEventRec& ev) override;

  // Call entry: pending update groups and pre-pointing judgements due before this call (CH11 11.3, 11.0.3).
  void begin_call(Time now);
  void enter(Time now, bool apply_same_us);
  void apply_prepoints(Time limit, bool inclusive);
  void apply_prepoint(const PendingPrepoint& p);
  void flush_updates();
  void flush_update(TrackRt& tr);

  [[nodiscard]] TargetRt* target(world::TargetId i);
  [[nodiscard]] const TargetRt* target(world::TargetId i) const;
  [[nodiscard]] TrackRt* track(TrackId c);
  [[nodiscard]] const TrackRt* track(TrackId c) const;
  [[nodiscard]] std::optional<world::TruthStateEnu> truth(const TargetRt& g, Time t) const;
  // The estimates of a live track (CH11 assumes them for every live track at t >= t_post); a missing one ends the run
  // with E-RES INTERNAL. predicted() returns nullptr for a track that is not live and caches within one call.
  [[nodiscard]] const PredictResult* predicted(TrackId c, Time t);
  [[nodiscard]] PredictResult predict_live(TrackId c, Time t) const;
  [[nodiscard]] Vec<3> accel_live(TrackId c, Time t) const;
  [[nodiscard]] geo::Coverage coverage(const Vec<3>& p) const;
  [[nodiscard]] LostResult judge_lost(TrackRt& tr, Time t, const Vec<3>& truth_p, const Vec<3>& est_p);
  [[nodiscard]] bool visible(TrackRt& tr, Time t, const Vec<3>& truth_p, const Vec<3>& est_p);
  // CH11 11.10.10 metric 88: at t_s a target other than `bound` is inside the coverage (EQ-11-001) and inside the
  // range gate and the one-way beam of the look whose first dwell is commanded to aim.
  [[nodiscard]] bool close_target(world::TargetId bound, Time t_s, const DwellAim& aim) const;
  [[nodiscard]] std::array<bool, kMaxManeuverThresholds> maneuver(TargetRt& g, Time t, double a_dag_norm);
  [[nodiscard]] double a_dag_norm(const world::TruthStateEnu& s) const;
  void observe_visibility(TargetRt& g, Time t, bool v);
  void close_exposure(TargetRt& g, Time t, core::records::OutReason why);
  void build_results();

  EvaluatorConfig cfg_;
  const world::ITargetSim& targets_;
  const core::IPredictService& predict_;
  EvalOutput out_;
  JudgeParams judge_params_;
  LostParams lost_params_;
  std::int64_t misassoc_count_;                               // M_sw, evaluation.misassoc_count
  BeamwidthLaw law_;
  world::radar::AntennaPattern pattern_;
  num::MunkresWorkspace munkres_ws_;

  std::vector<std::unique_ptr<TargetRt>> tg_;                 // TargetId ascending
  std::vector<std::unique_ptr<TrackRt>> tr_;                  // index TrackId - 1
  std::vector<TrackId> confirmed_live_;                       // A(t), TrackId ascending
  std::unordered_map<std::uint32_t, world::TargetId> cue_target_;   // cue_id -> TargetId
  std::vector<world::TargetId> provenance_;                   // index DetectionId - 1; kept all run (11.0.3)
  std::vector<JobRecordView> jobs_;                           // record order
  std::unordered_map<JobId, std::size_t> job_index_;
  std::vector<StopSpan> stops_;
  std::vector<BlockSpan> blocks_;
  std::vector<ClampRec> clamps_;
  std::vector<PendingPrepoint> prepoints_;
  struct NorowPending { world::TargetId target; std::size_t sample; };
  std::optional<NorowPending> norow_;
  std::int64_t n_tracks_ = 0, n_decisions_ = 0;
  std::int64_t n_close_looks_ = 0;                            // metric 88 numerator: executed close-target TRACK looks
  std::int64_t n_grid_ticks_ = 0;
  double gospa_sum_[4] = {0.0, 0.0, 0.0, 0.0};
  Time now_ = -1;                                             // processing time of the current call
  std::uint64_t call_ = 0;                                    // call counter: the prediction cache lives one call

  std::vector<TargetResult> results_;
  RtValues rt_;
  SummaryOut summary_;
};

}  // namespace sim::eval
