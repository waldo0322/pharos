// SPDX-License-Identifier: MIT
// tests/unit/scenario/test_resolver.cpp: stage S3 on explicit targets: BLAIR-PRESET (TV-SCN-006) and its
// experimental mark off FLAT, the S3 rows of TV-SCN-012 (#20 - #24), SCN_NO_TARGET, the SCN_MACRO rules on maneuver
// times and turn magnitudes, a path that is not finite, the resolved scenario file and its re-reading (10.1.8,
// TST-SCN-013) without SCN_NEVER_COVERED for generated members, the cancel request, the run's target simulation
// built from S, and the largest range at which a target is covered.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <pharos/geo.hpp>

#include "core/config/writer.hpp"
#include "core/serial/toml_tree.hpp"
#include "unit/scenario/scenario_test_util.hpp"
#include "world/radar/waveform.hpp"
#include "world/scenario/element.hpp"
#include "world/scenario/tree_access.hpp"
#include "world/target/target_sim.hpp"

using Catch::Matchers::WithinRel;
namespace scn = sim::world::scenario;
namespace fs = std::filesystem;
using scn::detail::get_int;
using scn::detail::get_string;

namespace {

const sim::serial::TomlValue& element0(const scntest::Result& r) { return r.s->tree.find("target")->as_array().at(0); }

std::vector<std::string> s3_rules(const scntest::Result& r) {
  std::vector<std::string> out;
  for (const auto& m : r.log.messages())
    if (m.stage == sim::core::config::Stage::kS3) out.push_back(m.rule);
  return out;
}

// A straight target t1 inside the coverage with these lines added.
scntest::Result resolve_target(const std::string& extra, std::string_view presets = scntest::kCurved,
                               std::string_view models = "") {
  return scntest::resolve_bytes(scntest::arc_base(presets, models) +
                                scntest::straight_target("t1", 0.0, 60000.0, 90.0, extra));
}

// One TURN macro with these magnitude fields.
std::string turn_macro(const std::string& magnitude) {
  return "segments.macros = [ { type = \"TURN\", t_on_us = 20_000_000, t_off_us = 40_000_000, dir = \"RIGHT\", " +
         magnitude + " } ]";
}

// S3 refuses target t1 with this one E-CFG message. `warning` is the rule of the only other message, if there is one.
void expect_one_error(const scntest::Result& r, std::string_view rule, std::string_view text,
                      std::string_view warning = {}) {
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK_FALSE(r.s->ok);
  CHECK(r.s->targets.empty());
  std::vector<std::string> rules{std::string(rule)};
  if (!warning.empty()) rules.emplace_back(warning);
  REQUIRE(s3_rules(r) == rules);
  const sim::core::config::Message* m = r.first(rule);
  CHECK(m->severity == "E-CFG");
  CHECK(m->path == "target[t1]");
  CHECK(m->text == text);
}

}  // namespace

TEST_CASE("S3 reports the array settings when no beamwidth can be computed", "[scenario][resolver]") {
  for (const std::string mono : {"BLAIR-SIGNAL", "GAUSS-249"}) {
    for (bool squint : {false, true}) {
      if (squint && mono == "GAUSS-249") continue;
      CAPTURE(mono, squint);
      scntest::Case c;
      c.set_list = {"models.MDL-RAD-MONOPULSE-v1=\"" + mono + "\"",
                    squint ? "radar.pattern.squint0_deg=3.0" : "radar.n_elem=10"};
      const auto r = scntest::resolve(c);
      INFO(r.lines());
      REQUIRE(r.s);
      CHECK_FALSE(r.s->ok);
      REQUIRE(s3_rules(r) == std::vector<std::string>{"CFG_COMBINATION"});
      CHECK(r.lines().find(squint ? "radar.n_elem = 55" : "radar.n_elem = 10") != std::string::npos);
      CHECK(r.lines().find(squint ? "radar.pattern.squint0_deg = 3.0" : "radar.pattern.squint0_deg = 0.9") != std::string::npos);
      CHECK(r.lines().find("radar.pattern.norm_const_lin = 1.43") != std::string::npos);
    }
  }
  scntest::Case c;
  c.set_list = {"models.MDL-RAD-MONOPULSE-v1=\"BLAIR-SIGNAL\"", "radar.n_elem=20"};
  const auto r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s);
  CHECK(r.s->ok);
}

