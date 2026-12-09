// SPDX-License-Identifier: MIT
// tests/unit/plugins_l2/test_hpedf.cpp: ALG-HPEDF-v1 (CH09 9.9a) on mock contexts. TV-ALG-019 (TST-ALG-019): cases
// A1, A2, A3 with every p^H, m^H, n^H and pi^H, the five parameter variants, the exhaustive 5 460 working-mode
// sequences with properties (a) - (d) of 9.9a.4, and the counter replay of EQ-09-064. The cases run twice: through
// the ranking functions with the vector's N^H as input, and end to end through select_next, whose N^H counts are
// driven to the vector's values by earlier calls (deferred commit, 9.1.5).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

#include "plugins/hpedf/hpedf.hpp"
#include "unit/plugins_l2/l2_test_util.hpp"

using namespace l2test;
using sim::plugins::hpedf::HpedfParams;
using sim::plugins::hpedf::HpedfPlugin;
using sim::plugins::hpedf::RankEntry;
using K = sim::plugin::JobKind;

namespace {

// One eligible job of a TV-ALG-019 table: the job, the track's consecutive misses and the plug-in's N^H.
struct Row {
  pl::JobView job;
  std::int32_t misses = 0;
  std::int64_t ntrk = 0;
};
struct Want { JobId id; std::int64_t p, m, n, pi; };

Row track_row(JobId id, TrackId track, Time d, Time r, std::int32_t misses, std::int64_t ntrk) {
  return Row{job_view(id, K::TRACK, track, r, d), misses, ntrk};
}
Row host_row(JobId id, K kind, Time d, Time r) { return Row{job_view(id, kind, 0, r, d), 0, 0}; }

std::vector<Row> case_a1() {
  return {track_row(1, 1, 10300000, 9800000, 0, 7),  track_row(2, 2, 10050000, 9550000, 0, 9),
          host_row(3, K::CONFIRM, 10080000, 9980000), track_row(4, 3, 10020000, 9520000, 1, 5),
          host_row(5, K::SEARCH, 10010000, 9010400), track_row(6, 4, 10100000, 9600000, 1, 2)};
}
std::vector<Row> case_a2() {
  std::vector<Row> v{host_row(11, K::SEARCH, 20001000, 19001400), host_row(12, K::CONFIRM, 20004000, 19904000)};
  for (int i = 0; i < 6; ++i) {
    const Time d = 20010000 + 10000 * i;
    v.push_back(track_row(static_cast<JobId>(13 + i), static_cast<TrackId>(21 + i), d, d - 1000000, 0, 12));
  }
  return v;
}
std::vector<Row> case_a3(std::int64_t ntrk41) {
  std::vector<Row> v{track_row(41, 41, 30010000, 29010000, 1, ntrk41), host_row(42, K::CONFIRM, 30020000, 29920000)};
  const std::int32_t misses[] = {1, 2, 1, 3};
  for (int i = 0; i < 4; ++i) {
    const Time d = 30030000 + 10000 * i;
    v.push_back(track_row(static_cast<JobId>(43 + i), static_cast<TrackId>(43 + i), d, d - 1000000, misses[i], 10));
  }
  return v;
}

// The ranking of the vector's inputs through type_priority (EQ-09-061) and rank (EQ-09-062, EQ-09-063).
struct Ranked { std::vector<RankEntry> e; JobId sel; };
Ranked rank_rows(const std::vector<Row>& rows, const HpedfParams& prm) {
  Ranked r;
  for (const Row& w : rows)
    r.e.push_back(RankEntry{.id = w.job.id, .deadline_us = w.job.deadline_us, .release_us = w.job.release_us,
                            .p = HpedfPlugin::type_priority(w.job.kind, w.misses, w.ntrk, prm)});
  std::vector<std::size_t> order;
  r.sel = r.e[HpedfPlugin::rank(r.e, prm.chi, order)].id;
  return r;
}

void check_table(const Ranked& r, const std::vector<Want>& want) {
  REQUIRE(r.e.size() == want.size());
  for (std::size_t i = 0; i < want.size(); ++i) {
    INFO("JobId " << want[i].id);
    CHECK(r.e[i].id == want[i].id);
    CHECK(r.e[i].p == want[i].p);
    CHECK(r.e[i].m == want[i].m);
    CHECK(r.e[i].n == want[i].n);
    CHECK(r.e[i].pi == want[i].pi);
  }
}

Params with(std::initializer_list<std::pair<const char*, std::int64_t>> kv) {
  Params p;
  for (const auto& [k, v] : kv) p.set_int(k, v);
  return p;
}

// End to end: a fresh plug-in whose N^H counts are driven to the rows' values by single-job calls (each pick started
// before the next call), then one select_next over the rows at time t, in the host's ascending-JobId order.
struct EndToEnd {
  std::unique_ptr<HpedfPlugin> p;
  MockSelect ctx;
  std::optional<JobId> sel;
};
EndToEnd run_select(const std::vector<Row>& rows, const Params& params, Time t) {
  EndToEnd e;
  e.p = make_initialized<HpedfPlugin>(sim_reg_hpedf, params);
  std::map<TrackId, std::int64_t> counts;
  for (const Row& w : rows) {
    if (w.job.kind != K::TRACK) continue;
    e.ctx.add_track(w.job.track, w.misses);
    counts[w.job.track] = w.ntrk;
  }
  JobId warm = 100000;
  Time tw = 1000000;
  for (const auto& [track, n] : counts) {
    for (std::int64_t q = 0; q < n; ++q) {
      const pl::JobView j = job_view(warm++, K::TRACK, track, tw - 1000, tw + 100000);
      e.ctx.put_job(j);
      e.ctx.t = tw;
      REQUIRE(e.p->select_next(e.ctx, std::span<const pl::JobView>(&j, 1), tw) == std::optional<JobId>{j.id});
      e.ctx.jobs[j.id].start_us = tw;   // the pick starts before the next call
      tw += 10000;
    }
  }
  std::vector<pl::JobView> eligible;
  for (const Row& w : rows) eligible.push_back(w.job);
  std::sort(eligible.begin(), eligible.end(), [](const pl::JobView& a, const pl::JobView& b) { return a.id < b.id; });
  for (const pl::JobView& j : eligible) e.ctx.put_job(j);
  e.ctx.t = t;
  e.sel = e.p->select_next(e.ctx, eligible, t);
  for (const auto& [track, n] : counts) {
    INFO("track " << track);
    CHECK(e.p->started_looks(track) == std::optional<std::int64_t>{n});   // N^H used by this ranking
  }
  return e;
}

}  // namespace

