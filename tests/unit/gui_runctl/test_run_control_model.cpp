// SPDX-License-Identifier: MIT
// The headless RUN-CONTROL model (CH13 13.2.4): the control table in every state of 13.3a, the intents each control
// sends through ShellActions, the seed / run-index / output-root boxes, the twelve speed steps, the engine-speed and
// wall-clock meters, and the screen texts with their exact copy strings (13.4.4) in English.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "gui/model/display_text.hpp"
#include "gui/panels/runctl/run_control_model.hpp"

using namespace sim::gui;
using namespace sim::gui::runctl;
using Catch::Matchers::WithinAbs;

namespace {

constexpr const char* kHcfg = "d7b8592f5c02e474d98880beb348a048c1bf896facc082dd6f78368ab73e993e";
constexpr const char* kHash = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

struct Recorder final : ShellActions {
  std::vector<std::pair<GuiEvent, UserEventArgs>> raised;
  std::vector<std::int64_t> speeds;
  std::vector<std::string> copies;
  void raise(GuiEvent e, const UserEventArgs& a) override { raised.emplace_back(e, a); }
  void set_speed(std::int64_t s) override { speeds.push_back(s); }
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<sim::TrackId>, std::vector<std::int64_t>) override {}
  void open_screen(ScreenId) override {}
  void copy_text(std::string t) override { copies.push_back(std::move(t)); }
};

RunControlFacts ready_facts() {
  RunControlFacts f;
  f.state = GuiState::READY;
  f.scenario_id = "SCN-FAKE-DEMO";
  f.master_seed = 20261023;
  f.run_index = 0;
  f.out_root = "out";
  return f;
}

SnapshotHeader header(std::uint64_t seq, sim::Time t_us, std::int64_t wall_us, RunState rs = RunState::RUNNING) {
  SnapshotHeader h;
  h.seq = seq;
  h.boundary = seq == 1 ? Boundary::START : Boundary::INSTANT;
  h.t_us = t_us;
  h.wall_us = wall_us;
  h.run_state = rs;
  return h;
}

const Row* find_row(const ScreenText& t, Field f) {
  for (const Section* s : {&t.run, &t.progress, &t.lag, &t.snapshots, &t.result}) {
    for (const Row& r : s->rows) {
      if (r.field == f) return &r;
    }
  }
  return nullptr;
}

constexpr std::array<GuiState, 12> kStates{GuiState::EMPTY,    GuiState::EDIT,       GuiState::READY,
                                           GuiState::STARTING, GuiState::RUNNING,    GuiState::PAUSED,
                                           GuiState::STEPPING, GuiState::FINALIZING, GuiState::FINISHED,
                                           GuiState::ABORTED,  GuiState::REPLAY,     GuiState::COMPARE};

}  // namespace