TEST_CASE("TV-SCN-006: T1 lateral-acceleration channel of the resolved BLAIR-PRESET target", "[scenario][tv]") {
  scntest::Case c;
  c.scenario = "scn_blair_t1";
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  const auto& el = element0(r);
  CHECK(get_string(el, "kind", "") == "AIRCRAFT-SEGMENTS");
  CHECK(get_string(el, "origin.kind", "") == "BLAIR-PRESET");
  CHECK(get_string(el, "origin.preset", "") == "T1");
  CHECK(get_string(el, "origin.variant", "") == "RECON-FIG");
  CHECK(el.find("preset") == nullptr);
  CHECK(el.find_path("segments.macros")->as_array().empty());
  const auto a_h = scn::channel_from_toml(el.find_path("segments.a_h"));
  REQUIRE(a_h.has_value());
  const std::int64_t t[10] = {59570000, 61470000, 62970000, 77280000, 80780000,
                              109430000, 111330000, 112830000, 128600000, 132100000};
  const std::uint64_t bits[10] = {0x0ull,
                                  std::bit_cast<std::uint64_t>(-0x1.39d013a92a305p+4),
                                  std::bit_cast<std::uint64_t>(-0x1.0fc515565f284p+4),
                                  std::bit_cast<std::uint64_t>(-0x1.0fc515565f284p+4),
                                  0x0ull,
                                  0x0ull,
                                  std::bit_cast<std::uint64_t>(-0x1.d6b81d7dbf488p+4),
                                  std::bit_cast<std::uint64_t>(-0x1.bbcc5e8e45c4bp+4),
                                  std::bit_cast<std::uint64_t>(-0x1.bbcc5e8e45c4bp+4),
                                  0x0ull};
  REQUIRE(a_h->size() == 10);
  for (std::size_t i = 0; i < 10; ++i) {
    INFO("breakpoint " << i);
    CHECK((*a_h)[i].t_us == t[i]);
    const double v = (*a_h)[i].value == 0.0 ? 0.0 : (*a_h)[i].value;  // 0x0.0p+0 (no negative zero)
    CHECK(std::bit_cast<std::uint64_t>(v) == bits[i]);
  }
  // W-BLAIRGEO only off FLAT; the file uses blair96_geometry (FLAT), so S3 adds no experimental mark.
  CHECK(r.count("SCN_BLAIRGEO") == 0);
  CHECK(r.s->experimental_marks.empty());
  // 10.6.3: the cue at the first grid time (0 us).
  const sim::world::target::TargetSimConfig tcfg = scn::target_sim_config(*r.s, 1996, 0);
  sim::world::target::Findings f;
  const sim::world::target::TargetSim sim(tcfg, scn::target_specs(*r.s), f);
  REQUIRE(sim.cue(0).has_value());
  CHECK(sim.cue(0)->t_us == 0);
  CHECK(sim.lifetime(0).t_stop_us == 165000000);
  CHECK_FALSE(sim::world::target::has_error(f));
}

TEST_CASE("BLAIR-PRESET on CURVED-SPHERE writes W-BLAIRGEO and the experimental mark SCN_BLAIRGEO (10.1.6, 10.3.2)",
          "[scenario]") {
  scntest::Case c;
  c.scenario = "scn_blair_t1";
  c.edit = [](std::string& s) { scntest::replace(s, "\"blair96_geometry\", ", ""); };  // registry CURVED-SPHERE
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  CHECK(r.count("SCN_BLAIRGEO") == 1);
  CHECK(r.first("SCN_BLAIRGEO")->severity == "W-BLAIRGEO");
  CHECK(r.s->experimental_marks == std::vector<std::string>{"SCN_BLAIRGEO"});
  // The run assembly adds the S3 mark to the S2 marks of C: EXPERIMENTAL_VARIANT (CH12 12.7.4).
  sim::core::config::ResolvedConfig rc = *r.config.config;
  CHECK_FALSE(rc.exploratory.has(sim::core::config::ExploratoryReason::kExperimentalVariant));
  scn::add_scenario_marks(rc, *r.s);
  CHECK(rc.exploratory.has(sim::core::config::ExploratoryReason::kExperimentalVariant));
  CHECK(rc.exploratory.experimental_marks == std::vector<std::string>{"SCN_BLAIRGEO"});
  // The re-read FULL file (an AIRCRAFT-SEGMENTS target of origin.kind BLAIR-PRESET) keeps the warning and the mark.
  const scntest::Result again = scntest::reresolve(r, c);
  INFO(again.lines());
  REQUIRE(again.s.has_value());
  REQUIRE(again.s->ok);
  CHECK(again.count("SCN_BLAIRGEO") == 1);
  CHECK(again.s->experimental_marks == std::vector<std::string>{"SCN_BLAIRGEO"});
}

