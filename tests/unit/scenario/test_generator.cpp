// SPDX-License-Identifier: MIT
// tests/unit/scenario/test_generator.cpp: MDL-SCN-MIXGEN-v1 (CH10 10.4): TV-SCN-009, TV-SCN-015, nesting (10.4.5,
// REQ-SCN-013), SCN_REDRAW_LIMIT (REQ-SCN-014) and the required maneuver fields of a RANDOM group (10.3.7).
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <pharos/geo.hpp>
#include <pharos/rng.hpp>

#include "core/config/writer.hpp"
#include "world/target/aircraft_seg.hpp"
#include "core/rng/key.hpp"
#include "core/serial/jcs.hpp"
#include "unit/scenario/scenario_test_util.hpp"
#include "world/scenario/generator.hpp"
#include "world/scenario/tree_access.hpp"

using Catch::Matchers::WithinRel;
namespace scn = sim::world::scenario;
using scn::detail::get_int;
using scn::detail::get_real;
using scn::detail::get_string;

namespace {

constexpr std::int64_t kM = 20261023;

// SCN-ARC-SINGLE without its target, with the TV-SCN-009 group (10.4.6). extra_groups go before the group.
std::string tv009_scenario(std::int64_t count, std::string_view presets, std::string_view slant = "[20_000.0, 100_000.0]",
                           std::string_view before = "") {
  std::string s = scntest::read_text(scntest::scenario_path("scn_arc_single"));
  s = s.substr(0, s.find("[[target]]"));
  scntest::replace(s, "master_seed = 1101", "master_seed = 20261023");
  scntest::add_presets(s, presets);
  s += "[scenario]\nmin_elev_deg = 0.5\n\n";
  s += before;
  s += "[[target_group]]\nname = \"ac\"\nkind = \"AIRCRAFT\"\ncount = " + std::to_string(count) +
       "\ntrack_class = \"aircraft\"\nspawn_us = [0, 60_000_000]\nslant_range_m = " + std::string(slant) +
       "\nbearing_max_deg = 60.0\nalt_m = [790.0, 4570.0]\nspeed_mps = [251.0, 457.0]\ncourse_spread_deg = 45.0\n"
       "rcs_set_m2 = [4.0, 2.0, 1.5, 1.7, 1.2, 1.9]\nmaneuver = \"NONE\"\ncue_range_rule = \"PD-LEVEL\"\ncue_pd = 0.9\n";
  return s;
}

scntest::Result run_tv009(std::int64_t count, std::string_view presets = scntest::kCurved) {
  scntest::Case c;
  c.scenario = "scn_vv_tv009";
  c.bytes = tv009_scenario(count, presets);
  return scntest::resolve(c);
}

double u(std::int64_t tid, std::uint64_t j, int n = 1) {
  sim::rng::Stream s(sim::rng::derive_key(static_cast<std::uint64_t>(kM), 0, sim::rng::Purpose::Scenario,
                                          static_cast<std::uint64_t>(tid), j));
  double x = 0.0;
  for (int i = 0; i < n; ++i) x = s.uniform01();
  return x;
}

const sim::serial::TomlValue& element(const scntest::Result& r, std::size_t i) { return r.s->tree.find("target")->as_array().at(i); }

std::string jcs(const sim::serial::TomlValue& v) {
  std::string out;
  REQUIRE(sim::serial::write_jcs(sim::serial::to_json(v), out).ok());
  return out;
}

}  // namespace

