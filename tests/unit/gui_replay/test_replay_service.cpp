// SPDX-License-Identifier: MIT
// ReplayService as the shell's IReplayService (13.3a.2 rows 3, 4, 35 and fill): open, index worker with progress, the
// view model before and after the index, the controls (play, speed list, scrub, jumps), close and cancel, the open
// failure text, the shell state machine around it, and the replay controls drawn headless with Dear ImGui.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <regex>
#include <thread>

#include <imgui.h>
#include <imgui_internal.h>

#include "gui/model/demo_services.hpp"
#include "gui/model/session.hpp"
#include "gui/model/shell_core.hpp"
#include "gui/replay/playback_transport.hpp"
#include "gui/replay/replay_controls_ui.hpp"
#include "gui/replay/replay_service.hpp"
#include "gui/replay/run_files.hpp"
#include "replay_test_util.hpp"

using namespace sim::gui;
using namespace sim::gui::replay;
using namespace replay_test;
using sim::Time;

namespace {

fs::path golden(std::string_view name) {
  const fs::path d = fresh_dir(name);
  FinishSpec spec;
  spec.config_toml = minimal_config(4'000'000);
  spec.scenario_toml = minimal_scenario();
  write_tv_log_004_folder(d, spec);
  return d;
}

ViewModel filled(ReplayService& svc, std::int64_t w) {
  ViewModel vm;
  vm.state = GuiState::REPLAY;
  svc.fill(vm, w);
  return vm;
}

}  // namespace

TEST_CASE("replay resolves equal-time separation warnings to their recorded target pairs", "[gui_replay]") {
  using sim::serial::Value;
  const auto dir = golden("separation_pairs");
  auto csv = read_file(dir / "events.csv");
  const auto start_row_end = csv.find('\n', csv.find('\n') + 1);
  const std::string warning = "7,0,CFG_WARNING,,ENGINE,65543,,,,SCN_MINSEP,W-MINSEP,,,,,,\n";
  csv.insert(start_row_end + 1, warning + warning);
  write_file(dir / "events.csv", csv);
  edit_manifest(dir, [&](Value& manifest) {
    for (auto& file : manifest.find("log")->find("files")->as_array()) {
      if (file.find("path")->as_string() == "events.csv") {
        file.set("sha256_content", Value::string(sha256_hex(csv)));
        file.set("rows", Value::integer(std::count(csv.begin(), csv.end(), '\n') - 1));
        file.set("bytes", Value::integer(static_cast<std::int64_t>(csv.size())));
      }
    }
    Value findings = Value::array();
    for (const auto other : {65536, 65540}) {
      Value finding = Value::object();
      finding.set("severity", Value::string("WARNING"));
      finding.set("code", Value::string("W-MINSEP"));
      finding.set("rule", Value::string("SCN_MINSEP"));
      finding.set("key", Value::string("target[ac-7]"));
      finding.set("message", Value::string("target[ac-7]#65543@145550000: minimum separation violated with target id " +
                                           std::to_string(other)));
      findings.push_back(std::move(finding));
    }
    manifest.set("validation", std::move(findings));
  });
  const Strings en{};
  ReplayService replay(en);
  REQUIRE(replay.open_run(utf8(dir)));
  REQUIRE(replay.wait_ready());
  REQUIRE_FALSE(replay.index()->separation_partner(0));
  CHECK(replay.index()->separation_partner(1) == 65536);
  CHECK(replay.index()->separation_partner(2) == 65540);
  replay.close();
  edit_manifest(dir, [](Value& manifest) { manifest.find("validation")->as_array().pop_back(); });
  REQUIRE(replay.open_run(utf8(dir)));
  REQUIRE(replay.wait_ready());
  CHECK_FALSE(replay.index()->separation_partner(1));
}