TEST_CASE("13.2.4 control table: every control in every state of 13.3a", "[gui_runctl][control]") {
  // Expected states where each control may change, by state index (kStates order). Pause / Resume also ends a step
  // (row 21, STEPPING); Step selected track also needs one selected track (13.3.6).
  struct Expect {
    Control c;
    std::array<bool, 12> on;
  };
  //                                   EMP    EDIT   READY  START  RUN    PAUSE  STEP   FINAL  FIN    ABORT  REPL   COMP
  const std::array<Expect, 11> table{{
      {Control::SEED,                {false, true,  true,  false, false, false, false, false, false, false, false, false}},
      {Control::RUN_INDEX,           {false, true,  true,  false, false, false, false, false, false, false, false, false}},
      {Control::OUT_ROOT,            {true,  true,  true,  false, false, false, false, false, true,  true,  false, false}},
      {Control::START,               {false, false, true,  false, false, false, false, false, false, false, false, false}},
      {Control::PAUSE_RESUME,        {false, false, false, false, true,  true,  true,  false, false, false, false, false}},
      {Control::STEP_LOOK,           {false, false, false, false, false, true,  false, false, false, false, false, false}},
      {Control::STEP_TRACK_LOOK,     {false, false, false, false, false, true,  false, false, false, false, false, false}},
      {Control::STEP_SELECTED_TRACK, {false, false, false, false, false, true,  false, false, false, false, false, false}},
      {Control::STEP_EVENT,          {false, false, false, false, false, true,  false, false, false, false, false, false}},
      {Control::STOP,                {false, false, false, false, true,  true,  true,  false, false, false, false, false}},
      {Control::SPEED,               {true,  true,  true,  true,  true,  true,  true,  true,  true,  true,  true,  true}},
  }};
  RunControlFacts f = ready_facts();
  f.n_selected = 1;
  f.selected_track = 12;
  for (std::size_t i = 0; i < kStates.size(); ++i) {
    f.state = kStates[i];
    for (const Expect& e : table) {
      INFO("state " << to_token(f.state) << ", control " << static_cast<int>(e.c));
      CHECK(control_enabled(e.c, f) == e.on[i]);
    }
  }
  // Step selected track needs exactly one selected track.
  f.state = GuiState::PAUSED;
  f.n_selected = 0;
  CHECK_FALSE(control_enabled(Control::STEP_SELECTED_TRACK, f));
  f.n_selected = 2;
  CHECK_FALSE(control_enabled(Control::STEP_SELECTED_TRACK, f));
  CHECK(control_enabled(Control::STEP_LOOK, f));
  // The boxes need an open scenario.
  f = ready_facts();
  f.scenario_id.clear();
  CHECK_FALSE(control_enabled(Control::SEED, f));
  CHECK(control_enabled(Control::OUT_ROOT, f));
}

TEST_CASE("buttons raise the 13.3a.2 user events with their arguments", "[gui_runctl][control]") {
  RunControlFacts f = ready_facts();
  auto in = press(Control::START, f);
  REQUIRE(in);
  CHECK(in->kind == Intent::Kind::RAISE);
  CHECK(in->event == GuiEvent::START);
  CHECK(in->args.choice == UserEventArgs::StartChoice::NONE);  // same as F5 and Run > Start
  CHECK_FALSE(press(Control::STOP, f));
  CHECK_FALSE(press(Control::SEED, f));  // not a button

  f.state = GuiState::RUNNING;
  CHECK(press(Control::PAUSE_RESUME, f)->event == GuiEvent::PAUSE);
  in = press(Control::STOP, f);
  REQUIRE(in);
  CHECK(in->event == GuiEvent::STOP);
  CHECK(in->args.confirm == UserEventArgs::Answer::ASK);  // 13.3.7: the shell asks first
  f.state = GuiState::STEPPING;
  CHECK(press(Control::PAUSE_RESUME, f)->event == GuiEvent::PAUSE);  // row 21

  f.state = GuiState::PAUSED;
  f.n_selected = 1;
  f.selected_track = 42;
  CHECK(press(Control::PAUSE_RESUME, f)->event == GuiEvent::RESUME);
  in = press(Control::STEP_LOOK, f);
  CHECK(in->event == GuiEvent::STEP_LOOK);
  CHECK(in->args.filter == StepFilter::ANY);
  in = press(Control::STEP_TRACK_LOOK, f);
  CHECK(in->args.filter == StepFilter::TRACK);
  in = press(Control::STEP_SELECTED_TRACK, f);
  CHECK(in->args.filter == StepFilter::TRACK_ID);
  CHECK(in->args.track == 42);
  CHECK(press(Control::STEP_EVENT, f)->event == GuiEvent::STEP_EVENT);

  Recorder rec;
  apply(*press(Control::STEP_SELECTED_TRACK, f), rec);
  apply(*choose_speed(10000, f), rec);
  apply(*copy(kHash), rec);
  REQUIRE(rec.raised.size() == 1);
  CHECK(rec.raised[0].first == GuiEvent::STEP_LOOK);
  CHECK(rec.raised[0].second.track == 42);
  CHECK(rec.speeds == std::vector<std::int64_t>{10000});
  CHECK(rec.copies == std::vector<std::string>{kHash});
  CHECK_FALSE(copy(""));
}