TEST_CASE("TV-ALG-019 case A1: tie rule (EQ-09-061 - EQ-09-063)", "[policies_l2][tv][hpedf][TST-ALG-019]") {
  const HpedfParams d;
  const Ranked r = rank_rows(case_a1(), d);
  check_table(r, {{1, 2, 1, 2, 1200}, {2, 2, 4, 4, 4000}, {3, 4, 3, 6, 3600},
                  {4, 3, 5, 5, 5000}, {5, 1, 6, 1, 5000}, {6, 2, 2, 3, 2200}});
  CHECK(r.sel == 5);   // JobId 4 and 5 tie at 5000; JobId 5 is earlier in NP-EDF order
  // JobId 6 has a miss but N^H = 2 <= 3: tracking mode.
  CHECK(HpedfPlugin::type_priority(K::TRACK, 1, 2, d) == d.prio_track);
  const EndToEnd e = run_select(case_a1(), Params{}, 10000000);
  CHECK(e.sel == std::optional<JobId>{5});
}

TEST_CASE("TV-ALG-019 case A2: a selection that differs from NP-EDF", "[policies_l2][tv][hpedf][TST-ALG-019]") {
  const Ranked r = rank_rows(case_a2(), HpedfParams{});
  check_table(r, {{11, 1, 8, 1, 6600}, {12, 4, 7, 8, 7200}, {13, 2, 6, 7, 6200}, {14, 2, 5, 6, 5200},
                  {15, 2, 4, 5, 4200}, {16, 2, 3, 4, 3200}, {17, 2, 2, 3, 2200}, {18, 2, 1, 2, 1200}});
  CHECK(r.sel == 12);   // NP-EDF picks 11
  CHECK(run_select(case_a2(), Params{}, 20000000).sel == std::optional<JobId>{12});
}

