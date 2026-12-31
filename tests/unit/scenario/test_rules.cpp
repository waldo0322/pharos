// SPDX-License-Identifier: MIT
// tests/unit/scenario/test_rules.cpp: S3 rules of CH10 10.5.2 on names and generated aircraft groups: SCN_TARGET_NAME
// (10.3.1, 10.3.7), the SCN_GEN_PARAM conditions of 10.3.7, SCN_TRACK_CLASS of a group, the member warnings W-NOCUE
// and W-CUECLAMP, the per-target defaults of a member (10.4.1) with the re-reading of its FULL file (REQ-SCN-015)
// under SINGER-LAT and WEAVE, groups of count 0, the place that a group message names (10.5.3) and the edges of the
// absolute check grid (10.2.3).
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <pharos/rng.hpp>

#include "core/rng/key.hpp"
#include "unit/scenario/scenario_test_util.hpp"
#include "world/scenario/generator.hpp"
#include "world/scenario/tree_access.hpp"

namespace scn = sim::world::scenario;
using scn::detail::get_int;
using scn::detail::get_real;
using scn::detail::get_string;
using scntest::GroupText;
using sim::serial::TomlValue;

namespace {

constexpr std::string_view kMarkov =
    "{ mean_straight_s = 30.0, turn_min_s = 5.0, turn_max_s = 20.0, accel_min_mps2 = 9.80665, accel_max_mps2 = 68.64655 }";

const TomlValue& element(const scntest::Result& r, std::size_t i) { return r.s->tree.find("target")->as_array().at(i); }

// S3 ran, wrote the rule, and refused the run.
void expect_refused(const scntest::Result& r, std::string_view rule) {
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK(r.count(rule) >= 1);
  CHECK_FALSE(r.s->ok);
}

// One group-level SCN_GEN_PARAM on group ac with this text; the group makes no member.
void expect_gen_param(const scntest::Result& r, std::string_view text) {
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK_FALSE(r.s->ok);
  REQUIRE(r.count("SCN_GEN_PARAM") == 1);
  const sim::core::config::Message* m = r.first("SCN_GEN_PARAM");
  CHECK(m->severity == "E-CFG");
  CHECK(m->stage == sim::core::config::Stage::kS3);
  CHECK(m->path == "target_group[ac]");
  CHECK(m->text == text);
  for (const scn::ScenarioTarget& t : r.s->targets) CHECK(t.name.rfind("ac-", 0) != 0);
}

}  // namespace

TEST_CASE("SCN_TARGET_NAME: two explicit targets with one name (10.3.1)", "[scenario]") {
  const auto r = scntest::resolve_bytes(scntest::arc_base(scntest::kFlat) +
                                        scntest::straight_target("dup", -5000.0, 60000.0, 90.0, "spawn_us = 0") +
                                        scntest::straight_target("dup", 5000.0, 80000.0, 270.0, "spawn_us = 0"));
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK_FALSE(r.s->ok);
  REQUIRE(r.count("SCN_TARGET_NAME") == 1);
  // Source: the target with the larger TargetId.
  CHECK(r.first("SCN_TARGET_NAME")->line() ==
        "E-CFG SCN_TARGET_NAME target[dup]#1@0 target[dup] = -: target name dup is used by more than one target "
        "(CH10 10.3.1)");
  REQUIRE(r.s->targets.size() == 1);
  CHECK(r.s->targets[0].id == 0);
}

TEST_CASE("SCN_TARGET_NAME: two groups with one name (10.3.7)", "[scenario]") {
  const auto r = scntest::resolve_bytes(scntest::arc_base() + GroupText().set("count", "2").text() +
                                        GroupText().set("count", "2").text());
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK_FALSE(r.s->ok);
  REQUIRE(r.count("SCN_TARGET_NAME") == 1);
  const sim::core::config::Message* m = r.first("SCN_TARGET_NAME");
  CHECK(m->path == "target_group[ac]");
  CHECK(m->text == "group name ac is used by more than one target group (CH10 10.3.7)");
  // The second group keeps its statistics element and makes no member.
  REQUIRE(r.s->groups.size() == 2);
  CHECK(r.s->groups[1].name == "ac");
  CHECK(r.s->groups[1].count == 2);
  REQUIRE(r.s->members.size() == 2);
  for (const scn::MemberRecord& rec : r.s->members) CHECK(rec.group == 0);
  CHECK(r.s->targets.size() == 2);
}