TEST_CASE("seed and run-index boxes: EDIT_VALUE without dirty, range and syntax checks (13.2.4)",
          "[gui_runctl][box]") {
  RunControlFacts f = ready_facts();
  auto in = edit_box(Control::SEED, 7, f);
  REQUIRE(in);
  CHECK(in->event == GuiEvent::EDIT_VALUE);
  CHECK(in->args.field == UserEventArgs::RunField::SEED);  // the editor sets no dirty flag for it (13.3a.4)
  CHECK(in->args.value == 7);
  CHECK(in->args.key.empty());  // not an edit of the file value run.master_seed
  in = edit_box(Control::RUN_INDEX, 3, f);
  REQUIRE(in);
  CHECK(in->args.field == UserEventArgs::RunField::RUN_INDEX);
  CHECK_FALSE(edit_box(Control::SEED, 20261023, f));  // unchanged
  CHECK_FALSE(edit_box(Control::START, 1, f));
  f.state = GuiState::RUNNING;  // REQ-GUI-006: no seed change while a run exists
  CHECK_FALSE(edit_box(Control::SEED, 7, f));

  CHECK(commit_seed("0").ok);
  CHECK(commit_seed("9223372036854775807").value == kSeedMax);
  CHECK(commit_seed("-1").error_key == "runctl.error.seed_range");
  CHECK(commit_seed("9223372036854775808").error_key == "display.input.out_of_range");
  CHECK(commit_seed("").error_key == "display.input.empty");
  CHECK(commit_seed(" 1").error_key == "display.input.syntax");
  CHECK_FALSE(commit_seed("1.5").ok);
  CHECK(commit_run_index("4294967295").value == kRunIndexMax);
  CHECK(commit_run_index("00007").value == 7);
  CHECK(commit_run_index("4294967296").error_key == "runctl.error.run_index_range");
  CHECK(commit_run_index("-1").error_key == "runctl.error.run_index_range");
  CHECK(commit_run_index("99999999999999999999").error_key == "runctl.error.run_index_range");
  CHECK(commit_run_index("x").error_key == "display.input.syntax");
  CHECK(commit_out_root("").error_key == "runctl.error.out_root_empty");
  CHECK(commit_out_root("D:/runs").ok);
  const Strings en{};
  for (const char* k : {"runctl.error.seed_range", "runctl.error.run_index_range", "runctl.error.out_root_empty"}) {
    CHECK(std::string(en.tr(k)) != k);
  }
}

TEST_CASE("13.2.4 speed list: twelve steps, labels, off-list speeds", "[gui_runctl][speed]") {
  const Strings en{};
  const std::array<std::string, 12> labels{"\xC3\x97" "0.1", "\xC3\x97" "0.2", "\xC3\x97" "0.5", "\xC3\x97" "1",
                                           "\xC3\x97" "2",   "\xC3\x97" "5",   "\xC3\x97" "10",  "\xC3\x97" "20",
                                           "\xC3\x97" "50",  "\xC3\x97" "100", "\xC3\x97" "1000", "Maximum"};
  for (std::size_t i = 0; i < kSpeedSteps.size(); ++i) {
    CHECK(speed_index(kSpeedSteps[i]) == i);
    CHECK(speed_label(kSpeedSteps[i], en) == labels[i]);
  }
  CHECK_FALSE(speed_index(750));
  CHECK(speed_label(750, en) == "\xC3\x97" "0.75");  // GuiParams::pacing_speed_permille = 750 shows as its own factor
  RunControlFacts f = ready_facts();
  f.speed_pm = 1000;
  CHECK_FALSE(choose_speed(1000, f));  // already set
  CHECK_FALSE(choose_speed(750, f));   // not a step of the list
  for (GuiState s : kStates) {         // the speed may change in every state (13.3.1)
    f.state = s;
    CHECK(choose_speed(0, f).has_value());
  }
}

