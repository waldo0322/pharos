// SPDX-License-Identifier: MIT
// tests/unit/scenario/test_load.cpp: the load estimate of CH10 10.5.4 (EQ-10-018, EQ-10-019), TV-SCN-007, the summary
// values of manifest scenario.load, W-HIGHLOAD (REQ-SCN-018), the standard load files and the base tables of the
// estimate.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "unit/scenario/scenario_test_util.hpp"
#include "world/scenario/load_estimate.hpp"

using Catch::Matchers::WithinRel;
namespace scn = sim::world::scenario;

namespace {

constexpr std::int64_t kGrid = 50000;
constexpr std::int64_t kEnd = 180000000;

// A target that is inside the coverage at every grid time of [0, T_end).
scn::TargetGrid always(sim::world::TargetId id) {
  scn::TargetGrid g;
  g.id = id;
  g.grid_us = kGrid;
  g.m0 = 0;
  const auto n = static_cast<std::size_t>(kEnd / kGrid);
  g.r_m.assign(n, 50000.0);
  g.b_rad.assign(n, 0.0);
  g.e_rad.assign(n, 0.05);
  g.cov.assign(n, 1);
  g.covered = true;
  return g;
}

scn::EdfClassTable one_band(sim::Time period, std::int64_t k) { return scn::EdfClassTable{{0.0}, {period}, {k}}; }

double scheduled(std::int64_t frame_us, std::int64_t n_s) {
  scn::ScenarioEnv env;
  env.search = scn::SearchVariant::SCHEDULED;
  env.frame_us = frame_us;
  env.dwells_per_frame = n_s;
  env.ref.dwell_time_us = 1000;
  env.beam_switch_us = 0;
  return scn::search_occupancy(env);
}

double all_in(double rho_s, const std::vector<scn::TargetGrid>& grids, const std::vector<const scn::EdfClassTable*>& tables) {
  std::vector<scn::LoadTarget> lt;
  for (std::size_t i = 0; i < grids.size(); ++i) lt.push_back(scn::LoadTarget{&grids[i], tables[i]});
  const scn::LoadSeries s = scn::load_series(rho_s, sim::core::DwellRule{}, 0, kGrid, kEnd, lt);
  return s.u.at(100);
}

// Shared static period tables ladder and blair6 of CH15 TV-EXP-015 (the presets std_edf_cal_ladder and
// std_edf_cal_blair6 of the standard scenarios, CH10 10.6.2).
const scn::EdfClassTable kLadder{{0.0, 20000.0, 40000.0, 60000.0, 80000.0, 100000.0, 120000.0},
                                 {1000000, 1000000, 1000000, 990000, 970000, 880000, 760000},
                                 {2, 2, 2, 2, 2, 2, 2}};
const scn::EdfClassTable kBlair6{{0.0, 20000.0, 40000.0, 60000.0, 80000.0, 100000.0, 120000.0},
                                 {1000000, 1000000, 1000000, 980000, 910000, 730000, 530000},
                                 {1, 1, 1, 1, 1, 1, 1}};

struct LoadMax {
  double max = -1.0;
  std::int64_t t_max_us = 0;
};

// EQ-10-018 / EQ-10-019 written out from the truth grids of S, apart from load_series: on {Delta_g m < T_end}, rho_s
// first, then every target alive (t_spawn <= t < t_stop, CH05 5.9.1) and covered at t in ascending TargetId, adding
// (k t_d + t_sw) / T of the band j(R) = max{j : e_j <= R} (CH09 EQ-09-004) of table, t_d = 1000 us, t_sw = 0; the
// maximum and the first grid time that attains it (10.5.4).
LoadMax recomputed_max(const scn::ResolvedScenario& s, double rho_s, const scn::EdfClassTable& table, std::int64_t t_end_us) {
  std::vector<const scn::TargetGrid*> grids;
  for (const scn::TargetGrid& g : s.grids) grids.push_back(&g);
  std::sort(grids.begin(), grids.end(), [](const scn::TargetGrid* a, const scn::TargetGrid* b) { return a->id < b->id; });
  LoadMax out;
  for (std::int64_t t = 0; t < t_end_us; t += kGrid) {
    double u = rho_s;
    for (const scn::TargetGrid* g : grids) {
      REQUIRE(g->grid_us == kGrid);
      if (t < g->t_spawn_us || t >= g->t_stop_us) continue;
      const std::int64_t i = t / kGrid - g->m0;
      if (i < 0 || i >= static_cast<std::int64_t>(g->size()) || g->cov[static_cast<std::size_t>(i)] == 0) continue;
      std::size_t j = 0;
      for (std::size_t b = 0; b < table.band_edges_m.size(); ++b) {
        if (table.band_edges_m[b] <= g->r_m[static_cast<std::size_t>(i)]) j = b;
      }
      u = u + static_cast<double>(table.k[j] * 1000 + 0) / static_cast<double>(table.period_us[j]);
    }
    if (u > out.max) {
      out.max = u;
      out.t_max_us = t;
    }
  }
  return out;
}

}  // namespace

