// SPDX-License-Identifier: MIT
// The RESULTS model (CH13 13.2.12): the header from manifest.json and DONE, the three tables with exact copy = CSV
// bytes and the 13.4.4 screen texts, the operator view (13.3.2), the cause counts, the lifetime bands, the band
// series, the time axis, and the notes for missing or damaged files.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include "gui/panels/results/outcome_evidence.hpp"
#include <filesystem>
#include <fstream>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "core/serial/json.hpp"
#include "gui/panels/results/results_model.hpp"
#include "gui/replay/run_files.hpp"
#include "unit/gui_results/results_fixture.hpp"

using namespace sim::gui::results;
namespace fs = std::filesystem;
using sim::Time;

namespace {

ResultsModel load(const grt::SampleRun& run, Time hint = -1) {
  ResultsModel m;
  m.load(load_run_files(run.dir), hint);
  return m;
}

bool has_note(const ResultsModel& m, NoteKind k, std::string_view file) {
  for (const Note& n : m.notes()) {
    if (n.kind == k && n.file == file) return true;
  }
  return false;
}

std::vector<std::size_t> all_rows(std::size_t n) {
  std::vector<std::size_t> v(n);
  for (std::size_t i = 0; i < n; ++i) v[i] = i;
  return v;
}

}  // namespace

TEST_CASE("RESULTS header: status, hash, policy, verdict, flags, code (13.2.12)", "[gui_results][model]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("model_header"));
  const ResultsModel m = load(run);
  const ResultsHeader& h = m.header();
  CHECK(h.has_manifest);
  CHECK(h.status == "OK");
  CHECK(h.result_hash == run.result_hash);
  CHECK(h.result_hash.size() == 64);
  CHECK(h.policy_name == "Static+EDF");
  CHECK(h.scenario_id == "SCN-BLAIR-T1");
  CHECK(h.master_seed == "20261023");
  CHECK(h.run_index == 7);
  CHECK(h.run_id == "SCN-BLAIR-T1/s20261023-r00007");
  CHECK(h.exploratory == true);
  CHECK(h.reasons == std::vector<std::string>{"VALIDATION_VARIANT"});
  for (const FlagFact& f : h.flags) CHECK(f.value == false);
  CHECK(h.flags[0].name == "oracle");
  CHECK(h.flags[2].name == "allow_unknown_keys");
  CHECK(h.commit == "0123456789abcdef0123456789abcdef01234567");
  CHECK(h.dirty == false);
  CHECK(h.tag == "v1.0.0");
  CHECK_FALSE(h.stop);
  CHECK(h.spec_version == "1.0.0");
  CHECK(h.config_hash.size() == 64);
  CHECK(h.h_cfg == "0e801a888bd5e90cc20e9270b76d9344b79be2f570dcec947df46de1f5a28b8b");
  CHECK(h.log_level == "L1");
  CHECK(h.t_end_us == 120'000'000);
  CHECK(m.t_end() == 120'000'000);
  CHECK(m.notes().empty());
  const ExportIdentity id = m.export_identity();
  CHECK(id.result_hash == run.result_hash);
  CHECK(id.h_cfg == h.h_cfg);
  CHECK(id.scenario_id == "SCN-BLAIR-T1");
  CHECK(id.master_seed == "20261023");
  CHECK(id.run_index == 7);
}

TEST_CASE("The manifest's status and hash are shown; run.stop is read", "[gui_results][model]") {
  grt::SampleOptions o;
  o.status = "ABORT_USER";
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("model_abort"), o);
  // A well-formed DONE (CH12 12.1.3) whose manifest hash does not match manifest.json.
  grt::write_file(run.dir / "DONE", "status=ABORT_USER\nresult_hash=" + std::string(64, 'e') + "\nmanifest_sha256=" +
                                        std::string(64, 'f') + "\n");
  const ResultsModel m = load(run);
  CHECK(m.header().status == "ABORT_USER");
  CHECK(m.header().result_hash == run.result_hash);
  CHECK(has_note(m, NoteKind::MANIFEST_HASH, "manifest.json"));
  CHECK_FALSE(has_note(m, NoteKind::DONE_MANIFEST, "DONE"));   // only an authenticated manifest is compared
}