TEST_CASE("engine speed of the last second from snapshot headers", "[gui_runctl][meter]") {
  EngineRateMeter m;
  CHECK_FALSE(m.rate());
  m.add(1, -1, 0);  // the START header: no instant processed yet
  m.add(2, 0, 0);
  CHECK_FALSE(m.rate());
  // x10 for 3 s, one header every 100 ms
  std::uint64_t seq = 2;
  sim::Time t = 0;
  std::int64_t w = 0;
  for (int i = 0; i < 30; ++i) {
    w += 100'000;
    t += 1'000'000;
    m.add(++seq, t, w);
    if (w < EngineRateMeter::kWindowUs) CHECK_FALSE(m.rate());
  }
  REQUIRE(m.rate());
  CHECK_THAT(*m.rate(), WithinAbs(10.0, 1e-12));
  CHECK(m.size() == 11);  // the base (exactly 1 s older) and ten newer samples
  // x1 from here: after one more second only x1 samples are in the window
  for (int i = 0; i < 5; ++i) {
    w += 100'000;
    t += 100'000;
    m.add(++seq, t, w);
  }
  CHECK_THAT(*m.rate(), WithinAbs((5 * 1.0 + 5 * 10.0) / 10.0, 1e-12));  // half a second of each
  for (int i = 0; i < 5; ++i) {
    w += 100'000;
    t += 100'000;
    m.add(++seq, t, w);
  }
  CHECK_THAT(*m.rate(), WithinAbs(1.0, 1e-12));
  m.add(seq, t + 5, w + 5);  // same seq: ignored
  CHECK_THAT(*m.rate(), WithinAbs(1.0, 1e-12));
  m.reset();
  CHECK_FALSE(m.rate());
}

