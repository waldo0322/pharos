// SPDX-License-Identifier: MIT
// The headless COMPARE logic of CH13 13.2.13 on manifests and rows, without run folders: the policy-key set, the
// leaf paths, rules 1 - 3, the W-CFGINACTIVE match, the explanatory marks, the "different build" fields, the verdicts,
// the open checks 2 and 3, the summary difference and the 2 x 2 table (the compare classifier
// tested directly).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "compare_fixtures.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/panels/compare/compare_logic.hpp"
#include "gui/panels/compare/compare_report.hpp"
#include "gui/panels/compare/compare_text.hpp"

using namespace sim::gui::compare;
using ct::json;
using ct::Policy;
using ct::RunSpec;
using sim::serial::Value;

TEST_CASE("Compare retains target names from string-valued counts and qualifies each role independently", "[gui_compare]") {
  CompareFolder a, b;
  a.folder.manifest = ct::manifest_of(RunSpec{});
  auto* resolved = a.folder.manifest.find("config")->find("resolved");
  resolved->set("target_group", json(R"([{"name":"ac","count":"100"}])"));
  const std::array rows{TargetRow{65544, "FAILED", "F0"}};
  a.folder.csv[sim::core::file_id::kTargets] = ct::targets_csv(rows);
  b = a;
  b.folder.manifest.find("plugins")->as_array().front().set("interface", Value::string("UPDATED"));
  const auto r = make_report(a, b, ct::k0());
  REQUIRE(r.runs[0].target_names.contains(65544));
  CHECK(r.runs[0].target_names.at(65544) == "ac-8");
  CHECK(r.role_changes[0] == "Interface changed");
  CHECK(r.role_changes[1] == "Same");
  CHECK(r.role_changes[2] == "Same");
  const auto dumped = compare_dump(r);
  REQUIRE(dumped.find("role_owners"));
  CHECK(dumped.find("role_owners")->find("L1")->find("change")->as_string() == "Interface changed");
}

TEST_CASE("Deadline qualification uses both request policies and all three recorded gates", "[gui_compare]") {
  const auto edf = ct::manifest_of(RunSpec{});
  std::vector<SummaryLine> gates;
  for (const auto* metric : {"DEADLINE_POSTPONED_FRAC", "CANCEL_BEFORE_DEADLINE_FRAC", "DEADLINE_NONIMPLICIT_FRAC"})
    gates.push_back(SummaryLine{.metric = metric, .group = "ALL", .a = "0", .b = "0"});
  CHECK(deadline_check(edf, edf, gates) == DeadlineCheck::Comparable);
  CHECK(deadline_check(edf, ct::manifest_of(RunSpec{.policy = Policy::EDF_OTHER_TABLE}), gates) == DeadlineCheck::Different);
  gates[0].a = "0.2";
  CHECK(deadline_check(edf, edf, gates, 83) == DeadlineCheck::Comparable);
  auto changed_interface = edf;
  changed_interface.find("plugins")->as_array().front().set("interface", Value::string("NEW"));
  CHECK(deadline_check(edf, changed_interface, gates, 83) == DeadlineCheck::Different);
  CHECK(deadline_check(edf, edf, gates) == DeadlineCheck::Different);
  gates[2].b.reset();
  std::string reason;
  CHECK(deadline_check(edf, edf, gates, 7, &reason) == DeadlineCheck::Unknown);
  CHECK(reason.find("B did not record") == 0);
  CHECK(reason.find("requested relative deadline differed from their revisit spacing") != std::string::npos);
  CHECK(reason.ends_with("the deadline-miss ratios may not count the same deadlines."));
  CHECK(deadline_check(edf, changed_interface, {}, 7, &reason) == DeadlineCheck::Different);
  CHECK(reason.find("Observation requests (L1)") != std::string::npos);
  CHECK(deadline_check(edf, edf, {}, 7, &reason) == DeadlineCheck::Unknown);
  CHECK(reason.find("A and B did not record") == 0);
  CHECK(deadline_check(edf, edf, {}) == DeadlineCheck::Unknown);
}