TEST_CASE("DONE contradicting the manifest it authenticates: a note, and the manifest's value",
          "[gui_results][model]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("model_done_manifest"));
  const std::string done = grt::read_file(run.dir / "DONE");
  std::string altered = done;   // one lowercase hex digit of result_hash changed; manifest.json and its SHA untouched
  const std::size_t digit = done.find("result_hash=") + std::string_view("result_hash=").size();
  altered[digit] = altered[digit] == 'a' ? 'b' : 'a';
  grt::write_file(run.dir / "DONE", altered);
  ResultsModel m = load(run);
  CHECK(m.header().status == "OK");
  CHECK(m.header().result_hash == run.result_hash);
  CHECK(m.export_identity().result_hash == run.result_hash);
  REQUIRE(m.notes().size() == 1);
  CHECK(m.notes()[0].kind == NoteKind::DONE_MANIFEST);
  CHECK(m.notes()[0].file == "DONE");
  CHECK(m.notes()[0].detail == "/results/result_hash");
  CHECK(note_key(NoteKind::DONE_MANIFEST) == "panel.results.note.done_manifest");

  grt::write_file(run.dir / "DONE", "status=ABORT_USER" + done.substr(done.find('\n')));
  m = load(run);
  CHECK(m.header().status == "OK");
  REQUIRE(m.notes().size() == 1);
  CHECK(m.notes()[0].detail == "/run/status");

  // CH12 12.7.5: results is null exactly for REJECTED. A REJECTED DONE over a manifest that has results contradicts it.
  sim::serial::JsonParseResult parsed = sim::serial::parse_json(run.manifest);
  REQUIRE(parsed.ok);
  parsed.value.find("run")->set("status", sim::serial::Value::string("REJECTED"));
  std::string manifest;
  REQUIRE(sim::serial::write_json(parsed.value, manifest).ok());
  grt::write_file(run.dir / "manifest.json", manifest);
  grt::write_file(run.dir / "DONE", "status=REJECTED\nresult_hash=\nmanifest_sha256=" +
                                        sim::gui::replay::sha256_hex(manifest) + "\n");
  m = load(run);
  CHECK(m.header().status == "REJECTED");
  REQUIRE(m.notes().size() == 1);
  CHECK(m.notes()[0].kind == NoteKind::DONE_MANIFEST);
  CHECK(m.notes()[0].detail == "/results");
  // results null agrees; a manifest without the member results does not (12.7.5 writes results = null), the verdict of
  // the campaign aggregation on the same folder (sim::log::done_contradiction).
  const auto rejected_with = [&](bool null_member) {
    sim::serial::Value v = parsed.value;
    if (null_member) v.set("results", sim::serial::Value::null());
    else v.erase("results");
    std::string text;
    REQUIRE(sim::serial::write_json(v, text).ok());
    grt::write_file(run.dir / "manifest.json", text);
    grt::write_file(run.dir / "DONE", "status=REJECTED\nresult_hash=\nmanifest_sha256=" +
                                          sim::gui::replay::sha256_hex(text) + "\n");
    return load(run);
  };
  CHECK_FALSE(has_note(rejected_with(true), NoteKind::DONE_MANIFEST, "DONE"));
  m = rejected_with(false);
  const std::span<const Note> notes = m.notes();
  const auto note =
      std::find_if(notes.begin(), notes.end(), [](const Note& n) { return n.kind == NoteKind::DONE_MANIFEST; });
  REQUIRE(note != notes.end());
  CHECK(note->file == "DONE");
  CHECK(note->detail == "/results");

  grt::write_file(run.dir / "DONE", done);
  grt::write_file(run.dir / "manifest.json", run.manifest);
  CHECK(load(run).notes().empty());
}