TEST_CASE("replay service: open, index, fill, controls, close", "[gui_replay][13.2.15]") {
  Strings en{};
  ReplayService svc(en);
  CHECK(svc.progress().phase == ReplayPhase::CLOSED);
  REQUIRE(svc.open_run(utf8(golden("svc"))));
  CHECK(svc.last_error().empty());
  const ReplayPhase ph = svc.progress().phase;
  CHECK((ph == ReplayPhase::INDEXING || ph == ReplayPhase::READY));
  REQUIRE(svc.wait_ready());
  CHECK(svc.progress().phase == ReplayPhase::READY);
  CHECK(svc.progress().fraction() == 1.0);
  REQUIRE(svc.run_gui() != nullptr);

  ViewModel vm = filled(svc, 0);
  CHECK(vm.source == ViewSource::REPLAY);
  REQUIRE(vm.rs != nullptr);
  CHECK(vm.rs->t_end_us == 4'000'000);
  CHECK(vm.t_disp_us == 0);  // the clock starts at 0, paused
  REQUIRE(vm.stores != nullptr);
  CHECK((*vm.stores)[Ring::LOOK].size() == 1);
  REQUIRE(vm.head != nullptr);
  CHECK(vm.head->run_state == RunState::PAUSED);
  CHECK(vm.head->run_static == vm.rs);
  CHECK(vm.seq == 0);
  REQUIRE(vm.beam != nullptr);

  svc.play(10);
  CHECK(filled(svc, 10 + 1'500'000).t_disp_us == 1'500'000);  // x1
  svc.speed_up(10 + 1'500'000);                                 // x2 from 1.5 s
  CHECK(svc.clock().speed_pm() == 2000);
  CHECK(filled(svc, 10 + 2'000'000).t_disp_us == 2'500'000);
  svc.pause(10 + 2'000'000);
  CHECK(filled(svc, 99'000'000).t_disp_us == 2'500'000);
  svc.speed_down(0);
  CHECK(svc.clock().speed_pm() == 1000);
  svc.set_speed(0, 0);
  svc.seek(0, 0);
  svc.play(0);
  // maximum: one record time per frame; the TV-LOG-004 run has records at 0, 1 s, 2 s, 2.001 s, ..., 4 s
  const Time t1 = filled(svc, 1).t_disp_us;
  const Time t2 = filled(svc, 2).t_disp_us;
  CHECK(t1 > 0);
  CHECK(t2 > t1);
  for (int i = 0; i < 100; ++i) filled(svc, 3 + i);
  CHECK(filled(svc, 200).t_disp_us == 4'000'000);
  CHECK_FALSE(svc.clock().playing());  // stops at T_end

  svc.seek(1'500'000, 300);
  CHECK(svc.jump_prev_event(300));
  CHECK(svc.t_disp(300) == 1'000'000);           // TRACK_INIT at 1 s
  CHECK(svc.jump_next_event(300));
  CHECK(svc.t_disp(300) == 4'000'000);           // SCENARIO_END at 4 s
  CHECK(svc.jump_event_row(2, 300));
  CHECK(svc.t_disp(300) == 1'000'000);
  CHECK(svc.jump_track(1, 300));
  CHECK(svc.event_cursor() == 2);
  CHECK(svc.t_disp(300) == 1'000'000);           // tracks.csv t_create_us
  CHECK_FALSE(svc.jump_target(0, 300));
  vm.truth_shown = true;
  svc.fill(vm, 300);
  CHECK(svc.jump_target(0, 300));
  CHECK(svc.event_cursor() == 1);
  CHECK(svc.t_disp(300) == 0);
  CHECK_FALSE(svc.jump_track(99, 300));

  svc.close();
  CHECK(svc.progress().phase == ReplayPhase::CLOSED);
  CHECK(svc.index() == nullptr);
  vm = filled(svc, 400);
  CHECK(vm.rs == nullptr);
  CHECK(vm.tracks.empty());
}

TEST_CASE("replay service: open failures, the compare refusal, close while indexing", "[gui_replay][REQ-LOG-027]") {
  Strings en{};
  ReplayService svc(en);
  const fs::path d = golden("svc_fail");
  fs::remove(d / "DONE");
  CHECK_FALSE(svc.open_run(utf8(d)));
  CHECK(svc.open_error().reason == OpenFailure::NO_DONE);
  CHECK(svc.last_error() == utf8(d) + "\nThis folder has no DONE file to confirm that the run finished. Choose a finished run folder.");
  CHECK(svc.progress().phase == ReplayPhase::CLOSED);
  CHECK_FALSE(svc.open_pair(utf8(d), utf8(d)));
  CHECK(svc.last_error() == "Open the two runs in the Compare workspace.");
  for (int i = 0; i < 5; ++i) {  // the worker is cancelled and joined
    REQUIRE(svc.open_run(utf8(golden("svc_cancel"))));
    svc.close();
    CHECK(svc.progress().phase == ReplayPhase::CLOSED);
  }
  REQUIRE(svc.open_run(utf8(golden("svc_reopen"))));
  REQUIRE(svc.open_run(utf8(golden("svc_reopen2"))));  // a second open replaces the first
  CHECK(svc.wait_ready());
}