TEST_CASE("TV-SCN-012 #20 - #24: the S3 rows", "[scenario][tv]") {
  // An arc without turns; one_length: with a 1 ms dwell for every range.
  const auto arc_at = [](std::string& s, std::string_view range_m, std::string_view alt_m, bool one_length) {
    scntest::replace(s, "arc.slant_range_m = 90_000.0", "arc.slant_range_m = " + std::string(range_m));
    scntest::replace(s, "arc.alt_m = 5000.0", "arc.alt_m = " + std::string(alt_m));
    const auto a = s.find("arc.turns = [");
    s = s.substr(0, a) + "arc.turns = []\n";
    if (one_length) scntest::replace(s, "[models]\n", "[models]\n" + std::string(scntest::kOneLength));
  };
  const auto far = [&arc_at](std::string& s) { arc_at(s, "150_000.0", "3000.0", true); };
  {  // #20
    scntest::Case c;
    c.edit = far;
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    // Exactly these three, in the 10.5.1 order (same target source: rule token order).
    CHECK(s3_rules(r) == std::vector<std::string>{"SCN_NEVER_COVERED", "SCN_NOCUE", "SCN_SPAWN_COVERAGE"});
    CHECK(r.first("SCN_SPAWN_COVERAGE")->severity == "E-CFG");
    CHECK(r.first("SCN_SPAWN_COVERAGE")->line() ==
          "E-CFG SCN_SPAWN_COVERAGE target[t1]#0@0 target[t1] = -: the target is outside the coverage at spawn "
          "(RANGE_WINDOW)");
  }
  {  // #21
    scntest::Case c;
    c.edit = [&far](std::string& s) {
      far(s);
      scntest::replace(s, "name = \"t1\"", "name = \"t1\"\nspawn_outside_ok = true");
    };
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    CHECK(r.first("SCN_SPAWN_COVERAGE")->severity == "W-SPAWNOUT");
    CHECK(s3_rules(r) == std::vector<std::string>{"SCN_NEVER_COVERED", "SCN_NOCUE", "SCN_SPAWN_COVERAGE"});
    CHECK(r.count("SCN_NEVER_COVERED") == 1);
    CHECK(r.first("SCN_NEVER_COVERED")->severity == "E-CFG");
  }
  {  // #22
    scntest::Case c;
    c.edit = [](std::string& s) { scntest::replace(s, "t_on_us = 110_000_000", "t_on_us = 90_000_000"); };
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    CHECK(s3_rules(r) == std::vector<std::string>{"SCN_TEMPLATE"});
  }
  {  // #23: the input of #20 with the default dwell rule
    scntest::Case c;
    c.edit = [&arc_at](std::string& s) { arc_at(s, "150_000.0", "3000.0", false); };
    c.keep_grids = true;
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.s->ok);
    CHECK(s3_rules(r).empty());
    REQUIRE(r.s->grids.size() == 1);
    CHECK(r.s->grids[0].t_cue_us == 0);
  }
  {  // #24
    scntest::Case c;
    c.edit = [&arc_at](std::string& s) { arc_at(s, "290_000.0", "10_000.0", false); };
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    CHECK(s3_rules(r) == std::vector<std::string>{"SCN_NEVER_COVERED", "SCN_NOCUE", "SCN_SPAWN_COVERAGE"});
    CHECK(r.first("SCN_SPAWN_COVERAGE")->line() ==
          "E-CFG SCN_SPAWN_COVERAGE target[t1]#0@0 target[t1] = -: the target is outside the coverage at spawn "
          "(RANGE_WINDOW)");
  }
}

TEST_CASE("AIRCRAFT-ARC: an AWAY turn beyond the receive window is SCN_TEMPLATE (10.3.4)", "[scenario]") {
  struct Row {
    const char* range_m;
    const char* alt_m;
    bool one_length;
    bool ok;
  };
  for (const Row& row : {
           // 133 km, 3 g AWAY turn at 40 s: about 138.3 km, beyond the 135 865.9 m receive-window limit of a 1 ms dwell
           // of waveform 8, inside the one of the 2 ms dwell.
           Row{"133_000.0", "5000.0", true, false},
           Row{"133_000.0", "5000.0", false, true},
           // From 283 km the same turn ends beyond the 285 762.2 m of the 2 ms dwell.
           Row{"283_000.0", "10_000.0", false, false},
       }) {
    INFO(row.range_m << ", one length: " << row.one_length);
    scntest::Case c;
    c.edit = [&row](std::string& s) {
      scntest::replace(s, "arc.slant_range_m = 90_000.0", "arc.slant_range_m = " + std::string(row.range_m));
      scntest::replace(s, "arc.alt_m = 5000.0", "arc.alt_m = " + std::string(row.alt_m));
      scntest::replace(s, "cue_range_m = 200_000.0", "cue_range_m = 300_000.0");
      const auto a = s.find("arc.turns = [");
      s = s.substr(0, a) + "arc.turns = [ { t_on_us = 40_000_000, n_g = 3.0, side = \"AWAY\" } ]\n";
      if (row.one_length) scntest::replace(s, "[models]\n", "[models]\n" + std::string(scntest::kOneLength));
    };
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.count("SCN_TEMPLATE") == (row.ok ? 0u : 1u));
    CHECK(r.s->ok == row.ok);
  }
}

TEST_CASE("SCN_NO_TARGET: a scenario without targets and groups", "[scenario]") {
  scntest::Case c;
  c.edit = [](std::string& s) { s = s.substr(0, s.find("[[target]]")); };
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK_FALSE(r.s->ok);
  REQUIRE(r.count("SCN_NO_TARGET") == 1);
  CHECK(r.first("SCN_NO_TARGET")->line().rfind("E-CFG SCN_NO_TARGET scenarios/scn_arc_single.toml:1:1 - = -: ", 0) == 0);
}

TEST_CASE("SCN_TRACK_CLASS: an explicit target's class nobody declares", "[scenario]") {
  scntest::Case c;
  c.edit = [](std::string& s) { scntest::replace(s, "name = \"t1\"", "name = \"t1\"\ntrack_class = \"nosuch\""); };
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  CHECK_FALSE(r.s->ok);
  REQUIRE(r.count("SCN_TRACK_CLASS") == 1);
  CHECK(r.first("SCN_TRACK_CLASS")->stage == sim::core::config::Stage::kS3);
  CHECK(r.first("SCN_TRACK_CLASS")->line() ==
        "E-CFG SCN_TRACK_CLASS target[t1]#0@0 target[t1] = -: track class nosuch is not declared (CH10 10.2.5)");
}