TEST_CASE("RESULTS tables: shown columns, exact copy = CSV cell, screen text by 13.4.4", "[gui_results][model][req_gui_045]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("model_tables"));
  const ResultsModel m = load(run);
  REQUIRE(m.summary() != nullptr);
  REQUIRE(m.targets() != nullptr);
  REQUIRE(m.tracks() != nullptr);
  const TextTable& s = *m.summary();
  const TextTable& t = *m.targets();
  const TextTable& k = *m.tracks();
  CHECK(s.columns().size() == 9);
  CHECK(t.columns().size() == 10);
  CHECK(k.columns().size() == 32);
  std::vector<std::string_view> names;
  for (const ColumnDef& c : t.columns()) names.push_back(c.name);
  CHECK(names == std::vector<std::string_view>{"target_id", "class", "state", "cause", "sub", "t_evt_us",
                                               "primary_track_id", "t_f1_us", "t_del_us", "del_reason"});
  // TST-GUI-010 / REQ-GUI-045, RESULTS part: every cell's exact copy is the CSV cell of its column, byte for byte.
  for (const TextTable* tab : {&s, &t, &k}) {
    for (std::size_t r = 0; r < tab->rows(); ++r) {
      for (std::size_t c = 0; c < tab->columns().size(); ++c) {
        CHECK(tab->exact(r, c) == tab->csv().at(r, tab->columns()[c].name));
      }
    }
  }
  // Screen texts.
  auto summary_value = [&](std::string_view metric) {
    for (std::size_t r = 0; r < s.rows(); ++r) {
      if (s.csv().at(r, "metric") == metric) return s.screen(r, *s.find("value"));
    }
    return std::string("?");
  };
  CHECK(summary_value("LATENESS_Q0_US") == "−995.528 ms");
  CHECK(summary_value("INTERVAL_MEAN_US") == "999.998 ms");
  CHECK(summary_value("DEADLINE_MISS_FRAC") == "0.0025");
  CHECK(summary_value("RMSE_POS_M") == "5.59 m");
  CHECK(summary_value("FAIL_FRAC") == "0.4167");
  CHECK(summary_value("U_NOM_MEAN_FRAC") == "0.4368");
  CHECK(summary_value("SAMPLE_PERIOD_S").empty());   // undefined value stays empty
  CHECK(summary_value("N_LOOKS") == "12256");
  const std::size_t tevt = *t.find("t_evt_us");
  CHECK(t.screen(0, tevt) == "5.750000");
  CHECK(t.screen(1, *t.find("t_f1_us")) == "22.550000");
  CHECK(t.screen(0, *t.find("primary_track_id")).empty());
  const std::size_t pex = *k.find("p_exist_end");
  CHECK(k.screen(0, pex) == "1-4.00e-05");   // track 2: 0.99996 (EQ-13-021, near 1)
  CHECK(k.screen(1, pex) == "0.0152");
  CHECK(k.screen(0, *k.find("mean_interval_us")) == "988.501");
  CHECK(k.screen(0, *k.find("beam_us")) == "157.000");
  CHECK(k.screen(0, *k.find("energy_j")) == "1.46e+04");
  CHECK(k.screen(0, *k.find("rmse_pos_m")) == "101.0");
  CHECK(k.screen(0, *k.find("rmse_vel_mps")) == "81.5");
  CHECK(k.screen(0, *k.find("track_role")) == "PRIMARY");
  // Column heads carry the screen unit (13.4.4).
  CHECK(column_head_text(t.columns()[tevt]) == "Outcome decided at (s)");
  CHECK(column_head_text(k.columns()[*k.find("max_interval_us")]) == "Longest look interval (ms)");
  CHECK(column_head_text(k.columns()[*k.find("energy_j")]) == "Energy (J)");
  CHECK(column_head_text(k.columns()[*k.find("rmse_pos_m")]) == "Position RMSE (m)");
  CHECK(column_head_text(k.columns()[*k.find("rmse_vel_mps")]) == "Velocity RMSE (m/s)");
  CHECK(column_head_text(s.columns()[*s.find("value")]) == "Value");
  CHECK(column_head_text(k.columns()[pex]) == "Final existence probability");
}

