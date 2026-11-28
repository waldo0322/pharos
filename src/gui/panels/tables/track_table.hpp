// SPDX-License-Identifier: MIT
// TRACKS screen model (CH13 13.2.8), headless: the eighteen column rows of the 13.2.8 table as 21 table columns (the
// rows "B, E", "Next deadline, slack" and "Pointing error" hold two values each and become two columns), the row
// values with their live sources, the four display-only columns (13.4.4 "display" mark), the screen and exact-copy
// text of every cell, sorting with the TrackId tie rule, the four filters and the grey rows of ended tracks.
//
// Sources (13.2.8 "Live source"; replay fills the same view-model members by the 13.2.15 rules):
// - snapshot track table (ViewModel::tracks): status, init_phase, consecutive misses, looks, hits, last look start,
//   pending deadline, last NIS, class, and x_upd for the display columns (geo::enu_to_rbe, EQ-04-009, through
//   display::rbe_of; TrackView range_upd_m, b_upd_rad, e_upd_rad are not used);
// - the last own-look row of the track (LookIndex, looks.csv): p_exist, pd_hat_used, rel_deadline_us, aim_err_b_bw,
//   aim_err_e_bw, truth_a_mps2;
// - the evaluator rows (ViewModel::eval_tracks): matched target and F1 state (analyst view only);
// - ended tracks (ViewModel::ended, gui.track.ended_fade_us): TrackId, end reason, and the columns of their last own
//   look row, the 13.2.8 replay sources of the same columns; in replay also the final tracks.csv looks/hits and
//   binding (ViewModel::track_finals) and the F1 state and time the track had at its end (ViewModel::ended_eval).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "gui/display/cell_text.hpp"
#include "gui/display/symbol_style.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/tables/look_index.hpp"
#include "gui/panels/tables/table_common.hpp"

