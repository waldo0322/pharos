// SPDX-License-Identifier: MIT
// Two verified runs share one comparison report and playback clock.
#pragma once

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gui/app/panel.hpp"
#include "gui/panels/compare/compare_report.hpp"
#include "gui/panels/compare/compare_session.hpp"
#include "gui/panels/compare/linked_observations.hpp"

namespace sim::gui::compare {

enum class CompareTab : std::uint8_t { KEYS, SUMMARY, TARGETS, TIME };

class ComparePanel final : public RunObservation {
 public:
  ComparePanel() = default;
  Restore bookmark() override;
  // Draws the pair of ctx.vm.compare (the compare service sets it in COMPARE); without one it says so.
  void draw(PanelContext& ctx) override;
  // Ctrl+C copies the exact cell value. During linked playback the focused child handles shortcuts.
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

  // The screen for an open pair (draw() calls it; tests and the visual check call it directly).
  void draw_pair(PanelContext& ctx, CompareSession& s);
  void clock_controls(PanelContext& ctx, CompareSession& s);
  // Brings a tab to the front at the next frame.
  void select_tab(CompareTab t) noexcept { pending_tab_ = t; }
  void select_playback_view(int view) noexcept { if (view >= 0 && view < 3) linked_.settings.view = view; }
  bool showing_outcome() const noexcept { return tab_ == CompareTab::TARGETS && outcome_side_.has_value(); }
  void return_to_pairs() { outcome_side_.reset(); chosen_copy_ = selected_pair_ ? std::to_string(*selected_pair_) : ""; }
  CompareTab tab() const noexcept { return tab_; }
  // What the last frame drew, for tests: the banner IDs in screen order, the sub-screens drawn, the copy candidate.
  const std::vector<std::string_view>& drawn_banners() const noexcept { return drawn_banners_; }
  int sub_screens_drawn() const noexcept { return subs_drawn_; }
  const std::string& hover_copy() const noexcept { return hover_copy_; }

 private:
  void head(PanelContext& ctx, CompareSession& s);
  void source_controls(PanelContext& ctx, CompareSession& s);
  void banner_list(PanelContext& ctx, CompareSession& s);
  void keys_tab(PanelContext& ctx, const CompareReport& r);
  void summary_tab(PanelContext& ctx, const CompareReport& r);
  void targets_tab(PanelContext& ctx, const CompareReport& r);
  void time_tab(PanelContext& ctx, CompareSession& s);
  // The visible text wraps. Copy always uses the selected cell’s recorded representation.
  void cell(std::string_view shown, std::string_view exact, bool align_right = false);
  void copy_button(PanelContext& ctx);

  LinkedObservations linked_;
  std::string hover_copy_;
  void side_notice(PanelContext& ctx, Side side);
  std::string source_message_;
  std::int64_t source_message_until_ = 0;
  std::string copy_feedback_;
  std::int64_t copy_feedback_until_ = 0;
  void copy_selected(PanelContext& ctx, const std::string& value);
  std::string chosen_copy_;
  unsigned chosen_cell_ = 0;
  std::string time_error_;
  bool last_truth_ = false, all_metrics_ = false, info_ = false;
  std::string selected_path_, raw_a_, raw_b_;
  int outcome_filter_ = -1;
  std::array<char, 32> id_filter_{};
  std::optional<int> outcome_side_;
  bool focus_search_ = false;
  std::array<char, 128> metric_filter_{};
  std::optional<std::int64_t> selected_pair_;
  std::array<Selection, 2> selections_;
  bool restore_selections_ = false;
  bool checks_open_ = false;
  std::uint64_t generation_ = 0;
  CompareTab tab_ = CompareTab::SUMMARY;
  std::optional<CompareTab> pending_tab_;
  std::vector<std::string_view> drawn_banners_;
  int subs_drawn_ = 0;
};

}  // namespace sim::gui::compare

namespace sim::gui::panels {
std::unique_ptr<Panel> make_compare_panel();
}  // namespace sim::gui::panels
