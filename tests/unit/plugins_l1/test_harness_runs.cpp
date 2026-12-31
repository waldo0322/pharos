// SPDX-License-Identifier: MIT
// The plug-ins of this unit in closed runs on the rrm unit's test harness (tests/unit/rrm/harness.*: the kernel
// engine, the resource manager and the plug-in host of CH08, a stub track management). The harness registers only
// its own generic test plug-ins, so each plug-in object here is driven through them: ALG-EXT-TL1-v1 forwards its L1
// hooks, ALG-EXT-TL2S-v1 its select_next, with the host's real contexts. The stub track management has neither a
// covariance nor a beamwidth model, so the L1 context is decorated with a covariance that grows with the time since
// the last look and with a constant beamwidth (fakes.hpp, L1Over). Every request, release, start and selection is
// the host's.
//
// Checks: the interval each L1 chooses follows its equation decision by decision as the covariance grows (VKB:
// EQ-09-045, EQ-09-046; WB: EQ-09-050 - EQ-09-052, EQ-09-046), including the upper clamp, crossings and the lower
// clamp; MWMR follows EQ-09-056 through a manoeuvre and its select_next decides which of two jobs released in the
// same microsecond starts (EQ-09-057); TB's due times advance once per started job by d - r_req of that job before a
// PERIODIC one and of the next job if it is EXPLICIT (EQ-09-054).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include <pharos/geo.hpp>

#include "fakes.hpp"
#include "plugins/mwmr/mwmr.hpp"
#include "plugins/tb/tb.hpp"
#include "plugins/vkb/vkb.hpp"
#include "plugins/wb/wb.hpp"
#include "registry_check.hpp"
#include "unit/rrm/harness.hpp"

namespace pl = sim::plugin;
using sim::JobId;
using sim::Time;
using sim::TrackId;

namespace {

// One L1 decision as the host recorded it: reference time, the variance growth used, and the job it created.
struct Decision {
  Time s_ref;
  Time t_post;
  double q;
  double lambda;
  pl::JobView job;
};

sim::SnrPlan no_snr(TrackId, std::int8_t, std::int8_t, Time) { return {sim::PlanStatus::NO_ESTIMATE, 0.0, 0.0}; }

// floor of the continuous root T* of p0 + q dt^3 / 3 = level, dt = (s_ref + T - t_post) / 1e6, clamped as EQ-09-046.
Time expected_interval(double p0, double q, double level, Time s_ref, Time t_post, Time t_min, Time t_max) {
  const double dt = std::cbrt(3.0 * (level - p0) / q);
  const double t_star = dt * 1e6 + static_cast<double>(t_post - s_ref);
  if (t_star < static_cast<double>(t_min)) return t_min;
  if (t_star >= static_cast<double>(t_max)) return t_max;
  return static_cast<Time>(std::floor(t_star));
}

}  // namespace

