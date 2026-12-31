// SPDX-License-Identifier: MIT
// TRACKS screen in a headless Dear ImGui context: the TRUTH badge rule (13.3.2), Ctrl+C of the cell under the mouse
// (13.3.6, 13.4.4), row selection into the cross-screen selection (13.2.0), the no-run state, and the counts below the
// table of a run that stopped.
#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>

#include <imgui_internal.h>

#include "gui/display/number_text.hpp"
#include "gui/panels/tables/tracks_panel.hpp"
#include "unit/gui_tables/imgui_headless.hpp"
#include "unit/gui_tables/table_fixtures.hpp"

using namespace sim::gui;
using namespace sim::gui::tables;
using sim::TrackStatus;

namespace {

constexpr sim::Time kT = 5'000'000;

struct Screen {
  tt::Fixture f;
  tt::HeadlessImGui ui{4000.0f, 700.0f};  // wide enough for all 21 columns without horizontal scrolling
  tt::RecordingActions act;
  Strings str{};
  TracksPanel panel;
  std::int64_t wall = 0;

  Screen() {
    f.add_track(1, TrackStatus::CONFIRMED, InitPhase::NONE, 0, {10'000.0, 20'000.0, 3'000.0}, {100.0, -50.0, 0.0});
    f.add_track(2, TrackStatus::CONFIRMED, InitPhase::NONE, 1, {0.0, 50'000.0, 0.0}, {0.0, 0.0, 0.0});
    f.add_track(3, TrackStatus::INIT, InitPhase::CONFIRMING, 0, {30'000.0, 0.0, 0.0}, {0.0, 0.0, 0.0});
    f.add_look({.track = 1, .start_us = 4'000'000, .end_us = 4'002'000, .p_exist = 0.9, .truth_target = 7});
    f.add_eval(1, 7, false, -1);
    f.add_ended(9, 4'500'000, "TRACK_DELETE", "EXISTENCE");
  }
  // Draws one frame; returns ctx.truth_drawn.
  bool frame(bool truth, const ViewModel* vm_override = nullptr) {
    wall += 16'667;
    const ViewModel vm = vm_override != nullptr ? *vm_override : f.view(kT, truth, GuiState::RUNNING, wall);
    bool drawn = false;
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::TRACKS, 1.0f, false};
      panel.draw(ctx);
      drawn = ctx.truth_drawn;
    });
    return drawn;
  }
  // Ctrl+C after the last frame (the shell routes it to the focused screen after drawing).
  std::optional<std::string> copy(bool truth) {
    const ViewModel vm = f.view(kT, truth, GuiState::RUNNING, wall);
    PanelContext ctx{vm, str, act, ScreenId::TRACKS, 1.0f, false};
    const std::size_t before = act.copies.size();
    if (!panel.on_shortcut(PanelShortcut::COPY, ctx) || act.copies.size() == before) return std::nullopt;
    return act.copies.back();
  }
  // The text of one frame.
  std::string text(const ViewModel& vm) {
    std::string drawn;
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::TRACKS, 1.0f, false};
      ImGui::LogToBuffer(0);
      panel.draw(ctx);
      drawn = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return drawn;
  }
  void click(float x, float y, bool truth) {
    ui.mouse_at(x,y);
    frame(truth);
    ui.mouse_button(true); frame(truth);
    ui.mouse_button(false); frame(truth);
  }
  std::optional<float> row_y(sim::TrackId id, bool truth) {
    for (float y = 38.0f; y < 300.0f; y += 4.0f) {
      click(16,y,truth);
      if (copy(truth) == std::to_string(id)) return y;
    }
    return {};
  }
};

}  // namespace

TEST_CASE("TRACKS draws headless; the TRUTH badge only with truth shown", "[gui_tables][tracks_panel]") {
  Screen s;
  for (int i = 0; i < 3; ++i) CHECK_FALSE(s.frame(false));
  for (int i = 0; i < 3; ++i) CHECK_FALSE(s.frame(true)); // Default columns contain radar observations.
  CHECK_FALSE(s.frame(false));
  CHECK(s.panel.model().rows().size() == 4);
  CHECK(s.act.copies.empty());
  CHECK(s.act.selections.empty());
}

TEST_CASE("TRACKS without a run shows one line and copies nothing", "[gui_tables][tracks_panel]") {
  Screen s;
  ViewModel vm;  // EMPTY state: no run static
  vm.state = GuiState::EMPTY;
  CHECK_FALSE(s.frame(false, &vm));
  CHECK(s.panel.model().rows().empty());
  PanelContext ctx{vm, s.str, s.act, ScreenId::TRACKS, 1.0f, false};
  CHECK_FALSE(s.panel.on_shortcut(PanelShortcut::COPY, ctx));
}

TEST_CASE("The replay of a stopped run says that its live tracks are not recorded", "[gui_tables][tracks_panel]") {
  // tracks.csv of a stopped run has no rows. The events give the end of track 9, but not the tracks that lived on.
  const std::string note = "Live tracks are not recorded in a stopped run.";
  Screen s;
  s.f.tracks.clear();
  s.f.eval.clear();
  s.f.head.stop = StopInfo{kT, std::nullopt, "STOP_USER", "stopped"};
  const auto replay = [&](sim::Time t) {
    ViewModel vm = s.f.view(t, false, GuiState::REPLAY, s.wall += 1'000'000, ViewSource::REPLAY);
    return s.text(vm);
  };
  for (const sim::Time t : {kT - 200'000, kT}) {
    const std::string text = replay(t);
    CHECK(text.find("1 ended, 1 shown · " + note) != std::string::npos);
    CHECK(text.find("live,") == std::string::npos);
  }
  s.f.ended.clear();
  CHECK(replay(kT).find("0 ended, 0 shown · " + note) != std::string::npos);

  // The recording of a finished run holds its tracks.
  Screen whole;
  const std::vector<TrackFinal> finals(4);
  ViewModel vm = whole.f.view(kT, false, GuiState::REPLAY, 1'000'000, ViewSource::REPLAY);
  vm.track_finals = finals;
  const std::string text = whole.text(vm);
  CHECK(text.find("3 live, 1 ended, 4 shown") != std::string::npos);
  CHECK(text.find(note) == std::string::npos);
}

TEST_CASE("The track counts of a run that ended after its last snapshot name their time", "[gui_tables][tracks_panel]") {
  // An error of the policy ended the run. The table holds the snapshot of 1.471 s, not one of the end.
  Screen s;
  s.f.head.t_us = 1'471'100;
  const auto shown = [&](GuiState state, Boundary boundary, std::int64_t recorded) {
    s.f.head.boundary = boundary;
    ViewModel vm = s.f.view(1'471'100, false, state, s.wall += 1'000'000);
    Counters counters;
    counters.counts = {{s.f.str("N_TRACKS"), recorded}};
    vm.counters = &counters;
    return s.text(vm);
  };
  const std::string counts = "3 live, 1 ended, 4 shown", time = " at 1.471 s, the last update before the run ended";
  for (const std::int64_t recorded : {4, 9}) {   // with 9 tracks, 5 of them have left the table
    INFO(recorded);
    CHECK(shown(GuiState::ABORTED, Boundary::INSTANT, recorded).find(counts + time) != std::string::npos);
    for (const GuiState state : {GuiState::ABORTED, GuiState::FINISHED}) {
      const std::string ended = shown(state, Boundary::END, recorded);
      CHECK(ended.find(counts) != std::string::npos);
      CHECK(ended.find("last update") == std::string::npos);
    }
    CHECK(shown(GuiState::PAUSED, Boundary::INSTANT, recorded).find("last update") == std::string::npos);
  }
}

TEST_CASE("A clicked track cell retains its exact copy while the pointer moves", "[gui_tables][tracks_panel]") {
  Screen s;
  for (int i = 0; i < 3; ++i) s.frame(true);
  const std::optional<float> y1 = s.row_y(1, true);
  REQUIRE(y1.has_value());

  // Across the row: every copied string is the exact copy of one of the row's cells.
  bool range_seen = false;
  for (float x = 12.0f; x < ImGui::GetIO().DisplaySize.x; x += 16.0f) {
    s.click(x, *y1, true);
    const std::optional<std::string> c = s.copy(true);
    if (!c) continue;
    const TrackTableRow* row = nullptr;
    for (const TrackTableRow& r : s.panel.model().rows()) {
      if (r.id == 1) row = &r;
    }
    REQUIRE(row != nullptr);
    bool known = false;
    for (std::size_t k = 0; k < kTrackColCount; ++k) {
      known = known || track_cell_copy(*row, static_cast<TrackCol>(k), s.f.stores.strings).text == *c;
    }
    CHECK(known);
    range_seen = range_seen || *c == display::shortest_text(row->rbe->range_m) + "\tEQ-04-009";
    CHECK(*c != "7");
  }
  CHECK(range_seen);
  const auto selected_cell = s.copy(true);
  s.ui.mouse_at(5, 670); s.frame(true);
  CHECK(s.copy(true) == selected_cell);

  // Click on the row of track 1: the selection becomes {1}.
  s.ui.mouse_at(12.0f, *y1);
  s.frame(true);
  s.ui.mouse_button(true);
  s.frame(true);
  s.ui.mouse_button(false);
  s.frame(true);
  REQUIRE_FALSE(s.act.selections.empty());
  CHECK(s.act.selections.back() == std::vector<sim::TrackId>{1});

  // Ctrl+click on track 3 adds it to the shown selection.
  s.f.selection.tracks = {1};
  const std::optional<float> y3 = s.row_y(3, true);
  REQUIRE(y3.has_value());
  s.ui.key_ctrl(true);
  s.frame(true);
  s.ui.mouse_button(true);
  s.frame(true);
  s.ui.mouse_button(false);
  s.frame(true);
  s.ui.key_ctrl(false);
  s.frame(true);
  CHECK(s.act.selections.back() == std::vector<sim::TrackId>{1, 3});
}

TEST_CASE("operator view: no analyst column is drawn or copied", "[gui_tables][tracks_panel]") {
  Screen s;
  for (int i = 0; i < 3; ++i) s.frame(false);
  const std::optional<float> y1 = s.row_y(1, false);
  REQUIRE(y1.has_value());
  for (float x = 0.0f; x < 4000.0f; x += 8.0f) {
    s.ui.mouse_at(x, *y1);
    s.frame(false);
    const std::optional<std::string> c = s.copy(false);
    CHECK(c != std::optional<std::string>("7"));
  }
}

TEST_CASE("Ctrl+F and F are taken by the table; Home is not", "[gui_tables][tracks_panel]") {
  Screen s;
  s.frame(false);
  const ViewModel vm = s.f.view(kT, false, GuiState::RUNNING, s.wall);
  PanelContext ctx{vm, s.str, s.act, ScreenId::TRACKS, 1.0f, false};
  CHECK(s.panel.on_shortcut(PanelShortcut::FILTER, ctx));
  CHECK(s.panel.on_shortcut(PanelShortcut::FOLLOW, ctx));
  CHECK_FALSE(s.panel.on_shortcut(PanelShortcut::FIT, ctx));
  s.f.selection.tracks = {3};
  s.frame(false);  // focus moves to the class filter and the table scrolls to track 3 without an error
  CHECK(s.panel.model().visible_position(3).has_value());
}

TEST_CASE("An ended track keeps its historical identity independently of the live selection", "[gui_tables]") {
  Screen s;
  RunInspection inspection;
  s.panel.investigation = &inspection;
  s.frame(false);
  const auto y = s.row_y(9, false);
  REQUIRE(y);
  s.ui.mouse_at(14.0f, *y);
  s.frame(false);
  s.ui.mouse_button(true);
  s.frame(false);
  s.ui.mouse_button(false);
  s.frame(false);
  REQUIRE(inspection.selected);
  CHECK(inspection.selected->track == 9);
  CHECK(inspection.selected->title == "Track details");
  CHECK(inspection.selected->outcome == "Ended");
  CHECK(s.act.selections.back().empty());
  auto later = s.f.view(kT + 100'000'000, false, GuiState::RUNNING, s.wall + 1'000'000);
  later.ended = {};  // The next snapshot no longer contains this historical track.
  s.frame(false, &later);
  CHECK_FALSE(s.panel.model().visible_position(9));
  CHECK(inspection.selected->track == 9);
}

TEST_CASE("Two track tables keep their own filters on the same observation", "[gui_tables]") {
  Screen screen;
  const auto vm = screen.f.view(kT, false, GuiState::RUNNING, screen.wall);
  TrackTableModel confirmed, ended;
  confirmed.refresh(vm, true);
  ended.refresh(vm, true);
  confirmed.set_filter({.status = StatusFilter::CONFIRMED});
  ended.set_filter({.status = StatusFilter::ENDED});
  CHECK(confirmed.visible_position(1).has_value());
  CHECK_FALSE(confirmed.visible_position(9).has_value());
  CHECK(ended.visible_position(9).has_value());
  CHECK_FALSE(ended.visible_position(1).has_value());
}

TEST_CASE("Selected track follows the snapshot while its pin retains the inspected time", "[gui_tables]") {
  Screen screen;
  RunInspection inspection;
  screen.f.selection.tracks = {1};
  auto vm = screen.f.view(kT, false, GuiState::PAUSED, screen.wall);
  PanelContext ctx{vm, screen.str, screen.act, ScreenId::TRACKS, 1.0f, false};
  screen.panel.refresh_track(ctx, inspection);
  REQUIRE(inspection.selected);
  REQUIRE(inspection.selected->track == 1);
  auto field = [](const InspectedRecord& record, std::string_view key) {
    for (const auto& f : record.fields) if (f.name == key) return f.value;
    return std::string{};
  };
  CHECK(field(*inspection.selected, "East position") == "10000");
  CHECK(field(*inspection.selected, "Status") == "Confirmed");
  CHECK(inspection.selected->observation_fields_begin < inspection.selected->fields.size());
  inspection.pinned = inspection.selected;
  inspection.pinned_is_current = true;

  screen.f.tracks[0].x_upd[0] = 12345;
  vm.seq++;
  vm.t_disp_us += 300000;
  screen.panel.refresh_track(ctx, inspection);
  REQUIRE(inspection.pinned);
  CHECK(inspection.selected->inspected == vm.t_disp_us);
  CHECK(field(*inspection.selected, "East position") == "12345");
  CHECK(inspection.pinned->inspected == kT);
  CHECK(field(*inspection.pinned, "East position") == "10000");
  CHECK_FALSE(inspection.pinned_is_current);

  vm.tracks = {};
  vm.seq++;
  vm.t_disp_us = 0;
  screen.panel.refresh_track(ctx, inspection);
  REQUIRE(inspection.selected);
  CHECK(inspection.selected->inspected == 0);
  CHECK(inspection.selected->outcome == "No track measurements at this time.");
  CHECK(inspection.selected->fields.empty());
  REQUIRE(inspection.pinned);
  CHECK(inspection.pinned->inspected == kT);
}