TEST_CASE("SCN_TARGET_NAME: a member name that an explicit target has, at the member's spawn time (10.3.7)",
          "[scenario]") {
  const auto r = scntest::resolve_bytes(scntest::arc_base(scntest::kFlat) + GroupText().set("count", "2").text() +
                                        scntest::straight_target("ac-1", -5000.0, 60000.0, 90.0, "spawn_us = 0"));
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK_FALSE(r.s->ok);
  REQUIRE(r.count("SCN_TARGET_NAME") == 1);
  // The member's spawn time (10.5.3): EQ-10-014 on RNG(M = 1101, 0, 1, 65537, 0).
  sim::rng::Stream st(sim::rng::derive_key(1101, 0, sim::rng::Purpose::Scenario, 65537, scn::kParamSpawn));
  const std::int64_t spawn = scn::draw_spawn(0, 60000000, st.uniform01());
  CHECK(r.first("SCN_TARGET_NAME")->line() ==
        "E-CFG SCN_TARGET_NAME target[ac-1]#65537@" + std::to_string(spawn) +
            " target[ac-1] = -: the member name is also the name of another target (CH10 10.3.7)");
  REQUIRE(r.s->members.size() == 2);
  CHECK(r.s->members[0].accepted);
  CHECK_FALSE(r.s->members[1].accepted);
  CHECK(r.s->members[1].attempts.empty());
}

TEST_CASE("SCN_GEN_PARAM: manoeuvre tables an AIRCRAFT group cannot pass (10.3.7)", "[scenario]") {
  // A RANDOM group puts MDL-TGT-AIRRAND-v1 into U, so fill keeps the aircraft.* fields of every group.
  const std::string random = GroupText()
                                 .set("name", "\"rd\"")
                                 .set("maneuver", "\"RANDOM\"")
                                 .set("aircraft.markov", kMarkov)
                                 .text();
  {
    const auto r =
        scntest::resolve_bytes(scntest::arc_base() + random + GroupText().set("aircraft.markov", kMarkov).text());
    expect_gen_param(r, "field aircraft is not allowed for an AIRCRAFT group with maneuver = NONE (CH10 10.3.7)");
  }
  {
    // The table of another MDL-TGT-AIRRAND-v1 variant is not active: S2 drops it (W-CFGINACTIVE, 10.3.7, 10.1.6a)
    // and S3 does not see it.
    const auto r = scntest::resolve_bytes(scntest::arc_base() + random +
                                          GroupText()
                                              .set("maneuver", "\"RANDOM\"")
                                              .set("aircraft.markov", kMarkov)
                                              .set("aircraft.singer", "{ sigma_mps2 = 10.0, tau_s = 20.0 }")
                                              .text());
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.s->ok);
    CHECK(r.count("SCN_GEN_PARAM") == 0);
    CHECK(r.count("CFG_INACTIVE_KEY") == 2);
    CHECK(r.first("CFG_INACTIVE_KEY")->path == "target_group[ac].aircraft.singer.sigma_mps2");
  }
}

TEST_CASE("SCN_GEN_PARAM: the interval and combination conditions of 10.3.7", "[scenario]") {
  struct Row {
    const char* label;
    GroupText g;
    const char* text;
  };
  const Row rows[] = {
      {"alt lo > hi", GroupText().set("alt_m", "[4570.0, 790.0]"), "alt_m = [4570, 790] has lo > hi"},
      {"speed lo > hi", GroupText().set("speed_mps", "[457.0, 251.0]"), "speed_mps = [457, 251] has lo > hi"},
      {"slant lo > hi", GroupText().set("slant_range_m", "[100_000.0, 20_000.0]"),
       "slant_range_m = [1e+05, 20000] has lo > hi"},  // shortest round-trip text of std::to_chars
      {"spawn lo > hi", GroupText().set("spawn_us", "[60_000_000, 0]"), "spawn_us = [60000000, 0] has lo > hi"},
      {"R_lo not above the altitude difference", GroupText().set("slant_range_m", "[4570.0, 100_000.0]"),
       "slant_range_m lower bound 4570 is not above the altitude difference 4570 (CH10 10.3.7)"},
      {"rcs_set_m2 and rcs_mean_m2", GroupText().set("rcs_set_m2", "[1.0, 2.0]"),
       "rcs_set_m2 and rcs_mean_m2 are both given"},
      {"turn_g_set length", GroupText().drop("rcs_mean_m2").set("rcs_set_m2", "[1.0, 2.0]").set("turn_g_set", "[3.0]"),
       "turn_g_set needs rcs_set_m2 of the same length"},
      {"turn_g_set with rcs_mean_m2", GroupText().set("turn_g_set", "[3.0]"),
       "turn_g_set needs rcs_set_m2 of the same length"},
      {"DECLARED without cue_range_m", GroupText().drop("cue_range_m"),
       "cue_range_rule = DECLARED needs cue_range_m in the group"},
      {"PD-LEVEL with cue_range_m", GroupText().set("cue_range_rule", "\"PD-LEVEL\"").set("cue_pd", "0.9"),
       "cue_range_m cannot be declared with cue_range_rule = PD-LEVEL (CH10 10.3.1)"},
  };
  for (const Row& row : rows) {
    INFO(row.label);
    expect_gen_param(scntest::resolve_bytes(scntest::arc_base() + row.g.text()), row.text);
  }
  // MARKOV-CT: a(n) of a turn_g_set element below accel_min_mps2.
  const std::string mk = "{ mean_straight_s = 30.0, turn_min_s = 5.0, turn_max_s = 20.0, accel_min_mps2 = 19.6133, "
                         "accel_max_mps2 = 68.64655 }";
  expect_gen_param(scntest::resolve_bytes(scntest::arc_base() + GroupText()
                                                                    .drop("rcs_mean_m2")
                                                                    .set("rcs_set_m2", "[1.0, 2.0]")
                                                                    .set("turn_g_set", "[1.0, 4.0]")
                                                                    .set("maneuver", "\"RANDOM\"")
                                                                    .set("aircraft.markov", mk)
                                                                    .text()),
                   "turn_g_set element 1 gives a(n) below aircraft.markov.accel_min_mps2 (CH10 10.3.7)");
}

