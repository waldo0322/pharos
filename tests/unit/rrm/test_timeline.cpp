// SPDX-License-Identifier: MIT
// CH08 8.16.2 timeline vectors run through the kernel engine with the 8.16.1 harness: TV-RRM-002 (periodic
// releases), TV-RRM-003 (NP-EDF ties, blocking), TV-RRM-004 (reserved-block fit rule), TV-RRM-006 (SCHEDULED search,
// one cell task per cell), TV-RRM-015 (overload), TV-RRM-017 (block counterexample), TV-RRM-018
// (first periodic job after confirmation), with the record multiset of REQ-RRM-016 and the accounting identity
// EQ-08-038 (REQ-RRM-035).
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

#include <pharos/rng.hpp>

#include "control/rrm/accounting.hpp"
#include "core/rng/key.hpp"
#include "harness.hpp"

using namespace rrmtest;
using sim::control::rrm::JobRecord;
using sim::control::rrm::kNoTime;
using JS = sim::plugin::JobState;

namespace {

struct Exp { JobId id; Time r_req, r, d, s, f; JS state; };

void check_jobs(const Harness& h, const std::vector<Exp>& exp, std::size_t total) {
  CHECK(h.rrm().jobs().size() == total);
  for (const Exp& e : exp) {
    INFO("JobId " << e.id);
    const JobRecord& j = h.job(e.id);
    CHECK(j.release_req_us == e.r_req);
    CHECK(j.release_us == e.r);
    CHECK(j.deadline_us == e.d);
    CHECK(j.start_us == e.s);
    CHECK(j.end_us == e.f);
    CHECK(j.state == e.state);
  }
}

Time occ_sum(const sim::plugin::OccupancyUs& o) {
  return o.track_us + o.init_us + o.confirm_us + o.search_us + o.sw_us + o.stop_decision_us + o.reserved_us +
         o.idle_us;   // EQ-08-038
}

std::map<std::string, std::size_t> token_counts(const Harness& h) {   // the tokens of the 8.5.2 tables
  static const char* kTokens[] = {"JOB_REQUEST", "CLAMP_MIN_REVISIT", "JOB_UPDATE", "JOB_RELEASE", "LOOK_START",
                                  "LOOK_END", "DEADLINE_MISS", "JOB_DISCARD", "JOB_CANCEL", "JOB_UNSERVED",
                                  "PLAN_SUBMIT", "PLAN_REJECT", "PLAN_UNFIX", "STOP_START", "STOP_END", "BLOCK_START",
                                  "BLOCK_END", "TRACK_REJECT", "TRACK_SHED"};
  std::map<std::string, std::size_t> m;
  for (const char* t : kTokens)
    if (const std::size_t n = h.count(t)) m[t] = n;
  return m;
}

RunSpec tv002(Time block_us) {
  RunSpec s = default_spec(1500000);
  s.rrm.search.variant = rrm::SearchVariant::RESERVED;
  s.rrm.search.block_us = block_us;
  s.rrm.search.block_period_us = 10000000;
  s.rrm.search.phase_us = 0;
  s.tracks = {{.id = 1, .t_conf = 0, .period_us = 250000, .k = 1}};
  return s;
}

// The test policy sets its own grid and optional last start. A discarded job is the basis
// of the next PERIODIC request.
void grid_requests(RunSpec& s, Time period, std::int8_t k, bool limit) {
  const auto request = [=](pl::L1Context& ctx, TrackId track, Time r, bool discarded) {
    pl::LookRequest q;
    q.track = track;
    q.k = k;
    if (discarded) {
      q.mode = pl::ReleaseMode::PERIODIC;
      q.period_us = period;
    } else {
      q.mode = pl::ReleaseMode::EXPLICIT;
      q.release_us = r;
      q.deadline_us = r + period;
    }
    if (limit) q.latest_start_us = r + period - 1;
    REQUIRE(ctx.request_look(q).status == pl::ApiStatus::OK);
  };
  s.script.l1_confirmed = [=](pl::L1Context& ctx, const sim::TrackView& v) { request(ctx, v.id, 0, false); };
  s.script.l1_complete = [=](pl::L1Context& ctx, const sim::LookOutcome& o, const pl::JobView& j) {
    if (!o.deleted) request(ctx, j.track, j.deadline_us, false);
  };
  s.script.l1_discarded = [=](pl::L1Context& ctx, const pl::JobView& j) { request(ctx, j.track, j.deadline_us, true); };
}

}  // namespace

