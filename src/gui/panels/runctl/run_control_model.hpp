// SPDX-License-Identifier: MIT
// Headless model of the RUN-CONTROL screen (CH13 13.2.4): the facts it shows, which control is enabled in which state
// (13.2.4 changeable states, 13.3a.2, 13.3.1, 13.3.6), what each control asks the shell to do, the seed and run-index
// boxes, the twelve speed steps, the engine-speed and wall-clock meters, and every text of the screen with its exact
// copy string (13.4.4). The ImGui screen (run_control_panel.cpp) only lays these out.
#pragma once

#include <cstddef>
#include <cstdint>
#include "gui/model/engine_rate.hpp"
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/gui_fsm.hpp"
#include "gui/model/run_result.hpp"
#include "gui/model/session.hpp"
#include "gui/model/shell_actions.hpp"
#include "gui/model/shell_core.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui::runctl {

inline constexpr std::int64_t kSeedMax = 9'223'372'036'854'775'807;  // run.master_seed, int64 (CH10 10.2.7)
inline constexpr std::int64_t kRunIndexMax = 4'294'967'295;          // 2^32 - 1

struct ResultFacts {           // RunResult of the last finished run (CH02 2.4.5)
  RunStatus status = RunStatus::OK;
  RejectRule reject = RejectRule::NONE;
  std::string hash_hex;        // 64 lower-case hex digits; all zero without a folder
  std::string run_id;          // empty without a folder
};

// Everything the screen shows in one frame. The view-model part comes from PanelContext::vm; the rest from the shell
// (run_control_source.hpp).
struct RunControlFacts {
  GuiState state = GuiState::EMPTY;
  ViewSource source = ViewSource::NONE;
  Theme theme = Theme::DARK;
  // Identity: the open scenario (EDIT, READY) or the run's RunStatic. Empty scenario_id: no scenario.
  std::string scenario_id;
  std::int64_t master_seed = 0;
  std::uint32_t run_index = 0;
  std::string config_hash;     // H_cfg of the validated configuration (Algorithm 13.4 step 1); empty while unknown
  std::string out_root;        // session.out_root
  std::int64_t speed_pm = 1000;  // status-bar speed, the speed of the next Start (13.3.1)
  std::size_t n_selected = 0;  // selected tracks (13.2.0 selection)
  TrackId selected_track = 0;  // the selected track when n_selected = 1
  // Live run (snapshot header), replay clock, record stores.
  const SnapshotHeader* head = nullptr;
  Time t_disp_us = -1;
  Time t_end_us = -1;          // T_end; -1 without RunStatic
  std::int64_t wall_us = 0;    // this frame
  std::uint64_t consumed = 0;  // snapshots the render side took
  std::uint64_t missed = 0;    // records lost to ring overflow (13.3b.6)
  bool display_failed = false;
  // Result of the last finished run and the RERUN_SAME memory (13.3a.2).
  std::optional<ResultFacts> result;
  std::optional<RerunVerdict> rerun;
  // The existing-folder question of 13.3a.2 is open (after START_FOLDER_EXISTS, before RERUN_SAME).
  bool folder_question = false;
  UserEventArgs::StartChoice question_choice = UserEventArgs::StartChoice::NONE;  // choice of the Start that collided
  std::string question_root;   // OTHER_ROOT root of that Start
};

inline bool step_ready(const ViewModel& vm) noexcept {
  return vm.state == GuiState::PAUSED && vm.head && vm.head->run_state == RunState::PAUSED;
}

inline bool step_track_available(const ViewModel& vm) noexcept {
  if (!vm.selection || vm.selection->tracks.size() != 1) return false;
  for (const auto& track : vm.tracks) if (track.id == vm.selection->tracks.front()) return true;
  return false;
}

// The controls of the 13.2.4 table.
enum class Control : std::uint8_t {
  SEED, RUN_INDEX, OUT_ROOT, START, PAUSE_RESUME, STEP_LOOK, STEP_TRACK_LOOK, STEP_SELECTED_TRACK, STEP_EVENT, STOP, SPEED
};
inline constexpr std::size_t kControlCount = 11;

// 13.2.4 changeable states through the state machine: a button is enabled when its event is defined in the state
// (GuiFsm::defined), boxes follow the edit lock of 13.3.1, Step selected track also needs exactly one selected track
// (13.3.6). Pause / Resume follows rows 17, 18 and 21 (Pause also ends a step in STEPPING).
bool control_enabled(Control c, const RunControlFacts& f) noexcept;

// What one control asks of the shell.
struct Intent {
  enum class Kind : std::uint8_t { RAISE, SET_SPEED, COPY };
  Kind kind = Kind::RAISE;
  GuiEvent event = GuiEvent::START;  // RAISE
  UserEventArgs args;                // RAISE
  std::int64_t speed_pm = 0;         // SET_SPEED
  std::string text;                  // COPY: the exact string
};
// The intent of pressing a button (START, PAUSE_RESUME, the four steps, STOP); nullopt when it is disabled or not a
// button. Stop asks first (13.3.7): the intent carries Answer::ASK.
std::optional<Intent> press(Control c, const RunControlFacts& f);
// A step of the speed list (13.2.4); nullopt when s_pm is not one of the twelve steps or is the speed already set.
std::optional<Intent> choose_speed(std::int64_t s_pm, const RunControlFacts& f);
// Ctrl+C or the Copy button (13.4.4): nullopt for a value that cannot be copied (empty exact string).
std::optional<Intent> copy(std::string exact);
// A committed seed or run-index box (13.2.4): EDIT_VALUE with RunField set, which sets no dirty flag (13.3a.4).
// nullopt when the box is locked or the value did not change.
std::optional<Intent> edit_box(Control box, std::int64_t value, const RunControlFacts& f);
void apply(const Intent& in, ShellActions& actions);