TEST_CASE("TV-SCN-009: three aircraft members, CURVED-SPHERE and FLAT", "[scenario][tv][TST-SCN-011]") {
  struct Row {
    std::int64_t tid, spawn;
    double r0, b0, h0, v0, course, rcs;
    double xc, yc, ec, xf, yf, ef;
  };
  const Row rows[] = {
      {65536, 55471319, 30775.33869386417, 9.542275724493791, 2288.7163593763557, 435.03904091436334, 198.33112896876273,
       1.5, 5086.752320526187, 30260.05667505004, 4.126641357138123, 5087.663028352286, 30265.474290985654,
       4.264939777312323},
      {65537, 45171356, 60704.594359239665, 38.51877835120281, 3274.3504476539706, 402.674289745164, 177.70841759200394,
       1.9, 37740.45552644832, 47414.34985521193, 2.8188384623871934, 37750.03133852307, 47426.38020560189,
       3.0919826373833796},
      {65538, 16654305, 40165.59447450873, -45.405822775538304, 2018.333181687583, 426.86379110643975, 95.78809406948137,
       2.0, -28561.19495264705, 28159.43918093844, 2.6995721692936003, -28565.681442445606, 28163.862561571772,
       2.880343180343586}};
  const scntest::Result curved = run_tv009(3);
  const scntest::Result flat = run_tv009(3, scntest::kFlat);
  INFO(curved.lines());
  INFO(flat.lines());
  REQUIRE(curved.s.has_value());
  REQUIRE(curved.s->ok);
  REQUIRE(flat.s.has_value());
  REQUIRE(flat.s->ok);
  for (std::size_t i = 0; i < 3; ++i) {
    const Row& w = rows[i];
    INFO("TargetId " << w.tid);
    // the samples (EQ-10-014 on RNG(M, 0, 1, TargetId, j)), independent of the earth variant
    CHECK(scn::draw_spawn(0, 60000000, u(w.tid, scn::kParamSpawn)) == w.spawn);
    CHECK_THAT(scn::draw_continuous(20000.0, 100000.0, u(w.tid, scn::kParamRange)), WithinRel(w.r0, 1e-12));
    CHECK_THAT(scn::draw_continuous(-60.0, 60.0, u(w.tid, scn::kParamBearing)), WithinRel(w.b0, 1e-12));
    for (const scntest::Result* r : {&curved, &flat}) {
      const auto& el = element(*r, i);
      CHECK(get_int(el, "id", -1) == w.tid);
      CHECK(get_int(el, "spawn_us", -1) == w.spawn);
      CHECK_THAT(get_real(el, "segments.alt_m", 0.0), WithinRel(w.h0, 1e-12));
      CHECK_THAT(get_real(el, "segments.speed_mps", 0.0), WithinRel(w.v0, 1e-12));
      CHECK_THAT(get_real(el, "segments.course_deg", 0.0), WithinRel(w.course, 1e-12));
      CHECK(get_real(el, "rcs_mean_m2", 0.0) == w.rcs);
      CHECK(get_int(el, "origin.attempts", -1) == 1);
    }
    const auto& ec = element(curved, i);
    CHECK_THAT(get_real(ec, "segments.x0_m", 0.0), WithinRel(w.xc, 1e-12));
    CHECK_THAT(get_real(ec, "segments.y0_m", 0.0), WithinRel(w.yc, 1e-12));
    CHECK_THAT(get_real(ec, "derived.spawn_elev_deg", 0.0), WithinRel(w.ec, 1e-12));
    const auto& ef = element(flat, i);
    CHECK_THAT(get_real(ef, "segments.x0_m", 0.0), WithinRel(w.xf, 1e-12));
    CHECK_THAT(get_real(ef, "segments.y0_m", 0.0), WithinRel(w.yf, 1e-12));
    CHECK_THAT(get_real(ef, "derived.spawn_elev_deg", 0.0), WithinRel(w.ef, 1e-12));
  }
}

