// SPDX-License-Identifier: MIT
// The view model of CH13 (13.2.15): what every screen reads. Live runs fill it from the
// snapshot and the record stores, replay fills the same members from run-folder files, and COMPARE draws two of
// them, so a screen keeps no global state and reads nothing else. All members are read-only for screens; changes
// (selection, truth display, speed) go through the shell actions (src/gui/app/panel.hpp).
//
// Lifetime: spans and pointers are valid for the frame in which the shell built the view model.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/gui_fsm.hpp"
#include "gui/model/gui_params.hpp"
#include "gui/model/record_store.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/snapshot.hpp"
#include "gui/model/validation_message.hpp"

namespace sim::gui {

namespace compare {
class CompareSession;  // gui/panels/compare/compare_session.hpp
}
namespace replay {
class ReplayService;   // gui/replay/replay_service.hpp
}
struct RunInfo;        // gui/model/run_info.hpp
struct ViewModel;

enum class ViewSource : std::uint8_t { NONE, LIVE, REPLAY };

// Cross-screen selection (13.2.0): TrackIds; in the analyst view also TargetIds.
struct Selection {
  std::vector<TrackId> tracks;
  std::vector<std::int64_t> targets;
  bool has_track(TrackId id) const noexcept;
  bool has_target(std::int64_t id) const noexcept;
};

// One beam wedge of PPI (13.2.5) and DUMP_VIEW `wedges`: dwell start, aim and gate centre.
struct Wedge {
  Time t_us = 0;          // dwell start
  double r_hat_m = 0.0;
  double b_hat_rad = 0.0;
  double e_hat_rad = 0.0;
  bool running = false;   // a started dwell of the running look (its dwells.csv row has not arrived)
  std::optional<JobKindCode> kind;  // Recorded look, when the recording identifies its job.
  Time dwell_us = 0;      // length of the dwell; 0: unknown
};

// The final record of one track of a run folder (13.2.8 replay sources): tracks.csv n_looks, n_hits, bind_target_id
// and class_id. Replay only; a live run has no such record before its end.
struct TrackFinal {
  TrackId id = 0;
  std::int32_t n_looks = 0, n_hits = 0;
  std::int64_t bind_target_id = kNoTargetId;  // kNoTargetId when the track has no binding
  std::string cls;                            // class_id; "" when the row has none
};

// Algorithm 13.7 BUILD_PREVIEW result (13.2.1), filled by the validation worker hand-over in EDIT and READY.
struct PreviewTarget {
  std::int64_t target_id = 0;
  std::string label;
  std::string cls;
  std::vector<std::pair<Time, std::array<double, 3>>> trail;  // (t, p_i(t)) ENU m
  std::vector<std::pair<Time, Time>> coverage;                 // [t_in_us, t_out_us)
  std::optional<Time> t_cue_us;
};
struct PreviewData {
  bool load_estimated = false;                    // false: "no load estimate" (manifest scenario.load = null)
  std::vector<std::pair<Time, double>> u_scn;     // (t, U_scn(t)) on the CH10 EQ-10-019 grid
  std::vector<PreviewTarget> targets;             // TargetId order
};

// Display choices every screen shares (13.3.1: may change in every state). Owned by the shell.
struct DisplayState {
  bool truth_shown = false;     // operator view (false) / analyst view (true), key T (13.3.2)
  std::int64_t speed_pm = 1000; // status-bar speed; the speed of the next Start (13.3.1)
  Selection selection;
  GuiParams gui;                // applied GuiParams values (display defaults)
  std::uint64_t gui_epoch = 0;  // increases at each apply moment of 13.3.1; screens re-seed their own choices then
  Time seek_us = -1;            // the last seek_time() (ShellActions)
  std::uint64_t seek_epoch = 0;
  // 13.3.1: apply GuiParams values (after the first passed validation following OPEN_SCENARIO, at OPEN_RUN, OPEN_PAIR).
  void apply_gui(const GuiParams& p);
  // Copies the shared display members into a view model.
  void into(ViewModel& vm) const;
};

struct ViewModel {
  bool example_job_detail = false;
  ViewSource source = ViewSource::NONE;
  GuiState state = GuiState::EMPTY;           // state-machine state (13.3a) for gating
  const RunStatic* rs = nullptr;              // run constants; nullptr without a run
  const SnapshotHeader* head = nullptr;       // live: header of the drawn snapshot; replay: the replay index header
  // EQ-13-012 (live), the last snapshot's time for a run that ended without an END snapshot, or the replay clock.
  // Screens show max(0, t_disp).
  Time t_disp_us = -1;
  std::uint64_t seq = 0;                      // snapshot drawn in this frame (DUMP_VIEW panels[].seq); 0 in replay
  std::int64_t wall_us = 0;                   // render-thread wall clock of this frame

