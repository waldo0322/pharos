// SPDX-License-Identifier: MIT
// MDL-TGT-AIRSEG-v1 (CH05 5.2): TV-TGT-005, TV-TGT-006, TV-TGT-010, the macro rules of 5.2.7 and the checks of
// 5.2.3, 5.2.8 and 5.10.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "core/constants.hpp"
#include "targets_test_util.hpp"
#include "world/target/aircraft_seg.hpp"

using sim::Time;
using sim::Vec;
using sim::TimeConv;
using namespace sim::world::target;
namespace geo = sim::geo;

namespace {

constexpr double kG0 = sim::constants::g0_mps2;

AircraftMotion level_motion(double alt, double speed, double course_rad, double a_h) {
  AircraftMotion m;
  m.init = AircraftInit{0.0, 0.0, alt, speed, course_rad, 0.0};
  if (a_h != 0.0) m.a_h = {Breakpoint{0, a_h}};
  return m;
}

double max_pos_diff(const AircraftTruth& a, const AircraftTruth& b, Time t_end, int n) {
  double d = 0.0;
  for (int i = 0; i <= n; ++i) {
    const Time t = t_end / n * i;
    d = std::max(d, tt::dist3(a.query_enu(t).p, b.query_enu(t).p));
  }
  return d;
}

}  // namespace

TEST_CASE("Internal constants of the aircraft truth (5.1a.8, 5.2.9)", "[targets][airseg]") {
  STATIC_REQUIRE(kAircraftTruthStepUs == 50000);     // h_ac, target_model.aircraft.truth_step_us
  STATIC_REQUIRE(kAircraftMinSpeedMps == 50.0);      // v_min, target_model.aircraft.min_speed_mps
  STATIC_REQUIRE(kAircraftLevelVzTolMps == 1.0e-6);  // epsilon_vz, target_model.aircraft.level_vz_tol_mps
  // the truth grid of every aircraft has the step h_ac
  const AircraftTruth t(AircraftModelParams{}, tt::site_deg(37.0, 127.0, 0.0), geo::EarthVariant::Flat,
                        level_motion(3000.0, 250.0, 0.0, 0.0), 0, 1000000);
  CHECK(t.grid().step_us() == kAircraftTruthStepUs);
}

TEST_CASE("TV-TGT-010 n-g turn interpretation (EQ-05-016)", "[targets][airseg][TV-TGT-010]") {
  struct Row { double n, lateral, loadfactor; };
  const Row rows[] = {{2, 19.6133, 16.98561605204533},       {2.5, 24.516625, 22.46985796946934},
                      {3, 29.41995, 27.737394862892227},     {4, 39.2266, 37.980992132084964},
                      {5, 49.03325, 48.0425771721293},       {6, 58.8399, 58.016923804933846},
                      {7, 68.64655, 67.94246420818132}};
  for (const Row& r : rows) {
    CHECK(std::fabs(ng_accel(AirsegVariant::LATERAL, r.n) - r.lateral) <= 1e-9);
    CHECK(std::fabs(ng_accel(AirsegVariant::LOADFACTOR, r.n) - r.loadfactor) <= 1e-9);
  }
  // 5.2.6: LATERAL exceeds LOADFACTOR by 15.5 % at n = 2 and 1.0 % at n = 7
  CHECK(std::fabs(19.6133 / 16.98561605204533 - 1.155) < 5e-4);
  CHECK(std::fabs(68.64655 / 67.94246420818132 - 1.010) < 5e-4);
}

TEST_CASE("The load factor of a turn needs a positive lateral acceleration (5.2.6)", "[targets][airseg]") {
  const double above_1 = std::nextafter(1.0, 2.0);
  CHECK(ng_fault(AirsegVariant::LATERAL, 0.01) == nullptr);
  CHECK(ng_fault(AirsegVariant::LOADFACTOR, above_1) == nullptr);
  CHECK(ng_accel(AirsegVariant::LOADFACTOR, above_1) > 0.0);
  for (const double n : {0.0, -3.0, std::numeric_limits<double>::quiet_NaN()}) {
    REQUIRE(ng_fault(AirsegVariant::LATERAL, n) != nullptr);
    CHECK(std::string(ng_fault(AirsegVariant::LATERAL, n)) == "not positive");
  }
  for (const double n : {1.0, 0.5, 0.0, -1.0, -3.0, std::numeric_limits<double>::quiet_NaN()}) {
    REQUIRE(ng_fault(AirsegVariant::LOADFACTOR, n) != nullptr);
    CHECK(std::string(ng_fault(AirsegVariant::LOADFACTOR, n)) == "not above 1 (LOADFACTOR)");
  }
}

