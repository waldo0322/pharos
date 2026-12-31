// SPDX-License-Identifier: MIT
// MDL-TGT-AIRRAND-v1 (CH05 5.4) and the chapter's stream keys: TV-TGT-002, TV-TGT-011, TV-TGT-012, TV-TGT-013,
// TV-TGT-014.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <vector>

#include "core/rng/key.hpp"
#include "targets_test_util.hpp"
#include "world/target/aircraft_rand.hpp"
#include "world/target/aircraft_seg.hpp"

using sim::Time;
using namespace sim::world::target;
namespace geo = sim::geo;
namespace rng = sim::rng;

TEST_CASE("TV-TGT-002 stream keys of the chapter's purposes", "[targets][rng][TV-TGT-002]") {
  struct Row { std::uint64_t purpose, entity, index, key; double u; };
  const Row rows[] = {{1, 5, 0, 0x826ae50e62bc474aull, 0.8743097016794575}, {1, 5, 1, 0x73f4d4a19b61b2f1ull, 0.31115943441967797},
                      {2, 7, 0, 0x6d079fae006f56b1ull, 0.08258562663219848}, {3, 5, 0, 0xf2cc5f5c0e100c4dull, 0.64877996810439},
                      {3, 5, 1, 0xb71f1e8526a26f5dull, 0.296469516230886},   {9, 5, 0, 0x2042bdda2e3ab658ull, 0.9713756962908635}};
  for (const Row& r : rows) {
    const std::uint64_t k = rng::derive_key(20261023, 0, static_cast<rng::Purpose>(r.purpose), r.entity, r.index);
    CHECK(k == r.key);
    rng::Stream s(k);
    CHECK(tt::bits(s.uniform01()) == tt::bits(r.u));
  }
}

TEST_CASE("TV-TGT-011 MARKOV-CT turn list", "[targets][airrand][TV-TGT-011]") {
  const AircraftModelParams prm;  // TIME transition
  const MarkovCtParams mk{20.0, 5.0, 15.0, 10.0, 60.0};
  Findings f;
  CHECK(check_markov(prm, mk, f, 7));
  struct Turn { Time on, off; double a; int dir; };
  const Turn expect[] = {{1723921, 16288480, 38.95992998515062, +1},    {29969597, 41032700, 39.59488877317028, +1},
                         {52546455, 66068778, 52.795623794217356, +1},  {80313852, 89551385, 55.179297106190766, +1},
                         {139420452, 144756090, 24.016854560638038, -1}, {173113745, 184171111, 23.059467334912092, +1}};
  rng::DrawSlot slot{0, 0};
  const std::vector<Macro> turns = markov_ct_turns(prm, mk, mk.accel_max_mps2, 20261023, 0, 7, 0, 180000000, &slot);
  REQUIRE(turns.size() == 6);
  for (std::size_t i = 0; i < 6; ++i) {
    CHECK(turns[i].kind == MacroKind::TURN);
    CHECK_FALSE(turns[i].peak);
    CHECK(turns[i].t[0] == expect[i].on);
    CHECK(turns[i].t[1] == expect[i].off);
    CHECK(tt::rel_close(turns[i].a_pl_mps2, expect[i].a, 1e-12));
    CHECK(turns[i].dir == expect[i].dir);
  }
  CHECK(slot.streams == 1);
  CHECK(slot.draws == 7 * 4);  // four uniforms per cycle, the seventh cycle ends the loop
  // spawn case: t_spawn = 1 000 000 us, t_stop = t_spawn + 180 000 000 us -> the same relative list
  const std::vector<Macro> shifted = markov_ct_turns(prm, mk, mk.accel_max_mps2, 20261023, 0, 7, 1000000, 181000000);
  REQUIRE(shifted.size() == 6);
  for (std::size_t i = 0; i < 6; ++i) {
    CHECK(shifted[i].t[0] == turns[i].t[0]);
    CHECK(shifted[i].t[1] == turns[i].t[1]);
    CHECK(tt::bits(shifted[i].a_pl_mps2) == tt::bits(turns[i].a_pl_mps2));
  }
  // the list expands to an a_h channel under the 5.2.7 conditions (turns never overlap by construction)
  ExpandedChannels ch;
  CHECK(expand_macros(prm, 0.0, {}, {}, {}, turns, ch, f, 7));
  CHECK(f.empty());
  // generator conditions (5.4.2)
  Findings g;
  CHECK_FALSE(check_markov(prm, MarkovCtParams{20.0, 1.0, 15.0, 10.0, 60.0}, g, 7));   // D_min < tau_r
  CHECK_FALSE(check_markov(prm, MarkovCtParams{20.0, 5.0, 15.0, 10.0, 70.0}, g, 7));   // a_max > 7 g0
  CHECK(count_rule(g, kRuleCfgCrossKey) == 2);
  // the registry defaults of 5.4.5 (30 s legs, 5 - 20 s turns, 2 g0 to 7 g0) meet the conditions
  const MarkovCtParams def;
  CHECK(def.mean_straight_s == 30.0);
  CHECK(def.turn_min_s == 5.0);
  CHECK(def.turn_max_s == 20.0);
  CHECK(def.accel_min_mps2 == 19.6133);
  CHECK(def.accel_max_mps2 == 68.64655);
  Findings h;
  CHECK(check_markov(prm, def, h, 7));
  CHECK(h.empty());
}

