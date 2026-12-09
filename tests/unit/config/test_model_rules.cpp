// SPDX-License-Identifier: MIT
// tests/unit/config/test_model_rules.cpp: the S2 rules of CH10 10.5.2 that need other chapters' formulas
// (model_rules.hpp): CFG_SEARCH_GRID, CFG_BIN_COUNT (CH06 TV-RAD-004 counts), the fixed waveform arrays (CH10
// 10.1.7), combination rules 19 and 20, and the planned-work rules CFG_QRAMK and combination rule 12.
#include <catch2/catch_test_macros.hpp>

#include "core/config/model_rules.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;
using sim::serial::Value;
using sim::plugin::detail::Registration;

void append(std::string& s, std::string_view text) { s.append(text); }

// SCN-ARC-SINGLE with a [models] line added after the search line, and text appended.
Case arc(std::string models, std::string extra = {}) {
  Case c;
  c.edit = [models, extra](std::string& s) {
    if (!models.empty()) replace(s, "MDL-RRM-SEARCH-v1 = \"NONE\"\n", models + "\n");
    append(s, extra);
  };
  return c;
}

void mark_implemented(Value& files, std::string_view id, std::string_view variant) {
  Value* e = find_entry(files, id);
  REQUIRE(e);
  for (Value& v : e->find("variant")->as_array()) {
    if (v.find("name")->as_string() == variant) v.set("implemented", Value::boolean(true));
  }
}

// The embedded registry with every variant of ALG-WMDD-v1, ALG-MWMR-v1 and ALG-QRAM-v1 marked implemented, for rules
// that judge them, and the planned items (ALG-QRAM-v1, MDL-RRM-TIMELINE-v1:PLANNED; not offered in this version)
// made selectable, so that their kept rules can be run.
const reg::Registry& staged_registry() {
  static const reg::Registry r = fixture_registry([](Value& files) {
    mark_implemented(files, "MDL-RRM-TIMELINE-v1", "PLANNED");
    for (std::string_view id : {"ALG-WMDD-v1", "ALG-QRAM-v1", "ALG-MWMR-v1"}) {
      Value* e = find_entry(files, id);
      REQUIRE(e);
      for (Value& v : e->find("variant")->as_array()) v.set("implemented", Value::boolean(true));
    }
    Value* qram = find_entry(files, "ALG-QRAM-v1");
    qram->set("status", Value::string("ACTIVE"));
    qram->set("used_if", Value::string("plugin ALG-QRAM-v1"));
  });
  return r;
}

std::size_t errors(const Run& r) {
  std::size_t n = 0;
  for (const cfg::Message& m : r.result.log.messages()) n += m.error() ? 1 : 0;
  return n;
}

}  // namespace

TEST_CASE("CFG_SEARCH_GRID: SCHEDULED and RESERVED grid conditions (CH08 8.16.3)", "[config][rules]") {
  const std::string sched = "MDL-RRM-SEARCH-v1 = \"SCHEDULED\"";
  auto frame = [&](std::string f, std::string n) {
    return resolve(arc(sched, "\n[search]\nframe_us = " + f + "\ndwells_per_frame = " + n + "\n"));
  };
  {
    const Run r = frame("999_600", "300");  // SCN-LOAD rho_s = 0.30012
    INFO(r.lines());
    CHECK(r.result.log.messages().empty());
  }
  {
    const Run r = frame("999_601", "300");
    INFO(r.lines());
    REQUIRE(r.count("CFG_SEARCH_GRID") == 1);
    CHECK(r.first("CFG_SEARCH_GRID")->path == "search.frame_us");
    CHECK(r.first("CFG_SEARCH_GRID")->text.find("not an integer") != std::string::npos);
  }
  {
    const Run r = frame("999_000", "999");  // T_s = 1000 us = C_s
    INFO(r.lines());
    REQUIRE(r.count("CFG_SEARCH_GRID") == 1);
    CHECK(r.first("CFG_SEARCH_GRID")->text.find("not longer than C_s") != std::string::npos);
  }
  const std::string reserved = "MDL-RRM-SEARCH-v1 = \"RESERVED\"";
  auto blocks = [&](std::string b, std::string p) {
    return resolve(arc(reserved, "\n[search]\nblock_us = " + b + "\nblock_period_us = " + p + "\n"));
  };
  CHECK(blocks("10_000", "100_000").result.log.messages().empty());
  CHECK(blocks("1_500", "100_000").count("CFG_SEARCH_GRID") == 1);
  CHECK(blocks("10_000", "100_500").count("CFG_SEARCH_GRID") == 1);
  {
    const Run r = blocks("100_000", "100_000");
    INFO(r.lines());
    REQUIRE(r.count("CFG_SEARCH_GRID") == 1);
    CHECK(r.first("CFG_SEARCH_GRID")->text.find("not shorter than P_s") != std::string::npos);
  }
}