TEST_CASE("TV-SCN-007: nominal U with every target inside the coverage", "[scenario][tv]") {
  const scn::EdfClassTable air2 = one_band(1000000, 2);
  // SCN-OVERLOAD-DEMO: rho_s = 600 000 / 999 600, 300 aircraft with k = 2.
  const double rho06 = scheduled(999600, 600);
  CHECK(rho06 == 0.6002400960384153);
  {
    std::vector<scn::TargetGrid> g;
    std::vector<const scn::EdfClassTable*> t;
    for (std::uint32_t m = 0; m < 300; ++m) {
      g.push_back(always(65536 + m));
      t.push_back(&air2);
    }
    CHECK(all_in(rho06, g, t) == 1.2002400960384159);
  }
  // SCN-LOAD-n ladder (k = 2, T = 1 s): U = rho_s + 0.002 n, and the first n with U >= 1.
  const double rhos[3] = {0.0, scheduled(999600, 300), rho06};
  CHECK_THAT(rhos[1], WithinRel(0.3001200480192077, 1e-15));
  const std::int64_t first_over[3] = {500, 350, 200};
  for (int row = 0; row < 3; ++row) {
    std::int64_t first = -1;
    for (std::int64_t n = 50; n <= 500; n += 50) {
      std::vector<scn::TargetGrid> g;
      std::vector<const scn::EdfClassTable*> t;
      for (std::int64_t m = 0; m < n; ++m) {
        g.push_back(always(static_cast<sim::world::TargetId>(65536 + m)));
        t.push_back(&air2);
      }
      const double x = all_in(rhos[row], g, t);
      CHECK_THAT(x, WithinRel(rhos[row] + 0.002 * static_cast<double>(n), 1e-12));
      if (first < 0 && x >= 1.0) first = n;
      if (row == 0 && n == 500) CHECK(x == 1.0000000000000007);
    }
    CHECK(first == first_over[row]);
  }
}

TEST_CASE("EQ-10-019 with two aircraft tracking classes: 50 targets at T = 1 s and 10 at T = 0.25 s, rho_s = 0.1",
          "[scenario]") {
  // Class "aircraft": one band T = 1 000 000 us, k = 1; class "aircraft_fast": one band T = 250 000 us, k = 1;
  // t_d = 1000 us, t_sw = 0. Fifty targets of the first class (TargetIds 65536 - 65585) and ten of the second
  // (131072 - 131081), all alive and covered.
  //   rho_s = (n_s * C_s) / T_f = (100 * 1000) / 1 000 000 = 0.1 (one binary64 division, CH10 10.5.4)
  //   terms (k * t_d + t_sw) / T = 1000 / 1 000 000 = 0.001 and 1000 / 250 000 = 0.004 (one division each)
  // CH10 10.5.4 adds rho_s first, then the terms in ascending TargetId. Each addition rounded to nearest binary64:
  //   0.1 + 50 x 0.001 = 0.15000000000000005 (0x1.3333333333335p-3)
  //   then + 10 x 0.004 = 0.19000000000000009 (0x1.851eb851eb855p-3); the real sum is 0.19.
  // Adding rho_s after the terms instead gives 0.19000000000000006.
  const scn::EdfClassTable aircraft = one_band(1000000, 1);
  const scn::EdfClassTable aircraft_fast = one_band(250000, 1);
  std::vector<scn::TargetGrid> g;
  std::vector<const scn::EdfClassTable*> t;
  for (std::uint32_t m = 0; m < 50; ++m) {
    g.push_back(always(65536 + m));
    t.push_back(&aircraft);
  }
  for (std::uint32_t m = 0; m < 10; ++m) {
    g.push_back(always(131072 + m));
    t.push_back(&aircraft_fast);
  }
  const double rho = scheduled(1000000, 100);
  CHECK(rho == 0.1);
  CHECK(all_in(rho, g, t) == 0.19000000000000009);
}

TEST_CASE("Load summary: mean, first maximum, nearest-rank quantiles and n_cov", "[scenario]") {
  scn::LoadSeries s;
  const std::int64_t end = 100000000;  // T_end = 100 s: the second n_cov element is null, t3 = 99 950 000 us
  const auto n = static_cast<std::size_t>(end / kGrid);
  for (std::size_t m = 0; m < n; ++m) {
    s.u.push_back(static_cast<double>(m % 10) / 10.0);
    s.n_visible.push_back(static_cast<std::int64_t>(m));
  }
  const scn::LoadSummary sum = scn::load_summary(s, kGrid, end);
  CHECK(sum.max == 0.9);
  CHECK(sum.t_max_us == 9 * kGrid);
  double total = 0.0;
  for (double x : s.u) total += x;
  CHECK(sum.mean == total / static_cast<double>(n));
  CHECK(sum.q10 == 0.0);  // ceil(0.1 * 2000) = 200th smallest of 200 zeros, 200 tenths, ...
  CHECK(sum.q50 == 0.4);
  CHECK(sum.q90 == 0.8);
  REQUIRE(sum.n_cov[0].has_value());
  CHECK(*sum.n_cov[0] == 1200);
  CHECK_FALSE(sum.n_cov[1].has_value());
  REQUIRE(sum.n_cov[2].has_value());
  CHECK(*sum.n_cov[2] == 1999);
}