TEST_CASE("TV-TGT-005 FLAT closed-form turn", "[targets][airseg][TV-TGT-005]") {
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);
  const AircraftModelParams prm;
  const AircraftMotion m = level_motion(2000.0, 300.0, 0.0, 68.64655);
  const AircraftTruth closed(prm, site, geo::EarthVariant::Flat, m, 0, 30000000);
  REQUIRE(closed.grid().segment_count() == 1);
  CHECK(closed.segment_form(0) == SegmentForm::FLAT_TURN);
  const Kin k = closed.query_enu(30000000);
  CHECK(std::fabs(k.p.v[0] - 215.46503359) <= 1e-6);
  CHECK(std::fabs(k.p.v[1] - 720.1052622) <= 1e-6);
  CHECK(std::fabs(k.p.v[2] - 2000.0) <= 1e-6);
  CHECK(std::fabs(k.v.v[0] - 164.77580629) <= 1e-6);
  CHECK(std::fabs(k.v.v[1] - 250.69689599) <= 1e-6);
  CHECK(std::fabs(k.v.v[2]) <= 1e-6);

  // REQ-TGT-009 / TST-TGT-009: query equals EQ-05-013 within 1e-9 m (formula written out here)
  const double w = 68.64655 / 300.0, rad = 300.0 / w;
  double dq = 0.0;
  for (int i = 0; i <= 300; ++i) {
    const Time t = 100000 * i;
    const double chi = w * sim::to_seconds(t);
    dq = std::max(dq, tt::dist3(closed.query_enu(t).p, tt::vec(rad * (1.0 - std::cos(chi)), rad * std::sin(chi), 2000.0)));
  }
  CHECK(dq <= 1e-9);

  // RK4 grid (h = 50 ms) without the closed-form decision: within 1e-4 m of the closed form (computed 4.6e-7 m)
  const AircraftTruth grid(prm, site, geo::EarthVariant::Flat, m, 0, 30000000, AircraftBuildOptions{false});
  CHECK(grid.segment_form(0) == SegmentForm::RK4);
  const double d = max_pos_diff(grid, closed, 30000000, 3000);
  std::printf("TV-TGT-005: |query - EQ-05-013| %.2e m, |RK4 grid - closed| %.2e m, p(30) (%.8f, %.8f), v(30) (%.8f, %.8f)\n", dq, d,
              k.p.v[0], k.p.v[1], k.v.v[0], k.v.v[1]);
  CHECK(d <= 1e-4);
  CHECK(d >= 1e-7);  // the RK4 error is visible and of the stated size (4.6e-7)
  CHECK(d <= 1e-6);
}