TEST_CASE("TV-SCN-009: the resolved-scenario fragment of 10.4.4 (first member, group ac)", "[scenario][tv][TST-SCN-011]") {
  const scntest::Result r = run_tv009(3);
  REQUIRE(r.s.has_value());
  const std::string text = scn::full_file_text(*r.s, scntest::kVersion);
  const std::string expect = R"([[target]]
cue_range_m = 110775.27705502776
cue_range_rule = "DECLARED"
derived.spawn_bearing_deg = 9.542275724493795
derived.spawn_elev_deg = 4.126641357138123
derived.spawn_range_m = 30775.338693705296
id = 65536
kind = "AIRCRAFT-SEGMENTS"
label = ""
name = "ac-0"
origin.attempts = 1
origin.cue_pd = 0.9
origin.cue_range_rule = "PD-LEVEL"
origin.group = "ac"
origin.kind = "GROUP"
origin.maneuver = "NONE"
origin.member = 0
origin.type_index = 2
rcs_mean_m2 = 1.5
segments.a_h = []
segments.a_t = []
segments.alt_m = 2288.7163593763557
segments.course_deg = 198.33112896876273
segments.macros = []
segments.path_angle_deg = 0.0
segments.q = []
segments.speed_mps = 435.03904091436334
segments.x0_m = 5086.752320526187
segments.y0_m = 30260.05667505004
spawn_outside_ok = false
spawn_us = 55471319
track_class = "aircraft"
)";
  const auto at = text.find("[[target]]");
  REQUIRE(at != std::string::npos);
  const auto next = text.find("\n\n", at);  // the blank line before the next header (10.1.8 rule 2)
  REQUIRE(next != std::string::npos);
  CHECK(text.substr(at, next - at + 1) == expect);
  CHECK(text.find("[[target_group]]") == std::string::npos);
  CHECK(text.find("resolution = \"FULL\"") != std::string::npos);
  CHECK(r.s->targets.at(0).origin_kind == "GROUP");
  CHECK(r.s->targets.at(0).name == "ac-0");
}

TEST_CASE("TV-SCN-009: redraw example (group 1, TargetId 131072, attempt 2)", "[scenario][tv][TST-SCN-011]") {
  scntest::Case c;
  c.scenario = "scn_vv_tv009";
  std::string s = tv009_scenario(1, scntest::kCurved, "[20_000.0, 150_000.0]");
  // group 0 of count 0 occupies TargetId block 65536 (10.3.7); the TV group becomes group 1.
  scntest::replace(s, "[[target_group]]\nname = \"ac\"",
                   "[[target_group]]\nname = \"g0\"\nkind = \"AIRCRAFT\"\ncount = 0\nspawn_us = [0, 60_000_000]\n"
                   "slant_range_m = [20_000.0, 100_000.0]\nbearing_max_deg = 60.0\ncourse_spread_deg = 45.0\n"
                   "cue_range_rule = \"DECLARED\"\ncue_range_m = 200_000.0\n\n[[target_group]]\nname = \"ac\"");
  c.bytes = s;
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  // attempt 1: the first values of streams 1, 2, 3
  CHECK_THAT(scn::draw_continuous(20000.0, 150000.0, u(131072, scn::kParamRange, 1)), WithinRel(120076.16593855328, 1e-12));
  CHECK_THAT(scn::draw_continuous(-60.0, 60.0, u(131072, scn::kParamBearing, 1)), WithinRel(-46.251785238310696, 1e-12));
  CHECK_THAT(scn::draw_continuous(790.0, 4570.0, u(131072, scn::kParamAlt, 1)), WithinRel(918.9524837028889, 1e-12));
  // attempt 2: the second values
  CHECK_THAT(scn::draw_continuous(20000.0, 150000.0, u(131072, scn::kParamRange, 2)), WithinRel(21802.233193037657, 1e-12));
  CHECK_THAT(scn::draw_continuous(-60.0, 60.0, u(131072, scn::kParamBearing, 2)), WithinRel(-10.472260771591763, 1e-12));
  REQUIRE(r.s->members.size() == 1);
  const scn::MemberRecord& m = r.s->members[0];
  CHECK(m.id == 131072);
  REQUIRE(m.attempts.size() == 2);
  CHECK(m.attempts[0].outcome == scn::AttemptOutcome::SPAWN);
  CHECK(m.attempts[1].outcome == scn::AttemptOutcome::ACCEPTED);
  const auto& el = element(r, 0);
  CHECK(get_int(el, "id", -1) == 131072);
  CHECK(get_int(el, "origin.attempts", -1) == 2);
  CHECK_THAT(get_real(el, "segments.alt_m", 0.0), WithinRel(3384.2940344021736, 1e-12));
  CHECK_THAT(get_real(el, "derived.spawn_elev_deg", 0.0), WithinRel(8.832906517277031, 1e-12));
  CHECK_THAT(get_real(el, "segments.course_deg", 0.0), WithinRel(196.1153992908936, 1e-12));
  REQUIRE(r.s->groups.size() == 2);
  CHECK(r.s->groups[0].count == 0);
  CHECK(r.s->groups[1].reject_spawn == 1);
  CHECK(r.s->groups[1].attempts_mean == 2.0);
}

