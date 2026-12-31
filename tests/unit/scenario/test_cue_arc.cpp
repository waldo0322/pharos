// SPDX-License-Identifier: MIT
// tests/unit/scenario/test_cue_arc.cpp: PD-LEVEL (CH10 10.3.8, TV-SCN-008) and the arc template (10.3.4, TV-SCN-011).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include <pharos/geo.hpp>

#include "core/geo/geo_internal.hpp"
#include "core/num/gammainv.hpp"
#include "unit/scenario/scenario_test_util.hpp"
#include "world/radar/link.hpp"
#include "world/radar/waveform.hpp"
#include "world/scenario/arc.hpp"
#include "world/scenario/cue_level.hpp"
#include "world/scenario/element.hpp"
#include "world/scenario/tree_access.hpp"

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
namespace scn = sim::world::scenario;
namespace radar = sim::world::radar;
namespace target = sim::world::target;

TEST_CASE("TV-SCN-008: PD-LEVEL S_req, the ten cue ranges, p* = 0.5 and the waveform-6 case", "[scenario][tv]") {
  const sim::num::EtaResult eta = sim::num::q_inverse(1, 1e-6);
  REQUIRE(eta.status == sim::num::Status::Ok);
  CHECK_THAT(eta.eta, WithinRel(13.815510557964274, 1e-15));
  const auto snr = scn::cue_snr_required(0.9, 1e-6, sim::num::Fluct::Scan, 2);
  REQUIRE(snr.has_value());
  CHECK(snr->halvings == 37);
  CHECK_THAT(snr->hi_db, WithinRel(17.295957281967276, 1e-12));
  CHECK_THAT(snr->s_req, WithinRel(53.65321220617159, 1e-9));
  const sim::num::PdResult pd = sim::num::pd_nci(1, eta.eta, sim::num::Fluct::Scan, 2, snr->s_req);
  CHECK_THAT(pd.pd, WithinRel(0.9000000000154608, 1e-9));
  // The N5 series and the SW3 k = 1 closed form (CH03 TV-EXE-009) give the same hi.
  const double omega0 = radar::omega0(radar::LinkVariant::PUBLISHED);
  CHECK(omega0 == 0x1.7ccb513534a81p+85);
  const double tau8 = radar::waveform(8).tau_e_s;
  const double sigma[10] = {4.0, 2.0, 1.9, 1.7, 1.5, 1.2, 1.0, 0.1, 0.01, 0.001};
  const double expect[10] = {141558.19879056065, 119035.78191275515, 117519.09284239105, 114296.32338030524,
                             110775.27705502776, 104764.78875979454, 100096.76229735876, 56288.54595756009,
                             31653.37552681221,  3718.0596788313337};
  for (int i = 0; i < 10; ++i) {
    const scn::CueRange r = scn::cue_range_from_snr(snr->s_req, omega0, tau8, sigma[i], 30000.0, 3);
    INFO("sigma = " << sigma[i]);
    CHECK_THAT(r.r_m, WithinRel(expect[i], 1e-9));
    CHECK_FALSE(r.clamped);
  }
  const auto half = scn::cue_snr_required(0.5, 1e-6, sim::num::Fluct::Scan, 2);
  REQUIRE(half.has_value());
  CHECK_THAT(half->hi_db, WithinRel(11.953714100891375, 1e-12));
  CHECK_THAT(scn::cue_range_from_snr(half->s_req, omega0, tau8, 1.0, 30000.0, 3).r_m,
             WithinRel(136136.97920860996, 1e-9));
  CHECK_THAT(scn::cue_range_from_snr(snr->s_req, omega0, radar::waveform(6).tau_e_s, 1.0, 30000.0, 3).r_m,
             WithinRel(70779.09939528033, 1e-9));
  // The clamp of 10.3.8 (W-CUECLAMP): 1e-6 m2 falls below 1000 m.
  const scn::CueRange tiny = scn::cue_range_from_snr(snr->s_req, omega0, tau8, 1e-6, 30000.0, 3);
  CHECK(tiny.clamped);
  CHECK(tiny.r_m == 1000.0);
}