TEST_CASE("Recorded input values distinguish a missing setting, an unavailable value and an unknown variant", "[gui_compare]") {
  CHECK(input_value_text(std::nullopt, Side::B) == "Not set");
  CHECK(input_value_text("null", Side::A) == "Unavailable");
  CHECK(input_value_text("\"\"", Side::A) == "Unavailable");
  CHECK(input_value_text("\"custom variant\"", Side::A) == "custom variant");
}

TEST_CASE("Every comparison metric has a caption, display unit and explanatory tooltip", "[gui_compare]") {
  const sim::gui::Strings str;
  std::size_t count = 0;
  for (const auto& entry : sim::gui::string_rows()) {
    const std::string_view key(entry.key);
    constexpr std::string_view prefix = "compare.metric.";
    if (!key.starts_with(prefix)) continue;
    SummaryLine row;
    for (char ch : key.substr(prefix.size())) row.metric += ch >= 'a' && ch <= 'z' ? char(ch - 'a' + 'A') : ch;
    INFO(row.metric);
    CHECK(metric_meaning(str, row) == entry.en);
    CHECK_FALSE(metric_unit(str, row).empty());
    CHECK(metric_tooltip(str, row).find(". ") != std::string::npos);
    CHECK(metric_tooltip(str, row).find(row.metric) == std::string::npos);
    ++count;
  }
  CHECK(count == 100);
  const SummaryLine survival{.e = 100, .metric = "KM_SURV_0"};
  CHECK(metric_meaning(str, survival) == "Failure-free survival");
  CHECK(metric_tooltip(str, survival).starts_with("Kaplan–Meier"));
  const SummaryLine latency{.metric = "LATENESS_Q2_US"};
  CHECK(metric_unit(str, latency) == "ms");
  CHECK(metric_meaning(str, latency) == "Tracking lateness · quantile 3");
}

namespace {

const KeyDiff* find_key(const std::vector<KeyDiff>& keys, std::string_view path) {
  const auto it = std::find_if(keys.begin(), keys.end(), [&](const KeyDiff& d) { return d.path == path; });
  return it != keys.end() ? &*it : nullptr;
}

struct Pair {
  Value a, b;
  std::vector<KeyDiff> keys;
  std::vector<FieldDiff> build;
  Verdict v;
};

Pair compare(const RunSpec& ra, const RunSpec& rb) {
  Pair p{ct::manifest_of(ra), ct::manifest_of(rb), {}, {}, {}};
  p.keys = key_differences(p.a, p.b, ct::k0());
  p.build = build_differences(p.a, p.b);
  p.v = judge(p.a, p.b, p.keys, p.build);
  return p;
}

}  // namespace

TEST_CASE("compare: the policy keys of CH01 REQ-SYS-012 and the shared static period table keys", "[gui_compare][13.2.13]") {
  for (const char* k : {"policy.plugins", "policy.name", "alg.edf.aircraft.period_us", "alg.edf.band_eval",
                        "alg.qram.k_set", "models.ALG-EDF-v1", "models.ALG-QRAM-v1", "models.MDL-RRM-DECOVH-v1"}) {
    CHECK(is_policy_key(k));
  }
  for (const char* k : {"models.MDL-RRM-OVERLOAD-v1", "models.MDL-RRM-RELOOK-v1", "radar_control.policy_may_change",
                        "radar.pfa", "tracker.assoc.opportunistic", "target_group", "models.MDL-RRM-DECOVH-v2",
                        "algx.y", "policy", "evaluation.lost.bw_source"}) {
    CHECK_FALSE(is_policy_key(k));
  }
  for (const char* k : {"alg.edf.aircraft.band_edges_m", "alg.edf.aircraft.period_us", "alg.edf.fighter.k"}) {
    CHECK(is_static_table_key(k));
  }
  for (const char* k : {"alg.edf.band_eval", "alg.qram.aircraft.k", "alg.edf.aircraft", "alg.edf..k", "alg.edf.a.b.c"}) {
    CHECK_FALSE(is_static_table_key(k));
  }
}