TEST_CASE("TV-TGT-012 SINGER-LAT samples and statistics", "[targets][airrand][TV-TGT-012]") {
  const AircraftModelParams prm;  // h_ac = 50 000 us
  const SingerParams sg{30.0, 20.0};
  const SingerSamples s = singer_lat(prm, sg, 20261023, 0, 7, 150000);  // M_s = 3
  REQUIRE(s.raw.size() == 4);
  const double expect[4] = {11.992742329427443, 10.055048023727213, 8.351615335239906, 10.760840990766052};
  for (int i = 0; i < 4; ++i) {
    CHECK(tt::rel_close(s.raw[static_cast<std::size_t>(i)], expect[i], 1e-12));
    CHECK(s.a_h[static_cast<std::size_t>(i)].t_us == 50000 * i);
    CHECK(s.a_h[static_cast<std::size_t>(i)].value == s.raw[static_cast<std::size_t>(i)]);  // no clipping
  }
  // statistics: stream (1, 0, 2, 99, 0), 400 000 nodes: std 29.55 (30 +- 10 %), lag-400 correlation 0.354 (e^-1 +- 0.05)
  const SingerSamples big = singer_lat(prm, sg, 1, 0, 99, Time{399999} * 50000);
  REQUIRE(big.raw.size() == 400000);
  const std::vector<double>& a = big.raw;
  double mean = 0.0;
  for (double x : a) mean += x;
  mean /= static_cast<double>(a.size());
  double var = 0.0;
  for (double x : a) var += (x - mean) * (x - mean);
  const double sd = std::sqrt(var / static_cast<double>(a.size()));
  const std::size_t lag = 400, n = a.size() - lag;
  double mx = 0.0, my = 0.0;
  for (std::size_t i = 0; i < n; ++i) mx += a[i], my += a[i + lag];
  mx /= static_cast<double>(n);
  my /= static_cast<double>(n);
  double sxy = 0.0, sxx = 0.0, syy = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    sxy += (a[i] - mx) * (a[i + lag] - my);
    sxx += (a[i] - mx) * (a[i] - mx);
    syy += (a[i + lag] - my) * (a[i + lag] - my);
  }
  const double r = sxy / std::sqrt(sxx * syy);
  std::printf("TV-TGT-012: std %.4f, lag-400 correlation %.4f\n", sd, r);
  CHECK(std::fabs(sd - 30.0) <= 3.0);
  CHECK(std::fabs(r - std::exp(-1.0)) <= 0.05);
  CHECK(std::fabs(sd - 29.55) <= 0.01);  // the generator's values (record)
  CHECK(std::fabs(r - 0.354) <= 0.001);
}