TEST_CASE("AIRCRAFT-SEGMENTS: macros composed into breakpoints (EQ-10-007, REQ-SCN-010)", "[scenario]") {
  scntest::Case c;
  c.edit = [](std::string& s) {
    s = s.substr(0, s.find("[[target]]"));
    s += "[[target]]\nname = \"m\"\nkind = \"AIRCRAFT-SEGMENTS\"\nspawn_us = 0\nrcs_mean_m2 = 1.0\n"
         "cue_range_rule = \"DECLARED\"\ncue_range_m = 200_000.0\nsegments.x0_m = 0.0\nsegments.y0_m = 60_000.0\n"
         "segments.alt_m = 3000.0\n"
         "segments.speed_mps = 250.0\nsegments.course_deg = 90.0\n"
         "segments.a_h = [[0, 2.0], [100_000_000, 2.0]]\n"
         "segments.macros = [ { type = \"TURN\", t_on_us = 20_000_000, t_off_us = 40_000_000, dir = \"RIGHT\", a_pl_mps2 = 10.0 } ]\n";
  };
  const scntest::Result r = scntest::resolve(c);
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  const auto& el = element0(r);
  CHECK(el.find_path("segments.macros")->as_array().empty());
  const auto a_h = scn::channel_from_toml(el.find_path("segments.a_h"));
  REQUIRE(a_h.has_value());
  // TURN breakpoints (20, 21.9, 40, 43.5 s) on the base 2.0, plus the explicit 0 and 100 s points.
  REQUIRE(a_h->size() == 6);
  CHECK((*a_h)[0].value == 2.0);
  CHECK((*a_h)[1].t_us == 20000000);
  CHECK((*a_h)[1].value == 2.0);
  CHECK((*a_h)[2].t_us == 21900000);
  CHECK((*a_h)[2].value == 12.0);
  CHECK((*a_h)[3].value == 12.0);
  CHECK((*a_h)[4].value == 2.0);
  CHECK((*a_h)[5].t_us == 100000000);
}

TEST_CASE("SCN_MACRO: breakpoint times are nonnegative and strictly increasing (10.3.3)", "[scenario]") {
  struct Row {
    const char* list;
    const char* values;  // the first bad breakpoint and the one before it
  };
  const Row rows[] = {
      {"[[0, 0.0], [9_000_000, 0.1], [9_000_000, 0.0]]", "breakpoint 2 is at 9000000 us, breakpoint 1 at 9000000 us"},
      {"[[0, 0.0], [9_000_000, 0.1], [5_000_000, 0.0]]", "breakpoint 2 is at 5000000 us, breakpoint 1 at 9000000 us"},
      {"[[-5, 0.0], [9_000_000, 0.1]]", "breakpoint 0 is at -5 us"},
  };
  for (const std::string channel : {"a_t", "a_h", "q"}) {
    for (const Row& row : rows) {
      for (const bool with_macro : {false, true}) {
        INFO(channel << " = " << row.list << (with_macro ? ", with a macro" : ""));
        expect_one_error(resolve_target("segments." + channel + " = " + row.list +
                                        (with_macro ? "\n" + turn_macro("a_pl_mps2 = 10.0") : std::string())),
                         "SCN_MACRO",
                         "segments." + channel + ": breakpoint times must be nonnegative and strictly increasing "
                                                 "(CH10 10.3.3); " + row.values);
      }
    }
  }
}

TEST_CASE("SCN_MACRO: negative macro times, and maneuver times outside the time range (10.3.3, CH03 3.1.1)",
          "[scenario]") {
  struct Row {
    const char* lines;
    const char* text;
  };
  const Row rows[] = {
      {"segments.macros = [ { type = \"TURN\", t_on_us = -5, t_off_us = 40_000_000, dir = \"RIGHT\", n_g = 3.0 } ]",
       "segments.macros: TURN t_on_us = -5 is negative (CH10 10.3.3)"},
      {"segments.macros = [ { type = \"TURN\", t_on_us = 0, t_off_us = -5, dir = \"RIGHT\", n_g = 3.0 } ]",
       "segments.macros: TURN t_off_us = -5 is negative (CH10 10.3.3)"},
      {"segments.macros = [ { type = \"PITCH-TRI\", t0_us = -5, tp_us = 1, t1_us = 2_000_000, dgamma_deg = 5.0 } ]",
       "segments.macros: PITCH-TRI t0_us = -5 is negative (CH10 10.3.3)"},
      {"segments.macros = [ { type = \"PITCH-TRAP\", t0_us = -9223372036854775808, t1_us = 1, t2_us = 2, t3_us = 3, "
       "level = true } ]",
       "segments.macros: PITCH-TRAP t0_us = -9223372036854775808 is negative (CH10 10.3.3)"},
      // 2^62 = 4611686018427387904 is the first time outside the range.
      {"segments.a_h = [[4611686018427387904, 0.0]]",
       "segments.a_h: breakpoint 0 at 4611686018427387904 us plus spawn_us = 0 is outside the time range [0, 2^62) us "
       "(CH03 3.1.1)"},
      {"spawn_us = 5\nsegments.q = [[0, 0.0], [4611686018427387899, 0.0]]",
       "segments.q: breakpoint 1 at 4611686018427387899 us plus spawn_us = 5 is outside the time range [0, 2^62) us "
       "(CH03 3.1.1)"},
      {"segments.macros = [ { type = \"TURN\", t_on_us = 4611686018427387900, t_off_us = 4611686018427387903, "
       "dir = \"RIGHT\", n_g = 3.0 } ]",
       "segments.macros: TURN t_on_us = 4611686018427387900 plus the rise time plus spawn_us = 0 is outside the time "
       "range [0, 2^62) us (CH03 3.1.1)"},
      {"segments.macros = [ { type = \"TURN\", t_on_us = 0, t_off_us = 4611686018427387903, dir = \"RIGHT\", "
       "a_pl_mps2 = 10.0, a_pk_mps2 = 12.0 } ]",
       "segments.macros: TURN t_off_us = 4611686018427387903 plus the fall time plus spawn_us = 0 is outside the time "
       "range [0, 2^62) us (CH03 3.1.1)"},
  };
  for (const Row& row : rows) {
    INFO(row.lines);
    expect_one_error(resolve_target(row.lines), "SCN_MACRO", row.text);
  }
  // The last time inside the range is accepted.
  const scntest::Result last = resolve_target("spawn_us = 5\nsegments.q = [[0, 0.0], [4611686018427387898, 0.0]]");
  INFO(last.lines());
  REQUIRE(last.s.has_value());
  CHECK(last.s->ok);
}