TEST_CASE("Load estimate through stage S3: SCN-BLAIR-T1 and SCN-ARC-SINGLE", "[scenario]") {
  scntest::Case blair;
  blair.scenario = "scn_blair_t1";
  blair.keep_grids = true;
  const scntest::Result rb = scntest::resolve(blair);
  INFO(rb.lines());
  REQUIRE(rb.s.has_value());
  REQUIRE(rb.s->load.has_value());
  // 10.6.3: U_scn between 0.001 and 0.0011 (k = 1, one target, table blair6); EQ-10-019 on the truth grid exactly.
  const LoadMax want = recomputed_max(*rb.s, 0.0, kBlair6, 165000000);
  CHECK(rb.s->load->max == want.max);
  CHECK(rb.s->load->t_max_us == want.t_max_us);
  CHECK(rb.s->load->max >= 0.001);
  CHECK(rb.s->load->max <= 0.0011);
  REQUIRE(rb.s->load->n_cov[2].has_value());
  CHECK(*rb.s->load->n_cov[2] == 1);  // t3 = 164 950 000 us, the target is alive and covered
  const scntest::Result ra = scntest::resolve(scntest::Case{});
  REQUIRE(ra.s.has_value());
  REQUIRE(ra.s->load.has_value());
  CHECK(ra.s->load->max == 0.002);  // 10.6.4: 2 ms / 1 s
  CHECK(ra.count("SCN_HIGHLOAD") == 0);
}

TEST_CASE("10.5.4: the load estimate takes the static-period tables of the base scenario", "[scenario]") {
  // Base scenario SCN-ARC-SINGLE (k = 2, T = 1 s): 0.002.
  const scntest::Result base = scntest::resolve(scntest::Case{});
  INFO(base.lines());
  REQUIRE(base.s.has_value());
  REQUIRE(base.s->ok);
  const scn::EdfTables tables = scn::edf_tables(base.config.config->tree);
  REQUIRE(tables.size() == 1);
  REQUIRE(tables.count("aircraft") == 1);
  CHECK(tables.at("aircraft").period_us == std::vector<sim::Time>{1000000});
  // --set gives the run T = 0.5 s. Without the base tables S3 reads the run's own table (0.004); with them it keeps the
  // base scenario's (0.002), whatever layers 4 - 5 do to alg.edf.*.
  scntest::Case c;
  c.set_list = {"alg.edf.aircraft.period_us=[500000]"};
  const scntest::Result own = scntest::resolve(c);
  INFO(own.lines());
  REQUIRE(own.s.has_value());
  REQUIRE(own.s->load.has_value());
  CHECK(own.s->load->max == 0.004);
  c.base_edf = tables;
  const scntest::Result with_base = scntest::resolve(c);
  REQUIRE(with_base.s.has_value());
  REQUIRE(with_base.s->load.has_value());
  CHECK(with_base.s->load->max == 0.002);
  CHECK(with_base.s->load->max == base.s->load->max);
}

TEST_CASE("REQ-SCN-018 / TST-SCN-020 (c): SCN-OVERLOAD-DEMO has W-HIGHLOAD and a maximum of at least 1.1",
          "[scenario]") {
  scntest::Case c;
  c.scenario = "scn_overload_demo";
  c.keep_grids = true;
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines().substr(0, 4000));
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  CHECK(r.s->targets.size() == 300);
  REQUIRE(r.s->load.has_value());
  CHECK(r.s->load->max >= 1.1);
  // The bound 1.2002400960384159 of REQ-SCN-018 is the historical one-band value. With table ladder:
  // EQ-10-019 on the truth grids exactly, and at most rho_s + 300 x 2 000 us / 760 000 us, the shortest period.
  const double rho = 600000.0 / 999600.0;
  const LoadMax want = recomputed_max(*r.s, rho, kLadder, 180000000);
  CHECK(r.s->load->max == want.max);
  CHECK(r.s->load->t_max_us == want.t_max_us);
  CHECK(r.s->load->max <= rho + 300.0 * (2000.0 / 760000.0));
  CHECK(r.count("SCN_HIGHLOAD") == 1);
  const sim::core::config::Message* m = r.first("SCN_HIGHLOAD");
  REQUIRE(m != nullptr);
  CHECK(m->severity == "W-HIGHLOAD");
  CHECK(m->source.text() == "scenarios/scn_overload_demo.toml:1:1");
  CHECK(m->path == "-");
  CHECK(r.s->load->mean < r.s->load->max);
  CHECK(r.s->load->q90 <= r.s->load->max);
  // WARN mode: no member is redrawn for the minimum separation (10.6.6).
  CHECK(r.s->groups.at(0).reject_minsep == 0);
}