TEST_CASE("TV-TGT-006 CURVED-SPHERE level flight", "[targets][airseg][TV-TGT-006]") {
  const geo::Site site = tt::site_deg(0.0, 0.0, 0.0);
  CHECK(tt::rel_close(site.rg_m, 6356752.314245179, 1e-15));
  const AircraftModelParams prm;
  struct Case { double a_h; Time t_end; Vec<3> p; double grid_closed_max; };
  const Case cases[] = {{0.0, 600000000, tt::vec(0.0, 179975.9616282463, -547.499487050809), 2.5e-8},
                        {4.0 * kG0, 60000000, tt::vec(2274.489683906799, 2294.2752745637003, 1999.1793198939413), 8.7e-8}};
  for (const Case& c : cases) {
    const AircraftMotion m = level_motion(2000.0, 300.0, 0.0, c.a_h);
    const AircraftTruth closed(prm, site, geo::EarthVariant::CurvedSphere, m, 0, c.t_end);
    CHECK(closed.segment_form(0) == SegmentForm::SPHERE_ROTATION);
    const Kin k = closed.query_enu(c.t_end);
    for (int i = 0; i < 3; ++i) CHECK(std::fabs(k.p.v[i] - c.p.v[i]) <= 1e-6);
    const AircraftTruth grid(prm, site, geo::EarthVariant::CurvedSphere, m, 0, c.t_end, AircraftBuildOptions{false});
    double dh_closed = 0.0, dh_grid = 0.0;
    for (int i = 0; i <= 3000; ++i) {
      const Time t = c.t_end / 3000 * i;
      dh_closed = std::max(dh_closed, std::fabs(closed.altitude_m(closed.query_enu(t).p) - 2000.0));
      dh_grid = std::max(dh_grid, std::fabs(grid.altitude_m(grid.query_enu(t).p) - 2000.0));
    }
    CHECK(dh_closed <= 1e-6);  // computed 9.3e-10 (great circle), 4.7e-9 (small circle)
    CHECK(dh_grid <= 1e-6);    // computed 9.3e-10
    const double d = max_pos_diff(grid, closed, c.t_end, 3000);
    std::printf("TV-TGT-006 a_h %.4f: p(T) diff (%.1e, %.1e, %.1e) m, altitude drift closed %.1e grid %.1e m, |grid - closed| %.1e m\n",
                c.a_h, k.p.v[0] - c.p.v[0], k.p.v[1] - c.p.v[1], k.p.v[2] - c.p.v[2], dh_closed, dh_grid, d);
    CHECK(d <= 1e-4);
    CHECK(d <= 10.0 * c.grid_closed_max);
  }
}

TEST_CASE("EQ-05-012 initial state on the curvature sphere", "[targets][airseg]") {
  const geo::Site site = tt::site_deg(37.0, 127.0, 120.0);
  AircraftInit in{30000.0, 40000.0, 3000.0, 250.0, geo::deg_to_rad(200.0), geo::deg_to_rad(5.0)};
  AircraftMotion m;
  m.init = in;
  m.q = {Breakpoint{0, 0.0}};
  const AircraftTruth t(AircraftModelParams{}, site, geo::EarthVariant::CurvedSphere, m, 0, 1000000);
  const Kin k = t.query_enu(0);
  CHECK(std::fabs(t.altitude_m(k.p) - 3000.0) <= 1e-6);
  CHECK(std::fabs(tt::norm3(k.v) - 250.0) <= 1e-9);
  CHECK(std::fabs(geo::wrap_pi(t.course_rad(k.p, k.v) - in.course_rad)) <= 1e-12);
  CHECK(std::fabs(t.path_angle_rad(k.p, k.v) - in.path_angle_rad) <= 1e-12);
  const geo::SphereCoords sc = geo::enu_to_sphere(site, k.p);
  CHECK(std::fabs(sc.psi_rad * site.rg_m - 50000.0) <= 1e-6);  // arc distance s on the sphere
}

TEST_CASE("TURN, PITCH and LEVEL expansion (EQ-05-017, EQ-05-019, EQ-10-007)", "[targets][airseg][macro]") {
  const AircraftModelParams prm;
  Findings f;
  ExpandedChannels out;
  const std::vector<Macro> macros = {make_turn(10000000, 20000000, +1, 30.0),
                                     make_turn_peak(40000000, 50000000, -1, 20.0, 25.0),
                                     make_pitch_tri(5000000, 6000000, 8000000, sim::geo::deg_to_rad(5.0)),
                                     make_level(make_pitch_trap(30000000, 31000000, 32000000, 34000000, 0.0))};
  REQUIRE(expand_macros(prm, 0.0, {}, {}, {}, macros, out, f, 7));
  CHECK(f.empty());
  const Channel ah_expect = {{10000000, 0.0}, {11900000, 30.0}, {20000000, 30.0}, {23500000, 0.0},
                             {40000000, 0.0}, {41900000, -25.0}, {43400000, -20.0}, {50000000, -20.0}, {53500000, 0.0}};
  REQUIRE(out.a_h.size() == ah_expect.size());
  for (std::size_t i = 0; i < ah_expect.size(); ++i) {
    CHECK(out.a_h[i].t_us == ah_expect[i].t_us);
    CHECK(out.a_h[i].value == ah_expect[i].value);
  }
  // LEVEL returns the path angle to 0: the composed q integrates to -gamma_0 = 0 after the second pulse
  REQUIRE(out.q.size() == 7);
  CHECK(std::fabs(channel_integral(out.q, 0, 8000000) - sim::geo::deg_to_rad(5.0)) <= 1e-15);
  CHECK(std::fabs(channel_integral(out.q, 0, 40000000)) <= 1e-16);
  CHECK(out.q[4].value == out.q[5].value);  // trapezoid plateau

  // EQ-10-007: explicit breakpoints and a macro on the same channel are added
  ExpandedChannels out2;
  REQUIRE(expand_macros(prm, 0.0, {}, Channel{{0, 1.0}, {100000000, 1.0}}, {}, {make_turn(10000000, 20000000, +1, 30.0)},
                        out2, f, 7));
  CHECK(channel_value(out2.a_h, 5000000) == 1.0);
  CHECK(channel_value(out2.a_h, 15000000) == 31.0);
  CHECK(channel_value(out2.a_h, 60000000) == 1.0);
}