TEST_CASE("SCN_GEN_PARAM: a weave window that ends outside the time range (CH03 3.1.1, CH05 5.4.4)", "[scenario]") {
  std::string target = scntest::straight_target(
      "t1", 0.0, 60000.0, 90.0,
      "spawn_us = 5\naircraft.weave.amp_radps = 0.05\naircraft.weave.freq_radps = 0.5\n"
      "aircraft.weave.end_us = 4611686018427387899");
  scntest::replace(target, "AIRCRAFT-SEGMENTS", "AIRCRAFT-RANDOM");
  const std::string base = scntest::arc_base(scntest::kCurved, "MDL-TGT-AIRRAND-v1 = \"WEAVE\"\n");
  expect_one_error(scntest::resolve_bytes(base + target), "SCN_GEN_PARAM",
                   "aircraft.weave.end_us = 4611686018427387899 plus spawn_us = 5 is outside the time range "
                   "[0, 2^62) us (CH03 3.1.1)");
  scntest::replace(target, "4611686018427387899", "4611686018427387898");
  const scntest::Result last = scntest::resolve_bytes(base + target);
  INFO(last.lines());
  REQUIRE(last.s.has_value());
  CHECK(last.s->ok);
}

TEST_CASE("SCN_MACRO: the magnitude of a TURN is positive (10.3.3, CH05 5.2.6)", "[scenario]") {
  struct Row {
    const char* variant;
    const char* magnitude;
    const char* text;
  };
  const Row rows[] = {
      {"LATERAL", "a_pl_mps2 = 0.0", "a_pl_mps2 = 0 is not positive"},
      {"LATERAL", "a_pl_mps2 = -30.0", "a_pl_mps2 = -30 is not positive"},
      {"LATERAL", "a_pl_mps2 = -30.0, a_pk_mps2 = 30.0", "a_pl_mps2 = -30 is not positive"},
      {"LATERAL", "n_g = 0.0", "n_g = 0 is not positive"},
      {"LATERAL", "n_g = -3.0", "n_g = -3 is not positive"},
      {"LOADFACTOR", "a_pl_mps2 = 0.0", "a_pl_mps2 = 0 is not positive"},
      {"LOADFACTOR", "a_pl_mps2 = -30.0", "a_pl_mps2 = -30 is not positive"},
      {"LOADFACTOR", "n_g = 0.0", "n_g = 0 is not above 1 (LOADFACTOR)"},
      {"LOADFACTOR", "n_g = -3.0", "n_g = -3 is not above 1 (LOADFACTOR)"},
      {"LOADFACTOR", "n_g = 0.5", "n_g = 0.5 is not above 1 (LOADFACTOR)"},
      {"LOADFACTOR", "n_g = 1.0", "n_g = 1 is not above 1 (LOADFACTOR)"},
  };
  const auto models = [](std::string_view variant) { return "MDL-TGT-AIRSEG-v1 = \"" + std::string(variant) + "\"\n"; };
  for (const Row& row : rows) {
    INFO(row.variant << ", " << row.magnitude);
    expect_one_error(resolve_target(turn_macro(row.magnitude), scntest::kCurved, models(row.variant)), "SCN_MACRO",
                     std::string("segments.macros[0]: ") + row.text);
  }
  // A load factor of 0.5 is a turn of 0.5 g0 under LATERAL.
  const scntest::Result half = resolve_target(turn_macro("n_g = 0.5"));
  INFO(half.lines());
  REQUIRE(half.s.has_value());
  REQUIRE(half.s->ok);
  const auto a_h = scn::channel_from_toml(element0(half).find_path("segments.a_h"));
  REQUIRE(a_h.has_value());
  REQUIRE(a_h->size() == 4);
  CHECK((*a_h)[1].value == 4.903325);
  // The square of a load factor of 1e155 overflows. The rise ends 1.9 s after the start of the turn.
  expect_one_error(resolve_target(turn_macro("n_g = 1e155"), scntest::kCurved, models("LOADFACTOR")), "SCN_MACRO",
                   "the turn acceleration of the macros is not finite at 21900000 us");
}