TEST_CASE("TV-SCN-009 / REQ-SCN-013: count 8 and 20, no redraw, the first 8 members bit for bit", "[scenario][tv][TST-SCN-011]") {
  const scntest::Result r8 = run_tv009(8);
  const scntest::Result r20 = run_tv009(20);
  INFO(r8.lines());
  REQUIRE(r8.s.has_value());
  REQUIRE(r20.s.has_value());
  REQUIRE(r8.s->ok);
  REQUIRE(r20.s->ok);
  for (const scntest::Result* r : {&r8, &r20})
    for (const scn::MemberRecord& m : r->s->members) CHECK(m.attempts.size() == 1);
  for (std::size_t i = 0; i < 8; ++i) CHECK(jcs(element(r8, i)) == jcs(element(r20, i)));
}

TEST_CASE("TV-SCN-015: the redraws of the aircraft group (bundles S and M), one class per group", "[scenario][tv][TST-SCN-011]") {
  // Group 0 is the TV-SCN-009 group with count 20.
  std::string s = scntest::read_text(scntest::scenario_path("scn_arc_single"));
  s = s.substr(0, s.find("[[target]]"));
  scntest::replace(s, "master_seed = 1101", "master_seed = 4242");
  s += "[scenario]\nmin_elev_deg = 0.5\n\n[[target_group]]\nname = \"ac\"\nkind = \"AIRCRAFT\"\ncount = 20\n"
       "spawn_us = [0, 60_000_000]\nslant_range_m = [20_000.0, 100_000.0]\nbearing_max_deg = 60.0\n"
       "alt_m = [790.0, 4570.0]\nspeed_mps = [251.0, 457.0]\ncourse_spread_deg = 45.0\n"
       "rcs_set_m2 = [4.0, 2.0, 1.5, 1.7, 1.2, 1.9]\nmaneuver = \"NONE\"\ncue_range_rule = \"PD-LEVEL\"\ncue_pd = 0.9\n";
  scntest::Case c;
  c.scenario = "scn_vv_tv015";
  c.bytes = s;
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  REQUIRE(r.s->targets.size() == 20);
  for (std::int64_t m = 0; m < 20; ++m) {
    INFO("m = " << m);
    CHECK(r.s->targets[static_cast<std::size_t>(m)].track_class == "aircraft");  // the group's class (10.4.1)
    const scn::MemberRecord& rec = r.s->members[static_cast<std::size_t>(m)];
    if (m == 11) {
      REQUIRE(rec.attempts.size() == 2);  // first attempt below E_min (0.41 deg)
      CHECK(rec.attempts[0].outcome == scn::AttemptOutcome::SPAWN);
    } else if (m == 17) {
      REQUIRE(rec.attempts.size() == 2);  // first attempt violates the minimum separation with 65546 at 121.85 s
      CHECK(rec.attempts[0].outcome == scn::AttemptOutcome::MINSEP);
      CHECK(rec.attempts[0].conflict == 65546);
      CHECK(rec.attempts[0].conflict_us == 121850000);
    } else {
      CHECK(rec.attempts.size() == 1);
    }
  }
  // The two members accepted at attempt 2 (values of an independent computation, bit for bit): m = 11 redraws
  // bundle S {1, 2, 3}, m = 17 bundle M {1, 2, 3, 5}; speed and spawn are never redrawn.
  struct Redrawn {
    std::size_t m;
    double x0, y0, alt, course, speed, elev;
  };
  const Redrawn redrawn[] = {
      {11, -15338.437775672071, 95382.092527270172, 3338.5819803419149, 137.25738010026819, 381.68056226519553,
       1.5433144802455718},
      {17, 9436.5609643647549, 25776.38676721252, 1666.8847580764377, 220.69495575291882, 424.56459809255693,
       3.3508918533705128}};
  for (const Redrawn& w : redrawn) {
    INFO("m = " << w.m);
    const auto& el = element(r, w.m);
    CHECK(get_int(el, "origin.attempts", -1) == 2);
    CHECK(get_real(el, "segments.x0_m", 0.0) == w.x0);
    CHECK(get_real(el, "segments.y0_m", 0.0) == w.y0);
    CHECK(get_real(el, "segments.alt_m", 0.0) == w.alt);
    CHECK(get_real(el, "segments.course_deg", 0.0) == w.course);  // 155.97796116513504 without redrawing index 5
    CHECK(get_real(el, "segments.speed_mps", 0.0) == w.speed);
    CHECK(get_real(el, "derived.spawn_elev_deg", 0.0) == w.elev);
  }
}

