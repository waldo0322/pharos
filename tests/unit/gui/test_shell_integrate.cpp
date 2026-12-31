// SPDX-License-Identifier: MIT
// The shell exposes the run folder, output root and RUN-CONTROL facts in the view model, including the demo services
// flag in ViewModel::run. These tests cover session.out_root for Start and the existing-folder question, seek_time,
// the replay clock behind the status-bar speed, the 13.3.1 apply moment of a replayed run, the comment question
// before SAVE, and the wedge list of 13.2.5.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "gui/app/shell_ui.hpp"
#include "gui/app/workspaces/workspace.hpp"
#include "gui/model/demo_services.hpp"
#include "gui/model/run_info.hpp"
#include "gui/model/shell_core.hpp"

using namespace sim::gui;

namespace {

using Choice = UserEventArgs::StartChoice;
using Answer = UserEventArgs::Answer;

// The fake launcher with a run folder in the outcome and the start requests kept.
class FolderLauncher final : public IRunLauncher {
 public:
  explicit FolderLauncher(FakeRunConfig c) : fake_(std::move(c)) {}
  EngineSession::RunFn make_run(const StartRequest& req) override {
    requests.push_back(req);
    EngineSession::RunFn fn = fake_.make_run(req);
    const std::string folder = req.out_root + "/h0123456789ab/SCN-FAKE-DEMO/run" + std::to_string(requests.size());
    return [fn, folder](EngineChannels& ch) {
      RunOutcome o = fn(ch);
      if (!o.result.run_id.empty()) o.run_folder = folder;
      return o;
    };
  }
  std::vector<StartRequest> requests;

 private:
  FakeLauncher fake_;
};

// A replay service that opens any folder and records the clock calls.
class RecordingReplay final : public IReplayService {
 public:
  bool open_run(const std::string& folder) override {
    if (refuse) return false;
    opened = folder;
    return true;
  }
  bool open_pair(const std::string& a, const std::string&) override {
    opened = a;
    return true;
  }
  std::string last_error() const override { return "refused for the test"; }
  void close() override { closed = true; }
  void fill(ViewModel& vm, std::int64_t) override { vm.source = ViewSource::REPLAY; }
  const GuiParams* run_gui() const override { return ready ? &gui : nullptr; }
  void set_speed(std::int64_t s_pm, std::int64_t) override { speed = s_pm; }
  void seek(sim::Time t, std::int64_t) override { seeks.push_back(t); }
  void toggle(std::int64_t) override { ++toggles; }

  std::string opened;
  bool refuse = false;
  bool closed = false;
  bool ready = false;
  GuiParams gui;
  std::int64_t speed = -1;
  std::vector<sim::Time> seeks;
  int toggles = 0;
};

// The demo editor, answering the comment question of 13.3.7 for its first save.
class CommentedEditor final : public IEditorService {
 public:
  explicit CommentedEditor(std::int64_t debounce) : demo_(debounce) {}
  bool open(const std::string& path) override { return demo_.open(path); }
  bool prepare_open(const std::string& path) override { return demo_.prepare_open(path); }
  std::vector<std::string> open_messages() const override { return demo_.open_messages(); }
  void create(const UserEventArgs& a) override { demo_.create(a); }
  void edit(const UserEventArgs& a) override { demo_.edit(a); }
  SaveCheck check_save(const UserEventArgs& a) const override { return demo_.check_save(a); }
  void save(const UserEventArgs& a) override {
    ++saves;
    demo_.save(a);
  }
  bool hashes_match() const override { return demo_.hashes_match(); }
  void record_h_in() override { demo_.record_h_in(); }
  void restart_validation() override { demo_.restart_validation(); }
  bool has_unsaved_edits() const override { return demo_.has_unsaved_edits(); }
  void close() override {
    demo_.close();
    messages.clear();
    preview_data.reset();
  }
  bool can_next_seed() const override { return demo_.can_next_seed(); }
  bool can_next_run() const override { return demo_.can_next_run(); }
  void next_seed() override { demo_.next_seed(); }
  void next_run() override { demo_.next_run(); }
  void poll(std::int64_t w, std::vector<SystemEvent>& out) override { demo_.poll(w, out); }
  const GuiParams* validated_gui() const override { return demo_.validated_gui(); }
  ScenarioIdentity identity() const override { return demo_.identity(); }
  std::string file_path() const override { return demo_.file_path(); }
  StartRequest start_request(Choice c, const std::string& root) const override { return demo_.start_request(c, root); }
  std::shared_ptr<const PreviewData> preview() const override { return preview_data; }
  std::span<const ValidationMessage> validation_messages() const override { return messages; }
  bool comment_question_due(const UserEventArgs&) const override { return !answered; }
  void answer_comment_question() override { answered = true; }

