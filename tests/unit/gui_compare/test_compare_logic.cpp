// SPDX-License-Identifier: MIT
// The headless COMPARE logic of CH13 13.2.13 on manifests and rows, without run folders: the policy-key set, the
// leaf paths, rules 1 - 3, the W-CFGINACTIVE match, the explanatory marks, the "different build" fields, the verdicts,
// the open checks 2 and 3, the summary difference and the 2 x 2 table (the compare classifier
// tested directly).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "compare_fixtures.hpp"
#include "core/config/schema.hpp"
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

TEST_CASE("Comparison checks and directions follow recorded search service and tracking requests", "[gui_compare]") {
  const auto folder = [](const char* model, std::string search, std::string reserved) {
    CompareFolder f;
    f.folder.manifest = ct::manifest_of(RunSpec{});
    auto& c = *f.folder.manifest.find("config")->find("resolved");
    c.find("models")->set("MDL-RRM-SEARCH-v1", Value::string(model));
    c.set("search", json(R"({"frame_us":"10000","dwells_per_frame":"2","block_us":500,"block_period_us":1000})"));
    c.set("radar", json(R"({"dwell_time_us":"900","beam_switch_us":"100"})"));
    std::string csv = "run,status,result_hash16,e,metric,group,form,a,b,y,value,n\n";
    for (const auto& row : std::vector<std::string>{
             "6,FAIL_F3_FRAC,ALL,RATIO,0,100,,0,100",
             "38,OCC_SEARCH_FRAC,ALL,MEAN,,," + search + "," + search + ",1",
             "39,OCC_RESERVED_FRAC,ALL,MEAN,,," + reserved + "," + reserved + ",1",
             "84,DEADLINE_POSTPONED_FRAC,ALL,RATIO,0,10,,0,10",
             "85,CANCEL_BEFORE_DEADLINE_FRAC,ALL,RATIO,0,10,,0,10",
             "86,DEADLINE_NONIMPLICIT_FRAC,ALL,RATIO,0,10,,0,10",
             ",N_JOBS_DISCARDED,KIND_TRACK,COUNT,,,,0,0",
             ",N_JOBS_DISCARDED,KIND_SEARCH,COUNT,,,,2,2"})
      csv += "0,OK,0123456789abcdef," + row + "\n";
    f.folder.csv[sim::core::file_id::kSummary] = csv;
    return f;
  };
  const auto a = folder("SCHEDULED", "0.198", "0");
  auto b = a;
  const auto report = [&] { return make_report(a, b, ct::k0()); };
  const auto edit = [&](std::string_view from, std::string_view to) {
    auto& csv = *b.folder.csv[sim::core::file_id::kSummary];
    csv.replace(csv.find(from), from.size(), to);
  };
  const auto ok = report();
  REQUIRE(ok.summary_error.empty());
  for (int e : {1, 7, 27, 28, 29, 30, 31, 42, 43, 69, 70, 83, 87}) CHECK(ok.check_for(e).status == "Comparable");
  const SummaryLine loss{.e = 1, .metric = "FAIL_FRAC"};
  CHECK(metric_direction(loss, ok.search) == "Lower is better");
  SECTION("a search shortfall blocks every direction, including loss") {
    b = folder("SCHEDULED", "0.197999", "0");
    const auto r = report();
    CHECK(r.search.reason.find("Run B gave search 0.197999 of the declared 0.2") != std::string::npos);
    CHECK(metric_direction(loss, r.search) == "Not comparable");
    for (int e : {1, 7, 27, 42, 43, 83, 87}) CHECK(r.check_for(e).conclusion() == r.search.conclusion());
    CHECK(compare_dump(r).find("search_share_reason")->as_string() == r.search.reason);
    b = folder("RESERVED", "0", "0.495");
    CHECK(report().deadlines.status == "Comparable");
    b = folder("RESERVED", "0", "0.494999");
    CHECK(report().search.status == "Not comparable");
    b = folder("NONE", "0", "0");
    CHECK(report().search.status == "Comparable");
  }
  SECTION("the L1 owner matters only for tracking deadlines") {
    b.folder.manifest = ct::manifest_of(RunSpec{.policy = Policy::EDF_OTHER_TABLE});
    CHECK(report().deadlines.reason.find("L1") != std::string::npos);
    b = a;
    b.folder.manifest.find("plugins")->as_array().front().set("interface", Value::string("NEW"));
    CHECK(report().deadlines.reason.find("L1") != std::string::npos);
    CHECK(report().utilization.status == "Comparable");
  }
  SECTION("policy folder checksums follow the owner of each role") {
    auto left = a;
    const std::array rows{TargetRow{1, "CENSORED", "NONE"}};
    left.folder.csv[sim::core::file_id::kTargets] = ct::targets_csv(rows);
    auto& m = left.folder.manifest;
    m.set("plugins", json(R"([{"alg_id":"ALG-EXT-ASK-v1","variant":"BASE","layers":["L1"]},
                              {"alg_id":"ALG-EXT-RANK-v1","variant":"BASE","layers":["L2"]}])"));
    m.find("config")->find("resolved")->find("policy")->set("plugins", json(R"(["ALG-EXT-ASK-v1","ALG-EXT-RANK-v1"])"));
    const auto in_tree = left;
    auto records = json(R"([
        {"name":"dispatch","alg_ids":["ALG-EXT-RANK-v1"],"commit":null,"dirty":null},
        {"name":"requests","alg_ids":["ALG-EXT-OTHER-v1","ALG-EXT-ASK-v1"],"commit":null,"dirty":null}])");
    records.as_array()[0].set("sha256", Value::string(std::string(64, 'a')));
    records.as_array()[1].set("sha256", Value::string(std::string(64, 'b')));
    m.find("tool")->set("policy_folders", std::move(records));
    b = left;
    auto& folders = b.folder.manifest.find("tool")->find("policy_folders")->as_array();
    const auto compare = [&] { return make_report(left, b, ct::k0()); };
    const auto check_unknown = [](const CompareReport& r) {
      const std::string reason = "The L1 policy comes from a policy folder that changed between the runs, "
                                 "so its rule can differ. Use one build for both runs.";
      CHECK(r.role_changes[0] == "Policy folder changed");
      for (int e : {7, 27, 28, 29, 30, 31, 69, 70, 83}) {
        CHECK(r.check_for(e).status == "Unknown");
        CHECK(r.check_for(e).reason == reason);
      }
      CHECK(metric_direction(SummaryLine{.metric = "DEADLINE_MISS_FRAC"}, r.deadlines) == "Unknown");
      for (int e : {1, 42, 43, 87}) CHECK(r.check_for(e).status == "Comparable");
      CHECK(r.targets.counts.both_success == 1);
      const auto dump = compare_dump(r);
      REQUIRE(dump.find("pairs")->is_object());
      CHECK(dump.find("pairs")->find("both_success")->as_int() == 1);
      CHECK(dump.find("role_owners")->find("L1")->find("change")->as_string() == "Policy folder changed");
      for (const auto* key : {"deadline_success", "deadlines", "requested_deadlines"}) {
        CHECK(dump.find(key)->as_string() == "Unknown");
        CHECK(dump.find(std::string(key) + "_reason")->as_string() == reason);
      }
    };
    SECTION("the checksum matches even if the folder name differs") {
      folders[1].set("name", Value::string("renamed"));
      const auto r = compare();
      CHECK(r.role_changes[0] == "Same");
      for (int e : {7, 27, 83}) CHECK(r.check_for(e).status == "Comparable");
    }
    SECTION("only the L1 folder changed") {
      folders[1].find("sha256")->as_string().back() = 'c';
      const auto r = compare();
      check_unknown(r);
      CHECK(r.role_changes[1] == "Same");
    }
    SECTION("only one build takes the L1 policy from a folder") {
      check_unknown(make_report(in_tree, b, ct::k0()));
      check_unknown(make_report(b, in_tree, ct::k0()));
    }
    SECTION("only the L2 folder changed") {
      folders[0].find("sha256")->as_string().back() = 'c';
      const auto r = compare();
      CHECK(r.role_changes[0] == "Same");
      CHECK(r.role_changes[1] == "Policy folder changed");
      for (int e : {7, 27, 83}) CHECK(r.check_for(e).status == "Comparable");
    }
    SECTION("two policies from different folders are two owners") {
      b.folder.manifest.find("plugins")->as_array().front().set("alg_id", Value::string("ALG-EXT-OTHER-v1"));
      b.folder.manifest.find("config")->find("resolved")->find("policy")->set(
          "plugins", json(R"(["ALG-EXT-OTHER-v1","ALG-EXT-RANK-v1"])"));
      folders[1].set("alg_ids", json(R"(["ALG-EXT-ASK-v1"])"));
      folders.push_back(json(R"({"name":"other","alg_ids":["ALG-EXT-OTHER-v1"],"commit":null,"dirty":null})"));
      folders.back().set("sha256", Value::string(std::string(64, 'c')));
      CHECK(compare().role_changes[0] == "Owner changed");
    }
    SECTION("the folder of an owner of two roles counts for both") {
      for (auto* run : {&left, &b})
        run->folder.manifest.find("plugins")->as_array().front().set("layers", json(R"(["L1","L3"])"));
      folders[1].find("sha256")->as_string().back() = 'c';
      const auto r = compare();
      check_unknown(r);
      CHECK(r.role_changes[1] == "Same");
      CHECK(r.role_changes[2] == "Policy folder changed");
    }
    SECTION("an admission policy that only one run has is another owner") {
      b.folder.manifest.find("plugins")->push_back(
          json(R"({"alg_id":"ALG-EXT-ADMIT-v1","variant":"BASE","layers":["L3"]})"));
      b.folder.manifest.find("config")->find("resolved")->find("policy")->set(
          "plugins", json(R"(["ALG-EXT-ASK-v1","ALG-EXT-RANK-v1","ALG-EXT-ADMIT-v1"])"));
      folders.push_back(json(R"({"name":"admission","alg_ids":["ALG-EXT-ADMIT-v1"],"commit":null,"dirty":null})"));
      folders.back().set("sha256", Value::string(std::string(64, 'd')));
      const auto r = compare();
      CHECK(r.role_changes[0] == "Same");
      CHECK(r.role_changes[1] == "Same");
      CHECK(r.role_changes[2] == "Owner changed");
    }
    SECTION("each failed check keeps its reason") {
      edit("F3_FRAC,ALL,RATIO,0,100,,0,", "F3_FRAC,ALL,RATIO,1,100,,0.01,");
      const auto before = compare();
      folders[1].find("sha256")->as_string().back() = 'c';
      const auto r = compare();
      CHECK(r.success.status == "Unknown");
      for (int e : {27, 83}) {
        CHECK(r.check_for(e).status == "Not comparable");
        CHECK(r.check_for(e).reason == before.check_for(e).reason);
      }
      b.folder.manifest.find("plugins")->as_array().front().set("variant", Value::string("OTHER"));
      const auto changed = compare();
      CHECK(changed.role_changes[0] == "Variant changed · Policy folder changed");
      CHECK(changed.success.status == "Not comparable");
      CHECK(changed.success.reason.starts_with("The observation request rules (L1) or their settings differ."));
    }
  }
  SECTION("class dwell counts affect only L1 even when the owner specifies its own counts") {
    auto left = a;
    left.folder.manifest.find("plugins")->push_back(
        json(R"({"alg_id":"ALG-EXT-TEST-v1","variant":"BASE","layers":["L2","L3"]})"));
    left.folder.manifest.find("config")->find("resolved")->set("track_class", json(R"({"aircraft":{"dwells":"2"}})"));
    b = left;
    auto& config = *b.folder.manifest.find("config")->find("resolved");
    config.find("track_class")->find("aircraft")->set("dwells", Value::string("3"));
    const auto r = make_report(left, b, ct::k0());
    CHECK(r.role_changes[0] == "Class dwell counts changed");
    CHECK(r.role_changes[1] == "Same");
    CHECK(r.role_changes[2] == "Same");
    for (int e : {7, 27, 28, 29, 30, 31, 69, 70, 83}) {
      CHECK(r.check_for(e).status == "Not comparable");
      CHECK(r.check_for(e).reason.starts_with("The observation request rules (L1) or their settings differ."));
    }
    for (int e : {1, 42, 43, 87}) CHECK(r.check_for(e).status == "Comparable");
    config.find("alg")->find("edf")->set("band_eval", Value::string("OTHER"));
    CHECK(make_report(left, b, ct::k0()).role_changes[0] == "Parameters changed · Class dwell counts changed");
  }
  SECTION("only requested misses allow postponements") {
    edit("POSTPONED_FRAC,ALL,RATIO,0,10,,0,", "POSTPONED_FRAC,ALL,RATIO,1,10,,0.1,");
    CHECK(report().deadlines.status == "Not comparable");
    CHECK(report().requested_deadlines.status == "Comparable");
    CHECK(report().utilization.reason.find("postponed deadlines = 0.1") != std::string::npos);
    edit("CANCEL_BEFORE_DEADLINE_FRAC,ALL,RATIO,0,10,,0,", "CANCEL_BEFORE_DEADLINE_FRAC,ALL,RATIO,1,10,,0.1,");
    CHECK(report().requested_deadlines.reason.find("canceled by the policy") != std::string::npos);
    edit("CANCEL_BEFORE_DEADLINE_FRAC,ALL,RATIO,1,10,,0.1,", "CANCEL_BEFORE_DEADLINE_FRAC,ALL,RATIO,0,0,,,");
    CHECK(report().requested_deadlines.status == "Unknown");
    CHECK(report().requested_deadlines.reason.find("Run B has no valid value") != std::string::npos);
  }
  SECTION("a deadline outside the revisit interval blocks demand and both miss ratios") {
    edit("NONIMPLICIT_FRAC,ALL,RATIO,0,10,,0,", "NONIMPLICIT_FRAC,ALL,RATIO,1,10,,0.1,");
    const auto r = report();
    for (int e : {27, 42, 43, 83}) CHECK(r.check_for(e).reason.find("interval = 0.1") != std::string::npos);
    CHECK(r.utilization.reason.find("OCC_TRACK_FRAC") != std::string::npos);
  }
  SECTION("F3 already counts against target success") {
    edit("F3_FRAC,ALL,RATIO,0,100,,0,", "F3_FRAC,ALL,RATIO,1,100,,0.01,");
    CHECK(report().success.status == "Comparable");
    CHECK(report().deadlines.reason.find("(F3) = 0.01") != std::string::npos);
    CHECK(report().requested_deadlines.status == "Not comparable");
  }
  SECTION("one discarded tracking look blocks all tracking deadline comparisons") {
    edit("KIND_TRACK,COUNT,,,,0,0", "KIND_TRACK,COUNT,,,,1,1");
    const auto r = report();
    for (int e : {7, 27, 28, 29, 30, 31, 69, 70, 83}) {
      CHECK(r.check_for(e).reason.find("discarded tracking looks per run = 1") != std::string::npos);
      CHECK(metric_direction(SummaryLine{.metric = "LATENESS_MAX_US"}, r.check_for(e)) == "Not comparable");
    }
    CHECK(r.deadlines.reason.find("FAIL_FRAC") != std::string::npos);
    for (int e : {1, 42, 43, 87}) CHECK(r.check_for(e).status == "Comparable");
  }
  SECTION("missing evidence gives no ranking") {
    edit("NONIMPLICIT_FRAC,ALL,RATIO,0,10,,0,", "NONIMPLICIT_FRAC,ALL,RATIO,0,0,,,");
    CHECK(report().deadlines.status == "Unknown");
    CHECK(report().utilization.reason.find("Run B has no valid value") != std::string::npos);
    b = folder("SCHEDULED", "", "0");
    CHECK(report().search.status == "Unknown");
    CHECK(report().deadlines.status == "Unknown");
    b = folder("UNKNOWN", "0.2", "0");
    CHECK(report().search.status == "Unknown");
  }
}

