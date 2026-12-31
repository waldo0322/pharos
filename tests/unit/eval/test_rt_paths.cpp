// SPDX-License-Identifier: MIT
// tests/unit/eval/test_rt_paths.cpp: rt_metrics on hand-made job records with jobs left at the run end, a stop and a
// reserved block that straddle T_end, and an independent reconstruction of U_nom (CH11 EQ-11-029 - EQ-11-032,
// EQ-11-041, EQ-11-057); the interval helpers of EQ-11-030.

#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "eval/realtime.hpp"
#include "eval/rt_metrics.hpp"
#include "eval/summary.hpp"

using namespace sim;
using namespace sim::eval;
namespace rec = sim::core::records;
using plugin::JobKind;
using plugin::JobState;
using plugin::ReleaseMode;

namespace {

constexpr Time kTEnd = 1'000'000;

core::JobRecordView job(JobId id, JobKind kind, TrackId c, Time req, Time rr, Time r, Time dreq, Time d, Time s, Time f,
                        int k, JobState st, rec::JobEndCause cause, Time t_state, ReleaseMode mode) {
  core::JobRecordView j{};
  j.job_id = id;
  j.kind = kind;
  j.track_id = c;
  j.request_us = req;
  j.release_req_us = rr;
  j.release_us = r;
  j.deadline_req_us = dreq;
  j.deadline_us = d;
  j.start_us = s;
  j.end_us = f;
  j.k = static_cast<std::int8_t>(k);
  j.dwell_us = 1000;
  j.state = st;
  j.end_cause = cause;
  j.t_state_us = t_state;
  j.clamped = r != rr;
  j.mode = mode;
  return j;
}

const RtMetric& metric(const RtValues& v, std::uint32_t e) {
  for (const RtMetric& m : v.metrics)
    if (m.e == e) return m;
  FAIL("metric " << e);
  return v.metrics.front();
}

bool same_bits(double a, double b) { return std::memcmp(&a, &b, sizeof a) == 0; }

std::vector<core::JobRecordView> jobs() {
  const Time N = plugin::kNoTime;
  const rec::JobEndCause NONE = rec::JobEndCause::NONE;
  std::vector<core::JobRecordView> v;
  v.push_back(job(1, JobKind::INIT, 2, 10'000, 20'000, 20'000, 120'000, 120'000, 20'000, 21'000, 1, JobState::DONE, NONE, 21'000, ReleaseMode::EXPLICIT));
  v.push_back(job(2, JobKind::CONFIRM, 2, 21'000, 40'000, 40'000, 140'000, 140'000, 40'000, 41'000, 1, JobState::DONE, NONE, 41'000, ReleaseMode::EXPLICIT));
  v.push_back(job(3, JobKind::TRACK, 1, 0, 100'000, 100'000, 100'500, 200'000, 100'000, 101'000, 1, JobState::DONE, NONE, 101'000, ReleaseMode::PERIODIC));
  v.push_back(job(4, JobKind::TRACK, 2, 50'000, 150'000, 150'000, 250'000, 250'000, 150'000, 152'000, 2, JobState::DONE, NONE, 152'000, ReleaseMode::EXPLICIT));
  v.push_back(job(5, JobKind::TRACK, 1, 101'000, 300'000, 300'000, 400'000, 450'000, 449'500, 450'500, 1, JobState::DONE, NONE, 450'500, ReleaseMode::PERIODIC));
  v.push_back(job(6, JobKind::TRACK, 2, 152'000, 350'000, 360'000, 450'000, 450'000, N, N, 1, JobState::DISCARDED, rec::JobEndCause::EXPIRY, 450'001, ReleaseMode::PERIODIC));
  v.push_back(job(7, JobKind::TRACK, 2, 450'001, 500'000, 500'000, 600'000, 600'000, N, N, 1, JobState::CANCELLED, rec::JobEndCause::TRACK_END, 600'000, ReleaseMode::PERIODIC));
  v.push_back(job(8, JobKind::TRACK, 1, 450'500, 700'000, 700'000, 800'000, 800'000, N, N, 1, JobState::CANCELLED, rec::JobEndCause::PLUGIN, 650'000, ReleaseMode::PERIODIC));
  v.push_back(job(9, JobKind::TRACK, 1, 650'000, 700'000, 700'000, 760'000, 760'000, 700'000, 703'000, 3, JobState::DONE, NONE, 703'000, ReleaseMode::EXPLICIT));
  v.push_back(job(10, JobKind::TRACK, 1, 703'000, 900'000, 900'000, 990'000, 990'000, N, N, 1, JobState::RELEASED, rec::JobEndCause::SCENARIO_END, kTEnd, ReleaseMode::PERIODIC));
  v.push_back(job(11, JobKind::TRACK, 1, 950'000, 995'000, 995'000, 1'290'000, 1'290'000, N, N, 1, JobState::PENDING, rec::JobEndCause::SCENARIO_END, kTEnd, ReleaseMode::EXPLICIT));
  v.push_back(job(12, JobKind::SEARCH, 0, 700'000, 800'000, 800'000, 900'000, 900'000, 800'000, 805'000, 5, JobState::DONE, NONE, 805'000, ReleaseMode::PERIODIC));
  v.push_back(job(13, JobKind::SEARCH, 0, 805'000, 900'000, 900'000, 950'000, 950'000, N, N, 5, JobState::DISCARDED, rec::JobEndCause::EXPIRY, 950'001, ReleaseMode::PERIODIC));
  return v;
}

}  // namespace

TEST_CASE("rt_metrics on hand-made job records, with jobs and intervals at the run end", "[EVL][rt]") {
  const std::vector<core::JobRecordView> js = jobs();
  const std::vector<StopSpan> stops = {{core::StopKind::DECISION, 500'000, 502'000},
                                       {core::StopKind::DECISION, 990'000, 1'010'000}};   // straddles T_end
  const std::vector<BlockSpan> blocks = {{0, 0, 5'000}, {1, 998'000, 1'003'000}};          // the last straddles T_end
  const std::vector<ClampRec> clamps = {{1, 15'000, 20'000}, {6, 350'000, 360'000}};
  const std::vector<Time> post1 = {100'500, 300'500, 700'500};
  const std::vector<Time> post2 = {150'500};
  const std::vector<Time> post3 = {};
  const std::vector<TrackSpan> tracks = {{1, 0, false, std::nullopt, post1},
                                         {2, 50'000, false, std::optional<Time>(600'000), post2},
                                         {3, 200'000, true, std::optional<Time>(200'000), post3}};
  const std::vector<double> q = {0.5, 0.95, 0.99};
  const double rho_s = 0.1;
  const RtValues v = rt_metrics(js, stops, blocks, clamps, tracks, RtParams{0, rho_s, q}, kTEnd);

  // EQ-11-029: J^DL = DONE {3, 4, 5, 9} + unexecuted past their deadline {6, 10}; misses {5 (late), 6, 10}.
  CHECK(metric(v, 27).a == 3.0);
  CHECK(metric(v, 27).b == 6.0);
  const std::vector<double> late = {-99'000.0, -98'000.0, -57'000.0, 500.0};
  CHECK(metric(v, 28).samples == late);
  CHECK(metric(v, 31).samples == late);
  CHECK(quantile_nearest_rank(late, 0.5) == -98'000.0);
  CHECK(quantile_nearest_rank(late, 0.95) == 500.0);
  CHECK(metric(v, 69).samples == std::vector<double>{500.0});
  // EQ-11-057: d_req misses {3, 5, 6, 10} of J^DL,req (6 jobs); postponed {3, 5}; plug-in cancel before deadline {8};
  // EXPLICIT jobs {4, 9, 11}, off the implicit rule {4, 9}.
  CHECK(metric(v, 83).a == 4.0);
  CHECK(metric(v, 83).b == 6.0);
  CHECK(metric(v, 84).a == 2.0);
  CHECK(metric(v, 84).b == 9.0);
  CHECK(metric(v, 85).a == 1.0);
  CHECK(metric(v, 85).b == 9.0);
  CHECK(metric(v, 86).a == 2.0);
  CHECK(metric(v, 86).b == 9.0);
  // EQ-11-029 over the SEARCH jobs (metric 87): J^DL = {12 (DONE in time), 13 (discarded after its deadline)}.
  CHECK(metric(v, 87).form == rec::Form::RATIO);
  CHECK(metric(v, 87).a == 1.0);
  CHECK(metric(v, 87).b == 2.0);
  CHECK(metric(v, 87).defined);
  CHECK(metric(v, 44).a == 1.0);   // clamp records of TRACK jobs
  CHECK(metric(v, 44).b == 9.0);
  // EQ-11-031: look time per kind, reserved and overhead clipped at T_end.
  CHECK(same_bits(metric(v, 36).y, 7000.0 / 1e6));
  CHECK(same_bits(metric(v, 37).y, 2000.0 / 1e6));
  CHECK(same_bits(metric(v, 38).y, 5000.0 / 1e6));
  CHECK(same_bits(metric(v, 39).y, 7000.0 / 1e6));    // 5 000 + 2 000 of [998 000, 1 003 000)
  CHECK(same_bits(metric(v, 40).y, 12000.0 / 1e6));   // 2 000 + 10 000 of [990 000, 1 010 000)
  CHECK(same_bits(metric(v, 41).y, 967000.0 / 1e6));
  // EQ-11-030 over every confirmed track that L3 accepted.
  CHECK(metric(v, 76).a == 600'000.0);
  CHECK(metric(v, 76).b == 2.0);
  CHECK(metric(v, 77).samples == std::vector<double>{250'500.0, 349'500.0});
  CHECK(same_bits(metric(v, 78).a, 149'500.0 * 149'500.0 + 149'500.0 * 149'500.0));
  CHECK(metric(v, 78).b == 2.0);
  CHECK(metric(v, 79).a == 849'500.0);   // g_1 = 400 000, g_2 = 449 500
  CHECK(metric(v, 79).b == 2.0);
  // Count rows (CH12 12.6.4 order) and side values.
  const std::int64_t counts[18] = {4, 1, 1, 1, 1, 0, 0, 1, 2, 0, 0, 0, 2, 0, 0, 0, 2, 2};
  REQUIRE(v.counts.size() == 18);
  for (int k = 0; k < 18; ++k) {
    CAPTURE(k);
    CHECK(v.counts[static_cast<std::size_t>(k)].value == counts[k]);
  }
  REQUIRE(v.side.size() == 4);
  CHECK(v.side[0].value == 1);        // late executed
  CHECK(v.side[1].value == 2);        // unexecuted past the deadline
  CHECK(v.side[2].value == 3);        // EXPLICIT TRACK jobs
  CHECK(v.side[3].value == 12'000);   // DECISION stop time: 2 000 + 10 000 of [990 000, 1 010 000)

  // EQ-11-032 reconstructed independently: U(t) rebuilt at every candidate point from rho_s, tracks in TrackId order;
  // integral of value x length over the intervals between value changes, in time order; one division (metric 42 =
  // 0.11741893596986816).
  struct Piece { Time a, b; double u; };
  const auto share = [](Time c, Time d, Time rr) { return static_cast<double>(c) / static_cast<double>(std::max(d - rr, c)); };
  const double s3 = share(1000, 200'000, 100'000), s5 = share(1000, 450'000, 300'000), s8 = share(1000, 800'000, 700'000);
  const double s9 = share(3000, 760'000, 700'000), s10 = share(1000, 990'000, 900'000), s11 = share(1000, 1'290'000, 995'000);
  const double s4 = share(2000, 250'000, 150'000), s6 = share(1000, 450'000, 350'000), s7 = share(1000, 600'000, 500'000);
  const std::vector<Piece> pieces = {
      {0, 50'000, rho_s + s3},               {50'000, 101'000, (rho_s + s3) + s4},  {101'000, 152'000, (rho_s + s5) + s4},
      {152'000, 450'001, (rho_s + s5) + s6}, {450'001, 450'500, (rho_s + s5) + s7}, {450'500, 600'000, (rho_s + s8) + s7},
      {600'000, 650'000, rho_s + s8},        {650'000, 703'000, rho_s + s9},        {703'000, 950'000, rho_s + s10},
      {950'000, 1'000'000, rho_s + s11}};
  double merged = 0.0;
  for (std::size_t k = 0; k < pieces.size();) {
    std::size_t m = k;
    while (m + 1 < pieces.size() && pieces[m + 1].u == pieces[k].u) ++m;
    merged = merged + pieces[k].u * static_cast<double>(pieces[m].b - pieces[k].a);
    k = m + 1;
  }
  merged = merged / 1e6;
  CHECK(same_bits(metric(v, 42).y, merged));
  CHECK(same_bits(metric(v, 42).y, 0.11741893596986816));
  CHECK(same_bits(metric(v, 43).y, rho_s + s11));
  std::size_t n_steps = 0;
  for (std::size_t k = 0; k < pieces.size(); ++k)
    if (k == 0 || pieces[k].u != pieces[k - 1].u) ++n_steps;
  CHECK(v.u_nom_steps.size() == n_steps);
}

TEST_CASE("count rows carry the group of their CH12 12.6.4 row; summary.csv has the same rows",
          "[EVL][rt]") {
  const std::vector<core::JobRecordView> js = jobs();
  const std::vector<StopSpan> stops = {{core::StopKind::DECISION, 500'000, 502'000}};
  const std::vector<ClampRec> clamps = {{1, 15'000, 20'000}};
  const std::vector<double> q = {0.5};
  const RtValues v = rt_metrics(js, stops, {}, clamps, {}, RtParams{0, 0.1, q}, kTEnd);
  const char* kinds[4] = {"KIND_TRACK", "KIND_INIT", "KIND_CONFIRM", "KIND_SEARCH"};
  std::vector<std::pair<std::string_view, std::string_view>> want;
  for (const char* name : {"N_LOOKS", "N_JOBS_DISCARDED", "N_JOBS_CANCELLED", "N_JOBS_UNSERVED"})
    for (const char* kind : kinds) want.emplace_back(name, kind);
  want.emplace_back("N_CLAMP", "ALL");
  want.emplace_back("N_STOPS", "DECISION");
  REQUIRE(v.counts.size() == want.size());
  for (std::size_t k = 0; k < want.size(); ++k) {
    CAPTURE(k);
    CHECK(v.counts[k].name == want[k].first);
    CHECK(v.counts[k].group == want[k].second);
  }
  for (const RtCount& s : v.side) CHECK(s.group == "ALL");
  // Every count row of RtValues is the summary.csv row of the same token and group, with the same value.
  EvaluatorConfig cfg{};
  cfg.t_end_us = kTEnd;
  const SummaryOut s = build_summary(std::span<const TargetResult>{}, v, RunTotals{}, cfg);
  std::size_t matched = 0;
  for (const RtCount& c : v.counts) {
    CAPTURE(c.name, c.group);
    std::size_t found = 0;
    for (std::size_t k = 0; k < s.rows.size(); ++k) {
      if (s.rows[k].e != 0 || s.rows[k].metric != c.name || s.rows[k].group != c.group) continue;
      ++found;
      CHECK(s.value[k] == std::optional<double>(static_cast<double>(c.value)));
    }
    CHECK(found == 1);
    matched += found;
  }
  CHECK(matched == v.counts.size());
}

TEST_CASE("EQ-11-041 nearest-rank quantile: std::ceil(p * n) in binary64", "[EVL][rt]") {
  std::vector<double> v(100);
  for (int k = 0; k < 100; ++k) v[static_cast<std::size_t>(k)] = k + 1;
  CHECK(quantile_nearest_rank(v, 0.07) == 8.0);   // the spec's example: one above the mathematical rank
  CHECK(quantile_nearest_rank(v, 0.0) == 1.0);
  CHECK(quantile_nearest_rank(v, 1.0) == 100.0);
  CHECK(quantile_nearest_rank(v, 0.5) == 50.0);
  CHECK(quantile_nearest_rank(v, 0.95) == 95.0);
  CHECK(quantile_nearest_rank(v, 0.99) == 99.0);
  CHECK(std::isnan(quantile_nearest_rank(std::vector<double>{}, 0.5)));
}

TEST_CASE("EQ-11-030 helpers: pairs by the first start, update gap ends", "[EVL][rt]") {
  // Pairs whose first start lies in [lo, hi); the second may lie outside (TV-EVL-022 rule).
  const std::vector<LookTime> looks = {{100, 100}, {300, 250}, {700, 650}, {1500, 1000}};
  IntervalAccum a;
  a.add_track(looks, 300, 701);
  CHECK(a.count() == 2);
  CHECK(a.sum_us() == 400 + 800);
  CHECK(a.max_us() == 800);
  // g_c: first element, posts strictly inside, last element.
  const std::vector<Time> posts = {50, 100, 400, 900, 1000, 1200};
  CHECK(max_update_gap(100, posts, 1000) == 500);
  CHECK(max_update_gap(100, posts, 100) == 0);
  CHECK(max_update_gap(0, std::vector<Time>{}, 777) == 777);
}