TEST_CASE("SCN_AIRCRAFT_DOMAIN: a path that is not finite is refused with its message (CH05 5.2.3)", "[scenario]") {
  // The magnitude of the acceleration overflows at spawn. In the last row the first integration step gives a velocity
  // whose components are finite and whose magnitude is not.
  struct Row {
    std::string_view presets;
    const char* lines;
    const char* from_us;
    std::string_view warning = {};
  };
  const Row rows[] = {{scntest::kCurved, "segments.a_h = [[0, 1e308]]", "0"},
                      {scntest::kCurved, "segments.a_t = [[0, 1e300]]", "0"},
                      {scntest::kCurved, "segments.q = [[0, 1e200]]", "0"},
                      {scntest::kFlat, "segments.a_h = [[0, 1.7e308]]", "0"},
                      {scntest::kFlat, "segments.a_t = [[0, 1e300]]", "0"},
                      {scntest::kFlat, "segments.q = [[0, 1e200]]", "0"},
                      {scntest::kFlat, "life_us = 50_000\nsegments.q = [[0, 1e43]]", "50000", "SCN_AIRLIM"}};
  for (const Row& row : rows) {
    INFO(row.lines << (row.presets.empty() ? " on CURVED-SPHERE" : " on FLAT"));
    expect_one_error(resolve_target(row.lines, row.presets), "SCN_AIRCRAFT_DOMAIN",
                     std::string("the position, velocity or acceleration of the aircraft is not finite from ") +
                         row.from_us + " us on (CH05 5.2.3)",
                     row.warning);
  }
  // The speed falls to 0 at the end, where the acceleration is not finite. Both causes are named.
  std::string t = scntest::straight_target("t1", 0.0, 60000.0, 0.0,
                                           "spawn_us = 25_000\nlife_us = 36_250\nsegments.a_t = [[0, -1600.0]]");
  scntest::replace(t, "segments.speed_mps = 250.0", "segments.speed_mps = 58.0");
  expect_one_error(scntest::resolve_bytes(scntest::arc_base(scntest::kFlat) + t), "SCN_AIRCRAFT_DOMAIN",
                   "aircraft speed below v_min = 50 m/s or |path angle| above 80 deg (minimum speed 0 m/s, maximum "
                   "|gamma| 0 rad), first at 61250 us (CH05 5.2.3); the position, velocity or acceleration of the "
                   "aircraft is not finite from 61250 us on (CH05 5.2.3)",
                   "SCN_AIRLIM");
}

TEST_CASE("Resolved scenario file: meta, H_scn, and re-reading gives the same bytes (TST-SCN-013)", "[scenario]") {
  for (const char* name : {"scn_blair_t1", "scn_blair_t2", "scn_blair_t3", "scn_blair_t4", "scn_blair_t5", "scn_blair_t6",
                           "scn_arc_single", "scn_load_base", "scn_load_w2", "scn_overload_demo"}) {
    scntest::Case c;
    c.scenario = name;
    const scntest::Result r = scntest::resolve(c);
    INFO(name << "\n" << r.lines().substr(0, 3000));
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->ok);
    CHECK(get_string(r.s->tree, "meta.resolution", "") == "FULL");
    CHECK(get_string(r.s->tree, "meta.generator", "") == scntest::kVersion);
    CHECK(get_string(r.s->tree, "meta.resolved_from", "") == r.config.config->config_hash);
    CHECK(r.s->scenario_hash.size() == 64);
    for (const auto& el : r.s->tree.find("target")->as_array()) {
      CHECK(el.find("id") != nullptr);
      CHECK(el.find("name") != nullptr);
      CHECK(el.find("track_class") != nullptr);
      CHECK(el.find_path("origin.kind") != nullptr);
    }
    const std::string text = scn::full_file_text(*r.s, scntest::kVersion);
    const scntest::Result again = scntest::reresolve(r, c);
    INFO(again.lines().substr(0, 3000));
    REQUIRE(again.s.has_value());
    REQUIRE(again.s->ok);
    CHECK(again.count("CFG_INACTIVE_KEY") == 0);
    CHECK(again.config.config->exploratory.reasons() == r.config.config->exploratory.reasons());
    CHECK(scn::full_file_text(*again.s, scntest::kVersion) == text);
    CHECK(again.s->scenario_hash == r.s->scenario_hash);
    // The run's targets from the re-read file are the same (the truth uses the written values only).
    REQUIRE(again.s->targets.size() == r.s->targets.size());
    for (std::size_t i = 0; i < r.s->targets.size(); ++i) {
      CHECK(again.s->targets[i].motion.init.course_rad == r.s->targets[i].motion.init.course_rad);
      CHECK(again.s->targets[i].motion.a_h.size() == r.s->targets[i].motion.a_h.size());
    }
  }
}

