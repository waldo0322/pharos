// SPDX-License-Identifier: MIT
#include <ctime>
#include "gui/display/policy_identity.hpp"
#include "gui/model/shell_core.hpp"

#include <algorithm>
#include <iterator>
#include <fstream>
#include <utility>

#include "app/platform/platform.hpp"
#include "core/utf8_path.hpp"
#include "gui/model/observation_history.hpp"
#include "gui/panels/runctl/run_folder.hpp"

namespace sim::gui {

namespace {

constexpr std::size_t kMaxNotices = 64;
using Answer = UserEventArgs::Answer;
using Choice = UserEventArgs::StartChoice;

constexpr bool home(GuiState s) noexcept {
  return s == GuiState::EDIT || s == GuiState::READY || s == GuiState::FINISHED || s == GuiState::ABORTED;
}

}  // namespace

ShellCore::ShellCore(IWallClock& clock, IEditorService& editor, IRunLauncher& launcher, IReplayService& replay,
                     const Session& session)
    : clock_(clock), editor_(editor),
      launcher_(launcher),
      replay_(replay),
      session_file_(session),
      session_(clock) {}

void ShellCore::raise(GuiEvent user_event, const UserEventArgs& args) {
  status_message_.text.clear();
  if (!commit_typed()) return;
  if (!is_user_event(user_event)) return;
  auto at = queue_.end();
  if (user_event == GuiEvent::EDIT_VALUE) {
    // The menu and setup button are drawn before the field which is losing focus.
    while (at != queue_.begin() && (std::prev(at)->event == GuiEvent::START || std::prev(at)->event == GuiEvent::SAVE)) --at;
  }
  queue_.insert(at, Queued{user_event, args});
}

std::string_view ShellCore::setup_status() const {
  if (state() == GuiState::READY) return K("scene.ready");
  if (validating()) return K("scene.checking");
  for (const auto& message : editor().validation_messages()) {
    if (message.cls == "E-CFG") return field_screen(message.path) ? K("scene.fix") : K("scene.invalid");
  }
  return has_unsaved_edits() ? K("scene.save") : K("scene.changed");
}

void ShellCore::open_example(bool busy) {
  auto folder = editor_screens_.template_folder;
  if (folder.empty()) folder = platform::deploy_root() / "scenarios";
  const auto path = folder / (busy ? "scn_load_base.toml" : "scn_arc_single.toml");
  const auto bytes = path.u8string();
  UserEventArgs args;
  args.path.assign(bytes.begin(), bytes.end());
  args.show_job_detail = busy;
  std::error_code error;
  if (!std::filesystem::exists(path, error) && !error) {
    dialog_ = PendingDialog{DialogKind::OPEN_FAILED, GuiEvent::OPEN_SCENARIO, args, {strings_.tr("scene.missing")}};
    return;
  }
  raise(GuiEvent::OPEN_SCENARIO, args);
}

std::string ShellCore::start_blocker() const {
  if (typed_edit && !typed_edit->apply) return "Correct the active field";
  if (choosing_policy()) {
    if (trial_issue_.starts_with("Baseline A moved") || trial_issue_.starts_with("Baseline A's folder")) return "Locate baseline folder";
    if (!preparing_candidate() || trial_issue_.starts_with("Locate") || trial_issue_.starts_with("This source") ||
        trial_issue_.starts_with("Baseline A's source")) return "Locate source scenario";
  }
  if (validating()) return "Checking inputs…";
  if (state() != GuiState::READY || has_unsaved_edits()) return strings_.tr(setup_status());
  if (preparing_candidate() && !random_inputs_match()) return "Check random inputs";
  if (preparing_candidate() && !policy_changed()) return "Choose a different policy";
  if (protects_baseline({})) return "Choose another output destination to protect Baseline A.";
  if (!config_hash().empty()) {
    const auto root = core::path_from_utf8(session_file_.out_root);
    std::error_code ec;
    auto path = root.is_absolute() ? root : platform::deploy_root() / root;
    while (!path.empty() && !std::filesystem::exists(path, ec) && !ec && path != path.parent_path()) path = path.parent_path();
    if (root.empty() || ec || !std::filesystem::is_directory(path, ec)) return "Check output destination";
  }
  return {};
}

PendingDialog::Destination ShellCore::destination(const std::string& root) const {
  namespace fs = std::filesystem;
  PendingDialog::Destination result;
  const auto id = editor().identity();
  auto path = core::path_from_utf8(root);
  if (path.is_relative()) path = platform::deploy_root() / path;
  const auto bytes = path.u8string();
  const auto folder = runctl::run_folder(std::string(bytes.begin(), bytes.end()), config_hash(), id.scenario_id, id.master_seed, id.run_index);
  if (!folder) return result;
  path = core::path_from_utf8(*folder).lexically_normal();
  const auto name = path.u8string();
  result.folder.assign(name.begin(), name.end());
  std::error_code ec;
  const auto canonical = fs::weakly_canonical(path, ec).u8string();
  if (ec) return result;
  result.canonical.assign(canonical.begin(), canonical.end());
  result.exists = fs::exists(path, ec);
  if (ec) return result;
  if (result.exists) {
    result.folder_time = fs::last_write_time(path, ec);
    if (ec) return result;
    std::ifstream done(path / "DONE", std::ios::binary);
    result.marker.assign(std::istreambuf_iterator<char>(done), {});
    if (fs::exists(path / "manifest.json", ec)) result.manifest_time = fs::last_write_time(path / "manifest.json", ec);
    if (ec) return result;
  }
  result.readable = true;
  return result;
}

void ShellCore::ask_collision(GuiEvent event, const UserEventArgs& args) {
  dialog_ = PendingDialog{DialogKind::OVERWRITE, event, args, {}};
  dialog_->destination = destination(session_file_.out_root);
}

void ShellCore::preview_collision_root(const std::string& root) {
  if (!dialog_ || dialog_->kind != DialogKind::OVERWRITE || root.empty()) return;
  if (!set_out_root(root)) return;
  const auto proposed = destination(root);
  if (proposed.readable && !proposed.exists) {
    dialog_.reset();
    return;
  }
  dialog_->args.choice = Choice::OTHER_ROOT;
  dialog_->args.path = root;
  dialog_->destination = destination(root);
  dialog_->messages.clear();
}

void ShellCore::set_starting_speed(std::optional<std::int64_t> speed) {
  starting_speed_ = speed;
  if (speed) display_.speed_pm = *speed;
  else if (auto* gui = editor().validated_gui()) display_.speed_pm = gui->pacing_speed_permille;
}

void ShellCore::set_speed(std::int64_t s_pm) {
  display_.speed_pm = s_pm;
  if (state() == GuiState::EMPTY || can_edit_scenario(state())) starting_speed_ = s_pm;
  if (engine_alive(state())) session().send(Command{CommandKind::SET_SPEED, s_pm, StepFilter::ANY});
  // REPLAY and COMPARE: the status-bar speed is the replay clock's (13.2.15: the speed list of 13.2.4).
  if (state() == GuiState::REPLAY || state() == GuiState::COMPARE) replay_service().set_speed(s_pm, wall_us_);
}

void ShellCore::seek_time(Time t_us) {
  display_.seek_us = t_us;
  ++display_.seek_epoch;
  if (state() == GuiState::REPLAY || state() == GuiState::COMPARE) replay_service().seek(t_us, wall_us_);
}

bool ShellCore::set_out_root(const std::string& root_utf8) {
  if (root_utf8.empty() || !can_edit_out_root(state())) return false;
  if (session_file_.out_root != root_utf8) {
    session_file_.out_root = root_utf8;
    session_changed_ = true;
  }
  return true;
}

void ShellCore::set_selection(std::vector<TrackId> tracks, std::vector<std::int64_t> targets) {
  display_.selection.tracks = std::move(tracks);
  display_.selection.targets = std::move(targets);
}

void ShellCore::notice(std::string text, std::string folder) {
  const auto existing = std::find_if(notices_.begin(), notices_.end(), [&](const Notice& previous) {
    return folder.empty() ? previous.folders.empty() && previous.text == text : !previous.folders.empty();
  });
  Notice notice{std::move(text), wall_us_};
  if (existing != notices_.end()) {
    notice.count += existing->count;
    notice.folders = std::move(existing->folders);
    notices_.erase(existing);
  }
  if (!folder.empty()) {
    std::erase(notice.folders, folder);
    notice.folders.insert(notice.folders.begin(), std::move(folder));
    notice.folders.resize(std::min<std::size_t>(2, notice.folders.size()));
  }
  const auto now = std::time(nullptr);
  std::tm local{};
  char hhmm[6]{};
  if (!localtime_s(&local, &now) && std::strftime(hhmm, sizeof(hhmm), "%H:%M", &local)) notice.local_time = hhmm;
  notices_.push_back(std::move(notice));
  while (notices_.size() > kMaxNotices) notices_.pop_front();
}

std::vector<ScreenId> ShellCore::take_open_requests() { return std::exchange(open_requests_, {}); }

std::optional<std::string> ShellCore::take_clipboard() { return std::exchange(clipboard_, std::nullopt); }

ScenarioIdentity ShellCore::identity() const {
  if (view_.rs != nullptr) {
    return ScenarioIdentity{view_.rs->scenario_id, view_.rs->master_seed, view_.rs->run_index, display::policy_identity(*view_.rs)};
  }
  return editor().identity();
}

void ShellCore::request_exit() {
  if (dialog_ || exit_.requested() || !commit_typed()) return;
  const GuiState s = state();
  if (s == GuiState::RUNNING || s == GuiState::PAUSED || s == GuiState::STEPPING || s == GuiState::STARTING) {
    dialog_ = PendingDialog{DialogKind::EXIT_RUNNING, GuiEvent::STOP, {}, {}};  // 13.3.7: like Stop
    return;
  }
  const bool queued_doc_edit = std::any_of(queue_.begin(), queue_.end(), [](const Queued& q) {
    return q.event == GuiEvent::EDIT_VALUE && q.args.field == UserEventArgs::RunField::NONE;
  });
  const bool suspended_dirty = !trial_origins_.empty() && (editor_.has_unsaved_edits() ||
      std::any_of(trial_origins_.begin(), trial_origins_.end(), [](const TrialOrigin& origin) {
        return origin.editor && origin.editor->has_unsaved_edits();
      }));
  if (((home(s) || s == GuiState::REPLAY || s == GuiState::COMPARE) && (editor().has_unsaved_edits() || queued_doc_edit)) || suspended_dirty) {
    dialog_ = PendingDialog{DialogKind::DISCARD_EDITS, GuiEvent::CLOSE, {}, {}};
    dialog_for_exit_ = true;
    return;
  }
  exit_.request(s);  // FINALIZING: quit after FINALIZED; other states: no engine
}

void ShellCore::save_before_discard() {
  if (dialog_ && dialog_->kind == DialogKind::DISCARD_EDITS)
    discard_after_save_ = std::exchange(dialog_, std::nullopt);
}
void ShellCore::cancel_discard_save() {
  if (!discard_after_save_) return;
  discard_after_save_.reset();
  leave_pending_ = false;
  dialog_for_exit_ = false;
}
void ShellCore::finish_discard_save() {
  if (!discard_after_save_) return;
  if (editor().has_unsaved_edits()) { cancel_discard_save(); return; }
  dialog_ = std::exchange(discard_after_save_, std::nullopt);
  answer_dialog(true);
}
void ShellCore::save_commented_as_new() {
  if (dialog_ && dialog_->kind == DialogKind::SAVE_COMMENTED) dialog_.reset();
}

void ShellCore::answer_dialog(bool yes, Choice choice, const std::string& other_root) {
  if (!dialog_) return;
  PendingDialog d = std::move(*dialog_);
  dialog_.reset();
  switch (d.kind) {
    case DialogKind::STOP:
      d.args.confirm = yes ? Answer::YES : Answer::NO;  // NO still raises STOP: row 23 keeps the state
      process_user(GuiEvent::STOP, d.args);
      break;
    case DialogKind::EXIT_RUNNING:
      if (yes && exit_.request(state()) == ExitRule::Action::RAISE_CONFIRMED_STOP) {
        UserEventArgs a;
        a.confirm = Answer::YES;
        process_user(GuiEvent::STOP, a);
      }
      break;
    case DialogKind::DISCARD_EDITS:
      if (leave_pending_) {
        leave_pending_ = false;
        if (yes) finish_leave();
        break;
      }
      if (dialog_for_exit_) {
        dialog_for_exit_ = false;
        if (yes) exit_.request(state());
        break;
      }
      d.args.confirm = yes ? Answer::YES : Answer::NO;
      if (yes && d.event == GuiEvent::OPEN_SCENARIO) {
        EventAttrs attrs;
        attrs.s0_ok = editor().accept_open(d.args.path);
        step(d.event, attrs, d.args);
      } else if (d.event == GuiEvent::CLOSE || yes) process_user(d.event, d.args);  // NEW / OPEN: nothing on cancel
      break;
    case DialogKind::OVERWRITE:
      if (yes && choice != Choice::NONE) {
        const std::string root = d.args.choice == Choice::OTHER_ROOT ? d.args.path : session_file_.out_root;
        if (choice == Choice::OVERWRITE && !d.destination.folder.empty()) {
          auto now = destination(root);
          if (!now.readable || !now.exists || now != d.destination) {
            const char* change = !now.exists ? "The existing folder was removed." :
                now.canonical != d.destination.canonical ? "The folder now points to a different location." :
                now.marker != d.destination.marker ? "The saved run changed since this question opened." :
                now.manifest_time != d.destination.manifest_time ? "The run manifest was rewritten." :
                !now.readable ? "The folder is no longer readable." : "The folder contents changed.";
            dialog_ = std::move(d);
            dialog_->destination = std::move(now);
            dialog_->messages = {std::string(change) + " Nothing was replaced."};
            break;
          }
        }
        if (choice == Choice::OVERWRITE && d.args.choice == Choice::OTHER_ROOT) {
          session_file_.out_root = root;
          session_changed_ = true;
        }
        d.args.choice = choice;
        d.args.path = other_root;
        // Keep the selected root for the retry and any subsequent overwrite prompt.
        if (choice == Choice::OTHER_ROOT && !other_root.empty() && session_file_.out_root != other_root) {
          session_file_.out_root = other_root;
          session_changed_ = true;
        }
        process_user(d.event, d.args);
      }
      break;
    case DialogKind::SAVE_COMMENTED:
      if (!yes) cancel_discard_save();
      if (yes) {
        editor().answer_comment_question();
        d.args.confirm = Answer::YES;
        process_user(GuiEvent::SAVE, d.args);
      }
      break;
    case DialogKind::OPEN_FAILED:
      break;
  }
}

void ShellCore::begin_frame(std::int64_t w, bool startup_layout_ready) {
  wall_us_ = w;
  if (w - status_message_.wall_us > 4'000'000) status_message_.text.clear();
  std::vector<SystemEvent> ev;
  const bool opening = std::exchange(present_start_, false) || (state() == GuiState::STARTING && !startup_layout_ready);
  const bool done = !opening && session().poll_snapshot(ev);  // 13.3b.10 (1) and (2)
  for (const SystemEvent& e : ev) process_system(e);
  if (done) {  // (3)
    ev.clear();
    session().poll_done(state(), ev);
    for (const SystemEvent& e : ev) process_system(e);
  }
  ev.clear();
  // Validation and file-watch events belong to the editor. Its state resumes when the recording closes.
  if (state() != GuiState::REPLAY && state() != GuiState::COMPARE) {
    editor().poll(w, ev);
    for (const SystemEvent& e : ev) process_system(e);
  }
  build_view();
  // A document change during drawing can release the editor's validation and preview.
  frame_preview_.reset();
  frame_validation_.clear();
  if (state() == GuiState::EDIT || state() == GuiState::READY) {
    frame_preview_ = editor().preview();
    const auto messages = editor().validation_messages();
    frame_validation_.assign(messages.begin(), messages.end());
    view_.preview = frame_preview_.get();
    view_.validation = frame_validation_;
  }
  if (exit_.quit_now(state(), !session().active() || session().joined())) quit_ = true;
}

void ShellCore::end_frame() {
  const auto uses_inputs = [](const Queued& q) { return q.event == GuiEvent::START || q.event == GuiEvent::SAVE; };
  if (typed_edit && std::any_of(queue_.begin(), queue_.end(), uses_inputs) && !commit_typed())
    std::erase_if(queue_, uses_inputs);
  std::vector<Queued> q = std::exchange(queue_, {});
  for (Queued& e : q) process_user(e.event, std::move(e.args));
}

void ShellCore::fill_run_info() {
  RunInfo& r = run_info_;
  r.identity = identity();
  r.config_hash = editor().config_hash();
  r.out_root = session_file_.out_root;
  r.theme = session_file_.theme;
  r.speed_pm = display_.speed_pm;
  r.consumed = session().consumed();
  r.outcome = session().outcome();
  r.rerun = rerun_;
  r.folder_question = dialog_ && dialog_->kind == DialogKind::OVERWRITE;
  r.question_choice = r.folder_question ? dialog_->args.choice : Choice::NONE;
  r.question_root = r.folder_question ? dialog_->args.path : std::string();
  r.stand_in_services = stand_ins_;
}

void ShellCore::build_view() {
  const GuiState s = state();
  if (s == GuiState::REPLAY || s == GuiState::COMPARE) {
    if (apply_replay_gui_pending_ && replay_service().run_gui() != nullptr) {  // 13.3.1: at OPEN_RUN, OPEN_PAIR once indexed
      display_.apply_gui(*replay_service().run_gui());
      if (replay_viewpoint_) display_.truth_shown = *replay_viewpoint_;
      replay_viewpoint_.reset();
      apply_replay_gui_pending_ = false;
    }
    view_ = ViewModel{};
    view_.state = s;
    view_.wall_us = wall_us_;
    display_.into(view_);
    replay_service().fill(view_, wall_us_);
    view_.state = s;
    display_.into(view_);  // a pair's fill copies run A's view model; the shared display state stays the shell's
    view_run_folder_ = replay_folder_;
    view_.run_folder = view_run_folder_;
    if (s == GuiState::REPLAY && view_.head && indexed_destination_) {
      const auto screen = *std::exchange(indexed_destination_, {});
      const auto& selected = display_.selection;
      const bool has_track = !selected.tracks.empty() && has_observation_history(view_, selected.tracks.front(), false);
      const bool has_aircraft = !selected.targets.empty() && has_observation_history(view_, selected.targets.front(), true);
      if (screen != ScreenId::TARGET_DETAIL || has_track || has_aircraft) open_requests_.push_back(screen);
      else notice("The selected subject has no recorded history in this run.");
    }
  } else {
    const bool live = run_display_state(s);
    live_.build(view_, live ? session().snapshot() : nullptr, session().stores(), session().display_failed(), wall_us_,
                display_, s);
    view_.example_job_detail = example_job_detail_;
    if (s == GuiState::FINISHED || s == GuiState::ABORTED) {
      view_run_folder_ = last_run_folder_;
      view_.run_folder = view_run_folder_;
    }
  }
  // The view keeps its own text until the next build_view(): a screen can change session.out_root, and Results can
  // clear the folder of the last run, while a frame is drawn.
  view_out_root_ = session_file_.out_root;
  view_.out_root = view_out_root_;
  fill_run_info();
  view_.run = (s == GuiState::REPLAY || s == GuiState::COMPARE) ? nullptr : &run_info_;
}

void ShellCore::opened_runs(const FsmStep& st, const UserEventArgs& args) {
  // Rows 3, 4, 33 (OPEN_RUN, OPEN_PAIR, REPLAY_THIS, COMPARE_WITH): the folder on screen and the 13.3.1 apply moment.
  if (st.outcome != StepOutcome::TRANSITION) {
    const std::string why = replay_service().last_error();
    if (st.event == GuiEvent::OPEN_PAIR || st.event == GuiEvent::COMPARE_WITH) {
      comparison_refusal_ = why;
      if (choosing_policy() && args.path == baseline_folder()) trial_issue_ = why;
    }
    if (st.event == GuiEvent::OPEN_RUN || st.event == GuiEvent::REPLAY_THIS)
      recording_error_ = RecordingError{st.event == GuiEvent::REPLAY_THIS ? last_run_id_ : args.path,
          why.empty() ? strings_.tr("status.replay_unavailable") : why, args.replay_destination};
    notice(why.empty() ? std::string(strings_.tr("status.replay_unavailable"))
                       : strings_.fmt("status.replay_refused", {{"reason", why}}),
           st.event == GuiEvent::OPEN_RUN ? args.path : st.event == GuiEvent::REPLAY_THIS ? last_run_id_ : std::string{});
    return;
  }
  if (st.from == GuiState::COMPARE) {
    pair_display_ = display_;
    parent_pair_folder_ = replay_folder_;
    pair_gui_pending_ = apply_replay_gui_pending_;
  } else child_display_ = display_;
  if (st.from != GuiState::COMPARE) guided_pair_ = st.to == GuiState::COMPARE && trial_ && args.path == baseline_folder();
  comparison_refusal_.clear();
  switch (st.event) {
    case GuiEvent::OPEN_RUN:
    case GuiEvent::OPEN_PAIR: replay_folder_ = args.path; break;
    case GuiEvent::REPLAY_THIS:
    case GuiEvent::COMPARE_WITH: replay_folder_ = last_run_id_; break;
    default: break;
  }
  if (st.from != GuiState::COMPARE) candidate_folder_ = st.event == GuiEvent::OPEN_PAIR ? args.path2 : args.path;
  apply_replay_gui_pending_ = true;
  for (Notice& n : notices_) n.current = false;
  display_.selection = Selection{};
  if (st.to == GuiState::REPLAY && args.replay_destination) {
    display_.selection = args.replay_destination->selection;
    if (!display_.selection.targets.empty()) display_.truth_shown = true;
    replay_viewpoint_ = display_.truth_shown;
    seek_time(args.replay_destination->time);
    indexed_destination_ = args.replay_destination->screen;
  }
  if (st.to == GuiState::COMPARE) open_requests_.push_back(ScreenId::COMPARE);
}

void ShellCore::process_user(GuiEvent e, UserEventArgs args) {
  if (dialog_) return;  // a modal dialog waits for its answer (scripts answer through confirm / choice)
  if (state() == GuiState::COMPARE && (e == GuiEvent::OPEN_SCENARIO || e == GuiEvent::NEW)) {
    if (e == GuiEvent::OPEN_SCENARIO && !editor().prepare_open(args.path)) {
      notice("The scenario could not be opened.", args.path);
      return;
    }
    process_user(GuiEvent::CLOSE, {});
  }
  const GuiState s = state();
  if (e == GuiEvent::OPEN_RUN || e == GuiEvent::REPLAY_THIS) recording_error_.reset();
  if (s == GuiState::REPLAY && e == GuiEvent::OPEN_RUN) {
    if (!replay_service().open_run(args.path)) {
      recording_error_ = RecordingError{args.path, replay_service().last_error(), args.replay_destination};
      return;
    }
    recording_replaced_ = true;
    replay_folder_ = args.path;
    replay_viewpoint_ = display_.truth_shown;
    apply_replay_gui_pending_ = true;
    display_.selection = {};
    display_.seek_us = -1;
    indexed_destination_.reset();
    if (args.replay_destination) {
      display_.selection = args.replay_destination->selection;
      if (!display_.selection.targets.empty()) replay_viewpoint_ = display_.truth_shown = true;
      seek_time(args.replay_destination->time);
      indexed_destination_ = args.replay_destination->screen;
    }
    open_requests_.push_back(ScreenId::PPI);
    return;
  }
  if (!GuiFsm::defined(s, e)) {
    step(e, EventAttrs{}, args);  // ignored: one status line
    return;
  }
  switch (e) {  // confirmations of 13.3.7 and the overwrite choice of 13.3a.2
    case GuiEvent::STOP:
      if (args.confirm == Answer::ASK) {
        dialog_ = PendingDialog{DialogKind::STOP, e, args, {}};
        return;
      }
      break;
    case GuiEvent::CLOSE:
      if (trial_ && home(s)) { leave_trial(); return; }
      if (!trial_origins_.empty() && home(s) && args.confirm != Answer::NO && (!has_unsaved_edits() || args.confirm == Answer::YES)) {
        finish_leave();
        return;
      }
      if (home(s) && editor().has_unsaved_edits() && args.confirm == Answer::ASK) {
        dialog_ = PendingDialog{DialogKind::DISCARD_EDITS, e, args, {}};
        return;
      }
      break;
    case GuiEvent::NEW:
    case GuiEvent::OPEN_SCENARIO:
      if (editor().has_unsaved_edits() && args.confirm == Answer::ASK) {
        if (e == GuiEvent::OPEN_SCENARIO && !editor().prepare_open(args.path)) {
          EventAttrs failed;
          failed.s0_ok = false;
          step(e, failed, args);
          return;
        }
        dialog_ = PendingDialog{DialogKind::DISCARD_EDITS, e, args, {}};
        return;
      }
      if (args.confirm == Answer::NO) return;
      break;
    case GuiEvent::RERUN_SAME:
      if (args.choice == Choice::NONE) {
        if (preparing_candidate() && !check_candidate_start(args)) return;  // the run folder always exists (EQ-13-006): ask before the event
        ask_collision(e, args);
        return;
      }
      break;
    case GuiEvent::SAVE:
      // 13.3.7: saving over a commented file the program has not written asks first (default: cancel). Screens that
      // ask themselves answer the editor before they raise SAVE, so the question is not asked twice.
      if (args.confirm == Answer::ASK && editor().comment_question_due(args)) {
        dialog_ = PendingDialog{DialogKind::SAVE_COMMENTED, e, args, {}};
        return;
      }
      if (args.confirm == Answer::NO) return;
      break;
    case GuiEvent::NEXT_SEED:
      if (!editor().can_next_seed()) return;  // M = 2^63 - 1 cannot be chosen (13.3a.2)
      break;
    case GuiEvent::NEXT_RUN:
      if (!editor().can_next_run()) return;
      break;
    default:
      break;
  }
  if (choosing_policy() && !preparing_candidate() && (e == GuiEvent::START || e == GuiEvent::RERUN_SAME)) {
    notice("Locate the source scenario or leave comparison setup.");
    return;
  }
  if (preparing_candidate()) {
    if ((e == GuiEvent::EDIT_VALUE && args.field == UserEventArgs::RunField::NONE && protected_inputs()) ||
        (e == GuiEvent::SAVE && protected_inputs())) {
      notice("Edit parameters in a scenario copy first.");
      return;
    }
    if (e == GuiEvent::SAVE && !args.path.empty() && !editor().check_save(args).same_path) {
      if (!make_candidate_copy(args)) notice(trial_issue_);
      return;
    }
    if ((e == GuiEvent::START || e == GuiEvent::RERUN_SAME) && !check_candidate_start(args)) return;
  }
  if (choosing_policy() && e == GuiEvent::OPEN_PAIR && args.path == baseline_folder()) {
    if (!baseline_intact()) return;
  }
  EventAttrs a;
  switch (e) {
    case GuiEvent::OPEN_SCENARIO: a.s0_ok = editor().open(args.path); break;
    case GuiEvent::OPEN_RUN:
      if (s == GuiState::COMPARE) {
        if (args.path != candidate_folder_ && args.path != replay_folder_) {
          std::error_code error;
          if (!std::filesystem::is_directory(core::path_from_utf8(args.path), error)) {
            recording_error_ = RecordingError{args.path, "Select a saved run folder.", args.replay_destination};
            return;
          }
        }
        auto recording = make_side_recording ? make_side_recording() : nullptr;
        if (!recording || !recording->open_run(args.path)) {
          recording_error_ = RecordingError{args.path, recording ? recording->last_error() :
              "Independent recording service unavailable.", args.replay_destination};
          return;
        }
        side_recording_ = std::move(recording);
        a.checks_ok = true;
      } else a.checks_ok = replay_.open_run(args.path);
      break;
    case GuiEvent::OPEN_PAIR: a.checks_ok = replay_.open_pair(args.path, args.path2); break;
    case GuiEvent::SAVE: {
      const IEditorService::SaveCheck c = editor().check_save(args);
      a.valid = c.valid;
      a.same_bytes = c.same_bytes;
      a.same_folder = c.same_folder;
      a.same_path = c.same_path;
      break;
    }
    case GuiEvent::START:
      if (editor().validating() || editor().has_unsaved_edits()) return;
      [[fallthrough]];
    case GuiEvent::RERUN_SAME: a.hashes_match = editor().hashes_match(); break;
    case GuiEvent::REPLAY_THIS: a.checks_ok = replay_.open_run(last_run_id_); break;
    case GuiEvent::COMPARE_WITH: a.checks_ok = replay_.open_pair(last_run_id_, args.path); break;
    case GuiEvent::STOP: a.confirmed = args.confirm == Answer::YES; break;
    case GuiEvent::CLOSE: a.cancelled = args.confirm == Answer::NO; break;
    default: break;
  }
  step(e, a, args);
  if (e == GuiEvent::SAVE) finish_discard_save();
}

void ShellCore::process_system(const SystemEvent& se) {
  if (se.event == GuiEvent::STEP_REACHED) {
    if (!step_boundary_.empty() && se.step_time_us >= 0) {
      set_status(std::string(se.interrupted ? "Interrupted before the next " : "Reached the next ") +
             step_boundary_ + " at " + time_readout(se.step_time_us) + ".");
      step_boundary_.clear();
    }
    if (se.interrupted) return;  // the requested pause already moved the UI out of Stepping
  }
  step(se.event, se.attrs, UserEventArgs{});
}

void ShellCore::step(GuiEvent e, const EventAttrs& a, const UserEventArgs& args) {
  const FsmStep st = fsm_.apply(e, a);
  history_.push_back(st);
  if (st.outcome == StepOutcome::IGNORED) {
    if (is_user_event(e)) {
      notice(strings_.fmt("status.ignored", {{"event", to_token(e)}, {"state", to_token(st.from)}}));
    }
    return;
  }
  if (st.outcome == StepOutcome::TRANSITION && (e == GuiEvent::NEW || e == GuiEvent::OPEN_SCENARIO ||
      (e == GuiEvent::CLOSE && st.row == 34))) {
    trial_.reset();
    trial_issue_.clear();
  }
  if (st.from != st.to) comparison_refusal_.clear();
  if (st.outcome == StepOutcome::TRANSITION && (e == GuiEvent::NEW || e == GuiEvent::OPEN_SCENARIO || e == GuiEvent::CLOSE ||
                e == GuiEvent::OPEN_PAIR || e == GuiEvent::OPEN_RUN || e == GuiEvent::START)) navigation.reset();
  if (e == GuiEvent::EDIT_VALUE && args.field == UserEventArgs::RunField::POLICY && !args.policy_plugins)
    editor_screens_.run_policy = preparing_candidate();
  act(st, a, args);
  if (exit_.on_step(st) == ExitRule::Action::RAISE_CONFIRMED_STOP) {
    UserEventArgs stop;
    stop.confirm = Answer::YES;
    process_user(GuiEvent::STOP, stop);
  }
}

void ShellCore::start_run(const UserEventArgs& args) {
  StartRequest req = editor().start_request(args.choice, args.path);
  const auto attempted = editor().identity();
  req.scenario_id = attempted.scenario_id;
  req.display_policy = attempted.policy_name;
  req.speed_pm = display_.speed_pm;  // the status-bar speed
  req.config_hash = editor().config_hash();
  // Algorithm 13.4 step 1: <out> lies under session.out_root (13.6.2, which RUN-CONTROL changes), or under the other
  // root the existing-folder question gave.
  req.out_root = args.choice == Choice::OTHER_ROOT && !args.path.empty() ? args.path : session_file_.out_root;
  display_.selection = Selection{};
  display_.seek_us = -1;  // a jump in the last run says nothing about this one
  step_boundary_.clear();
  present_start_ = true;
  std::map<std::int64_t, std::string> names;
  if (const auto preview = editor().preview())
    for (const auto& target : preview->targets) names.emplace(target.target_id, target.label);
  session().start([launch = launcher_.make_run(req), names = std::move(names)](EngineChannels& ch) mutable {
    ch.target_names = std::move(names);
    return launch(ch);
  }, req.gui, true, session_file_.start_paused);
  // A confirmation can start the next run inside a render frame. The previous
  // snapshot and its spans belonged to the channels that start() just released.
  build_view();
}

void ShellCore::act(const FsmStep& st, const EventAttrs& a, const UserEventArgs& args) {
  const bool moved = st.outcome == StepOutcome::TRANSITION;
  if (moved && st.event == GuiEvent::START_OK) starting_speed_.reset();
  switch (st.row) {
    case 1:
      example_job_detail_ = false;
      editor_screens_.run_policy = false;
      editor().create(args);
      apply_gui_pending_ = true;
      break;
    case 2:
      if (moved) {
        editor_screens_.run_policy = false;
        example_job_detail_ = args.show_job_detail;
        apply_gui_pending_ = true;
        add_recent_file(session_file_, args.path);
      } else {
        dialog_ = PendingDialog{DialogKind::OPEN_FAILED, st.event, args, editor().open_messages()};
      }
      break;
    case 3:
    case 4:
    case 33:
      opened_runs(st, args);
      break;
    case 5:
      editor().edit(args);
      break;
    case 10:
      if (st.event == GuiEvent::EDIT_VALUE) {
        editor().edit(args);
      } else {
        editor().restart_validation();
      }
      break;
    case 6:
      editor().save(args);
      editor().record_h_in();
      break;
    case 7:
    case 40:
      editor().save(args);
      editor().restart_validation();
      break;
    case 8:
    case 9:
      if (st.row == 8) editor().record_h_in();
      if (a.valid && apply_gui_pending_ && editor().validated_gui() != nullptr) {  // 13.3.1 first apply moment
        display_.apply_gui(*editor().validated_gui());
        if (starting_speed_) display_.speed_pm = *starting_speed_;
        apply_gui_pending_ = false;
      }
      break;
    case 11:
      start_run(args);
      break;
    case 28:
      rerun_ = RerunVerdict{result_hash_hex(session().outcome() != nullptr ? session().outcome()->result : RunResult{}),
                            {}, false};
      start_run(args);
      break;
    case 15:
      if (preparing_candidate()) trial_issue_ = "Candidate B did not launch. Review the rejection and retry.";
      [[fallthrough]];
    case 12:
    case 29:
    case 38:
      editor().restart_validation();
      break;
    case 16:
      if (preparing_candidate() && candidate_destination_is_a(args)) {
        trial_issue_ = "Choose another output destination to protect Baseline A.";
        break;
      }
      ask_collision(GuiEvent::START, args);
      break;
    case 17:
    case 21:
      session().send(Command{CommandKind::PAUSE, 0, StepFilter::ANY});
      break;
    case 18:
      session().send(Command{CommandKind::RESUME, 0, StepFilter::ANY});
      break;
    case 19:
      if (st.event == GuiEvent::STEP_LOOK) {
        session().send(Command{CommandKind::STEP_LOOK, static_cast<std::int64_t>(args.track), args.filter});
        std::string boundary = args.filter == StepFilter::TRACK ? "tracking observation" : "observation";
        if (args.filter == StepFilter::TRACK_ID) boundary += " for track " + std::to_string(args.track);
        step_boundary_ = std::move(boundary);
      } else {
        session().send(Command{CommandKind::STEP_EVENT, 0, StepFilter::ANY});
        step_boundary_ = "engine event";
      }
      break;
    case 22:
      session().send(Command{CommandKind::STOP, 0, StepFilter::ANY});
      break;
    case 26:
    case 27:
      if (session().outcome() != nullptr) {
        const RunOutcome& o = *session().outcome();
        last_run_id_ = o.run_folder.empty() ? o.result.run_id : o.run_folder;
        last_run_folder_ = o.run_folder;
        completed_ = st.row == 26 ? replay_.read_baseline(o.run_folder) : std::nullopt;
        if (rerun_ && !rerun_->finished) {
          rerun_->new_hash = result_hash_hex(session().outcome()->result);
          rerun_->finished = true;
        }
      }
      if (preparing_candidate()) {
        if (st.row == 27) trial_issue_ = "Candidate B stopped before completion.";
        UserEventArgs pair;
        pair.path = baseline_folder();
        pair.path2 = last_run_folder_;
        if (follow_completion && !keep_run_view && st.row == 26 && !pair.path2.empty() && pair.path != pair.path2) raise(GuiEvent::OPEN_PAIR, pair);
      }
      if (follow_completion && !keep_run_view) open_requests_.push_back(ScreenId::RESULTS);
      break;
    case 32:
      if (!preparing_candidate()) editor().clear_policy_override();
      editor_screens_.run_policy = preparing_candidate();
      editor().restart_validation();
      break;
    case 30:
    case 31:
      editor_screens_.run_policy = preparing_candidate();
      if (st.row == 30) editor().next_seed();
      else editor().next_run();
      editor().restart_validation();
      break;
    case 34:
      if (moved) {
        editor().close();
        session().reset();
        display_.selection = Selection{};
        last_run_folder_.clear();
      }
      break;
    case 35:
      indexed_destination_.reset();
      recording_error_.reset();
      if (side_recording_) {
        side_recording_->close();
        side_recording_.reset();
        replay_folder_ = std::move(parent_pair_folder_);
        display_ = std::move(*pair_display_);
        pair_display_.reset();
        replay_viewpoint_.reset();
        apply_replay_gui_pending_ = pair_gui_pending_;
        break;
      }
      guided_pair_ = false;
      replay_service().close();
      if (child_display_) {
        display_ = std::move(*child_display_);
        child_display_.reset();
      }
      replay_folder_.clear();
      replay_viewpoint_.reset();
      apply_replay_gui_pending_ = false;
      break;
    default:
      break;
  }
}

}  // namespace sim::gui