TEST_CASE("TV-RRM-002 case A: release and minimum revisit, block 0.2 s", "[rrm][tv][TST-RRM-009]") {
  {
    Harness h(tv002(200000));
    h.run();
    check_jobs(h,
               {{1, 0, 0, 250000, 200000, 201000, JS::DONE},
                {2, 300000, 300000, 550000, 300000, 301000, JS::DONE},
                {3, 550000, 550000, 800000, 550000, 551000, JS::DONE},
                {4, 800000, 800000, 1050000, 800000, 801000, JS::DONE},
                {5, 1050000, 1050000, 1300000, 1050000, 1051000, JS::DONE},
                {6, 1300000, 1300000, 1550000, 1300000, 1301000, JS::DONE},
                {7, 1550000, 1550000, 1800000, kNoTime, kNoTime, JS::PENDING}},
               7);
    // REQ-RRM-016 example: DEFER-MINREV
    const std::map<std::string, std::size_t> want{{"JOB_REQUEST", 7}, {"JOB_RELEASE", 6}, {"LOOK_START", 6},
                                                  {"LOOK_END", 6},    {"JOB_UNSERVED", 1}, {"BLOCK_START", 1},
                                                  {"BLOCK_END", 1}};
    CHECK(token_counts(h) == want);
    const auto u = h.rows("JOB_UNSERVED");
    REQUIRE(u.size() == 1);
    CHECK(u[0].job == 7);
    CHECK(u[0].reason == "PENDING");
    CHECK(h.count("DEADLINE_MISS") == 0);   // L_J <= 0 everywhere
    CHECK(occ_sum(h.rrm().occupancy(1500000)) == 1500000);   // EQ-08-038 at T_end
  }
  for (bool limit : {false, true}) {
    RunSpec s = tv002(200000);
    grid_requests(s, 250000, 1, limit);
    Harness h(s);
    h.run();
    check_jobs(h,
               {{1, 0, 0, 250000, 200000, 201000, JS::DONE},
                {2, 250000, 300000, 500000, 300000, 301000, JS::DONE},
                {3, 500000, 500000, 750000, 500000, 501000, JS::DONE},
                {4, 750000, 750000, 1000000, 750000, 751000, JS::DONE},
                {5, 1000000, 1000000, 1250000, 1000000, 1001000, JS::DONE},
                {6, 1250000, 1250000, 1500000, 1250000, 1251000, JS::DONE},
                {7, 1500000, 1500000, 1750000, kNoTime, kNoTime, JS::RELEASED}},
               7);
    const std::map<std::string, std::size_t> want{{"JOB_REQUEST", 7}, {"JOB_RELEASE", 7}, {"LOOK_START", 6},
                                                  {"LOOK_END", 6},    {"CLAMP_MIN_REVISIT", 1}, {"JOB_UNSERVED", 1},
                                                  {"BLOCK_START", 1}, {"BLOCK_END", 1}};
    CHECK(token_counts(h) == want);
    const auto c = h.rows("CLAMP_MIN_REVISIT");
    REQUIRE(c.size() == 1);
    CHECK(c[0].t == 201000);
    CHECK(c[0].job == 2);
    CHECK(c[0].i1 == 250000);
    CHECK(c[0].i2 == 300000);
    const auto u = h.rows("JOB_UNSERVED");
    REQUIRE(u.size() == 1);
    CHECK(u[0].reason == "RELEASED");
    CHECK(occ_sum(h.rrm().occupancy(1500000)) == 1500000);
  }
}