TEST_CASE("tracks.csv columns 21 - 31 are analyst columns (13.3.2)", "[gui_results][model][truth]") {
  std::vector<std::string_view> analyst;
  for (const ColumnDef& c : track_columns()) {
    if (c.analyst) analyst.push_back(c.name);
  }
  CHECK(analyst == std::vector<std::string_view>{"bind_target_id", "track_role", "t_mis_us", "n_swap", "target_state",
                                                 "target_cause", "target_sub", "target_t_evt_us", "rmse_pos_m",
                                                 "rmse_vel_mps", "n_err"});
  CHECK(track_columns().size() == 32);
  for (const ColumnDef& c : target_columns()) CHECK_FALSE(c.analyst);   // 13.3.2: the target table in both views
}

TEST_CASE("Operator view of summary.csv: the closed list of 13.3.2", "[gui_results][model][truth]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("model_operator"));
  const ResultsModel m = load(run);
  const TextTable& s = *m.summary();
  std::set<std::string> shown;
  std::set<std::string> hidden;
  for (std::size_t r = 0; r < s.rows(); ++r) {
    const std::string key = std::string(s.csv().at(r, "metric")) + "/" + std::string(s.csv().at(r, "group"));
    (m.summary_hidden(r) ? hidden : shown).insert(key);
  }
  CHECK(shown == std::set<std::string>{"DEADLINE_MISS_FRAC/ALL", "LATENESS_Q0_US/ALL", "OCC_TRACK_FRAC/ALL",
                                       "U_NOM_MEAN_FRAC/ALL", "N_TRACKS/ALL", "N_LOOKS/KIND_TRACK", "WARN_COUNT/W-PLG"});
  CHECK(hidden == std::set<std::string>{"FAIL_FRAC/ALL", "RMSE_POS_M/ALL", "INTERVAL_MEAN_US/ALL",
                                        "SAMPLE_PERIOD_S/ALL", "N_TARGETS/ALL", "N_EVALUATED/ALL",
                                        "N_MAN_UNDETECTED/ALL", "WARN_COUNT/W-SAMEBIN"});
  CHECK(m.summary_hidden_count() == hidden.size());
  const std::vector<std::size_t> order = all_rows(s.rows());
  CHECK(summary_rows(m, order, false, "").size() == shown.size());
  CHECK(summary_rows(m, order, true, "").size() == s.rows());
  CHECK(summary_rows(m, order, true, "lateness").size() == 1);
  CHECK(summary_rows(m, order, true, "kind_track").size() == 1);
  CHECK(summary_rows(m, order, false, "fail").empty());
}

TEST_CASE("Cause counts and bars (13.2.12)", "[gui_results][model]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("model_causes"));
  const ResultsModel m = load(run);
  const CauseCounts& c = m.causes();
  for (const std::int64_t n : c.n) CHECK(n == 2);
  CHECK(c.excluded == 2);
  CHECK(c.max() == 2);
  CHECK(cause_bar("FAILED", "F0") == 0u);
  CHECK(cause_bar("FAILED", "F2B") == 3u);
  CHECK(cause_bar("FAILED", "F3") == 4u);
  CHECK(cause_bar("CENSORED", "NONE") == 5u);
  CHECK_FALSE(cause_bar("EXCLUDED", "NONE"));
  CHECK_FALSE(cause_bar("FAILED", "NONE"));
  CHECK(bar_length(2, 4, 100.0f) == 50.0f);
  CHECK(bar_length(4, 4, 100.0f) == 100.0f);
  CHECK(bar_length(0, 4, 100.0f) == 0.0f);
  CHECK(bar_length(3, 0, 100.0f) == 0.0f);
  const TextTable& t = *m.targets();
  const std::vector<std::size_t> f1 = target_rows(t, all_rows(t.rows()), 1);
  REQUIRE(f1.size() == 2);
  for (const std::size_t r : f1) CHECK(t.csv().at(r, "cause") == "F1");
  CHECK(target_rows(t, all_rows(t.rows()), std::nullopt).size() == t.rows());
}

TEST_CASE("The end of a track says whether the tracker or the policy ended it", "[gui_results][model]") {
  for (const char* column : {"end_reason", "del_reason"}) {
    CAPTURE(column);
    CHECK(cell_screen_text("REJECT", {column}) == "Refused by the policy");
    CHECK(cell_screen_text("SHED", {column}) == "Dropped by the policy");
    CHECK(cell_screen_text("EXISTENCE", {column}) == "Deleted by the tracker");
  }
}

