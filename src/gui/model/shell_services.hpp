// SPDX-License-Identifier: MIT
// What the application shell needs from the work packages that are not part of it: the scenario editor and its
// validation loop (13.2.1-13.2.3, 13.3.3, 13.3.4, Algorithm 13.3), the run start (Algorithm 13.4 with run_one and the
// GuiObserver), and replay / compare (13.2.13, 13.2.15). The shell owns the state machine: it asks these services for
// the condition attributes of 13.3a.2, applies the row, then calls the service for the row's "Action" column.
// pharos_gui and the shell self-test use the demo implementations in demo_services.hpp.
#pragma once

#include <cstdint>
#include <span>
#include <memory>
#include <string>
#include <vector>

#include <pharos/types.hpp>

#include "gui/command_queue.hpp"
#include "gui/model/engine_session.hpp"
#include "gui/model/gui_fsm.hpp"
#include "gui/model/gui_params.hpp"
#include "gui/model/navigation.hpp"
#include "gui/model/validation_message.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui {

// Arguments of one user event, from a menu, a panel, the keyboard or a script (13.3b.9 [[step]] keys).
struct UserEventArgs {
  enum class RunField : std::uint8_t { NONE, SEED, RUN_INDEX, POLICY };       // EDIT_VALUE of a RUN-CONTROL box (13.2.4)
  enum class Answer : std::uint8_t { ASK, YES, NO };                    // confirmation (13.3.7)
  enum class StartChoice : std::uint8_t { NONE, OVERWRITE, OTHER_ROOT };  // 13.3a.2 overwrite dialog

  struct ReplayDestination {
    Time time;
    Selection selection;
    ScreenId screen = ScreenId::GANTT;
  };
  std::optional<ReplayDestination> replay_destination;
  std::string path;                  // NEW template; OPEN_SCENARIO, OPEN_RUN, OPEN_PAIR (first); SAVE ("" = current
                                     // path); OTHER_ROOT: the other output root
  bool show_job_detail = false;
  std::optional<std::vector<std::string>> policy_plugins;  // POLICY: null restores the scenario value
  std::optional<std::vector<std::string>> policy_delivery_order;  // When supplied, restores the recorded order.
  std::string path2;                 // OPEN_PAIR second folder
  std::string key;                   // EDIT_VALUE configuration path (CH10 10.1.3)
  std::string text;                  // EDIT_VALUE one TOML value; NEW and SAVE: the new meta.id
  RunField field = RunField::NONE;   // set: EDIT_VALUE of the seed / run-index box (does not set dirty)
  std::int64_t value = 0;            // the box value
  StepFilter filter = StepFilter::ANY;  // STEP_LOOK
  TrackId track = 0;                 // STEP_LOOK with TRACK_ID
  Answer confirm = Answer::ASK;      // STOP, CLOSE: ASK opens the dialog; scripts and the self-test answer
  StartChoice choice = StartChoice::NONE;  // START after START_FOLDER_EXISTS, RERUN_SAME
};

// Algorithm 13.4 step 1 inputs (RunSpec differs from --run only in mode, out_root, overwrite).
struct StartRequest {
  std::string scenario_file;
  std::int64_t master_seed = 0;
  std::uint32_t run_index = 0;
  std::string out_root;            // <out_root>/h<hex12(H_cfg)> is formed from it (EQ-13-006)
  std::optional<std::string> policy_assignment;
  bool overwrite = false;
  std::int64_t speed_pm = 1000;    // the status-bar speed
  GuiParams gui;                   // display values for the validated scenario
  // H_cfg recorded with H_in, from which Algorithm 13.4 step 1 forms <out> (13.3.4): 64 lower-case hex digits; empty
  // when unknown (demo editor).
  std::string config_hash;
  std::string scenario_id, display_policy;
};

// Identity of the open scenario for the status bar before a run exists.
struct ScenarioIdentity {
  std::string scenario_id;
  std::int64_t master_seed = -1;  // no seed is available until one is supplied by the scenario or run control
  std::uint32_t run_index = 0;
  std::string policy_name;
};

namespace editor { class EditorService; }

// Immutable evidence from the completed run. Input digests exclude the two generated TOML files.
struct TrialBaseline {
  std::string folder, manifest_hash, config_hash, result_hash;
  ScenarioIdentity identity;
  std::vector<std::string> components;
  std::vector<std::pair<std::string, std::string>> inputs;
  std::optional<std::vector<std::string>> delivery_order;
};