TEST_CASE("SINGER-LAT clipping and the 5.4.3 range check", "[targets][airrand]") {
  // sigma_m = 40 m/s^2 makes the 7 g0 clip happen; the clipped value goes to the a_h channel only and the recursion
  // of EQ-05-025 goes on with the unclipped one. Life not a multiple of h_ac: M_s = ceil. Written out from EQ-05-025.
  const AircraftModelParams prm;
  const SingerParams sg{40.0, 7.5};
  const Time life = 123456789;
  const SingerSamples u = singer_lat(prm, sg, 20261023, 4, 4242, life);
  rng::Stream s(rng::derive_key(20261023, 4, rng::Purpose::Trajectory, 4242, 0));
  const double phi = std::exp(-sim::to_seconds(kAircraftTruthStepUs) / 7.5);
  const double b = 40.0 * std::sqrt(1.0 - phi * phi);
  const std::int64_t ms = (life + kAircraftTruthStepUs - 1) / kAircraftTruthStepUs;
  REQUIRE(u.raw.size() == static_cast<std::size_t>(ms + 1));
  REQUIRE(u.a_h.size() == u.raw.size());
  std::size_t diff = 0, clipped = 0;
  double a = 0.0;
  for (std::int64_t n = 0; n <= ms; ++n) {
    const double z = s.normal();
    a = (n == 0) ? 40.0 * z : phi * a + b * z;
    const double c = std::min(std::max(a, -prm.lat_limit_mps2), prm.lat_limit_mps2);
    if (c != a) ++clipped;
    const std::size_t i = static_cast<std::size_t>(n);
    if (tt::bits(u.raw[i]) != tt::bits(a) || tt::bits(u.a_h[i].value) != tt::bits(c) || u.a_h[i].t_us != n * kAircraftTruthStepUs)
      ++diff;
  }
  CHECK(diff == 0);
  CHECK(clipped > 0);
  // range of 5.4.3: 0 <= sigma_m <= a_lat,max and tau_m > 0
  Findings f;
  CHECK(check_singer(prm, SingerParams{0.0, 1.0}, f, 3));
  CHECK(check_singer(prm, SingerParams{prm.lat_limit_mps2, 1.0}, f, 3));
  CHECK(f.empty());
  CHECK_FALSE(check_singer(prm, SingerParams{-1.0, 1.0}, f, 3));
  CHECK_FALSE(check_singer(prm, SingerParams{prm.lat_limit_mps2 + 0.1, 1.0}, f, 3));
  CHECK_FALSE(check_singer(prm, SingerParams{30.0, 0.0}, f, 3));
  CHECK(count_rule(f, kRuleCfgCrossKey) == 3);
}

TEST_CASE("WEAVE with a window inside the life (5.4.4)", "[targets][airrand]") {
  // window [5 s, 20 s) in a 30 s life, spawn off the grid: line, grid, line; the course follows EQ-05-027 inside, a_h
  // is 0 before t_w and from t_w^end on (t_w^end starts the next segment), and the first step is v A_w cos(theta_0)
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);
  const AircraftModelParams prm;
  AircraftMotion m;
  m.init = AircraftInit{0.0, 0.0, 1000.0, 250.0, 0.3, 0.0};
  m.weave = WeaveSpec{0.2, 0.5, 0.4, 5000000, 20000000};
  const Time sp = 1234567;
  const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, sp, sp + 30000000);
  REQUIRE(t.grid().segment_count() == 3);
  CHECK(t.segment_form(0) == SegmentForm::FLAT_LINE);
  CHECK(t.segment_form(1) == SegmentForm::RK4);
  CHECK(t.segment_form(2) == SegmentForm::FLAT_LINE);
  CHECK(t.grid().segment_begin(1) == sp + 5000000);
  CHECK(t.grid().segment_end(1) == sp + 20000000);
  double err = 0.0;
  for (int i = 0; i <= 3000; ++i) {
    const Time rel = 10000 * i;
    const Kin k = t.query_enu(sp + rel);
    const double tw = sim::to_seconds(std::min<Time>(std::max<Time>(rel - 5000000, 0), 15000000));
    const double chi = 0.3 + (0.2 / 0.5) * (std::sin(0.5 * tw + 0.4) - std::sin(0.4));
    err = std::max(err, std::fabs(geo::wrap_pi(t.course_rad(k.p, k.v) - chi)));
  }
  CHECK(err <= 1e-9);
  CHECK(tt::norm3(t.query_enu(sp + 4999999).a) == 0.0);
  CHECK(tt::norm3(t.query_enu(sp + 20000000).a) == 0.0);
  CHECK(std::fabs(tt::norm3(t.query_enu(sp + 5000000).a) - 250.0 * 0.2 * std::cos(0.4)) <= 1e-9);
}