TEST_CASE("TV-SCN-008: PD-LEVEL through stage S3 writes DECLARED and origin", "[scenario][tv]") {
  scntest::Case c;
  c.edit = [](std::string& s) { scntest::arc_pd_level(s); };
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  const auto& el = r.s->tree.find("target")->as_array()[0];
  CHECK(scn::detail::get_string(el, "cue_range_rule", "") == "DECLARED");
  CHECK(el.find("cue_pd") == nullptr);
  CHECK_THAT(scn::detail::get_real(el, "cue_range_m", 0.0), WithinRel(100096.76229735876, 1e-9));
  CHECK(scn::detail::get_string(el, "origin.cue_range_rule", "") == "PD-LEVEL");
  CHECK(scn::detail::get_real(el, "origin.cue_pd", 0.0) == 0.9);
  CHECK(r.s->targets[0].cue_range_m == scn::detail::get_real(el, "cue_range_m", 0.0));
}

TEST_CASE("PD-LEVEL: the bracket of 10.3.8 holds for Swerling 0 - 4 at the corners of the key ranges", "[scenario]") {
  // 10.3.8: h(-30) < 0 <= h(80) for p* in [0.5, 0.999] and P_fa in [1e-12, 1e-2]; a failure is an internal error.
  struct F {
    sim::num::Fluct fluct;
    std::int64_t m;
  };
  const F forms[] = {{sim::num::Fluct::None, 1}, {sim::num::Fluct::Scan, 1}, {sim::num::Fluct::Pulse, 1},
                     {sim::num::Fluct::Scan, 2}, {sim::num::Fluct::Pulse, 2}};  // SW0, SW1, SW2, SW3, SW4
  for (const F& f : forms) {
    for (const double p_star : {0.5, 0.999}) {
      for (const double pfa : {1e-12, 1e-2}) {
        INFO("fluct " << static_cast<int>(f.fluct) << " m " << f.m << " p* " << p_star << " P_fa " << pfa);
        const auto s = scn::cue_snr_required(p_star, pfa, f.fluct, f.m);
        REQUIRE(s.has_value());
        CHECK_FALSE(s->numbound);
        const sim::num::EtaResult eta = sim::num::q_inverse(1, pfa);
        REQUIRE(eta.status == sim::num::Status::Ok);
        CHECK(sim::num::pd_nci(1, eta.eta, f.fluct, f.m, s->s_req).pd >= p_star);
      }
    }
  }
  // Outside the key range the bracket can fail: P_d(-30 dB) >= p* for p* = 1e-7 (below the false-alarm level).
  CHECK_FALSE(scn::cue_snr_required(1e-7, 1e-6, sim::num::Fluct::Scan, 2).has_value());
}