TEST_CASE("wall time elapsed and the run boundary of the screen's memory", "[gui_runctl][meter]") {
  RunStatic rs1, rs2;
  RunClock c;
  RunControlFacts f = ready_facts();
  f.source = ViewSource::LIVE;
  f.state = GuiState::RUNNING;
  SnapshotHeader h1 = header(1, -1, 5'000'000);
  f.head = &h1;
  CHECK_FALSE(c.elapsed_us(f));
  c.observe(&rs1, &h1);
  f.wall_us = 7'500'000;
  CHECK(c.elapsed_us(f) == 2'500'000);  // up to this frame while the engine works
  SnapshotHeader end = header(40, 9'000'000, 8'000'000, RunState::FINALIZING);
  end.boundary = Boundary::END;
  c.observe(&rs1, &end);
  f.head = &end;
  f.state = GuiState::FINISHED;
  f.wall_us = 60'000'000;
  CHECK(c.elapsed_us(f) == 3'000'000);  // frozen at the END snapshot
  // a new run (new RunStatic, START header) starts the clock again
  SnapshotHeader h2 = header(3, 1000, 70'000'000);
  c.observe(&rs2, &h2);
  f.head = &h2;
  f.state = GuiState::RUNNING;
  f.wall_us = 70'250'000;
  CHECK(c.elapsed_us(f) == 250'000);
  f.source = ViewSource::REPLAY;  // replay has no wall clock of the run
  CHECK_FALSE(c.elapsed_us(f));

  CHECK_FALSE(progress_fraction(5, 0));
  CHECK(progress_fraction(-1, 1000) == 0.0);
  CHECK(progress_fraction(250, 1000) == 0.25);
  CHECK(progress_fraction(2000, 1000) == 1.0);
}

TEST_CASE("screen text: identity, the computed run folder and its unknown part", "[gui_runctl][text][REQ-GUI-023]") {
  const Strings en{};
  RunClock clock;
  RunControlFacts f = ready_facts();
  ScreenText t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::STATE)->text == "Ready");
  CHECK(exact_of(t, Field::STATE) == "READY");
  CHECK(find_row(t, Field::SEED)->text == "20261023");
  CHECK(find_row(t, Field::RUN_INDEX)->exact == "0");
  CHECK(find_row(t, Field::OUT_ROOT)->text == "out");
  // without H_cfg the h<hex12> part is shown as "?" and the folder cannot be copied
  const Row* folder = find_row(t, Field::RUN_FOLDER);
  CHECK(folder->text == "out/h????????????/SCN-FAKE-DEMO/s20261023-r00000");
  CHECK(folder->exact.empty());
  CHECK(t.folder_note.has_value());
  RunControlFacts missing_seed = f;
  missing_seed.master_seed = -1;
  const ScreenText incomplete = screen_text(missing_seed, clock, en);
  CHECK(find_row(incomplete, Field::SEED)->text.empty());
  CHECK(find_row(incomplete, Field::RUN_FOLDER)->text.empty());
  REQUIRE(edit_box(Control::SEED, 0, missing_seed));
  CHECK(control_tip(Control::SEED, f, en) ==  // the 13.2.4 bullets while the boxes can change
        "Seed and run number select the random inputs of this run. A change is checked again before Start run.");
  CHECK(find_row(t, Field::SPEED)->text == "\xC3\x97" "1");
  CHECK(find_row(t, Field::SPEED)->exact == "1000");
  CHECK(t.progress.rows.empty());
  CHECK(t.result.rows.empty());
  CHECK(t.empty_result == "No finished run yet.");
  // with H_cfg: EQ-13-006 exactly, copyable
  f.config_hash = kHcfg;
  f.master_seed = 1;
  f.run_index = 3;
  f.scenario_id = "SCN-OTHER";
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::RUN_FOLDER)->text == "out/hd7b8592f5c02/SCN-OTHER/s1-r00003");
  CHECK(exact_of(t, Field::RUN_FOLDER) == "out/hd7b8592f5c02/SCN-OTHER/s1-r00003");
  CHECK_FALSE(t.folder_note.has_value());
  // no scenario
  f = RunControlFacts{};
  f.out_root = "out";
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::RUN_FOLDER)->muted);
  CHECK(find_row(t, Field::RUN_FOLDER)->text == "No scenario is open.");
  CHECK(find_row(t, Field::SEED)->text.empty());
  CHECK(control_tip(Control::SEED, f, en) == "Seed and run number can be changed only before the run starts.");
  // the existing-folder question names the folder that collided (other root of that Start included)
  f = ready_facts();
  f.config_hash = kHcfg;
  f.folder_question = true;
  t = screen_text(f, clock, en);
  CHECK(*t.question == "This run folder already exists: out/hd7b8592f5c02/SCN-FAKE-DEMO/s20261023-r00000");
  f.question_choice = UserEventArgs::StartChoice::OTHER_ROOT;
  f.question_root = "D:/other";
  t = screen_text(f, clock, en);
  CHECK(*t.question == "This run folder already exists: D:/other/hd7b8592f5c02/SCN-FAKE-DEMO/s20261023-r00000");
  f.question_root = "D:\\other";  // a Windows root: the whole folder in its separator
  t = screen_text(f, clock, en);
  CHECK(*t.question == "This run folder already exists: D:\\other\\hd7b8592f5c02\\SCN-FAKE-DEMO\\s20261023-r00000");
  // a root joined from a '/' path and a '\' part (the form the run launcher gets from a CMake path): no mixed text
  f = ready_facts();
  f.config_hash = kHcfg;
  f.out_root = "C:/runs\\gui_out";
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::RUN_FOLDER)->text == "C:\\runs\\gui_out\\hd7b8592f5c02\\SCN-FAKE-DEMO\\s20261023-r00000");
  CHECK(exact_of(t, Field::RUN_FOLDER) == "C:\\runs\\gui_out\\hd7b8592f5c02\\SCN-FAKE-DEMO\\s20261023-r00000");
}

