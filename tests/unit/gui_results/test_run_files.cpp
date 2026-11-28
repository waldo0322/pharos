// SPDX-License-Identifier: MIT
// Run-folder files of the three screens (CH13 13.2.12, 13.2.14, 13.3a.2): whole-file reads, DONE, the manifest and its
// hash, CSV logs, missing files, and the folder watch that reloads after a rewrite or a new model card.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <string>

#include "gui/panels/results/results_model.hpp"
#include "gui/panels/results/file_guide.hpp"
#include "gui/panels/results/report_workspace.hpp"
#include "log/output_guide.hpp"
#include "gui/panels/results/run_files.hpp"
#include "unit/gui_results/results_fixture.hpp"

using namespace sim::gui::results;
namespace fs = std::filesystem;

TEST_CASE("DONE: the three lines of CH12 12.1.3", "[gui_results][files]") {
  const std::string ab(64, 'a');   // 64 lowercase hex digits (12.1.3)
  const std::string cd(64, 'c');
  const DoneFile d = parse_done("status=OK\nresult_hash=" + ab + "\nmanifest_sha256=" + cd + "\n");
  CHECK(d.well_formed);
  CHECK(d.status == "OK");
  CHECK(d.result_hash == ab);
  CHECK(d.manifest_sha256 == cd);
  CHECK_FALSE(parse_done("status=OK\nresult_hash=" + ab + "\nmanifest_sha256=" + cd).well_formed);   // last LF missing
  CHECK_FALSE(parse_done("status=OK\nresult_hash=" + ab + "\n").well_formed);
  CHECK_FALSE(parse_done("status=OK\nresult_hash=" + ab + "\nmanifest_sha256=" + cd + "\nx=1\n").well_formed);
  CHECK_FALSE(parse_done("state=OK\nresult_hash=" + ab + "\nmanifest_sha256=" + cd + "\n").well_formed);
  CHECK(parse_done("").present);
  // The strict form: hashes of 64 lowercase hex digits, a known status token, an empty hash only for REJECTED.
  CHECK_FALSE(parse_done("status=OK\nresult_hash=ab\nmanifest_sha256=cd\n").well_formed);
  CHECK_FALSE(parse_done("status=OK\nresult_hash=0123456789abcdef\nmanifest_sha256=" + cd + "\n").well_formed);
  CHECK_FALSE(parse_done("status=FINE\nresult_hash=" + ab + "\nmanifest_sha256=" + cd + "\n").well_formed);
  CHECK(parse_done("status=REJECTED\nresult_hash=\nmanifest_sha256=" + cd + "\n").well_formed);
  CHECK_FALSE(parse_done("status=OK\nresult_hash=\nmanifest_sha256=" + cd + "\n").well_formed);
}

TEST_CASE("A DONE with the retired 16-digit result hash: RESULTS keeps the manifest's result hash",
          "[gui_results][files]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("files_short_hash"));
  const std::string done = grt::read_file(run.dir / "DONE");
  grt::write_file(run.dir / "DONE",
                  "status=OK\nresult_hash=0123456789abcdef\n" + done.substr(done.find("manifest_sha256=")));
  const RunFiles f = load_run_files(run.dir);
  CHECK(f.done.present);
  CHECK_FALSE(f.done.well_formed);
  REQUIRE(f.manifest);
  const ResultsHeader h = read_header(f);
  const sim::serial::Value* res = f.manifest->find("results");
  REQUIRE(res != nullptr);
  CHECK(h.result_hash == res->find("result_hash")->as_string());
  CHECK(h.result_hash != "0123456789abcdef");
}

