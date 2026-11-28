// SPDX-License-Identifier: MIT
// 13.2.11 window rule: one window per selected track; in the analyst view one per TargetId with its corresponding
// tracks. The operator view never uses TargetIds (13.3.2).
#include <catch2/catch_test_macros.hpp>
#include "gui/model/strings.hpp"

#include <vector>

#include "detail_fixture.hpp"
#include "gui/panels/detail/detail_windows.hpp"

using namespace sim::gui;
using namespace sim::gui::detail;
using detail_fixture::Look;
using detail_fixture::Records;

namespace {

// Track 9 was bound to target 7 in its looks.csv rows (it may have ended since); track 4 has rows without binding.
HistoryIndex history(Records& rec) {
  Look a;
  a.track = 9;
  a.job = 1;
  a.term = 1'000'000;
  a.target = 7;
  rec.add(look_row(rec, a));
  Look b;
  b.track = 4;
  b.job = 2;
  b.term = 1'100'000;
  rec.add(look_row(rec, b));
  HistoryIndex idx;
  idx.update(rec.stores);
  return idx;
}

std::vector<EvalTrackRow> bindings() {
  // eval_tracks, TrackId ascending: track 3 bound to target 7, track 5 not bound, track 6 bound to target 8
  return {EvalTrackRow{3, 7, false, -1, false}, EvalTrackRow{5, kNoTargetId, false, -1, false},
          EvalTrackRow{6, 8, false, -1, false}};
}

}  // namespace

TEST_CASE("operator view: one window per selected track, in selection order, TargetIds unused", "[gui_detail]") {
  Records rec;
  const HistoryIndex idx = history(rec);
  Selection sel;
  sel.tracks = {5, 3, 5, 0};
  sel.targets = {7};
  const auto w = detail_windows(sel, false, bindings(), idx);
  REQUIRE(w.size() == 2);
  CHECK(w[0] == WindowKey{false, 5, {5}});
  CHECK(w[1] == WindowKey{false, 3, {3}});
  CHECK(w[0].child_id() == "TARGET-DETAIL/5");
  Selection none;
  none.targets = {7};
  CHECK(detail_windows(none, false, bindings(), idx).empty());
}

TEST_CASE("analyst view: a selected track opens its target's window with the target's tracks", "[gui_detail]") {
  Records rec;
  const HistoryIndex idx = history(rec);
  const auto eval = bindings();
  CHECK(bound_target(3, eval, idx) == 7);  // from eval_tracks
  CHECK(bound_target(9, eval, idx) == 7);  // from its looks.csv rows (not in eval_tracks any more)
  CHECK(bound_target(5, eval, idx) == kNoTargetId);  // in eval_tracks without a binding, no rows
  CHECK(bound_target(4, eval, idx) == kNoTargetId);
  CHECK(tracks_of_target(7, eval, idx) == std::vector<sim::TrackId>{3, 9});

  Selection sel;
  sel.tracks = {5, 3};
  const auto w = detail_windows(sel, true, eval, idx);
  REQUIRE(w.size() == 2);
  CHECK(w[0] == WindowKey{false, 5, {5}});      // no target: a track window
  CHECK(w[1] == WindowKey{true, 7, {3, 9}});     // target 7 with every track bound to it
  CHECK(w[1].child_id() == "TARGET-DETAIL/T7");

  Selection both;
  both.targets = {8, 7};
  both.tracks = {9, 6, 3};
  const auto w2 = detail_windows(both, true, eval, idx);
  REQUIRE(w2.size() == 2);  // the tracks fall into the two target windows
  CHECK(w2[0] == WindowKey{true, 8, {6}});
  CHECK(w2[1] == WindowKey{true, 7, {3, 9}});

  Selection target_only;
  target_only.targets = {11};  // a target without any track yet
  const auto w3 = detail_windows(target_only, true, eval, idx);
  REQUIRE(w3.size() == 1);
  CHECK(w3[0] == WindowKey{true, 11, {}});
}

TEST_CASE("analyst view: TargetId 0 is a target (CH10 EQ-10-006 numbers from 0)", "[gui_detail]") {
  Records rec;
  const HistoryIndex idx = history(rec);
  const std::vector<EvalTrackRow> eval{EvalTrackRow{1, 0, false, -1, false}};
  CHECK(eval[0].has_target());
  CHECK(bound_target(1, eval, idx) == 0);
  Selection sel;
  sel.tracks = {1};
  const auto w = detail_windows(sel, true, eval, idx);
  REQUIRE(w.size() == 1);
  CHECK(w[0] == WindowKey{true, 0, {1}});
  CHECK(w[0].child_id() == "TARGET-DETAIL/T0");
  Selection target_zero;
  target_zero.targets = {0};
  REQUIRE(detail_windows(target_zero, true, eval, idx).size() == 1);
}

TEST_CASE("History legend terms explain the displayed statistic and unit", "[gui_detail]") {
  sim::gui::Strings s;
  CHECK(std::string_view(s.tr("detail.series.tau_del")) == "Deletion threshold");
  CHECK(std::string_view(s.tr("detail.series.tau_del_tip")).find("τ_del") != std::string_view::npos);
  CHECK(std::string_view(s.tr("detail.series.k")) == "Dwells per look");
  CHECK(std::string_view(s.tr("detail.series.k_tip")) == "Dwell: one transmit-receive interval of a look.");
  CHECK(std::string_view(s.tr("detail.series.dwell_stat_tip")).find("yᵢ") != std::string_view::npos);
  CHECK(std::string_view(s.tr("detail.series.threshold_tip")).find("η") != std::string_view::npos);
  CHECK(std::string_view(s.tr("detail.series.pd_hat")) == "Estimated detection probability");
}