TEST_CASE("The explanation of an outcome says what happened, not what a policy may do", "[gui_results][model]") {
  using text = std::string_view;
  for (const char* column : {"end_reason", "del_reason", "sub", "target_sub"}) {
    CAPTURE(column);
    CHECK(cell_meaning("REJECT", {column}).name == text("Refused by the policy"));
    CHECK(cell_meaning("REJECT", {column}).tooltip == text("The policy refused to admit the track."));
    CHECK(cell_meaning("SHED", {column}).name == text("Dropped by the policy"));
    CHECK(cell_meaning("SHED", {column}).tooltip == text("The policy dropped a previously admitted track."));
  }
  // Another column keeps the general text of a code.
  CHECK(cell_meaning("REJECT", {"end_status"}).name == text(sim::gui::variant_text("REJECT").name));
}

TEST_CASE("Table order: numbers by value, empty cells last, ties in file order", "[gui_results][model]") {
  std::optional<CsvText> csv = CsvText::parse(
      "run,target_id,class,state,cause,sub,t_evt_us,primary_track_id,t_f1_us,t_del_us,del_reason\n"
      "0,5,AIRCRAFT,FAILED,F1,LOST,300,,20,,\n"
      "0,2,AIRCRAFT,CENSORED,NONE,X,100,7,,50,EXISTENCE\n"
      "0,9,AIRCRAFT,FAILED,F2A,EXISTENCE,100,8,,40,EXISTENCE\n");
  REQUIRE(csv);
  const TextTable t(std::move(*csv), target_columns());
  CHECK(t.sorted(0, false) == std::vector<std::size_t>{1, 0, 2});
  CHECK(t.sorted(0, true) == std::vector<std::size_t>{2, 0, 1});
  const std::size_t evt = *t.find("t_evt_us");
  CHECK(t.sorted(evt, false) == std::vector<std::size_t>{1, 2, 0});   // tie 100: file order
  CHECK(t.sorted(evt, true) == std::vector<std::size_t>{0, 1, 2});
  const std::size_t f1 = *t.find("t_f1_us");
  CHECK(t.sorted(f1, false) == std::vector<std::size_t>{0, 1, 2});    // the two empty cells last
  CHECK(t.sorted(f1, true) == std::vector<std::size_t>{0, 1, 2});
  const std::size_t sub = *t.find("sub");
  CHECK(t.sorted(sub, false) == std::vector<std::size_t>{2, 0, 1});   // EXISTENCE < LOST < X
  CHECK_FALSE(t.find("rcs_mean_m2"));
  CHECK(t.columns().size() == 10);
}

