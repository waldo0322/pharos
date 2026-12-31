// SPDX-License-Identifier: MIT
// Headless core of the application shell: owns the state machine (13.3a), the display state shared by all screens,
// the engine session and the view model, turns user and system events into state-machine steps with the condition
// attributes of 13.3a.2, runs the row actions through the services, keeps the confirmation dialogs of 13.3.7 pending
// until they are answered, applies the exit rules, and keeps the status-line notices. The window shell draws it;
// tests drive it without a window.
#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "gui/model/editor_link.hpp"
#include "gui/model/engine_session.hpp"
#include "gui/model/gui_fsm.hpp"
#include "gui/model/run_info.hpp"
#include "gui/model/screen_id.hpp"
#include "gui/model/session.hpp"
#include "gui/model/shell_actions.hpp"
#include "gui/model/shell_services.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui {

// SAVE_COMMENTED: 13.3.7 "save a file with comments to the same path" before File > Save and Ctrl+S.
enum class DialogKind : std::uint8_t { STOP, EXIT_RUNNING, DISCARD_EDITS, OVERWRITE, OPEN_FAILED, SAVE_COMMENTED };

struct PendingDialog {
  DialogKind kind = DialogKind::STOP;
  GuiEvent event = GuiEvent::STOP;     // the user event that waits for the answer
  UserEventArgs args;
  std::vector<std::string> messages;   // OPEN_FAILED: the S0 message rows
  struct Destination {
    std::string folder, canonical, marker;
    std::filesystem::file_time_type folder_time{}, manifest_time{};
    bool exists = false, readable = false;
    bool operator==(const Destination&) const = default;
  } destination;
};

struct Notice {
  std::string text;
  std::int64_t wall_us = 0;
  unsigned count = 1;
  std::string local_time;
  std::vector<std::string> folders;
  bool current = true;  // false once a later open succeeded: a refused open is no longer news on the notice line
};

// The shell is also the editor link of the three editor screens (gui/model/editor_link.hpp: the screens find the
// editor service by a dynamic_cast of their ShellActions). The demo editor leaves the link empty.
class ShellCore final : public ShellActions, public editor_panels::EditorLink {
 public:
  ShellCore(IWallClock& clock, IEditorService& editor, IRunLauncher& launcher, IReplayService& replay,
            const Session& session);
  ShellCore(const ShellCore&) = delete;
  ShellCore& operator=(const ShellCore&) = delete;

  // editor_panels::EditorLink. The program sets the screens' data once, after it built the editor service.
  editor_panels::EditorScreens editor_screens() override {
    auto screens = editor_screens_;
    if (candidate_editor_) screens.editor = candidate_editor_->panel_editor();
    screens.protected_inputs = protected_inputs();
    return screens;
  }
  void set_editor_screens(editor_panels::EditorScreens s) { editor_screens_ = std::move(s); }

  // ShellActions. User events are queued and applied in end_frame(), so every screen of a frame sees one state.
  void raise(GuiEvent user_event, const UserEventArgs& args) override;
  void set_speed(std::int64_t s_pm) override;
  void set_truth_shown(bool shown) override {
    if (apply_replay_gui_pending_) replay_viewpoint_ = shown;
    display_.truth_shown = shown;
    if (!shown) display_.selection.targets.clear();
  }
  void set_selection(std::vector<TrackId> tracks, std::vector<std::int64_t> targets) override;
  void open_screen(ScreenId id) override {
    if (!protected_inputs() && id == ScreenId::POLICY && navigation && navigation->to.screen == id &&
        (navigation->to.kind == DestinationKind::SECTION ||
         (navigation->to.kind == DestinationKind::FIELD && navigation->to.path != "policy.plugins")))
      editor_screens_.run_policy = false;
    open_requests_.push_back(id);
  }
  void reveal_validation(std::size_t index) override { reveal(editor().validation_destination(index)); }
  void copy_text(std::string exact) override { clipboard_ = std::move(exact); }
  void seek_time(Time t_us) override;
  bool set_out_root(const std::string& root_utf8) override;

  // Window close (13.3a.2 exit rules, 13.3.7): asks first while a run exists or edits are unsaved.
  void request_exit();
  // Answers the pending dialog. yes = the non-default button; choice / other_root: the OVERWRITE dialog.
  void save_commented_as_new();
  void answer_dialog(bool yes, UserEventArgs::StartChoice choice = UserEventArgs::StartChoice::NONE,
                     const std::string& other_root = {});

  // Frame: system events in the 13.3b.10 order, then the services; builds the view model at wall time w.
  void begin_frame(std::int64_t w, bool startup_layout_ready = true);
  void end_frame();  // applies the queued user events