TEST_CASE("Standard load files resolve without E-CFG (SCN-LOAD-BASE, SCN-LOAD-W2-BASE)", "[scenario]") {
  for (const char* name : {"scn_load_base", "scn_load_w2"}) {
    scntest::Case c;
    c.scenario = name;
    c.keep_grids = true;
    const scntest::Result r = scntest::resolve(c);
    INFO(name << "\n" << r.lines().substr(0, 4000));
    REQUIRE(r.s.has_value());
    CHECK(r.s->ok);
    CHECK(r.s->targets.size() == 100);
    REQUIRE(r.s->load.has_value());
    // Table ladder for every class (both classes of SCN-LOAD-W2-BASE, 10.6.6a): EQ-10-019 on the truth grids exactly,
    // and at most rho_s 0.30012 + 100 x 2 000 us / 760 000 us (the shortest period) = 0.56328, below 1.
    const double rho = 300000.0 / 999600.0;
    const LoadMax want = recomputed_max(*r.s, rho, kLadder, 180000000);
    CHECK(r.s->load->max == want.max);
    CHECK(r.s->load->t_max_us == want.t_max_us);
    CHECK(r.s->load->max <= rho + 100.0 * (2000.0 / 760000.0));
    CHECK(r.s->load->max < 1.0);
    CHECK(r.count("SCN_HIGHLOAD") == 0);
  }
}

TEST_CASE("Under ALG-EDF-v1 a class without an alg.edf table is refused before S3 (CFG_REQUIRED, 10.2.4)",
          "[scenario]") {
  // 10.5.4 skips the estimate when a class has no table; ALG-EDF-v1 requires the table of every used class, so that
  // branch of S3 is not reachable with the policies of this build.
  scntest::Case c;
  c.edit = [](std::string& s) {
    scntest::replace(s, "[alg.edf.aircraft]", "[track_class.other]\ninherit = \"aircraft\"\n\n[alg.edf.aircraft]");
    scntest::replace(s, "name = \"t1\"", "name = \"t1\"\ntrack_class = \"other\"");
  };
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  CHECK(r.count("CFG_REQUIRED") >= 1);
  CHECK_FALSE(r.s.has_value());
}

namespace {

scn::TargetGrid grid(sim::world::TargetId id, std::int64_t m0, std::vector<double> r, std::vector<std::uint8_t> cov) {
  scn::TargetGrid g;
  g.id = id;
  g.grid_us = kGrid;
  g.m0 = m0;
  g.r_m = std::move(r);
  g.b_rad.assign(g.r_m.size(), 0.0);
  g.e_rad.assign(g.r_m.size(), 0.3);
  g.cov = std::move(cov);
  return g;
}

}  // namespace

TEST_CASE("EQ-10-018 / EQ-10-019: band by true range, V(t) = alive and covered, t_sw in every share", "[scenario]") {
  const scn::EdfClassTable t{{0.0, 40000.0, 70000.0}, {700000, 900000, 1100000}, {1, 2, 3}};
  CHECK(scn::band_of(t, 0.0) == 0);
  CHECK(scn::band_of(t, 39999.999999999993) == 0);
  CHECK(scn::band_of(t, 40000.0) == 1);  // e_j <= R
  CHECK(scn::band_of(t, 69999.999999999985) == 1);
  CHECK(scn::band_of(t, 70000.0) == 2);
  CHECK(scn::band_of(t, 1.0e9) == 2);
  // Grid times 0, 50 000, 100 000, 150 000 (T_end = 200 000); t_d = 1000, t_sw = 200; SCHEDULED rho_s with n_s = 300,
  // T_f = 999 600. The targets are passed out of TargetId order.
  const scn::TargetGrid g1 = grid(1, 0, {30000.0, 40000.0, 69999.0, 70000.0}, {1, 1, 1, 1});
  const scn::TargetGrid g2 = grid(2, 1, {80000.0, 80000.0}, {1, 0});
  const scn::TargetGrid g3 = grid(3, 0, {39999.0, 39999.0, 39999.0, 39999.0}, {1, 1, 0, 1});
  scn::ScenarioEnv env;
  env.search = scn::SearchVariant::SCHEDULED;
  env.ref.dwell_time_us = 1000;
  env.beam_switch_us = 200;
  env.dwells_per_frame = 300;
  env.frame_us = 999600;
  const double rho = scn::search_occupancy(env);
  CHECK(rho == 360000.0 / 999600.0);  // (n_s * C_s) / T_f with C_s = t_d + t_sw
  CHECK(rho == 0.36014405762304924);
  const scn::LoadSeries s = scn::load_series(rho, sim::core::DwellRule{}, 200, kGrid, 200000,
                                             {scn::LoadTarget{&g3, &t}, scn::LoadTarget{&g1, &t}, scn::LoadTarget{&g2, &t}});
  const double s0 = 1200.0 / 700000.0;
  const double s1 = 2200.0 / 900000.0;
  const double s2 = 3200.0 / 1100000.0;
  CHECK(s0 == 0.0017142857142857142);
  CHECK(s1 == 0.0024444444444444444);
  CHECK(s2 == 0.0029090909090909089);
  REQUIRE(s.u.size() == 4);
  CHECK(s.u[0] == 0.36357262905162069);  // (rho + s0) + s0
  CHECK(s.u[1] == 0.36721187869087035);  // ((rho + s1) + s2) + s0
  CHECK(s.u[2] == 0.36258850206749371);  // rho + s1
  CHECK(s.u[3] == 0.36476743424642588);  // (rho + s2) + s0
  CHECK(s.u[0] == (rho + s0) + s0);
  CHECK(s.u[1] == ((rho + s1) + s2) + s0);
  CHECK(s.u[2] == rho + s1);
  CHECK(s.u[3] == (rho + s2) + s0);
  CHECK(s.n_visible == std::vector<std::int64_t>{2, 3, 1, 2});
}

