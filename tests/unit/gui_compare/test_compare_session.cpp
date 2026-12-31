// SPDX-License-Identifier: MIT
// The open pair beyond the verdicts: the folder check at L0 / L1 (summary only, CH13 13.2.13 check 1), the time-axis
// comparison (two replay indexes on one clock, 13.2.13 last bullet, 13.2.15), and CompareService as the shell's
// IReplayService (13.3a.2 rows 3, 4, 35; the view model of run A and the pair for the COMPARE screen).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <numeric>
#include <string>
#include <vector>

#include "compare_fixtures.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/model/demo_services.hpp"
#include "gui/model/session.hpp"
#include "gui/model/shell_core.hpp"
#include "gui/panels/compare/compare_folder.hpp"
#include "gui/panels/compare/compare_service.hpp"
#include "gui/panels/compare/compare_session.hpp"
#include "gui/panels/compare/compare_text.hpp"
#include "gui/panels/gantt/gantt_frame.hpp"
#include "gui/panels/gantt/gantt_index.hpp"
#include "gui/replay/run_files.hpp"
#include "gui/replay/run_static_build.hpp"
#include "gui/wall_clock.hpp"

using namespace sim::gui;
using namespace sim::gui::compare;
using ct::Policy;
using ct::RunSpec;
using sim::Time;

namespace {

const sim::serial::JsonSchema& schema() {
  static const std::optional<sim::serial::JsonSchema> s = replay::embedded_manifest_schema();
  REQUIRE(s.has_value());
  return *s;
}

replay_test::FinishSpec level(std::string_view l) {
  replay_test::FinishSpec f;
  f.level = std::string(l);
  return f;
}

}  // namespace

TEST_CASE("A temporary run needs a matching marker, manifest and every listed file", "[gui_compare][staging]") {
  const auto dir = ct::run_folder("cmp_staging_marker", RunSpec{}, level("L1"));
  CompareFolder verified;
  ct::fs::rename(dir / "DONE", dir / "DONE.part");
  REQUIRE_FALSE(check_compare_folder(dir, schema(), verified).ok());
  REQUIRE(check_staging_folder(dir, schema(), verified).ok());
  ct::fs::create_directory(dir / "DONE");
  REQUIRE(check_staging_folder(dir, schema(), verified).ok());
  replay_test::write_file(dir / "summary.csv", "incomplete");
  CHECK(check_staging_folder(dir, schema(), verified).reason == replay::OpenFailure::FILE_HASH);
}

TEST_CASE("compare folder check: L0 and L1 folders open for the summary, the time axis needs L2", "[gui_compare][13.2.13]") {
  const ct::fs::path l1 = ct::run_folder("cmp_level_l1", RunSpec{}, level("L1"));
  const ct::fs::path l3 = ct::run_folder("cmp_level_l3", RunSpec{.policy = Policy::VKB});
  CompareFolder f;
  REQUIRE(check_compare_folder(l1, schema(), f).ok());
  CHECK(f.folder.level == sim::log::LogLevel::L1);
  CHECK_FALSE(f.time_axis);
  CHECK(f.time_axis_block.reason == replay::OpenFailure::LEVEL);
  CHECK(f.folder.csv[sim::core::file_id::kSummary].has_value());
  REQUIRE(check_compare_folder(l3, schema(), f).ok());
  CHECK(f.time_axis);

  CompareSession s(ct::k0());
  REQUIRE(s.open(l3, l1, schema()));
  const CompareReport& r = *s.report();
  CHECK_FALSE(r.time_axis);
  CHECK(r.time_axis_side == Side::B);
  CHECK(s.axis_phase() == AxisPhase::UNAVAILABLE);
  CHECK(r.verdict.crn);
  CHECK_FALSE(r.summary.empty());
  const Strings en{};
  const auto reason = time_axis_text(en, r, s.axis_phase(), Side::A, {});
  CHECK(reason.find("Candidate B: Recording level L1") != reason.npos);
  CHECK(reason.find("L2") != reason.npos);
  CHECK(reason.find("L1") != reason.npos);
  ViewModel shell;
  shell.state = GuiState::COMPARE;
  s.frame(shell, 1000);
  CHECK(s.view(Side::A).rs == nullptr);  // no time axis: no run content

  // L0 too.
  const ct::fs::path l0 = ct::run_folder("cmp_level_l0", RunSpec{}, level("L0"));
  CHECK(s.open(l0, l3, schema()));
  CHECK(s.report()->time_axis_side == Side::A);
  REQUIRE(s.open(l1, l1, schema()));
  const auto both_low = time_axis_text(en, *s.report(), s.axis_phase(), Side::A, {});
  CHECK(both_low.find("Recording level L1 on both sides.") != both_low.npos);
  CHECK(both_low.find("Run A and B again with Recording level L2 or L3") != both_low.npos);
}