TEST_CASE("screen text of a live run: progress, lag, snapshots with exact copies (13.4.4)", "[gui_runctl][text]") {
  const Strings en{};
  RunStatic rs;
  RunClock clock;
  SnapshotHeader h0 = header(1, -1, 1'000'000);
  clock.observe(&rs, &h0);
  SnapshotHeader h = header(120, 12'345'678, 2'200'000);
  h.lag_w_us = 1931;
  h.drop_us = 0;
  clock.observe(&rs, &h);
  RunControlFacts f = ready_facts();
  f.state = GuiState::RUNNING;
  f.source = ViewSource::LIVE;
  f.head = &h;
  f.t_disp_us = 12'345'678;
  f.t_end_us = 120'000'000;
  f.wall_us = 2'234'567;
  f.consumed = 118;
  f.missed = 3;
  const ScreenText t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::T_DISP)->text == "12.346 s");
  CHECK(exact_of(t, Field::T_DISP) == "12345678");  // time: integer us
  CHECK(find_row(t, Field::T_END)->text == "120.000 s");
  CHECK(find_row(t, Field::WALL)->text == "1.235 s");
  CHECK(exact_of(t, Field::WALL) == "1234567");
  const Row* rate = find_row(t, Field::ENGINE_SPEED);  // (12 345 678 - 0) / (2 200 000 - 1 000 000): one sample is t < 0
  REQUIRE(rate == nullptr);  // only one sample with t >= 0 so far
  CHECK(find_row(t, Field::LAG)->text == "0.002 s");
  CHECK(exact_of(t, Field::LAG) == "1931");  // duration: integer us
  CHECK(find_row(t, Field::DROP)->text == "0.000 s");
  CHECK(find_row(t, Field::PUBLISHED)->text == "120");
  CHECK(find_row(t, Field::CONSUMED)->text == "118");
  CHECK(find_row(t, Field::MISSED)->text == "3");
  REQUIRE(t.fraction);
  CHECK_THAT(*t.fraction, WithinAbs(12'345'678.0 / 120'000'000.0, 1e-15));
  CHECK(control_tip(Control::RUN_INDEX, f, en) == "Seed and run number can be changed only before the run starts.");  // locked

  // a second header gives an engine speed; display-only: marked, not copied
  SnapshotHeader h2 = header(121, 22'345'678, 3'200'000);
  clock.observe(&rs, &h2);
  f.head = &h2;
  ScreenText t2 = screen_text(f, clock, en);
  REQUIRE(find_row(t2, Field::ENGINE_SPEED) != nullptr);
  CHECK(find_row(t2, Field::ENGINE_SPEED)->text == "×10");
  CHECK(exact_of(t2, Field::ENGINE_SPEED).empty());
  // a duration shorter than a millisecond keeps its microseconds
  SnapshotHeader hs = h2;
  hs.lag_w_us = 400;
  hs.drop_us = 25;
  f.head = &hs;
  t2 = screen_text(f, clock, en);
  CHECK(find_row(t2, Field::LAG)->text == "0.0004 s");
  CHECK(find_row(t2, Field::DROP)->text == "0.000025 s");
  // a paused engine processes nothing
  SnapshotHeader hp = h2;
  hp.run_state = RunState::PAUSED;
  f.head = &hp;
  f.state = GuiState::PAUSED;
  t2 = screen_text(f, clock, en);
  CHECK(find_row(t2, Field::ENGINE_SPEED)->text == "×0");
}