TEST_CASE("TV-ALG-019 case A3: stability threshold of the miss mode", "[policies_l2][tv][hpedf][TST-ALG-019]") {
  {
    INFO("N^H of track 41 = 3: tracking mode");
    const Ranked r = rank_rows(case_a3(3), HpedfParams{});
    check_table(r, {{41, 2, 6, 1, 5000}, {42, 4, 5, 6, 5200}, {43, 3, 4, 5, 4200},
                    {44, 3, 3, 4, 3200}, {45, 3, 2, 3, 2200}, {46, 3, 1, 2, 1200}});
    CHECK(r.sel == 42);
    CHECK(run_select(case_a3(3), Params{}, 30000000).sel == std::optional<JobId>{42});
  }
  {
    INFO("N^H of track 41 = 4: miss mode");
    const Ranked r = rank_rows(case_a3(4), HpedfParams{});
    check_table(r, {{41, 3, 6, 5, 5800}, {42, 4, 5, 6, 5200}, {43, 3, 4, 4, 4000},
                    {44, 3, 3, 3, 3000}, {45, 3, 2, 2, 2000}, {46, 3, 1, 1, 1000}});
    CHECK(r.sel == 41);
    CHECK(run_select(case_a3(4), Params{}, 30000000).sel == std::optional<JobId>{41});
  }
}

TEST_CASE("TV-ALG-019 parameter variants: chi^H 1000 and 0, N^H_st 0", "[policies_l2][tv][hpedf][TST-ALG-019]") {
  HpedfParams chi1000;
  chi1000.chi = 1000;
  HpedfParams chi0;
  chi0.chi = 0;
  HpedfParams nst0;
  nst0.miss_stable_looks = 0;
  CHECK(rank_rows(case_a1(), chi1000).sel == 5);
  CHECK(rank_rows(case_a1(), chi0).sel == 3);
  CHECK(rank_rows(case_a2(), chi1000).sel == 11);
  CHECK(rank_rows(case_a2(), chi0).sel == 12);
  const Ranked a3 = rank_rows(case_a3(3), nst0);   // the same values as N^H = 4 with N^H_st = 3
  check_table(a3, {{41, 3, 6, 5, 5800}, {42, 4, 5, 6, 5200}, {43, 3, 4, 4, 4000},
                   {44, 3, 3, 3, 3000}, {45, 3, 2, 2, 2000}, {46, 3, 1, 1, 1000}});
  CHECK(a3.sel == 41);
  // The same five through the parameter keys of a plug-in run (alg.hpedf.*, CH09 9.9a.5).
  CHECK(run_select(case_a1(), with({{"k_permille", 1000}}), 10000000).sel == std::optional<JobId>{5});
  CHECK(run_select(case_a1(), with({{"k_permille", 0}}), 10000000).sel == std::optional<JobId>{3});
  CHECK(run_select(case_a2(), with({{"k_permille", 1000}}), 20000000).sel == std::optional<JobId>{11});
  CHECK(run_select(case_a2(), with({{"k_permille", 0}}), 20000000).sel == std::optional<JobId>{12});
  CHECK(run_select(case_a3(3), with({{"miss_stable_looks", 0}}), 30000000).sel == std::optional<JobId>{41});
}