class IEditorService {
 public:
  virtual ~IEditorService() = default;
  // Row 2 condition: reads the file, runs S0 (CH10 10.1.5) on it alone; on success the document is loaded.
  virtual bool open(const std::string& path) = 0;
  virtual bool prepare_open(const std::string& path) = 0;
  virtual bool accept_open(const std::string& path) { return open(path); }
  virtual std::vector<std::string> open_messages() const = 0;  // S0 message rows of the failed open (dialog)
  virtual void create(const UserEventArgs& args) = 0;          // row 1: new from template
  virtual void edit(const UserEventArgs& args) = 0;            // rows 5, 10
  struct SaveCheck {
    bool valid = false, same_bytes = false, same_folder = false, same_path = false;
  };
  virtual SaveCheck check_save(const UserEventArgs& args) const = 0;  // rows 6, 7, 39, 40 conditions
  virtual void save(const UserEventArgs& args) = 0;             // writes the file (rows 6, 7, 40)
  virtual bool hashes_match() const = 0;                        // rows 11, 12, 28, 29: file hash = H_in
  virtual void record_h_in() = 0;                               // rows 6, 8
  virtual Destination validation_destination(std::size_t index) const {
    Destination to{ScreenId::SCENARIO, DestinationKind::MESSAGE};
    const auto messages = validation_messages();
    if (index < messages.size()) {
      const auto& m = messages[index];
      to.detail = m.rule + "  " + m.source + "  " + m.path + "  " + m.text;
    }
    return to;
  }
  virtual std::optional<ScreenId> field_screen(std::string_view) const { return {}; }
  virtual std::unique_ptr<IEditorService> candidate_editor() const { return {}; }
  virtual editor::EditorService* panel_editor() { return nullptr; }
  // Whether the file and its presets are A's inputs and resolve to A's settings. *other_settings becomes true when
  // the inputs are A's but this program resolves them to other settings.
  virtual bool verified_source(const TrialBaseline&, const std::string&, bool* /*other_settings*/ = nullptr) const {
    return false;
  }
  virtual std::vector<std::string> effective_components() const { return {}; }
  virtual std::string copy_candidate(const TrialBaseline&, const UserEventArgs&) { return "No scenario is open."; }
  virtual bool has_policy_override() const { return false; }
  virtual void clear_policy_override() {}
  virtual bool save_requires_copy() const { return needs_new_id(); }
  virtual bool needs_new_id() const { return false; }
  virtual std::string_view id_error(std::string_view) const { return {}; }
  virtual bool validating() const noexcept { return false; }
  virtual void restart_validation() = 0;
  virtual bool has_unsaved_edits() const = 0;                   // row 34 confirmation
  virtual void close() = 0;                                     // row 34
  virtual bool can_next_seed() const = 0;                       // M < 2^63 - 1 (13.3a.2)
  virtual bool can_next_run() const = 0;                        // rho < 2^32 - 1
  virtual void next_seed() = 0;                                 // row 30
  virtual void next_run() = 0;                                  // row 31
  // Validation worker results and the file watch, as system events (VALIDATION_DONE, FILES_CHANGED).
  virtual void poll(std::int64_t wall_us, std::vector<SystemEvent>& out) = 0;
  virtual const GuiParams* validated_gui() const = 0;           // GuiParams of the last passed validation, or nullptr
  virtual ScenarioIdentity identity() const = 0;
  virtual std::string file_path() const = 0;  // UTF-8 path of the open scenario file; empty when never saved
  virtual StartRequest start_request(const UserEventArgs::StartChoice choice, const std::string& other_root) const = 0;
  virtual std::shared_ptr<const PreviewData> preview() const = 0;
  // H_cfg recorded with H_in (Algorithm 13.4 step 1); empty when none. ShellCore puts it into the start request.
  virtual std::string config_hash() const { return {}; }
  // The messages of the current validation in EVENTS format (13.3.4). A document change can clear them.
  virtual std::span<const ValidationMessage> validation_messages() const { return {}; }
  // 13.3.7 "save a commented file to the same path": true when SAVE with these arguments overwrites a commented file that
  // has not been saved by this program yet; the shell then asks first and calls answer_comment_question() on yes.
  virtual bool comment_question_due(const UserEventArgs& /*save_args*/) const { return false; }
  virtual void answer_comment_question() {}
};

class IRunLauncher {
 public:
  virtual ~IRunLauncher() = default;
  // Algorithm 13.4 step 2: the function the engine thread runs (run_one(spec, shared, &gui_observer)).
  virtual EngineSession::RunFn make_run(const StartRequest& req) = 0;
};

namespace replay {
struct ReplayBookmark {
  std::string folder, manifest_hash;
  Time time = 0;
  std::int64_t speed_pm = 1000;
  std::optional<std::size_t> event_row;
};
}

class IReplayService {
 public:
  virtual ~IReplayService() = default;
  virtual std::optional<TrialBaseline> read_baseline(const std::string&) const { return {}; }
  virtual bool open_run(const std::string& folder) = 0;                         // row 3 condition (13.2.15 checks)
  virtual bool open_pair(const std::string& a, const std::string& b) = 0;       // row 4 condition (13.2.13 checks)
  virtual std::string last_error() const = 0;
  virtual void close() = 0;                                                     // row 35: drop the index
  // REPLAY / COMPARE: fills the view model at the replay clock (13.2.15 view-model source table).
  virtual void fill(ViewModel& vm, std::int64_t wall_us) = 0;
  // GuiParams of the opened run (run A of a pair) to apply at OPEN_RUN / OPEN_PAIR (13.3.1); nullptr until it is indexed.
  virtual const GuiParams* run_gui() const { return nullptr; }
  // The replay clock (13.2.15): the status-bar speed and keys (13.3.6), and seek_time() of a screen (13.2.10).
  virtual void set_speed(std::int64_t /*s_pm*/, std::int64_t /*wall_us*/) {}
  virtual void seek(Time /*t_us*/, std::int64_t /*wall_us*/) {}
  virtual void toggle(std::int64_t /*wall_us*/) {}
};

class ShellCore;

// The services of one GUI process, made by the program after the session file was read (CH02 Algorithm 2.4
// GUI_MAIN): the real set on the engine (app/run_launcher.hpp) or the demo set with the fake run source
// (demo_services.hpp). The object outlives the shell that uses it.
class IGuiServices {
 public:
  virtual ~IGuiServices() = default;
  virtual IEditorService& editor() = 0;
  virtual IRunLauncher& launcher() = 0;
  virtual IReplayService& replay() = 0;
  // Called once after the shell exists (for example to give the editor screens their link).
  virtual void attach(ShellCore& /*shell*/) {}
  // True for the demo services (demo editor and fake run source).
  virtual bool stand_ins() const { return false; }
};

}  // namespace sim::gui