TEST_CASE("SCN_MACRO rules of 5.2.2 and 5.2.7", "[targets][airseg][macro]") {
  const AircraftModelParams prm;
  ExpandedChannels out;
  {
    AircraftModelParams p0 = prm;
    p0.overshoot_us = 0;  // a peak TURN with tau_o = 0 would be a step
    Findings f;
    CHECK_FALSE(expand_macros(p0, 0.0, {}, {}, {}, {make_turn_peak(1000000, 9000000, 1, 20.0, 25.0)}, out, f, 3));
    CHECK(count_rule(f, kRuleScnMacro) == 1);
  }
  {
    Findings f;  // t_on + tau_r > t_off
    CHECK_FALSE(expand_macros(prm, 0.0, {}, {}, {}, {make_turn(1000000, 2000000, 1, 20.0)}, out, f, 3));
    CHECK(count_rule(f, kRuleScnMacro) == 1);
  }
  {
    Findings f;  // the second turn starts before t_off + tau_f of the first
    CHECK_FALSE(expand_macros(prm, 0.0, {}, {},
                              {}, {make_turn(1000000, 9000000, 1, 20.0), make_turn(11000000, 20000000, -1, 20.0)}, out, f, 3));
    CHECK(count_rule(f, kRuleScnMacro) == 1);
  }
  {
    Findings f;  // starting exactly at t_off + tau_f is allowed (the two zero points merge)
    CHECK(expand_macros(prm, 0.0, {}, {}, {}, {make_turn(1000000, 9000000, 1, 20.0), make_turn(12500000, 20000000, -1, 20.0)},
                        out, f, 3));
    CHECK(out.a_h.size() == 7);
  }
  {
    Findings f;  // PITCH-TRI times not increasing
    CHECK_FALSE(expand_macros(prm, 0.0, {}, {}, {}, {make_pitch_tri(5000000, 5000000, 8000000, 0.1)}, out, f, 3));
    CHECK(count_rule(f, kRuleScnMacro) == 1);
  }
  {
    Findings f;  // explicit breakpoints at the same time
    CHECK_FALSE(expand_macros(prm, 0.0, Channel{{0, 1.0}, {0, 2.0}}, {}, {}, {}, out, f, 3));
    CHECK(count_rule(f, kRuleScnMacro) == 1);
  }
}

