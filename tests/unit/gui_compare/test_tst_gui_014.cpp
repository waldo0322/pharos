// SPDX-License-Identifier: MIT
// TST-GUI-014 (CH13 13.9, CH14 14.10.14; REQ-GUI-020, REQ-GUI-031, REQ-GUI-032, REQ-GUI-050, REQ-SYS-046): the eight
// cases (a) - (h) on run folders written to disk, opened through the COMPARE open path (CompareSession::open: the
// CH12 12.11.4 folder checks, the status, seed and run-number checks, the report), with the screen's banners from the
// string table. The policies of (f) and (g) that the build does not have are manifest data only.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "compare_fixtures.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/compare/compare_service.hpp"
#include "gui/panels/compare/compare_session.hpp"
#include "gui/panels/compare/compare_text.hpp"

using namespace sim::gui;
using namespace sim::gui::compare;
using ct::Policy;
using ct::RunSpec;

namespace {

const sim::serial::JsonSchema& schema() {
  static const std::optional<sim::serial::JsonSchema> s = replay::embedded_manifest_schema();
  REQUIRE(s.has_value());
  return *s;
}

std::vector<std::string_view> banner_ids(const CompareReport& r) {
  const Strings en{};
  std::vector<std::string_view> ids;
  for (const Banner& b : banners(en, r)) ids.push_back(b.id);
  return ids;
}

bool has(const std::vector<std::string_view>& ids, std::string_view id) {
  return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// Opens a pair of folders written from two run specifications; REQUIREs that it opens.
const CompareReport& open_pair(CompareSession& s, std::string_view name, const RunSpec& a, const RunSpec& b) {
  const ct::fs::path fa = ct::run_folder(std::string(name) + "_A", a);
  const ct::fs::path fb = ct::run_folder(std::string(name) + "_B", b);
  REQUIRE(s.open(fa, fb, schema()));
  REQUIRE(s.report() != nullptr);
  return *s.report();
}

std::vector<std::string> key_paths(const CompareReport& r, KeyClass c) {
  std::vector<std::string> out;
  for (const KeyDiff& d : r.keys) {
    if (d.cls == c) out.push_back(d.path);
  }
  return out;
}

}  // namespace

TEST_CASE("TST-GUI-014 (a): an OK CRN pair opens and shows the per-target table", "[gui_compare][TST-GUI-014][REQ-GUI-020][REQ-GUI-031]") {
  const ct::fs::path fa = ct::run_folder("tst014_a_A", RunSpec{.policy = Policy::EDF});
  const ct::fs::path fb = ct::run_folder("tst014_a_B", RunSpec{.policy = Policy::VKB});
  const std::vector<TargetRow> ta{{1, "CENSORED", "NONE", "SCENARIO_END"}, {2, "FAILED", "F1"}, {3, "CENSORED", "NONE"}, {4, "FAILED", "F2A"}};
  const std::vector<TargetRow> tb{{1, "CENSORED", "NONE"}, {2, "CENSORED", "NONE"}, {3, "FAILED", "F0"}, {4, "FAILED", "F1"}};
  ct::replace_log_file(fa, "targets.csv", ct::targets_csv(ta));
  ct::replace_log_file(fb, "targets.csv", ct::targets_csv(tb));
  CompareSession s(ct::k0());
  REQUIRE(s.open(fa, fb, schema()));
  CHECK(s.refusals().empty());
  const CompareReport& r = *s.report();
  CHECK(r.verdict.crn);
  CHECK(has(banner_ids(r), "CRN"));
  CHECK_FALSE(has(banner_ids(r), "NOT_CRN"));
  REQUIRE(r.targets.lines.size() == 4);
  CHECK(r.targets.lines.front().a->reason == "SCENARIO_END");
  CHECK(outcome_label(Strings{}, r.targets.lines.front().a->state) == "Ended without scored failure");
  CHECK(r.targets.counts.both_success == 1);
  CHECK(r.targets.counts.a_only_fail == 1);
  CHECK(r.targets.counts.b_only_fail == 1);
  CHECK(r.targets.counts.both_fail == 1);
  CHECK(r.targets.lines[1].a->cause == "F1");
  CHECK(r.runs[0].policy_name == "Static+EDF");
  CHECK(r.runs[1].policy_name == "VKB+EDF");
  CHECK(r.runs[0].status == "OK");
  CHECK_FALSE(r.summary.empty());
  CHECK(r.time_axis);  // both L3
}

TEST_CASE("TST-GUI-014 (b): two folders with different seeds do not open and the reason shows", "[gui_compare][TST-GUI-014][REQ-GUI-020]") {
  replay_test::FinishSpec sb;
  sb.master_seed = 20261024;
  const ct::fs::path fa = ct::run_folder("tst014_b_A", RunSpec{});
  const ct::fs::path fb = ct::run_folder("tst014_b_B", RunSpec{}, sb);
  CompareSession s(ct::k0());
  CHECK_FALSE(s.open(fa, fb, schema()));
  CHECK_FALSE(s.is_open());
  REQUIRE(s.refusals().size() == 1);
  CHECK(s.refusals()[0].kind == RefusalKind::SEED);
  const Strings en{};
  CHECK(refusal_text(en, s.refusals()[0]) == "B differs from A in seed (A: 20261023; B: 20261024).");

  // Through the shell's service: OPEN_PAIR refused, last_error carries the reason.
  CompareService svc(en);
  CHECK_FALSE(svc.open_pair(replay_test::utf8(fa), replay_test::utf8(fb)));
  CHECK(svc.last_error().find("B differs from A in seed") != std::string::npos);
}

TEST_CASE("TST-GUI-014 (c): a pair with an ABORT_USER run does not open and the reason shows", "[gui_compare][TST-GUI-014][REQ-GUI-020]") {
  replay_test::FinishSpec sb;
  sb.status = "ABORT_USER";
  const ct::fs::path fa = ct::run_folder("tst014_c_A", RunSpec{});
  const ct::fs::path fb = ct::run_folder("tst014_c_B", RunSpec{}, sb);
  replay_test::edit_manifest(fb, [](sim::serial::Value& m) {
    m.find("run")->set("stop", ct::json(R"({"t_us":"2000000","code":null,"rule":"STOP_USER","message":"stopped by the user"})"));
  });
  CompareSession s(ct::k0());
  CHECK_FALSE(s.open(fa, fb, schema()));
  REQUIRE(s.refusals().size() == 1);
  CHECK(s.refusals()[0].kind == RefusalKind::STATUS);
  CHECK(s.refusals()[0].side == Side::B);
  CHECK(s.refusals()[0].a == "ABORT_USER");
  const Strings en{};
  CHECK(refusal_text(en, s.refusals()[0]) == "Both runs must have completed. A: Completed   B: Stopped by user");

  // A REJECTED run fails check 1 already (CH12 12.11.4 (1)), and both folders' reasons show.
  replay_test::FinishSpec rej;
  rej.status = "REJECTED";
  const ct::fs::path fr = replay_test::fresh_dir("tst014_c_R");
  replay_test::write_tv_log_004_folder(fr, [&] {
    replay_test::FinishSpec f = rej;
    f.config_toml = replay_test::minimal_config(4'000'000);
    f.scenario_toml = replay_test::minimal_scenario();
    return f;
  }());
  CHECK_FALSE(s.open(fr, ct::fs::path(fa) / "no_such_folder", schema()));
  REQUIRE(s.refusals().size() == 2);
  CHECK(s.refusals()[0].kind == RefusalKind::FOLDER);
  CHECK(s.refusals()[0].folder.reason == replay::OpenFailure::REJECTED);
  CHECK(s.refusals()[1].folder.reason == replay::OpenFailure::NOT_A_FOLDER);
  const auto rejected = std::string("Folder A: ") + en.tr("replay.error.rejected");
  CHECK(refusals_text(en, s.refusals()).find(rejected) != std::string::npos);
}

TEST_CASE("TST-GUI-014 (d): different truth hashes open the summary only and block the per-target table", "[gui_compare][TST-GUI-014][REQ-GUI-031]") {
  CompareSession s(ct::k0());
  const CompareReport& r =
      open_pair(s, "tst014_d", RunSpec{}, RunSpec{.truth_digest = std::string(64, '7')});
  CHECK_FALSE(r.verdict.crn);
  CHECK(r.targets.lines.empty());
  CHECK(r.targets.counts.both_success + r.targets.counts.not_counted == 0);
  CHECK_FALSE(r.summary.empty());
  CHECK(has(banner_ids(r), "NOT_CRN"));
  const Strings en{};
  const std::string why = pairs_blocked_text(en, r.verdict);
  CHECK(why == "Target pairing unavailable: A and B simulated different worlds.");
}

TEST_CASE("TST-GUI-014 (e): two folders of the same resolved configuration show the bit-exact mark", "[gui_compare][TST-GUI-014][REQ-GUI-020]") {
  CompareSession s(ct::k0());
  const CompareReport& r = open_pair(s, "tst014_e", RunSpec{}, RunSpec{});
  CHECK(r.keys.empty());
  CHECK(r.verdict.bit_exact);
  const std::vector<std::string_view> ids = banner_ids(r);
  CHECK(ids == std::vector<std::string_view>{"CRN", "BIT_EXACT"});
  for (const SummaryLine& l : r.summary) {
    if (l.a && !l.a->empty()) CHECK(l.delta == "0");
  }
}

TEST_CASE("TST-GUI-014 (f): policy-only pairs, the two explanatory marks and the non-policy warning", "[gui_compare][TST-GUI-014][REQ-GUI-032]") {
  SECTION("ALG-EDF-v1 (DECOVH ZERO) against ALG-VKB-v1 (RESERVE-ONLY): policy-only, no decision-overhead mark") {
    CompareSession s(ct::k0());
    const CompareReport& r = open_pair(s, "tst014_f1", RunSpec{.policy = Policy::EDF}, RunSpec{.policy = Policy::VKB});
    const std::vector<std::string_view> ids = banner_ids(r);
    CHECK(has(ids, "POLICY_ONLY"));
    CHECK_FALSE(has(ids, "DECOVH"));
    CHECK_FALSE(has(ids, "NON_POLICY"));
    CHECK_FALSE(has(ids, "DIFFERENT_BUILD"));
    CHECK(key_paths(r, KeyClass::NON_POLICY).empty());
  }
  SECTION("ALG-VKB-v1 (RESERVE-ONLY) against ALG-WB-v1 (HOLD-DECLARED): the decision-overhead mark") {
    CompareSession s(ct::k0());
    const CompareReport& r = open_pair(s, "tst014_f2", RunSpec{.policy = Policy::VKB}, RunSpec{.policy = Policy::WB});
    const std::vector<std::string_view> ids = banner_ids(r);
    CHECK(has(ids, "POLICY_ONLY"));
    CHECK(has(ids, "DECOVH"));
    CHECK_FALSE(has(ids, "NON_POLICY"));
  }
  SECTION("ALG-EDF-v1 against itself with one shared static period table key changed: the static table mark") {
    CompareSession s(ct::k0());
    const CompareReport& r =
        open_pair(s, "tst014_f3", RunSpec{.policy = Policy::EDF}, RunSpec{.policy = Policy::EDF_OTHER_TABLE});
    REQUIRE(r.keys.size() == 1);
    CHECK(r.keys[0].path == "alg.edf.aircraft.period_us");
    CHECK(*r.keys[0].a == R"(["2000000","1000000"])");
    CHECK(*r.keys[0].b == R"(["2000000","500000"])");
    const std::vector<std::string_view> ids = banner_ids(r);
    CHECK(has(ids, "STATIC_TABLE"));
    CHECK(has(ids, "POLICY_ONLY"));
  }
  SECTION("a policy-only pair with MDL-RRM-OVERLOAD-v1 also changed: the non-policy warning and its key") {
    CompareSession s(ct::k0());
    const CompareReport& r = open_pair(s, "tst014_f4", RunSpec{.policy = Policy::EDF},
                                       RunSpec{.policy = Policy::VKB, .overload = "SHED-LOWEST"});
    const std::vector<std::string_view> ids = banner_ids(r);
    CHECK(has(ids, "NON_POLICY"));
    CHECK_FALSE(has(ids, "POLICY_ONLY"));
    CHECK(key_paths(r, KeyClass::NON_POLICY) == std::vector<std::string>{"models.MDL-RRM-OVERLOAD-v1"});
    const Strings en{};
    const std::vector<Banner> b = banners(en, r);
    REQUIRE(b.front().id == "NON_POLICY");  // warnings come first, above the summary comparison
    CHECK(b.front().kind == BannerKind::WARNING);
    CHECK(b.front().text == "Non-policy differences");
    REQUIRE(b.front().lines.size() == 2);
    CHECK(b.front().lines[0] == "Settings outside the policy differ");
    CHECK(b.front().lines[1].find("models.MDL-RRM-OVERLOAD-v1") != std::string::npos);
    CHECK(b.front().lines[1].find("Defer to minimum revisit") != std::string::npos);
    CHECK(b.front().lines[1].find("SHED-LOWEST") != std::string::npos);
  }
}

TEST_CASE("TST-GUI-014 (g): ALG-EDF-v1 (shared static table) against ALG-QRAM-v1 lists both plug-ins' keys on one side", "[gui_compare][TST-GUI-014][REQ-GUI-032]") {
  CompareSession s(ct::k0());
  const CompareReport& r = open_pair(s, "tst014_g", RunSpec{.policy = Policy::EDF}, RunSpec{.policy = Policy::QRAM});
  std::vector<std::string> edf_one_side, qram_one_side;
  for (const KeyDiff& d : r.keys) {
    CHECK(d.path != "radar_control.policy_may_change");  // the same in both runs
    if (d.path.starts_with("alg.edf.") && d.one_side() && d.a) edf_one_side.push_back(d.path);
    if (d.path.starts_with("alg.qram.") && d.one_side() && d.b) qram_one_side.push_back(d.path);
  }
  CHECK(edf_one_side == std::vector<std::string>{"alg.edf.aircraft.band_edges_m", "alg.edf.aircraft.k",
                                                 "alg.edf.aircraft.period_us", "alg.edf.band_eval"});
  CHECK(qram_one_side == std::vector<std::string>{"alg.qram.eps", "alg.qram.k_set"});
  const std::vector<std::string_view> ids = banner_ids(r);
  CHECK(has(ids, "POLICY_ONLY"));
  CHECK_FALSE(has(ids, "NON_POLICY"));
  CHECK_FALSE(has(ids, "STATIC_TABLE"));
  CHECK_FALSE(has(ids, "DECOVH"));  // ALG-EDF-v1 declares no decision kind
}

TEST_CASE("TST-GUI-014 (h): runs of two builds show the different-build warning and no policy-only mark", "[gui_compare][TST-GUI-014][REQ-GUI-050]") {
  SECTION("Release against Debug") {
    CompareSession s(ct::k0());
    const CompareReport& r = open_pair(s, "tst014_h1", RunSpec{.policy = Policy::EDF},
                                       RunSpec{.policy = Policy::VKB, .build_config = "Debug"});
    const std::vector<std::string_view> ids = banner_ids(r);
    CHECK(has(ids, "DIFFERENT_BUILD"));
    CHECK_FALSE(has(ids, "POLICY_ONLY"));
    const Strings en{};
    const std::vector<Banner> b = banners(en, r);
    REQUIRE(b.front().id == "DIFFERENT_BUILD");
    REQUIRE(b.front().lines.size() == 3);
    CHECK(b.front().text == "Different build");
    CHECK(b.front().lines[0] == "Different builds");
    CHECK(b.front().lines[1] == "build.config:  A Release  |  B Debug");
    CHECK(b.front().lines[2].starts_with("build.exe_sha256:  A 85ae151651f2a57f"));
  }
  SECTION("the same pair from one build") {
    CompareSession s(ct::k0());
    const CompareReport& r = open_pair(s, "tst014_h2", RunSpec{.policy = Policy::EDF}, RunSpec{.policy = Policy::VKB});
    const std::vector<std::string_view> ids = banner_ids(r);
    CHECK_FALSE(has(ids, "DIFFERENT_BUILD"));
    CHECK(has(ids, "POLICY_ONLY"));
  }
}