TEST_CASE("TV-RRM-002 case B: block 0.6 s, the first job starts after its deadline", "[rrm][tv][TST-RRM-009]") {
  {
    Harness h(tv002(600000));
    h.run();
    check_jobs(h,
               {{1, 0, 0, 250000, 600000, 601000, JS::DONE},
                {2, 700000, 700000, 950000, 700000, 701000, JS::DONE},
                {3, 950000, 950000, 1200000, 950000, 951000, JS::DONE},
                {4, 1200000, 1200000, 1450000, 1200000, 1201000, JS::DONE},
                {5, 1450000, 1450000, 1700000, 1450000, 1451000, JS::DONE},
                {6, 1700000, 1700000, 1950000, kNoTime, kNoTime, JS::PENDING}},
               6);
    CHECK(h.count("CLAMP_MIN_REVISIT") == 0);
    const auto m = h.rows("DEADLINE_MISS");   // REQ-RRM-014: L = 351 000
    REQUIRE(m.size() == 1);
    CHECK(m[0].job == 1);
    CHECK(m[0].i1 == 351000);
  }
  {
    RunSpec s = tv002(600000);
    grid_requests(s, 250000, 1, true);
    Harness h(s);
    h.run();
    check_jobs(h,
               {{1, 0, 0, 250000, kNoTime, kNoTime, JS::DISCARDED},
                {2, 250000, 250000, 500000, kNoTime, kNoTime, JS::DISCARDED},
                {3, 500000, 500000, 750000, 600000, 601000, JS::DONE},
                {4, 750000, 750000, 1000000, 750000, 751000, JS::DONE},
                {5, 1000000, 1000000, 1250000, 1000000, 1001000, JS::DONE},
                {6, 1250000, 1250000, 1500000, 1250000, 1251000, JS::DONE},
                {7, 1500000, 1500000, 1750000, kNoTime, kNoTime, JS::RELEASED}},
               7);
    // REQ-RRM-015: discarded at 250 000 and 500 000, L1 on_job_discarded in the same us, JobId 3 = (500 000, 750 000)
    const auto d = h.rows("JOB_DISCARD");
    REQUIRE(d.size() == 2);
    CHECK(d[0].t == 250000);
    CHECK(d[1].t == 500000);
    CHECK(h.job(3).request_us == 500000);
    std::size_t discarded_hooks = 0;
    for (const Row& r : h.trace)
      if (r.token == "CALL" && r.tag == "L1 on_job_discarded") ++discarded_hooks;
    CHECK(discarded_hooks == 2);
    CHECK(h.count("CLAMP_MIN_REVISIT") == 0);
  }
  {
    RunSpec s = tv002(600000);
    grid_requests(s, 250000, 1, false);
    Harness h(s);
    h.run();
    check_jobs(h,
               {{1, 0, 0, 250000, 600000, 601000, JS::DONE},
                {2, 250000, 700000, 500000, 700000, 701000, JS::DONE},
                {3, 500000, 800000, 750000, 800000, 801000, JS::DONE},
                {4, 750000, 900000, 1000000, 900000, 901000, JS::DONE},
                {5, 1000000, 1000000, 1250000, 1000000, 1001000, JS::DONE},
                {6, 1250000, 1250000, 1500000, 1250000, 1251000, JS::DONE},
                {7, 1500000, 1500000, 1750000, kNoTime, kNoTime, JS::RELEASED}},
               7);
    const auto c = h.rows("CLAMP_MIN_REVISIT");
    REQUIRE(c.size() == 3);
    CHECK(c[0].t == 601000);
    CHECK(c[0].job == 2);
    CHECK(c[1].t == 701000);
    CHECK(c[1].job == 3);
    CHECK(c[2].t == 801000);
    CHECK(c[2].job == 4);
    std::map<JobId, std::int64_t> late;   // REQ-RRM-014: JobIds 2, 3 late by 201 000, 51 000
    for (const Row& r : h.rows("DEADLINE_MISS")) late[r.job] = r.i1;
    CHECK(late[2] == 201000);
    CHECK(late[3] == 51000);
  }
}