TEST_CASE("TV-ALG-019 exhaustive working-mode sequences N = 1 - 6, properties (a) - (d) of 9.9a.4",
          "[policies_l2][tv][hpedf][TST-ALG-019]") {
  // Job q (0-based) has NP-EDF position q (d = 1 000 000 + q); its working mode is one of the four. Inputs that
  // give the mode: CONFIRM job (4), TRACK job with a miss and N^H = 9 (3), TRACK job without a miss (2), SEARCH (1).
  const HpedfParams d800;
  HpedfParams d1000 = d800;
  d1000.chi = 1000;
  HpedfParams d0 = d800;
  d0.chi = 0;
  std::int64_t cases = 0, diff = 0;
  std::int64_t diff_by_n[7] = {};
  bool uniform_ok = true, chi1000_ok = true, chi0_ok = true;
  std::vector<std::size_t> order;
  for (int n = 1; n <= 6; ++n) {
    std::vector<int> types(static_cast<std::size_t>(n), 1);
    for (;;) {
      ++cases;
      std::vector<RankEntry> base;
      for (int q = 0; q < n; ++q) {
        const int ty = types[static_cast<std::size_t>(q)];
        const K kind = ty == 4 ? K::CONFIRM : (ty == 1 ? K::SEARCH : K::TRACK);
        const std::int32_t misses = ty == 3 ? 1 : 0;
        base.push_back(RankEntry{.id = static_cast<JobId>(q + 1), .deadline_us = 1000000 + q, .release_us = 0,
                                 .p = HpedfPlugin::type_priority(kind, misses, ty == 3 ? 9 : 0, d800)});
        CHECK(base.back().p == ty);
      }
      auto sel = [&](const HpedfParams& prm) {
        std::vector<RankEntry> e = base;
        return e[HpedfPlugin::rank(e, prm.chi, order)].id;
      };
      const JobId s800 = sel(d800);
      if (s800 != 1) {
        ++diff;
        ++diff_by_n[n];
      }
      const bool uniform = std::all_of(types.begin(), types.end(), [&](int x) { return x == types[0]; });
      if (uniform && s800 != 1) uniform_ok = false;   // (a)
      if (sel(d1000) != 1) chi1000_ok = false;        // (b)
      const auto top = std::max_element(types.begin(), types.end());   // first occurrence of the highest mode
      if (sel(d0) != static_cast<JobId>(1 + (top - types.begin()))) chi0_ok = false;   // (c)
      int q = 0;   // next sequence in {1, 2, 3, 4}^n
      while (q < n && types[static_cast<std::size_t>(q)] == 4) types[static_cast<std::size_t>(q++)] = 1;
      if (q == n) break;
      ++types[static_cast<std::size_t>(q)];
    }
  }
  CHECK(cases == 5460);
  CHECK(uniform_ok);
  CHECK(chi1000_ok);
  CHECK(chi0_ok);
  CHECK(diff == 116);   // (d)
  for (int n = 1; n <= 5; ++n) CHECK(diff_by_n[n] == 0);
  CHECK(diff_by_n[6] == 116);
}

TEST_CASE("TV-ALG-019 counter: N^H of track 5 at the seven calls is 0, 1, 2, 2, 2, 3, 4 (EQ-09-064)",
          "[policies_l2][tv][hpedf][TST-ALG-019]") {
  struct Call { Time t; JobId sel; TrackId track; bool started; std::int64_t ntrk5; };
  const Call calls[] = {{1000000, 51, 5, true, 0},  {1400000, 52, 5, true, 1}, {1800000, 53, 5, false, 2},
                        {1830000, 61, 6, true, 2},  {1900000, 53, 5, true, 2}, {2300000, 54, 5, true, 3},
                        {2700000, 55, 5, false, 4}};
  auto replay = [&](const Params& params, std::int32_t misses5, std::optional<pl::JobView> competitor) {
    auto p = make_initialized<HpedfPlugin>(sim_reg_hpedf, params);
    MockSelect ctx;
    ctx.add_track(5, 0);
    ctx.add_track(6, 0);
    std::optional<JobId> last;
    for (std::size_t i = 0; i < std::size(calls); ++i) {
      const Call& c = calls[i];
      INFO("call " << i + 1 << " at " << c.t);
      const bool final_call = i + 1 == std::size(calls);
      if (final_call) ctx.tracks[5].consecutive_misses = misses5;   // the outcome of JobId 54
      const pl::JobView j = job_view(c.sel, K::TRACK, c.track, c.t - 300000, c.t + 200000);
      if (!ctx.jobs.contains(j.id)) ctx.put_job(j);
      std::vector<pl::JobView> eligible{ctx.jobs[j.id]};
      if (final_call && competitor) {
        ctx.add_track(competitor->track, 0);
        ctx.put_job(*competitor);
        eligible.push_back(*competitor);
      }
      ctx.t = c.t;
      last = p->select_next(ctx, eligible, c.t);
      if (!final_call) REQUIRE(last == std::optional<JobId>{c.sel});
      CHECK(p->started_looks(5) == std::optional<std::int64_t>{c.ntrk5});
      if (c.track == 6) CHECK(p->started_looks(6) == std::optional<std::int64_t>{0});
      if (c.started) ctx.jobs[c.sel].start_us = c.t;   // started before the next call (or not: JobId 53 at 1 800 000)
    }
    CHECK(p->started_looks(6) == std::optional<std::int64_t>{1});
    return last;
  };
  // Default parameters: the seven counts.
  (void)replay(Params{}, 0, std::nullopt);
  // The last call: JobId 54 missed, so JobId 55 is of the miss mode (4 > 3). With chi^H = 0 the mode alone decides
  // against a tracking-mode job of track 7 that has the earlier deadline.
  const pl::JobView j70 = job_view(70, K::TRACK, 7, 2400000, 2800000);
  CHECK(replay(with({{"k_permille", 0}}), 1, j70) == std::optional<JobId>{55});
  CHECK(replay(with({{"k_permille", 0}}), 0, j70) == std::optional<JobId>{70});
  CHECK(HpedfPlugin::type_priority(K::TRACK, 1, 4, HpedfParams{}) == 3);
  CHECK(HpedfPlugin::type_priority(K::TRACK, 1, 3, HpedfParams{}) == 2);
}