TEST_CASE("Maneuver times stay in the time range after spawn and the ramps of a turn (CH03 3.1.1)",
          "[targets][airseg][macro]") {
  const AircraftModelParams prm;  // tau_r = 1.9 s, tau_o = 1.5 s, tau_f = 3.5 s
  const Time spawn = 7000000;
  const Time last = 4611686018427387903 - spawn;  // the last relative time: 2^62 - 1 us after the spawn time is added
  // Each input at the last time that fits, and 1 us later.
  for (const Time late : {Time{0}, Time{1}}) {
    INFO(late << " us after the last time");
    const std::vector<Macro> macros = {make_turn(last - 1900000 + late, 0, +1, 20.0),
                                       make_turn_peak(last - 3400000 + late, 0, +1, 20.0, 25.0),
                                       make_turn(0, last - 3500000 + late, +1, 20.0),
                                       make_pitch_tri(0, 1, last + late, 0.1),
                                       make_pitch_trap(0, 1, last + late, 2, 0.1)};
    for (const Macro& m : macros) {
      Findings f;
      CHECK(check_maneuver_times(prm, spawn, {}, {}, {}, {m}, f, 3) == (late == 0));
      CHECK(count_rule(f, kRuleScnMacro) == static_cast<std::size_t>(late));
    }
    for (std::size_t i = 0; i < 3; ++i) {
      std::vector<Channel> lists(3);
      lists[i] = {{0, 1.0}, {last + late, 0.0}};
      Findings f;
      CHECK(check_maneuver_times(prm, spawn, lists[0], lists[1], lists[2], {}, f, 3) == (late == 0));
      CHECK(count_rule(f, kRuleScnMacro) == static_cast<std::size_t>(late));
    }
  }
  // Every list and every macro with a bad time has its own finding, and nothing is expanded.
  ExpandedChannels out;
  Findings f;
  CHECK_FALSE(expand_macros(prm, 0.0, Channel{{-1, 1.0}, {-2, 1.0}}, Channel{{0, 1.0}}, Channel{{5, 0.1}, {5, 0.1}},
                            {make_turn(-1, -2, 1, 20.0), make_turn(1000000, 9000000, 1, 20.0),
                             make_pitch_tri(1, 2, 4611686018427387904, 0.1)},
                            out, f, 3));
  CHECK(f.size() == 4);
  CHECK(count_rule(f, kRuleScnMacro) == 4);
  CHECK(out.a_t.empty());
  CHECK(out.a_h.empty());
  CHECK(out.q.empty());
}

TEST_CASE("W-AIRLIM, SCN_ALT_NEG and SCN_AIRCRAFT_DOMAIN (5.2.3, 5.2.8, 5.10)", "[targets][airseg][checks]") {
  const AircraftModelParams prm;
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);
  {
    // REQ-TGT-011: a 70 m/s^2 plateau turn gives one W-AIRLIM and the run continues (warning)
    ExpandedChannels ch;
    Findings f;
    REQUIRE(expand_macros(prm, 0.0, {}, {}, {}, {make_turn(10000000, 20000000, +1, 70.0)}, ch, f, 4));
    AircraftMotion m;
    m.init = AircraftInit{0.0, 50000.0, 3000.0, 300.0, 0.0, 0.0};
    m.a_h = ch.a_h;
    const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 0, 60000000);
    t.report(f, 4);
    REQUIRE(count_rule(f, kRuleScnAirlim) == 1);
    CHECK(f.back().severity == Severity::Warning);
    CHECK(std::fabs(t.checks().max_an_mps2 - 70.0) <= 1e-12);
    CHECK_FALSE(has_error(f));
  }
  {
    // exactly 7 g0 is not a violation (relative margin 1e-9)
    Findings f;
    const AircraftTruth t(prm, site, geo::EarthVariant::Flat, level_motion(3000.0, 300.0, 0.0, 7.0 * kG0), 0, 10000000);
    t.report(f, 4);
    CHECK(f.empty());
  }
  {
    // FLAT straight descent through the ground: closed-form line, caught by the end-state check (5.2.3, 5.2.5)
    AircraftMotion m;
    m.init = AircraftInit{0.0, 50000.0, 100.0, 200.0, 0.0, geo::deg_to_rad(-10.0)};
    const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 0, 10000000);
    CHECK(t.segment_form(0) == SegmentForm::FLAT_LINE);
    Findings f;
    t.report(f, 5);
    CHECK(count_rule(f, kRuleScnAltNeg) == 1);
  }
  {
    // deceleration below v_min = 50 m/s on the RK4 grid
    AircraftMotion m;
    m.init = AircraftInit{0.0, 50000.0, 3000.0, 200.0, 0.0, 0.0};
    m.a_t = {Breakpoint{0, -10.0}};
    const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 0, 16000000);
    Findings f;
    t.report(f, 6);
    CHECK(count_rule(f, kRuleScnAircraftDomain) == 1);
    CHECK(t.checks().first_domain_us == 15050000);  // first node with v < 50 m/s (v = 200 - 10 t)
  }
}