TEST_CASE("compare: leaf paths of CH10 EQ-10-002 J (objects joined by '.', an array is one value)", "[gui_compare][13.2.13]") {
  const Value v = json(R"({"b":{"y":["1","2"],"x":{"z":1.5}},"a":true,"e":{},"t":[{"label":"x"}]})");
  const auto l = leaves(v);
  REQUIRE(l.size() == 5);
  CHECK(l[0] == std::pair<std::string, std::string>{"a", "true"});
  CHECK(l[1] == std::pair<std::string, std::string>{"b.x.z", "1.5"});
  CHECK(l[2] == std::pair<std::string, std::string>{"b.y", R"(["1","2"])"});
  CHECK(l[3] == std::pair<std::string, std::string>{"e", "{}"});
  CHECK(l[4] == std::pair<std::string, std::string>{"t", R"([{"label":"x"}])"});
}

TEST_CASE("compare: K_0 of EQ-12-013 from the embedded schema keeps the seed and run number", "[gui_compare][13.2.13]") {
  const std::vector<std::string>& k = ct::k0();
  CHECK(std::find(k.begin(), k.end(), "run.master_seed") == k.end());
  CHECK(std::find(k.begin(), k.end(), "run.index") == k.end());
  CHECK(result_key_exclusions(std::vector<std::string>{"a.b", "run.index", "run.master_seed", "gui.*"}) ==
        std::vector<std::string>{"a.b", "gui.*"});
  // A difference in a hash-excluded key (logging.level) is not a result-related difference.
  RunSpec a, b;
  b.level = "L1";
  const Pair p = compare(a, b);
  CHECK(p.keys.empty());
  CHECK(p.v.bit_exact);
}

TEST_CASE("compare: rule 1, policy keys on both sides and on one side", "[gui_compare][13.2.13][REQ-GUI-032]") {
  const Pair p = compare(RunSpec{.policy = Policy::EDF}, RunSpec{.policy = Policy::QRAM});
  const KeyDiff* plugins = find_key(p.keys, "policy.plugins");
  REQUIRE(plugins != nullptr);
  CHECK(plugins->cls == KeyClass::POLICY);
  CHECK(*plugins->a == R"(["ALG-EDF-v1"])");
  CHECK(*plugins->b == R"(["ALG-QRAM-v1"])");
  const KeyDiff* period = find_key(p.keys, "alg.edf.aircraft.period_us");
  REQUIRE(period != nullptr);
  CHECK(period->one_side());
  CHECK(period->a.has_value());
  CHECK_FALSE(period->b.has_value());
  CHECK(period->cls == KeyClass::POLICY);
  const KeyDiff* kset = find_key(p.keys, "alg.qram.k_set");
  REQUIRE(kset != nullptr);
  CHECK(kset->cls == KeyClass::POLICY);
  CHECK_FALSE(kset->a.has_value());
  CHECK(find_key(p.keys, "models.ALG-EDF-v1")->cls == KeyClass::POLICY);
  CHECK(find_key(p.keys, "models.MDL-RRM-DECOVH-v1")->cls == KeyClass::POLICY);
  for (const KeyDiff& d : p.keys) CHECK(d.cls == KeyClass::POLICY);
  CHECK(std::is_sorted(p.keys.begin(), p.keys.end(), [](const KeyDiff& x, const KeyDiff& y) { return x.path < y.path; }));
}

TEST_CASE("compare: rule 2, other keys on both sides are non-policy differences", "[gui_compare][13.2.13][REQ-GUI-032]") {
  RunSpec b;
  b.overload = "SHED-LOWEST";
  const Pair p = compare(RunSpec{}, b);
  REQUIRE(p.keys.size() == 1);
  CHECK(p.keys[0].path == "models.MDL-RRM-OVERLOAD-v1");
  CHECK(p.keys[0].cls == KeyClass::NON_POLICY);
  CHECK(p.keys[0].a == std::optional<std::string>(R"("DEFER-MINREV")"));
  CHECK(p.v.non_policy);
  CHECK(p.v.non_policy_keys == std::vector<std::string>{"models.MDL-RRM-OVERLOAD-v1"});
  CHECK_FALSE(p.v.policy_only);
}

