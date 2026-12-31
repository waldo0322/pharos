// SPDX-License-Identifier: MIT
// src/eval/judge.cpp (sim_eval). Algorithm 11.3 and Algorithm 11.5 for one target (CH11 11.3, 11.5.1).

#include "eval/judge.hpp"

#include "core/errors.hpp"

namespace sim::eval {

namespace rec = core::records;

rec::Sub sub_of(InstantKind k) noexcept {
  switch (k) {
    case InstantKind::GRID: return rec::Sub::GRID;
    case InstantKind::PREPOINT: return rec::Sub::PREPOINT;
    case InstantKind::PREUPDATE: return rec::Sub::PREUPDATE;
    case InstantKind::TERM: return rec::Sub::TERM;
    case InstantKind::END: return rec::Sub::END;
    case InstantKind::UPDATE: return rec::Sub::UPDATE;
  }
  return rec::Sub::NONE;
}

rec::Sub sub_of(core::TerminationReason r) noexcept {
  using R = core::TerminationReason;
  switch (r) {
    case R::EXISTENCE: return rec::Sub::EXISTENCE;
    case R::COUNT_K: return rec::Sub::COUNT_K;
    case R::SCORE: return rec::Sub::SCORE;
    case R::NO_UPDATE: return rec::Sub::NO_UPDATE;
    case R::COVARIANCE: return rec::Sub::COVARIANCE;
    case R::COVERAGE_EXIT: return rec::Sub::COVERAGE_EXIT;
    case R::SHED: return rec::Sub::SHED;
    case R::REJECT: return rec::Sub::REJECT;
    case R::INIT_FAIL: return rec::Sub::INIT_FAIL;
  }
  return rec::Sub::NONE;
}

rec::CovReason cov_reason_of(geo::CoverageReason r) noexcept {   // by token name (CH04 4.4.6)
  switch (r) {
    case geo::CoverageReason::FovAngle: return rec::CovReason::FOV_ANGLE;
    case geo::CoverageReason::RangeWindow: return rec::CovReason::RANGE_WINDOW;
    case geo::CoverageReason::EarthBlock: return rec::CovReason::EARTH_BLOCK;
    case geo::CoverageReason::None: return rec::CovReason::NONE;
  }
  return rec::CovReason::NONE;
}

rec::OutReason out_reason_of(rec::CovReason r) noexcept {
  switch (r) {
    case rec::CovReason::FOV_ANGLE: return rec::OutReason::FOV_ANGLE;
    case rec::CovReason::RANGE_WINDOW: return rec::OutReason::RANGE_WINDOW;
    case rec::CovReason::EARTH_BLOCK: return rec::OutReason::EARTH_BLOCK;
    case rec::CovReason::NONE: return rec::OutReason::NONE;
  }
  return rec::OutReason::NONE;
}

namespace {

// The censoring sub-reason of an END_OF_EXPOSURE whose reason is not a coverage token (11.5.1 censoring table).
rec::Sub censor_sub(rec::OutReason why) noexcept {
  switch (why) {
    case rec::OutReason::TRUTH_END: return rec::Sub::TRUTH_END;
    case rec::OutReason::SCENARIO_END: return rec::Sub::SCENARIO_END;
    default: return rec::Sub::COVERAGE;
  }
}

rec::CovReason cov_of(rec::OutReason why) noexcept {
  switch (why) {
    case rec::OutReason::FOV_ANGLE: return rec::CovReason::FOV_ANGLE;
    case rec::OutReason::RANGE_WINDOW: return rec::CovReason::RANGE_WINDOW;
    case rec::OutReason::EARTH_BLOCK: return rec::CovReason::EARTH_BLOCK;
    default: return rec::CovReason::NONE;
  }
}

}  // namespace

TargetJudge::TargetJudge(world::TargetId id, const JudgeParams& p, IEvalEventSink& out) : id_(id), p_(p), out_(out) {}

bool TargetJudge::f1_kind(InstantKind k) const noexcept {
  if (p_.sample == SampleVariant::POST_UPDATE) return k == InstantKind::UPDATE;
  return k != InstantKind::UPDATE;   // GRID, PREPOINT, PREUPDATE, TERM, END
}

bool TargetJudge::wants_estimate(Time t, InstantKind k, TrackId c) const noexcept {
  if (st_ != JudgeState::OPEN || primary_ == 0) return false;
  if (k == InstantKind::TERM) return c == primary_;          // F1 and the F2a/F2b visibility test
  return f1_kind(k) && t >= t_a();
}

void TargetJudge::emit(rec::EvalKind kind, Time t_us, Time t_evt, TrackId track) const {
  rec::EvalEventRec ev{};
  ev.t_us = t_us;
  ev.t_evt_us = t_evt;
  ev.kind = kind;
  ev.target_id = id_;
  ev.track_id = track;
  ev.swap_to = rec::kNoTarget;
  out_.eval_event(ev);
}

void TargetJudge::enter(Time t) {
  if (st_ != JudgeState::PRE || t >= p_.t_end_us) return;
  t_in_ = t;
  st_ = JudgeState::OPEN;
  emit(rec::EvalKind::EVAL_COV_ENTER, t, t, 0);
}

bool TargetJudge::cue(Time t, bool in_cov) {
  t_cue_ = t;
  if (!in_cov) return false;
  enter(t);
  return true;
}

void TargetJudge::coverage_entry(Time t) { enter(t); }

void TargetJudge::confirm(TrackId c, Time t) {
  if (primary_ != 0 || st_ != JudgeState::OPEN) return;   // CUE-LS: t_in <= t_cue < t_conf (11.1.1)
  primary_ = c;
  t_conf_ = t;
  n_u_ = 0;                      // EQ-11-004: n starts at 0 when c becomes the primary
  emit(rec::EvalKind::EVAL_PRIMARY, t, t, c);
}

void TargetJudge::close(JudgeState s, rec::Cause cause, rec::Sub sub, rec::CovReason cov, Time t_evt, Time t_rec,
                        TrackId track, const LostResult* err, bool with_axes) {
  st_ = s;
  cl_ = Closure{s, cause, sub, cov, t_evt, t_rec};
  if (cause == rec::Cause::F1) t_f1_ = t_evt;
  rec::EvalEventRec ev{};
  ev.t_us = t_rec;
  ev.t_evt_us = t_evt;
  ev.kind = s == JudgeState::FAILED ? rec::EvalKind::EVAL_FAIL : rec::EvalKind::EVAL_CENSOR;
  ev.target_id = id_;
  ev.track_id = track;
  ev.cause = cause;
  ev.sub = sub;
  ev.sub_cov = cov;
  ev.swap_to = rec::kNoTarget;
  if (err != nullptr) {
    ev.has_err = true;
    ev.axes = with_axes ? err->axes : std::uint8_t{0};
    ev.dr_m = err->err.dr_m;
    ev.db_rad = err->err.db_rad;
    ev.de_rad = err->err.de_rad;
    ev.thb_rad = err->err.thb_rad;
    ev.the_rad = err->err.the_rad;
    ev.dn = err->dn;
  }
  out_.eval_event(ev);
}

void TargetJudge::exclude(Time t, rec::Sub reason) {
  st_ = JudgeState::EXCLUDED;   // also over an earlier closure, whose records stay (11.5.1)
  hold_.reset();
  cl_ = Closure{JudgeState::EXCLUDED, rec::Cause::NONE, reason, rec::CovReason::NONE, t, t};
  rec::EvalEventRec ev{};
  ev.t_us = t;
  ev.t_evt_us = t;
  ev.kind = rec::EvalKind::EVAL_EXCLUDE;
  ev.target_id = id_;
  ev.sub = reason;
  ev.swap_to = rec::kNoTarget;
  out_.eval_event(ev);
}

void TargetJudge::instant(const Instant& in) {
  if (st_ != JudgeState::OPEN) return;   // PRE, HELD (GRACE) or closed
  if (in.t < t_in_) return;        // Enforce t >= t_in. The state check above ends judgment at t_evt.
  if (in.kind == InstantKind::TERM && primary_ != 0 && in.track != primary_) return;   // no target event
  if (!in.in_cov) {                // CLOSE_OR_DEFER
    if (primary_ != 0)
      close(JudgeState::CENSORED, rec::Cause::NONE, rec::Sub::COVERAGE, in.cov_reason, in.t, in.t_rec, primary_,
            nullptr, false);
    return;                        // else decided at END_OF_EXPOSURE
  }
  if (primary_ != 0 && f1_kind(in.kind) && in.t >= t_a() && in.f1 != nullptr && in.f1->lost) {
    const rec::Sub sub = t_mis_ >= 0 ? rec::Sub::MISASSOC : sub_of(in.kind);
    close(JudgeState::FAILED, rec::Cause::F1, sub, rec::CovReason::NONE, in.t, in.t_rec, primary_, in.f1, true);
    return;
  }
  if (in.kind == InstantKind::TERM) classify_termination(in);
}

void TargetJudge::classify_termination(const Instant& in) {
  using R = core::TerminationReason;
  const TrackId c = in.track;
  if (primary_ != 0 && c == primary_) {
    if (in.reason == R::SHED || in.reason == R::REJECT) {
      close(JudgeState::FAILED, rec::Cause::F3, sub_of(in.reason), rec::CovReason::NONE, in.t, in.t_rec, c, nullptr,
            false);
    } else if (in.reason == R::COVERAGE_EXIT) {
      if (p_.covexit_rule == CovexitRule::CENSOR) {
        close(JudgeState::CENSORED, rec::Cause::NONE, rec::Sub::COVEXIT_PRED, rec::CovReason::NONE, in.t, in.t_rec, c,
              nullptr, false);
      } else {                     // GRACE: hold the termination, decided later (11.5.1)
        hold_ = Hold{in.t, in.f1 != nullptr, in.f1 != nullptr ? *in.f1 : LostResult{}};
        st_ = JudgeState::HELD;
      }
    } else {                       // EXISTENCE, COUNT_K, SCORE, NO_UPDATE, COVARIANCE (EQ-11-014)
      const bool v = in.f1 != nullptr && in.f1->visible;
      close(JudgeState::FAILED, v ? rec::Cause::F2A : rec::Cause::F2B, sub_of(in.reason), rec::CovReason::NONE, in.t,
            in.t_rec, c, in.f1, false);
    }
  } else if (primary_ == 0) {      // INIT track of this target, or a track refused at confirmation
    if (in.reason == R::REJECT) {
      close(JudgeState::FAILED, rec::Cause::F3, rec::Sub::REJECT, rec::CovReason::NONE, in.t, in.t_rec, c, nullptr,
            false);
    } else if (in.reason == R::INIT_FAIL && !pending_f0_) {
      pending_f0_ = std::make_pair(in.t, c);   // provisional F0, finalised at END_OF_EXPOSURE
    }
  }
}

void TargetJudge::decide_hold(Time tau) {
  const Hold h = *hold_;
  hold_.reset();
  if (t_out_ >= 0 && t_out_ - h.t_term <= p_.h_c_us) {
    close(JudgeState::CENSORED, rec::Cause::NONE, rec::Sub::COVEXIT_PRED, rec::CovReason::NONE, h.t_term, tau,
          primary_, nullptr, false);
  } else {
    const bool v = h.has_err && h.err.visible;
    close(JudgeState::FAILED, v ? rec::Cause::F2A : rec::Cause::F2B, rec::Sub::COVERAGE_EXIT, rec::CovReason::NONE,
          h.t_term, tau, primary_, h.has_err ? &h.err : nullptr, false);
  }
}

void TargetJudge::hold_tick(Time tau) {
  if (st_ == JudgeState::HELD && tau - hold_->t_term >= p_.h_c_us) decide_hold(tau);   // tau >= t_term + h_C
}

rec::Sub TargetJudge::exposure_end(Time t, rec::OutReason why) {
  if (t_out_ >= 0) return rec::Sub::NONE;   // once per target
  t_out_ = t;
  out_reason_ = why;
  if (t_in_ < 0) {
    exclude(t, rec::Sub::NO_COVERAGE);
    return rec::Sub::NO_COVERAGE;
  }
  if (!(t_cue_ >= 0 && t_cue_ < t_out_)) {   // CUE-LS: no cue before t_out^G
    exclude(t, rec::Sub::NO_CUE);
    return rec::Sub::NO_CUE;
  }
  if (t_out_ - t_ref() < p_.t_cm_us) {
    exclude(t, rec::Sub::SHORT);
    return rec::Sub::SHORT;
  }
  if (st_ == JudgeState::HELD) {
    decide_hold(t);
    return rec::Sub::NONE;
  }
  if (st_ != JudgeState::OPEN && st_ != JudgeState::PRE) return rec::Sub::NONE;   // already closed
  if (primary_ != 0) {
    close(JudgeState::CENSORED, rec::Cause::NONE, censor_sub(why), cov_of(why), t, t, primary_, nullptr, false);
  } else if (pending_f0_) {
    close(JudgeState::FAILED, rec::Cause::F0, rec::Sub::INIT_FAIL, rec::CovReason::NONE, pending_f0_->first, t,
          pending_f0_->second, nullptr, false);
  } else {
    const Time t_ref_cm = core::time_add_or_abort(t_ref(), p_.t_cm_us, t);
    close(JudgeState::FAILED, rec::Cause::F0, rec::Sub::NOT_CONFIRMED, rec::CovReason::NONE,
          t_ref_cm > t_in_ ? t_ref_cm : t_in_, t, 0, nullptr, false);
  }
  return rec::Sub::NONE;
}

void TargetJudge::update_source(Time t_u, Time t_proc, bool external, std::int64_t m_sw) {
  // EQ-11-004: n counts the updates while the target is OPEN; EVAL_MISASSOC is recorded only while OPEN.
  if (st_ != JudgeState::OPEN || primary_ == 0) return;
  n_u_ = external ? n_u_ + 1 : 0;
  if (t_mis_ < 0 && n_u_ >= m_sw) {
    t_mis_ = t_u;
    emit(rec::EvalKind::EVAL_MISASSOC, t_proc, t_u, primary_);
  }
}

Time TargetJudge::covexit_residual() const noexcept {
  if (cl_.state != JudgeState::CENSORED || cl_.sub != rec::Sub::COVEXIT_PRED || t_out_ < 0) return -1;
  return t_out_ - cl_.t_evt_us;
}

}  // namespace sim::eval