TEST_CASE("Boundaries of the checks: margin, |a_t|, |gamma|, level tolerance (5.2.3, 5.2.5, 5.2.8)", "[targets][airseg][checks]") {
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);
  {
    // relative margin 1e-9 of 5.2.8: a_h = 50 (1 + 5e-10) against a_lat,max = 50 is inside it, 50 (1 + 2e-9) is not
    for (const double f : {1.0 + 5e-10, 1.0 + 2e-9}) {
      AircraftModelParams prm;
      prm.lat_limit_mps2 = 50.0;
      AircraftMotion m;
      m.init = AircraftInit{0.0, 50000.0, 3000.0, 300.0, 0.0, 0.0};
      m.a_h = {Breakpoint{0, 50.0 * f}};
      const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 0, 5000000);
      Findings fs;
      t.report(fs, 1);
      CHECK(count_rule(fs, kRuleScnAirlim) == (f > 1.0 + 1e-9 ? 1u : 0u));
    }
  }
  {
    // |a_t| above a_lon,max = 2 g0: the ramp to 25 m/s^2 over 1 s passes 19.6133 first at the node 0.8 s (a_t = 20)
    const AircraftModelParams prm;
    AircraftMotion m;
    m.init = AircraftInit{0.0, 50000.0, 3000.0, 200.0, 0.0, 0.0};
    m.a_t = {Breakpoint{0, 0.0}, Breakpoint{1000000, 25.0}, Breakpoint{2000000, 0.0}};
    const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 0, 5000000);
    Findings fs;
    t.report(fs, 1);
    CHECK(count_rule(fs, kRuleScnAirlim) == 1);
    CHECK_FALSE(has_error(fs));
    CHECK(t.checks().first_airlim_us == 800000);
    CHECK(t.checks().max_abs_at_mps2 == 25.0);
  }
  {
    // |gamma| > 80 deg: a PITCH-TRI to +85 deg over [1 s, 11 s] (gamma on the falling half 85 - 8.5 (11 - t)^2 / 5 deg)
    // passes 80 deg first at the node 9.3 s
    const AircraftModelParams prm;
    ExpandedChannels ch;
    Findings fs;
    REQUIRE(expand_macros(prm, 0.0, {}, {}, {}, {make_pitch_tri(1000000, 6000000, 11000000, geo::deg_to_rad(85.0))}, ch,
                          fs, 1));
    AircraftMotion m;
    m.init = AircraftInit{0.0, 50000.0, 3000.0, 250.0, 0.0, 0.0};
    m.q = ch.q;
    const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 0, 12000000);
    t.report(fs, 1);
    CHECK(count_rule(fs, kRuleScnAircraftDomain) == 1);
    CHECK(t.checks().first_domain_us == 9300000);
    CHECK(std::fabs(t.checks().max_abs_gamma_rad - geo::deg_to_rad(85.0)) <= 1e-9);
  }
  {
    // condition 2 of 5.2.5 uses epsilon_vz (level_vz_tol_mps, 1e-6 m/s): start v_z = 1e-5 m/s (above it) and 1e-7 m/s
    // (below it) with a constant a_h
    for (const double vz : {1.0e-5, 1.0e-7}) {
      const AircraftModelParams prm;
      AircraftMotion m;
      m.init = AircraftInit{0.0, 50000.0, 3000.0, 250.0, 0.0, std::asin(vz / 250.0)};
      m.a_h = {Breakpoint{0, 20.0}};
      const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 0, 5000000);
      if (vz > kAircraftLevelVzTolMps) {
        CHECK(t.segment_form(0) == SegmentForm::RK4);
      } else {
        CHECK(t.segment_form(0) == SegmentForm::FLAT_TURN);
        CHECK(t.initial_state().v[5] != 0.0);
        CHECK(t.query_enu(0).v.v[2] == 0.0);  // the levelled start velocity is what a query at b_j returns
      }
    }
  }
}