TEST_CASE("EQ-10-019 with BY-RANGE: a look costs k dwells of the length of the true range and one switch", "[scenario]") {
  // Two dwells and one switch of 200 us every 500 ms: 2200, 3200 and 4200 us. The lengths change beyond 130 865.9 m and
  // 205 814.1 m (the ranges of 1 and 1.5 ms dwells less the margin of 5 km).
  const scn::EdfClassTable t = one_band(500000, 2);
  const scn::TargetGrid g = grid(1, 0, {130865.0, 130867.0, 205813.0, 205815.0, 280000.0}, {1, 1, 1, 1, 1});
  sim::core::DwellRule rule;
  rule.longest_us = 2000;
  const scn::LoadSeries s = scn::load_series(0.25, rule, 200, kGrid, 5 * kGrid, {scn::LoadTarget{&g, &t}});
  REQUIRE(s.u.size() == 5);
  CHECK(s.u[0] == 0.25 + 2200.0 / 500000.0);
  CHECK(s.u[1] == 0.25 + 3200.0 / 500000.0);
  CHECK(s.u[2] == 0.25 + 3200.0 / 500000.0);
  CHECK(s.u[3] == 0.25 + 4200.0 / 500000.0);
  CHECK(s.u[4] == 0.25 + 4200.0 / 500000.0);
  // One length: the same 2200 us at every range.
  const scn::LoadSeries one = scn::load_series(0.25, sim::core::DwellRule{}, 200, kGrid, 5 * kGrid,
                                               {scn::LoadTarget{&g, &t}});
  for (const double u : one.u) CHECK(u == 0.25 + 2200.0 / 500000.0);
}

TEST_CASE("10.5.4 summation order: rho_s first, then the targets of V(t) in ascending TargetId", "[scenario]") {
  const scn::TargetGrid g1 = grid(1, 0, {50000.0}, {1});
  const scn::TargetGrid g2 = grid(2, 0, {50000.0}, {1});
  const scn::TargetGrid g3 = grid(3, 0, {50000.0}, {1});
  const scn::EdfClassTable t1 = one_band(300000, 3);  // share 0.01
  const scn::EdfClassTable t2 = one_band(700000, 2);  // 0.002857142857142857
  const scn::EdfClassTable t3 = one_band(900000, 3);  // 0.0033333333333333335
  const scn::LoadSeries s = scn::load_series(0.0, sim::core::DwellRule{}, 0, kGrid, kGrid,
                                             {scn::LoadTarget{&g3, &t3}, scn::LoadTarget{&g2, &t2}, scn::LoadTarget{&g1, &t1}});
  REQUIRE(s.u.size() == 1);
  CHECK(s.u[0] == 0.01619047619047619);  // 0x1.0943c76faa2ddp-6; descending order: 0.016190476190476193
  CHECK(s.u[0] != 0.016190476190476193);
}