TEST_CASE("replay service in the shell: OPEN_RUN enters REPLAY, the view model comes from replay, CLOSE leaves",
          "[gui_replay][13.3a]") {
  SteadyWallClock clock;
  DemoEditor editor{0};
  FakeLauncher launcher{FakeRunConfig{}};
  Session session;
  const Strings en{};
  ReplayService replay(en);
  ShellCore core(clock, editor, launcher, replay, session);
  core.begin_frame(clock.now_us());
  core.end_frame();
  REQUIRE(core.state() == GuiState::EMPTY);
  UserEventArgs a;
  a.path = utf8(golden("shell"));
  core.set_truth_shown(true);
  a.replay_destination = UserEventArgs::ReplayDestination{2'000'000, {{1}, {0}}};
  core.raise(GuiEvent::OPEN_RUN, a);
  core.begin_frame(clock.now_us());
  core.end_frame();
  REQUIRE(core.state() == GuiState::REPLAY);
  REQUIRE(replay.wait_ready());
  core.begin_frame(clock.now_us());
  CHECK(core.view().source == ViewSource::REPLAY);
  CHECK(core.view().rs != nullptr);
  REQUIRE(core.view().selection != nullptr);
  CHECK(core.view().t_disp_us == 2'000'000);
  CHECK(core.view().selection->has_track(1));
  CHECK(core.view().truth_shown);
  CHECK(core.view().selection->has_target(0));
  core.end_frame();
  UserEventArgs c;
  c.confirm = UserEventArgs::Answer::YES;
  core.raise(GuiEvent::CLOSE, c);
  core.begin_frame(clock.now_us());
  core.end_frame();
  CHECK(core.state() == GuiState::EMPTY);
  CHECK(replay.progress().phase == ReplayPhase::CLOSED);

  UserEventArgs bad;
  bad.path = utf8(fresh_dir("shell_bad"));
  core.raise(GuiEvent::OPEN_RUN, bad);
  core.begin_frame(clock.now_us());
  core.end_frame();
  CHECK(core.state() == GuiState::EMPTY);  // row 3 condition false: the state stays
}