TEST_CASE("EQ-10-013 with a changed STC exponent (reference key radar.stc.exponent)", "[scenario]") {
  const auto snr = scn::cue_snr_required(0.9, 1e-6, sim::num::Fluct::Scan, 2);
  REQUIRE(snr.has_value());
  const double omega0 = radar::omega0(radar::LinkVariant::PUBLISHED);
  const double tau8 = radar::waveform(8).tau_e_s;
  const double k = (omega0 * tau8) * 0.001;  // 0.001 m2: R4 = 17.8 km lies inside R_stc = 30 km
  const double r4 = std::pow(k / snr->s_req, 0.25);
  REQUIRE(r4 < 30000.0);
  // n = 3 (reference): (K / (S_req R_stc^3))^(1 / 1), the 10.3.8 operation order.
  CHECK(scn::cue_range_from_snr(snr->s_req, omega0, tau8, 0.001, 30000.0, 3).raw_m ==
        k / (snr->s_req * ((30000.0 * 30000.0) * 30000.0)));
  // n = 2: (K / (S_req R_stc^2))^(1 / 2); n = 0 (no STC gain): R4; n = 1: (K / (S_req R_stc))^(1 / 3).
  CHECK(scn::cue_range_from_snr(snr->s_req, omega0, tau8, 0.001, 30000.0, 2).raw_m ==
        std::pow(k / (snr->s_req * (30000.0 * 30000.0)), 1.0 / 2.0));
  CHECK(scn::cue_range_from_snr(snr->s_req, omega0, tau8, 0.001, 30000.0, 0).raw_m == std::pow(k / snr->s_req, 0.25));
  CHECK(scn::cue_range_from_snr(snr->s_req, omega0, tau8, 0.001, 30000.0, 1).raw_m ==
        std::pow(k / (snr->s_req * 30000.0), 1.0 / 3.0));
  // At the equal-SNR point of the two lines (R4 = R_stc) every exponent gives R_stc.
  for (const std::int64_t n : {0, 1, 2, 3}) {
    INFO("n = " << n);
    const double s_at = k / std::pow(30000.0, 4.0);
    CHECK_THAT(scn::cue_range_from_snr(s_at * (1.0 + 1e-12), omega0, tau8, 0.001, 30000.0, n).raw_m,
               WithinRel(30000.0, 1e-9));
  }
  // n >= 4: no range inside R_stc reaches S_req; the range is clamped to 1000 m (W-CUECLAMP).
  for (const std::int64_t n : {4, 8}) {
    const scn::CueRange r = scn::cue_range_from_snr(snr->s_req, omega0, tau8, 0.001, 30000.0, n);
    CHECK(r.raw_m == 0.0);
    CHECK(r.r_m == 1000.0);
    CHECK(r.clamped);
  }
  // Outside the STC range the exponent does not enter.
  CHECK(scn::cue_range_from_snr(snr->s_req, omega0, tau8, 1.0, 30000.0, 5).raw_m ==
        scn::cue_range_from_snr(snr->s_req, omega0, tau8, 1.0, 30000.0, 3).raw_m);
}

TEST_CASE("PD-LEVEL through S3 uses the run's reference link inputs and STC range (CH06 6.2)", "[scenario]") {
  const auto pd_level = [](std::string& s) {
    scntest::arc_pd_level(s);
    scntest::replace(s, "rcs_mean_m2 = 1.0", "rcs_mean_m2 = 0.01");
  };
  const auto snr = scn::cue_snr_required(0.9, 1e-6, sim::num::Fluct::Scan, 2);
  REQUIRE(snr.has_value());
  const double tau8 = radar::waveform(8).tau_e_s;
  struct Row {
    const char* set;
    radar::RadarReference ref;
  };
  radar::RadarReference pt2;
  pt2.pt_w = 2.0e6;
  radar::RadarReference stc60;
  stc60.stc_range_m = 60000.0;
  const Row rows[] = {{"", radar::RadarReference{}}, {"radar.pt_w=2000000.0", pt2}, {"radar.stc.range_m=60000.0", stc60}};
  for (const Row& row : rows) {
    INFO(row.set);
    scntest::Case c;
    c.edit = pd_level;
    if (row.set[0] != '\0') c.set_list = {row.set};
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->ok);
    const double expect = scn::cue_range_from_snr(snr->s_req, radar::omega0(radar::LinkVariant::PUBLISHED, row.ref), tau8,
                                                  0.01, row.ref.stc_range_m, row.ref.stc_exponent).r_m;
    const auto& el = r.s->tree.find("target")->as_array()[0];
    CHECK(scn::detail::get_real(el, "cue_range_m", 0.0) == expect);
  }
  // 0.01 m2: 31 653 m at the defaults (TV-SCN-008); twice the power gives 2^(1/4) of it; R_stc = 60 km moves the
  // target into the STC line.
  CHECK_THAT(scn::cue_range_from_snr(snr->s_req, radar::omega0(radar::LinkVariant::PUBLISHED), tau8, 0.01, 30000.0, 3).r_m,
             WithinRel(31653.37552681221, 1e-9));
}