TEST_CASE("screen text of the result: status, 64-digit hash, rerun verdict, run.stop", "[gui_runctl][text][REQ-GUI-040]") {
  const Strings en{};
  RunClock clock;
  RunControlFacts f = ready_facts();
  f.state = GuiState::FINISHED;
  f.result = ResultFacts{RunStatus::OK, RejectRule::NONE, kHash, "SCN-FAKE-DEMO/s20261023-r00000"};
  ScreenText t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::STATUS)->text == "OK");
  CHECK(find_row(t, Field::HASH)->text == kHash);  // 64 digits on this screen (13.2.4), copied whole
  CHECK(exact_of(t, Field::HASH) == kHash);
  CHECK(exact_of(t, Field::RESULT_RUN) == "SCN-FAKE-DEMO/s20261023-r00000");
  CHECK(find_row(t, Field::RERUN_VERDICT) == nullptr);

  // RERUN_SAME: running, then same / different with both hashes (13.3a.2, REQ-GUI-040)
  f.rerun = RerunVerdict{kHash, {}, false};
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::RERUN_VERDICT)->text == "Running again");
  CHECK(exact_of(t, Field::RERUN_OLD) == kHash);
  f.rerun = RerunVerdict{kHash, kHash, true};
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::RERUN_VERDICT)->text == "Same");
  CHECK(exact_of(t, Field::RERUN_VERDICT) == "same");
  CHECK(exact_of(t, Field::RERUN_NEW) == kHash);
  const std::string other(64, 'f');
  f.result->hash_hex = other;
  f.rerun = RerunVerdict{kHash, other, true};
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::RERUN_VERDICT)->text == "Different results");
  CHECK(exact_of(t, Field::RERUN_OLD) == kHash);
  CHECK(exact_of(t, Field::RERUN_NEW) == other);
  f.result->hash_hex = kHash;  // a later run is on screen: the old verdict is not its verdict
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::RERUN_VERDICT) == nullptr);

  // REJECTED without a folder (START_FOLDER_EXISTS): no hash
  f.rerun.reset();
  f.result = ResultFacts{RunStatus::REJECTED, RejectRule::OUTPUT_EXISTS, std::string(64, '0'), ""};
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::STATUS)->text == "REJECTED (OUTPUT_EXISTS)");
  CHECK(exact_of(t, Field::STATUS) == "REJECTED");
  CHECK(find_row(t, Field::RESULT_RUN)->text == "No run folder");
  CHECK(find_row(t, Field::HASH) == nullptr);

  // ABORTED: run.stop of the END snapshot (13.3a.1)
  SnapshotHeader end = header(77, 4'000'000, 9'000'000, RunState::FINALIZING);
  end.stop = StopInfo{3'999'000, std::nullopt, "STOP_USER", "STOP_USER: step=-1"};
  f.state = GuiState::ABORTED;
  f.source = ViewSource::LIVE;
  f.head = &end;
  f.result = ResultFacts{RunStatus::ABORT_USER, RejectRule::NONE, kHash, "SCN-FAKE-DEMO/s20261023-r00000"};
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::STOP)->text == "3.999 s, STOP_USER: step=-1");  // the message carries the rule
  CHECK(exact_of(t, Field::STOP) == "STOP_USER: step=-1");
  end.stop = StopInfo{-1, std::string("E-PLG"), "PLG_THROW", "plug-in init threw"};
  t = screen_text(f, clock, en);
  CHECK(find_row(t, Field::STOP)->text == "before the first instant, E-PLG PLG_THROW: plug-in init threw");
  CHECK(find_row(t, Field::ENGINE_SPEED) == nullptr);  // FINALIZING header: no engine speed
}

TEST_CASE("button labels, keys of 13.3.6 and tooltips; button flow", "[gui_runctl][text]") {
  const Strings en{};
  RunControlFacts f = ready_facts();
  f.state = GuiState::PAUSED;
  CHECK(control_label(Control::PAUSE_RESUME, f, en) == "Resume");
  f.state = GuiState::RUNNING;
  CHECK(control_label(Control::PAUSE_RESUME, f, en) == "Pause");
  CHECK(control_label(Control::STEP_SELECTED_TRACK, f, en) == "Next observation for selected track");
  f.n_selected = 1;
  f.selected_track = 12;
  CHECK(control_label(Control::STEP_SELECTED_TRACK, f, en) == "Next observation for track 12");
  CHECK(control_key(Control::START) == "F5");
  CHECK(control_key(Control::PAUSE_RESUME) == "Space, Pause");
  CHECK(control_key(Control::STEP_LOOK) == ".");
  CHECK(control_key(Control::STEP_TRACK_LOOK) == "Ctrl+.");
  CHECK(control_key(Control::STEP_SELECTED_TRACK) == "Ctrl+Shift+.");
  CHECK(control_key(Control::STEP_EVENT) == "Shift+.");
  CHECK(control_key(Control::STOP) == "Shift+F5");
  CHECK(control_key(Control::SEED).empty());
  CHECK(control_tip(Control::START, f, en) == "Key: F5");
  f.n_selected = 0;
  CHECK(control_tip(Control::STEP_SELECTED_TRACK, f, en) == "Key: Ctrl+Shift+.\nSelect exactly one track first.");
  CHECK(control_tip(Control::SEED, f, en) == "Seed and run number can be changed only before the run starts.");

  CHECK(fits_on_line(100.0f, 8.0f, 92.0f, 200.0f));
  CHECK_FALSE(fits_on_line(100.0f, 8.0f, 92.5f, 200.0f));
}
