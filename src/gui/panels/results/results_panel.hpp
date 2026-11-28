// SPDX-License-Identifier: MIT
// Saved and completed run reports. Selection, filters and export confirmation belong to the displayed folder.
#pragma once
#include "gui/panels/results/report_workspace.hpp"
#include "gui/panels/results/outcome_evidence.hpp"

#include <cstdint>
#include <memory>
#include <future>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "gui/app/panel.hpp"
#include "gui/panels/results/panel_widgets.hpp"
#include "gui/panels/results/results_model.hpp"
#include "gui/panels/results/run_folder_source.hpp"
#include "gui/panels/results/series_export.hpp"

namespace sim::gui::results {

// The line under the buttons after an action: a string-table key with its {a} and {b} values.
struct ActionMessage {
  std::string_view key;   // a literal of the string table
  std::string a, b;
  bool empty() const noexcept { return key.empty(); }
};

enum class ResultsTab : std::uint8_t { OVERVIEW, SUMMARY, TARGETS, TRACKS, BANDS };

class ResultsPanel final : public ReportWorkspace {
 public:
  explicit ResultsPanel(RunFolderSource source);
  void draw(PanelContext& ctx) override;
  bool comparable() const override {
    return model_.header().status == "OK" && verified_record() && model_.summary() && model_.targets();
  }
  Restore bookmark() override;
  void prepare_source(PanelContext& ctx) override;
  std::string identity_text() const override;
  const char* viewpoint_reason() const override {
    return active_tab_ == ResultsTab::TARGETS ? "Target outcomes are always scored against the simulated targets." : nullptr;
  }
  void draw_tabs(const Strings& strings, bool analyst = true, WorkspaceNavigation* nav = nullptr) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

  // The actions behind the buttons (also used by tests and a script runner).
  void make_model_card();
  void rerun_same(PanelContext& ctx);
  void open_compare(PanelContext& ctx, const std::string& other_folder);
  // Preview the filtered lifetime series and destination, then write only after confirmation.
  void export_series(const PanelContext& ctx);
  void confirm_export(bool replace);
  bool export_pending() const noexcept { return pending_.has_value(); }

  const ResultsModel& model() const noexcept { return model_; }
  const ActionMessage& message() const noexcept { return message_; }
  std::optional<std::size_t> cause_filter() const noexcept { return cause_; }
  void set_cause_filter(std::optional<std::size_t> bar) noexcept;
  // Brings a tab to the front in the next frame (as a click on it would).
  void show_tab(ResultsTab t) noexcept { show_tab_ = t; }

 private:
  struct Sort {
    int col = 0;
    bool desc = false;
    std::vector<std::size_t> order;
    bool valid = false;
    std::vector<std::string> width_samples;
    float font_size = 0;
    bool analyst = false;
  };
  struct PendingExport {
    std::size_t row_count = 0;
    std::string filter;
    ExportPlan plan;
    ExportIdentity id;
    std::vector<Series> series;
  };

  void reload(const PanelContext& ctx);
  std::span<const std::size_t> order(const TextTable& t, Sort& s, const Strings* labels = nullptr);
  std::vector<std::size_t> shown_targets();
  void draw_overview(PanelContext& ctx, bool inline_evidence);
  void draw_outcome(PanelContext& ctx);
  void choose_outcome(PanelContext& ctx, const TextTable& table, std::size_t row);
  void draw_header(PanelContext& ctx);
  std::string metric_name(const Strings&, std::size_t row) const;
  std::string statistic(const Strings&, std::size_t row) const;
  void draw_summary(PanelContext& ctx);
  void draw_targets(PanelContext& ctx);
  void draw_cause_bars(PanelContext& ctx);
  void draw_tracks(PanelContext& ctx);
  void draw_bands(PanelContext& ctx);
  void draw_export_confirm(PanelContext& ctx);
  // One sortable table of t over rows; returns the clicked row.
  std::optional<std::size_t> draw_table(const char* id, const TextTable& t, std::span<const std::size_t> rows,
                                        Sort& sort, const PanelContext& ctx, const std::vector<std::int64_t>* selected_ids,
                                        std::size_t id_col);

  RunFolderSource source_;
  FolderWatch watch_;
  ResultsModel model_;
  std::optional<RunFolderRef> ref_;
  std::optional<std::string> copy_;
  Sort summary_sort_, target_sort_, track_sort_;
  std::optional<std::size_t> population_, cause_;
  std::string summary_filter_;
  std::optional<std::size_t> outcome_;
  std::optional<std::size_t> metric_row_;
  bool focus_first_outcome_ = false;
  std::optional<std::int64_t> recorded_track_;
  std::optional<OutcomeEvidence> evidence_;
  std::optional<std::size_t> event_record_;
  ResultsTab active_tab_ = ResultsTab::OVERVIEW;
  bool analyst_copy_ = false;
  void prepare_source(PanelContext& ctx, RunFolderRef ref);
  bool verified_record() const {
    const auto& f = model_.files();
    return f.done.well_formed && f.manifest && !f.manifest_hash_differs && !f.done_contradiction;
  }
  std::string export_directory_, replay_blocker_;
  struct RecordingEvidence {
    std::string error;
    std::set<std::int64_t> tracks, aircraft;
  };
  RecordingEvidence recording_;
  std::future<RecordingEvidence> replay_check_;
  ActionMessage message_;
  std::string copied_hash_, saved_stamp_;
  Qualifications qualifications_;
  std::optional<std::size_t> start_warnings_;
  std::string start_warning_kinds_;
  std::optional<PendingExport> pending_;
  bool open_confirm_ = false;
  std::optional<std::size_t> selected_column_;
  bool focus_filter_ = false;
  std::optional<ResultsTab> show_tab_;
};

std::unique_ptr<Panel> make_results_panel(RunFolderSource source);

}  // namespace sim::gui::results

namespace sim::gui::panels {
// The shell's factory (generated panel table): the run folder from the view model (run_folder_source.hpp).
std::unique_ptr<Panel> make_results_panel();
}  // namespace sim::gui::panels