  DemoEditor demo_;
  bool answered = false;
  int saves = 0;
  std::shared_ptr<PreviewData> preview_data;
  std::vector<ValidationMessage> messages{{"W-HIGHLOAD", "CFG_HIGHLOAD", "registry", "-", "-", "load above 1"}};
};

template <class Editor, class Replay>
struct Rig {
  SteadyWallClock clock;
  Editor editor{0};
  FolderLauncher launcher{[] {
    FakeRunConfig c;
    c.n_targets = 3;
    c.t_end_us = 2'000'000;
    return c;
  }()};
  Replay replay;
  Session session;
  std::unique_ptr<ShellCore> core;

  Rig() { core = std::make_unique<ShellCore>(clock, editor, launcher, replay, session); }
  void frame() {
    core->begin_frame(clock.now_us());
    core->end_frame();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  bool until(const std::function<bool()>& cond, int limit = 20000) {
    for (int i = 0; i < limit; ++i) {
      frame();
      if (cond()) return true;
    }
    return false;
  }
  bool until_state(GuiState s) { return until([&] { return core->state() == s; }); }
  void open_ready() {
    UserEventArgs a;
    a.path = "demo/a.toml";
    core->raise(GuiEvent::OPEN_SCENARIO, a);
    REQUIRE(until_state(GuiState::READY));
  }
  void run_to_finished() {
    core->set_speed(0);
    core->raise(GuiEvent::START, {});
    REQUIRE(until_state(GuiState::FINISHED));
  }
};

using DemoRig = Rig<DemoEditor, RecordingReplay>;

}  // namespace

TEST_CASE("Nested retained map requests keep their wedge storage", "[gui_shell][integrate]") {
  DemoRig r;
  r.open_ready();
  REQUIRE(r.core->set_out_root("workspace_layout_test/retained_maps"));
  r.run_to_finished();
  const auto* outcome = r.core->session().outcome();
  REQUIRE(outcome);
  const auto folder = std::filesystem::path(outcome->run_folder);
  std::filesystem::create_directories(folder);
  std::ofstream(folder / "manifest.json") << R"({"results":{"result_hash":")"
      << result_hash_hex(outcome->result) << R"("}})";
  UserEventArgs pair;
  pair.path = outcome->run_folder;
  pair.path2 = "candidate";
  r.core->raise(GuiEvent::OPEN_PAIR, pair);
  REQUIRE(r.until_state(GuiState::COMPARE));
  r.frame();

  std::unique_ptr<ImGuiContext, decltype(&ImGui::DestroyContext)> context(ImGui::CreateContext(), ImGui::DestroyContext);
  ImGui::GetIO().IniFilename = nullptr;
  ShellUi ui(*r.core, nullptr, true, false);
  ui.open_side(Evidence::Baseline, Workspace::Run, false);
  const auto outer = ui.frame();
  REQUIRE_FALSE(outer.view.wedges.empty());
  const auto address = reinterpret_cast<std::uintptr_t>(outer.view.wedges.data());
  const auto inner = ui.frame();
  REQUIRE(inner.view.wedges.size() == outer.view.wedges.size());
  REQUIRE(reinterpret_cast<std::uintptr_t>(inner.view.wedges.data()) != address);
  CHECK(outer.view.wedges.back().t_us == inner.view.wedges.back().t_us);
}

