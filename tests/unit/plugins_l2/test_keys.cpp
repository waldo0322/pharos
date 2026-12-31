// SPDX-License-Identifier: MIT
// tests/unit/plugins_l2/test_keys.cpp: the KEY plug-ins ALG-WMDD-v1, ALG-WEDD-v1, ALG-DM-v1 on mock contexts.
// TV-ALG-002 (TST-ALG-007), TV-ALG-020 (TST-ALG-020), the key-tie case of REQ-ALG-004 (TST-ALG-004, also for the
// SELECT plug-in ALG-HPEDF-v1), and the [D] properties of CH09 9.3.2, 9.3.3 and 9.3a.3. Orders are taken with the
// host's own comparison of EQ-08-013 (control/rrm/dispatch.hpp): the plug-in key, then (d, r, JobId).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "control/rrm/dispatch.hpp"
#include "control/rrm/job.hpp"
#include "plugins/dm/dm.hpp"
#include "plugins/hpedf/hpedf.hpp"
#include "plugins/wedd/wedd.hpp"
#include "plugins/wmdd/wmdd.hpp"
#include "unit/plugins_l2/l2_test_util.hpp"

using namespace l2test;
using sim::plugins::dm::DmPlugin;
using sim::plugins::hpedf::HpedfPlugin;
using sim::plugins::wedd::Negative;
using sim::plugins::wedd::WeddPlugin;
using sim::plugins::wmdd::WmddPlugin;
namespace rrm = sim::control::rrm;

namespace {

bool rel_eq(double got, double want, double rel) { return std::fabs(got - want) <= rel * std::fabs(want); }

rrm::JobRecord record_of(const pl::JobView& v) {
  rrm::JobRecord j;
  j.id = v.id;
  j.release_us = v.release_us;
  j.deadline_us = v.deadline_us;
  return j;
}

// The dispatch order the host gives these jobs under an L2 KEY plug-in: ascending (k0, k1, d, r, JobId).
std::vector<JobId> key_order(const pl::IDispatchPolicy& p, const pl::ReadContext& ctx, const std::vector<pl::JobView>& v,
                             Time now) {
  struct K { pl::DispatchKey k; rrm::JobRecord r; };
  std::vector<K> ks;
  for (const pl::JobView& j : v) ks.push_back({p.key(ctx, j, now), record_of(j)});
  std::sort(ks.begin(), ks.end(), [](const K& a, const K& b) { return rrm::key_before(a.k, a.r, b.k, b.r); });
  std::vector<JobId> ids;
  for (const K& k : ks) ids.push_back(k.r.id);
  return ids;
}

std::vector<JobId> npedf_order(const std::vector<pl::JobView>& v) {
  std::vector<rrm::JobRecord> r;
  for (const pl::JobView& j : v) r.push_back(record_of(j));
  std::sort(r.begin(), r.end(), [](const rrm::JobRecord& a, const rrm::JobRecord& b) { return rrm::npedf_before(a, b); });
  std::vector<JobId> ids;
  for (const rrm::JobRecord& j : r) ids.push_back(j.id);
  return ids;
}

double k0(const pl::IDispatchPolicy& p, const pl::JobView& j, Time now) {
  const MockRead ctx;
  const pl::DispatchKey k = p.key(ctx, j, now);
  CHECK(k.k1 == 0.0);   // EQ-09-003: kappa_1 = 0 for all three keys
  return k.k0;
}

// TV-ALG-002 inputs: (C, d, w) at t = 1 000 000; r is not part of the vector and is the same for all four.
std::vector<pl::JobView> tv002_jobs() {
  return {job_view(1, pl::JobKind::TRACK, 1, 900000, 1020000, 1000, 1.0),
          job_view(2, pl::JobKind::TRACK, 2, 900000, 1005000, 2000, 2.0),
          job_view(3, pl::JobKind::TRACK, 3, 900000, 990000, 1000, 1.0),
          job_view(4, pl::JobKind::TRACK, 4, 900000, 995000, 1000, 3.0)};
}

}  // namespace