namespace {

const sim::geo::Site& site0() {
  static const sim::geo::Site s = sim::geo::make_site(sim::geo::Lla{0.0, 0.0, 0.0}, 0.0, sim::geo::deg_to_rad(15.0));
  return s;
}

scn::ArcSpec tv011_arc(double r_a) {
  scn::ArcSpec a;
  a.slant_range_m = r_a;
  a.alt_m = 5000.0;
  a.speed_mps = 280.0;
  a.center_bearing_deg = 0.0;
  scn::ArcTurn t1;
  t1.t_on_us = 40000000;
  t1.has_n_g = true;
  t1.n_g = 3.0;
  scn::ArcTurn t2;
  t2.t_on_us = 110000000;
  t2.has_n_g = true;
  t2.n_g = 5.0;
  t2.away = true;
  a.turns = {t1, t2};
  return a;
}

}  // namespace

TEST_CASE("TV-SCN-011: arc expansion values (Algorithm 10.3)", "[scenario][tv][TST-SCN-014]") {
  const scn::ArcExpansion ex =
      scn::expand_arc(tv011_arc(90000.0), site0(), sim::geo::EarthVariant::CurvedSphere, 0.0, target::AircraftModelParams{}, 180000000);
  INFO((ex.errors.empty() ? std::string() : ex.errors.front()));
  REQUIRE(ex.ok);
  CHECK_THAT(ex.psi_rad, WithinRel(0.014130868525866393, 1e-12));
  CHECK_THAT(ex.s_a_m, WithinRel(89826.43120409556, 1e-12));
  CHECK_THAT(ex.a_arc_mps2, WithinRel(0.872050312999466, 1e-12));
  REQUIRE(ex.t_off_us.size() == 2);
  CHECK(ex.t_off_us[0] == 98919250);
  CHECK(ex.t_off_us[1] == 145127588);
  CHECK_THAT(ex.lambda_rad, WithinRel(0.24592144411755334, 1e-12));
  CHECK_THAT(sim::geo::rad_to_deg(ex.a0_rad), WithinRel(-7.045130419849066, 1e-12));
  CHECK_THAT(ex.x0_m, WithinRel(-11017.31138062511, 1e-12));
  CHECK_THAT(ex.y0_m, WithinRel(89148.22820901412, 1e-12));
  CHECK(ex.course_deg == 82.95417320080809);  // bit for bit (10.3.4 after Algorithm 10.3)
  const std::vector<target::Breakpoint> a_h = {
      {0, 0.872050312999466},           {40000000, 0.872050312999466}, {41900000, 29.41995},
      {98919250, 29.41995},             {102419250, 0.872050312999466}, {110000000, 0.872050312999466},
      {111900000, -49.033249999999995}, {145127588, -49.033249999999995}, {148627588, 0.872050312999466}};
  REQUIRE(ex.a_h.size() == a_h.size());
  for (std::size_t i = 0; i < a_h.size(); ++i) {
    CHECK(ex.a_h[i].t_us == a_h[i].t_us);
    CHECK_THAT(ex.a_h[i].value, WithinRel(a_h[i].value, 1e-12));
  }
  const scn::ArcExpansion ex125 =
      scn::expand_arc(tv011_arc(125000.0), site0(), sim::geo::EarthVariant::CurvedSphere, 0.0, target::AircraftModelParams{}, 180000000);
  REQUIRE(ex125.ok);
  CHECK(ex125.t_off_us[0] == 98941706);
  CHECK(ex125.t_off_us[1] == 145114115);
}