TEST_CASE("compare folder check: a folder without summary.csv or with a damaged file is refused", "[gui_compare][13.2.13]") {
  const ct::fs::path d = ct::run_folder("cmp_no_summary", RunSpec{});
  replay_test::edit_manifest(d, [](sim::serial::Value& m) {
    auto& files = m.find("log")->find("files")->as_array();
    std::erase_if(files, [](const sim::serial::Value& e) { return e.find("path")->as_string() == "summary.csv"; });
  });
  CompareFolder f;
  replay::OpenError e = check_compare_folder(d, schema(), f);
  CHECK(e.reason == replay::OpenFailure::FILE_SET);
  CHECK(e.file == "summary.csv");

  const ct::fs::path h = ct::run_folder("cmp_hash", RunSpec{});
  replay_test::flip_byte(h / "looks.csv", 40);
  e = check_compare_folder(h, schema(), f);
  CHECK(e.reason == replay::OpenFailure::FILE_HASH);
  CHECK(e.file == "looks.csv");

  const ct::fs::path m = ct::run_folder("cmp_manifest", RunSpec{});
  replay_test::flip_byte(m / "manifest.json", 10);
  CHECK(check_compare_folder(m, schema(), f).reason == replay::OpenFailure::MANIFEST_HASH);

  // CH12 12.1.3: a 16-digit result_hash is refused (check 1) even with a correct manifest hash.
  const ct::fs::path s = ct::run_folder("cmp_short_hash", RunSpec{});
  const std::string done = replay_test::read_file(s / "DONE");
  replay_test::write_file(s / "DONE", "status=OK\nresult_hash=0123456789abcdef\n" +
                                          done.substr(done.find("manifest_sha256=")));
  CHECK(check_compare_folder(s, schema(), f).reason == replay::OpenFailure::DONE_FORMAT);
}

TEST_CASE("compare folder check: DONE contradicting its authenticated manifest is refused; the head shows the manifest",
          "[gui_compare][13.2.13]") {
  const ct::fs::path a = ct::run_folder("cmp_done_manifest_A", RunSpec{});
  const ct::fs::path b = ct::run_folder("cmp_done_manifest_B", RunSpec{.policy = Policy::VKB});
  CompareSession s(ct::k0());
  REQUIRE(s.open(a, b, schema()));
  const sim::serial::Value manifest_a = ct::json(replay_test::read_file(a / "manifest.json"));
  CHECK(s.report()->runs[0].status == "OK");
  CHECK(s.report()->runs[0].result_hash == manifest_a.find("results")->find("result_hash")->as_string());

  // One lowercase hex digit of DONE's result_hash changed; manifest.json and DONE's manifest_sha256 untouched.
  const std::string done = replay_test::read_file(b / "DONE");
  std::string altered = done;
  const std::size_t digit = done.find("result_hash=") + std::string_view("result_hash=").size();
  altered[digit] = altered[digit] == 'a' ? 'b' : 'a';
  replay_test::write_file(b / "DONE", altered);
  CompareFolder f;
  const replay::OpenError e = check_compare_folder(b, schema(), f);
  CHECK(e.reason == replay::OpenFailure::DONE_MANIFEST);
  CHECK(e.file == "DONE");
  CHECK(e.detail == "/results/result_hash");
  CHECK_FALSE(s.open(a, b, schema()));
  REQUIRE(s.refusals().size() == 1);
  CHECK(s.refusals()[0].kind == RefusalKind::FOLDER);
  CHECK(s.refusals()[0].side == Side::B);
  const Strings en{};
  CHECK(refusal_text(en, s.refusals()[0]) ==
        std::string("Folder B: ") + en.tr("replay.error.done_manifest"));
}