TEST_CASE("10.4.1 face azimuth 30 deg: alpha_f in the ground point and in the course (TV-SCN-009 samples)",
          "[scenario]") {
  struct Row {
    std::int64_t tid;
    double xc, yc, xf, yf, course;
  };
  const Row rows[] = {
      {65536, 19535.28506986014, 23662.601640287121, 19538.782573940774, 23666.838079402256, 228.33112896876273},
      {65537, 56391.36816390702, 22191.803715312384, 56405.676235620602, 22197.434398329144, 207.70841759200394},
      {65538, -10655.000800963015, 38667.387163339081, -10656.674524785718, 38673.461168237431, 125.78809406948137}};
  for (const std::string_view presets : {scntest::kCurved, scntest::kFlat}) {
    const bool flat = presets == scntest::kFlat;
    INFO(presets);
    scntest::Case c;
    c.scenario = "scn_vv_tv009";
    c.bytes = tv009_scenario(3, presets);
    c.set_list = {"site.face_azimuth_deg=30.0"};
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->ok);
    for (std::size_t i = 0; i < 3; ++i) {
      const Row& w = rows[i];
      INFO("TargetId " << w.tid);
      const auto& el = element(r, i);
      CHECK(get_int(el, "id", -1) == w.tid);
      CHECK(get_int(el, "origin.attempts", -1) == 1);
      CHECK(get_real(el, "segments.x0_m", 0.0) == (flat ? w.xf : w.xc));
      CHECK(get_real(el, "segments.y0_m", 0.0) == (flat ? w.yf : w.yc));
      CHECK(get_real(el, "segments.course_deg", 0.0) == w.course);
    }
  }
}

TEST_CASE("10.4.1 course fold: one addition of 360, and a sum that rounds to 360.0 is written 0.0", "[scenario]") {
  CHECK(scn::member_course_deg(0.0, 9.542275724493791, 8.789) == ((0.0 + 9.542275724493791) + 180.0) + 8.789);
  // The operation order ((alpha_f + B0) + 180) + dchi; alpha_f + (B0 + 180) gives 86.73125554821112 here.
  CHECK(scn::member_course_deg(-88.1751507338082, -0.5477895489670885, -4.5458041690135715) == 86.73125554821115);
  CHECK(scn::member_course_deg(170.0, 60.0, 180.0) == 590.0 - 360.0);
  CHECK(scn::member_course_deg(-180.0, -60.0, -45.0) == -105.0 + 360.0);
  CHECK(scn::member_course_deg(0.0, -60.0, -120.0) == 0.0);
  // ((0 - 60) + 180) - 120.00000000000001 = -1.4e-14; + 360 rounds to 360.0, outside [0, 360).
  CHECK(scn::member_course_deg(0.0, -60.0, -120.00000000000001) == 0.0);
}

