// SPDX-License-Identifier: MIT
// The RESOURCES screen without a window (CH13 13.2.9): per frame it feeds the record log and the occupancy history
// from the view model, hands a calculation to the metrics worker when the previous one has finished (at most
// gui.text_refresh_hz times per second, 13.3b.7), takes finished results, samples the plug-in view of U_nom, and
// rebuilds the screen's tables. Every string the screen shows comes from here, with its exact copy string, so the
// content is testable without Dear ImGui and the panel only lays it out.
//
// Value sources (13.2.9): running RT values are the last finished rt_metrics calculation with its t_cut and carry the
// "display" mark; after the FINALIZING snapshot one more calculation runs with t_cut = T_end (SCENARIO_END) or t_last
// (Stop); in FINISHED the values of summary.csv replace them where summary.csv has the row, and the last calculation
// is compared with summary.csv (REQ-GUI-015). Counters of the snapshot (13.3b.4 `counters`) are engine values.
// The operator view hides the closed list of 13.3.2 (gui/model/truth_filter.hpp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/resources/metrics_worker.hpp"
#include "gui/panels/resources/occ_series.hpp"
#include "gui/panels/resources/rt_feed.hpp"
#include "gui/panels/resources/summary_table.hpp"

namespace sim::gui::resources {

struct TextCell {
  std::string text;      // screen text (number with its unit)
  std::string copy;      // exact copy string (13.4.4); "" = nothing to copy
  bool muted = false;    // drawn in the muted text colour (record tokens)
  bool display = false;  // a display-only value: the panel adds the "display" mark (13.4.4); copy = value, EQ ID
};

struct TextTable {
  std::string id;                          // stable name: occupancy, unom, revisit, deadlines, jobs, counters,
                                           // engine, warnings, plugins, summary
  std::string title;
  std::vector<std::string> heads;
  std::vector<std::vector<TextCell>> rows;
  std::vector<std::string> notes;
};

struct ResourcesView {
  bool from_summary = false;
  std::string source;                      // where the values come from (calculation and t_cut, or summary.csv)
  std::vector<std::string> notes;          // L3 rows missing, records lost, worker failure
  std::vector<TextTable> tables;
  bool truth_drawn = false;                // a row of the 13.3.2 closed list is shown (analyst view)
  const TextTable* table(std::string_view id) const noexcept;
};

// 13.5.2 decimation of a time series for drawing: per pixel column of [x0, x1) the first, minimum, maximum and last
// point (max_points_per_px = 2) or the minimum and maximum (= 1), in time order. Copy and export use every point.
std::vector<std::pair<Time, double>> decimate_series(std::span<const std::pair<Time, double>> pts, Time x0, Time x1,
                                                     double n_px, std::int64_t max_points_per_px);

class ResourcesModel {
 public:
  explicit ResourcesModel(MetricsWorker::Mode mode = MetricsWorker::Mode::THREAD) : worker_(mode) {}

  // Once per frame. summary: the summary.csv rows of the run on screen (FINISHED, or a replayed finished run), or null.
  void update(const ViewModel& vm, const Strings& str, const SummaryTable* summary);

  const ResourcesView& view() const noexcept { return view_; }
  const OccHistory& occ() const noexcept { return occ_; }
  const std::optional<RtResult>& last() const noexcept { return last_; }
  const std::optional<FinalCheck>& final_check() const noexcept { return final_check_; }
  // U_nom(t) of the plug-in view (CH08 EQ-08-039, snapshot beam.u_nom), one sample per snapshot (live only).
  const std::vector<std::pair<Time, double>>& plugin_unom() const noexcept { return plugin_unom_; }
  std::uint64_t submissions() const noexcept { return submissions_; }
  bool l3_rows() const noexcept { return l3_rows_; }
  MetricsWorker& worker() noexcept { return worker_; }

 private:
  void new_run(std::uint64_t key);
  void submit_if_due(const ViewModel& vm);
  void build_view(const ViewModel& vm, const Strings& str, const SummaryTable* summary);

  MetricsWorker worker_;
  RtRecordLog log_;
  OccHistory occ_;
  std::optional<RtResult> last_;
  std::optional<FinalCheck> final_check_;
  const SummaryTable* checked_against_ = nullptr;
  std::vector<std::pair<Time, double>> plugin_unom_;
  ResourcesView view_;

  std::uint64_t run_key_ = 0;
  std::uint64_t key_serial_ = 0;          // bumped when the stores restart under the same RunStatic
  std::uint64_t look_received_ = 0, event_received_ = 0, occ_received_ = 0;
  std::uint64_t sampled_seq_ = 0;
  std::uint64_t submitted_version_ = ~std::uint64_t{0};
  Time submitted_t_cut_ = -1;
  bool in_flight_ = false;
  bool final_submitted_ = false;
  bool l3_rows_ = false;
  std::uint64_t submissions_ = 0;
  std::int64_t last_submit_wall_ = 0;
  bool submit_armed_ = false;
  std::int64_t last_text_wall_ = 0;
  bool text_armed_ = false;
  bool failed_ = false;                   // the last calculation threw
  // the display choices the strings were built for
  bool built_truth_ = false;
  GuiState built_state_ = GuiState::EMPTY;
  const SummaryTable* built_summary_ = nullptr;
};

}  // namespace sim::gui::resources