  // Read side.
  GuiState state() const noexcept { return fsm_.state(); }
  const ViewModel& view() const noexcept { return view_; }
  const DisplayState& display() const noexcept { return display_; }
  ScenarioIdentity identity() const;
  std::string file_path() const { return editor().file_path(); }
  // H_cfg recorded with H_in (Algorithm 13.4 step 1, the h<hex12> folder of EQ-13-006); empty when unknown.
  std::string config_hash() const { return editor().config_hash(); }
  void save_before_discard();
  void cancel_discard_save();
  void finish_discard_save();
  bool save_requires_copy() const { return editor().save_requires_copy() || protected_inputs(); }
  bool needs_new_id() const { return editor().needs_new_id(); }
  std::string_view id_error(std::string_view id) const { return editor().id_error(id); }
  std::string_view setup_status() const;
  bool validating() const noexcept { return editor().validating(); }
  bool discard_for_exit() const { return dialog_for_exit_; }
  void open_example(bool busy = false);
  std::string start_blocker() const;
  void preview_collision_root(const std::string& root);
  bool protects_baseline(const UserEventArgs& args) const { return preparing_candidate() && candidate_destination_is_a(args); }
  void set_starting_speed(std::optional<std::int64_t> speed);
  std::optional<std::int64_t> starting_speed() const { return starting_speed_; }
  bool follow_completion = true;
  void select_run_policy() { editor_screens_.run_policy = true; }
  bool selecting_run_policy() const { return editor_screens_.run_policy; }
  bool protected_inputs() const { return preparing_candidate() && !trial_->modified; }
  bool modified_trial() const { return trial_ && trial_->modified; }
  bool has_policy_override() const { return editor().has_policy_override(); }
  void change_policy_for_comparison(const std::string& saved_folder = {});
  bool locate_trial_source(const std::string& source);
  void retry_candidate();
  void reset_candidate();
  void restore_random_inputs();
  void leave_trial();
  void run_independently();
  bool make_candidate_copy(const UserEventArgs& args);
  bool choosing_policy() const { return trial_.has_value(); }
  bool preparing_candidate() const { return trial_ && !trial_->source.empty() && candidate_editor_; }
  const TrialBaseline* baseline() const { return trial_ ? &trial_->a : nullptr; }
  const std::string& candidate_folder() const { return candidate_folder_; }
  const std::string& baseline_folder() const {
    static const std::string empty;
    return trial_ ? trial_->a.folder : empty;
  }
  const std::string& trial_issue() const { return trial_issue_; }
  std::vector<std::string> candidate_components() const { return editor().effective_components(); }
  bool baseline_intact();
  bool random_inputs_match() const;
  bool policy_changed() const;
  bool guided_pair() const { return guided_pair_; }
  bool take_trial_return() { return std::exchange(trial_return_, false); }
  void restore_selection(const Selection& selection) { display_.selection = selection; }
  void restore_inspection(Time time, std::uint64_t epoch) { display_.seek_us = time; display_.seek_epoch = epoch; }
  bool keep_run_view = false;
  std::optional<ScreenId> field_screen(std::string_view path) const { return editor().field_screen(path); }
  bool has_unsaved_edits() const { return editor().has_unsaved_edits(); }
  const std::optional<PendingDialog>& dialog() const noexcept { return dialog_; }
  const std::string& step_boundary() const noexcept { return step_boundary_; }
  const std::deque<Notice>& notices() const noexcept { return notices_; }
  bool quit() const noexcept { return quit_; }
  bool exiting() const noexcept { return exit_.requested(); }
  const std::vector<FsmStep>& history() const noexcept { return history_; }
  EngineSession& session() noexcept { return candidate_session_ ? *candidate_session_ : session_; }
  const EngineSession& session() const noexcept { return candidate_session_ ? *candidate_session_ : session_; }
  Strings& strings() noexcept { return strings_; }
  const Strings& strings() const noexcept { return strings_; }
  Session& session_file() noexcept { return session_file_; }
  std::vector<ScreenId> take_open_requests();
  std::optional<std::string> take_clipboard();
  bool can_next_seed() const { return editor().can_next_seed(); }
  bool can_next_run() const { return editor().can_next_run(); }
  const std::optional<RerunVerdict>& rerun() const noexcept { return rerun_; }
  void notice(std::string text, std::string folder = {});
  void set_status(std::string text) { status_message_ = {std::move(text), wall_us_}; }
  const Notice& status_message() const { return status_message_; }
  // The run view exposes the flag from IGuiServices::stand_ins.
  void set_stand_in_services(bool yes) noexcept { stand_ins_ = yes; }
  bool stand_in_services() const noexcept { return stand_ins_; }
  // session.toml must be written again (out_root changed by a screen or by the existing-folder question).
  bool take_session_changed() noexcept { return std::exchange(session_changed_, false); }
  const std::string& comparison_refusal() const noexcept { return comparison_refusal_; }
  void dismiss_comparison_refusal() { comparison_refusal_.clear(); }
  struct RecordingError { std::string folder, message; std::optional<UserEventArgs::ReplayDestination> destination; };
  const auto& recording_error() const { return recording_error_; }
  bool take_replaced_recording() { return std::exchange(recording_replaced_, false); }
  void dismiss_recording_error() { recording_error_.reset(); }
  IReplayService& replay_service() noexcept { return side_recording_ ? *side_recording_ : replay_; }
  std::function<std::unique_ptr<IReplayService>()> make_side_recording;