TEST_CASE("TV-ALG-002 WMDD keys and order (EQ-09-005, TST-ALG-007)", "[policies_l2][tv][wmdd][TST-ALG-007]") {
  const Params none;
  const auto p = make_initialized<WmddPlugin>(sim_reg_wmdd, none);
  const Time t = 1000000;
  const auto jobs = tv002_jobs();
  const double want[] = {20000.0, 2500.0, 1000.0, 1000.0 / 3.0};   // 333.333333... = 1000 / 3
  for (std::size_t i = 0; i < jobs.size(); ++i) {
    INFO("J" << jobs[i].id);
    CHECK(rel_eq(k0(*p, jobs[i], t), want[i], 1e-15));
    CHECK(WmddPlugin::kappa(jobs[i].exec_us, jobs[i].deadline_us, jobs[i].weight, t) == k0(*p, jobs[i], t));
  }
  const MockRead ctx;
  CHECK(key_order(*p, ctx, jobs, t) == std::vector<JobId>{4, 3, 2, 1});
}

TEST_CASE("TV-ALG-002 WEDD keys and order, SIGN-AWARE and PLAIN (EQ-09-006, EQ-09-008, TST-ALG-007)",
          "[policies_l2][tv][wedd][TST-ALG-007]") {
  const Time t = 1000000;
  const auto jobs = tv002_jobs();
  const MockRead ctx;
  {
    INFO("SIGN-AWARE (registry default: key absent)");
    const Params none;
    const auto p = make_initialized<WeddPlugin>(sim_reg_wedd, none);
    CHECK(p->negative() == Negative::SIGN_AWARE);
    const double want[] = {20000.0, 2500.0, -10000.0, -15000.0};
    for (std::size_t i = 0; i < jobs.size(); ++i) CHECK(rel_eq(k0(*p, jobs[i], t), want[i], 1e-15));
    CHECK(key_order(*p, ctx, jobs, t) == std::vector<JobId>{4, 3, 2, 1});
    Params sa;
    sa.set_string("negative", "SIGN-AWARE");
    const auto q = make_initialized<WeddPlugin>(sim_reg_wedd, sa);
    CHECK(q->negative() == Negative::SIGN_AWARE);
    CHECK_FALSE(sa.violated());
  }
  {
    INFO("PLAIN (experimental value)");
    Params plain;
    plain.set_string("negative", "PLAIN");
    const auto p = make_initialized<WeddPlugin>(sim_reg_wedd, plain);
    CHECK(p->negative() == Negative::PLAIN);
    CHECK_FALSE(plain.violated());
    // J4: -1666.666666... = -5000 / 3 in the vector; the one division of 9.3.2 gives the binary64 of -5000/3.
    const double want[] = {20000.0, 2500.0, -10000.0, -5000.0 / 3.0};
    for (std::size_t i = 0; i < jobs.size(); ++i) {
      INFO("J" << jobs[i].id);
      CHECK(rel_eq(k0(*p, jobs[i], t), want[i], 1e-15));
      CHECK(WeddPlugin::kappa(jobs[i].deadline_us, jobs[i].weight, t, Negative::PLAIN) == k0(*p, jobs[i], t));
    }
    CHECK(key_order(*p, ctx, jobs, t) == std::vector<JobId>{3, 4, 2, 1});
  }
  CHECK(npedf_order(jobs) == std::vector<JobId>{3, 4, 2, 1});   // EDF row of the vector
}