TEST_CASE("compare: rule 3, a one-sided other key is counted unless W-CFGINACTIVE dropped it", "[gui_compare][13.2.13][REQ-GUI-032]") {
  RunSpec a;
  a.extra_group = true;
  {
    const Pair p = compare(a, RunSpec{});  // B has no target_group and no W-CFGINACTIVE for it
    REQUIRE(p.keys.size() == 1);
    CHECK(p.keys[0].path == "target_group");
    CHECK(p.keys[0].cls == KeyClass::NON_POLICY);
    CHECK(p.v.non_policy);
  }
  {
    RunSpec b;
    b.inactive_group = true;  // B dropped it: listed "one side only", counted on neither side
    const Pair p = compare(a, b);
    REQUIRE(p.keys.size() == 1);
    CHECK(p.keys[0].cls == KeyClass::NOT_COUNTED);
    CHECK(p.keys[0].one_side());
    CHECK(p.v.n_not_counted == 1);
    CHECK_FALSE(p.v.non_policy);
    CHECK_FALSE(p.v.policy_only);  // no policy difference either
    CHECK_FALSE(p.v.bit_exact);    // the list is not empty
  }
  {  // the inactive entry must be in the run that lacks the key
    RunSpec a2 = a;
    a2.inactive_group = true;
    const Pair p = compare(a2, RunSpec{});
    CHECK(p.keys[0].cls == KeyClass::NON_POLICY);
  }
}

TEST_CASE("compare: the W-CFGINACTIVE path matches the key or a table above it", "[gui_compare][13.2.13]") {
  const Value m = json(R"({"validation":[
      {"severity":"WARNING","code":"W-CFGINACTIVE","rule":"CFG_INACTIVE_KEY","key":"alg.edf.fighter","message":"x"},
      {"severity":"WARNING","code":"W-CFGINACTIVE","rule":"CFG_INACTIVE_KEY","key":"track_mgmt.p0","message":"x"},
      {"severity":"WARNING","code":"W-HIGHLOAD","rule":"CFG_HIGHLOAD","key":"radar.pfa","message":"x"},
      {"severity":"WARNING","code":"W-CFGINACTIVE","rule":"CFG_INACTIVE_KEY","key":null,"message":"x"}]})");
  CHECK(inactive_in(m, "alg.edf.fighter.period_us"));
  CHECK(inactive_in(m, "alg.edf.fighter"));
  CHECK(inactive_in(m, "track_mgmt.p0"));
  CHECK_FALSE(inactive_in(m, "alg.edf.fighters.k"));
  CHECK_FALSE(inactive_in(m, "track_mgmt.p"));
  CHECK_FALSE(inactive_in(m, "radar.pfa"));
  CHECK_FALSE(inactive_in(json("{}"), "radar.pfa"));
}

TEST_CASE("compare: the decision-overhead mark needs decision kinds on both sides", "[gui_compare][13.2.13][REQ-GUI-032]") {
  {  // ALG-EDF-v1 (ZERO) and ALG-VKB-v1 (RESERVE-ONLY): EDF declares no decision kind
    const Pair p = compare(RunSpec{.policy = Policy::EDF}, RunSpec{.policy = Policy::VKB});
    REQUIRE(find_key(p.keys, "models.MDL-RRM-DECOVH-v1") != nullptr);
    CHECK_FALSE(p.v.decovh_differs);
    CHECK(p.v.policy_only);
  }
  {  // ALG-VKB-v1 (RESERVE-ONLY) and ALG-WB-v1 (HOLD-DECLARED)
    const Pair p = compare(RunSpec{.policy = Policy::VKB}, RunSpec{.policy = Policy::WB});
    CHECK(p.v.decovh_differs);
    CHECK(p.v.policy_only);
  }
  {  // both declare, same variant: no mark
    const Pair p = compare(RunSpec{.policy = Policy::VKB}, RunSpec{.policy = Policy::WB, .decovh = "RESERVE-ONLY"});
    CHECK(find_key(p.keys, "models.MDL-RRM-DECOVH-v1") == nullptr);
    CHECK_FALSE(p.v.decovh_differs);
  }
  CHECK_FALSE(declares_decision_kinds(ct::manifest_of(RunSpec{})));
  CHECK(declares_decision_kinds(ct::manifest_of(RunSpec{.policy = Policy::QRAM})));
}