TEST_CASE("Expanded targets keep their models and classes through FULL and CONFIG files", "[scenario][resolver]") {
  namespace cfg = sim::core::config;
  scntest::Case c;
  SECTION("arc") { c.scenario = "scn_arc_single"; }
  SECTION("Blair benchmark with an experimental variant") {
    c.scenario = "scn_blair_t1";
    c.set_list = {"models.MDL-TGT-BLAIR6-v1=\"RECON-TEXT\""};
  }
  SECTION("random turns") {
    c.scenario = "scn_demo_50ac";
    c.set_list = {"target_group[ac].count=1"};
  }
  SECTION("all groups empty") {
    c.scenario = "scn_load_base";
    c.set_list = {"target_group[ac].count=0"};
  }
  SECTION("an empty group is the only use of a second class") {
    c.scenario = "scn_load_w2";
    c.set_list = {"target_group[ac1].count=1", "target_group[ac10].count=0"};
  }
  const auto first = scntest::resolve(c);
  INFO(first.lines());
  REQUIRE(first.s);
  REQUIRE(first.s->ok);
  const auto second = scntest::reresolve(first, c);
  INFO(second.lines());
  REQUIRE(second.s);
  REQUIRE(second.s->ok);
  CHECK(second.count("CFG_INACTIVE_KEY") == 0);
  CHECK(second.s->scenario_hash == first.s->scenario_hash);
  CHECK(scn::full_file_text(*second.s, scntest::kVersion) == scn::full_file_text(*first.s, scntest::kVersion));
  const auto& expanded = *second.config.config;
  CHECK(expanded.classes == first.config.config->classes);
  const auto tree = cfg::config_file_tree(expanded.tree, scntest::kVersion);
  const auto third = scntest::resolve_bytes(cfg::write_canonical(tree, scntest::kVersion));
  INFO(third.lines());
  REQUIRE(third.s);
  REQUIRE(third.s->ok);
  CHECK(third.count("CFG_INACTIVE_KEY") == 0);
  CHECK(third.config.config->config_hash == expanded.config_hash);
  CHECK(third.s->scenario_hash == second.s->scenario_hash);
  CHECK(third.config.config->classes == expanded.classes);
  CHECK(third.config.config->exploratory.reasons() == first.config.config->exploratory.reasons());
  if (c.scenario == "scn_blair_t1") CHECK(third.config.config->exploratory.exploratory());
}

TEST_CASE("Missing policy keys distinguish a target's class from a class retained after expansion", "[scenario][resolver]") {
  scntest::Case c;
  c.scenario = "scn_load_w2";
  c.set_list = {"target_group[ac1].count=1", "target_group[ac10].count=0"};
  auto first = scntest::resolve(c);
  REQUIRE(first.s);
  REQUIRE(first.s->ok);
  REQUIRE(first.s->tree.erase("alg"));
  const auto again = scntest::resolve_bytes(scn::full_file_text(*first.s, scntest::kVersion));
  INFO(again.lines());
  CHECK_FALSE(again.config.config);
  CHECK(again.lines().find("alg.edf.aircraft.band_edges_m = -: class aircraft can create tracks; "
                           "ALG-EDF-v1 needs this class key") != std::string::npos);
  CHECK(again.lines().find("alg.edf.aircraft_w10.band_edges_m = -: the resolved file declares class aircraft_w10; "
                           "ALG-EDF-v1 needs this class key") != std::string::npos);
}

TEST_CASE("10.3.1 kind matrix: a field the kind does not allow is SCN_TARGET_FIELD", "[scenario]") {
  {
    scntest::Case c;
    c.scenario = "scn_blair_t1";
    c.edit = [](std::string& s) { scntest::replace(s, "preset = \"T1\"", "preset = \"T1\"\nsegments.x0_m = 5.0"); };
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK_FALSE(r.s->ok);
    REQUIRE(r.count("SCN_TARGET_FIELD") == 1);
    CHECK(r.first("SCN_TARGET_FIELD")->text == "field segments is not allowed for kind BLAIR-PRESET (CH10 10.3.1)");
  }
  {
    scntest::Case c;
    c.edit = [](std::string& s) { scntest::replace(s, "name = \"t1\"", "name = \"t1\"\nsegments.x0_m = 5.0"); };
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.count("SCN_TARGET_FIELD") == 1);
  }
  {  // PD-LEVEL with a declared cue_range_m (10.3.1)
    scntest::Case c;
    c.edit = [](std::string& s) { scntest::arc_pd_level(s, true); };
    const scntest::Result r = scntest::resolve(c);
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    CHECK(r.count("SCN_TARGET_FIELD") == 1);
  }
}

TEST_CASE("10.5.2 SCN_NEVER_COVERED: not judged for the generated members of a re-read FULL file", "[scenario]") {
  // A group of 20 members that live 10 ms: most of them have no time of the absolute grid G_i (10.2.3). They pass the
  // spawn check S at t_spawn and are accepted; on re-reading they are explicit targets of origin.kind GROUP.
  const auto r = scntest::resolve_bytes(scntest::arc_base() + scntest::GroupText()
                                                                  .set("count", "20")
                                                                  .set("life_us", "10_000")
                                                                  .text());
  INFO(r.lines());
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  REQUIRE(r.s->targets.size() == 20);
  CHECK(r.count("SCN_NOCUE") >= 1);
  scntest::Case c;
  c.scenario = "scn_vv_unit";
  const scntest::Result again = scntest::reresolve(r, c);
  INFO(again.lines());
  REQUIRE(again.s.has_value());
  CHECK(again.count("SCN_NEVER_COVERED") == 0);
  CHECK(again.s->ok);
  CHECK(scn::full_file_text(*again.s, scntest::kVersion) == scn::full_file_text(*r.s, scntest::kVersion));
  // An explicit target of another origin is judged (TV-SCN-012 #20 above; the grid edge case of test_rules.cpp).
}

TEST_CASE("CH02 2.4.2: a cancel request stops S3 between targets", "[scenario]") {
  std::atomic<bool> cancel{true};
  scntest::Case c;
  c.scenario = "scn_load_base";
  c.cancel = &cancel;
  const scntest::Result r = scntest::resolve(c);
  REQUIRE(r.s.has_value());
  CHECK(r.s->cancelled);
  CHECK_FALSE(r.s->ok);
  CHECK(r.s->targets.empty());
  CHECK(r.s->members.empty());
  CHECK_FALSE(r.s->load.has_value());
  // Not set: the same file resolves completely.
  cancel.store(false);
  const scntest::Result full = scntest::resolve(c);
  REQUIRE(full.s.has_value());
  CHECK_FALSE(full.s->cancelled);
  CHECK(full.s->ok);
  CHECK(full.s->targets.size() == 100);
}