// The box text as typed, checked: decimal int64 (13.2.2) and the range of the box.
struct BoxCommit {
  bool ok = false;
  std::int64_t value = 0;
  std::string error_key;  // string-table key of the message; empty when ok
};
BoxCommit commit_seed(std::string_view text);
BoxCommit commit_run_index(std::string_view text);
// session.out_root must be a non-empty string (13.6.2).
BoxCommit commit_out_root(std::string_view text);

// Speed list (13.2.4): index of s_pm among the twelve steps, or nullopt; the label "×0.1" ... "×1000" or the word for
// the maximum. An off-list value (gui.pacing.speed_permille = 750) is shown as its own factor.
std::optional<std::size_t> speed_index(std::int64_t s_pm) noexcept;
std::string speed_label(std::int64_t s_pm, const Strings& str);

// Per-run memory of the screen: the engine-rate samples and the wall clock of the first snapshot of the run.
// SPEC-GAP: the snapshot header has no run-start wall time; elapsed wall time counts from the first header the screen saw.
class RunClock {
 public:
  // Feeds the frame's header. A different RunStatic or a lower seq starts a new run.
  void observe(const RunStatic* rs, const SnapshotHeader* head);
  // Wall time since the run's first snapshot: up to this frame while the engine runs, up to the END snapshot after.
  std::optional<std::int64_t> elapsed_us(const RunControlFacts& f) const noexcept;
  const EngineRateMeter& meter() const noexcept { return meter_; }

 private:
  const RunStatic* rs_ = nullptr;
  std::uint64_t last_seq_ = 0;
  std::optional<std::int64_t> start_wall_;
  EngineRateMeter meter_;
};

// t_disp / T_end clamped to [0, 1]; nullopt without T_end.
std::optional<double> progress_fraction(Time t_disp_us, Time t_end_us) noexcept;

// Values that Ctrl+C copies (13.3.6, 13.4.4): the value under the mouse or the clicked one, else the result hash.
enum class Field : std::uint8_t {
  STATE, SEED, RUN_INDEX, OUT_ROOT, RUN_FOLDER, SPEED, T_DISP, T_END, WALL, ENGINE_SPEED, LAG, DROP, PUBLISHED,
  CONSUMED, MISSED, RESULT_RUN, STATUS, HASH, RERUN_VERDICT, RERUN_OLD, RERUN_NEW, STOP, FOLDER_EXISTS
};
inline constexpr std::size_t kFieldCount = 23;

struct Row {
  Field field = Field::STATE;
  std::string label;
  std::string text;          // screen text (13.4.4 display rules), unit included
  std::string exact;         // exact copy; empty when the value cannot be copied
  bool muted = false;        // a note or a placeholder rather than a value
  bool wrap = false;         // long value (path, hash, message): wrap instead of cutting
};

struct Section {
  std::string title;
  std::vector<Row> rows;
};

struct ScreenText {
  Section run;                       // state, seed, run index, output root, run folder, speed
  Section progress;                  // display time, T_end, wall time, engine speed (the bar: `fraction`)
  Section lag;                       // Lambda_w, Lambda_drop (live runs)
  Section snapshots;                 // published, consumed, records missed (live runs)
  Section result;                    // run, status, hash, rerun verdict, stop
  std::optional<std::string> folder_note;  // the run folder has an unknown part (no H_cfg yet): its tooltip
  std::optional<std::string> question;     // the existing-folder question is open: which folder exists
  std::optional<std::string> display_note; // the observer stopped publishing (13.1.3 display stopped)
  std::optional<double> fraction;          // progress bar t_disp / T_end
  std::string empty_progress;        // shown when the progress section has no row
  std::string empty_result;          // shown when the result section has no row
};

ScreenText screen_text(const RunControlFacts& f, const RunClock& clock, const Strings& str);
// The exact copy string of a field in the screen text; empty when the field is absent or cannot be copied.
std::string exact_of(const ScreenText& t, Field field);

// Button labels and the 13.3.6 key of each control (key names are not translated); the tooltip of a control (its key,
// and for the seed and run-index boxes the 13.2.4 bullets or why they are locked).
std::string control_label(Control c, const RunControlFacts& f, const Strings& str);
std::string_view control_key(Control c) noexcept;
std::string control_tip(Control c, const RunControlFacts& f, const Strings& str);

// Buttons flow onto the next line when the next one does not fit: true when an item of width w still fits after the
// previous item, which ends at prev_right, with the item spacing, inside the right edge.
constexpr bool fits_on_line(float prev_right, float spacing, float w, float right) noexcept {
  return prev_right + spacing + w <= right;
}

}  // namespace sim::gui::runctl