TEST_CASE("compare: the static period table mark needs the key on both sides", "[gui_compare][13.2.13][REQ-GUI-032]") {
  {
    const Pair p = compare(RunSpec{.policy = Policy::EDF}, RunSpec{.policy = Policy::EDF_OTHER_TABLE});
    REQUIRE(p.keys.size() == 1);
    CHECK(p.keys[0].path == "alg.edf.aircraft.period_us");
    CHECK(p.v.static_table_differs);
    CHECK(p.v.policy_only);
  }
  {  // one side only (EDF against QRAM): not the mark
    const Pair p = compare(RunSpec{.policy = Policy::EDF}, RunSpec{.policy = Policy::QRAM});
    CHECK_FALSE(p.v.static_table_differs);
  }
}

TEST_CASE("compare: different build fields and the policy-only mark", "[gui_compare][13.2.13][REQ-GUI-050]") {
  const Pair p = compare(RunSpec{.policy = Policy::EDF}, RunSpec{.policy = Policy::QRAM, .build_config = "Debug"});
  std::vector<std::string> fields;
  for (const FieldDiff& f : p.build) fields.push_back(f.field);
  CHECK(fields == std::vector<std::string>{"build.config", "build.exe_sha256"});
  CHECK(p.build[0].a == std::optional<std::string>(R"("Release")"));
  CHECK(p.build[0].b == std::optional<std::string>(R"("Debug")"));
  CHECK(p.v.different_build);
  CHECK_FALSE(p.v.policy_only);
  CHECK_FALSE(p.v.non_policy);

  Value a = ct::manifest_of(RunSpec{});
  Value b = ct::manifest_of(RunSpec{});
  a.find("tool")->find("code")->set("commit", Value::string("1111111111111111111111111111111111111111"));
  b.find("tool")->set("spec_version", Value::string("0.3.0"));
  b.find("registry")->set("hash", Value::string(std::string(64, 'f')));
  b.find("build")->erase("generator");
  fields.clear();
  for (const FieldDiff& f : build_differences(a, b)) fields.push_back(f.field);
  CHECK(fields == std::vector<std::string>{"tool.code.commit", "tool.spec_version", "build.generator", "registry.hash"});
  CHECK(build_differences(a, a).empty());
}

TEST_CASE("compare: CRN and bit-exact verdicts", "[gui_compare][13.2.13][REQ-GUI-020][REQ-GUI-031]") {
  {
    const Pair p = compare(RunSpec{}, RunSpec{});
    CHECK(p.keys.empty());
    CHECK(p.v.crn);
    CHECK(p.v.bit_exact);
    CHECK_FALSE(p.v.policy_only);
    CHECK_FALSE(p.v.non_policy);
    CHECK_FALSE(p.v.different_build);
  }
  {  // same configuration, other result hash: not a reproduction
    const Pair p = compare(RunSpec{}, RunSpec{.result_hash = std::string(64, '0')});
    CHECK_FALSE(p.v.bit_exact);
  }
  {  // a different build may still reproduce bit for bit (13.2.13)
    const Pair p = compare(RunSpec{}, RunSpec{.build_config = "Debug"});
    CHECK(p.v.bit_exact);
    CHECK(p.v.different_build);
  }
  {
    const Pair p = compare(RunSpec{}, RunSpec{.truth_digest = std::string(64, '9')});
    CHECK_FALSE(p.v.crn);
    CHECK(p.v.truth_b == std::optional<std::string>(std::string(64, '9')));
  }
  Value no_results = ct::manifest_of(RunSpec{});
  no_results.set("results", Value::null());
  CHECK_FALSE(truth_digest(no_results).has_value());
  CHECK_FALSE(result_hash(no_results).has_value());
  const auto missing = judge(no_results, ct::manifest_of(RunSpec{}), {}, {});
  CHECK_FALSE(missing.crn);
  CHECK(pairs_blocked_text(sim::gui::Strings{}, missing).starts_with("World fingerprint unavailable"));
}

