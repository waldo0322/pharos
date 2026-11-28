// SPDX-License-Identifier: MIT
// "Export plot data" (CH13 13.2.12): the file name of EQ-13-006's prefix, the CSV of INF-SERIAL-v1 and the JSON
// sidecar of CH12 12.2.3, the overwrite plan, the written files, and no user name or path in them.
// Opening an output without delete sharing reproduces a Windows replacement failure.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

#include "gui/panels/results/series_export.hpp"
#include "unit/gui_results/results_fixture.hpp"

using namespace sim::gui::results;
using sim::gui::ScreenId;
namespace fs = std::filesystem;

namespace {

ExportIdentity identity() {
  ExportIdentity id;
  id.result_hash = "a2a4bff2b8153c6dc5418c0e0b709f6e99ed167a77b9fc383ec1e1a8cc489140";
  id.config_hash = "6dc0e38a435088f025a03b149b735ea6ac46ef17369a81f572353d35c39e00a7";
  id.h_cfg = "c1116928d0fbd6c205f191f34d7e74c05a7ea34c2f86dcc95361bc41babcbdf6";
  id.spec_version = "1.0.0";
  id.scenario_id = "SCN-BLAIR-T1";
  id.master_seed = "20261023";
  id.run_index = 7;
  return id;
}

std::vector<Series> two_series() {
  return {Series{"COVERED_TARGETS", {{0, std::int64_t{0}}, {250'000, std::int64_t{1}}, {70'250'000, std::int64_t{0}}}},
          Series{"U_NOM", {{0, 0.1}, {1'000'000, 1e-7}, {2'000'000, std::monostate{}}}}};
}

}  // namespace

TEST_CASE("Series tokens are record tokens (00 0.6.1a)", "[gui_results][export]") {
  for (const char* ok : {"COVERED_TARGETS", "A", "A1", "X_2", "U_NOM_FRAC"}) CHECK(is_series_token(ok));
  for (const char* bad : {"", "a", "_A", "A_", "A__B", "A-B", "1A", "A B"}) CHECK_FALSE(is_series_token(bad));
}

TEST_CASE("Export folder and file stem (13.2.12, EQ-13-006 prefix, CH12 12.1.1 run number)", "[gui_results][export]") {
  const ExportIdentity id = identity();
  const std::optional<fs::path> dir = export_folder("D:/runs", id.h_cfg);
  REQUIRE(dir);
  CHECK(grt::to_utf8(*dir) == "D:/runs\\gui_export\\hc1116928d0fb");
  CHECK_FALSE(export_folder("", id.h_cfg));
  CHECK_FALSE(export_folder("D:/runs", "c1116928d0fb"));
  CHECK_FALSE(export_folder("D:/runs", std::string(64, 'G')));
  CHECK(export_stem(id, ScreenId::RESULTS, "COVERED_TARGETS") == "SCN-BLAIR-T1_s20261023-r00007_RESULTS_COVERED_TARGETS");
  CHECK(export_stem(id, ScreenId::B_SCOPE, "TRACK_RANGE") == "SCN-BLAIR-T1_s20261023-r00007_B-SCOPE_TRACK_RANGE");
  ExportIdentity big = id;
  big.run_index = 123456;
  big.master_seed = "9223372036854775807";
  CHECK(export_stem(big, ScreenId::RESOURCES, "OCC") == "SCN-BLAIR-T1_s9223372036854775807-r123456_RESOURCES_OCC");
  ExportIdentity bad = id;
  bad.master_seed = "01";
  CHECK_FALSE(export_stem(bad, ScreenId::RESULTS, "X"));
  bad = id;
  bad.scenario_id = "../x";
  CHECK_FALSE(export_stem(bad, ScreenId::RESULTS, "X"));
  CHECK_FALSE(export_stem(id, ScreenId::RESULTS, "lower"));
}

TEST_CASE("Series CSV: t_us and the value, INF-SERIAL-v1 text", "[gui_results][export]") {
  const std::vector<Series> s = two_series();
  CHECK(series_csv(s[0]) == "t_us,value\n0,0\n250000,1\n70250000,0\n");
  CHECK(series_csv(s[1]) == "t_us,value\n0,0.1\n1000000,1e-07\n2000000,\n");
  CHECK(series_csv(Series{"E", {}}) == "t_us,value\n");
  CHECK_FALSE(series_csv(Series{"N", {{0, std::numeric_limits<double>::quiet_NaN()}}}));
  CHECK_FALSE(series_csv(Series{"N", {{0, std::numeric_limits<double>::infinity()}}}));
  CHECK(series_csv(Series{"Z", {{-5, -0.0}}}) == "t_us,value\n-5,0\n");   // EQ-12-001: -0.0 is written as 0
}

TEST_CASE("JSON sidecar: four members in order, CH12 12.2.3 form", "[gui_results][export]") {
  CHECK(sidecar_json(identity(), ExportView::ANALYST) ==
        "{\n"
        "  \"result_hash\": \"a2a4bff2b8153c6dc5418c0e0b709f6e99ed167a77b9fc383ec1e1a8cc489140\",\n"
        "  \"config_hash\": \"6dc0e38a435088f025a03b149b735ea6ac46ef17369a81f572353d35c39e00a7\",\n"
        "  \"spec_version\": \"1.0.0\",\n"
        "  \"view\": \"ANALYST\"\n"
        "}\n");
  ExportIdentity none;
  CHECK(sidecar_json(none, ExportView::OPERATOR) ==
        "{\n  \"result_hash\": null,\n  \"config_hash\": null,\n  \"spec_version\": null,\n  \"view\": \"OPERATOR\"\n}\n");
}

TEST_CASE("Export plan, write, overwrite check; no user name or path in the files", "[gui_results][export]") {
  const fs::path root = grt::fresh_dir("export_root");
  const std::string root_u8 = grt::to_utf8(root);
  const ExportIdentity id = identity();
  const std::vector<Series> s = two_series();
  ExportPlan plan = plan_export(root_u8, id, ScreenId::RESULTS, s);
  REQUIRE(plan.ok());
  REQUIRE(plan.files.size() == 4);
  CHECK_FALSE(plan.any_exists());
  CHECK(grt::to_utf8(plan.files[0].path.filename()) == "SCN-BLAIR-T1_s20261023-r00007_RESULTS_COVERED_TARGETS.csv");
  CHECK(grt::to_utf8(plan.files[1].path.filename()) == "SCN-BLAIR-T1_s20261023-r00007_RESULTS_COVERED_TARGETS.json");
  CHECK(grt::to_utf8(plan.files[3].path.filename()) == "SCN-BLAIR-T1_s20261023-r00007_RESULTS_U_NOM.json");
  CHECK(plan.files[0].path.parent_path() == root / "gui_export" / "hc1116928d0fb");
  ExportResult r = write_export(plan, id, ExportView::ANALYST, s);
  CHECK(r.ok());
  CHECK(r.written == 4);
  const std::string csv = grt::read_file(plan.files[0].path);
  const std::string json = grt::read_file(plan.files[1].path);
  CHECK(csv == *series_csv(s[0]));
  CHECK(json == sidecar_json(id, ExportView::ANALYST));
  fs::path part = plan.files[0].path;
  part += L".part";
  CHECK_FALSE(fs::exists(part));
  // REQ-GUI-023 / 13.2.12: neither the output root nor the user's name is in a file.
  std::string user;
  {
    char* v = nullptr;
    std::size_t n = 0;
    if (_dupenv_s(&v, &n, "USERNAME") == 0 && v != nullptr) user = v;
    std::free(v);
  }
  for (const ExportFile& f : plan.files) {
    const std::string bytes = grt::read_file(f.path);
    CHECK(bytes.find(root_u8) == std::string::npos);
    CHECK(bytes.find(":\\") == std::string::npos);
    if (user.size() >= 3) CHECK(bytes.find(user) == std::string::npos);
  }
  // A second export of the same names is planned with the files marked; writing replaces them.
  plan = plan_export(root_u8, id, ScreenId::RESULTS, s);
  CHECK(plan.any_exists());
  std::vector<Series> s2 = s;
  s2[0].points.push_back({80'000'000, std::int64_t{3}});
  r = write_export(plan, id, ExportView::OPERATOR, s2);
  CHECK(r.ok());
  CHECK(grt::read_file(plan.files[0].path) == *series_csv(s2[0]));
  CHECK(grt::read_file(plan.files[1].path).find("\"OPERATOR\"") != std::string::npos);
}

TEST_CASE("Export plan refusals", "[gui_results][export]") {
  const ExportIdentity id = identity();
  const std::vector<Series> s = two_series();
  CHECK_FALSE(plan_export("", id, ScreenId::RESULTS, s).ok());
  ExportIdentity no_hash = id;
  no_hash.h_cfg.clear();
  CHECK(plan_export("C:/x", no_hash, ScreenId::RESULTS, s).error == "no configuration hash");
  std::vector<Series> bad = s;
  bad[1].token = "u_nom";
  const ExportPlan p = plan_export("C:/x", id, ScreenId::RESULTS, bad);
  CHECK_FALSE(p.ok());
  CHECK(p.files.empty());
  CHECK_FALSE(plan_export("C:/x", id, ScreenId::RESULTS, {}).ok());
  CHECK_FALSE(write_export(p, id, ExportView::ANALYST, bad).ok());
  CHECK(to_token(ExportView::ANALYST) == "ANALYST");
  CHECK(to_token(ExportView::OPERATOR) == "OPERATOR");
}

TEST_CASE("Export metadata identifies the recorded side even when the configuration cell is shared", "[gui_results][export]") {
  ExportIdentity a, b;
  a.h_cfg = b.h_cfg = std::string(64, 'c');
  a.result_hash = std::string(64, 'a');
  b.result_hash = std::string(64, 'b');
  const auto first = sidecar_json(a, ExportView::ANALYST);
  const auto second = sidecar_json(b, ExportView::ANALYST);
  CHECK(first.find(a.result_hash) != std::string::npos);
  CHECK(second.find(b.result_hash) != std::string::npos);
  CHECK(second.find(a.result_hash) == std::string::npos);
}

TEST_CASE("A series set preserves the previous export when a later series cannot be staged", "[gui_results][export]") {
  const auto root = grt::fresh_dir("export_rollback");
  const auto id = identity();
  auto series = two_series();
  auto plan = plan_export(grt::to_utf8(root), id, ScreenId::RESULTS, series);
  REQUIRE(write_export(plan, id, ExportView::ANALYST, series).ok());
  std::vector<std::string> original;
  for (const auto& f : plan.files) original.push_back(grt::read_file(f.path));
  series.front().points.clear();
  series.back().points.push_back({12, std::numeric_limits<double>::infinity()});
  plan = plan_export(grt::to_utf8(root), id, ScreenId::RESULTS, series);
  const auto result = write_export(plan, id, ExportView::OPERATOR, series);
  CHECK_FALSE(result.ok());
  CHECK(result.written == 0);
  for (std::size_t i = 0; i < plan.files.size(); ++i) CHECK(grt::read_file(plan.files[i].path) == original[i]);
}

TEST_CASE("Listing a shared export location checks filename identity and the two recorded hashes", "[gui_results][export]") {
  const auto root = grt::fresh_dir("export_discovery");
  auto id = identity();
  auto series = two_series();
  auto plan = plan_export(grt::to_utf8(root), id, ScreenId::RESULTS, series);
  REQUIRE(write_export(plan, id, ExportView::ANALYST, series).ok());
  std::string error;
  const auto dir = plan.files.front().path.parent_path();
  auto listed = discover_exports(dir, id, error);
  REQUIRE(listed.size() == 2);
  CHECK(listed[0].attributed);
  CHECK(listed[0].files.size() == 2);
  auto other = id;
  ++other.run_index;
  CHECK(discover_exports(dir, other, error).empty());
  other = id; other.result_hash = std::string(64, 'b');
  CHECK(discover_exports(dir, other, error).empty());
  other = id; other.config_hash = std::string(64, 'c');
  CHECK(discover_exports(dir, other, error).empty());
  REQUIRE(fs::remove(plan.files[1].path));
  REQUIRE(fs::remove(plan.files[2].path));
  listed = discover_exports(dir, id, error);
  REQUIRE(listed.size() == 2);
  CHECK_FALSE(listed[0].attributed);
  CHECK(listed[1].attributed);
  CHECK(listed[1].state.starts_with("Incomplete"));
  CHECK(error.empty());
}

TEST_CASE("A locked last export restores earlier files after publication has begun", "[gui_results][export]") {
  const auto root = grt::fresh_dir("export_locked_destination");
  const auto id = identity();
  auto series = two_series();
  auto plan = plan_export(grt::to_utf8(root), id, ScreenId::RESULTS, series);
  REQUIRE(write_export(plan, id, ExportView::ANALYST, series).ok());
  std::vector<std::string> original;
  for (const auto& file : plan.files) original.push_back(grt::read_file(file.path));
  plan = plan_export(grt::to_utf8(root), id, ScreenId::RESULTS, series);
  const auto& locked = plan.files.back().path;
  HANDLE held = CreateFileW(locked.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  REQUIRE(held != INVALID_HANDLE_VALUE);
  series.front().points.clear();
  const auto result = write_export(plan, id, ExportView::OPERATOR, series);
  CloseHandle(held);
  CHECK(result.originals_restored);
  CHECK(result.recovery == "Your earlier files are unchanged.");
  CHECK_FALSE(result.ok());
  CHECK(result.written == 0);
  CHECK(result.error.find(grt::to_utf8(locked.filename())) != std::string::npos);
  CHECK(result.error.find("could not be replaced (") != std::string::npos);
  for (std::size_t i = 0; i < plan.files.size(); ++i) CHECK(grt::read_file(plan.files[i].path) == original[i]);
}