TEST_CASE("ALG-HPEDF-v1 state: host picks are not counted, deleted tracks forget their count (9.9a.5)",
          "[policies_l2][hpedf]") {
  auto p = make_initialized<HpedfPlugin>(sim_reg_hpedf, Params{});
  MockSelect ctx;
  MockL2 l2;
  ctx.add_track(5, 0);
  const pl::JobView a = job_view(1, K::TRACK, 5, 0, 100000);
  const pl::JobView c = job_view(2, K::CONFIRM, 0, 0, 90000);
  ctx.put_job(a);
  ctx.put_job(c);
  REQUIRE(p->select_next(ctx, std::span<const pl::JobView>(&a, 1), 0) == std::optional<JobId>{1});
  ctx.jobs[1].start_us = 0;
  REQUIRE(p->select_next(ctx, std::span<const pl::JobView>(&c, 1), 2000) == std::optional<JobId>{2});
  CHECK(p->started_looks(5) == std::optional<std::int64_t>{1});
  ctx.jobs[2].start_us = 2000;   // a CONFIRM pick that started: no track count changes
  const pl::JobView b = job_view(3, K::TRACK, 5, 100000, 200000);
  ctx.put_job(b);
  REQUIRE(p->select_next(ctx, std::span<const pl::JobView>(&b, 1), 100000) == std::optional<JobId>{3});
  CHECK(p->started_looks(5) == std::optional<std::int64_t>{1});
  ctx.jobs[3].start_us = 100000;
  // The track ends before the next call: its count and the pending commit go.
  p->on_track_deleted(l2, 5, sim::EndReason::EXISTENCE);
  CHECK_FALSE(p->started_looks(5).has_value());
  ctx.add_track(9, 0);
  const pl::JobView x = job_view(4, K::TRACK, 9, 200000, 300000);
  ctx.put_job(x);
  REQUIRE(p->select_next(ctx, std::span<const pl::JobView>(&x, 1), 200000) == std::optional<JobId>{4});
  CHECK_FALSE(p->started_looks(5).has_value());
  CHECK(p->started_looks(9) == std::optional<std::int64_t>{0});
  // Parameters reach the plug-in; absent keys keep the registry defaults.
  const auto q = make_initialized<HpedfPlugin>(
      sim_reg_hpedf, with({{"k_permille", 650}, {"prio_confirm", 9}, {"prio_miss", 8}, {"prio_track", 7},
                           {"prio_search", 6}, {"miss_stable_looks", 11}}));
  CHECK(q->run_params().chi == 650);
  CHECK(q->run_params().prio_confirm == 9);
  CHECK(q->run_params().prio_miss == 8);
  CHECK(q->run_params().prio_track == 7);
  CHECK(q->run_params().prio_search == 6);
  CHECK(q->run_params().miss_stable_looks == 11);
  CHECK(p->run_params().chi == 800);
  CHECK(p->run_params().miss_stable_looks == 3);
}