TEST_CASE("replay controls: drawn headless while indexing and when ready", "[gui_replay]") {
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(1280.0f, 760.0f);
  io.DeltaTime = 1.0f / 60.0f;
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.Fonts->AddFontDefault();
  unsigned char* px = nullptr;
  int w = 0, h = 0;
  io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
  Strings str{};
  ReplayService svc(str);
  Selection sel;
  sel.tracks = {1};
  ReplayActions actions;
  std::optional<std::size_t> revealed;
  float controls_bottom = 0;
  actions.includes_event = [](std::size_t r) { return r >= 3; };
  actions.reveal_event = [&](std::size_t row) { revealed = row; };
  const auto frame = [&](std::int64_t wall, const char* activate = nullptr, bool linked = false, float rail_width = 200.f) {
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({linked ? 1200.f : rail_width, 660});
    ImGui::Begin("replay###REPLAY", nullptr, ImGuiWindowFlags_NoSavedSettings);
    ImGui::LogToBuffer(0);
    if (activate && svc.ready()) {
      ImGui::PushID(svc.folder().c_str());
      ImGui::PushID(svc.index()->folder().manifest_hash.c_str());
      ImGui::ActivateItemByID(ImGui::GetID(activate));
      ImGui::PopID();
      ImGui::PopID();
    } else if (activate) ImGui::ActivateItemByID(ImGui::GetID(activate));
    if (linked) {
      draw_linked_transport(svc, str, wall, svc.time_feedback(), 2'000'000, svc.clock().t_end());
    } else {
      draw_replay_controls(svc, str, &sel, wall, 1.0f, actions);
      draw_replay_subject_jump(svc, str, sel, wall);
      draw_replay_scrubber(svc, str, wall);
    }
    controls_bottom = ImGui::GetCursorPosY();
    const std::string painted = ImGui::GetCurrentContext()->LogBuffer.c_str();
    ImGui::LogFinish();
    ImGui::End();
    ImGui::Render();
    return painted;
  };
  frame(0);  // closed: nothing
  REQUIRE(svc.open_run(utf8(golden("ui"))));
  const auto indexing = frame(1);
  CHECK(indexing.find("Indexing the run folder") != indexing.npos);
  CHECK(indexing.find("Time (s)") == indexing.npos);
  REQUIRE(svc.wait_ready());
  ViewModel vm;
  svc.fill(vm, 2);
  const auto paused = frame(3);
  CHECK(paused.find("Replay paused") != paused.npos);
  CHECK(paused.find("Time (s)") != paused.npos);
  CHECK(paused.find("Speed") != paused.npos);
  CHECK(paused.find("Playback") != paused.npos);
  CHECK(paused.find("4 s") != paused.npos);
  CHECK(paused.find("More controls") == paused.npos);
  CHECK(paused.find("Go to track creation") != paused.npos);
  CHECK(paused.find("Go to target appearance") == paused.npos);
  frame(3, "Run information");
  const auto information = frame(3, nullptr, false, 165.f);
  const auto& run_id = svc.index()->run_static().run_rel_path;
  REQUIRE(run_id.find('/') != run_id.npos);
  const auto suffix = run_id.substr(run_id.rfind('/'));
  CHECK(information.find("…" + suffix) != information.npos);
  CHECK(frame(3, nullptr, false, 500.f).find(run_id) != information.npos);
  frame(3, "Run information");
  frame(3);
  const auto before_rejection = controls_bottom;
  REQUIRE_FALSE(svc.seek_seconds("5", 3));
  frame(3);
  CHECK(controls_bottom == before_rejection);
  CHECK(svc.t_disp(3) == 0);
  CHECK(paused.find("Previous") != paused.npos);
  frame(4, "Next");
  frame(5);
  CHECK(revealed == 3);
  CHECK(svc.time_feedback().empty());
  CHECK(svc.event_cursor() == 3);
  CHECK(svc.t_disp(5) == 4'000'000);
  frame(5, "Next");
  frame(5);
  CHECK(revealed == 4);
  frame(5, "Next");
  frame(5);
  CHECK(revealed == 5);
  CHECK_FALSE(svc.adjacent_event(true, 5, actions.includes_event));
  const auto end = frame(6);
  CHECK(end.find("Play from start") != end.npos);
  CHECK(end.find("End of recording") != end.npos);
  CHECK(end.find("Replay paused") == end.npos);
  const auto pair = frame(6, nullptr, true);
  CHECK(pair.find("A 2 s · B 4 s") != pair.npos);
  CHECK(pair.find("End of recording") != pair.npos);
  CHECK(pair.find("Time (s)") != pair.npos);
  frame(7, "###play");
  frame(8);
  CHECK(svc.clock().playing());
  CHECK(frame(9).find("Replay playing") != paused.npos);
  svc.pause(10);
  svc.seek(0, 10);
  sel.tracks.clear();
  sel.targets = {0};
  CHECK(frame(11).find("Go to target appearance") == paused.npos);
  vm.truth_shown = true;
  svc.fill(vm, 12);
  CHECK(frame(12).find("Go to target appearance") != paused.npos);
  CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
  const auto* index = svc.index();
  REQUIRE(index != nullptr);
  CHECK_FALSE(svc.adjacent_event(false, 5));
  CHECK_FALSE(index->track_start(999999));
  CHECK_FALSE(index->target_spawn(999999));
  CHECK(svc.t_disp(5) == 0);
  svc.close();
  actions.choose_folder = [] {};
  REQUIRE_FALSE(svc.open_run(utf8(fresh_dir("ui_refused"))));
  CHECK(frame(13).find("Choose another folder") != paused.npos);
  const auto malformed = golden("ui_failed");
  write_file(malformed / "events.csv", "invalid header\n");
  edit_manifest(malformed, [](auto& manifest) {
    for (auto& file : manifest.find("log")->find("files")->as_array())
      if (file.find("path")->as_string() == "events.csv")
        file.set("sha256_content", sim::serial::Value::string(sha256_hex("invalid header\n")));
  });
  REQUIRE(svc.open_run(utf8(malformed)));
  REQUIRE_FALSE(svc.wait_ready());
  CHECK(frame(14).find("Choose another folder") == paused.npos);
  actions.choose_replacement = [] {};
  const auto failed = frame(15);
  CHECK(failed.find("Choose another folder") < failed.find("Retry"));
  CHECK(failed.find("Retry") < failed.find("Run folder"));
  CHECK(failed.find("Cancel") == failed.npos);
  svc.close();

  const auto damaged = golden("ui_marker");
  const auto original = read_file(damaged / "DONE");
  write_file(damaged / "DONE", "status=OK\n");
  const auto path = utf8(damaged);
  REQUIRE_FALSE(svc.open_run(path));
  CHECK(svc.last_error().find("Open results anyway") == std::string::npos);
  const auto no_report = std::regex_replace(frame(16), std::regex(R"(\s+)"), " ");
  CHECK(no_report.find("this folder may be incomplete") != no_report.npos);
  CHECK(no_report.find("Open results anyway") == no_report.npos);
  CHECK(no_report.find("choose another run folder") != no_report.npos);
  std::string results_source;
  actions.open_results = [&](const std::string& source) { results_source = source; };
  const auto refused = frame(17);
  const auto paragraph = std::regex_replace(refused, std::regex(R"(\s+)"), " ");
  // The displayed Windows path may continue on a new line after a separator.
  std::string native_path = path;
  std::replace(native_path.begin(), native_path.end(), '/', '\\');
  const auto joined = std::regex_replace(refused, std::regex(R"(\\[ \t]*\r?\n[ \t\r\n]*)"), "\\");
  const auto folder_at = joined.find(native_path);
  REQUIRE(folder_at != joined.npos);
  CHECK(joined.find(native_path, folder_at + native_path.size()) == joined.npos);
  CHECK(paragraph.find("this folder may be incomplete") != paragraph.npos);
  CHECK(paragraph.find("Choose Open results anyway to inspect the available results.") != paragraph.npos);
  const std::string cause = "DONE is damaged (expected 3 lines, found 1).";
  const auto cause_at = paragraph.find(cause);
  REQUIRE(cause_at != paragraph.npos);
  CHECK(paragraph.find(cause, cause_at + cause.size()) == paragraph.npos);
  CHECK(cause_at < paragraph.find("Run folder"));
  CHECK(refused.rfind("Choose another folder") < refused.rfind("Open results anyway"));
  CHECK(refused.find("Error details") == refused.npos);
  frame(19, "Open results anyway");
  frame(20);
  CHECK(results_source == path);
  write_file(damaged / "DONE", original);
  actions.retry_open = [&](const std::string& source) { REQUIRE(source == path); REQUIRE(svc.open_run(source)); };
  frame(21, "Retry");
  frame(22);
  REQUIRE(svc.progress().phase == ReplayPhase::INDEXING);
  actions.cancel = [&] { svc.close(); };
  frame(23, "Cancel indexing");
  frame(24);
  CHECK(svc.progress().phase == ReplayPhase::CLOSED);
  CHECK(svc.folder().empty());
  ImGui::DestroyContext();
}

