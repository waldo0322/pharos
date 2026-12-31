// SPDX-License-Identifier: MIT
// tests/unit/eval/test_rt_metrics.cpp: TV-EVL-015, TV-EVL-018, TV-EVL-022, TV-EVL-024, TV-EVL-026 (CH11 11.13.1) on
// rt_metrics and the interval helpers of MDL-EVL-RT-v1; the SEARCH deadline-miss ratio of metric 87 (EQ-11-029).

#include <cmath>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "eval/realtime.hpp"
#include "eval/rt_metrics.hpp"

using Catch::Matchers::WithinRel;
using namespace sim;
using namespace sim::eval;
using plugin::JobKind;
using plugin::JobState;
namespace rec = sim::core::records;

namespace {

struct J {
  JobId id;
  JobKind kind;
  TrackId track;
  Time req, rel, dl, start, end;
  int k = 1;
  JobState st = JobState::DONE;
  Time t_state = -1;                                     // -1: end
  Time dl_req = -1;                                      // -1: dl
  rec::JobEndCause cause = rec::JobEndCause::NONE;
  plugin::ReleaseMode mode = plugin::ReleaseMode::PERIODIC;
  Time rel_req = -1;                                     // -1: rel
  Time dwell = 1000;                                     // length of one dwell
};

core::JobRecordView make(const J& j) {
  core::JobRecordView v{};
  v.job_id = j.id;
  v.kind = j.kind;
  v.track_id = j.track;
  v.request_us = j.req;
  v.release_req_us = j.rel_req >= 0 ? j.rel_req : j.rel;
  v.release_us = j.rel;
  v.deadline_req_us = j.dl_req >= 0 ? j.dl_req : j.dl;
  v.deadline_us = j.dl;
  v.start_us = j.start;
  v.end_us = j.end;
  v.k = static_cast<std::int8_t>(j.k);
  v.dwell_us = j.dwell;
  for (int i = 0; i < j.k; ++i) v.waveform[i] = 8;
  v.state = j.st;
  v.end_cause = j.cause;
  v.t_state_us = j.t_state >= 0 ? j.t_state : j.end;
  v.clamped = false;
  v.mode = j.mode;
  return v;
}

const RtMetric& metric(const RtValues& v, std::uint32_t e) {
  for (const RtMetric& m : v.metrics)
    if (m.e == e) return m;
  FAIL("metric " << e << " missing");
  return v.metrics.front();
}

std::int64_t side(const RtValues& v, std::string_view name) {
  for (const RtCount& c : v.side)
    if (c.name == name) return c.value;
  return -1;
}

const std::vector<double> kQ = {0.5, 0.95, 0.99};

}  // namespace