namespace {

struct ArcProps {
  double before_max_dev = 0.0;
  double after1_lo = 1e9, after1_hi = -1e9, after2_lo = 1e9, after2_hi = -1e9;
  double r_min = 1e9, r_max = -1e9, b_min = 1e9, b_max = -1e9, alt_dev = 0.0;
};

// Trajectory properties of TV-SCN-011 on the 20 Hz grid from the truth of the resolved scenario.
ArcProps arc_props(const scntest::Result& r, double r_a, std::int64_t t_off1, std::int64_t t_off2) {
  ArcProps p;
  const scn::ScenarioEnv& env = *r.s->env;
  const scn::ScenarioTarget& t = r.s->targets.at(0);
  const auto truth = scn::make_truth(env, t);
  const std::int64_t fall = 3500000;
  for (std::int64_t tm = 0; tm <= 180000000; tm += 50000) {
    const sim::Vec<3> pos = truth->query_enu(tm).p;
    const sim::geo::Rbe rbe = sim::geo::enu_to_rbe(env.geo.site, pos);
    const double dev = rbe.range_m - r_a;
    if (tm <= 40000000) p.before_max_dev = std::max(p.before_max_dev, std::fabs(dev));
    if (tm >= t_off1 + fall && tm < 110000000) {
      p.after1_lo = std::min(p.after1_lo, dev);
      p.after1_hi = std::max(p.after1_hi, dev);
    }
    if (tm >= t_off2 + fall) {
      p.after2_lo = std::min(p.after2_lo, dev);
      p.after2_hi = std::max(p.after2_hi, dev);
    }
    p.r_min = std::min(p.r_min, rbe.range_m);
    p.r_max = std::max(p.r_max, rbe.range_m);
    p.b_min = std::min(p.b_min, sim::geo::rad_to_deg(rbe.b_rad));
    p.b_max = std::max(p.b_max, sim::geo::rad_to_deg(rbe.b_rad));
    p.alt_dev = std::max(p.alt_dev, std::fabs(truth->altitude_m(pos) - 5000.0));
  }
  return p;
}

}  // namespace

TEST_CASE("TV-SCN-011: arc trajectory properties through stage S3 (90 km, 125 km)", "[scenario][tv][TST-SCN-014]") {
  scntest::Case c90;
  const scntest::Result r90 = scntest::resolve(c90);
  INFO(r90.lines());
  REQUIRE(r90.s.has_value());
  REQUIRE(r90.s->ok);
  const auto& el = r90.s->tree.find("target")->as_array()[0];
  CHECK(scn::detail::get_string(el, "kind", "") == "AIRCRAFT-SEGMENTS");
  CHECK(scn::detail::get_string(el, "origin.kind", "") == "AIRCRAFT-ARC");
  CHECK(el.find("arc") == nullptr);
  CHECK(scn::detail::get_real(el, "segments.course_deg", 0.0) == 82.95417320080809);
  CHECK_THAT(scn::detail::get_real(el, "derived.arc_s_m", 0.0), WithinRel(89826.43120409556, 1e-12));
  CHECK_THAT(scn::detail::get_real(el, "derived.arc_a_mps2", 0.0), WithinRel(0.872050312999466, 1e-12));
  CHECK_THAT(scn::detail::get_real(el, "derived.arc_a0_deg", 0.0), WithinRel(-7.045130419849066, 1e-12));
  const ArcProps p = arc_props(r90, 90000.0, 98919250, 145127588);
  CHECK(p.before_max_dev <= 1e-3);
  CHECK(p.after1_lo >= 14.2 - 1.0);
  CHECK(p.after1_hi <= 31.3 + 1.0);
  CHECK(p.after2_lo >= 24.1 - 1.0);
  CHECK(p.after2_hi <= 169.8 + 1.0);
  CHECK_THAT(p.r_min, WithinAbs(84677.0, 1.0));
  CHECK_THAT(p.r_max, WithinAbs(93232.7, 1.0));
  CHECK_THAT(p.b_min, WithinAbs(-7.05, 0.01));
  CHECK_THAT(p.b_max, WithinAbs(7.99, 0.01));
  CHECK(p.alt_dev < 1e-6);

  scntest::Case c125;
  c125.set_list = {"target[t1].arc.slant_range_m=125000.0"};
  const scntest::Result r125 = scntest::resolve(c125);
  INFO(r125.lines());
  REQUIRE(r125.s.has_value());
  REQUIRE(r125.s->ok);
  const ArcProps q = arc_props(r125, 125000.0, 98941706, 145114115);
  CHECK(q.before_max_dev <= 1e-3);
  CHECK(q.after1_lo >= 13.2 - 1.0);
  CHECK(q.after1_hi <= 25.6 + 1.0);
  CHECK(q.after2_lo >= 15.5 - 1.0);
  CHECK(q.after2_hi <= 120.8 + 1.0);
  CHECK_THAT(q.r_min, WithinAbs(119672.8, 1.0));
  CHECK_THAT(q.r_max, WithinAbs(128228.6, 1.0));
  CHECK(q.r_max < 135865.9);
  CHECK_THAT(q.b_min, WithinAbs(-5.07, 0.01));
  CHECK_THAT(q.b_max, WithinAbs(5.75, 0.01));
}