TEST_CASE("TV-RRM-003 NP-EDF ties and non-preemptive blocking", "[rrm][tv]") {
  RunSpec s = default_spec(20000);
  s.tracks = {{.id = 1, .t_conf = 0}, {.id = 2, .t_conf = 0}, {.id = 3, .t_conf = 0}, {.id = 4, .t_conf = 0}};
  auto explicit_req = [](pl::L1Context& ctx, TrackId id, Time r, Time d, std::int8_t k) {
    pl::LookRequest q{.track = id, .mode = pl::ReleaseMode::EXPLICIT, .release_us = r, .deadline_us = d, .k = k};
    REQUIRE(ctx.request_look(q).status == pl::ApiStatus::OK);
  };
  s.script.l1_init = [](pl::InitContext& ctx) {
    REQUIRE(ctx.set_timer(pl::Layer::L1, 1, 3) == pl::ApiStatus::OK);
    REQUIRE(ctx.set_timer(pl::Layer::L1, 6000, 4) == pl::ApiStatus::OK);
  };
  s.script.l1_confirmed = [explicit_req](pl::L1Context& ctx, const sim::TrackView& v) {
    if (v.id == 1) explicit_req(ctx, 1, 0, 10000, 5);
    if (v.id == 2) explicit_req(ctx, 2, 0, 10000, 1);
  };
  s.script.l1_timer = [explicit_req](pl::L1Context& ctx, std::uint64_t tag) {
    if (tag == 3) explicit_req(ctx, 3, 1, 6000, 1);
    if (tag == 4) explicit_req(ctx, 4, 6000, 7000, 1);
  };
  s.script.l1_complete = [](pl::L1Context&, const sim::LookOutcome&, const pl::JobView&) {};   // no requests
  Harness h(s);
  h.run();
  struct Row { JobId id; TrackId trk; int k; Time t_req, r, d, st, f; };
  for (const Row& w : {Row{1, 1, 5, 0, 0, 10000, 0, 5000}, Row{2, 2, 1, 0, 0, 10000, 7000, 8000},
                       Row{3, 3, 1, 1, 1, 6000, 5000, 6000}, Row{4, 4, 1, 6000, 6000, 7000, 6000, 7000}}) {
    INFO("JobId " << w.id);
    const JobRecord& j = h.job(w.id);
    CHECK(j.track == w.trk);
    CHECK(j.k == w.k);
    CHECK(j.request_us == w.t_req);
    CHECK(j.release_us == w.r);
    CHECK(j.deadline_us == w.d);
    CHECK(j.start_us == w.st);
    CHECK(j.end_us == w.f);
  }
  CHECK(h.count("DEADLINE_MISS") == 0);   // L = 0 is not a miss
}

TEST_CASE("TV-RRM-004 reserved-block fit rule and the sufficient conditions", "[rrm][tv][TST-RRM-005]") {
  struct Case { int n; int k; double u; double lhs21_block, lhs21_track, lhs22; std::size_t looks, misses; Time max_late; };
  for (const Case& c : {Case{17, 5, 0.85, 1.45, 1.0, 1.55988, 100, 7, 66000}, Case{5, 1, 0.05, 0.25, 0.16, 0.27988, 50, 0, 0}}) {
    INFO("n = " << c.n);
    RunSpec s = default_spec(1000000);
    s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 0, .block_us = 1000, .block_period_us = 10000};
    for (int i = 1; i <= c.n; ++i) s.tracks.push_back({.id = static_cast<TrackId>(i), .t_conf = 0, .period_us = 100000, .k = c.k});
    Harness h(s);
    h.run();
    std::vector<Time> starts;
    std::size_t misses = 0;
    Time max_late = 0;
    for (JobId id = 1; id <= h.rrm().jobs().size(); ++id) {
      const JobRecord& j = h.job(id);
      if (j.start_us == kNoTime) continue;
      starts.push_back(j.start_us);
      if (j.end_us > j.deadline_us) {
        ++misses;
        max_late = std::max(max_late, j.end_us - j.deadline_us);
      }
    }
    std::sort(starts.begin(), starts.end());
    CHECK(starts.size() == c.looks);
    CHECK(misses == c.misses);
    CHECK(max_late == c.max_late);
    if (c.n == 17) {
      for (int m = 0; m < 12; ++m) CHECK(starts[static_cast<std::size_t>(m)] == 1000 + 10000 * m);
      for (std::size_t i = 12; i < starts.size(); ++i) CHECK(starts[i] - starts[i - 1] == 10000);   // one per 10 ms
    } else {
      const std::vector<Time> first{1000, 2000, 3000, 4000, 5000, 101000};
      for (std::size_t i = 0; i < first.size(); ++i) CHECK(starts[i] == first[i]);
    }
    // Relative tolerances: 1e-12 for utilization and 1e-9 for the bounds.
    std::vector<rrm::TaskCT> tracks(static_cast<std::size_t>(c.n), rrm::TaskCT{1000 * c.k, 100000});
    std::vector<rrm::TaskCT> with_block = tracks;
    with_block.push_back({1000, 10000});
    double u = 0.0;
    for (const rrm::TaskCT& t : tracks) u += static_cast<double>(t.c_us) / static_cast<double>(t.t_us);
    CHECK(u == Catch::Approx(c.u).epsilon(1e-12));
    CHECK(rrm::edf_sufficient_lhs(with_block) == Catch::Approx(c.lhs21_block).epsilon(1e-9));
    CHECK(u + 0.1 + static_cast<double>(1000 * c.k) / 100000.0 == Catch::Approx(c.lhs21_track).epsilon(1e-9));
    CHECK(rrm::edf_sufficient_lhs_blocks(tracks, 1000, 10000) == Catch::Approx(c.lhs22).epsilon(1e-9));
    CHECK(occ_sum(h.rrm().occupancy(1000000)) == 1000000);
  }
}