TEST_CASE("The run's target simulation from S has the truth and cue times the S3 checks used", "[scenario]") {
  scntest::Case c;
  c.scenario = "scn_load_base";
  c.keep_grids = true;
  const scntest::Result r = scntest::resolve(c);
  REQUIRE(r.s.has_value());
  REQUIRE(r.s->ok);
  sim::world::target::Findings f;
  const sim::world::target::TargetSim sim(scn::target_sim_config(*r.s, 20270202, 0), scn::target_specs(*r.s), f);
  CHECK_FALSE(sim::world::target::has_error(f));
  REQUIRE(sim.target_count() == r.s->targets.size());
  std::size_t cued = 0;
  for (std::size_t i = 0; i < r.s->targets.size(); ++i) {
    const scn::ScenarioTarget& t = r.s->targets[i];
    const scn::TargetGrid& g = r.s->grids[i];
    CHECK(sim.lifetime(t.id).t_spawn_us == t.t_spawn_us);
    CHECK(sim.lifetime(t.id).t_stop_us == t.t_stop_us);
    const auto cue = sim.cue(t.id);
    CHECK(cue.has_value() == (g.t_cue_us >= 0));
    if (cue) {
      CHECK(cue->t_us == g.t_cue_us);
      ++cued;
    }
    const auto truth = scn::make_truth(*r.s->env, t);
    for (std::size_t k = 0; k < g.size(); k += 400) {
      const sim::Vec<3> a = sim.query_enu(t.id, g.time_at(k)).p_enu_m;
      const sim::Vec<3> b = truth->query_enu(g.time_at(k)).p;
      CHECK((a.v[0] == b.v[0] && a.v[1] == b.v[1] && a.v[2] == b.v[2]));
    }
  }
  CHECK(cued > 90);  // 10.6.5: the cue ranges exceed the spawn ranges, so nearly every member is cued at once
}

TEST_CASE("The largest covered range of a target ends at the receive window", "[scenario]") {
  // Over flat ground a target flies straight away from the radar, from 120 km to 165 km in 180 s, at a height of 3 km.
  // The dwells of the rule by range reach it all the time; dwells of 1 ms only end at 135 865.9 m. It moves 12.5 m
  // between two times of the check grid.
  for (const bool one_length : {false, true}) {
    INFO("one length: " << one_length);
    const auto r = scntest::resolve_bytes(scntest::arc_base(scntest::kFlat, one_length ? scntest::kOneLength : "") +
                                          scntest::straight_target("t1", 0.0, 120000.0, 0.0));
    INFO(r.lines());
    REQUIRE(r.s.has_value());
    REQUIRE(r.s->ok);
    const double end_m = one_length ? 299792458.0 * (1000e-6 - 93.6e-6) / 2.0 : std::hypot(165000.0, 3000.0);
    const double farthest_m = r.s->targets.at(0).covered_range_max_m;
    CHECK(farthest_m <= end_m);
    CHECK(farthest_m > end_m - 13.0);
  }
}

TEST_CASE("10.7 campaign files: TOML 1.0, kind CAMPAIGN, base scenario present, SPDX first line", "[scenario]") {
  for (const char* name : {"blair96_all", "exp_load_ladder", "perf_reference"}) {
    INFO(name);
    const fs::path p = scntest::repo_root() / "campaigns" / fs::path(std::string(name) + ".toml");
    const std::string bytes = scntest::read_text(p);
    CHECK(bytes.rfind("# SPDX-License-Identifier: MIT\n", 0) == 0);
    const sim::serial::TomlParseResult t = sim::serial::parse_toml(bytes);
    REQUIRE(t.ok());
    CHECK(get_string(t.root, "meta.kind", "") == "CAMPAIGN");
    const std::string base = get_string(t.root, "campaign.base", "");
    CHECK(fs::exists((p.parent_path() / fs::path(base)).lexically_normal()));
  }
}

TEST_CASE("Stage S3 is deterministic: the same (C, M, r) gives the same S and messages", "[scenario]") {
  scntest::Case c;
  c.scenario = "scn_load_w2";
  const scntest::Result a = scntest::resolve(c);
  const scntest::Result b = scntest::resolve(c);
  REQUIRE(a.s.has_value());
  REQUIRE(b.s.has_value());
  CHECK(scn::full_file_text(*a.s, scntest::kVersion) == scn::full_file_text(*b.s, scntest::kVersion));
  CHECK(a.lines() == b.lines());
  // Another run index changes the members (RNG(M, r, 1, TargetId, j)).
  scntest::Case c1 = c;
  c1.run = 1;
  const scntest::Result r1 = scntest::resolve(c1);
  REQUIRE(r1.s.has_value());
  CHECK(scn::full_file_text(*r1.s, scntest::kVersion) != scn::full_file_text(*a.s, scntest::kVersion));
  // Group ac10 is group 1: TargetIds 131072 ... (EQ-10-006), class aircraft_w10.
  CHECK(a.s->targets.at(50).id == 131072);
  CHECK(a.s->targets.at(50).track_class == "aircraft_w10");
}