TEST_CASE("REQ-SCN-014 (aircraft part): every member spawns inside the coverage at E >= E_min (runs 0 - 4)", "[scenario]") {
  for (std::int64_t run = 0; run < 5; ++run) {
    scntest::Case c;
    c.scenario = "scn_load_base";
    c.run = run;
    const scntest::Result r = scntest::resolve(c);
    INFO("run " << run);
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->ok);
    const scn::ScenarioEnv& env = *r.s->env;
    for (const scn::ScenarioTarget& t : r.s->targets) {
      const auto& el = r.s->tree.find("target")->as_array().at(t.element);
      CHECK(get_real(el, "derived.spawn_elev_deg", 0.0) >= 0.5);
      const sim::world::target::State6 y0 = sim::world::target::aircraft_initial_state(t.motion.init, env.geo.site, env.geo.earth);
      CHECK(sim::geo::coverage(env.geo, sim::Vec<3>{{y0.v[0], y0.v[1], y0.v[2]}}, env.tau_e_s, 0.0).inside);
      CHECK(get_string(el, "origin.maneuver", "") == "MARKOV-CT");
      CHECK(el.find_path("origin.turn_g") != nullptr);
    }
  }
}

TEST_CASE("10.4.5 nesting / TST-SCN-022: count 50 and 100 of SCN-LOAD-BASE share the members 65536 - 65585", "[scenario]") {
  scntest::Case c100;
  c100.scenario = "scn_load_base";
  scntest::Case c50 = c100;
  c50.set_list = {"target_group[ac].count=50"};
  const scntest::Result r100 = scntest::resolve(c100);
  const scntest::Result r50 = scntest::resolve(c50);
  REQUIRE(r100.s.has_value());
  REQUIRE(r50.s.has_value());
  REQUIRE(r50.s->targets.size() == 50);
  for (std::size_t i = 0; i < 50; ++i) {
    CHECK(r50.s->targets[i].id == 65536 + i);
    CHECK(jcs(element(r50, i)) == jcs(element(r100, i)));
  }
  // The MARKOV-CT turns are written as a_h breakpoints under the type-bound cap min(a_max, a(n_i)) (10.4.1), for every
  // member; members with a small n_i turn too, so the cap is exercised.
  std::size_t small_turning = 0;
  for (std::size_t i = 0; i < r100.s->targets.size(); ++i) {
    const auto& el = element(r100, i);
    INFO("member " << i);
    CHECK(get_string(el, "kind", "") == "AIRCRAFT-SEGMENTS");
    const double turn_g = get_real(el, "origin.turn_g", 0.0);
    const double cap = std::min(68.64655, 9.80665 * turn_g);  // MDL-TGT-AIRSEG-v1 = LATERAL: a(n) = g0 n
    const sim::serial::TomlValue* a_h = el.find_path("segments.a_h");
    REQUIRE(a_h != nullptr);
    double a_max = 0.0;
    for (const sim::serial::TomlValue& p : a_h->as_array()) a_max = std::max(a_max, std::fabs(p.as_array()[1].as_float()));
    CHECK(a_max <= cap * (1.0 + 1e-12));
    if (turn_g <= 4.0 && a_max > 0.0) ++small_turning;
  }
  CHECK(small_turning > 0);
}

TEST_CASE("REQ-SCN-014: a group that can never spawn inside the coverage is SCN_REDRAW_LIMIT", "[scenario]") {
  scntest::Case c;
  c.scenario = "scn_vv_tv009";
  // [140, 150] km lies beyond the receive window of a 1 ms dwell, [290, 300] km beyond the one of the longest dwell.
  for (const bool one_length : {true, false}) {
    INFO("one length: " << one_length);
    c.bytes = tv009_scenario(1, scntest::kCurved, one_length ? "[140_000.0, 150_000.0]" : "[290_000.0, 300_000.0]");
    if (one_length) scntest::replace(*c.bytes, "[models]\n", "[models]\n" + std::string(scntest::kOneLength));
    const scntest::Result r = scntest::resolve(c);
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    REQUIRE(r.count("SCN_REDRAW_LIMIT") == 1);
    CHECK(r.first("SCN_REDRAW_LIMIT")->line().rfind("E-CFG SCN_REDRAW_LIMIT target[ac-0]#65536@", 0) == 0);
    CHECK(r.s->members.at(0).attempts.size() == 100);
    CHECK(r.s->groups.at(0).reject_spawn == 100);
  }
}