TEST_CASE("TV-RRM-015 periodic and policy-timed jobs under overload", "[rrm][tv][TST-RRM-009]") {
  // Every revisit interval is 170 000 us. Lateness is in us.
  struct Case { bool grid, limit; std::size_t looks, misses, discards; Time max_late_us; };
  for (const Case& c : {Case{false, false, 200, 7, 0, 66000}, Case{true, true, 200, 0, 140, 0},
                        Case{true, false, 200, 187, 0, 796000}}) {
    CAPTURE(c.grid, c.limit);
    RunSpec s = default_spec(2000000);
    if (c.grid) grid_requests(s, 100000, 5, c.limit);
    s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 0, .block_us = 1000, .block_period_us = 10000};
    for (TrackId i = 1; i <= 17; ++i) s.tracks.push_back({.id = i, .t_conf = 0, .period_us = 100000, .k = 5});
    Harness h(s);
    h.run();
    std::size_t looks = 0, misses = 0, discards = 0;
    Time max_late = 0;
    std::map<TrackId, std::vector<Time>> per_track;
    for (JobId id = 1; id <= h.rrm().jobs().size(); ++id) {
      const JobRecord& j = h.job(id);
      if (j.state == JS::DISCARDED) ++discards;
      if (j.start_us == kNoTime) continue;
      ++looks;
      per_track[j.track].push_back(j.start_us);
      if (j.end_us > j.deadline_us) {
        ++misses;
        max_late = std::max(max_late, j.end_us - j.deadline_us);
      }
    }
    std::size_t gaps = 0;
    for (auto& [trk, st] : per_track) {
      std::sort(st.begin(), st.end());
      for (std::size_t i = 1; i < st.size(); ++i) {
        CHECK(st[i] - st[i - 1] == 170000);   // mean and maximum 170.0 ms
        ++gaps;
      }
    }
    CHECK(gaps > 0);
    CHECK(looks == c.looks);
    CHECK(misses == c.misses);
    CHECK(discards == c.discards);
    CHECK(max_late == c.max_late_us);
  }
}