TEST_CASE("10.5.4 summary: run end off the grid, above 180 s and below 60 s; quantiles; first maximum", "[scenario]") {
  const auto series = [](std::int64_t t_end) {
    scn::LoadSeries s;
    const std::int64_t n = (t_end + kGrid - 1) / kGrid;
    for (std::int64_t m = 0; m < n; ++m) {
      s.u.push_back(0.001 * static_cast<double>(m % 7));
      s.n_visible.push_back(m);
    }
    return s;
  };
  {
    const scn::LoadSummary x = scn::load_summary(series(180000001), kGrid, 180000001);  // 3601 points
    REQUIRE(x.n_cov[0].has_value());
    REQUIRE(x.n_cov[1].has_value());
    REQUIRE(x.n_cov[2].has_value());
    CHECK(*x.n_cov[0] == 1200);
    CHECK(*x.n_cov[1] == 2400);
    CHECK(*x.n_cov[2] == 3600);  // min(180 s, t_last = 180 s)
  }
  {
    const scn::LoadSummary x = scn::load_summary(series(188000000), kGrid, 188000000);
    REQUIRE(x.n_cov[2].has_value());
    CHECK(*x.n_cov[2] == 3600);  // t_3 = 180 s
  }
  {
    const scn::LoadSummary x = scn::load_summary(series(60000000), kGrid, 60000000);
    CHECK_FALSE(x.n_cov[0].has_value());  // t = T_end: null
    CHECK_FALSE(x.n_cov[1].has_value());
    REQUIRE(x.n_cov[2].has_value());
    CHECK(*x.n_cov[2] == 1199);  // t_last = 59 950 000
  }
  {
    const scn::LoadSummary x = scn::load_summary(series(60000001), kGrid, 60000001);
    REQUIRE(x.n_cov[0].has_value());
    CHECK(*x.n_cov[0] == 1200);
    REQUIRE(x.n_cov[2].has_value());
    CHECK(*x.n_cov[2] == 1200);
  }
  {
    const scn::LoadSummary x = scn::load_summary(series(1), kGrid, 1);  // one grid point
    CHECK(x.t_max_us == 0);
    REQUIRE(x.n_cov[2].has_value());
    CHECK(*x.n_cov[2] == 0);
  }
  {
    scn::LoadSeries s;
    for (const double v : {0.7, 0.1, 0.5, 0.3, 0.2, 0.6, 0.4}) {
      s.u.push_back(v);
      s.n_visible.push_back(0);
    }
    const scn::LoadSummary x = scn::load_summary(s, kGrid, 350000);
    CHECK(x.q10 == 0.1);  // ranks ceil(0.7) = 1, ceil(3.5) = 4, ceil(6.3) = 7
    CHECK(x.q50 == 0.4);
    CHECK(x.q90 == 0.7);
  }
  {
    scn::LoadSeries s;
    for (const double v : {0.1, 0.9, 0.2, 0.9}) {
      s.u.push_back(v);
      s.n_visible.push_back(0);
    }
    CHECK(scn::load_summary(s, kGrid, 200000).t_max_us == 50000);
  }
}

TEST_CASE("CH08 EQ-08-025 search occupancy: RESERVED, SCHEDULED, NONE; RESERVED through S3", "[scenario]") {
  scn::ScenarioEnv env;
  env.search = scn::SearchVariant::RESERVED;
  env.block_us = 100000;
  env.block_period_us = 300000;
  CHECK(scn::search_occupancy(env) == 100000.0 / 300000.0);
  env.search = scn::SearchVariant::SCHEDULED;
  env.ref.dwell_time_us = 1000;
  env.beam_switch_us = 200;
  env.dwells_per_frame = 300;
  env.frame_us = 999600;
  CHECK(scn::search_occupancy(env) == 360000.0 / 999600.0);
  env.search = scn::SearchVariant::NONE;
  CHECK(scn::search_occupancy(env) == 0.0);
  scntest::Case c;
  c.scenario = "scn_load_base";
  // The reference values below were computed for the members of SCN-LOAD-BASE with the MARKOV-CT turn floor 1 g; the
  // registry default is 2 g (CH05 5.4.5), so the input declares 1 g.
  c.set_list = {"models.MDL-RRM-SEARCH-v1=\"RESERVED\"", "search.block_us=100000", "search.block_period_us=400000",
                "target_group[ac].aircraft.markov.accel_min_mps2=9.80665"};
  c.keep_grids = true;
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines().substr(0, 3000));
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  REQUIRE(r.s->load.has_value());
  for (const double u : r.s->load_series.u) CHECK(u >= 0.25);
  // rho_s = B_s / P_s = 0.25 and table ladder (preset std_edf_cal_ladder): EQ-10-019 on the truth grids exactly.
  const LoadMax want = recomputed_max(*r.s, 100000.0 / 400000.0, kLadder, 180000000);
  CHECK(r.s->load->max == want.max);
  CHECK(r.s->load->t_max_us == want.t_max_us);
  REQUIRE(r.s->load->n_cov[0].has_value());
  REQUIRE(r.s->load->n_cov[1].has_value());
  REQUIRE(r.s->load->n_cov[2].has_value());
  CHECK(*r.s->load->n_cov[0] == 86);
  CHECK(*r.s->load->n_cov[1] == 74);
  CHECK(*r.s->load->n_cov[2] == 68);
}