TEST_CASE("TV-TGT-013 WEAVE", "[targets][airrand][TV-TGT-013]") {
  const AircraftModelParams prm;
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);
  AircraftMotion m;
  m.init = AircraftInit{0.0, 0.0, 1000.0, 250.0, 0.0, 0.0};
  m.weave = WeaveSpec{0.2, 0.5, 0.0, 0, 30000000};
  Findings f;
  CHECK(check_weave(prm, *m.weave, 250.0, 0, f, 1));
  const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 0, 30000000);
  REQUIRE(t.segment_form(0) == SegmentForm::RK4);
  // 3 001 times at 10 ms (nodes and Hermite points); the independent Python reference sampled the 601 grid nodes only and
  // used the constant v = 250 m/s in a_h, where 5.4.4 says the speed of the evaluated state.
  double err = 0.0, err_nodes = 0.0, dv = 0.0;
  for (int i = 0; i <= 3000; ++i) {
    const Time tu = 10000 * i;
    const Kin k = t.query_enu(tu);
    const double chi_cf = (0.2 / 0.5) * (std::sin(0.5 * sim::to_seconds(tu)) - std::sin(0.0));
    const double e = std::fabs(geo::wrap_pi(t.course_rad(k.p, k.v) - chi_cf));
    err = std::max(err, e);
    if (tu % 50000 == 0) err_nodes = std::max(err_nodes, e);
    dv = std::max(dv, std::fabs(tt::norm3(k.v) - 250.0));
  }
  const Kin end = t.query_enu(30000000);
  std::printf("TV-TGT-013: course error %.3e rad (grid nodes only %.3e), speed error %.3e m/s, p(30 s) (%.7f, %.7f, %.7f)\n",
              err, err_nodes, dv, end.p.v[0], end.p.v[1], end.p.v[2]);
  CHECK(err <= 1e-9);  // computed 5.3e-11 (nodes only)
  CHECK(dv <= 1e-6);
  CHECK(std::fabs(end.p.v[0] - 345.1545085) <= 1e-3);
  CHECK(std::fabs(end.p.v[1] - 7193.2324378) <= 1e-3);
  CHECK(std::fabs(end.p.v[2] - 1000.0) <= 1e-3);
  CHECK(std::fabs(tt::norm3(t.query_enu(0).a) - 50.0) <= 1e-9);  // a_h step at the start (5.4.4)
  // conditions of 5.4.4
  Findings g;
  CHECK_FALSE(check_weave(prm, WeaveSpec{0.9, 0.5, 0.0, 0, 30000000}, 250.0, 0, g, 1));  // A_w >= omega pi / 2 and A_w v0 > a_lat
  CHECK(count_rule(g, kRuleCfgCrossKey) == 1);
  CHECK(count_rule(g, kRuleScnGenParam) == 1);
}

TEST_CASE("TV-TGT-014 axis-wise Singer velocity spread (EQ-05-026)", "[targets][airrand][TV-TGT-014]") {
  auto sd = [](double sigma, double tau, double T) { return std::sqrt(2.0 * sigma * sigma * tau * (T - tau * (1.0 - std::exp(-T / tau)))); };
  CHECK(std::fabs(sd(30.0, 20.0, 60.0) - 1214.8) <= 0.1);
  CHECK(std::fabs(sd(30.0, 20.0, 180.0) - 2400.0) <= 0.1);
}