TEST_CASE("ViewModel: run folder in FINISHED, out_root, the RUN-CONTROL facts", "[gui_shell][integrate]") {
  DemoRig r;
  r.frame();
  REQUIRE(r.core->view().run != nullptr);
  CHECK(r.core->view().out_root == "out");
  CHECK(r.core->view().run_folder.empty());
  CHECK(r.core->view().run->out_root == "out");
  r.open_ready();
  CHECK(r.core->view().run->identity.scenario_id == "SCN-FAKE-DEMO");
  r.run_to_finished();
  const ViewModel& vm = r.core->view();
  CHECK(vm.run_folder == "out/h0123456789ab/SCN-FAKE-DEMO/run1");
  REQUIRE(vm.run->outcome != nullptr);
  CHECK(vm.run->outcome->result.status == RunStatus::OK);
  CHECK(vm.run->consumed > 0);
  CHECK(vm.run->speed_pm == 0);
  CHECK_FALSE(vm.run->stand_in_services);

  r.core->raise(GuiEvent::BACK_TO_EDIT, {});
  REQUIRE(r.until_state(GuiState::READY));
  CHECK(r.core->view().run_folder.empty());  // only FINISHED, ABORTED, REPLAY and COMPARE name a run folder
}

// A screen changes session.out_root while a frame is drawn (RUN-CONTROL, the existing-folder question) and later code
// of the same frame reads the view model, so the view keeps the text it was built with.
TEST_CASE("ViewModel::out_root stays readable when the session value changes", "[gui_shell][integrate]") {
  DemoRig r;
  r.open_ready();
  const std::string before(r.core->view().out_root);
  REQUIRE_FALSE(before.empty());
  CHECK(before == r.core->session_file().out_root);
  REQUIRE(r.core->view().out_root.data() != r.core->session_file().out_root.data());
  const std::string changed = "D:/an/output/root/longer/than/the/small/string/buffer";
  REQUIRE(r.core->set_out_root(changed));
  CHECK(r.core->view().out_root == before);  // until the next build_view()
  r.frame();
  CHECK(r.core->view().out_root == changed);
}

TEST_CASE("session.out_root: set_out_root in the 13.3.1 states, the root of every Start and of the other-root answer",
          "[gui_shell][integrate][13.2.4]") {
  DemoRig r;
  r.open_ready();
  CHECK(r.core->set_out_root("D:/runs"));
  CHECK(r.core->take_session_changed());
  CHECK_FALSE(r.core->take_session_changed());
  CHECK_FALSE(r.core->set_out_root(""));
  r.run_to_finished();
  REQUIRE(r.launcher.requests.size() == 1);
  CHECK(r.launcher.requests[0].out_root == "D:/runs");  // the session's root, not the editor's copy
  CHECK(r.core->view().run_folder.starts_with("D:/runs/"));

  r.core->raise(GuiEvent::BACK_TO_EDIT, {});
  REQUIRE(r.until_state(GuiState::READY));
  CHECK(r.core->set_out_root("E:/second"));
  r.core->set_speed(1000);
  r.core->raise(GuiEvent::START, {});
  REQUIRE(r.until_state(GuiState::RUNNING));
  CHECK(r.launcher.requests.back().out_root == "E:/second");
  CHECK_FALSE(r.core->set_out_root("E:/x"));  // not while a run exists
  CHECK(r.core->session_file().out_root == "E:/second");
  UserEventArgs stop;
  stop.confirm = Answer::YES;
  r.core->raise(GuiEvent::STOP, stop);
  REQUIRE(r.until_state(GuiState::ABORTED));

  // The same (M, rho) in the same root: the folder exists (the fake reports OUTPUT_EXISTS); the other root becomes
  // session.out_root and the Start goes there.
  r.core->raise(GuiEvent::BACK_TO_EDIT, {});
  REQUIRE(r.until_state(GuiState::READY));
  r.core->raise(GuiEvent::START, {});
  REQUIRE(r.until([&] { return r.core->dialog().has_value(); }));
  REQUIRE(r.core->dialog()->kind == DialogKind::OVERWRITE);
  r.frame();
  CHECK(r.core->view().run->folder_question);
  r.core->answer_dialog(true, Choice::OTHER_ROOT, "F:/other");
  CHECK(r.core->session_file().out_root == "F:/other");
  CHECK(r.core->take_session_changed());
  REQUIRE(r.until_state(GuiState::RUNNING));
  CHECK(r.launcher.requests.back().out_root == "F:/other");
}