namespace sim::gui::tables {

enum class TrackCol : std::uint8_t {
  ID, STATUS, CLASS, RANGE, BEARING, ELEVATION, SPEED, P_EXIST, PD_HAT, MISSES, LOOKS_HITS, LAST_LOOK, NEXT_DEADLINE,
  SLACK, REL_DEADLINE, NIS, TARGET, F1, AIM_B, AIM_E, ACCEL
};
inline constexpr std::size_t kTrackColCount = 21;

struct TrackColumn {
  TrackCol col;
  std::string_view label_key;  // string-table key of the head (en_tables.toml)
  std::string_view unit;       // screen unit (13.4.4), never translated; "" for none
  bool display_only;           // 13.2.8 "(display)": computed by the GUI, marked "display" (13.4.4)
  bool analyst;                // 13.2.8 "View" = Analyst: shown only with truth display on (13.3.2)
  int spec_row;                // row of the 13.2.8 table, 1 to 18
};

const std::array<TrackColumn, kTrackColCount>& track_columns() noexcept;
const TrackColumn& track_column(TrackCol c) noexcept;

// SPEC-GAP: 13.4.4 asks for "the EQ ID of the formula" in the copy of a display-only value. The display range and
// angles come from EQ-04-009; the speed |v| and the slack (deadline minus displayed time and remaining execution) have no EQ number and carry the section that
// defines them.
inline constexpr std::string_view kRbeEqId = "EQ-04-009";
inline constexpr std::string_view kTracksSectionId = "13.2.8";

enum class F1State : std::uint8_t { NONE, OK, LOST };

inline constexpr double kNoValue = std::numeric_limits<double>::quiet_NaN();

// One table row: the values shown, kept from the last refresh (13.3b.7). Record values are kept as the cells or the
// integers they came from, so the exact copy equals the CSV text (REQ-GUI-045).
struct TrackTableRow {
  TrackId id = 0;
  bool ended = false;                      // grey row (13.2.8): ended within gui.track.ended_fade_us
  display::TrackGlyph glyph = display::TrackGlyph::INIT_ACQUIRE;
  std::string status;                      // INIT-ACQUIRE, INIT-CONFIRMING, CONFIRMED, COAST or the end reason token
  std::string end_reason;                  // specific recorded cause, including the boundary on a coverage exit
  std::string cls;                         // class name; "" when not known
  std::optional<geo::Rbe> rbe;             // display: geo::enu_to_rbe of the posterior position
  double speed_mps = kNoValue;             // display: |posterior velocity|
  Cell p_exist = kEmptyFloatCell;          // last own look (EQ-13-021 on screen)
  Cell pd_hat = kEmptyFloatCell;
  std::optional<std::int64_t> misses;      // consecutive misses
  std::optional<std::int64_t> n_looks, n_hits;
  std::optional<Time> last_look_us;
  std::optional<Time> next_deadline_us;    // pending job deadline d_J
  std::optional<Time> slack_us;            // display: deadline - displayed time - remaining execution
  Cell rel_deadline = kEmptyCell;          // last own look rel_deadline_us
  Cell nis = kEmptyFloatCell;              // last NIS (shortest float text, as the looks.csv `nis` cell)
  std::optional<std::int64_t> target_id;   // analyst: evaluator match (MDL-EVL-ASSIGN-v1)
  F1State f1 = F1State::NONE;              // analyst
  std::optional<Time> t_f1_us;
  Cell aim_b_bw = kEmptyFloatCell;         // analyst: last own look aim_err_b_bw, aim_err_e_bw
  Cell aim_e_bw = kEmptyFloatCell;
  Cell accel = kEmptyFloatCell;            // analyst: last own look truth_a_mps2
  bool late = false;                       // filter "overdue jobs"
};

// Status token of a live track (13.2.8 "State"), by the 13.4.2 glyph rule (display::track_glyph): CONFIRMED with at
// least one consecutive miss is COAST; an INIT track without a phase (InitPhase::NONE) is INIT-ACQUIRE.
std::string_view status_token(display::TrackGlyph g) noexcept;

struct TrackBuildInput {
  const ViewModel& vm;
  const LookIndex& looks;
  // Class names of tracks seen alive before (ended rows have no class in their event row); index TrackId.
  std::span<const std::string> known_classes;
};

// The rows of the table at vm.t_disp_us: live tracks (vm.tracks) and ended tracks (vm.ended) whose TrackId is not
// live. Analyst-view values are filled only while vm.truth_shown is set.
std::vector<TrackTableRow> build_track_rows(const TrackBuildInput& in);

// "Overdue jobs": tracks with an unfinished job whose deadline lies before t_disp (an unstarted job of
// vm.unstarted or the running look), ascending TrackIds without repeats. 13.2.8: an overdue job is an unstarted or
// active job with d_J < t_disp.
std::vector<TrackId> tracks_with_late_jobs(const ViewModel& vm);

// Filters of 13.2.8: class, status, "has a late job", "coasting".
enum class StatusFilter : std::uint8_t { ALL, INIT_ACQUIRE, INIT_CONFIRMING, CONFIRMED, COAST, ENDED };
struct TrackFilter {
  std::string cls;  // "" = every class
  StatusFilter status = StatusFilter::ALL;
  bool late_only = false;
  bool coast_only = false;
  bool operator==(const TrackFilter&) const = default;
};
bool track_passes(const TrackTableRow& r, const TrackFilter& f) noexcept;

// 13.2.8 sort: any column, ascending or descending; equal values in TrackId ascending order (in both directions);
// blanks last in both directions. Statuses sort as the 13.2.8 list (INIT-ACQUIRE, INIT-CONFIRMING, CONFIRMED, COAST,
// then ended rows by reason token).
// Returns < 0, 0 or > 0 for the values of column c (both non-empty) in ascending order.
int compare_values(const TrackTableRow& a, const TrackTableRow& b, TrackCol c) noexcept;
bool track_cell_empty(const TrackTableRow& r, TrackCol c) noexcept;
void sort_track_order(std::vector<std::size_t>& order, std::span<const TrackTableRow> rows, TrackCol c, bool descending);

// Screen text of a cell (13.4.4 number rules; tokens, IDs and class names as they are).
std::string track_cell_text(const TrackTableRow& r, TrackCol c);
// Exact copy (Ctrl+C, 13.4.4): record values as their CSV text (EQ-12-001, integers in µs for times), display-only
// values as display::display_copy_text with their EQ ID. Empty cells copy as the empty string.
display::CellText track_cell_copy(const TrackTableRow& r, TrackCol c, const StringTable& strings);

// The table between two refreshes: rows, filter and sort order. Owned by one TRACKS screen instance.
class TrackTableModel {
 public:
  // Rebuilds the rows from vm when a refresh is due (gui.text_refresh_hz from vm.gui), when force is set or when the
  // run, the view source or the truth display changed. Returns true when the rows were rebuilt.
  bool refresh(const ViewModel& vm, bool force);
  // Sort and filter changes apply at once (13.3b.7: at once when the sort column changes).
  void set_sort(TrackCol c, bool descending);
  void set_filter(const TrackFilter& f);
  const Cell* last_observation(const RecordStore& looks, TrackId id, Time t) const { return looks_.last_done(looks, id, t); }
  const TrackFilter& filter() const noexcept { return filter_; }
  TrackCol sort_column() const noexcept { return sort_col_; }
  bool sort_descending() const noexcept { return sort_desc_; }

  std::span<const TrackTableRow> rows() const noexcept { return rows_; }
  std::span<const std::size_t> visible() const noexcept { return order_; }  // filtered rows in sort order
  std::size_t live_count() const noexcept { return live_; }
  std::size_t ended_count() const noexcept { return rows_.size() - live_; }
  std::span<const std::string> class_names() const noexcept { return class_names_; }  // filter choices
  // Position of TrackId id in visible(), or nullopt.
  std::optional<std::size_t> visible_position(TrackId id) const noexcept;

 private:
  void reorder();

  RefreshClock clock_;
  LookIndex looks_;
  std::vector<std::string> known_classes_;  // index TrackId
  std::vector<std::string> class_names_;
  std::vector<TrackTableRow> rows_;
  std::vector<std::size_t> order_;
  std::size_t live_ = 0;
  TrackFilter filter_;
  TrackCol sort_col_ = TrackCol::ID;
  bool sort_desc_ = false;
  const RunStatic* rs_ = nullptr;
  ViewSource source_ = ViewSource::NONE;
  bool truth_ = false;
  std::uint64_t snapshot_seq_ = 0;
  Time display_time_ = -1;
};

}  // namespace sim::gui::tables