TEST_CASE("TV-RRM-017 counterexample to the block-as-task condition", "[rrm][tv][TST-RRM-005]") {
  RunSpec s = default_spec(120000);
  s.rrm.search = {.variant = rrm::SearchVariant::RESERVED, .phase_us = 69998, .block_us = 1000, .block_period_us = 100000};
  s.tracks.push_back({.id = 1, .t_conf = 9999, .period_us = 1000000, .k = 5});
  for (TrackId i = 2; i <= 19; ++i) s.tracks.push_back({.id = i, .t_conf = 10000, .period_us = 100000, .k = 5});
  Harness h(s);
  h.run();
  CHECK(h.job(1).track == 1);
  CHECK(h.job(1).start_us == 9999);
  CHECK(h.job(1).end_us == 14999);
  CHECK(h.job(1).deadline_us == 1009999);
  for (TrackId n = 2; n <= 11; ++n) {
    CHECK(h.job(n).track == n);
    CHECK(h.job(n).start_us == 14999 + 5000 * (n - 2));
    CHECK(h.job(n).end_us <= 110000);
  }
  for (TrackId n = 12; n <= 19; ++n) CHECK(h.job(n).start_us == 70998 + 5000 * (n - 12));
  CHECK(h.job(19).start_us == 105998);
  CHECK(h.job(19).end_us == 110998);
  CHECK(h.job(19).deadline_us == 110000);
  const auto miss = h.rows("DEADLINE_MISS");
  REQUIRE(miss.size() == 1);
  CHECK(miss[0].job == 19);
  CHECK(miss[0].i1 == 998);
  const auto bs = h.rows("BLOCK_START");
  REQUIRE(bs.size() == 1);
  CHECK(bs[0].t == 69998);
  CHECK(bs[0].i2 == 70998);
  // idle [64 999, 69 998): no look starts there; the occupancy idle term over [0, 70 998) is 9 999 + 4 999
  const sim::plugin::OccupancyUs o = h.rrm().occupancy(70998);
  CHECK(o.idle_us == 9999 + 4999);
  CHECK(o.reserved_us == 1000);
  // left sides
  std::vector<rrm::TaskCT> t{{5000, 1000000}};
  for (int i = 0; i < 18; ++i) t.push_back({5000, 100000});
  double u = 0.0;
  for (const rrm::TaskCT& x : t) u += static_cast<double>(x.c_us) / static_cast<double>(x.t_us);
  CHECK(u == Catch::Approx(0.905).epsilon(1e-12));
  std::vector<rrm::TaskCT> tb = t;
  tb.push_back({1000, 100000});
  CHECK(rrm::edf_sufficient_lhs(tb) == Catch::Approx(0.965).epsilon(1e-12));
  CHECK(rrm::edf_sufficient_lhs_blocks(t, 1000, 100000) == Catch::Approx(1.07497).epsilon(1e-12));
  CHECK(rrm::edf_sufficient_lhs(t) == Catch::Approx(0.955).epsilon(1e-12));
}

namespace {
// Independent NP-EDF timeline (REQ-RRM-011 / TST-RRM-008): no event queue, one track-job loop per
// task; PERIODIC DEFER-MINREV requests at confirmation and completion, clamp EQ-08-002, WORK-CONSERVING.
struct IndJob { JobId id; TrackId track; Time r, d, s = -1; Time c; };
std::vector<IndJob> independent_npedf(const std::vector<TrackSpec>& tracks, Time t_end) {
  std::vector<IndJob> jobs;
  std::map<TrackId, std::size_t> pending;   // track -> index of its unstarted job
  std::map<TrackId, Time> s_prev;
  std::vector<std::pair<Time, TrackId>> confirms;
  for (const TrackSpec& t : tracks) confirms.emplace_back(t.t_conf, t.id);
  std::sort(confirms.begin(), confirms.end());
  auto spec_of = [&](TrackId id) -> const TrackSpec& {
    return *std::find_if(tracks.begin(), tracks.end(), [&](const TrackSpec& t) { return t.id == id; });
  };
  auto request = [&](TrackId id, Time now, const IndJob* basis) {
    const TrackSpec& t = spec_of(id);
    Time r = basis == nullptr ? now : std::max({basis->d, basis->s + basis->c, basis->s + 100000});
    const Time d = r + t.period_us;
    if (s_prev.count(id)) r = std::max(r, s_prev[id] + 100000);
    jobs.push_back({jobs.size() + 1, id, r, d, -1, 1000 * static_cast<Time>(t.k)});
    pending[id] = jobs.size() - 1;
  };
  std::size_t next_conf = 0;
  std::optional<std::size_t> running;
  Time now = 0;
  while (now < t_end) {
    // completion first (its hook has rank 0), then confirmations (rank 2) in TrackId order, then the dispatch
    if (running && jobs[*running].s + jobs[*running].c == now) {
      const IndJob done = jobs[*running];
      running.reset();
      request(done.track, now, &done);
    }
    while (next_conf < confirms.size() && confirms[next_conf].first == now) request(confirms[next_conf++].second, now, nullptr);
    if (!running) {
      std::optional<std::size_t> best;
      for (const auto& [trk, i] : pending) {
        const IndJob& j = jobs[i];
        if (j.r > now || now + j.c > t_end) continue;
        if (!best || std::tie(j.d, j.r, j.id) < std::tie(jobs[*best].d, jobs[*best].r, jobs[*best].id)) best = i;
      }
      if (best) {
        IndJob& j = jobs[*best];
        j.s = now;
        s_prev[j.track] = now;
        pending.erase(j.track);
        running = *best;
      }
    }
    Time nxt = t_end;   // next completion, confirmation or release
    if (next_conf < confirms.size()) nxt = std::min(nxt, confirms[next_conf].first);
    if (running) nxt = std::min(nxt, jobs[*running].s + jobs[*running].c);
    for (const auto& [trk, i] : pending)
      if (jobs[i].r > now) nxt = std::min(nxt, jobs[i].r);
    now = nxt;
  }
  return jobs;
}
}  // namespace