TEST_CASE("A jump in one run does not move the timeline of the next run", "[gui_shell][integrate]") {
  DemoRig r;
  r.open_ready();
  r.run_to_finished();
  r.core->seek_time(1'500'000);
  r.frame();
  REQUIRE(r.core->view().seek_us == 1'500'000);
  r.core->raise(GuiEvent::RERUN_SAME, {});
  REQUIRE(r.until([&] { return r.core->dialog().has_value(); }));
  r.core->answer_dialog(true, Choice::OTHER_ROOT, "F:/other");
  REQUIRE(r.until_state(GuiState::FINISHED));
  r.frame();
  CHECK(r.core->view().seek_us < 0);
}

TEST_CASE("seek_time: the view model carries the request; in REPLAY the replay clock moves", "[gui_shell][integrate]") {
  DemoRig r;
  r.frame();
  const std::uint64_t e0 = r.core->view().seek_epoch;
  r.core->seek_time(1'500'000);
  r.frame();
  CHECK(r.core->view().seek_epoch == e0 + 1);
  CHECK(r.core->view().seek_us == 1'500'000);
  CHECK(r.replay.seeks.empty());

  UserEventArgs open;
  open.path = "D:/runs/run_a";
  r.core->raise(GuiEvent::OPEN_RUN, open);
  REQUIRE(r.until_state(GuiState::REPLAY));
  r.frame();  // the view model of the first frame in REPLAY
  CHECK(r.core->view().run_folder == "D:/runs/run_a");
  r.core->seek_time(700'000);
  REQUIRE(r.replay.seeks.size() == 1);
  CHECK(r.replay.seeks[0] == 700'000);
  r.core->set_speed(5000);  // the status-bar speed is the replay clock's
  CHECK(r.replay.speed == 5000);
  r.core->replay_service().toggle(0);
  CHECK(r.replay.toggles == 1);
}

TEST_CASE("An editor validation completed during replay is delivered when Setup resumes", "[gui_shell]") {
  DemoRig r;
  UserEventArgs scenario;
  scenario.path = "saved.toml";
  UserEventArgs recording;
  recording.path = "recorded";
  r.core->raise(GuiEvent::OPEN_SCENARIO, scenario);
  r.core->raise(GuiEvent::OPEN_RUN, recording);
  r.frame();
  REQUIRE(r.core->state() == GuiState::REPLAY);
  r.frame();
  r.core->raise(GuiEvent::CLOSE, {});
  r.frame();
  REQUIRE(r.until_state(GuiState::READY));
}

TEST_CASE("Comparison setup keeps a queued close at the end of the frame", "[gui_shell][integrate]") {
  DemoRig r;
  r.open_ready();
  r.run_to_finished();
  r.core->begin_frame(r.clock.now_us());
  r.core->raise(GuiEvent::CLOSE, {});
  r.core->change_policy_for_comparison();
  REQUIRE(r.core->session().snapshot());
  CHECK(r.core->state() == GuiState::FINISHED);
  r.core->end_frame();
  CHECK(r.core->state() == GuiState::EMPTY);
}

TEST_CASE("13.3.1: OPEN_RUN applies the run's display constants once the replay index is ready; a refused open says why",
          "[gui_shell][integrate][13.3.1]") {
  DemoRig r;
  r.replay.gui.ppi_wedge_count = 7;
  r.replay.gui.truth_show = true;
  UserEventArgs open;
  open.path = "D:/runs/run_b";
  r.replay.refuse = true;  // a refused open: the notice line gives the service's reason
  r.core->raise(GuiEvent::OPEN_RUN, open);
  r.frame();
  CHECK(r.core->state() == GuiState::EMPTY);
  REQUIRE_FALSE(r.core->notices().empty());
  CHECK(r.core->notices().back().text == "Run folder not opened: refused for the test");
  CHECK(r.core->notices().back().current);
  r.replay.refuse = false;
  r.core->raise(GuiEvent::OPEN_RUN, open);
  REQUIRE(r.until_state(GuiState::REPLAY));
  CHECK_FALSE(r.core->notices().back().current);  // the later open succeeded: the refusal leaves the notice line
  const std::uint64_t epoch = r.core->display().gui_epoch;
  r.frame();
  CHECK(r.core->display().gui_epoch == epoch);  // not indexed yet
  r.replay.ready = true;
  r.frame();
  CHECK(r.core->display().gui_epoch == epoch + 1);
  CHECK(r.core->display().gui.ppi_wedge_count == 7);
  CHECK(r.core->display().truth_shown);
  r.frame();
  CHECK(r.core->display().gui_epoch == epoch + 1);  // once

  UserEventArgs replacement;
  replacement.path = "D:/runs/other";
  r.replay.refuse = true;
  r.core->raise(GuiEvent::OPEN_RUN, replacement);
  r.frame();
  REQUIRE(r.core->recording_error());
  CHECK(r.core->recording_error()->folder == replacement.path);
  CHECK(r.core->view().run_folder == open.path);
  CHECK(r.replay.opened == open.path);
  r.replay.ready = false;
  r.replay.refuse = false;
  r.core->raise(GuiEvent::OPEN_RUN, replacement);
  r.frame();
  REQUIRE_FALSE(r.core->recording_error());
  r.core->set_truth_shown(false);
  r.replay.ready = true;
  r.frame();
  CHECK(r.core->view().run_folder == replacement.path);
  CHECK(r.replay.opened == replacement.path);
  CHECK_FALSE(r.core->view().truth_shown);

  r.core->raise(GuiEvent::CLOSE, {});
  REQUIRE(r.until_state(GuiState::EMPTY));
  CHECK(r.replay.closed);
  r.frame();
  CHECK(r.core->view().run_folder.empty());
}

TEST_CASE("13.3.7: SAVE over a commented file asks first; the answer saves once, cancel does not",
          "[gui_shell][integrate][13.3.7]") {
  Rig<CommentedEditor, RecordingReplay> r;
  r.open_ready();
  r.frame();
  CHECK(r.core->view().validation.size() == 1);  // EDIT, READY: the editor's messages (13.3.4)
  const auto save_steps = [&] {
    int n = 0;
    for (const FsmStep& s : r.core->history()) n += s.event == GuiEvent::SAVE ? 1 : 0;
    return n;
  };
  r.core->raise(GuiEvent::SAVE, {});
  r.frame();
  REQUIRE(r.core->dialog().has_value());
  CHECK(r.core->dialog()->kind == DialogKind::SAVE_COMMENTED);
  r.core->answer_dialog(false);
  CHECK(save_steps() == 0);
  CHECK_FALSE(r.editor.answered);
  r.core->raise(GuiEvent::SAVE, {});
  r.frame();
  REQUIRE(r.core->dialog().has_value());
  r.core->answer_dialog(true);
  CHECK(r.editor.answered);
  CHECK(save_steps() == 1);           // the SAVE event reached the state machine once
  r.core->raise(GuiEvent::SAVE, {});  // answered: no second question
  r.frame();
  CHECK_FALSE(r.core->dialog().has_value());
  CHECK(save_steps() == 2);
}

TEST_CASE("A confirmed close keeps the displayed editor evidence until the next frame", "[gui_shell][integrate]") {
  Rig<CommentedEditor, RecordingReplay> r;
  r.open_ready();
  r.editor.preview_data = std::make_shared<PreviewData>();
  r.editor.preview_data->load_estimated = true;
  r.core->raise(GuiEvent::EDIT_VALUE, {});
  r.frame();
  r.core->raise(GuiEvent::CLOSE, {});
  r.frame();
  REQUIRE(r.core->dialog());
  r.core->begin_frame(r.clock.now_us());
  const auto view = r.core->view();
  REQUIRE(view.preview);
  REQUIRE(view.validation.size() == 1);
  const bool separate_messages = view.validation.data() != r.editor.messages.data();
  const bool borrows_preview = view.preview == r.editor.preview_data.get();
  std::weak_ptr<const PreviewData> preview = r.editor.preview_data;
  r.core->answer_dialog(true);
  REQUIRE(r.core->state() == GuiState::EMPTY);
  CHECK(separate_messages);
  REQUIRE_FALSE((borrows_preview && preview.expired()));
  if (separate_messages) CHECK(view.validation.front().rule == "CFG_HIGHLOAD");
  CHECK(view.preview->load_estimated);
  r.core->end_frame();
  r.frame();
  CHECK(r.core->view().validation.empty());
  CHECK_FALSE(r.core->view().preview);
  CHECK(preview.expired());
}

TEST_CASE("13.2.5 wedges: the last ppi_wedge_count dwells, also while the store holds fewer",
          "[gui_shell][integrate][13.2.5]") {
  RecordStores stores;
  GuiParams p;
  p.ppi_wedge_count = 4;
  stores.reset(p, true);
  const auto dwell = [&](std::uint64_t seq, sim::Time start) {
    std::array<Cell, 22> row{};
    for (Cell& c : row) c = kEmptyCell;
    row[kDwellColStart] = cell_int(start);
    row[kDwellColBHat] = cell_float(0.1);
    row[kDwellColEHat] = cell_float(0.02);
    row[kDwellColRHat] = cell_float(50'000.0);
    stores[Ring::DWELL].append(seq, row.data());
  };
  dwell(1, 1000);
  dwell(2, 2000);
  Snapshot snap;
  RunStatic rs;
  snap.head.run_static = &rs;
  snap.beam.has_running = true;
  snap.beam.running.dwells = {DwellAim{3000, 50'000.0, 0.1, 0.02}};
  DisplayState ds;
  ds.gui = p;
  LiveViewBuilder b;
  ViewModel vm;
  b.build(vm, &snap, stores, false, 0, ds, GuiState::RUNNING);
  REQUIRE(vm.wedges.size() == 3);  // 2 stored + 1 started, N_w = 4
  CHECK(vm.wedges[0].t_us == 1000);
  CHECK(vm.wedges[2].running);
  dwell(3, 3000);
  dwell(4, 4000);
  dwell(5, 5000);
  snap.beam.running.dwells = {DwellAim{6000, 50'000.0, 0.1, 0.02}};
  b.build(vm, &snap, stores, false, 0, ds, GuiState::RUNNING);
  REQUIRE(vm.wedges.size() == 4);
  CHECK(vm.wedges.front().t_us == 3000);
  CHECK(vm.wedges.back().t_us == 6000);
}

TEST_CASE("The view of a run that ended after its last snapshot keeps the time of that snapshot", "[gui_shell][integrate]") {
  // At real-time speed the display time runs on from the snapshot of 1.4711 s towards the next event at 1.5 s.
  RunStatic rs;
  rs.t_end_us = 5'000'000;
  Snapshot snap;
  snap.head.run_static = &rs;
  snap.head.t_us = snap.head.anchor_t_us = 1'471'100;
  snap.head.t_next_us = 1'500'000;
  snap.head.speed_pm = 1000;
  RecordStores stores;
  LiveViewBuilder b;
  ViewModel vm;
  const auto shown = [&](GuiState state) {
    b.build(vm, &snap, stores, false, 10'000, DisplayState{}, state);
    return vm.t_disp_us;
  };
  CHECK(shown(GuiState::RUNNING) == 1'481'100);
  CHECK(shown(GuiState::ABORTED) == 1'471'100);
  CHECK(shown(GuiState::FINISHED) == 1'471'100);
  // A snapshot of the end has the end of the run, or the time of its stop.
  snap.head.boundary = Boundary::END;
  snap.head.run_state = RunState::FINALIZING;
  CHECK(shown(GuiState::FINISHED) == 5'000'000);
  snap.head.t_us = 1'504'900;
  snap.head.stop = StopInfo{1'504'900, std::nullopt, "STOP_USER", "stopped"};
  CHECK(shown(GuiState::ABORTED) == 1'504'900);
}

TEST_CASE("the shell propagates the demo services flag to the run view", "[gui_shell][integrate]") {
  DemoServices demo(0, "out");
  CHECK(demo.stand_ins());
  SteadyWallClock clock;
  Session session;
  ShellCore core(clock, demo.editor(), demo.launcher(), demo.replay(), session);
  core.set_stand_in_services(demo.stand_ins());
  core.begin_frame(0);
  REQUIRE(core.view().run != nullptr);
  CHECK(core.view().run->stand_in_services);
}

TEST_CASE("workspace routing covers the twelve engine states independently of presentation", "[gui_shell]") {
  using W = Workspace;
  constexpr std::array expected{W::Setup,W::Setup,W::Setup,W::Run,W::Run,W::Run,W::Run,W::Run,
                                W::Results,W::Results,W::Run,W::Compare};
  STATIC_REQUIRE(expected.size() == kGuiStateCount);
  for (int i = 0; i < kGuiStateCount; ++i) {
    const auto state = static_cast<GuiState>(i);
    CHECK(default_workspace(state) == expected[i]);
    CHECK(can_browse(W::Setup,state));
    CHECK(can_browse(W::Results,state) == !engine_alive(state));
    CHECK(can_browse(W::Compare,state) == (!engine_alive(state) && state != GuiState::REPLAY));
    CHECK(can_browse(W::Run,state) == (i >= static_cast<int>(GuiState::STARTING)));
  }
}

TEST_CASE("closing a comparison restores the originating display and inspection cursor", "[gui_shell][integrate]") {
  DemoRig r;
  r.open_ready();
  r.core->set_selection({12}, {});
  r.core->set_truth_shown(true);
  r.core->seek_time(4200);
  const auto origin = r.core->display();
  UserEventArgs args;
  args.path = "reports/baseline";
  args.path2 = "reports/candidate";
  r.core->raise(GuiEvent::OPEN_PAIR, args);
  REQUIRE(r.until_state(GuiState::COMPARE));
  r.core->set_selection({23}, {});
  r.core->set_truth_shown(false);
  r.core->seek_time(9000);
  r.core->raise(GuiEvent::CLOSE, {});
  REQUIRE(r.until_state(GuiState::READY));
  CHECK(r.core->display().selection.has_track(12));
  CHECK_FALSE(r.core->display().selection.has_track(23));
  CHECK(r.core->display().truth_shown);
  CHECK(r.core->display().seek_us == origin.seek_us);
  CHECK(r.core->display().seek_epoch == origin.seek_epoch);
}