  // State tables at the drawn snapshot (live) or at t_disp (replay, 13.2.15 rules).
  std::span<const TrackRow> tracks;           // TrackId ascending
  std::span<const EndedTrackRow> ended;
  std::span<const EvalTrackRow> eval_tracks;  // TrackId ascending
  // replay: the tracks of `ended` as the evaluator left them at their end (13.2.8), TrackId ascending; live: empty
  std::span<const EvalTrackRow> ended_eval;
  std::span<const TruthRow> truth;            // TargetId ascending; screens draw it only when truth_shown
  std::span<const JobRow> unstarted;          // JobId ascending (DUMP_VIEW `jobs`)
  // false: a run stopped below L3. Its recording holds neither the jobs that waited at the stop nor the look that ran.
  bool waiting_recorded = true;
  const BeamSnapshot* beam = nullptr;         // DUMP_VIEW `beam`
  const Counters* counters = nullptr;
  std::span<const OccBin> occ_open;
  std::span<const Wedge> wedges;              // the last GuiParams::ppi_wedge_count dwells by start time
  std::span<const TrackFinal> track_finals;   // replay: every track of tracks.csv, TrackId ascending; live: empty
  const RecordStores* stores = nullptr;       // live: capped history; replay: the complete run, no cap
  const PreviewData* preview = nullptr;       // EDIT, READY with a preview; else nullptr

  // Shared display state.
  const Selection* selection = nullptr;
  bool truth_shown = false;
  const GuiParams* gui = nullptr;
  std::uint64_t gui_epoch = 0;
  bool display_failed = false;                // "display stopped" (13.1.3)
  // The last seek_time() of a screen (13.2.10 row choice): the beam timeline moves its window there (follow off).
  Time seek_us = -1;
  std::uint64_t seek_epoch = 0;               // increases at each seek_time()

  // The run on screen and the shell's facts (13.2.0: the run folder is the data of RESULTS, MANIFEST, MODEL-CARD and of
  // the summary.csv values RESOURCES shows in FINISHED). All UTF-8; empty when there is none.
  //   FINISHED, ABORTED: the run folder of the last run (<out_root>/h<hash12>/<run_id>, EQ-13-006);
  //   REPLAY: the folder opened; COMPARE: folder A (the first folder).
  std::string_view run_folder;
  std::string_view out_root;                  // session.out_root: the root of series exports (13.2.12)
  std::span<const ValidationMessage> validation;  // EDIT, READY: the messages of the last finished validation
  const RunInfo* run = nullptr;               // RUN-CONTROL and status-bar facts of the shell (gui/model/run_info.hpp)
  // REPLAY: the replay service the shell's replay controls drive; COMPARE: the open pair the COMPARE screen draws as
  // two view models (13.2.13). Set by IReplayService::fill; nullptr otherwise.
  replay::ReplayService* replay = nullptr;
  compare::CompareSession* compare = nullptr;
};

// EQ-13-012 on the render side: the case is chosen by the header's run_state (13.3a.1); t_n = t_next_us, or T_end
// when the queue is empty. FINALIZING shows t_last.
Time display_time(const SnapshotHeader& h, std::int64_t w, Time t_end);

// Builds a live view model from the session's latest snapshot (keeps the wedge list between frames).
class LiveViewBuilder {
 public:
  void build(ViewModel& vm, const Snapshot* snap, const RecordStores& stores, bool display_failed, std::int64_t w,
             const DisplayState& ds, GuiState state);

 private:
  void build_wedges(const Snapshot& snap, const RecordStores& stores, std::int64_t n_w);
  std::vector<Wedge> wedges_;
};

// Columns of the DWELL ring element (dwells.csv 1-22, 0-based) that the wedge list reads.
inline constexpr int kDwellColStart = 1;
inline constexpr int kDwellColEnd = 2;
inline constexpr int kDwellColBHat = 11;
inline constexpr int kDwellColEHat = 12;
inline constexpr int kDwellColRHat = 13;

}  // namespace sim::gui