TEST_CASE("10.3.7: a field the group does not write takes the registry default of the target key for a member",
          "[scenario]") {
  {
    // cue_range_rule: registry default PD-LEVEL, cue_pd 0.9 (10.3.1, 10.1.6a).
    const auto r = scntest::resolve_bytes(scntest::arc_base() +
                                          GroupText().drop("cue_range_rule").drop("cue_range_m").text());
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->ok);
    REQUIRE(r.s->targets.size() == 4);
    for (std::size_t i = 0; i < 4; ++i) {
      CHECK(get_string(element(r, i), "origin.cue_range_rule", "") == "PD-LEVEL");
      CHECK(get_real(element(r, i), "origin.cue_pd", 0.0) == 0.9);
      CHECK(get_string(element(r, i), "cue_range_rule", "") == "DECLARED");
    }
  }
  // A declared range with the default rule PD-LEVEL is the group-level SCN_GEN_PARAM of 10.3.7.
  expect_gen_param(scntest::resolve_bytes(scntest::arc_base() + GroupText().drop("cue_range_rule").text()),
                   "cue_range_m cannot be declared with cue_range_rule = PD-LEVEL (CH10 10.3.1)");
  {
    // aircraft.markov.*: the registry defaults of a MARKOV-CT member (CH05 5.4.5: 30 s, 5 s, 20 s, 2 g, 7 g).
    const auto r = scntest::resolve_bytes(scntest::arc_base() + GroupText().set("maneuver", "\"RANDOM\"").text());
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->ok);
    REQUIRE(r.s->targets.size() == 4);
    CHECK(get_string(element(r, 0), "origin.maneuver", "") == "MARKOV-CT");
  }
  // The default turn floor 2 g: a type of 1.5 g turns below it (a(n) = n g0 under LATERAL).
  expect_gen_param(scntest::resolve_bytes(scntest::arc_base() + GroupText()
                                                                    .drop("rcs_mean_m2")
                                                                    .set("rcs_set_m2", "[1.0, 2.0]")
                                                                    .set("turn_g_set", "[1.5, 4.0]")
                                                                    .set("maneuver", "\"RANDOM\"")
                                                                    .text()),
                   "turn_g_set element 1.5 gives a(n) below aircraft.markov.accel_min_mps2 (CH10 10.3.7)");
}

TEST_CASE("SCN_GEN_PARAM: a ground-point cosine outside [-1, 1] (CH05 5.11.2)", "[scenario]") {
  // R0 below the altitude difference: ((a a + b b) - R0 R0) / ((2 a) b) > 1.
  CHECK_FALSE(scn::ground_point(false, 8494666.0, 0.0, 0.0, 999.0, 0.0, 1000.0).ok);
  CHECK(scn::ground_point(false, 8494666.0, 0.0, 0.0, 1001.0, 0.0, 1000.0).ok);
}