TEST_CASE("W-HIGHLOAD at max U_scn >= 1 (REQ-SCN-018)", "[scenario]") {
  CHECK(scn::high_load(1.0));
  CHECK(scn::high_load(1.2002400960384159));
  CHECK_FALSE(scn::high_load(0.99999999999999989));
  CHECK_FALSE(scn::high_load(0.0));
}

namespace {

// Files of a test, by absolute normal path; any other path does not exist.
class MemoryFiles final : public sim::core::config::FileSource {
 public:
  void put(const std::filesystem::path& p, std::string bytes) { files_[p.lexically_normal()] = std::move(bytes); }
  std::optional<std::string> read(const std::filesystem::path& p) const override {
    const auto it = files_.find(p.lexically_normal());
    if (it == files_.end()) return std::nullopt;
    return it->second;
  }

 private:
  std::map<std::filesystem::path, std::string> files_;
};

const std::string kHead = "[meta]\nkind = \"SCENARIO\"\nformat_version = \"1.0\"\nid = \"SCN-X\"\n";

}  // namespace

TEST_CASE("10.5.4: base_edf_tables reads the layer 2 - 3 declarations, presets first, then the file", "[scenario]") {
  namespace fs = std::filesystem;
  const fs::path dir = fs::absolute(fs::path("base_edf_case")).lexically_normal();
  const fs::path root = fs::absolute(fs::path("base_edf_root")).lexically_normal();
  const fs::path file = dir / "s.toml";
  MemoryFiles files;
  // p1 (scenario folder) declares two classes; p2 (deploy root) changes one key of one; the file changes another.
  files.put(dir / "presets" / "p1.toml",
            "[alg.edf.aircraft]\nband_edges_m = [0.0, 60000.0]\nperiod_us = [1000000, 2000000]\nk = [2, 3]\n"
            "[alg.edf.fast]\nband_edges_m = [0.0]\nperiod_us = [500000]\nk = [1]\n");
  files.put(root / "presets" / "p2.toml", "[alg.edf.aircraft]\nk = [4, 5]\n");
  // A p1 in the deploy root too: the one of the scenario folder is found first, this one is not read.
  files.put(root / "presets" / "p1.toml", "[alg.edf.aircraft]\nperiod_us = [9000000]\n");
  const std::string scenario = kHead + "presets = [\"p1\", \"p2\"]\n[policy]\nplugins = [\"ALG-VKB-v1\"]\n"
                                       "[alg.edf.fast]\nperiod_us = [400000]\n";
  files.put(file, scenario);

  const scn::EdfTables t = scn::base_edf_tables(sim::core::config::ScenarioInput{file, std::nullopt}, root, files);
  REQUIRE(t.size() == 2);
  REQUIRE(t.count("aircraft") == 1);
  CHECK(t.at("aircraft").band_edges_m == std::vector<double>{0.0, 60000.0});
  CHECK(t.at("aircraft").period_us == std::vector<sim::Time>{1000000, 2000000});
  CHECK(t.at("aircraft").k == std::vector<std::int64_t>{4, 5});
  REQUIRE(t.count("fast") == 1);
  CHECK(t.at("fast").band_edges_m == std::vector<double>{0.0});
  CHECK(t.at("fast").period_us == std::vector<sim::Time>{400000});
  CHECK(t.at("fast").k == std::vector<std::int64_t>{1});

  // The unsaved bytes of an edited scenario replace those of the file.
  const std::string edited = kHead + "[alg.edf.slow]\nband_edges_m = [0.0]\nperiod_us = [3000000]\nk = [1]\n";
  const scn::EdfTables u = scn::base_edf_tables(sim::core::config::ScenarioInput{file, edited}, root, files);
  REQUIRE(u.size() == 1);
  CHECK(u.at("slow").period_us == std::vector<sim::Time>{3000000});

  // A resolved file reads no preset (CH10 10.1.8).
  const std::string full = kHead + "resolution = \"FULL\"\ngenerator = \"x\"\npresets = [\"p1\"]\n";
  CHECK(scn::base_edf_tables(sim::core::config::ScenarioInput{file, full}, root, files).empty());

  // No declaration, or no file: the empty baseline.
  CHECK(scn::base_edf_tables(sim::core::config::ScenarioInput{file, kHead}, root, files).empty());
  CHECK(scn::base_edf_tables(sim::core::config::ScenarioInput{dir / "none.toml", std::nullopt}, root, files).empty());
}