TEST_CASE("A group beyond the window of the shortest dwell spawns with the default dwell rule", "[scenario]") {
  // FLAT without a horizon: the receive window alone refuses a draw.
  scntest::Case c;
  c.scenario = "scn_vv_tv009";
  c.bytes = tv009_scenario(1, scntest::kFlat, "[140_000.0, 150_000.0]");
  scntest::replace(*c.bytes, "min_elev_deg = 0.5", "min_elev_deg = 0.0");
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  CHECK(r.s->members.at(0).attempts.size() == 1);
  CHECK(r.s->groups.at(0).reject_spawn == 0);
  CHECK_THAT(get_real(element(r, 0), "derived.spawn_range_m", 0.0),
             WithinRel(140000.0 + 10000.0 * u(65536, scn::kParamRange), 1e-12));
}

TEST_CASE("SCN_GEN_PARAM: a RANDOM group names each maneuver field that it needs and does not give (10.3.7)",
          "[scenario]") {
  const auto resolve = [](std::string_view variant, const scntest::GroupText& g) {
    return scntest::resolve_bytes(
        scntest::arc_base(scntest::kCurved, "MDL-TGT-AIRRAND-v1 = \"" + std::string(variant) + "\"\n") + g.text() +
        scntest::straight_target("t1", 0.0, 60000.0, 90.0));
  };
  // A group with this maneuver table; null: without one.
  const auto random = [](const char* count, const char* key, const char* table) {
    scntest::GroupText g = scntest::GroupText().set("count", count).set("maneuver", "\"RANDOM\"");
    if (table != nullptr) g.set(key, table);
    return g;
  };
  struct Row {
    const char* table;
    std::vector<const char*> missing;  // the fields without a default that it does not give
  };
  // SINGER-LAT: the group is checked once and makes no member.
  const Row singer[] = {{"{ tau_s = 20.0 }", {"sigma_mps2"}},
                        {"{ sigma_mps2 = 10.0 }", {"tau_s"}},
                        {nullptr, {"sigma_mps2", "tau_s"}}};
  for (const Row& row : singer) {
    INFO("aircraft.singer = " << (row.table != nullptr ? row.table : "-"));
    const scntest::Result r = resolve("SINGER-LAT", random("4", "aircraft.singer", row.table));
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    CHECK(r.s->members.empty());
    std::vector<std::string> texts;
    for (const auto& m : r.log.messages()) {
      if (!m.error()) continue;
      CHECK(m.rule == "SCN_GEN_PARAM");
      CHECK(m.path == "target_group[ac]");
      texts.push_back(m.text);
    }
    std::vector<std::string> expected;
    for (const char* f : row.missing)
      expected.push_back("aircraft.singer." + std::string(f) + " is required for maneuver = RANDOM with SINGER-LAT");
    CHECK(texts == expected);
  }
  {
    // A sigma of 0 that the group gives is valid: its targets fly straight.
    const scntest::Result r =
        resolve("SINGER-LAT", random("4", "aircraft.singer", "{ sigma_mps2 = 0.0, tau_s = 20.0 }"));
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.s->ok);
    CHECK(r.count("SCN_GEN_PARAM") == 0);
    CHECK(r.s->targets.size() == 5);
  }
  // WEAVE: each member is checked.
  const Row weave[] = {{"{ freq_radps = 0.5, end_us = 60_000_000 }", {"amp_radps"}},
                       {"{ amp_radps = 0.05, end_us = 60_000_000 }", {"freq_radps"}},
                       {"{ amp_radps = 0.05, freq_radps = 0.5 }", {"end_us"}},
                       {nullptr, {"amp_radps", "freq_radps", "end_us"}}};
  for (const Row& row : weave) {
    INFO("aircraft.weave = " << (row.table != nullptr ? row.table : "-"));
    const scntest::Result r = resolve("WEAVE", random("1", "aircraft.weave", row.table));
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    std::vector<std::string> texts;
    for (const auto& m : r.log.messages()) {
      if (!m.error()) continue;
      CHECK(m.rule == "SCN_GEN_PARAM");
      CHECK(m.path == "target[ac-0]");
      texts.push_back(m.text);
    }
    std::vector<std::string> expected;
    for (const char* f : row.missing)
      expected.push_back("aircraft.weave." + std::string(f) + " is required for maneuver = RANDOM with WEAVE");
    CHECK(texts == expected);
  }
  {
    // Without members there is nothing to check.
    const scntest::Result r = resolve("WEAVE", random("0", "aircraft.weave", nullptr));
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.s->ok);
    CHECK(r.s->targets.size() == 1);
  }
}