TEST_CASE("compare: open checks 2 and 3 list every failing reason", "[gui_compare][13.2.13][REQ-GUI-020]") {
  const Value a = ct::manifest_of(RunSpec{});
  Value b = a;
  CHECK(pair_refusals("OK", a, "OK", b).empty());
  b.find("run")->set("master_seed", Value::string("20261024"));
  b.find("run")->set("run_index", Value::integer(8));
  const std::vector<Refusal> r = pair_refusals("ABORT_USER", a, "OK", b);
  REQUIRE(r.size() == 3);
  CHECK(r[0].kind == RefusalKind::STATUS);
  CHECK(r[0].side == Side::A);
  CHECK(r[0].a == "ABORT_USER");
  CHECK(r[1].kind == RefusalKind::SEED);
  CHECK(r[1].a == "20261023");
  CHECK(r[1].b == "20261024");
  CHECK(r[2].kind == RefusalKind::RUN_INDEX);
  CHECK(r[2].a == "7");
  CHECK(r[2].b == "8");
  CHECK(pair_refusals("OK", a, "ABORT_NUMERIC", a).at(0).side == Side::B);
}

TEST_CASE("compare: summary difference by metric and group, B - A in binary64", "[gui_compare][13.2.13]") {
  const std::vector<SummaryRow> a{{1, "FAIL_FRAC", "ALL", "RATIO", "0.25", 4},
                                  {10, "RMSE_POS_M", "ALL", "RMS", "0.75", 2},
                                  {std::nullopt, "N_TARGETS", "ALL", "COUNT", "4", 4},
                                  {28, "LATENESS_Q0_US", "ALL", "QUANT", "", 0},
                                  {10, "RMSE_POS_M", "aircraft", "RMS", "0.5", 1}};
  const std::vector<SummaryRow> b{{10, "RMSE_POS_M", "ALL", "RMS", "0.875", 2},
                                  {1, "FAIL_FRAC", "ALL", "RATIO", "0.5", 4},
                                  {std::nullopt, "N_TARGETS", "ALL", "COUNT", "4", 4},
                                  {28, "LATENESS_Q0_US", "ALL", "QUANT", "-998000", 2},
                                  {10, "RMSE_POS_M", "fighter", "RMS", "1.5", 1}};
  const std::vector<SummaryLine> l = summary_lines(a, b);
  REQUIRE(l.size() == 6);
  CHECK(l[0].metric == "FAIL_FRAC");
  CHECK(l[0].delta == "0.25");
  CHECK(l[1].delta == "0.125");
  CHECK(l[2].delta == "0");                       // a count row: B - A as well
  CHECK(l[3].a == std::optional<std::string>("")); // an empty cell stays empty, no difference
  CHECK(l[3].delta.empty());
  CHECK(l[4].group == "aircraft");
  CHECK_FALSE(l[4].b.has_value());
  CHECK(l[4].delta.empty());
  CHECK(l[5].group == "fighter");                 // only in B: after A's rows
  CHECK_FALSE(l[5].a.has_value());
  CHECK(l[5].b == std::optional<std::string>("1.5"));
  // 0.3 - 0.1 in binary64 is 0.19999999999999998: the difference is the binary64 one, shortest round trip.
  const std::vector<SummaryRow> x{{40, "M", "ALL", "MEAN", "0.1", 1}};
  const std::vector<SummaryRow> y{{40, "M", "ALL", "MEAN", "0.3", 1}};
  CHECK(summary_lines(x, y).at(0).delta == "0.19999999999999998");
}