TEST_CASE("Arc template conditions give SCN_TEMPLATE", "[scenario]") {
  scn::ArcSpec a = tv011_arc(90000.0);
  a.turns[1].angle_deg = 90.0;  // not a multiple of 360
  const scn::ArcExpansion ex =
      scn::expand_arc(a, site0(), sim::geo::EarthVariant::CurvedSphere, 0.0, target::AircraftModelParams{}, 180000000);
  CHECK_FALSE(ex.ok);
  a = tv011_arc(90000.0);
  a.turns[1].t_on_us = 90000000;  // before the end of the first turn (TV-SCN-012 #22)
  CHECK_FALSE(scn::expand_arc(a, site0(), sim::geo::EarthVariant::CurvedSphere, 0.0, target::AircraftModelParams{}, 180000000).ok);
  a = tv011_arc(90000.0);
  a.turns[0].has_a_pl = true;  // both n_g and a_pl_mps2
  CHECK_FALSE(scn::expand_arc(a, site0(), sim::geo::EarthVariant::CurvedSphere, 0.0, target::AircraftModelParams{}, 180000000).ok);
}

TEST_CASE("SCN_TEMPLATE: a turn of an arc with an unusable value gets one message that names it (10.3.4)",
          "[scenario]") {
  struct Row {
    const char* variant;
    const char* from;  // the text of the first turn in SCN-ARC-SINGLE
    const char* to;
    const char* begin;  // the message text starts and ends with
    const char* end;
  };
  const Row rows[] = {
      {"LATERAL", "n_g = 3.0", "a_pl_mps2 = 0.0", "turn 0: plateau acceleration 0 is not positive", ""},
      {"LATERAL", "n_g = 3.0", "a_pl_mps2 = -10.0", "turn 0: plateau acceleration -10 is not positive", ""},
      {"LATERAL", "n_g = 3.0", "a_pl_mps2 = 1e-12", "turn 0: plateau length P = ",
       " us is outside the time range [0, 2^62) us (CH03 3.1.1)"},
      {"LATERAL", "n_g = 3.0", "a_pl_mps2 = 700.0", "turn 0: plateau acceleration 700 m/s2 exceeds ", ""},
      {"LATERAL", "n_g = 3.0", "n_g = 0.0", "turn 0: n_g = 0 is not positive", ""},
      {"LATERAL", "n_g = 3.0", "n_g = -3.0", "turn 0: n_g = -3 is not positive", ""},
      {"LOADFACTOR", "n_g = 3.0", "n_g = -3.0", "turn 0: n_g = -3 is not above 1 (LOADFACTOR)", ""},
      {"LOADFACTOR", "n_g = 3.0", "n_g = 0.5", "turn 0: n_g = 0.5 is not above 1 (LOADFACTOR)", ""},
      {"LOADFACTOR", "n_g = 3.0", "n_g = 1.0", "turn 0: n_g = 1 is not above 1 (LOADFACTOR)", ""},
      {"LATERAL", "t_on_us = 40_000_000", "t_on_us = -1", "turn 0: t_on_us = -1 is negative", ""},
      {"LATERAL", "t_on_us = 40_000_000", "t_on_us = 9223372036854775807",
       "turn 0: t_on_us = 9223372036854775807 plus the turn duration",
       " is outside the time range [0, 2^62) us (CH03 3.1.1)"},
      {"LATERAL", "angle_deg = 360.0, side = \"TOWARD\"", "angle_deg = 10.0, side = \"TOWARD\"",
       "turn 0: angle_deg = 10 is not one of 360, 720, ..., 3600", ""},
  };
  for (const Row& row : rows) {
    INFO(row.variant << ", " << row.to);
    scntest::Case c;
    c.edit = [&row](std::string& s) {
      scntest::replace(s, row.from, row.to);
      scntest::replace(s, "[models]\n", "[models]\nMDL-TGT-AIRSEG-v1 = \"" + std::string(row.variant) + "\"\n");
    };
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    std::size_t errors = 0;
    for (const auto& m : r.log.messages()) errors += m.error() ? 1 : 0;
    CHECK(errors == 1);
    REQUIRE(r.count("SCN_TEMPLATE") == 1);
    const std::string line = r.first("SCN_TEMPLATE")->line();
    CHECK(line.rfind("E-CFG SCN_TEMPLATE target[t1]#0@0 target[t1] = -: " + std::string(row.begin), 0) == 0);
    CHECK(line.ends_with(row.end));
  }
}