TEST_CASE("CFG_BIN_COUNT: gate bin counts of CH06 EQ-06-038", "[config][rules]") {
  // CH06 TV-RAD-004: 69, 19, 445, 113 (GATE-RELATIVE); ABS-GRID at most 69 and 18.
  CHECK(cfg::gate_bin_count("GATE-RELATIVE", 775.0, 22.5, std::nullopt) == 69);
  CHECK(cfg::gate_bin_count("GATE-RELATIVE", 775.0, 90.0, std::nullopt) == 19);
  CHECK(cfg::gate_bin_count("SNR-GAUSS", 5000.0, 22.5, std::nullopt) == 445);
  CHECK(cfg::gate_bin_count("GATE-RELATIVE", 5000.0, 90.0, std::nullopt) == 113);
  CHECK(cfg::gate_bin_count("ABS-GRID", 775.0, 22.5, std::nullopt) == 69);
  CHECK(cfg::gate_bin_count("ABS-GRID", 775.0, 90.0, std::nullopt) == 18);
  // A track dwell gate of 2^16 bins or more is refused before the run (CH03 3.6.1): 3000 km at the 90 m bins of
  // waveform 8 gives 2 x 33333 + 1 bins.
  const Run big = resolve(arc("", "\n[radar.range]\ntrack_gate_half_m = 3_000_000.0\n"));
  INFO(big.lines());
  REQUIRE(big.count("CFG_BIN_COUNT") == 1);
  CHECK(big.first("CFG_BIN_COUNT")->stage == cfg::Stage::kS2);
  CHECK(big.first("CFG_BIN_COUNT")->path == "radar.range.track_gate_half_m");
  CHECK(big.first("CFG_BIN_COUNT")->text.find("66667 range bins") != std::string::npos);
  CHECK(resolve(arc("", "\n[radar.range]\ntrack_gate_half_m = 2_949_000.0\n")).count("CFG_BIN_COUNT") == 0);
}

TEST_CASE("the waveform table arrays are fixed: another element is CFG_RANGE at S2 (CH10 10.1.7, CH06 6.2)",
          "[config][rules]") {
  const Run r = resolve(arc("", "\n[radar.waveform]\ndr_m = [22.5, 22.5, 22.5, 22.5, 22.5, 22.5, 90.0, 0.01]\n"));
  INFO(r.lines());
  REQUIRE(r.count("CFG_RANGE") == 1);
  const cfg::Message* m = r.first("CFG_RANGE");
  CHECK(m->stage == cfg::Stage::kS2);
  CHECK(m->path == "radar.waveform.dr_m");
  CHECK(m->text == "element 7 differs from the fixed value 90.0 (CH06 6.2)");
  CHECK(m->source.where == "scenarios/scn_arc_single.toml");
  // The fixed values themselves pass, and the length is S1's (len "8-8").
  CHECK(resolve(arc("", "\n[radar.waveform]\nn_sub = [9, 15, 27, 39, 78, 156, 78, 156]\n")).count("CFG_RANGE") == 0);
  const Run n = resolve(arc("", "\n[radar.waveform]\nn_sub = [9, 15, 27, 39, 78, 156, 78, 157]\n"));
  REQUIRE(n.count("CFG_RANGE") == 1);
  CHECK(n.first("CFG_RANGE")->text == "element 7 differs from the fixed value 156 (CH06 6.2)");
  const Run len = resolve(arc("", "\n[radar.waveform]\ntau_e_s = [1.35e-6]\n"));
  REQUIRE(len.count("CFG_RANGE") == 1);
  CHECK(len.first("CFG_RANGE")->stage == cfg::Stage::kS1);
}

TEST_CASE("CFG_QRAMK warns on multiple k values when the fixture enables deferred Q-RAM (CH09 9.5.3)", "[config][rules]") {
  auto run = [](std::string k_set) {
    Case c = arc("", "\n[alg.qram]\nk_set = " + k_set + "\n\n[alg.qram.aircraft]\ngamma = 1.0\nkt_s = 1.0\nkr_m = 0.0\n");
    c.registry = &staged_registry();
    c.set_list = {R"(policy.plugins=["ALG-QRAM-v1"])"};
    return resolve(c);
  };
  const Run two = run("[1, 2]");
  INFO(two.lines());
  REQUIRE(two.count("CFG_QRAMK") == 1);
  CHECK(two.first("CFG_QRAMK")->severity == "W-QRAMK");
  CHECK(errors(two) == 0);
  CHECK(run("[2]").count("CFG_QRAMK") == 0);
  // In this version ALG-QRAM-v1 is DEFERRED: it is never used, so its keys never reach the rule.
  Case deferred = arc("", "\n[alg.qram]\nk_set = [1, 2]\n");
  deferred.set_list = {R"(policy.plugins=["ALG-EDF-v1", "ALG-QRAM-v1"])"};
  CHECK(resolve(deferred).count("CFG_QRAMK") == 0);
}