TEST_CASE("compare: per-target 2 x 2 counts (FAILED = failure, CENSORED = success, EXCLUDED not counted)", "[gui_compare][13.2.13]") {
  const std::vector<TargetRow> a{{1, "CENSORED", "NONE"}, {2, "FAILED", "F1"},   {3, "CENSORED", "NONE"},
                                 {4, "FAILED", "F2A"},    {5, "EXCLUDED", "NONE"}, {6, "CENSORED", "NONE"},
                                 {8, "FAILED", "F3"}};
  const std::vector<TargetRow> b{{1, "CENSORED", "NONE"}, {2, "CENSORED", "NONE"}, {3, "FAILED", "F0"},
                                 {4, "FAILED", "F1"},     {5, "CENSORED", "NONE"}, {6, "EXCLUDED", "NONE"},
                                 {7, "FAILED", "F1"},     {8, "FAILED", "F3"}};
  const TargetPairs p = target_pairs(a, b);
  REQUIRE(p.lines.size() == 8);
  CHECK(p.counts.both_success == 1);   // 1
  CHECK(p.counts.a_only_fail == 1);    // 2
  CHECK(p.counts.b_only_fail == 1);    // 3
  CHECK(p.counts.both_fail == 2);      // 4, 8
  CHECK(p.counts.not_counted == 3);    // 5, 6 excluded; 7 only in B
  CHECK(p.lines[6].target_id == 7);
  CHECK_FALSE(p.lines[6].a.has_value());
  CHECK_FALSE(p.lines[6].counted);
  CHECK(p.lines[1].a->cause == "F1");
  CHECK(p.lines[1].b->state == "CENSORED");
}

TEST_CASE("compare: the structured dump of a report", "[gui_compare][13.3b.9]") {
  CompareReport r;
  r.keys.push_back(KeyDiff{"radar.pfa", std::string("1e-06"), std::nullopt, KeyClass::NON_POLICY});
  r.verdict.crn = true;
  r.verdict.non_policy = true;
  r.verdict.non_policy_keys = {"radar.pfa"};
  r.targets.counts.both_fail = 2;
  const Value d = compare_dump(r);
  CHECK(d.find("crn")->as_bool());
  CHECK(d.find("non_policy")->as_bool());
  CHECK(d.find("keys")->as_array().at(0).find("class")->as_string() == "NON_POLICY");
  CHECK(d.find("keys")->as_array().at(0).find("b")->is_null());
  CHECK(d.find("pairs")->find("both_fail")->as_int() == 2);
  CHECK_FALSE(d.find("time_axis")->as_bool());
}

TEST_CASE("Recorded policy headings use role ownership and retain the original manifest", "[gui_compare]") {
  auto manifest = json(R"({"run":{"policy_name":"EDF"},"config":{"resolved":{}},"plugins":[]})");
  auto owner = [](const std::string& name, std::string_view layer) {
    Value v = json(R"({"variant":"STANDARD","layers":[]})");
    v.set("alg_id", Value::string("ALG-" + name + "-v1"));
    v.set("short_name", Value::string(name));
    v.set("layers", Value::array({Value::string(std::string(layer))}));
    return v;
  };
  for (const std::string requests : {"EDF", "VKB", "WB"}) {
    for (const std::string dispatch : {"EDF", "DM", "WEDD", "WMDD", "TB", "HPEDF"}) {
      sim::serial::Array plugins{owner(requests, "L1")};
      if (dispatch != "EDF") plugins.push_back(owner(dispatch, "L2"));
      manifest.set("plugins", Value::array(std::move(plugins)));
      CHECK(sim::gui::display::policy_identity(manifest) == (requests == "EDF" ? "Static" : requests) + "+" + dispatch);
    }
  }
  auto joint = owner("MWMR", "L1");
  joint.set("layers", json(R"(["L1","L2"])"));
  manifest.set("plugins", Value::array({joint, owner("OTHER", "L3")}));
  CHECK(sim::gui::display::policy_identity(manifest) == "MWMR+OTHER");
  CHECK(manifest.find("run")->find("policy_name")->as_string() == "EDF");
}