TEST_CASE("ALG-VKB-v1 on the rrm harness: the interval follows EQ-09-045/046 as the covariance grows", "[vkb][harness]") {
  // Angular variance since the last posterior: s_bb = p0 + q dt^3 / 3, s_ee = s_bb / 2, s_be = 0.3 sqrt(s_bb s_ee);
  // q grows by 1.7 at every look (a track that gets harder to hold). The factor and the first root keep the continuous
  // roots off whole microseconds, where the floor of the oracle and the strict test of EQ-09-046 can differ by rounding
  // (a first root of 5 s with a factor of 2, or of 5.1 s with 1.7, makes some roots exact). With equal beamwidths B on
  // both axes zeta^2 = c s_bb / B^2, c = (1.5 + sqrt(0.43)) / 2, so zeta <= V0 iff s_bb <= V0^2 B^2 / c.
  const double bw_1w = sim::geo::deg_to_rad(2.2);
  const double half = 0.5 * bw_1w;
  const double c = 0.5 * (1.5 + std::sqrt(0.25 + 4.0 * 0.09 * 0.5));
  const double level = 0.09 * half * half / c;   // V0 = 0.3 (default)
  const double p0 = 1.0e-6;
  double q = 3.0 * (level - p0) / std::pow(5.137, 3);   // first continuous root at dt = 5.137 s: above T_rev,max
  Time t_post = 0;

  sim::plugins::vkb::VkbPlugin vkb;
  const auto params = l1test::default_params("ALG-VKB-v1");
  const l1test::PosCovFn cov = [&](TrackId, Time t) {
    const double dt = static_cast<double>(t - t_post) / 1e6;
    const double vb = p0 + q * std::pow(dt, 3) / 3.0;
    return l1test::pos_cov_be(vb, 0.5 * vb, 0.3 * std::sqrt(vb * 0.5 * vb));
  };
  const l1test::BeamwidthFn bw = [bw_1w](int, bool, double) { return bw_1w; };
  std::vector<Decision> log;

  rrmtest::RunSpec s = rrmtest::default_spec(40'000'000);
  s.tracks = {{.id = 1, .t_conf = 1'000'000, .s_prev = 999'000}};   // period 0: the harness L1 requests nothing
  s.script.l1_decisions = {{"VKB-REVISIT", 0}};
  s.script.l1_init = [&](pl::InitContext& ctx) {
    l1test::InitOver init(ctx, "COVARIANCE");
    vkb.init(init, *params);
  };
  s.script.l1_confirmed = [&](pl::L1Context& ctx, const sim::TrackView& v) {
    t_post = v.t_last_look_us + 1000;   // end of the last host look
    l1test::L1Over over(ctx, cov, no_snr, bw);
    vkb.on_track_confirmed(over, v);
    const std::optional<pl::JobView> j = ctx.pending_job(v.id);
    REQUIRE(j);
    log.push_back({v.t_last_look_us, t_post, q, 1.0, *j});
  };
  s.script.l1_complete = [&](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView& job) {
    t_post = o.t_end_us;   // the stub updates the track at LOOK_END
    q *= 1.7;
    l1test::L1Over over(ctx, cov, no_snr, bw);
    vkb.on_look_complete(over, o, job);
    const std::optional<pl::JobView> j = ctx.pending_job(o.track_id);
    REQUIRE(j);
    log.push_back({o.t_start_us, t_post, q, 1.0, *j});
  };
  rrmtest::Harness h(s);
  h.run();

  REQUIRE(log.size() > 20);
  int upper = 0, crossing = 0, lower = 0;
  for (std::size_t i = 0; i < log.size(); ++i) {
    const Decision& d = log[i];
    INFO("decision " << i << " at s_ref " << d.s_ref);
    const Time t_rev = expected_interval(p0, d.q, level, d.s_ref, d.t_post, 100'000, 4'000'000);
    CHECK(d.job.mode == pl::ReleaseMode::EXPLICIT);
    CHECK(d.job.release_req_us == d.s_ref + t_rev);      // EQ-09-001 / EQ-09-002
    CHECK(d.job.release_us == d.job.release_req_us);     // no minimum-revisit clamp (9.1.4)
    CHECK(d.job.deadline_us == d.s_ref + 2 * t_rev);
    CHECK(d.job.k == 1);                                 // k_decl of the stub track
    if (i + 1 < log.size()) CHECK(log[i + 1].s_ref == d.job.release_us);   // alone on the beam: starts at release
    if (i > 0) CHECK(t_rev <= log[i - 1].job.deadline_us - log[i - 1].job.release_us);   // shrinks as q grows
    upper += t_rev == 4'000'000;
    lower += t_rev == 100'000;
    crossing += t_rev > 100'000 && t_rev < 4'000'000;
  }
  CHECK(upper == 2);   // dt = 5.137 s and 5.137 / 1.7^(1/3) = 4.30 s
  CHECK(crossing >= 10);
  CHECK(lower >= 5);
}

TEST_CASE("ALG-WB-v1 on the rrm harness: the interval follows EQ-09-050 - EQ-09-052 as the covariance grows",
          "[wb][harness]") {
  // Position variance per ENU axis since the last posterior: p0 + q dt^3 / 3, trace = 3 (p0 + q dt^3 / 3); q grows by
  // 1.7 at every look (as in the VKB run). The measurement record is that of TV-ALG-010 (Tr R_q = 22 450 m^2).
  // CV-ADJUSTED: mu_CV = 0.2 for decisions 4 - 7 (lambda_WB = 0.5), 0.9 otherwise (lambda_WB = 1).
  const double p0 = 2000.0;
  const double tr_r = 22450.0;
  double q = 3.0 * (tr_r / 3.0 - p0) / std::pow(5.137, 3);   // first continuous root at dt = 5.137 s
  Time t_post = 0;
  int n = 0;   // decision number
  const auto mu_cv = [&] { return n >= 4 && n < 8 ? 0.2 : 0.9; };

  sim::plugins::wb::WbPlugin wb;
  const auto params = l1test::default_params("ALG-WB-v1");
  params->set_string("lambda_rule", "CV-ADJUSTED");
  const l1test::PosCovFn cov = [&](TrackId, Time t) {
    const double dt = static_cast<double>(t - t_post) / 1e6;
    const double p = p0 + q * std::pow(dt, 3) / 3.0;
    return l1test::pos_cov_enu(p, p, p);
  };
  const l1test::BeamwidthFn bw = [](int, bool, double) { return 0.0; };   // not read by WB
  const auto with_track_fields = [&](sim::TrackView v) {
    v.meas_last = sim::MeasLast{v.t_last_update_us, 60000.0, 20.0, 1.75e-3, 1.75e-3};
    l1test::set_modes(v, {{sim::ModeId::CV, mu_cv()}, {sim::ModeId::CT, 1.0 - mu_cv()}});
    return v;
  };
  std::vector<Decision> log;

  rrmtest::RunSpec s = rrmtest::default_spec(40'000'000);
  s.tracks = {{.id = 1, .t_conf = 1'000'000, .s_prev = 999'000}};
  s.script.l1_decisions = {{"WB-REVISIT", 0}};
  s.script.l1_init = [&](pl::InitContext& ctx) {
    l1test::InitOver init(ctx, "IMM-TRACE");
    wb.init(init, *params);
  };
  s.script.l1_confirmed = [&](pl::L1Context& ctx, const sim::TrackView& v) {
    t_post = v.t_last_look_us + 1000;
    l1test::L1Over over(ctx, cov, no_snr, bw);
    wb.on_track_confirmed(over, with_track_fields(v));
    log.push_back({v.t_last_look_us, t_post, q, mu_cv() < 0.5 ? 0.5 : 1.0, ctx.pending_job(v.id).value()});
    ++n;
  };
  s.script.l1_complete = [&](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView& job) {
    t_post = o.t_end_us;
    q *= 1.7;
    sim::LookOutcome after = o;
    after.view_after = with_track_fields(o.view_after);
    l1test::L1Over over(ctx, cov, no_snr, bw);
    wb.on_look_complete(over, after, job);
    log.push_back({o.t_start_us, t_post, q, mu_cv() < 0.5 ? 0.5 : 1.0, ctx.pending_job(o.track_id).value()});
    ++n;
  };
  rrmtest::Harness h(s);
  h.run();

  REQUIRE(log.size() > 20);
  int halved = 0;
  for (std::size_t i = 0; i < log.size(); ++i) {
    const Decision& d = log[i];
    INFO("decision " << i << " at s_ref " << d.s_ref << ", lambda_WB " << d.lambda);
    const Time t_rev = expected_interval(p0, d.q, d.lambda * tr_r / 3.0, d.s_ref, d.t_post, 100'000, 4'000'000);
    CHECK(d.job.release_req_us == d.s_ref + t_rev);
    CHECK(d.job.deadline_us == d.s_ref + 2 * t_rev);
    CHECK(d.job.k == 1);
    if (i + 1 < log.size()) CHECK(log[i + 1].s_ref == d.job.release_us);
    if (d.lambda == 0.5) {
      // The smaller threshold of a manoeuvring track gives a shorter interval than lambda_WB = 1 would.
      const Time t_full = expected_interval(p0, d.q, tr_r / 3.0, d.s_ref, d.t_post, 100'000, 4'000'000);
      CHECK(t_rev < t_full);
      ++halved;
    }
  }
  CHECK(halved == 4);
  CHECK(log[0].job.deadline_us - log[0].job.release_us == 4'000'000);   // upper clamp first
}

TEST_CASE("ALG-MWMR-v1 on the rrm harness: EQ-09-056 through a manoeuvre, EQ-09-057 decides the start order",
          "[mwmr][harness]") {
  // Track 1: mu_CT = 0.1, then 0.9 from its third decision to its sixth, then 0.1. Track 2: always 0.9. Both are
  // confirmed with the same last host look at 999 000, so track 1's first job (1.25 s) and track 2's fifth job
  // (5 x 0.25 s) are released in the same microsecond, 2 249 000. With prio_track_non = 2600 > prio_track_man the
  // plug-in starts track 1 first, where NP-EDF would start track 2 (earlier deadline).
  sim::plugins::mwmr::MwmrPlugin mwmr;
  const auto params = l1test::default_params("ALG-MWMR-v1");
  params->set_float("prio_track_non", 2600.0);
  std::map<TrackId, int> decisions;
  const auto mu_ct = [&](TrackId id) {
    const int k = decisions[id];
    return id == 2 || (k >= 2 && k < 6) ? 0.9 : 0.1;
  };
  const auto with_modes = [&](sim::TrackView v) {
    l1test::set_modes(v, {{sim::ModeId::CV, 1.0 - mu_ct(v.id)}, {sim::ModeId::CT, mu_ct(v.id)}});
    return v;
  };
  struct MDecision {
    TrackId track;
    Time s_ref;
    Time interval;
    pl::JobView job;
  };
  std::vector<MDecision> log;
  int selects = 0;

  rrmtest::RunSpec s = rrmtest::default_spec(12'000'000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"};
  s.tracks = {{.id = 1, .t_conf = 1'000'000, .s_prev = 999'000}, {.id = 2, .t_conf = 1'000'000, .s_prev = 999'000}};
  s.script.l1_decisions = {{"MWMR-REVISIT", 0}};
  s.script.l1_init = [&](pl::InitContext& ctx) {
    l1test::InitOver init(ctx, "DOC");
    mwmr.init(init, *params);
  };
  const auto expected = [&](TrackId id) -> Time { return mu_ct(id) > 0.6 ? 250'000 : 1'250'000; };   // EQ-09-056
  s.script.l1_confirmed = [&](pl::L1Context& ctx, const sim::TrackView& v) {
    mwmr.on_track_confirmed(ctx, with_modes(v));
    log.push_back({v.id, v.t_last_look_us, expected(v.id), ctx.pending_job(v.id).value()});
    ++decisions[v.id];
  };
  s.script.l1_complete = [&](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView& job) {
    sim::LookOutcome after = o;
    after.view_after = with_modes(o.view_after);
    mwmr.on_look_complete(ctx, after, job);
    log.push_back({o.track_id, o.t_start_us, expected(o.track_id), ctx.pending_job(o.track_id).value()});
    ++decisions[o.track_id];
  };
  s.script.l2_select = [&](pl::L2SelectContext& ctx, std::span<const pl::JobView> e, Time now) {
    ++selects;
    return mwmr.select_next(ctx, e, now);
  };
  rrmtest::Harness h(s);
  h.run();

  REQUIRE(selects > 0);
  int man1 = 0, non1 = 0;
  for (const MDecision& d : log) {
    INFO("track " << d.track << " at s_ref " << d.s_ref);
    CHECK(d.job.release_req_us == d.s_ref + d.interval);   // EQ-09-002
    CHECK(d.job.deadline_us == d.s_ref + 2 * d.interval);
    if (d.track == 2) CHECK(d.interval == 250'000);
    if (d.track == 1) (d.interval == 250'000 ? man1 : non1) += 1;
  }
  CHECK(man1 == 4);   // decisions 2 - 5 of track 1
  CHECK(non1 >= 3);
  // The two jobs released at 2 249 000: track 1's starts there, track 2's one look later.
  const auto started_at = [&](TrackId id, Time release) {
    for (const MDecision& d : log)
      if (d.track == id && d.job.release_us == release) return h.job(d.job.id).start_us;
    return pl::kNoTime;
  };
  CHECK(started_at(1, 2'249'000) == 2'249'000);
  CHECK(started_at(2, 2'249'000) == 2'250'000);
}

TEST_CASE("ALG-TB-v1 on the rrm harness: tau_due advances by d - r_req once per started job (EQ-09-054)", "[tb][harness]") {
  // L1: the harness's periodic test L1 (PERIODIC, DEFER-MINREV, d - r_req = T); L2: ALG-TB-v1 through ALG-EXT-TL2S-v1.
  // After every select_next call, the deferred commit has counted exactly the looks of each track that started
  // before the call: tau_due = r of its first job + T x (looks completed).
  sim::plugins::tb::TbPlugin tb;
  const auto params = l1test::default_params("ALG-TB-v1");
  const std::map<TrackId, Time> period = {{1, 200'000}, {2, 300'000}, {3, 500'000}};
  std::map<TrackId, Time> first_release;
  std::map<TrackId, int> completed;
  int calls = 0;
  int checked = 0;

  rrmtest::RunSpec s = rrmtest::default_spec(6'000'000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"};
  for (const auto& [id, t] : period)
    s.tracks.push_back({.id = id, .t_conf = 1'000'000, .period_us = t, .s_prev = 999'000});
  s.script.l2_init = [&](pl::InitContext& ctx) {
    l1test::InitOver init(ctx, "CAYIR2018");
    tb.init(init, *params);
  };
  s.script.l1_complete = [&](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView&) {
    ++completed[o.track_id];
    if (!o.deleted) rrmtest::harness_l1_request(ctx, o.track_id);
  };
  s.script.l2_select = [&](pl::L2SelectContext& ctx, std::span<const pl::JobView> e, Time now) {
    for (const pl::JobView& j : e)
      if (j.kind == pl::JobKind::TRACK) first_release.try_emplace(j.track, j.release_us);
    const std::optional<JobId> pick = tb.select_next(ctx, e, now);
    ++calls;
    for (const auto& [id, r1] : first_release) {
      CHECK(tb.due_of(id) == r1 + period.at(id) * completed[id]);
      ++checked;
    }
    return pick;
  };
  rrmtest::Harness h(s);
  h.run();

  CHECK(calls > 30);
  CHECK(checked > 30);
  for (const auto& [id, t] : period) CHECK(completed[id] >= 4000000 / t);
}

TEST_CASE("ALG-TB-v1 on the rrm harness: tau_due follows the interval that the policy plans next (EQ-09-054)",
          "[tb][harness]") {
  // L1 requests every look EXPLICIT for the start of the last one plus T with a deadline T later (EQ-09-002). T changes
  // from look to look, so the interval of the look that starts is not the one until the next look.
  sim::plugins::tb::TbPlugin tb;
  const auto params = l1test::default_params("ALG-TB-v1");
  const std::map<TrackId, std::vector<Time>> intervals = {
      {1, {200'000, 900'000, 100'000}}, {2, {300'000, 150'000}}, {3, {1'000'000, 100'000, 100'000, 400'000}}};
  std::map<TrackId, Time> first_release;
  std::map<TrackId, Time> planned;        // sum of the intervals requested after the looks of a track
  std::map<TrackId, std::size_t> looks;
  int checked = 0;

  rrmtest::RunSpec s = rrmtest::default_spec(8'000'000);
  s.plugins = {"ALG-EXT-TL1-v1", "ALG-EXT-TL2S-v1"};
  for (const auto& [id, t] : intervals)
    s.tracks.push_back({.id = id, .t_conf = 1'000'000, .period_us = t.front(), .s_prev = 999'000});
  s.script.l2_init = [&](pl::InitContext& ctx) {
    l1test::InitOver init(ctx, "CAYIR2018");
    tb.init(init, *params);
  };
  const auto request = [](pl::L1Context& ctx, TrackId id, Time from, Time t) {
    pl::LookRequest r;
    r.track = id;
    r.mode = pl::ReleaseMode::EXPLICIT;
    r.release_us = from + t;
    r.deadline_us = from + 2 * t;
    CHECK(ctx.request_look(r).status == pl::ApiStatus::OK);
  };
  s.script.l1_confirmed = [&](pl::L1Context& ctx, const sim::TrackView& v) {
    request(ctx, v.id, 999'000, intervals.at(v.id).front());
  };
  s.script.l1_complete = [&](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView& j) {
    if (o.deleted) return;
    const std::vector<Time>& list = intervals.at(o.track_id);
    const Time t = list[++looks[o.track_id] % list.size()];
    planned[o.track_id] += t;
    request(ctx, o.track_id, j.start_us, t);
  };
  s.script.l2_select = [&](pl::L2SelectContext& ctx, std::span<const pl::JobView> e, Time now) {
    for (const pl::JobView& j : e)
      if (j.kind == pl::JobKind::TRACK) first_release.try_emplace(j.track, j.release_us);
    const std::optional<JobId> pick = tb.select_next(ctx, e, now);
    for (const pl::JobView& j : e) {
      if (j.kind != pl::JobKind::TRACK) continue;
      CHECK(tb.due_of(j.track) == first_release.at(j.track) + planned[j.track]);
      ++checked;
    }
    return pick;
  };
  rrmtest::Harness h(s);
  h.run();

  CHECK(checked > 30);
  for (const auto& [id, t] : intervals) CHECK(looks[id] > 2 * t.size());
}