TEST_CASE("10.5.4: an incomplete or unusable class table of layers 2 - 3 is no table of the base", "[scenario]") {
  // The merged layer 2 - 3 table is checked against the domain of CH09 9.2.3 (X3 lengths, X25 edges,
  // the ranges of period_us and k) before S3 uses it; a class whose table fails has no table, as if it had none.
  namespace fs = std::filesystem;
  const fs::path dir = fs::absolute(fs::path("base_edf_usable")).lexically_normal();
  const fs::path file = dir / "s.toml";
  const auto tables_of = [&](const std::string& edf) {
    MemoryFiles files;
    files.put(file, kHead + edf);
    return scn::base_edf_tables(sim::core::config::ScenarioInput{file, std::nullopt}, fs::path(), files);
  };
  // A partial base: period and k, no band edges (an arm supplies them in a campaign cell).
  CHECK(tables_of("[alg.edf.aircraft]\nperiod_us = [1000000]\nk = [1]\n").empty());
  // Lengths that differ (X3): a k shorter than the edges leaves no element for the second band.
  CHECK(tables_of("[alg.edf.aircraft]\nband_edges_m = [0.0, 60000.0]\nperiod_us = [1000000, 2000000]\nk = [1]\n")
            .empty());
  // Edges that do not start at 0.0 or do not increase (X25).
  CHECK(tables_of("[alg.edf.aircraft]\nband_edges_m = [10.0]\nperiod_us = [1000000]\nk = [1]\n").empty());
  CHECK(tables_of("[alg.edf.aircraft]\nband_edges_m = [0.0, 0.0]\nperiod_us = [1000000, 1000000]\nk = [1, 1]\n")
            .empty());
  // Values outside the key ranges: T in [100 000, 10 000 000] us, k in [1, 5]; an element of the wrong type.
  CHECK(tables_of("[alg.edf.aircraft]\nband_edges_m = [0.0]\nperiod_us = [50000]\nk = [1]\n").empty());
  CHECK(tables_of("[alg.edf.aircraft]\nband_edges_m = [0.0]\nperiod_us = [1000000]\nk = [0]\n").empty());
  CHECK(tables_of("[alg.edf.aircraft]\nband_edges_m = [0.0]\nperiod_us = [1000000]\nk = [6]\n").empty());
  CHECK(tables_of("[alg.edf.aircraft]\nband_edges_m = [0.0]\nperiod_us = [1.0e6]\nk = [1]\n").empty());
  // Empty arrays.
  CHECK(tables_of("[alg.edf.aircraft]\nband_edges_m = []\nperiod_us = []\nk = []\n").empty());
  // A usable table next to an unusable one: only the usable class has a table. An integer edge is the same real.
  const scn::EdfTables mixed = tables_of(
      "[alg.edf.aircraft]\nband_edges_m = [0, 40000.0]\nperiod_us = [100000, 10000000]\nk = [1, 5]\n"
      "[alg.edf.fast]\nperiod_us = [500000]\nk = [1]\n");
  REQUIRE(mixed.size() == 1);
  REQUIRE(mixed.count("aircraft") == 1);
  CHECK(mixed.at("aircraft").band_edges_m == std::vector<double>{0.0, 40000.0});
  CHECK(mixed.at("aircraft").period_us == std::vector<sim::Time>{100000, 10000000});
  CHECK(mixed.at("aircraft").k == std::vector<std::int64_t>{1, 5});
  // Through S3: SCN-ARC-SINGLE with a base whose aircraft table is partial estimates no load (scenario.load null).
  scntest::Case c;
  c.base_edf = tables_of("[alg.edf.aircraft]\nperiod_us = [1000000]\nk = [2]\n");
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK(r.s->ok);
  CHECK_FALSE(r.s->load.has_value());
  CHECK(r.count("SCN_HIGHLOAD") == 0);
}

TEST_CASE("10.5.4: without ALG-EDF-v1 in the policy the run's C has no table, the base declarations stay",
          "[scenario]") {
  // SCN-ARC-SINGLE declares alg.edf.aircraft (k = 2, T = 1 s): the base tables are the file's.
  const scn::EdfTables file = scn::base_edf_tables(
      sim::core::config::ScenarioInput{scntest::scenario_path("scn_arc_single"), std::nullopt}, scntest::repo_root(),
      sim::core::config::DiskFileSource());
  REQUIRE(file.size() == 1);
  CHECK(file.at("aircraft").band_edges_m == std::vector<double>{0.0});
  CHECK(file.at("aircraft").period_us == std::vector<sim::Time>{1000000});
  CHECK(file.at("aircraft").k == std::vector<std::int64_t>{2});
  // With them S3 estimates the load of the base table, 2 x 1 000 us / 1 s, whatever --set does to alg.edf.*.
  scntest::Case c;
  c.set_list = {"alg.edf.aircraft.period_us=[500000]"};
  c.base_edf = file;
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->load.has_value());
  CHECK(r.s->load->max == 2000.0 / 1000000.0);
  // An empty baseline estimates no load.
  c.base_edf = scn::EdfTables{};
  const scntest::Result none = scntest::resolve(c);
  REQUIRE(none.s.has_value());
  CHECK_FALSE(none.s->load.has_value());
}