TEST_CASE("SCN_TRACK_CLASS: a group class nobody declares (10.2.5)", "[scenario]") {
  const auto r = scntest::resolve_bytes(scntest::arc_base() + GroupText().set("track_class", "\"nosuch\"").text());
  expect_refused(r, "SCN_TRACK_CLASS");
  CHECK(r.first("SCN_TRACK_CLASS")->stage == sim::core::config::Stage::kS3);
  CHECK(r.first("SCN_TRACK_CLASS")->path == "target_group[ac]");
  CHECK(r.first("SCN_TRACK_CLASS")->text == "track class nosuch is not declared (CH10 10.2.5)");
}

TEST_CASE("A message on a group names the file and the line and column of its header (10.5.3)", "[scenario]") {
  const std::string base = scntest::arc_base();
  const std::string first = GroupText().set("count", "2").text();
  const std::pair<const char*, std::string> inputs[] = {
      {"SCN_GEN_PARAM", GroupText().set("name", "\"ac2\"").set("alt_m", "[4570.0, 790.0]").text()},
      {"SCN_TRACK_CLASS", GroupText().set("name", "\"ac2\"").set("track_class", "\"nosuch\"").text()},
      {"SCN_TARGET_NAME", first},
      // A field that S2 misses: the earlier stages name the same place.
      {"CFG_REQUIRED", GroupText().set("name", "\"ac2\"").drop("slant_range_m").text()},
  };
  // The second header follows the base text and the first group, each of which ends its last line.
  std::int64_t line = 1;
  for (const char ch : base + first) line += ch == '\n' ? 1 : 0;
  for (const auto& [rule, second] : inputs) {
    INFO(rule);
    const auto r = scntest::resolve_bytes(base + first + second);
    INFO(r.lines());
    REQUIRE(r.count(rule) == 1);
    const sim::core::config::Message* m = r.first(rule);
    CHECK(m->severity == "E-CFG");
    CHECK(m->source.where == "scenarios/scn_vv_unit.toml");
    CHECK(m->source.line == line);
    CHECK(m->source.column == 1);
    CHECK(m->line().rfind("E-CFG " + std::string(rule) + " scenarios/scn_vv_unit.toml:" + std::to_string(line) + ":1 ",
                          0) == 0);
  }
}

TEST_CASE("Member warnings: W-NOCUE and W-CUECLAMP once per accepted member", "[scenario]") {
  {
    const auto r = scntest::resolve_bytes(scntest::arc_base() + GroupText().set("cue_range_m", "1000.0").text());
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.s->ok);
    CHECK(r.count("SCN_NOCUE") == 4);
    CHECK(r.first("SCN_NOCUE")->severity == "W-NOCUE");
  }
  // The upper end of an automatic cue range is 200 km with one dwell length and 500 km with BY-RANGE (EQ-10-005).
  for (const bool one_length : {true, false}) {
    INFO("one length: " << one_length);
    const auto r = scntest::resolve_bytes(scntest::arc_base(scntest::kCurved, one_length ? scntest::kOneLength : "") +
                                          GroupText()
                                              .drop("cue_range_m")
                                              .set("rcs_mean_m2", "10000.0")
                                              .set("cue_range_rule", "\"PD-LEVEL\"")
                                              .set("cue_pd", "0.9")
                                              .text());
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.s->ok);
    CHECK(r.count("SCN_CUECLAMP") == 4);
    CHECK(r.first("SCN_CUECLAMP")->severity == "W-CUECLAMP");
    for (std::size_t i = 0; i < 4; ++i) {
      CHECK(get_real(element(r, i), "cue_range_m", 0.0) == (one_length ? 200000.0 : 500000.0));
      CHECK(get_string(element(r, i), "origin.cue_range_rule", "") == "PD-LEVEL");
    }
  }
  {
    // Algorithm 10.2 converts PD-LEVEL before placement and keeps the warning only for an accepted member.
    // The second member here always violates EQ-10-017 and reaches SCN_REDRAW_LIMIT without W-CUECLAMP.
    const auto r = scntest::resolve_bytes(scntest::arc_base() + scntest::point_group(2)
                                                                    .drop("cue_range_m")
                                                                    .set("rcs_mean_m2", "10000.0")
                                                                    .set("cue_range_rule", "\"PD-LEVEL\"")
                                                                    .set("cue_pd", "0.9")
                                                                    .text());
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    CHECK(r.count("SCN_REDRAW_LIMIT") == 1);
    REQUIRE(r.count("SCN_CUECLAMP") == 1);
    CHECK(r.first("SCN_CUECLAMP")->target_id == 65536);
  }
}