TEST_CASE("A target at the minimum speed of 50 m/s passes on every course and in a turn (5.2.3)",
          "[targets][airseg][checks]") {
  // The checked speed is the norm of the velocity components, which can round to a value just below 50 m/s.
  const AircraftModelParams prm;
  const geo::Site site = tt::site_deg(0.0, 0.0, 0.0);
  const auto domain_findings = [&](geo::EarthVariant earth, double speed_mps, double course_deg, Channel a_t = {},
                                   Channel a_h = {}, Time t_end_us = 10000000) {
    AircraftMotion m;
    m.init = AircraftInit{0.0, 60000.0, 3000.0, speed_mps, geo::deg_to_rad(course_deg), 0.0};
    m.a_t = std::move(a_t);
    m.a_h = std::move(a_h);
    const AircraftTruth t(prm, site, earth, m, 0, t_end_us);
    Findings f;
    t.report(f, 1);
    return count_rule(f, kRuleScnAircraftDomain);
  };
  for (const geo::EarthVariant earth : {geo::EarthVariant::Flat, geo::EarthVariant::CurvedSphere}) {
    for (int i = 0; i < 24; ++i) {
      INFO((earth == geo::EarthVariant::Flat ? "FLAT" : "CURVED-SPHERE") << ", course " << 15 * i << " deg");
      CHECK(domain_findings(earth, 50.0, 15.0 * i) == 0);
      // The declared speed is compared exactly.
      CHECK(domain_findings(earth, std::nextafter(50.0, 0.0), 15.0 * i) == 1);
    }
    // The integration of a 7 g turn at 50 m/s loses about 1e-7 of the speed.
    const double a = 7.0 * kG0;
    CHECK(domain_findings(earth, 50.0, 0.0, {}, Channel{{0, 0.0}, {500000, a}, {5000000, a}, {5500000, 0.0}}) == 0);
  }
  // The margin of a calculated speed is 1e-5 of 50 m/s. A deceleration for 1 s from 60 m/s ends inside or outside it.
  const auto after_braking = [&](double shortfall) {
    return domain_findings(geo::EarthVariant::Flat, 60.0, 0.0, Channel{{0, -(10.0 + 50.0 * shortfall)}}, {}, 1000000);
  };
  CHECK(after_braking(5e-6) == 0);
  CHECK(after_braking(2e-5) == 1);
}

TEST_CASE("A target that starts at 0 m passes at every distance (5.1a.4)", "[targets][airseg][checks]") {
  // On the sphere the checked altitude is a difference of two lengths of about 6,000 km.
  const AircraftModelParams prm;
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);
  const auto altitude_findings = [&](geo::EarthVariant earth, double y_m, double alt_m) {
    AircraftMotion m;
    m.init = AircraftInit{0.0, y_m, alt_m, 250.0, geo::deg_to_rad(70.0), 0.0};
    m.a_h = Channel{{0, 0.0}, {20000000, 60.0}, {60000000, -60.0}};
    const AircraftTruth t(prm, site, earth, m, 0, 60000000);
    Findings f;
    t.report(f, 1);
    return count_rule(f, kRuleScnAltNeg);
  };
  for (const geo::EarthVariant earth : {geo::EarthVariant::Flat, geo::EarthVariant::CurvedSphere}) {
    for (int km = 5; km <= 100; km += 5) {
      INFO((earth == geo::EarthVariant::Flat ? "FLAT" : "CURVED-SPHERE") << ", " << km << " km");
      CHECK(altitude_findings(earth, 1000.0 * km, 0.0) == 0);
      CHECK(altitude_findings(earth, 1000.0 * km, -1.0e-5) == 1);
    }
  }
}

TEST_CASE("A level turn whose acceleration overflows is SCN_AIRCRAFT_DOMAIN at its start (5.1a.4, 5.2.3)",
          "[targets][airseg][checks]") {
  // a_h = 1.7e308 m/s^2 is finite, but the magnitude of the acceleration is not.
  const AircraftTruth t(AircraftModelParams{}, tt::site_deg(37.0, 127.0, 0.0), geo::EarthVariant::Flat,
                        level_motion(3000.0, 50.0, 0.0, 1.7e308), 0, 180000000);
  REQUIRE(t.segment_form(0) == SegmentForm::FLAT_TURN);
  CHECK(t.checks().first_nonfinite_us == 0);
  CHECK(t.checks().first_limit_us == -1);
  Findings f;
  t.report(f, 1);
  REQUIRE(f.size() == 1);
  CHECK(f[0].rule == std::string(kRuleScnAircraftDomain));
  CHECK(f[0].severity == Severity::Error);
}