TEST_CASE("Recorded input values distinguish a missing setting, an unavailable value and an unknown variant", "[gui_compare]") {
  CHECK(input_value_text(std::nullopt, Side::B) == "Not set");
  CHECK(input_value_text("null", Side::A) == "Unavailable");
  CHECK(input_value_text("\"\"", Side::A) == "Unavailable");
  CHECK(input_value_text("\"custom variant\"", Side::A) == "custom variant");
}

TEST_CASE("The comparison shows the unit of a setting after its number", "[gui_compare]") {
  CHECK(with_setting_unit("radar.dwell_margin_m", "5000") == "5000 m");
  CHECK(with_setting_unit("radar.dwell_margin_m", "5321.5") == "5321.5 m");
  CHECK(with_setting_unit("site.lat_deg", "-37.5") == "-37.5°");
  // A missing value, a count of entries and a text with its unit stay as they are.
  CHECK(with_setting_unit("radar.dwell_margin_m", "Not set") == "Not set");
  CHECK(with_setting_unit("radar.dwell_margin_m", "Unavailable") == "Unavailable");
  CHECK(with_setting_unit("radar.waveform.dr_m", "2 entries") == "2 entries");
  CHECK(with_setting_unit("radar.dwell_max_us", "0.002 s") == "0.002 s");
  // An ending that names no unit.
  CHECK(with_setting_unit("track_mgmt.delete.count_k", "3") == "3");
}

