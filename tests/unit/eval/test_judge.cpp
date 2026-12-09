// SPDX-License-Identifier: MIT
// tests/unit/eval/test_judge.cpp: TV-EVL-004 (21 cause cases and the MISASSOC cases C12a - C12e), CH11 11.13.1. The
// harness puts the abstract observations of the table straight into the judgement layer (geometry bypassed), as the
// reference implementation ch11_fail_ref.py does.

#include <optional>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "eval/judge.hpp"

using namespace sim;
using namespace sim::eval;
namespace rec = sim::core::records;

namespace {

constexpr Time kGrid = 50000;
constexpr Time kTend = 180'000'000;
constexpr Time kCue = 1'000'000;

class EventLog final : public IEvalEventSink {
 public:
  std::vector<rec::EvalEventRec> ev;
  void eval_event(const rec::EvalEventRec& e) override { ev.push_back(e); }
  [[nodiscard]] const rec::EvalEventRec* last_closing() const {
    for (auto it = ev.rbegin(); it != ev.rend(); ++it)
      if (it->kind == rec::EvalKind::EVAL_FAIL || it->kind == rec::EvalKind::EVAL_CENSOR ||
          it->kind == rec::EvalKind::EVAL_EXCLUDE)
        return &*it;
    return nullptr;
  }
};

struct Err {
  double dr, qb, qe;
};

LostResult as_lost(const Err& e) {   // q_b = |db| / thB, q_e = |de| / thE: beamwidths 1, errors q
  AngleErrors a{};
  a.dr_m = e.dr;
  a.db_rad = e.qb;
  a.de_rad = e.qe;
  a.thb_rad = 1.0;
  a.the_rad = 1.0;
  return classify(a, LostParams{});
}

// The observation kinds of TV-EVL-004 (ch11_fail_ref.py).
struct Obs {
  enum Kind { CUE, COV_IN, CONFIRM, UPDATE, CHECK, TERM, EXIT, END } kind;
  Time t;
  TrackId track = 0;
  InstantKind ik = InstantKind::GRID;          // CHECK
  std::optional<Err> err;                      // CHECK, TERM
  Time t_proc = -1;                            // CHECK
  core::TerminationReason reason{};            // TERM
  rec::CovReason out = rec::CovReason::NONE;   // TERM (truth outside) and EXIT
  bool external = false;                       // UPDATE
};

Obs cue(Time t) { return Obs{Obs::CUE, t}; }
Obs cov_in(Time t) { return Obs{Obs::COV_IN, t}; }
Obs confirm(Time t, TrackId c) { return Obs{Obs::CONFIRM, t, c}; }
Obs update(Time t, bool external) {
  Obs o{Obs::UPDATE, t};
  o.external = external;
  return o;
}
Obs check(Time t, InstantKind k, Err e, Time t_proc = -1) {
  Obs o{Obs::CHECK, t};
  o.ik = k;
  o.err = e;
  o.t_proc = t_proc < 0 ? t : t_proc;
  return o;
}
Obs term(Time t, TrackId c, core::TerminationReason r, std::optional<Err> e = std::nullopt,
         rec::CovReason out = rec::CovReason::NONE) {
  Obs o{Obs::TERM, t, c};
  o.reason = r;
  o.err = e;
  o.out = out;
  return o;
}
Obs exit_(Time t, rec::CovReason tok) {
  Obs o{Obs::EXIT, t};
  o.out = tok;
  return o;
}
Obs end_(Time t) { return Obs{Obs::END, t}; }

struct Variant {
  CovexitRule rule = CovexitRule::CENSOR;
  Time h_c = 0;
  std::int64_t m_sw = 3;
};

struct Result {
  EventLog log;
  JudgeState state;
  Closure cl;
  Time t_mis, residual;
};

// The driver of ch11_fail_ref.py run_case.
Result run(const std::vector<Obs>& obs, const Variant& v = {}) {
  Result res{};
  const JudgeParams p{SampleVariant::GRID_PREDWELL_EVENT, v.rule, v.h_c, 201'000, kTend};
  TargetJudge j(7, p, res.log);
  std::optional<Err> end_check;
  const auto grid_tick = [&](Time t, bool entry, const std::optional<Err>& chk, rec::CovReason tok) {
    if (t == kTend) return;
    if (entry) j.coverage_entry(t);
    if (j.is_open()) {
      std::optional<LostResult> f1;
      if (chk) f1 = as_lost(*chk);
      j.instant(Instant{t, t, InstantKind::GRID, 0, {}, tok == rec::CovReason::NONE, tok, f1 ? &*f1 : nullptr});
    }
    if (tok != rec::CovReason::NONE && j.t_in() >= 0 && t > j.t_in()) j.exposure_end(t, out_reason_of(tok));
    j.hold_tick(t);
  };
  std::optional<Time> held_term;
  for (std::size_t i = 0; i < obs.size();) {
    const Obs& o = obs[i];
    if (j.state() == JudgeState::HELD) {   // the grid instants between observations that decide a hold
      const Time tau = (*held_term + v.h_c + kGrid - 1) / kGrid * kGrid;
      if (tau < o.t && tau < kTend) grid_tick(tau, false, std::nullopt, rec::CovReason::NONE);
    }
    if (o.kind == Obs::COV_IN || o.kind == Obs::EXIT || (o.kind == Obs::CHECK && o.ik == InstantKind::GRID)) {
      bool entry = false;
      std::optional<Err> chk;
      rec::CovReason tok = rec::CovReason::NONE;
      const Time t = o.t;
      while (i < obs.size() && obs[i].t == t &&
             (obs[i].kind == Obs::COV_IN || obs[i].kind == Obs::EXIT ||
              (obs[i].kind == Obs::CHECK && obs[i].ik == InstantKind::GRID))) {
        if (obs[i].kind == Obs::COV_IN) entry = true;
        else if (obs[i].kind == Obs::EXIT) tok = obs[i].out;
        else chk = obs[i].err;
        ++i;
      }
      grid_tick(t, entry, chk, tok);
      continue;
    }
    switch (o.kind) {
      case Obs::CUE: j.cue(o.t, true); break;
      case Obs::CONFIRM: j.confirm(o.track, o.t); break;
      case Obs::UPDATE: j.update_source(o.t, o.t, o.external, v.m_sw); break;
      case Obs::CHECK:
        if (o.ik == InstantKind::END) {
          end_check = o.err;
        } else {
          const LostResult f1 = as_lost(*o.err);
          j.instant(Instant{o.t, o.t_proc, o.ik, 0, {}, true, rec::CovReason::NONE, &f1});
        }
        break;
      case Obs::TERM: {
        std::optional<LostResult> f1;
        if (o.err) f1 = as_lost(*o.err);
        const bool in = o.out == rec::CovReason::NONE;
        j.instant(Instant{o.t, o.t, InstantKind::TERM, o.track, o.reason, in, o.out, f1 ? &*f1 : nullptr});
        if (j.state() == JudgeState::HELD) held_term = o.t;
        break;
      }
      case Obs::END:
        if (!j.exposure_ended()) {
          if (j.is_open() && j.primary() != 0) {
            std::optional<LostResult> f1;
            if (end_check) f1 = as_lost(*end_check);
            j.instant(Instant{o.t, o.t, InstantKind::END, 0, {}, true, rec::CovReason::NONE, f1 ? &*f1 : nullptr});
          }
          j.exposure_end(o.t, rec::OutReason::SCENARIO_END);
        }
        break;
      default: break;
    }
    ++i;
  }
  res.state = j.state();
  res.cl = j.closure();
  res.t_mis = j.t_mis();
  res.residual = j.covexit_residual();
  return res;
}

void expect(const Result& r, JudgeState st, rec::Cause cause, Time t_evt, Time t_rec, rec::Sub sub,
            rec::CovReason cov = rec::CovReason::NONE) {
  CHECK(r.state == st);
  CHECK(r.cl.cause == cause);
  CHECK(r.cl.t_evt_us == t_evt);
  CHECK(r.cl.sub == sub);
  CHECK(r.cl.sub_cov == cov);
  const rec::EvalEventRec* e = r.log.last_closing();
  REQUIRE(e != nullptr);
  CHECK(e->t_us == t_rec);
  CHECK(e->t_evt_us == t_evt);
  CHECK(e->cause == cause);
  CHECK(e->sub == sub);
}

using TR = core::TerminationReason;
constexpr auto RW = rec::CovReason::RANGE_WINDOW;

}  // namespace

TEST_CASE("TV-EVL-004 cause classification C01 - C15, C17, C20", "[TV][EVL][judge][TST-EVL-010]") {
  using JS = JudgeState;
  using C = rec::Cause;
  using S = rec::Sub;
  SECTION("C01 coverage censor at a grid exit") {
    expect(run({cue(kCue), confirm(1'302'000, 1), check(50'000'000, InstantKind::GRID, {120, 0.20, 0.10}),
                exit_(90'000'000, RW)}),
           JS::CENSORED, C::NONE, 90'000'000, 90'000'000, S::COVERAGE, RW);
  }
  SECTION("C02 F0 INIT_FAIL finalised at t_out") {
    expect(run({cue(kCue), term(1'903'000, 1, TR::INIT_FAIL), exit_(50'000'000, RW)}), JS::FAILED, C::F0, 1'903'000,
           50'000'000, S::INIT_FAIL);
  }
  SECTION("C02b provisional F0 cancelled by SHORT") {
    expect(run({cue(kCue), term(1'103'000, 1, TR::INIT_FAIL), exit_(1'150'000, RW)}), JS::EXCLUDED, C::NONE,
           1'150'000, 1'150'000, S::SHORT);
  }
  SECTION("C03 F0 NOT_CONFIRMED at t_ref + T_cm") {
    expect(run({cue(kCue), exit_(30'000'000, rec::CovReason::FOV_ANGLE)}), JS::FAILED, C::F0, 1'201'000, 30'000'000,
           S::NOT_CONFIRMED);
  }
  SECTION("C04 SHORT at the scenario end") {
    expect(run({cue(179'950'000), end_(kTend)}), JS::EXCLUDED, C::NONE, kTend, kTend, S::SHORT);
  }
  SECTION("C05 F1 at the first violating grid instant, not undone (REQ-EVL-007)") {
    const std::vector<Obs> base = {cue(kCue), confirm(1'302'000, 1),
                                   check(40'000'000, InstantKind::GRID, {300, 0.90, 0.20}),
                                   check(40'050'000, InstantKind::GRID, {310, 1.02, 0.20}),
                                   term(47'001'000, 1, TR::EXISTENCE, Err{900, 3.1, 0.3})};
    expect(run(base), JS::FAILED, C::F1, 40'050'000, 40'050'000, S::GRID);
    std::vector<Obs> recovered = base;   // a later judgement inside the criterion
    recovered.insert(recovered.begin() + 4, check(40'100'000, InstantKind::GRID, {10, 0.1, 0.1}));
    expect(run(recovered), JS::FAILED, C::F1, 40'050'000, 40'050'000, S::GRID);
  }
  SECTION("C06 F2A") {
    expect(run({cue(kCue), confirm(1'302'000, 1), term(60'001'000, 1, TR::EXISTENCE, Err{300, 0.45, 0.10})}),
           JS::FAILED, C::F2A, 60'001'000, 60'001'000, S::EXISTENCE);
  }
  SECTION("C07 F2B") {
    expect(run({cue(kCue), confirm(1'302'000, 1), term(60'001'000, 1, TR::COVARIANCE, Err{900, 0.20, 0.10})}),
           JS::FAILED, C::F2B, 60'001'000, 60'001'000, S::COVARIANCE);
  }
  SECTION("C08 deletion with the truth outside coverage is a censor (REQ-EVL-010)") {
    expect(run({cue(kCue), confirm(1'302'000, 1), term(60'001'000, 1, TR::EXISTENCE, Err{300, 0.2, 0.1}, RW)}),
           JS::CENSORED, C::NONE, 60'001'000, 60'001'000, S::COVERAGE, RW);
  }
  SECTION("C09 F3 SHED") {
    expect(run({cue(kCue), confirm(1'302'000, 1), term(20'000'000, 1, TR::SHED, Err{50, 0.1, 0.1})}), JS::FAILED,
           C::F3, 20'000'000, 20'000'000, S::SHED);
  }
  SECTION("C10 F3 REJECT at confirmation") {
    expect(run({cue(kCue), term(1'302'000, 1, TR::REJECT)}), JS::FAILED, C::F3, 1'302'000, 1'302'000, S::REJECT);
  }
  SECTION("C11 F1 and deletion at the same us: F1 (REQ-EVL-010)") {
    expect(run({cue(kCue), confirm(1'302'000, 1), term(33'001'000, 1, TR::EXISTENCE, Err{2500, 0.4, 0.2})}),
           JS::FAILED, C::F1, 33'001'000, 33'001'000, S::TERM);
  }
  SECTION("C12 F1 with sub MISASSOC (REQ-EVL-011)") {
    std::vector<Obs> o = {cue(kCue), confirm(1'302'000, 1)};
    const bool src[] = {false, true, true, false, true, true, true};
    for (int k = 0; k < 7; ++k) o.push_back(update(20'000'400 + k * Time{1'000'000}, src[k]));
    o.push_back(check(27'500'000, InstantKind::GRID, {400, 1.3, 0.2}));
    const Result r = run(o);
    expect(r, JS::FAILED, C::F1, 27'500'000, 27'500'000, S::MISASSOC);
    CHECK(r.t_mis == 26'000'400);
  }
  SECTION("C13 COVEXIT_PRED censor") {
    expect(run({cue(kCue), confirm(1'302'000, 1), term(70'000'000, 1, TR::COVERAGE_EXIT, Err{60, 0.05, 0.02})}),
           JS::CENSORED, C::NONE, 70'000'000, 70'000'000, S::COVEXIT_PRED);
  }
  const std::vector<Obs> c13a = {cue(kCue), confirm(1'302'000, 1),
                                 term(70'000'000, 1, TR::COVERAGE_EXIT, Err{60, 0.05, 0.02}), exit_(80'000'000, RW)};
  SECTION("C13a GRACE h_C = 5 s: decided at the 75 s grid instant") {
    expect(run(c13a, Variant{CovexitRule::GRACE, 5'000'000}), JS::FAILED, C::F2A, 70'000'000, 75'000'000,
           S::COVERAGE_EXIT);
  }
  SECTION("C13b GRACE h_C = 10 s: boundary decided by END_OF_EXPOSURE") {
    const Result r = run(c13a, Variant{CovexitRule::GRACE, 10'000'000});
    expect(r, JS::CENSORED, C::NONE, 70'000'000, 80'000'000, S::COVEXIT_PRED);
    CHECK(r.residual == 10'000'000);
  }
  SECTION("C13c GRACE h_C = 15 s") {
    const Result r = run(c13a, Variant{CovexitRule::GRACE, 15'000'000});
    expect(r, JS::CENSORED, C::NONE, 70'000'000, 80'000'000, S::COVEXIT_PRED);
    CHECK(r.residual == 10'000'000);
  }
  SECTION("C14 NO_CUE") {
    expect(run({cov_in(5'000'000), exit_(60'000'000, rec::CovReason::EARTH_BLOCK)}), JS::EXCLUDED, C::NONE,
           60'000'000, 60'000'000, S::NO_CUE);
  }
  SECTION("C15 F2B NO_UPDATE") {
    expect(run({cue(kCue), confirm(1'302'000, 1), term(101'350'000, 1, TR::NO_UPDATE, Err{100, 0.62, 0.30})}),
           JS::FAILED, C::F2B, 101'350'000, 101'350'000, S::NO_UPDATE);
  }
  SECTION("C17 F1 at a PREUPDATE instant") {
    expect(run({cue(kCue), confirm(1'302'000, 1),
                check(30'020'400, InstantKind::PREUPDATE, {200, 1.05, 0.10}, 30'024'000),
                check(30'050'000, InstantKind::GRID, {150, 0.40, 0.10}), exit_(90'000'000, RW)}),
           JS::FAILED, C::F1, 30'020'400, 30'024'000, S::PREUPDATE);
  }
  SECTION("C20 F1 at the scenario end: sub END, not GRID") {
    expect(run({cue(kCue), confirm(1'302'000, 1), check(kTend, InstantKind::END, {3000, 0.10, 0.10}), end_(kTend)}),
           JS::FAILED, C::F1, kTend, kTend, S::END);
  }
}

TEST_CASE("TV-EVL-004 MISASSOC cases C12a - C12e", "[TV][EVL][judge]") {
  struct Case {
    const char* name;
    std::int64_t m_sw;
    std::vector<bool> external;
    Time t_mis;
  };
  const std::vector<Case> cases = {
      {"C12a", 3, {false, true, true, true}, 23'000'400},
      {"C12b", 3, {true, true, true}, 22'000'400},   // own, NONE (false alarm), own: NONE counts as external
      {"C12c", 3, {true, false, true, false, true}, -1},
      {"C12d", 1, {false, true}, 21'000'400},
      {"C12e", 3, {true, true, false, true, true}, -1},
  };
  for (const Case& c : cases) {
    CAPTURE(c.name);
    std::vector<Obs> o = {cue(kCue), confirm(1'302'000, 1)};
    for (std::size_t k = 0; k < c.external.size(); ++k)
      o.push_back(update(20'000'400 + static_cast<Time>(k) * 1'000'000, c.external[k]));
    o.push_back(end_(kTend));
    Variant v{};
    v.m_sw = c.m_sw;
    const Result r = run(o, v);
    CHECK(r.t_mis == c.t_mis);
    int n_mis = 0;
    for (const rec::EvalEventRec& e : r.log.ev)
      if (e.kind == rec::EvalKind::EVAL_MISASSOC) {
        ++n_mis;
        CHECK(e.t_evt_us == c.t_mis);
        CHECK(e.track_id == 1);
      }
    CHECK(n_mis == (c.t_mis >= 0 ? 1 : 0));
  }
}