TEST_CASE("Lifetime bands: coverage, primary track, other tracks, marks (13.2.12)", "[gui_results][model][bands]") {
  const Time te = 100'000'000;
  std::optional<CsvText> targets = CsvText::parse(
      "target_id,state,cause,sub,t_in_us,t_out_g_us,primary_track_id,t_conf_us,t_f1_us,t_del_us,del_reason,t_evt_us\n"
      "1,FAILED,F1,LOST,1000000,50000000,10,2000000,20000000,26000000,EXISTENCE,20000000\n"
      "2,CENSORED,NONE,SCENARIO_END,5000000,,11,6000000,,100000000,SCENARIO_END,100000000\n"
      "3,EXCLUDED,NONE,NO_COVERAGE,,,,,,,,0\n"
      "4,FAILED,F2A,EXISTENCE,-5,200000000,12,7000000,,30000000,EXISTENCE,30000000\n");
  std::optional<CsvText> tracks = CsvText::parse(
      "track_id,t_create_us,t_end_us,bind_target_id\n"
      "10,1500000,26000000,1\n"
      "11,5500000,100000000,2\n"
      "13,8000000,9000000,1\n"
      "14,8000000,9000000,\n");
  REQUIRE(targets);
  REQUIRE(tracks);
  std::vector<LifetimeBand> b = build_bands(*targets, &*tracks, te);
  REQUIRE(b.size() == 4);
  CHECK(b[0].target_id == 1);
  REQUIRE(b[0].coverage);
  CHECK(b[0].coverage->a == 1'000'000);
  CHECK(b[0].coverage->b == 50'000'000);
  REQUIRE(b[0].primary);
  CHECK(b[0].primary->a == 1'500'000);   // tracks.csv t_create_us, not t_conf_us
  CHECK(b[0].primary->b == 26'000'000);
  CHECK(b[0].primary_id == 10);
  REQUIRE(b[0].others.size() == 1);       // track 13 bound to target 1; track 14 unbound
  CHECK(b[0].others[0].a == 8'000'000);
  CHECK(b[0].f1 == 20'000'000);
  CHECK(b[0].del == 26'000'000);
  CHECK_FALSE(b[0].censor);
  // A coverage interval without its end runs to T_end; a track at the scenario end is no delete.
  REQUIRE(b[1].coverage);
  CHECK(b[1].coverage->b == te);
  CHECK_FALSE(b[1].del);
  CHECK(b[1].censor == te);
  CHECK(b[2].excluded);
  CHECK_FALSE(b[2].coverage);
  CHECK_FALSE(b[2].primary);
  // Clamped to [0, T_end]; without a tracks.csv row the primary span is [t_conf_us, t_del_us).
  REQUIRE(b[3].coverage);
  CHECK(b[3].coverage->a == 0);
  CHECK(b[3].coverage->b == te);
  REQUIRE(b[3].primary);
  CHECK(b[3].primary->a == 7'000'000);
  CHECK(b[3].primary->b == 30'000'000);
  // Without tracks.csv: every primary span from targets.csv.
  b = build_bands(*targets, nullptr, te);
  CHECK(b[0].primary->a == 2'000'000);
  CHECK(b[0].others.empty());
}

TEST_CASE("Band series: step counts of the shown targets (COVERED_TARGETS, TRACKED_TARGETS)", "[gui_results][model][bands]") {
  auto pts = [](const std::vector<SeriesPoint>& p) {
    std::vector<std::pair<Time, std::int64_t>> v;
    for (const SeriesPoint& x : p) v.emplace_back(x.t_us, std::get<std::int64_t>(x.value));
    return v;
  };
  CHECK(pts(count_series({{0, 10}, {5, 15}, {10, 20}})) ==
        std::vector<std::pair<Time, std::int64_t>>{{0, 1}, {5, 2}, {15, 1}, {20, 0}});
  CHECK(pts(count_series({})) == std::vector<std::pair<Time, std::int64_t>>{{0, 0}});
  CHECK(pts(count_series({{3, 3}, {4, 9}})) == std::vector<std::pair<Time, std::int64_t>>{{0, 0}, {4, 1}, {9, 0}});
  std::vector<LifetimeBand> bands(3);
  bands[0].coverage = TimeSpan{0, 10};
  bands[0].primary = TimeSpan{2, 8};
  bands[1].coverage = TimeSpan{5, 20};
  bands[2].coverage = TimeSpan{1, 2};
  const std::vector<std::size_t> shown{0, 1};
  const std::vector<Series> s = band_series(bands, shown);
  REQUIRE(s.size() == 2);
  CHECK(s[0].token == "COVERED_TARGETS");
  CHECK(s[1].token == "TRACKED_TARGETS");
  CHECK(pts(s[0].points) == std::vector<std::pair<Time, std::int64_t>>{{0, 1}, {5, 2}, {10, 1}, {20, 0}});
  CHECK(pts(s[1].points) == std::vector<std::pair<Time, std::int64_t>>{{0, 0}, {2, 1}, {8, 0}});
  CHECK(is_series_token(s[0].token));
  CHECK(is_series_token(s[1].token));
}