TEST_CASE("Arc template: each bad turn has its own message, and the plateau length is at least 1 us (Algorithm 10.3)",
          "[scenario]") {
  const auto expand = [](const scn::ArcSpec& a, const target::AircraftModelParams& prm) {
    return scn::expand_arc(a, site0(), sim::geo::EarthVariant::CurvedSphere, 0.0, prm, 180000000);
  };
  scn::ArcSpec a = tv011_arc(90000.0);
  a.turns[0].n_g = -3.0;
  a.turns[1].angle_deg = 90.0;
  a.turns.push_back(tv011_arc(90000.0).turns[1]);  // valid
  const scn::ArcExpansion two = expand(a, target::AircraftModelParams{});
  CHECK_FALSE(two.ok);
  CHECK(two.errors == std::vector<std::string>{"turn 0: n_g = -3 is not positive",
                                               "turn 1: angle_deg = 90 is not one of 360, 720, ..., 3600"});
  CHECK(two.t_off_us.size() == 3);
  CHECK(two.a_pl_mps2.size() == 3);
  CHECK(two.a_h.empty());

  // EQ-10-010 solved for a_pl: a_pl = (Theta v_a - sigma a_arc r) / (P + r) with r = (tau_r + tau_f) / 2 = 2.7 s and
  // sigma = +1 for a turn toward the radar. A plateau near 0 us needs about 651 m/s2.
  target::AircraftModelParams prm;
  prm.lat_limit_mps2 = 1000.0;
  scn::ArcSpec b = tv011_arc(90000.0);
  b.turns.resize(1);
  b.turns[0].has_n_g = false;
  b.turns[0].has_a_pl = true;
  const double course_change = 2.0 * 3.141592653589793 * 280.0;
  for (const double p_us : {-1000.0, 0.3, 0.7, 1000.0}) {
    INFO("P = " << p_us << " us");
    b.turns[0].a_pl_mps2 = (course_change - 0.872050312999466 * 2.7) / (p_us * 1e-6 + 2.7);
    const scn::ArcExpansion ex = expand(b, prm);
    if (p_us < 0.5) {
      CHECK_FALSE(ex.ok);
      REQUIRE(ex.errors.size() == 1);
      CHECK(ex.errors[0] ==
            "turn 0: plateau length P = " + std::string(p_us < 0.0 ? "-1000" : "0") + " us is not positive");
    } else {
      REQUIRE(ex.ok);
      CHECK(ex.t_off_us[0] == 40000000 + 1900000 + std::llround(p_us));
    }
  }

  // Two turns of about 2^61.4 us each: both fit into the time range, the sum of their durations does not.
  a = tv011_arc(90000.0);
  for (scn::ArcTurn& t : a.turns) {
    t.has_n_g = false;
    t.has_a_pl = true;
    t.a_pl_mps2 = course_change / 3.0e12;
  }
  const scn::ArcExpansion longest = expand(a, target::AircraftModelParams{});
  CHECK_FALSE(longest.ok);
  REQUIRE(longest.errors.size() == 2);
  CHECK(longest.errors[0].find("turn 1: t_on_us = 110000000 is before the end ") == 0);
  CHECK(longest.errors[1].find("the last turn ends at ") == 0);
}