TEST_CASE("A grid node that is not finite is SCN_AIRCRAFT_DOMAIN (5.2.3, CH03 3.7.1 #16)", "[targets][airseg][checks]") {
  // v_0 = v_min = 50 m/s and a_t = -1000 m/s^2: the fourth RK4 stage of the first step has speed exactly 0, EQ-05-010
  // divides by it, and the node at 50 ms has a velocity of NaN. The explicit a_t value is legal (W-AIRLIM only).
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);
  const AircraftModelParams prm;
  AircraftMotion m;
  m.init = AircraftInit{0.0, 50000.0, 3000.0, 50.0, 0.0, 0.0};
  m.a_t = {Breakpoint{0, -1000.0}};
  const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 0, 1000000);
  REQUIRE(std::isnan(t.query_enu(50000).v.v[1]));
  Findings f;
  t.report(f, 1);
  CHECK(count_rule(f, kRuleScnAircraftDomain) == 1);
  CHECK(t.checks().first_domain_us == 50000);
  CHECK(t.checks().first_nonfinite_us == 50000);
  CHECK(t.checks().first_limit_us == -1);  // no finite node breaks the speed or angle limit
  CHECK(count_rule(f, kRuleScnAltNeg) == 0);  // the later all-NaN nodes add no altitude finding
  CHECK(count_rule(f, kRuleScnAirlim) == 1);
  CHECK(t.checks().first_airlim_us == 0);
  CHECK(has_error(f));
}

TEST_CASE("A grid node with a nonfinite acceleration keeps its speed check (5.2.3)", "[targets][airseg][checks]") {
  // 58 m/s and a_t = -1600 m/s^2: the only RK4 step, 36.25 ms long, ends with a speed of exactly 0. EQ-05-010 divides
  // by the speed, so the acceleration of this node is NaN.
  AircraftMotion m;
  m.init = AircraftInit{0.0, 50000.0, 3000.0, 58.0, 0.0, 0.0};
  m.a_t = {Breakpoint{0, -1600.0}};
  const AircraftTruth t(AircraftModelParams{}, tt::site_deg(37.0, 127.0, 0.0), geo::EarthVariant::Flat, m, 25000, 61250);
  CHECK(t.checks().min_speed_mps == 0.0);
  CHECK(t.checks().first_limit_us == 61250);
  CHECK(t.checks().first_domain_us == 61250);
  CHECK(t.checks().first_nonfinite_us == 61250);
  Findings f;
  t.report(f, 1);
  CHECK(count_rule(f, kRuleScnAircraftDomain) == 1);
}

TEST_CASE("query clamps to the lifetime and closed segments chain their end states (5.1.3, 5.2.5)", "[targets][airseg]") {
  const AircraftModelParams prm;
  const geo::Site site = tt::site_deg(37.0, 127.0, 0.0);
  ExpandedChannels ch;
  Findings f;
  REQUIRE(expand_macros(prm, 0.0, {}, {}, {}, {make_turn(10000000, 20000000, +1, 30.0)}, ch, f, 1));
  AircraftMotion m;
  m.init = AircraftInit{1000.0, 50000.0, 3000.0, 300.0, geo::deg_to_rad(45.0), 0.0};
  m.a_h = ch.a_h;
  const AircraftTruth t(prm, site, geo::EarthVariant::Flat, m, 5000000, 65000000);
  // segments: line [5, 15], ramp [15, 16.9], turn [16.9, 25], ramp [25, 28.5], line [28.5, 65] s
  REQUIRE(t.grid().segment_count() == 5);
  CHECK(t.segment_form(0) == SegmentForm::FLAT_LINE);
  CHECK(t.segment_form(1) == SegmentForm::RK4);
  CHECK(t.segment_form(2) == SegmentForm::FLAT_TURN);
  CHECK(t.segment_form(3) == SegmentForm::RK4);
  CHECK(t.segment_form(4) == SegmentForm::FLAT_LINE);
  const Kin a = t.query_enu(0), b = t.query_enu(5000000);
  CHECK(tt::bits(a.p.v[0]) == tt::bits(b.p.v[0]));
  const Kin c = t.query_enu(99000000), d = t.query_enu(65000000);
  CHECK(tt::bits(c.p.v[1]) == tt::bits(d.p.v[1]));
  // continuity across the closed/RK4 boundaries (no jump in position)
  for (Time tb : {15000000, 16900000, 25000000, 28500000}) {
    CHECK(tt::dist3(t.query_enu(tb - 1).p, t.query_enu(tb).p) <= 1e-3);
    CHECK(tt::dist3(t.query_enu(tb + 1).p, t.query_enu(tb).p) <= 1e-3);
  }
  CHECK(std::fabs(tt::norm3(t.query_enu(60000000).v) - 300.0) <= 1e-6);
}