TEST_CASE("The comparison shows the unit that the configuration schema gives a setting", "[gui_compare]") {
  const std::map<std::string, std::string> shown{
      {"us", " µs"}, {"s", " s"}, {"m", " m"}, {"deg", "°"}, {"mps", " m/s"}, {"mps2", " m/s²"},
      {"rad", " rad"}, {"radps", " rad/s"}, {"db", " dB"}, {"w", " W"}, {"m2", " m²"}, {"k", " K"},
      {"perm", " m⁻¹"}, {"prad", " rad⁻¹"}, {"m2ps4", " m²/s⁴"}, {"rad2ps2", " rad²/s²"}};
  const auto schema = sim::core::config::Schema::load_embedded();
  REQUIRE(schema);
  int with_unit = 0;
  for (const auto& element : schema->elements()) {
    INFO(element.path << " [" << element.unit << "]");
    if (element.unit.find(',') != element.unit.npos) continue;   // pairs of a time and a value, shown as a count
    const auto unit = shown.find(element.unit);
    CHECK((unit != shown.end() || element.unit == "-"));
    CHECK(with_setting_unit(element.path, "7") == "7" + (unit == shown.end() ? std::string() : unit->second));
    with_unit += unit != shown.end();
  }
  CHECK(with_unit > 100);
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
                        "alg.qram.k_set", "models.ALG-EDF-v1", "models.ALG-QRAM-v1", "models.MDL-RRM-DECOVH-v1",
                        "track_class.aircraft.dwells", "track_class.fast_2.dwells"}) {
    CHECK(is_policy_key(k));
  }
  for (const char* k : {"models.MDL-RRM-OVERLOAD-v1", "models.MDL-RRM-RELOOK-v1", "radar_control.policy_may_change",
                        "radar.pfa", "tracker.assoc.opportunistic", "target_group", "models.MDL-RRM-DECOVH-v2",
                        "algx.y", "policy", "evaluation.lost.bw_source", "track_class.aircraft.weight",
                        "track_class..dwells", "track_class.a.b.dwells", "track_class.a.dwells.extra"}) {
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

TEST_CASE("compare: only the dwell count of a track class is a policy setting", "[gui_compare][13.2.13]") {
  const auto a = json(R"({"config":{"resolved":{"track_class":{"fast":{"dwells":"2","weight":1}}}}})");
  const auto b = json(R"({"config":{"resolved":{"track_class":{"fast":{"dwells":"3","weight":2}}}}})");
  const auto keys = key_differences(a, b, ct::k0());
  REQUIRE(keys.size() == 2);
  CHECK(keys[0].path == "track_class.fast.dwells");
  CHECK(keys[0].cls == KeyClass::POLICY);
  CHECK(keys[1].path == "track_class.fast.weight");
  CHECK(keys[1].cls == KeyClass::NON_POLICY);
}

TEST_CASE("compare: implicit settings match the sole variants in a saved run", "[gui_compare][13.2.13]") {
  const auto saved = json(R"({"config":{"resolved":{"models":{"MDL-RRM-OVERLOAD-v1":"DEFER-MINREV",)"
                          R"("MDL-RRM-RELOOK-v1":"NOMINAL","MDL-RRM-SEARCH-v1":"NONE"}}}})");
  const auto current = json(R"({"config":{"resolved":{"models":{"MDL-RRM-SEARCH-v1":"NONE"}}}})");
  CHECK(key_differences(saved, current, ct::k0()).empty());
  CHECK(key_differences(current, saved, ct::k0()).empty());
  const auto other = json(R"({"config":{"resolved":{"models":{"MDL-RRM-RELOOK-v1":"OTHER",)"
                          R"("MDL-RRM-SEARCH-v1":"NONE"}}}})");
  const auto diff = key_differences(other, current, ct::k0());
  REQUIRE(diff.size() == 1);
  CHECK(diff[0].a == R"("OTHER")");
}

TEST_CASE("compare: an omitted echo selector requires a recorded SUPERPOSE-ALL match", "[gui_compare][13.2.13][echo]") {
  auto saved = ct::manifest_of(RunSpec{});
  auto current = ct::manifest_of(RunSpec{});
  saved.set("models", json(R"([{"id":"MDL-RAD-MULTITGT-v1","variant":"SUPERPOSE-ALL"}])"));
  auto& models = *current.find("config")->find("resolved")->find("models");
  models.set("MDL-RAD-MULTITGT-v1", Value::string("SUPERPOSE-ALL"));
  CHECK(key_differences(saved, current, ct::k0()).empty());
  CHECK(key_differences(current, saved, ct::k0()).empty());

  SECTION("the echo setting differs") {
    models.set("MDL-RAD-MULTITGT-v1", Value::string("OWN-ECHO"));
  }
  SECTION("no recorded echo model") {
    saved.set("models", json("[]"));
  }
  SECTION("both selectors are explicit") {
    saved.find("config")->find("resolved")->find("models")->set("MDL-RAD-MULTITGT-v1", Value::string("OWN-ECHO"));
  }
  const auto keys = key_differences(saved, current, ct::k0());
  REQUIRE(keys.size() == 1);
  CHECK(keys.front().path == "models.MDL-RAD-MULTITGT-v1");
  CHECK(keys.front().cls == KeyClass::NON_POLICY);
  CHECK_FALSE(judge(saved, current, keys, {}).bit_exact);
}

TEST_CASE("compare: an omitted dwell selector matches BLAIR only when the manifest confirms it", "[gui_compare][13.2.13]") {
  auto saved = ct::manifest_of(RunSpec{});
  auto current = ct::manifest_of(RunSpec{.build_config = "Debug"});
  saved.set("models", json(R"([{"id":"MDL-RAD-DWELL-v1","variant":"BLAIR"}])"));
  current.set("models", *saved.find("models"));
  auto& models = *current.find("config")->find("resolved")->find("models");
  models.set("MDL-RAD-DWELL-v1", Value::string("BLAIR"));
  {
    const auto keys = key_differences(saved, current, ct::k0());
    CHECK(keys.empty());
    CHECK(key_differences(current, saved, ct::k0()).empty());
    const auto verdict = judge(saved, current, keys, build_differences(saved, current));
    CHECK(verdict.bit_exact);
    CHECK(verdict.different_build);
  }
  SECTION("a different dwell rule") {
    models.set("MDL-RAD-DWELL-v1", Value::string("BY-RANGE"));
    current.set("models", json(R"([{"id":"MDL-RAD-DWELL-v1","variant":"BY-RANGE"}])"));
  }
  SECTION("no recorded dwell model") {
    saved.set("models", json(R"([{"id":"MDL-RAD-OTHER-v1","variant":"BLAIR"}])"));
  }
  SECTION("the recorded variant differs") {
    saved.set("models", json(R"([{"id":"MDL-RAD-DWELL-v1","variant":"BY-RANGE"}])"));
  }
  const auto keys = key_differences(saved, current, ct::k0());
  REQUIRE(keys.size() == 1);
  CHECK(keys.front().path == "models.MDL-RAD-DWELL-v1");
  CHECK(keys.front().cls == KeyClass::NON_POLICY);
  CHECK_FALSE(judge(saved, current, keys, {}).bit_exact);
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