TEST_CASE("REQ-RRM-011: dispatcher timeline equals an independent NP-EDF on random task sets", "[rrm]") {
  // The 500 task sets of the REQ-RRM-011 acceptance text.
  sim::rng::Stream rs(sim::rng::derive_key(20261111, 0, sim::rng::Purpose::Test, 811, 0));
  for (int set = 0; set < 500; ++set) {
    INFO("task set " << set);
    RunSpec s = default_spec(2000000);
    const int n = static_cast<int>(rs.uniform_int(1, 30));
    for (int i = 1; i <= n; ++i) {
      s.tracks.push_back({.id = static_cast<TrackId>(i), .t_conf = 1000 * rs.uniform_int(0, 50),
                          .period_us = 100000 + 10000 * rs.uniform_int(0, 40), .k = static_cast<int>(rs.uniform_int(1, 5))});
    }
    Harness h(s);
    h.run();
    const std::vector<IndJob> ref = independent_npedf(s.tracks, 2000000);
    REQUIRE(h.rrm().jobs().size() >= ref.size() - 1);
    std::size_t compared = 0;
    for (const IndJob& j : ref) {
      if (j.s < 0) continue;
      const JobRecord& g = h.job(j.id);
      CHECK(g.track == j.track);
      CHECK(g.release_us == j.r);
      CHECK(g.deadline_us == j.d);
      CHECK(g.start_us == j.s);
      ++compared;
    }
    CHECK(compared > 0);
  }
}

TEST_CASE("TV-RRM-018 first periodic job right after confirmation (EQ-08-014)", "[rrm][tv][TST-RRM-009]") {
  RunSpec s = default_spec(2000000);
  s.tracks = {{.id = 1, .t_conf = 1002000, .period_us = 250000, .k = 1, .s_prev = 1000000}};
  Harness h(s);
  h.run();
  check_jobs(h,
             {{1, 1250000, 1250000, 1500000, 1250000, 1251000, JS::DONE},
              {2, 1500000, 1500000, 1750000, 1500000, 1501000, JS::DONE},
              {3, 1750000, 1750000, 2000000, 1750000, 1751000, JS::DONE}},
             4);
  CHECK(h.count("CLAMP_MIN_REVISIT") == 0);
}

TEST_CASE("SCHEDULED search after a busy antenna delays a cell", "[rrm][tv][REQ-RRM-026]") {
  for (Time phase : {100, 600}) {
    CAPTURE(phase);
    RunSpec s = default_spec(8500);
    s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 4500, .dwells_per_frame = 1,
                    .phase_us = phase};
    s.tracks = {{.id = 1, .t_conf = 0, .period_us = 100000, .k = 5}};
    Harness h(s);
    h.run();
    REQUIRE(h.job(1).end_us == 5000);
    std::vector<const JobRecord*> searches;
    for (JobId id = 1; id <= h.rrm().jobs().size(); ++id)
      if (h.job(id).kind == pl::JobKind::SEARCH) searches.push_back(&h.job(id));
    REQUIRE(searches.size() >= 2);
    const auto& first = *searches[0];
    const auto& next = *searches[1];
    CHECK(first.release_us == phase);
    CHECK(first.deadline_us == phase + 4500);
    CHECK(first.expiry_us == kNoTime);
    CHECK(first.state == JS::DONE);
    CHECK(first.start_us == 5000);
    CHECK(first.end_us == 6000);
    CHECK(next.release_us == 6000);
    CHECK(next.deadline_us == 10500);
    CHECK(next.start_us == 6000);
    CHECK(next.expiry_us == kNoTime);
    CHECK(h.count("JOB_DISCARD") == 0);
  }
}