 private:
  struct Queued {
    GuiEvent event;
    UserEventArgs args;
  };
  void process_user(GuiEvent e, UserEventArgs args);
  void process_system(const SystemEvent& se);
  void step(GuiEvent e, const EventAttrs& a, const UserEventArgs& args);
  void act(const FsmStep& s, const EventAttrs& a, const UserEventArgs& args);
  void start_run(const UserEventArgs& args);
  PendingDialog::Destination destination(const std::string& root) const;
  void ask_collision(GuiEvent event, const UserEventArgs& args);
  void build_view();
  void fill_run_info();
  void opened_runs(const FsmStep& st, const UserEventArgs& args);

  IEditorService& editor() const { return candidate_editor_ ? *candidate_editor_ : editor_; }
  void finish_leave();
  bool commit_trial_edits();
  bool candidate_destination_is_a(const UserEventArgs& args) const;
  bool check_candidate_start(const UserEventArgs& args);
  bool choose_source(const std::string& source);
  struct Trial {
    TrialBaseline a;
    std::string source;
    bool modified = false;
    bool other_settings = false;   // A's inputs were found, but this program resolves them to other settings
  };
  struct TrialOrigin {
    GuiFsm fsm;
    DisplayState display;
    std::string last_id, last_folder;
    std::optional<RerunVerdict> rerun;
    std::optional<TrialBaseline> completed;
    bool run_policy, example_detail, apply_gui;
    std::unique_ptr<IEditorService> editor;
    std::unique_ptr<EngineSession> session;
  };
  IWallClock& clock_;
  IEditorService& editor_;
  IRunLauncher& launcher_;
  IReplayService& replay_;
  Session session_file_;
  Strings strings_;
  GuiFsm fsm_;
  ExitRule exit_;
  DisplayState display_;
  EngineSession session_;
  LiveViewBuilder live_;
  std::shared_ptr<const PreviewData> frame_preview_;
  std::vector<ValidationMessage> frame_validation_;
  ViewModel view_;
  std::vector<Queued> queue_;
  std::optional<PendingDialog> dialog_, discard_after_save_;
  std::deque<Notice> notices_;
  Notice status_message_;
  std::string step_boundary_;
  std::vector<FsmStep> history_;
  std::vector<ScreenId> open_requests_;
  std::optional<std::string> clipboard_;
  std::int64_t wall_us_ = 0;
  bool present_start_ = false;
  bool recording_replaced_ = false;
  std::optional<RecordingError> recording_error_;
  std::optional<ScreenId> indexed_destination_;
  bool apply_gui_pending_ = false;  // 13.3.1: apply GuiParams at the first passed validation after an open
  bool quit_ = false;
  bool dialog_for_exit_ = false;    // the DISCARD_EDITS dialog answers a window close
  std::string last_run_id_;         // the folder REPLAY_THIS and COMPARE_WITH open: the run folder of the last run
                                    // (RunOutcome::run_folder), else its run_id
  std::string last_run_folder_;     // ViewModel::run_folder in FINISHED, ABORTED: RunOutcome::run_folder
  std::string view_out_root_;       // ViewModel::out_root: session.out_root as it was when the view was built
  std::string view_run_folder_;     // ViewModel::run_folder: the folder as it was when the view was built
  bool example_job_detail_ = false;
  std::optional<TrialBaseline> completed_;
  std::optional<Trial> trial_;
  std::vector<TrialOrigin> trial_origins_;
  std::unique_ptr<IEditorService> candidate_editor_;
  std::unique_ptr<EngineSession> candidate_session_;
  std::string trial_issue_;
  bool guided_pair_ = false, trial_return_ = false, leave_pending_ = false;
  std::string candidate_folder_;
  std::string comparison_refusal_;
  std::string replay_folder_;       // ViewModel::run_folder in REPLAY, COMPARE: the folder opened (folder A)
  std::optional<DisplayState> child_display_, pair_display_;
  std::unique_ptr<IReplayService> side_recording_;
  std::string parent_pair_folder_;
  bool pair_gui_pending_ = false;
  std::optional<bool> replay_viewpoint_;
  bool apply_replay_gui_pending_ = false;  // 13.3.1: apply the run's GuiParams once the replay index is ready
  std::optional<std::int64_t> starting_speed_;
  std::optional<RerunVerdict> rerun_;
  editor_panels::EditorScreens editor_screens_;
  RunInfo run_info_;
  bool stand_ins_ = false;
  bool session_changed_ = false;
};

}  // namespace sim::gui
