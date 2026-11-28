// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/judge.hpp (sim_eval). The judgement layer of one target: Algorithm 11.3 (evaluation instant processing)
// and the target state machine of Algorithm 11.5 with the rules of CH11 11.1.1 (PRE before t_in), EQ-11-002 (target
// set, T_cm; CUE-LS is the only initiation), EQ-11-004 (MISASSOC) and 11.5.1 (causes, GRACE hold). It is fed abstract
// observations: the caller does the geometry (coverage, lost.hpp) and passes the results, so that the TV-EVL-004
// harness can drive it directly.

#include <cstdint>
#include <optional>
#include <utility>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "core/records/codes.hpp"
#include "core/records/eval_records.hpp"
#include "core/services.hpp"
#include "eval/eval_config.hpp"
#include "eval/lost.hpp"
#include "world/ids.hpp"

namespace sim::eval {

enum class InstantKind : std::uint8_t { GRID, PREPOINT, PREUPDATE, TERM, END, UPDATE };   // Algorithm 11.3
enum class JudgeState : std::uint8_t { PRE, OPEN, HELD, FAILED, CENSORED, EXCLUDED };    // Algorithm 11.5

[[nodiscard]] core::records::Sub sub_of(InstantKind k) noexcept;
[[nodiscard]] core::records::Sub sub_of(core::TerminationReason r) noexcept;
[[nodiscard]] core::records::CovReason cov_reason_of(geo::CoverageReason r) noexcept;
[[nodiscard]] core::records::OutReason out_reason_of(core::records::CovReason r) noexcept;

// Receives the evaluator records of CH11 11.12 (EvalEvent) in the order they are made.
class IEvalEventSink {
 public:
  virtual ~IEvalEventSink() = default;
  virtual void eval_event(const core::records::EvalEventRec& ev) = 0;
};

struct JudgeParams {
  SampleVariant sample = SampleVariant::GRID_PREDWELL_EVENT;
  CovexitRule covexit_rule = CovexitRule::CENSOR;
  Time h_c_us = 0;            // evaluation.fail.covexit_grace_us
  Time t_cm_us = 0;           // EQ-11-002
  Time t_end_us = 0;          // T_end
};

// One evaluation instant of Algorithm 11.3.
struct Instant {
  Time t;                                      // judged instant
  Time t_rec;                                  // processing time (record t_us)
  InstantKind kind;
  TrackId track = 0;                           // TERM: the terminating track c with pi(c) = this target
  core::TerminationReason reason{};            // TERM
  bool in_cov = true;                          // coverage(p_i(t), tau_e(w_i), 0), EQ-04-038
  core::records::CovReason cov_reason = core::records::CovReason::NONE;
  const LostResult* f1 = nullptr;              // estimate at t (EQ-11-008) against the truth at t; nullptr: none
};

// The closing decision of a target (EvalTargetRecord state, cause, sub, sub_cov, t_evt).
struct Closure {
  JudgeState state = JudgeState::PRE;
  core::records::Cause cause = core::records::Cause::NONE;
  core::records::Sub sub = core::records::Sub::NONE;
  core::records::CovReason sub_cov = core::records::CovReason::NONE;
  Time t_evt_us = -1;
  Time t_rec_us = -1;
};

class TargetJudge {
 public:
  TargetJudge(world::TargetId id, const JudgeParams& p, IEvalEventSink& out);

  // --- inputs (Algorithm 11.5) ---
  // on CUE: returns false when the truth is outside the evaluation coverage (the caller records W-CUEOUTCOV).
  bool cue(Time t, bool in_cov);
  void coverage_entry(Time t);                       // coverage layer entry at a grid instant
  void confirm(TrackId c, Time t);                   // on CONFIRM of a track bound to this target (EQ-11-003)
  void instant(const Instant& in);                   // Algorithm 11.3
  // END_OF_EXPOSURE with t_out^G = t: grid exit (why = the coverage token), TRUTH_END or SCENARIO_END.
  // Returns the exclusion reason if the target was excluded (Sub::NO_COVERAGE, NO_CUE, SHORT), else Sub::NONE.
  core::records::Sub exposure_end(Time t, core::records::OutReason why);
  void hold_tick(Time tau);                          // DECIDE_HOLD at a grid instant tau >= t_term + h_C (GRACE)
  // EQ-11-004 for one update u of the primary track: external = some detection of u is not from this target.
  // m_sw: evaluation.misassoc_count. Only updates while the target is OPEN count.
  void update_source(Time t_u, Time t_proc, bool external, std::int64_t m_sw);

  // --- queries ---
  [[nodiscard]] JudgeState state() const noexcept { return st_; }
  [[nodiscard]] bool is_open() const noexcept { return st_ == JudgeState::OPEN; }
  [[nodiscard]] bool exposure_ended() const noexcept { return t_out_ >= 0; }
  // F1 (and the TERM classification for the primary) would use an estimate at this instant.
  [[nodiscard]] bool wants_estimate(Time t, InstantKind k, TrackId c) const noexcept;
  [[nodiscard]] world::TargetId id() const noexcept { return id_; }
  [[nodiscard]] TrackId primary() const noexcept { return primary_; }
  [[nodiscard]] Time t_conf() const noexcept { return t_conf_; }
  [[nodiscard]] Time t_a() const noexcept { return primary_ != 0 && t_in_ >= 0 ? (t_conf_ > t_in_ ? t_conf_ : t_in_) : -1; }
  [[nodiscard]] Time t_in() const noexcept { return t_in_; }
  [[nodiscard]] Time t_cue() const noexcept { return t_cue_; }
  [[nodiscard]] Time t_out() const noexcept { return t_out_; }
  [[nodiscard]] core::records::OutReason out_reason() const noexcept { return out_reason_; }
  [[nodiscard]] Time t_ref() const noexcept { return t_cue_; }   // EQ-11-002: t_ref = t_cue
  [[nodiscard]] Time t_mis() const noexcept { return t_mis_; }
  [[nodiscard]] Time t_f1() const noexcept { return t_f1_; }
  [[nodiscard]] const Closure& closure() const noexcept { return cl_; }
  // t_out^G - t_evt of a target closed as COVEXIT_PRED (11.5.1); -1 otherwise.
  [[nodiscard]] Time covexit_residual() const noexcept;

 private:
  struct Hold {
    Time t_term;
    bool has_err;
    LostResult err;
  };

  void enter(Time t);
  void close(JudgeState s, core::records::Cause cause, core::records::Sub sub, core::records::CovReason cov, Time t_evt,
             Time t_rec, TrackId track, const LostResult* err, bool with_axes);
  void exclude(Time t, core::records::Sub reason);
  void classify_termination(const Instant& in);
  void decide_hold(Time tau);
  void emit(core::records::EvalKind kind, Time t_us, Time t_evt, TrackId track) const;
  [[nodiscard]] bool f1_kind(InstantKind k) const noexcept;

  world::TargetId id_;
  JudgeParams p_;
  IEvalEventSink& out_;
  JudgeState st_ = JudgeState::PRE;
  Time t_in_ = -1, t_cue_ = -1, t_out_ = -1;
  core::records::OutReason out_reason_ = core::records::OutReason::NONE;
  TrackId primary_ = 0;
  Time t_conf_ = -1;
  std::optional<std::pair<Time, TrackId>> pending_f0_;
  std::optional<Hold> hold_;
  std::int64_t n_u_ = 0;
  Time t_mis_ = -1;
  Time t_f1_ = -1;
  Closure cl_;
};

}  // namespace sim::eval