TEST_CASE("TV-RRM-006 SCHEDULED search, one cell task per cell with the frame as deadline (EQ-08-024)", "[rrm][tv]") {
  auto spec = [](std::int64_t n_s, Time t_end) {
    RunSpec s = default_spec(t_end);
    s.rrm.search = {.variant = rrm::SearchVariant::SCHEDULED, .frame_us = 1000000, .dwells_per_frame = n_s,
                    .phase_us = 0};
    return s;
  };
  struct S { JobId id; std::int32_t cell; Time r, d, st, f; };
  auto check_search = [](const Harness& h, const std::vector<S>& rows) {
    for (const S& w : rows) {
      INFO("JobId " << w.id);
      const JobRecord& j = h.job(w.id);
      CHECK(j.kind == pl::JobKind::SEARCH);
      if (w.cell >= 0) CHECK(j.search_cell == w.cell);
      CHECK(j.release_us == w.r);
      CHECK(j.deadline_us == w.d);
      CHECK(j.start_us == w.st);
      CHECK(j.end_us == w.f);
    }
  };
  SECTION("case 1") {
    RunSpec s = spec(4, 1100000);
    s.tracks = {{.id = 1, .t_conf = 0, .period_us = 100000, .k = 1}};
    Harness h(s);
    h.run();
    check_search(h, {{2, 0, 0, 1000000, 1000, 2000}, {3, 1, 250000, 1250000, 250000, 251000},
                     {4, 2, 500000, 1500000, 501000, 502000}, {5, 3, 750000, 1750000, 750000, 751000},
                     {7, 0, 1000000, 2000000, 1001000, 1002000}});
    for (JobId id : {10, 14, 17}) {
      CHECK(h.job(id).kind == pl::JobKind::SEARCH);
      CHECK(h.job(id).start_us == kNoTime);
    }
    CHECK(h.job(10).release_us == 1250000);
    CHECK(h.job(14).release_us == 1500000);
    CHECK(h.job(17).release_us == 1750000);
    std::vector<Time> track_starts;
    for (JobId id = 1; id <= h.rrm().jobs().size(); ++id)
      if (h.job(id).kind == pl::JobKind::TRACK && h.job(id).start_us != kNoTime) track_starts.push_back(h.job(id).start_us);
    REQUIRE(track_starts.size() == 11);
    for (std::size_t i = 0; i < 11; ++i) CHECK(track_starts[i] == static_cast<Time>(100000 * i));
    CHECK(h.rrm().rho_search() == Catch::Approx(0.004).epsilon(1e-15));
  }
  SECTION("case 2") {
    RunSpec s = spec(100, 60000);
    for (TrackId i = 1; i <= 3; ++i) s.tracks.push_back({.id = i, .t_conf = 0, .period_us = 100000, .k = 5});
    Harness h(s);
    h.run();
    for (JobId id = 1; id <= 3; ++id) {
      CHECK(h.job(id).kind == pl::JobKind::TRACK);
      CHECK(h.job(id).start_us == static_cast<Time>(5000 * (id - 1)));
    }
    check_search(h, {{4, 0, 0, 1000000, 15000, 16000}, {5, 1, 10000, 1010000, 16000, 17000},
                     {6, 2, 20000, 1020000, 20000, 21000}, {7, 3, 30000, 1030000, 30000, 31000},
                     {8, 4, 40000, 1040000, 40000, 41000}, {9, 5, 50000, 1050000, 50000, 51000}});
    std::vector<Time> next;
    for (JobId id = 104; id <= 106; ++id) next.push_back(h.job(id).release_us);
    CHECK(next == std::vector<Time>{100000, 105000, 110000});
    const sim::plugin::OccupancyUs o = h.rrm().occupancy(60000);
    CHECK(o.track_us == 15000);
    CHECK(o.search_us == 6000);
    CHECK(o.idle_us == 39000);
  }
  SECTION("search looks occupy beam time only: no dwell command (8.8.1, Algorithm 8.5)") {
    RunSpec s = spec(4, 1100000);
    Harness h(s);
    h.run();
    CHECK(h.dwells.empty());
    CHECK(h.count("LOOK_START") == 5);   // the 4 cells and cell 0 again at 1 000 000
    CHECK(h.pointing_aims.empty());      // no pointing and no check before pointing for a search look
  }
}