TEST_CASE("event jumps identify the original row across equal times, filters and viewpoint changes", "[gui_replay]") {
  Strings en;
  ReplayService svc(en);
  REQUIRE(svc.open_run(utf8(golden("event_cursor"))));
  REQUIRE(svc.wait_ready());
  auto vm = filled(svc, 0);
  REQUIRE(svc.jump_next_event(0));
  CHECK(svc.event_cursor() == 0);
  CHECK_FALSE(svc.jump_event_row(1, 0));  // aircraft appearance is analyst-only
  CHECK(svc.event_cursor() == 0);
  REQUIRE(svc.jump_next_event(0));
  CHECK(svc.event_cursor() == 2);
  vm.truth_shown = true;
  svc.fill(vm, 0);
  REQUIRE(svc.jump_prev_event(0));
  CHECK(svc.event_cursor() == 1);
  CHECK(svc.t_disp(0) == 0);
  REQUIRE(svc.jump_prev_event(0));
  CHECK(svc.event_cursor() == 0);
  CHECK(svc.t_disp(0) == 0);
  CHECK_FALSE(svc.jump_prev_event(0));
  REQUIRE(svc.jump_next_event(0));
  CHECK(svc.event_cursor() == 1);
  vm.truth_shown = false;
  svc.fill(vm, 0);
  CHECK_FALSE(svc.event_cursor());
  CHECK_FALSE(svc.jump_target(0, 0));
  const auto filtered = [](std::size_t row) { return row == 3 || row == 5; };
  REQUIRE(svc.jump_next_event(0, filtered));
  CHECK(svc.event_cursor() == 3);
  REQUIRE(svc.jump_next_event(0, filtered));
  CHECK(svc.event_cursor() == 5);
  CHECK(svc.t_disp(0) == 4'000'000);
  CHECK_FALSE(svc.jump_next_event(0, filtered));
  REQUIRE(svc.jump_prev_event(0, filtered));
  CHECK(svc.event_cursor() == 3);
  CHECK(svc.t_disp(0) == 4'000'000);
}