TEST_CASE("TV-ALG-020 DM keys, order and the two-job case (EQ-09-060, TST-ALG-020)", "[policies_l2][tv][dm][TST-ALG-020]") {
  const Params none;
  const auto p = make_initialized<DmPlugin>(sim_reg_dm, none);
  const MockRead ctx;
  using K = pl::JobKind;
  // (JobId, kind, r_req, r, d) at t = 5 000 000
  const std::vector<pl::JobView> jobs{
      job_view(11, K::TRACK, 11, 4000000, 6000000, 1000, 1.0, 4000000),   // PERIODIC, T = 2 s
      job_view(12, K::TRACK, 12, 4900000, 5400000, 1000, 1.0, 4900000),   // EXPLICIT, T_rev = 0.5 s
      job_view(13, K::TRACK, 13, 4850000, 5300000, 1000, 1.0, 4800000),   // EXPLICIT, clamped by 50 000
      job_view(14, K::INIT, 0, 4950000, 5050000, 1000, 1.0, 4950000),     // D_acq = 100 000
      job_view(15, K::SEARCH, 0, 4500400, 5500000, 1000, 1.0, 4500400),   // FRAME, D_s = T_f = 999 600
      job_view(16, K::TRACK, 16, 4400000, 5400000, 1000, 1.0, 4400000),   // PERIODIC, T = 1 s
      job_view(17, K::SEARCH, 0, 4998000, 5001332, 1000, 1.0, 4998000),   // synthetic short deadline (3,332 us)
      job_view(18, K::TRACK, 18, 4990000, 5090000, 1000, 1.0, 4990000),   // short deadline, Delta = 100 000
  };
  const double want[] = {2000000, 500000, 500000, 100000, 999600, 1000000, 3332, 100000};
  const Time t = 5000000;
  for (std::size_t i = 0; i < jobs.size(); ++i) {
    INFO("JobId " << jobs[i].id);
    CHECK(k0(*p, jobs[i], t) == want[i]);   // exact: integer D_J < 2^53
    CHECK(k0(*p, jobs[i], 0) == want[i]);   // independent of t (9.3a.2)
  }
  // JobId 13: the requested release, not the clamped one (450 000 would be d - r).
  CHECK(k0(*p, jobs[2], t) != static_cast<double>(jobs[2].deadline_us - jobs[2].release_us));
  CHECK(key_order(*p, ctx, jobs, t) == std::vector<JobId>{17, 14, 18, 13, 12, 15, 16, 11});
  CHECK(npedf_order(jobs) == std::vector<JobId>{17, 14, 18, 13, 16, 12, 15, 11});
  // Two-job case at 7 000 000: DM picks 22 (D 500 000), NP-EDF 21 (d 7 050 000).
  const std::vector<pl::JobView> two{job_view(21, K::TRACK, 21, 5050000, 7050000),
                                     job_view(22, K::TRACK, 22, 6900000, 7400000)};
  CHECK(k0(*p, two[0], 7000000) == 2000000.0);
  CHECK(k0(*p, two[1], 7000000) == 500000.0);
  CHECK(key_order(*p, ctx, two, 7000000).front() == 22);
  CHECK(npedf_order(two).front() == 21);
}

TEST_CASE("REQ-ALG-004: equal keys end with the smallest JobId (TST-ALG-004)", "[policies_l2][dm][wmdd][wedd][hpedf]") {
  const Params none;
  const auto wmdd = make_initialized<WmddPlugin>(sim_reg_wmdd, none);
  const auto wedd = make_initialized<WeddPlugin>(sim_reg_wedd, none);
  const auto dm = make_initialized<DmPlugin>(sim_reg_dm, none);
  const MockRead ctx;
  // Five jobs whose every key element but the JobId is equal (C, d, r, r_req, w), in no particular order.
  std::vector<pl::JobView> five;
  for (JobId id : {7u, 3u, 9u, 4u, 5u})
    five.push_back(job_view(id, pl::JobKind::TRACK, static_cast<TrackId>(id), 400000, 900000, 2000, 2.0));
  for (const pl::IDispatchPolicy* p : {static_cast<const pl::IDispatchPolicy*>(wmdd.get()),
                                       static_cast<const pl::IDispatchPolicy*>(wedd.get()),
                                       static_cast<const pl::IDispatchPolicy*>(dm.get())}) {
    CHECK(key_order(*p, ctx, five, 1000000) == std::vector<JobId>{3, 4, 5, 7, 9});   // also late (d < t): WEDD < 0
    CHECK(key_order(*p, ctx, five, 500000) == std::vector<JobId>{3, 4, 5, 7, 9});
  }
  // The SELECT plug-in on the same set, in the host's order (ascending JobId); all of one working mode.
  auto hp = make_initialized<HpedfPlugin>(sim_reg_hpedf, none);
  std::sort(five.begin(), five.end(), [](const pl::JobView& a, const pl::JobView& b) { return a.id < b.id; });
  MockSelect sel;
  for (const pl::JobView& j : five) sel.add_track(j.track);
  CHECK(hp->select_next(sel, five, 1000000) == std::optional<JobId>{3});
}