TEST_CASE("Band figure time axis and ticks", "[gui_results][model][bands]") {
  const TimeAxis a{120'000'000, 100.0f, 1200.0f};
  CHECK(a.x(0) == 100.0f);
  CHECK(a.x(60'000'000) == 700.0f);
  CHECK(a.x(120'000'000) == 1300.0f);
  CHECK(a.x(-5) == 100.0f);
  CHECK(a.x(500'000'000) == 1300.0f);
  CHECK(a.t_at(700.0f) == 60'000'000);
  CHECK(a.t_at(0.0f) == 0);
  CHECK(a.t_at(5000.0f) == 120'000'000);
  const std::vector<Time> t = time_ticks(120'000'000, 1200.0f, 70.0f);   // 5 s = 50 px < 70; 10 s = 100 px
  REQUIRE(t.size() == 13);
  CHECK(t[1] == 10'000'000);
  CHECK(t.back() == 120'000'000);
  const auto micro_ticks = time_ticks(2'000, 1000.0f, 100.0f);
  REQUIRE(micro_ticks.size() == 11);
  for (std::size_t i = 0; i < micro_ticks.size(); ++i) CHECK(micro_ticks[i] == static_cast<Time>(i) * 200);
  CHECK(time_ticks(0, 1000.0f, 100.0f).empty());
  CHECK(tick_text(12'500'000) == "12.5");
  CHECK(tick_text(120'000'000) == "120");
  CHECK(tick_text(0) == "0");
  CHECK(tick_text(1'000) == "0.001");
}

TEST_CASE("Notes for missing and damaged files; T_end without run.end_us", "[gui_results][model]") {
  grt::SampleOptions o;
  o.tracks = false;
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("model_notes"), o);
  ResultsModel m = load(run);
  CHECK(has_note(m, NoteKind::NO_FILE, "tracks.csv"));
  CHECK(m.tracks() == nullptr);
  CHECK(m.bands().size() == 14);
  grt::write_file(run.dir / "summary.csv", "run,e\n1\n");
  fs::remove(run.dir / "DONE");
  m = load(run);
  CHECK(has_note(m, NoteKind::CSV_FORMAT, "summary.csv"));
  CHECK(has_note(m, NoteKind::NO_DONE, "DONE"));
  CHECK(m.summary() == nullptr);
  CHECK(m.header().status == "OK");   // from manifest run.status without DONE
  // No manifest: the hint (RunStatic T_end) gives the axis; without it the latest end in the files.
  fs::remove(run.dir / "manifest.json");
  m = load(run, 90'000'000);
  CHECK(has_note(m, NoteKind::NO_MANIFEST, "manifest.json"));
  CHECK_FALSE(m.header().has_manifest);
  CHECK(m.t_end() == 90'000'000);
  m = load(run, -1);
  CHECK(m.t_end() == 120'000'000);   // targets.csv t_end_us
  CHECK(note_key(NoteKind::CSV_FORMAT) == "panel.results.note.csv_format");
}

TEST_CASE("Outcome denominators include censored aircraft and exclude unscored aircraft", "[gui_results][model]") {
  auto dir = grt::fresh_dir("report_denominator");
  std::string header = "run,target_id,state,cause,sub,primary_track_id,t_evt_us\n";
  std::string data = header + "1,0,EXCLUDED,NONE,NO_COVERAGE,,\n";
  auto check = [&](int expected) {
    grt::write_file(dir / "targets.csv", data);
    ResultsModel m;
    m.load(load_run_files(dir), -1);
    REQUIRE(m.targets());
    const auto rows = m.targets()->sorted(0, false);
    CHECK(target_rows(*m.targets(), rows, kEvaluatedFilter).size() == expected);
    CHECK(target_rows(*m.targets(), rows, kExcludedFilter).size() == 1);
    CHECK(target_rows(*m.targets(), rows, kFailuresFilter).empty());
    CHECK(m.causes().excluded == 1);
    CHECK(m.causes().n.back() == expected);
  };
  check(0);
  for (int i = 1; i <= 49; ++i) data += "1," + std::to_string(i) + ",CENSORED,NONE,END,,100\n";
  check(49);
}

TEST_CASE("An exact evaluator decision and nearby engine activity have independent identities", "[gui_results][model]") {
  const auto dir = grt::fresh_dir("outcome_evidence");
  auto target = CsvText::parse("run,target_id,state,cause,sub,primary_track_id,t_evt_us\n1,17,FAILED,F0,ACQ,,100\n");
  REQUIRE(target);
  grt::write_file(dir / "eval_events.csv", "run,t_us,t_evt_us,kind,target_id,cause,sub\n"
      "1,101,99,EVAL_FAIL,17,F0,ACQ\n1,102,100,EVAL_FAIL,18,F0,ACQ\n1,103,100,EVAL_FAIL,17,F0,ACQ\n");
  grt::write_file(dir / "events.csv", "run,t_us,event,source,code\n1,99,LOOK_END,ENGINE,\n");
  auto e = read_outcome_evidence(dir, *target, 0, true);
  CHECK(e.evaluation.find("t_us = 103\n") != std::string::npos);
  CHECK(e.evaluation.find("LOOK_END") == std::string::npos);
  CHECK(e.events.empty());
  const auto public_record = read_outcome_evidence(dir, *target, 0, false);
  CHECK(public_record.outcome_matched);
  CHECK(public_record.evaluation.empty());
  grt::write_file(dir / "events.csv", "run,t_us,event,source,code,target_id,track_id,job_id\n"
      "1,99,LOOK_END,ENGINE,,17,42,9\n1,100,CUE,TARGET_SIM,,17,42,9\n1,101,LOOK_END,ENGINE,,-1,-1,-1\n");
  const auto radar = read_outcome_evidence(dir, *target, 0, false);
  CHECK(radar.events.empty());
  CHECK(radar.event_records.empty());
  const auto analyst = read_outcome_evidence(dir, *target, 0, true);
  REQUIRE(analyst.events.size() == 2);
  CHECK(analyst.event_records == std::vector<std::size_t>{1, 2});
  CHECK(analyst.events[0].ends_with("Track 42 · Job 9 · Target 17"));
  grt::write_file(dir / "eval_events.csv", "run,t_us,t_evt_us,kind,target_id,cause,sub\n1,101,99,EVAL_FAIL,17,F0,ACQ\n");
  CHECK(read_outcome_evidence(dir, *target, 0, true).evaluation.empty());
  CHECK_FALSE(read_outcome_evidence(dir, *target, 0, false).outcome_matched);
  const auto undated = CsvText::parse("run,target_id,state,cause,sub,primary_track_id,t_evt_us\n1,17,EXCLUDED,NONE,SHORT,,\n");
  REQUIRE(undated);
  grt::write_file(dir / "eval_events.csv", "run,t_evt_us,kind,target_id,cause,sub\n1,unknown,EVAL_EXCLUDE,17,NONE,SHORT\n");
  CHECK_FALSE(read_outcome_evidence(dir, *undated, 0, false).outcome_matched);
  grt::write_file(dir / "eval_events.csv", "run,t_evt_us,kind,target_id,cause,sub\n1,,EVAL_EXCLUDE,17,NONE,SHORT\n");
  CHECK(read_outcome_evidence(dir, *undated, 0, false).outcome_matched);
}

TEST_CASE("Archived target labels require a matching recorded target or bounded group member", "[gui_results][model]") {
  const auto doc = sim::serial::parse_json(R"({"config":{"resolved":{"target_group":[{"name":"ac","count":9}],"target":[{"id":7,"name":"Solo"}]}}})");
  REQUIRE(doc.ok);
  CHECK(recorded_target(&doc.value, 65544) == "ac-8 (65544)");
  CHECK(recorded_target(&doc.value, 65545) == "65545");
  CHECK(recorded_target(&doc.value, 7) == "Solo (7)");
  CHECK(recorded_target(nullptr, 7) == "7");
}

TEST_CASE("Limitations of this run survive a missing manifest when the saved card is readable", "[gui_results][model]") {
  const auto dir = grt::fresh_dir("card_qualifications");
  std::filesystem::create_directories(dir);
  std::ofstream(dir / "model_card.md") << "- Standard options only: no\n- Class metadata read by: EDF\n";
  const auto rows = run_qualifications(nullptr, dir);
  REQUIRE(rows.size() == 2);
  CHECK(rows[0].second == "No");
  CHECK(rows[1].second == "EDF");
}