TEST_CASE("compare folder check (5): a resolved file without its config.files entry blocks only the time axis",
          "[gui_compare][13.2.13]") {
  // CH12 12.11.4: summary comparison needs checks (1) - (4); check (5) applies to the time-axis comparison.
  const ct::fs::path d = ct::run_folder("cmp_no_config_entry", RunSpec{});
  replay_test::edit_manifest(d, [](sim::serial::Value& m) {
    auto& files = m.find("config")->find("files")->as_array();
    std::erase_if(files, [](const sim::serial::Value& e) {
      return e.find("path")->as_string() == "scenario.resolved.toml";
    });
  });
  CompareFolder f;
  REQUIRE(check_compare_folder(d, schema(), f).ok());
  CHECK_FALSE(f.time_axis);
  CHECK(f.time_axis_block.reason == replay::OpenFailure::CONFIG_FILE);
  CHECK(f.time_axis_block.file == "scenario.resolved.toml");
}

TEST_CASE("compare time axis: two replays at one display time", "[gui_compare][13.2.13][13.2.15]") {
  const ct::fs::path a = ct::run_folder("cmp_axis_A", RunSpec{.policy = Policy::EDF});
  const ct::fs::path b = ct::run_folder("cmp_axis_B", RunSpec{.policy = Policy::VKB});
  CompareSession s(ct::k0());
  REQUIRE(s.open(a, b, schema()));
  const AxisPhase p = s.axis_phase();
  CHECK((p == AxisPhase::INDEXING || p == AxisPhase::READY));
  REQUIRE(s.wait_ready());
  CHECK(s.axis_phase() == AxisPhase::READY);
  CHECK(s.axis_progress() == 1.0);
  REQUIRE(s.run_gui() != nullptr);
  CHECK(s.clock().t_end() == 4'000'000);

  Selection sel;
  sel.tracks = {1};
  GuiParams gui;
  ViewModel shell;
  shell.state = GuiState::COMPARE;
  shell.selection = &sel;
  shell.gui = &gui;
  shell.truth_shown = true;
  s.frame(shell, 0);
  for (const Side side : {Side::A, Side::B}) {
    const ViewModel& v = s.view(side);
    CHECK(v.source == ViewSource::REPLAY);
    REQUIRE(v.rs != nullptr);
    CHECK(v.t_disp_us == 0);
    REQUIRE(v.selection != nullptr);
    CHECK(v.selection != &sel);
    CHECK(v.selection->tracks.empty());
    CHECK(v.gui == &v.rs->gui);
    CHECK(v.truth_shown);
    REQUIRE(v.stores != nullptr);
    CHECK((*v.stores)[Ring::LOOK].size() == 1);
    REQUIRE(v.head != nullptr);
    CHECK(v.head->run_state == RunState::PAUSED);
  }
  CHECK(s.view(Side::A).rs != s.view(Side::B).rs);  // two indexes
  s.select(Side::A, {1}, {7});
  s.select(Side::B, {1, 2}, {8});
  CHECK(s.view(Side::A).selection->tracks.empty());  // No recorded counterpart at the playback cursor.
  CHECK(s.view(Side::B).selection->targets == std::vector<std::int64_t>{8});
  CHECK(s.view(Side::A).run_folder == replay_test::utf8(a));
  CHECK(s.view(Side::B).run_folder == replay_test::utf8(b));
  shell.truth_shown = false;
  s.frame(shell, 1);
  CHECK(s.view(Side::B).selection->tracks.size() == 2);
  CHECK(s.view(Side::A).selection->targets.empty());
  CHECK(s.view(Side::B).selection->targets.empty());

  s.seek(1'500'000, 10);
  s.toggle(10);  // play at x1
  s.frame(shell, 10 + 500'000);
  CHECK(s.view(Side::A).t_disp_us == 2'000'000);
  CHECK(s.view(Side::B).t_disp_us == 2'000'000);
  CHECK(s.view(Side::A).tracks.size() == s.view(Side::B).tracks.size());
  s.frame(shell, 10 + 9'000'000);
  CHECK(s.view(Side::A).t_disp_us == 4'000'000);  // stops at T_end
  CHECK_FALSE(s.clock().playing());

  s.set_speed(0, 0);  // maximum: the next record time of either run per frame
  s.seek(0, 0);
  s.toggle(0);
  s.frame(shell, 1);
  const Time t1 = s.view(Side::A).t_disp_us;
  CHECK(t1 > 0);
  CHECK(t1 <= 1'000'000);

  s.close();
  CHECK_FALSE(s.is_open());
  CHECK(s.axis_phase() == AxisPhase::UNAVAILABLE);
}

TEST_CASE("Both views of a comparison count the look that runs at the display time once", "[gui_compare]") {
  CompareSession s(ct::k0());
  REQUIRE(s.open(ct::run_folder("cmp_once_A", RunSpec{.policy = Policy::EDF}),
                 ct::run_folder("cmp_once_B", RunSpec{.policy = Policy::VKB}), schema()));
  REQUIRE(s.wait_ready());
  s.frame(ViewModel{}, 0);
  const Cell* look = (*s.view(Side::A).stores)[Ring::LOOK].row(0);
  const Time start = cell_as_int(look[display::column_index(Ring::LOOK, "start_us")]);
  const Time end = cell_as_int(look[display::column_index(Ring::LOOK, "end_us")]);
  REQUIRE(end - start >= 4);
  for (const Time t : {start + 1, (start + end) / 2, end - 1, end}) {
    INFO("t = " << t);
    s.seek(t, 0);
    s.frame(ViewModel{}, 0);
    for (const Side side : {Side::A, Side::B}) {
      const ViewModel& v = s.view(side);
      REQUIRE(v.t_disp_us == t);
      CHECK(v.beam->has_running == (t < end));
      gantt::TimelineIndex index;
      index.update(*v.stores, v.rs);
      const auto totals = gantt::interval_totals(index, v, {start, t});
      CHECK(std::accumulate(totals.lanes.begin(), totals.lanes.end(), Time{0}) == t - start);
      CHECK(totals.idle == 0);
    }
  }
}

TEST_CASE("Two recordings of looks.csv version 1.0 play on one clock", "[gui_compare]") {
  // The header of version 1.0 has no dwell_us column, and both places of the manifest name the version.
  const auto old_recording = [](std::string_view name, Policy policy) {
    const ct::fs::path d = ct::run_folder(name, RunSpec{.policy = policy});
    const std::string looks = replay::read_whole_file(d / "looks.csv").value();
    std::string cut;
    for (std::size_t pos = 0; pos < looks.size();) {
      const std::size_t lf = looks.find('\n', pos);
      cut += looks.substr(pos, looks.rfind(',', lf) - pos) + "\n";
      pos = lf + 1;
    }
    ct::replace_log_file(d, "looks.csv", cut);
    replay_test::edit_manifest(d, [](sim::serial::Value& m) {
      m.find("schemas")->find("csv")->set("looks", sim::serial::Value::string("1.0"));
      for (sim::serial::Value& f : m.find("log")->find("files")->as_array())
        if (f.find("path")->as_string() == "looks.csv") f.set("schema", sim::serial::Value::string("1.0"));
    });
    return d;
  };
  CompareSession s(ct::k0());
  REQUIRE(s.open(old_recording("cmp_looks_1_0_A", Policy::EDF), old_recording("cmp_looks_1_0_B", Policy::VKB), schema()));
  s.wait_ready();
  REQUIRE(s.axis_error() == "");
  REQUIRE(s.axis_phase() == AxisPhase::READY);
  s.frame(ViewModel{}, 0);
  for (const Side side : {Side::A, Side::B}) {
    const Cell* look = (*s.view(side).stores)[Ring::LOOK].row(0);
    CHECK(cell_as_int(look[display::column_index(Ring::LOOK, "dwell_us")]) == 1'000);   // radar.dwell_time_us of the run
  }
}

TEST_CASE("Linked playback holds the shorter recording at its end", "[gui_compare]") {
  replay_test::FinishSpec longer;
  longer.config_toml = replay_test::minimal_config(6'000'000);
  const auto a = ct::run_folder("cmp_shorter", RunSpec{});
  const auto b = ct::run_folder("cmp_longer", RunSpec{}, longer);
  CompareSession session(ct::k0());
  REQUIRE(session.open(a, b, schema()));
  REQUIRE(session.wait_ready());
  session.toggle(0);
  session.frame(ViewModel{}, 5'000'000);
  CHECK(session.view(Side::A).t_disp_us == 4'000'000);
  CHECK(session.view(Side::B).t_disp_us == 5'000'000);
  CHECK(session.view(Side::A).head->run_state == RunState::PAUSED);
  CHECK(session.view(Side::B).head->run_state == RunState::RUNNING);
}

TEST_CASE("A throwing comparison reader reports the side and allows a retry", "[gui_compare]") {
  const auto a = ct::run_folder("cmp_retry_a", RunSpec{});
  const auto b = ct::run_folder("cmp_retry_b", RunSpec{});
  bool fail = true;
  CompareSession session(ct::k0(), [&](const replay::RunFolder& f, std::string*) -> std::optional<RunStatic> {
    if (fail && f.dir == b) throw 1;
    return replay::run_static_without_models(replay::run_identity(f.manifest),
        sim::serial::parse_toml(f.config_toml).root, sim::serial::parse_toml(f.scenario_toml).root);
  });
  REQUIRE(session.open(a, b, schema()));
  CHECK_FALSE(session.wait_ready());
  CHECK(session.axis_phase() == AxisPhase::FAILED);
  CHECK(session.axis_error_side() == Side::B);
  CHECK_FALSE(session.axis_error().empty());
  fail = false;
  REQUIRE(session.open(a, b, schema()));
  REQUIRE(session.wait_ready());
  CHECK(session.axis_phase() == AxisPhase::READY);
  CHECK(session.axis_error().empty());
}

TEST_CASE("An indexing failure identifies the side and preserves numerical and aircraft reports", "[gui_compare]") {
  const auto a = ct::run_folder("cmp_good_index", RunSpec{});
  const auto b = ct::run_folder("cmp_failed_index", RunSpec{});
  ct::replace_log_file(b, "looks.csv", "unreadable replay rows\n");
  CompareSession session(ct::k0());
  REQUIRE(session.open(a, b, schema()));
  CHECK_FALSE(session.wait_ready());
  CHECK(session.axis_phase() == AxisPhase::FAILED);
  CHECK(session.axis_error_side() == Side::B);
  CHECK_FALSE(session.axis_error().empty());
  REQUIRE(session.report());
  CHECK_FALSE(session.report()->summary.empty());
  CHECK(session.report()->verdict.crn);
}

TEST_CASE("compare service: one run or a pair through the shell's IReplayService", "[gui_compare][13.3a]") {
  const Strings en{};
  CompareService svc(en);
  const ct::fs::path a = ct::run_folder("cmp_svc_A", RunSpec{.policy = Policy::EDF});
  const ct::fs::path b = ct::run_folder("cmp_svc_B", RunSpec{.policy = Policy::QRAM});

  // One run: the replay service of gui_replay.
  REQUIRE(svc.open_run(replay_test::utf8(a)));
  CHECK_FALSE(svc.pair_mode());
  REQUIRE(svc.replay().wait_ready());
  ViewModel vm;
  svc.fill(vm, 0);
  CHECK(vm.rs != nullptr);
  CHECK(vm.compare == nullptr);
  CHECK(vm.replay == &svc.replay());  // the shell's replay controls drive it
  CHECK(svc.run_gui() != nullptr);

  // A pair: run A's view model, with the pair for the COMPARE screen (ViewModel::compare).
  REQUIRE(svc.open_pair(replay_test::utf8(a), replay_test::utf8(b)));
  CHECK(svc.pair_mode());
  CHECK(svc.last_error().empty());
  CHECK(svc.replay().progress().phase == replay::ReplayPhase::CLOSED);
  REQUIRE(svc.pair().wait_ready());
  ViewModel shell;
  svc.fill(shell, 5);
  CHECK(shell.source == ViewSource::REPLAY);
  REQUIRE(shell.rs != nullptr);
  CHECK(shell.rs == svc.pair().view(Side::A).rs);
  CHECK(shell.compare == &svc.pair());
  CHECK(svc.run_gui() != nullptr);
  CHECK(svc.pair().report()->verdict.policy_only);

  svc.close();
  ViewModel after;
  svc.fill(after, 6);
  CHECK(after.compare == nullptr);
  CHECK_FALSE(svc.pair().is_open());

  // A refused pair: the reasons as last_error, nothing open.
  CHECK_FALSE(svc.open_pair(replay_test::utf8(a), replay_test::utf8(replay_test::fresh_dir("cmp_svc_empty"))));
  CHECK(svc.last_error().starts_with("Cannot compare these runs\nFolder B: This folder has no DONE file"));
}

TEST_CASE("compare service in the shell: OPEN_PAIR enters COMPARE, CLOSE leaves, a refused pair keeps the state", "[gui_compare][13.3a]") {
  SteadyWallClock clock;
  DemoEditor editor{0};
  FakeLauncher launcher{FakeRunConfig{}};
  Session session;
  const Strings en{};
  CompareService svc(en);
  ShellCore core(clock, editor, launcher, svc, session);
  core.begin_frame(clock.now_us());
  core.end_frame();
  REQUIRE(core.state() == GuiState::EMPTY);

  UserEventArgs bad;
  bad.path = replay_test::utf8(ct::run_folder("cmp_shell_A0", RunSpec{}));
  bad.path2 = replay_test::utf8(ct::run_folder("cmp_shell_B0", RunSpec{}, [] {
    replay_test::FinishSpec f;
    f.run_index = 8;
    return f;
  }()));
  core.raise(GuiEvent::OPEN_PAIR, bad);
  core.begin_frame(clock.now_us());
  core.end_frame();
  CHECK(core.state() == GuiState::EMPTY);  // row 4 condition false

  UserEventArgs a;
  a.path = replay_test::utf8(ct::run_folder("cmp_shell_A", RunSpec{.policy = Policy::EDF}));
  a.path2 = replay_test::utf8(ct::run_folder("cmp_shell_B", RunSpec{.policy = Policy::WB}));
  core.raise(GuiEvent::OPEN_PAIR, a);
  core.begin_frame(clock.now_us());
  core.end_frame();
  REQUIRE(core.state() == GuiState::COMPARE);
  const std::vector<ScreenId> open = core.take_open_requests();
  CHECK(std::find(open.begin(), open.end(), ScreenId::COMPARE) != open.end());
  REQUIRE(svc.pair().wait_ready());
  core.begin_frame(clock.now_us());
  CHECK(core.view().compare == &svc.pair());
  CHECK(core.view().run_folder == a.path);  // ViewModel::run_folder in COMPARE: folder A
  CHECK(core.view().rs != nullptr);
  CHECK(core.view().selection != nullptr);
  core.end_frame();

  UserEventArgs c;
  c.confirm = UserEventArgs::Answer::YES;
  core.raise(GuiEvent::CLOSE, c);
  core.begin_frame(clock.now_us());
  core.end_frame();
  CHECK(core.state() == GuiState::EMPTY);
  CHECK_FALSE(svc.pair().is_open());
}

TEST_CASE("COMPARE head: two folders of one configuration under two output roots show the part that differs",
          "[gui_compare][13.2.13]") {
  replay_test::fresh_dir("cmp_heads");
  const ct::fs::path a = ct::run_folder("cmp_heads/root_a", RunSpec{});
  const ct::fs::path b = ct::run_folder("cmp_heads/root_b", RunSpec{});
  CompareSession s;
  REQUIRE(s.open(a, b, schema()));
  CHECK(s.report()->runs[0].folder == "root_a");
  CHECK(s.report()->runs[1].folder == "root_b");
  CHECK(s.report()->runs[0].folder_path == replay_test::utf8(a));
}

TEST_CASE("Candidate replacement preserves the open investigation until both folders pass", "[gui_compare]") {
  const Strings en;
  CompareService svc(en);
  const auto a = replay_test::utf8(ct::run_folder("replacement_A", RunSpec{}));
  const auto b = replay_test::utf8(ct::run_folder("replacement_B", RunSpec{.policy = Policy::WB}));
  REQUIRE(svc.open_pair(a,b));
  REQUIRE(svc.pair().wait_ready());
  svc.pair().seek(1'000'000,0);
  svc.pair().select(Side::B,{7},{});
  auto* original = svc.pair().report();
  CHECK_FALSE(svc.stage_replacement(a, a + "/absent").empty());
  CHECK_FALSE(svc.stage_replacement(b, a).empty());
  REQUIRE(svc.stage_replacement(b, a, false).empty());  // File > Compare can choose a new A as well as B.
  CHECK(svc.pair().report() == original);
  CHECK(svc.pair().t_disp(0) == 1'000'000);
  REQUIRE(svc.stage_replacement(a,a).empty());
  CHECK(svc.pair().report() == original);
  svc.close();
  REQUIRE(svc.open_pair(a,a));
  CHECK(svc.pair().report()->same_folder);
}

TEST_CASE("The guided repair identifies the canonical folder and the verified baseline run", "[gui_compare]") {
  const auto folder = ct::run_folder("guided_baseline_identity", RunSpec{.policy = Policy::QRAM});
  const auto alias = folder.parent_path() / "." / folder.filename();
  const Strings strings;
  CompareService service(strings);
  const auto baseline = service.read_baseline(replay_test::utf8(alias));
  REQUIRE(baseline);
  CHECK(baseline->folder == replay_test::utf8(ct::fs::canonical(folder)));
  CompareFolder checked;
  REQUIRE(check_compare_folder(folder, schema(), checked).ok());
  const auto head = run_head(checked.folder);
  CHECK(head.policy_name == "QRAM+EDF");  // One component owns both L1 and L3 in this legacy manifest.
  CHECK(baseline->identity.scenario_id == head.scenario_id);
  CHECK(baseline->identity.policy_name == head.policy_name);
  CHECK(std::to_string(baseline->identity.master_seed) == head.master_seed);
  CHECK(baseline->identity.run_index == head.run_index);
  CHECK(baseline->manifest_hash == checked.manifest_hash);
}

TEST_CASE("A baseline made from a resolved file keeps this file as its input", "[gui_compare]") {
  const auto folder = ct::run_folder("baseline_from_resolved", RunSpec{});
  const std::string input_digest(64, 'a');
  std::string written_digest;
  replay_test::edit_manifest(folder, [&](sim::serial::Value& m) {
    auto& files = m.find("config")->find("files")->as_array();
    const auto written = std::find_if(files.begin(), files.end(), [](const auto& f) {
      return f.find("path")->as_string() == "config.resolved.toml";
    });
    REQUIRE(written != files.end());
    written_digest = written->find("sha256")->as_string();
    auto input = *written;
    input.set("sha256", sim::serial::Value::string(input_digest));
    files.insert(files.begin(), input);
  });
  const Strings strings;
  CompareService service(strings);
  const auto baseline = service.read_baseline(replay_test::utf8(folder));
  REQUIRE(baseline);
  int found = 0;
  for (const auto& [name, digest] : baseline->inputs) {
    if (name != "config.resolved.toml") continue;
    ++found;
    CHECK(digest == input_digest);
    CHECK(digest != written_digest);
  }
  CHECK(found == 1);
}

TEST_CASE("A malformed table identifies its side and leaves the independent report usable", "[gui_compare]") {
  const auto a = ct::run_folder("broken_targets_A",RunSpec{});
  const auto b = ct::run_folder("broken_targets_B",RunSpec{});
  ct::replace_log_file(b,"targets.csv","bad,header\n");
  CompareSession s(ct::k0());
  REQUIRE(s.open(a,b,schema()));
  const auto& report = *s.report();
  CHECK(report.target_error.find("targets.csv") != std::string::npos);
  CHECK(report.target_error.find("B") != std::string::npos);
  CHECK(report.summary_error.empty());
  CHECK_FALSE(report.summary.empty());
}