TEST_CASE("recording identity, exact seek, restart and nested paused bookmarks", "[gui_replay]") {
  Strings en;
  ReplayService parent(en), child(en);
  const auto a = utf8(golden("parent_recording"));
  const auto b = utf8(golden("child_recording"));
  REQUIRE(parent.open_run(a));
  REQUIRE(parent.wait_ready());
  REQUIRE(parent.seek_seconds("2.000001", 10));
  for (const char* invalid : {"", ".", "-1", "4.000001", "x", "1.2.3", "1.0000001", "1e4", "9223372036854775807"}) {
    CHECK_FALSE(parent.seek_seconds(invalid, 10));
    CHECK(parent.t_disp(10) == 2'000'001);
  }
  CHECK_FALSE(parent.seek_seconds("5", 10));
  CHECK(parent.time_feedback() == "5 s is outside 0–4 s.");
  parent.set_speed(5000, 10);
  CHECK(parent.time_feedback().empty());
  REQUIRE(parent.seek_seconds(".0000010", 10));
  CHECK(parent.t_disp(10) == 1);
  parent.set_speed(2000, 10);
  REQUIRE(parent.jump_event_row(4, 10));
  const auto place = parent.bookmark(10);
  REQUIRE(place);
  CHECK(place->manifest_hash.size() == 64);
  REQUIRE(child.open_run(b));
  REQUIRE(child.wait_ready());
  CHECK_FALSE(child.restore(*place, 11));
  CHECK(filled(child, 11).run_folder == child.folder());
  CHECK(filled(parent, 11).run_folder == parent.folder());
  CHECK(child.folder() != parent.folder());
  child.seek_seconds("4", 12);
  child.toggle(12);
  CHECK(child.t_disp(12) == 0);
  CHECK(filled(child, 4'000'012).t_disp_us == 4'000'000);
  CHECK_FALSE(child.clock().playing());
  child.toggle(4'000'013);
  CHECK(filled(child, 4'000'014).t_disp_us == 1);
  child.close();
  const auto bad = fresh_dir("failed_replacement");
  CHECK_FALSE(parent.open_run(utf8(bad)));
  CHECK(parent.ready());
  CHECK(parent.failed_folder() == utf8(bad));
  CHECK(parent.event_cursor() == 4);
  CHECK(parent.bookmark(12)->folder == place->folder);
  parent.toggle(13);
  REQUIRE(parent.restore(*place, 14));
  CHECK_FALSE(parent.clock().playing());
  CHECK(parent.clock().speed_pm() == 2000);
  CHECK(parent.t_disp(1'000'000) == place->time);
  CHECK(parent.event_cursor() == 4);
}

TEST_CASE("an indexing failure retries the named recording and withholds transport", "[gui_replay]") {
  Strings en;
  ReplayService svc(en);
  const auto path = golden("retry_recording");
  std::string file;
  SECTION("an observation table") { file = "events.csv"; }
  SECTION("a required report table") { file = "quant.csv"; }
  const auto good = read_file(path / file);
  write_file(path / file, "incorrect header\n");
  edit_manifest(path, [&](auto& manifest) {
    for (auto& f : manifest.find("log")->find("files")->as_array())
      if (f.find("path")->as_string() == file)
        f.set("sha256_content", sim::serial::Value::string(sha256_hex("incorrect header\n")));
  });
  REQUIRE(svc.open_run(utf8(path)));
  CHECK_FALSE(svc.wait_ready());
  CHECK(svc.progress().phase == ReplayPhase::FAILED);
  CHECK(svc.last_error().find(file) != std::string::npos);
  CHECK(svc.last_error().find(svc.folder()) != std::string::npos);
  svc.toggle(1);
  CHECK_FALSE(svc.clock().playing());
  CHECK_FALSE(svc.seek_seconds("0", 1));
  write_file(path / file, good);
  CHECK_FALSE(svc.retry());  // the repair must pass the hash check too
  CHECK(svc.open_error().reason == OpenFailure::FILE_HASH);
  edit_manifest(path, [&](auto& manifest) {
    for (auto& f : manifest.find("log")->find("files")->as_array())
      if (f.find("path")->as_string() == file)
        f.set("sha256_content", sim::serial::Value::string(sha256_hex(good)));
  });
  REQUIRE(svc.retry());
  REQUIRE(svc.wait_ready());
  CHECK(svc.last_error().empty());
  CHECK_FALSE(svc.clock().playing());
}