TEST_CASE("combination rule 12 requires an L2 plug-in when the fixture enables PLANNED (CH08 8.16.3)", "[config][rules]") {
  const std::string planned = "MDL-RRM-SEARCH-v1 = \"NONE\"\nMDL-RRM-TIMELINE-v1 = \"PLANNED\"";
  Case none = arc(planned);
  none.registry = &staged_registry();
  {
    const Run r = resolve(none);
    INFO(r.lines());
    REQUIRE(r.count("CFG_COMBINATION") == 1);
    CHECK(r.first("CFG_COMBINATION")->text == "PLANNED needs an L2 plugin in policy.plugins to submit the plan");
    CHECK(r.first("CFG_COMBINATION")->path == "models.MDL-RRM-TIMELINE-v1");
  }
  Case l2 = arc(planned);
  l2.registry = &staged_registry();
  l2.set_list = {R"(policy.plugins=["ALG-EDF-v1", "ALG-WMDD-v1"])"};
  CHECK(resolve(l2).count("CFG_COMBINATION") == 0);
  Case hold = arc(planned + "\nMDL-RRM-DECOVH-v1 = \"HOLD-DECLARED\"");
  hold.registry = &staged_registry();
  hold.set_list = {R"(policy.plugins=["ALG-EDF-v1", "ALG-WMDD-v1"])"};
  {
    const Run r = resolve(hold);
    INFO(r.lines());
    REQUIRE(r.count("CFG_COMBINATION") == 1);
    CHECK(r.first("CFG_COMBINATION")->text == "PLANNED cannot be combined with MDL-RRM-DECOVH-v1:HOLD-DECLARED");
  }
  // In this version PLANNED has no implementation: the declaration is CFG_MODEL_ID and the rule does not run.
  const Run unbuilt = resolve(arc(planned));
  CHECK(unbuilt.count("CFG_COMBINATION") == 0);
  REQUIRE(unbuilt.has("CFG_MODEL_ID"));
  CHECK(unbuilt.first("CFG_MODEL_ID")->path == "models.MDL-RRM-TIMELINE-v1");
}

TEST_CASE("combination rule 19: the IMM mode set of MWMR", "[config][rules]") {
  auto mwmr = [](std::string imm, std::string mode) {
    Case c = arc("MDL-RRM-SEARCH-v1 = \"NONE\"\nMDL-TRK-IMM-v1 = \"" + imm + "\"",
                 "\n[alg.mwmr]\nmaneuver_mode = \"" + mode + "\"\n");
    c.registry = &staged_registry();
    c.set_list = {R"(policy.plugins=["ALG-MWMR-v1"])"};
    return resolve(c);
  };
  {
    const Run r = mwmr("CV", "CT");
    INFO(r.lines());
    REQUIRE(r.count("CFG_COMBINATION") == 1);
    CHECK(r.first("CFG_COMBINATION")->path == "alg.mwmr.maneuver_mode");
    CHECK(r.first("CFG_COMBINATION")->text == "maneuver_mode CT needs a CT mode in MDL-TRK-IMM-v1:CV (CH09 9.9)");
  }
  CHECK(mwmr("CV-CA", "CT").count("CFG_COMBINATION") == 1);
  CHECK(mwmr("CV-CT-CA", "CT").count("CFG_COMBINATION") == 0);
  CHECK(mwmr("CV", "NON-CV").count("CFG_COMBINATION") == 0);
}

TEST_CASE("combination rule 20: test. keys only with meta.purpose = TEST (CH11 11.3)", "[config][rules]") {
  const Run plain = resolve(arc("", "\n[test.eval]\nprepoint_off = true\n"));
  INFO(plain.lines());
  REQUIRE(plain.count("CFG_COMBINATION") == 1);
  CHECK(plain.first("CFG_COMBINATION")->path == "test.eval.prepoint_off");
  CHECK(plain.first("CFG_COMBINATION")->value == "true");
  CHECK(plain.count("CFG_UNKNOWN_KEY") == 0);
  Case set;
  set.set_list = {"test.eval.prepoint_off=true"};
  const Run by_set = resolve(set);
  REQUIRE(by_set.count("CFG_COMBINATION") == 1);
  CHECK(by_set.first("CFG_COMBINATION")->source.text() == "--set#1");
  Case test = arc("", "\n[test.eval]\nprepoint_off = true\n");
  const auto inner = test.edit;
  test.edit = [inner](std::string& s) {
    inner(s);
    replace(s, "purpose = \"EXPERIMENT\"", "purpose = \"TEST\"");
  };
  const Run t = resolve(test);
  INFO(t.lines());
  CHECK(t.result.log.messages().empty());
  REQUIRE(t.result.config);
  REQUIRE(t.result.config->find("test.eval.prepoint_off"));
  CHECK(t.result.config->find("test.eval.prepoint_off")->as_bool());
}