TEST_CASE("TV-EVL-015 real-time and resource metrics", "[TV][EVL][rt]") {
  const std::vector<core::JobRecordView> jobs = {
      make({1, JobKind::TRACK, 1, 0, 0, 250'000, 0, 1'000, 1}),
      make({2, JobKind::TRACK, 2, 0, 0, 500'000, 1'000, 3'000, 2}),
      make({3, JobKind::TRACK, 1, 1'000, 250'000, 500'000, 250'000, 251'000, 1}),
      make({4, JobKind::TRACK, 2, 3'000, 500'000, 1'250'000, 505'000, 507'000, 2}),
      make({5, JobKind::TRACK, 1, 251'000, 500'000, 750'000, 749'500, 750'500, 1}),
      make({6, JobKind::SEARCH, 0, 600'000, 600'000, 700'000, 600'000, 601'000, 1}),
      make({7, JobKind::TRACK, 1, 750'500, 849'500, 1'099'500, 1'099'200, 1'100'200, 1}),
      make({8, JobKind::INIT, 3, 900'000, 900'000, 1'100'000, 900'000, 902'000, 2}),
  };
  const std::vector<TrackSpan> tracks = {{1, 0, false, std::nullopt, {}}, {2, 0, false, std::nullopt, {}}};
  const RtParams prm{0, 0.01, kQ};
  const RtValues v = rt_metrics(jobs, {}, {}, {}, tracks, prm, 1'200'000);

  const RtMetric& m27 = metric(v, 27);   // 2 misses among 6 TRACK jobs, both executed late
  CHECK(m27.a == 2.0);
  CHECK(m27.b == 6.0);
  CHECK(side(v, "DEADLINE_MISS_EXECUTED") == 2);
  CHECK(side(v, "DEADLINE_MISS_UNEXECUTED") == 0);
  const std::vector<double> lat = {-743'000, -497'000, -249'000, -249'000, 500, 700};
  CHECK(metric(v, 28).samples == lat);
  CHECK(quantile_nearest_rank(metric(v, 28).samples, 0.5) == -249'000);
  CHECK(quantile_nearest_rank(metric(v, 29).samples, 0.95) == 700);
  CHECK(quantile_nearest_rank(metric(v, 30).samples, 0.99) == 700);
  CHECK(quantile_nearest_rank(metric(v, 31).samples, 1.0) == 700);
  CHECK(metric(v, 69).samples == std::vector<double>{700});   // the run maximum (metrics 69, 70)

  CHECK_THAT(metric(v, 36).y, WithinRel(1.0 / 150.0, 1e-12));
  CHECK_THAT(metric(v, 37).y, WithinRel(1.0 / 600.0, 1e-12));
  CHECK_THAT(metric(v, 38).y, WithinRel(1.0 / 1200.0, 1e-12));
  CHECK(metric(v, 39).y == 0.0);
  CHECK(metric(v, 40).y == 0.0);
  CHECK_THAT(metric(v, 41).y, WithinRel(1189.0 / 1200.0, 1e-12));
  CHECK_THAT(metric(v, 42).y, WithinRel(1667.0 / 100000.0, 1e-12));
  CHECK_THAT(metric(v, 43).y, WithinRel(1.0 / 60.0, 1e-12));
  REQUIRE(v.u_nom_steps.size() == 2);
  CHECK(v.u_nom_steps[0].first == 0);
  CHECK_THAT(v.u_nom_steps[0].second, WithinRel(9.0 / 500.0, 1e-12));
  CHECK(v.u_nom_steps[1].first == 3'000);
  CHECK_THAT(v.u_nom_steps[1].second, WithinRel(1.0 / 60.0, 1e-12));
  // The step series integrates to metric 42 exactly.
  const double integral = (v.u_nom_steps[0].second * 3000.0 + v.u_nom_steps[1].second * 1197000.0) / 1200000.0;
  CHECK(integral == metric(v, 42).y);

  // Track 1: intervals (250 000, 499 500, 349 700), jitter (0, 249 500, 200); track 2: 504 000, jitter 4 000.
  IntervalAccum t1;
  const std::vector<LookTime> l1 = {{0, 0}, {250'000, 250'000}, {749'500, 500'000}, {1'099'200, 849'500}};
  t1.add_track(l1, 0, 1'200'000);
  CHECK(t1.samples() == std::vector<double>{250'000, 499'500, 349'700});
  CHECK(t1.max_us() == 499'500);
  CHECK(t1.sum_jitter_sq() == 249'500.0 * 249'500.0 + 200.0 * 200.0);
  const RtMetric& m76 = metric(v, 76);
  CHECK(m76.a == 250'000.0 + 499'500.0 + 349'700.0 + 504'000.0);
  CHECK(m76.b == 4.0);
  CHECK(metric(v, 77).samples.back() == 504'000.0);
  CHECK(metric(v, 78).a == 249'500.0 * 249'500.0 + 200.0 * 200.0 + 4'000.0 * 4'000.0);

  // Count rows N_LOOKS by kind TRACK, INIT, CONFIRM, SEARCH.
  REQUIRE(v.counts.size() == 18);
  CHECK(v.counts[0].value == 6);
  CHECK(v.counts[1].value == 1);
  CHECK(v.counts[2].value == 0);
  CHECK(v.counts[3].value == 1);
}

TEST_CASE("Occupancy and nominal utilization take the dwell length of each look (EQ-11-031, EQ-11-032)", "[EVL][rt]") {
  // Switch of 200 us. Antenna times: 1 x 1000 + 200 = 1 200, 2 x 1500 + 200 = 3 200, 3 x 2000 + 200 = 6 200 and a
  // search look of 1 200. Job 5 of track 1 waits at the end of the run with 2 x 1500 + 200 = 3 200.
  constexpr Time kNo = plugin::kNoTime;
  const auto job = [](J j, Time dwell) {
    j.dwell = dwell;
    return make(j);
  };
  const std::vector<core::JobRecordView> jobs = {
      job({1, JobKind::TRACK, 1, 0, 0, 250'000, 0, 1'200, 1}, 1000),
      job({2, JobKind::TRACK, 2, 0, 0, 500'000, 10'000, 13'200, 2}, 1500),
      job({3, JobKind::INIT, 3, 0, 0, 200'000, 20'000, 26'200, 3}, 2000),
      job({4, JobKind::SEARCH, 0, 0, 0, 200'000, 30'000, 31'200, 1}, 1000),
      job({5, JobKind::TRACK, 1, 1'200, 600'000, 1'600'000, kNo, kNo, 2, JobState::PENDING, 1'000'000}, 1500),
  };
  const std::vector<TrackSpan> tracks = {{1, 0, false, std::nullopt, {}}, {2, 0, false, std::nullopt, {}}};
  const RtValues v = rt_metrics(jobs, {}, {}, {}, tracks, RtParams{200, 0.01, kQ}, 1'000'000);
  CHECK_THAT(metric(v, 36).y, WithinRel(4400.0 / 1e6, 1e-12));    // TRACK
  CHECK_THAT(metric(v, 37).y, WithinRel(6200.0 / 1e6, 1e-12));    // INIT and CONFIRM
  CHECK_THAT(metric(v, 38).y, WithinRel(1200.0 / 1e6, 1e-12));    // search
  CHECK_THAT(metric(v, 41).y, WithinRel(988200.0 / 1e6, 1e-12));  // idle
  // Track 1: 1 200 / 250 000, from 1 200 us on 3 200 / 1 000 000. Track 2: 3 200 / 500 000. Search share 0.01.
  CHECK_THAT(metric(v, 43).y, WithinRel(0.01 + 0.0032 + 0.0064, 1e-12));
  CHECK_THAT(metric(v, 42).y, WithinRel(((0.01 + 0.0048 + 0.0064) * 1200.0 + 0.0196 * 998800.0) / 1e6, 1e-12));
}

TEST_CASE("TV-EVL-018 deadline misses of jobs that were not executed", "[TV][EVL][rt]") {
  constexpr Time kNo = plugin::kNoTime;
  constexpr Time kT = 200'000;
  const std::vector<core::JobRecordView> jobs = {
      make({1, JobKind::TRACK, 1, 0, 0, 100'000, 0, 1'000}),
      make({2, JobKind::TRACK, 1, 0, 0, 120'000, kNo, kNo, 1, JobState::DISCARDED, 150'000}),
      make({3, JobKind::TRACK, 1, 0, 0, 100'000, kNo, kNo, 1, JobState::CANCELLED, 50'000}),
      make({4, JobKind::TRACK, 1, 0, 0, 180'000, kNo, kNo, 1, JobState::RELEASED, kT}),
      make({5, JobKind::TRACK, 1, 0, 0, 250'000, kNo, kNo, 1, JobState::PENDING, kT}),
      make({6, JobKind::TRACK, 1, 0, 0, 90'000, kNo, kNo, 1, JobState::CANCELLED, 95'000}),
  };
  const RtValues v = rt_metrics(jobs, {}, {}, {}, {}, RtParams{0, 0.0, kQ}, kT);
  const RtMetric& m = metric(v, 27);   // J^DL = {1, 2, 4, 6}
  CHECK(m.a == 3.0);
  CHECK(m.b == 4.0);
  CHECK(side(v, "DEADLINE_MISS_EXECUTED") == 0);
  CHECK(side(v, "DEADLINE_MISS_UNEXECUTED") == 3);
}

TEST_CASE("metric 87: deadline misses of the SEARCH jobs (EQ-11-029, CH11 11.10.10)", "[EVL][rt]") {
  constexpr Time kNo = plugin::kNoTime;
  constexpr Time kT = 1'000'000;
  using C = rec::JobEndCause;
  SECTION("J^DL of the SEARCH jobs: executed jobs and jobs not executed whose deadline has passed") {
    const std::vector<core::JobRecordView> jobs = {
        make({1, JobKind::SEARCH, 0, 0, 0, 100'000, 85'000, 90'000, 5}),          // in time
        make({2, JobKind::SEARCH, 0, 0, 100'000, 200'000, 196'000, 201'000, 5}),  // 1 000 us late
        make({3, JobKind::SEARCH, 0, 0, 200'000, 300'000, kNo, kNo, 5, JobState::DISCARDED, 300'001, -1, C::EXPIRY}),
        make({4, JobKind::SEARCH, 0, 0, 300'000, 400'000, kNo, kNo, 5, JobState::CANCELLED, 350'000, -1, C::PLUGIN}),
        make({5, JobKind::SEARCH, 0, 0, 800'000, 900'000, kNo, kNo, 5, JobState::RELEASED, kT, -1, C::SCENARIO_END}),
        make({6, JobKind::SEARCH, 0, 0, 990'000, 1'100'000, kNo, kNo, 5, JobState::PENDING, kT, -1, C::SCENARIO_END}),
        make({7, JobKind::TRACK, 1, 0, 0, 100'000, 149'000, 150'000}),            // 50 000 us late
        make({8, JobKind::INIT, 2, 0, 0, 100'000, 160'000, 161'000}),
        make({9, JobKind::SEARCH, 0, 0, 400'000, 500'000, kNo, kNo, 5, JobState::CANCELLED, 600'000, -1, C::PLUGIN}),
    };
    const RtValues v = rt_metrics(jobs, {}, {}, {}, {}, RtParams{0, 0.0, kQ}, kT);
    // In J^DL: 1, 2 (DONE), 3 (min(300 001, T_end) > 300 000), 5 (T_end > 900 000), 9 (600 000 > 500 000). Outside:
    // 4 (cancelled at 350 000 <= 400 000) and 6 (T_end <= 1 100 000). Misses: 2, 3, 5, 9.
    const RtMetric& m = metric(v, 87);
    CHECK(m.form == rec::Form::RATIO);
    CHECK(m.a == 4.0);
    CHECK(m.b == 5.0);
    CHECK(m.defined);
    // The TRACK ratio and the lateness samples hold the TRACK job only (metrics 27 - 31).
    CHECK(metric(v, 27).a == 1.0);
    CHECK(metric(v, 27).b == 1.0);
    CHECK(metric(v, 31).samples == std::vector<double>{50'000.0});
    CHECK(side(v, "DEADLINE_MISS_EXECUTED") == 1);
    CHECK(side(v, "DEADLINE_MISS_UNEXECUTED") == 0);
    CHECK(v.metrics.back().e == 87);   // ascending e: 87 is the last value of rt_metrics (CH11 11.8)
  }
  SECTION("no SEARCH job (no search, or RESERVED search): denominator 0, the value is not defined") {
    const std::vector<core::JobRecordView> jobs = {make({1, JobKind::TRACK, 1, 0, 0, 100'000, 149'000, 150'000})};
    const std::vector<BlockSpan> blocks = {{0, 200'000, 205'000}, {1, 400'000, 405'000}};
    const RtValues v = rt_metrics(jobs, {}, blocks, {}, {}, RtParams{0, 0.01, kQ}, kT);
    const RtMetric& m = metric(v, 87);
    CHECK(m.a == 0.0);
    CHECK(m.b == 0.0);
    CHECK_FALSE(m.defined);
    CHECK(metric(v, 27).b == 1.0);
  }
}

TEST_CASE("TV-EVL-022 revisit intervals, jitter, update gaps and run maxima", "[TV][EVL][rt]") {
  // (start, release) of the executed TRACK looks; the table lists (release, start).
  const std::vector<LookTime> looks = {{1'200'000, 1'200'000},
                                       {1'700'000, 1'700'000},
                                       {2'200'000, 2'200'000},
                                       {5'100'000, 2'700'000},
                                       {5'600'000, 5'600'000}};
  // Metrics 32 - 34: the primary track, pairs whose first start lies in [t_a, t_evt) = [1 000 000, 5 000 000).
  IntervalAccum prim;
  prim.add_track(looks, 1'000'000, 5'000'000);
  CHECK(prim.samples() == std::vector<double>{500'000, 500'000, 2'900'000});
  CHECK(prim.sum_us() == 3'900'000);
  CHECK(prim.count() == 3);
  CHECK(prim.max_us() == 2'900'000);
  CHECK_THAT(std::sqrt(prim.sum_jitter_sq() / 3.0), WithinRel(1385640.6460551019, 1e-12));
  const std::vector<Time> post = {1'200'000, 1'700'000, 2'200'000};
  CHECK(max_update_gap(1'000'000, post, 5'000'000) == 2'800'000);   // metric 35

  // Metrics 76 - 79: every confirmed track, its whole life (rt_metrics).
  std::vector<core::JobRecordView> jobs;
  JobId id = 1;
  for (const LookTime& l : looks)
    jobs.push_back(make({id++, JobKind::TRACK, 1, l.release_us, l.release_us, l.release_us + 500'000, l.start_us,
                         l.start_us + 1'000}));
  const std::vector<TrackSpan> tracks = {{1, 1'000'000, false, Time{6'001'000}, post}};
  const RtValues v = rt_metrics(jobs, {}, {}, {}, tracks, RtParams{0, 0.0, kQ}, 10'000'000);
  CHECK(metric(v, 76).a / metric(v, 76).b == 1'100'000.0);
  CHECK(metric(v, 77).samples.back() == 2'900'000.0);
  CHECK_THAT(std::sqrt(metric(v, 78).a / metric(v, 78).b), WithinRel(1697056.2748477140, 1e-12));
  CHECK(metric(v, 79).a == 3'801'000.0);
  CHECK(metric(v, 79).b == 1.0);

  // Metrics 69 - 72 over three runs: one sample per run (EQ-11-041).
  const std::vector<double> lat_max = {-1'000, 700, 12'000};
  CHECK(quantile_nearest_rank(lat_max, 0.5) == 700);
  CHECK(quantile_nearest_rank(lat_max, 0.95) == 12'000);
  const std::vector<double> int_max = {520'000, 1'000'000, 2'900'000};
  CHECK(quantile_nearest_rank(int_max, 0.5) == 1'000'000);
  CHECK(quantile_nearest_rank(int_max, 0.95) == 2'900'000);
}

TEST_CASE("TV-EVL-024 requested-deadline metrics", "[TV][EVL][rt]") {
  constexpr Time kNo = plugin::kNoTime;
  using C = rec::JobEndCause;
  const std::vector<core::JobRecordView> jobs = {
      make({1, JobKind::TRACK, 1, 0, 0, 100'000, 0, 90'000, 1, JobState::DONE, -1, 100'000}),
      make({2, JobKind::TRACK, 1, 0, 0, 160'000, 0, 130'000, 1, JobState::DONE, -1, 100'000}),
      make({3, JobKind::TRACK, 1, 0, 0, 120'000, kNo, kNo, 1, JobState::CANCELLED, 110'000, 120'000, C::PLUGIN}),
      make({4, JobKind::TRACK, 1, 0, 0, 150'000, kNo, kNo, 1, JobState::CANCELLED, 140'000, 100'000, C::PLUGIN}),
      make({5, JobKind::TRACK, 1, 0, 0, 100'000, 0, 105'000, 1, JobState::DONE, -1, 100'000}),
      make({6, JobKind::TRACK, 1, 0, 0, 100'000, kNo, kNo, 1, JobState::CANCELLED, 60'000, 100'000, C::TRACK_END}),
  };
  const RtValues v = rt_metrics(jobs, {}, {}, {}, {}, RtParams{0, 0.0, kQ}, 200'000);
  CHECK(metric(v, 27).a == 1.0);   // J^DL = {1, 2, 5}
  CHECK(metric(v, 27).b == 3.0);
  CHECK(metric(v, 83).a == 3.0);   // J^DL,req = {1, 2, 4, 5}
  CHECK(metric(v, 83).b == 4.0);
  CHECK(metric(v, 84).a == 2.0);   // jobs 2, 4
  CHECK(metric(v, 84).b == 6.0);
  CHECK(metric(v, 85).a == 2.0);   // jobs 3, 4; job 6 ended with its track
  CHECK(metric(v, 85).b == 6.0);
}

TEST_CASE("TV-EVL-026 requested deadline rule and deadline-based metrics", "[TV][EVL][rt]") {
  constexpr Time kNo = plugin::kNoTime;
  constexpr Time kT = 2'700'000;
  const auto arm = [&](bool b) {
    const Time d2 = b ? 5'500'000 : 1'000'000, d3 = b ? 6'200'000 : 1'700'000, d4 = b ? 7'250'000 : 2'750'000;
    const Time r5 = b ? 7'250'000 : 2'750'000, d5 = b ? 7'750'000 : 3'250'000;
    using M = plugin::ReleaseMode;
    std::vector<core::JobRecordView> jobs = {
        make({1, JobKind::CONFIRM, 1, 0, 0, 100'000, 0, 1'000}),
        make({2, JobKind::TRACK, 1, 1'000, 500'000, d2, 700'000, 701'000, 1, JobState::DONE, -1, -1,
              rec::JobEndCause::NONE, M::EXPLICIT}),
        make({3, JobKind::TRACK, 1, 701'000, 1'200'000, d3, 1'750'000, 1'751'000, 1, JobState::DONE, -1, -1,
              rec::JobEndCause::NONE, M::EXPLICIT}),
        make({4, JobKind::TRACK, 1, 1'751'000, 2'250'000, d4, 2'250'000, 2'251'000, 1, JobState::DONE, -1, -1,
              rec::JobEndCause::NONE, M::EXPLICIT}),
        make({5, JobKind::TRACK, 1, 2'251'000, r5, d5, kNo, kNo, 1, JobState::PENDING, kT, -1,
              rec::JobEndCause::SCENARIO_END, M::PERIODIC}),
    };
    const std::vector<TrackSpan> tracks = {{1, 1'000, false, std::nullopt, {}}};
    return rt_metrics(jobs, {}, {}, {}, tracks, RtParams{0, 0.0, kQ}, kT);
  };
  const RtValues a = arm(false);
  const RtValues b = arm(true);
  for (const RtValues* v : {&a, &b}) {
    CHECK(metric(*v, 27).b == 3.0);   // J^DL = {2, 3, 4}
    CHECK(metric(*v, 84).a == 0.0);
    CHECK(metric(*v, 85).a == 0.0);
    CHECK(metric(*v, 86).b == 4.0);
    CHECK(metric(*v, 76).a / metric(*v, 76).b == 775'000.0);   // Delta^s = (1 050 000, 500 000) in both arms
  }
  CHECK(metric(a, 27).a == 1.0);   // job 3 ends 51 000 us late
  CHECK(metric(a, 83).a == 1.0);
  CHECK(metric(a, 83).b == 3.0);
  CHECK(metric(a, 86).a == 0.0);
  CHECK(metric(b, 27).a == 0.0);
  CHECK(metric(b, 83).a == 0.0);
  CHECK(metric(b, 86).a == 3.0);

  // A CONFIRM look starts at 0 and the look of job 2 at 700 000. With t_sw = 100 their first dwells start at 100 and
  // 700 100. Jobs 2 and 3 ask for a release 500 000 after the look before them.
  const auto departures = [&](Time t_sw, Time r2, Time d2, Time r3, Time d3) {
    using M = plugin::ReleaseMode;
    const std::vector<core::JobRecordView> jobs = {
        make({1, JobKind::CONFIRM, 1, 0, 0, 100'000, 0, 1'000 + t_sw}),
        make({2, JobKind::TRACK, 1, 2'000, r2, d2, 700'000, 701'000 + t_sw, 1, JobState::DONE, -1, -1,
              rec::JobEndCause::NONE, M::EXPLICIT}),
        make({3, JobKind::TRACK, 1, 702'000, r3, d3, 1'300'000, 1'301'000 + t_sw, 1, JobState::DONE, -1, -1,
              rec::JobEndCause::NONE, M::EXPLICIT}),
    };
    const RtValues v = rt_metrics(jobs, {}, {}, {}, {}, RtParams{t_sw, 0.0, kQ}, kT);
    CHECK(metric(v, 86).b == 2.0);
    return metric(v, 86).a;
  };
  CHECK(departures(100, 500'000, 1'000'000, 1'200'000, 1'700'000) == 0.0);   // both from the look start
  CHECK(departures(100, 500'100, 1'000'100, 1'200'100, 1'700'100) == 0.0);   // both from the first dwell
  CHECK(departures(100, 500'100, 1'000'100, 1'200'000, 1'700'000) == 0.0);   // one from each
  CHECK(departures(100, 500'000, 999'950, 1'200'000, 1'700'000) == 1.0);     // 50 below the interval from the start
  CHECK(departures(100, 500'000, 1'000'000, 1'200'100, 1'700'050) == 1.0);   // 50 below the one from the first dwell
  CHECK(departures(100, 500'000, 1'000'100, 1'200'000, 1'699'800) == 2.0);   // one switch time too long, two too short
  CHECK(departures(100, 500'000, 1'000'000, 700'050, 700'000) == 1.0);       // a release before the first dwell
  CHECK(departures(100, 500'000, 1'000'000, 700'100, 700'100) == 1.0);       // at the first dwell: no interval either
  CHECK(departures(0, 500'000, 1'000'000, 1'200'000, 1'700'000) == 0.0);     // without a switch both starts coincide
  CHECK(departures(0, 500'100, 1'000'100, 1'200'100, 1'700'100) == 2.0);
}