TEST_CASE("recording diagnostics use X while the editable scenario Y remains open", "[gui_replay]") {
  SteadyWallClock clock;
  DemoEditor editor{0};
  FakeLauncher launcher{FakeRunConfig{}};
  Session session;
  Strings en;
  ReplayService recording(en);
  ShellCore core(clock, editor, launcher, recording, session);
  auto frame = [&] { core.begin_frame(clock.now_us()); core.end_frame(); };
  frame();
  UserEventArgs draft;
  draft.path = "editor_Y.toml";
  core.raise(GuiEvent::OPEN_SCENARIO, draft);
  frame();
  const auto editor_id = editor.identity().scenario_id;
  const auto dir = golden("recording_X");
  UserEventArgs source;
  source.path = utf8(dir);
  core.raise(GuiEvent::OPEN_RUN, source);
  frame();
  REQUIRE(core.state() == GuiState::REPLAY);
  REQUIRE(recording.wait_ready());
  frame();
  REQUIRE(core.view().rs);
  CHECK(core.view().rs->scenario_id != editor_id);
  CHECK(core.view().run == nullptr);
  CHECK(fs::equivalent(path_from_utf8(core.view().run_folder), dir));
  const auto& verified = recording.index()->folder();
  CHECK(verified.manifest_hash == sha256_hex(read_file(dir / "manifest.json")));
  CHECK(verified.result_hash == verified.manifest.find("results")->find("result_hash")->as_string());
  CHECK(verified.done_status == "OK");
  CHECK(editor.identity().scenario_id == editor_id);
}

TEST_CASE("indexing gives the reason why this version refuses the saved files", "[gui_replay][index_diagnostic]") {
  Strings en;
  std::string reason, detail, remedy = "run the scenario again.";
  SECTION("a setting") {
    remedy = "correct the setting and run the scenario again.";
    reason = "config.resolved.toml: track_mgmt.init_dwells = 3 is refused: init_dwells > radar.max_dwells_per_look = 2";
    detail = "the saved settings in config.resolved.toml do not pass the input checks of this version because "
             "track_mgmt.init_dwells = 3 is refused: init_dwells > radar.max_dwells_per_look = 2.";
  }
  SECTION("the scenario") {
    reason = "scenario.resolved.toml differs from stage S3 of config.resolved.toml";
    detail = "the saved scenario in scenario.resolved.toml differs from the one that this version makes from "
             "config.resolved.toml.";
  }
  ReplayService svc(en, [&](const RunFolder&, std::string* why) -> std::optional<RunStatic> {
    *why = reason;
    return {};
  });
  REQUIRE(svc.open_run(utf8(golden("refused_saved_files"))));
  REQUIRE_FALSE(svc.wait_ready());
  CHECK(svc.last_error() == svc.failed_folder() + "\nReplay not possible: " + detail +
        " Results can still be opened. To replay, " + remedy);
}

TEST_CASE("collecting an earlier worker keeps a later verification error paired with its folder", "[gui_replay]") {
  Strings en;
  ReplayService svc(en, [](const RunFolder&, std::string* why) -> std::optional<RunStatic> {
    *why = "Recorded inputs could not be indexed.";
    return {};
  });
  REQUIRE(svc.open_run(utf8(golden("earlier_index"))));
  const auto refused = utf8(fresh_dir("later_refusal"));
  REQUIRE_FALSE(svc.open_run(refused));
  REQUIRE_FALSE(svc.wait_ready());
  CHECK(svc.failed_folder() == refused);
  CHECK(svc.last_error() == refused + "\nThis folder has no DONE file to confirm that the run finished. Choose a finished run folder.");
  CHECK(svc.index_failure() == "Replay not possible: the saved settings and scenario in this run folder could not be loaded together. Results can still be opened. To replay, run the scenario again.");
}