TEST_CASE("10.4.1 members carry the per-target defaults; the FULL file re-reads to the same bytes (REQ-SCN-015)",
          "[scenario]") {
  struct V {
    const char* label;
    const char* models;
    GroupText group;
    std::vector<std::pair<const char*, const char*>> defaults;  // member field and its default as text
  };
  const V vs[] = {
      {"SINGER-LAT", "MDL-TGT-AIRRAND-v1 = \"SINGER-LAT\"\n",
       GroupText().set("count", "12").set("maneuver", "\"RANDOM\"").set("aircraft.singer",
                                                                          "{ sigma_mps2 = 10.0, tau_s = 20.0 }"),
       {}},
      {"WEAVE", "MDL-TGT-AIRRAND-v1 = \"WEAVE\"\n",
       GroupText().set("count", "12").set("maneuver", "\"RANDOM\"").set(
           "aircraft.weave", "{ amp_radps = 0.05, freq_radps = 0.5, end_us = 60_000_000 }"),
       {{"aircraft.weave.phase_rad", "0.0"}, {"aircraft.weave.start_us", "0"}}},
  };
  for (const V& v : vs) {
    INFO(v.label);
    scntest::Case c;
    c.scenario = "scn_vv_unit";
    c.bytes = scntest::arc_base(scntest::kCurved, v.models) + v.group.text();
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->ok);
    REQUIRE_FALSE(r.s->targets.empty());
    const TomlValue& el = element(r, 0);
    for (const auto& [field, text] : v.defaults) {
      const TomlValue* x = el.find_path(field);
      REQUIRE(x != nullptr);
      std::string got;
      REQUIRE(sim::serial::append_toml_value(got, *x));
      CHECK(got == text);
    }
    CHECK(get_string(el, "kind", "") == "AIRCRAFT-RANDOM");
    CHECK(get_string(el, "origin.maneuver", "") == v.label);
    CHECK(el.find_path("segments.a_h") == nullptr);
    const scntest::Result again = scntest::reresolve(r, c);
    INFO(again.lines());
    REQUIRE(again.s.has_value());
    REQUIRE(again.s->ok);
    CHECK(again.count("CFG_INACTIVE_KEY") == 0);
    CHECK(scn::full_file_text(*again.s, scntest::kVersion) == scn::full_file_text(*r.s, scntest::kVersion));
    CHECK(again.s->scenario_hash == r.s->scenario_hash);
  }
}

TEST_CASE("10.3.7: a group of count 0 keeps its TargetId block and has a statistics element", "[scenario]") {
  const auto r = scntest::resolve_bytes(scntest::arc_base() + GroupText().set("name", "\"g0\"").set("count", "0").text() +
                                        GroupText().set("name", "\"g1\"").set("count", "3").text());
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK(r.s->ok);
  REQUIRE(r.s->targets.size() == 3);
  CHECK(r.s->targets[0].id == 131072);
  CHECK(r.s->targets[0].name == "g1-0");
  REQUIRE(r.s->groups.size() == 2);
  CHECK(r.s->groups[0].name == "g0");
  CHECK(r.s->groups[0].count == 0);
  CHECK(r.s->groups[0].attempts_mean == 0.0);
  CHECK(r.s->groups[1].count == 3);
}

TEST_CASE("10.2.3 absolute grid G_i: spawn and stop on and off the grid", "[scenario]") {
  const std::string head = scntest::arc_base(scntest::kFlat);
  {
    const auto r = scntest::resolve_bytes(
        head + scntest::straight_target("on", 0.0, 60000.0, 90.0, "spawn_us = 100_000\nlife_us = 200_000"), true);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->grids.size() == 1);
    CHECK(r.s->grids[0].m0 == 2);      // 100 000 us is a grid time
    CHECK(r.s->grids[0].size() == 4);  // 100 000 ... 250 000 (< t_stop = 300 000)
  }
  {
    const auto r = scntest::resolve_bytes(
        head + scntest::straight_target("off", 0.0, 60000.0, 90.0, "spawn_us = 100_001\nlife_us = 199_999"), true);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->grids.size() == 1);
    CHECK(r.s->grids[0].m0 == 3);      // first grid time 150 000 us
    CHECK(r.s->grids[0].size() == 3);  // 150 000, 200 000, 250 000
  }
  {
    // No grid time in [100 001, 149 999): an explicit target that is never covered on its grid.
    const auto r = scntest::resolve_bytes(
        head + scntest::straight_target("none", 0.0, 60000.0, 90.0, "spawn_us = 100_001\nlife_us = 49_998"), true);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.count("SCN_NEVER_COVERED") == 1);
    CHECK_FALSE(r.s->ok);
  }
}