TEST_CASE("SCN_GEN_PARAM: a member whose weave window ends outside the time range (CH03 3.1.1)", "[scenario]") {
  const auto resolve = [](std::string_view end_us, const char* count = "1",
                          const char* range_m = "[20_000.0, 100_000.0]") {
    return scntest::resolve_bytes(
        scntest::arc_base(scntest::kCurved, "MDL-TGT-AIRRAND-v1 = \"WEAVE\"\n") +
        scntest::GroupText()
            .set("count", count)
            .set("spawn_us", "[5, 5]")
            .set("slant_range_m", range_m)
            .set("maneuver", "\"RANDOM\"")
            .set("aircraft.weave", "{ amp_radps = 0.05, freq_radps = 0.5, end_us = " + std::string(end_us) + " }")
            .text() +
        scntest::straight_target("t1", 0.0, 60000.0, 90.0));
  };
  // The window is checked before a position is tried, so a group beyond the coverage gives the same single error.
  for (const char* range_m : {"[20_000.0, 100_000.0]", "[140_000.0, 150_000.0]"}) {
    const scntest::Result r = resolve("4611686018427387899", "1", range_m);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    CHECK(r.count("SCN_REDRAW_LIMIT") == 0);
    REQUIRE(r.count("SCN_GEN_PARAM") == 1);
    CHECK(r.first("SCN_GEN_PARAM")->line() ==
          "E-CFG SCN_GEN_PARAM target[ac-0]#65536@5 target[ac-0] = -: aircraft.weave.end_us = 4611686018427387899 plus "
          "spawn_us = 5 is outside the time range [0, 2^62) us (CH03 3.1.1)");
  }
  // The last end inside the range is accepted, and so is any end without members.
  for (const auto& [end_us, count] : {std::pair{"4611686018427387898", "1"}, std::pair{"4611686018427387899", "0"}}) {
    const scntest::Result r = resolve(end_us, count);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.s->ok);
  }
}

TEST_CASE("SCN_AIRCRAFT_DOMAIN: the drawn speed of a member is compared exactly with 50 m/s (CH05 5.2.3)",
          "[scenario]") {
  const auto resolve = [](const std::string& speed) {
    return scntest::resolve_bytes(
        scntest::arc_base(scntest::kCurved) +
        scntest::GroupText().set("count", "1").set("speed_mps", "[" + speed + ", " + speed + "]").text());
  };
  const scntest::Result below = resolve("49.99999998");
  INFO(below.lines());
  REQUIRE(below.s.has_value());
  CHECK_FALSE(below.s->ok);
  CHECK(below.count("SCN_AIRCRAFT_DOMAIN") == 1);
  // The resolved file of a member at 50 m/s is accepted again.
  const scntest::Result at = resolve("50.0");
  INFO(at.lines());
  REQUIRE(at.s.has_value());
  REQUIRE(at.s->ok);
  const scntest::Result again = scntest::reresolve(at, scntest::Case{});
  INFO(again.lines());
  REQUIRE(again.s.has_value());
  CHECK(again.s->ok);
}