TEST_CASE("[D] properties of the KEY rules: equal weights, equal C, equal D give the NP-EDF order (9.3.3, 9.3a.3)",
          "[policies_l2][wmdd][wedd][dm]") {
  const Params none;
  Params plain_ps;
  plain_ps.set_string("negative", "PLAIN");
  const auto wmdd = make_initialized<WmddPlugin>(sim_reg_wmdd, none);
  const auto wedd = make_initialized<WeddPlugin>(sim_reg_wedd, none);
  const auto plain = make_initialized<WeddPlugin>(sim_reg_wedd, plain_ps);
  const auto dm = make_initialized<DmPlugin>(sim_reg_dm, none);
  const MockRead ctx;
  std::uint64_t s = 0x9E3779B97F4A7C15ull;   // test-local LCG (Knuth MMIX constants)
  auto next = [&s](std::uint64_t n) {
    s = s * 6364136223846793005ull + 1442695040888963407ull;
    return (s >> 33) % n;
  };
  const Time t = 1000000;
  int wmdd_differs = 0, wedd_differs = 0, plain_differs = 0, dm_differs = 0;
  for (int round = 0; round < 400; ++round) {
    const std::size_t n = 1 + next(8);
    const double w_same = 0.5 + static_cast<double>(next(6));
    const Time c_same = 1000 * static_cast<Time>(1 + next(5));
    const Time d_rel_same = 100000 * static_cast<Time>(1 + next(10));
    std::vector<pl::JobView> eq_w, eq_wc, eq_d, mixed;
    for (std::size_t i = 0; i < n; ++i) {
      const auto id = static_cast<JobId>(1 + i);
      const auto track = static_cast<TrackId>(1 + i);
      const Time d = t - 60000 + 1000 * static_cast<Time>(next(600));   // some deadlines already passed
      const Time c = 1000 * static_cast<Time>(1 + next(5));
      const double w = 0.5 + static_cast<double>(next(6));
      const Time d_rel = 100000 * static_cast<Time>(1 + next(10));
      eq_w.push_back(job_view(id, pl::JobKind::TRACK, track, d - d_rel, d, c, w_same));
      eq_wc.push_back(job_view(id, pl::JobKind::TRACK, track, d - d_rel, d, c_same, w_same));
      eq_d.push_back(job_view(id, pl::JobKind::TRACK, track, d - d_rel_same, d, c, w));
      mixed.push_back(job_view(id, pl::JobKind::TRACK, track, d - d_rel, d, c, w));
    }
    INFO("round " << round);
    CHECK(key_order(*wedd, ctx, eq_w, t) == npedf_order(eq_w));    // WEDD: equal weights -> EDF (both modes)
    CHECK(key_order(*plain, ctx, eq_w, t) == npedf_order(eq_w));
    CHECK(key_order(*wmdd, ctx, eq_wc, t) == npedf_order(eq_wc));  // WMDD: equal weights and C -> EDF
    CHECK(key_order(*dm, ctx, eq_d, t) == npedf_order(eq_d));      // DM: equal D_J -> EDF
    const auto edf = npedf_order(mixed);
    wmdd_differs += key_order(*wmdd, ctx, mixed, t).front() != edf.front() ? 1 : 0;
    wedd_differs += key_order(*wedd, ctx, mixed, t).front() != edf.front() ? 1 : 0;
    plain_differs += key_order(*plain, ctx, mixed, t) != key_order(*wedd, ctx, mixed, t) ? 1 : 0;
    dm_differs += key_order(*dm, ctx, mixed, t).front() != edf.front() ? 1 : 0;
  }
  // The rules do differ from NP-EDF (and SIGN-AWARE from PLAIN) once weights, C and D differ.
  CHECK(wmdd_differs > 0);
  CHECK(wedd_differs > 0);
  CHECK(plain_differs > 0);
  CHECK(dm_differs > 0);
  // SIGN-AWARE (9.3.2 [D]): g is increasing in x and, for x != 0, decreasing in w.
  for (Time x : {-30000, -1, 1, 30000}) {
    CHECK(WeddPlugin::kappa(t + x, 1.0, t, Negative::SIGN_AWARE) > WeddPlugin::kappa(t + x, 2.0, t, Negative::SIGN_AWARE));
    CHECK(WeddPlugin::kappa(t + x, 2.0, t, Negative::SIGN_AWARE) <
          WeddPlugin::kappa(t + x + 1, 2.0, t, Negative::SIGN_AWARE));
  }
  // PLAIN past the deadline puts the heavier job behind (9.3.2).
  CHECK(WeddPlugin::kappa(t - 30000, 3.0, t, Negative::PLAIN) > WeddPlugin::kappa(t - 30000, 1.0, t, Negative::PLAIN));
  // WMDD: the key never goes below C / w (no negative handling needed, 9.3.2).
  CHECK(WmddPlugin::kappa(3000, t - 500000, 2.0, t) == 1500.0);
}