TEST_CASE("load_run_files reads every file of a run folder into memory", "[gui_results][files]") {
  // A sync client's handle on the checkout would also prevent this Windows rename.
  const auto root = fs::temp_directory_path() / ("pharos-results-rename-" +
      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  REQUIRE(fs::create_directory(root));
  const grt::SampleRun run = grt::write_sample_run(root / "run");
  const RunFiles f = load_run_files(run.dir);
  CHECK(f.folder == grt::to_utf8(run.dir));
  CHECK(f.done.well_formed);
  CHECK(f.done.result_hash == run.result_hash);
  REQUIRE(f.manifest);
  CHECK(f.manifest_error.empty());
  CHECK_FALSE(f.manifest_hash_differs);
  CHECK_FALSE(f.done_contradiction.has_value());
  CHECK(f.manifest_json.bytes == run.manifest);
  CHECK(f.summary.ok());
  CHECK(f.summary.bytes == run.summary);
  CHECK(f.targets.bytes == run.targets);
  CHECK(f.tracks.bytes == run.tracks);
  CHECK(f.model_card_md.ok());
  CHECK_FALSE(f.model_card_tex);
  // Nothing stays open: the folder can be renamed while the content is in memory (13.3a.2, ADR-0134).
  const fs::path moved = root / "moved";
  std::error_code ec;
  fs::rename(run.dir, moved, ec);
  CHECK_FALSE(ec);
  fs::remove_all(root, ec);
}

TEST_CASE("Missing and damaged files are marked", "[gui_results][files]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("files_missing"));
  fs::remove(run.dir / "tracks.csv");
  fs::remove(run.dir / "model_card.md");
  grt::write_file(run.dir / "manifest.json", run.manifest + " ");   // one byte more: the DONE hash differs
  RunFiles f = load_run_files(run.dir);
  CHECK_FALSE(f.tracks.present);
  CHECK_FALSE(f.model_card_md.present);
  CHECK(f.manifest);
  CHECK(f.manifest_hash_differs);
  grt::write_file(run.dir / "manifest.json", "{");
  fs::remove(run.dir / "DONE");
  f = load_run_files(run.dir);
  CHECK_FALSE(f.manifest);
  CHECK_FALSE(f.manifest_error.empty());
  CHECK_FALSE(f.done.present);
  CHECK_FALSE(f.manifest_hash_differs);
  const RunFiles none = load_run_files(run.dir / "no_such_folder");
  CHECK_FALSE(none.done.present);
  CHECK_FALSE(none.manifest_json.present);
  CHECK_FALSE(none.summary.present);
}

TEST_CASE("FolderWatch reloads for another folder, a rewritten DONE and a new card file", "[gui_results][files]") {
  const grt::SampleRun a = grt::write_sample_run(grt::fresh_dir("watch_a"));
  const grt::SampleRun b = grt::write_sample_run(grt::fresh_dir("watch_b"));
  const std::string fa = grt::to_utf8(a.dir);
  FolderWatch w;
  std::int64_t t = 10'000'000;
  CHECK(w.due(fa, t));
  CHECK_FALSE(w.due(fa, t + 1));
  CHECK_FALSE(w.due(fa, t + FolderWatch::kCheckPeriodUs));   // checked: nothing changed
  grt::write_file(a.dir / "model_card.tex", "x");
  CHECK_FALSE(w.due(fa, t + FolderWatch::kCheckPeriodUs + 10));   // within the period of the last check
  t += 2 * FolderWatch::kCheckPeriodUs;
  CHECK(w.due(fa, t));
  grt::write_file(a.dir / "DONE", "status=ABORT_USER\nresult_hash=0\nmanifest_sha256=0\n");
  t += 2 * FolderWatch::kCheckPeriodUs;
  CHECK(w.due(fa, t));
  CHECK(w.due(grt::to_utf8(b.dir), t + 1));
  w.forget();
  CHECK(w.due(grt::to_utf8(b.dir), t + 2));
}

TEST_CASE("Files uses the README inventory and describes the selected CSV's actual columns", "[gui_results][files]") {
  const auto a = grt::fresh_dir("file_guide_a");
  const auto b = grt::fresh_dir("file_guide_b");
  grt::write_file(b / "other.txt", "unrelated");
  grt::write_file(b / "summary.csv", "name,amount\n");
  grt::write_file(b / "manifest.json", "{\"name\":\"other project\"}");
  CHECK_FALSE(has_report_files(b));
  grt::write_file(b / "config.resolved.toml", "[meta]\nkind=\"UNRELATED\"\n");
  CHECK_FALSE(has_report_files(b));
  grt::write_file(b / "config.resolved.toml", "[meta]\nkind=\"SCENARIO\"\n[run]\nindex=0\n");
  CHECK(has_report_files(b));
  const auto run = grt::write_sample_run(a);
  CHECK(has_report_files(a));
  grt::write_file(b / "summary.csv", "run,metric,e,a,b,y,n,new_field\n");
  CHECK(has_report_files(b));
  const auto cols = read_csv_header(b / "summary.csv");
  REQUIRE(cols.size() == 8);
  const std::array<std::string_view, 4> files{"summary.csv", "targets.csv", "model_card.md", "dwells.csv"};
  const auto readme = sim::log::output_guide(files);
  CHECK(readme.find(file_role("summary.csv")) != std::string::npos);
  CHECK(readme.find("\n  r_hat_m [meters] Distance to the center of the accepted range interval.\n") != std::string::npos);
  for (const auto name : {"rcs_mean_m2", "state"}) {
    const auto c = guide_column("targets.csv", name);
    CHECK(readme.find("\n  " + c.name + " [" + std::string(c.unit) + "] " + std::string(c.meaning) + "\n") != std::string::npos);
  }
  CHECK(readme.find("Optional export (model_card.tex): " + std::string(file_role("model_card.tex")) + "\n") != std::string::npos);
  CHECK(file_role("model_card.tex") != file_role("model_card.md"));
  for (std::size_t i = 0; i < 7; ++i) {
    const auto& c = cols[i];
    REQUIRE_FALSE(c.meaning.empty());
    CHECK(readme.find(c.name + " [" + std::string(c.unit) + "] " + std::string(c.meaning)) != std::string::npos);
  }
  CHECK(cols[3].unit == "metric-specific");
  CHECK(cols.back().meaning.empty());
  CHECK(read_csv_header(a / "tracks.csv").size() == 32);
  CHECK(read_csv_header(b / "tracks.csv").empty());
}
