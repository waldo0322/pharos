// SPDX-License-Identifier: MIT
// EVENTS screen in a headless Dear ImGui context: the TRUTH badge rule (13.3.2), the validation mode in EDIT and READY
// (13.2.10), Ctrl+C of the cell under the mouse (13.3.6), and the track selection of a row (13.2.10).
#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <imgui_internal.h>

#include "gui/panels/tables/events_panel.hpp"
#include "unit/gui_tables/imgui_headless.hpp"
#include "unit/gui_tables/table_fixtures.hpp"

using namespace sim::gui;
using namespace sim::gui::tables;

namespace {

struct Screen {
  tt::Fixture f;
  tt::HeadlessImGui ui;
  tt::RecordingActions act;
  Strings str{};
  EventsPanel panel;
  std::int64_t wall = 0;
  GuiState state = GuiState::RUNNING;

  Screen() {
    f.add_event({.t_us = 0, .event = "RUN_START", .source = "ENGINE", .tag = "SCN-TABLES-TEST"});
    f.add_event({.t_us = 1'000'000, .event = "TRACK_INIT", .source = "TRACK_MGMT", .qclass = 5, .track = 4,
                 .det = 3, .reason = "SEARCH"});
    f.add_event({.t_us = 2'000'000, .event = "DEADLINE_MISS", .source = "DISPATCHER", .track = 4, .job = 14,
                 .i1 = 1500, .i2 = 1'998'500});
  }
  void add_truth_rows() {
    f.add_event({.t_us = 2'500'000, .event = "TRUTH_SPAWN", .source = "TARGET_SIM", .qclass = 1, .target = 3,
                 .tag = "aircraft", .f1 = 2.0});
    f.add_event({.t_us = 2'600'000, .event = "CUE", .source = "TARGET_SIM", .qclass = 5, .target = 3, .i1 = 1,
                 .f1 = 50'000.0, .f2 = 0.1, .f3 = 0.02});
  }
  bool frame(bool truth) {
    wall += 300'000;  // past the 4 Hz refresh period each frame
    const ViewModel vm = f.view(3'000'000, truth, state, wall);
    bool drawn = false;
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::EVENTS, 1.0f, false};
      panel.draw(ctx);
      drawn = ctx.truth_drawn;
    });
    return drawn;
  }
  std::optional<std::string> copy(bool truth) {
    const ViewModel vm = f.view(3'000'000, truth, state, wall);
    PanelContext ctx{vm, str, act, ScreenId::EVENTS, 1.0f, false};
    const std::size_t before = act.copies.size();
    if (!panel.on_shortcut(PanelShortcut::COPY, ctx) || act.copies.size() == before) return std::nullopt;
    return act.copies.back();
  }
};

}  // namespace

TEST_CASE("EVENTS draws headless; the TRUTH badge only for truth rows shown in the analyst view", "[gui_tables][events_panel]") {
  Screen s;
  for (int i = 0; i < 3; ++i) CHECK_FALSE(s.frame(false));
  CHECK(s.panel.index().size() == 3);
  CHECK_FALSE(s.frame(true));  // analyst view, but no row carries truth
  s.add_truth_rows();
  CHECK_FALSE(s.frame(false));  // operator view: TRUTH_SPAWN hidden, the CUE row without target_id
  CHECK(s.panel.index().size() == 4);
  CHECK(s.frame(true));
  CHECK(s.panel.index().size() == 5);
}

TEST_CASE("EVENTS shows the last validation in EDIT and READY (13.2.10)", "[gui_tables][events_panel]") {
  Screen s;
  const ValidationMessage warning{"W-TEST", "TEST_RULE", "example.toml:1:1", "-", "-", "Example warning"};
  for (GuiState state : {GuiState::EDIT, GuiState::READY}) {
    CAPTURE(state);
    ViewModel vm = s.f.view(0, false, state, s.wall);
    vm.validation = {&warning, 1};
    PanelContext ctx{vm, s.str, s.act, ScreenId::EVENTS, 1.0f, false};
    // Hover the text column and copy the warning through the panel's normal shortcut.
    s.act.copies.clear();
    for (float y = 0; y < 250 && s.act.copies.empty(); y += 2) {
      s.ui.mouse_at(1500, y);
      s.ui.frame([&] { s.panel.draw(ctx); });
      s.panel.on_shortcut(PanelShortcut::COPY, ctx);
    }
    CHECK(s.act.copies == std::vector<std::string>{warning.text});
    CHECK(s.panel.index().size() == 0);
    CHECK(s.panel.on_shortcut(PanelShortcut::FILTER, ctx));
  }
}

TEST_CASE("An event row selects its track and retains the clicked timestamp for exact copy", "[gui_tables][events_panel]") {
  Screen s;
  for (int i = 0; i < 3; ++i) s.frame(false);
  REQUIRE_FALSE(s.copy(false));
  for (float y = 85; y < 280 && s.copy(false) != std::optional<std::string>("2000000"); y += 4) {
    s.ui.mouse_at(18,y); s.frame(false);
    s.ui.mouse_button(true); s.frame(false);
    s.ui.mouse_button(false); s.frame(false);
  }
  REQUIRE(s.copy(false) == std::optional<std::string>("2000000"));
  REQUIRE_FALSE(s.act.selections.empty());
  CHECK(s.act.selections.back() == std::vector<sim::TrackId>{4});
  // 13.2.10: the row's time goes to the beam timeline and the replay clock (ShellActions::seek_time).
  REQUIRE_FALSE(s.act.seeks.empty());
  CHECK(s.act.seeks.back() == 2'000'000);
  // The chosen row stays the copy source when the mouse leaves the table.
  s.ui.mouse_at(5.0f, 690.0f);
  s.frame(false);
  CHECK(s.copy(false) == std::optional<std::string>("2000000"));
}

TEST_CASE("EVENTS shortcuts: Ctrl+F to the search box; F and Home are not taken", "[gui_tables][events_panel]") {
  Screen s;
  s.frame(false);
  const ViewModel vm = s.f.view(3'000'000, false, GuiState::RUNNING, s.wall);
  PanelContext ctx{vm, s.str, s.act, ScreenId::EVENTS, 1.0f, false};
  CHECK(s.panel.on_shortcut(PanelShortcut::FILTER, ctx));
  CHECK_FALSE(s.panel.on_shortcut(PanelShortcut::FOLLOW, ctx));
  CHECK_FALSE(s.panel.on_shortcut(PanelShortcut::FIT, ctx));
  s.frame(false);
}

TEST_CASE("Find event seeks the first visible record and preserves it after an unsuccessful find", "[gui_tables]") {
  Screen s;
  RunInspection investigation;
  s.panel.investigation = &investigation;
  s.frame(false);
  const auto vm = s.f.view(3'000'000, false, GuiState::RUNNING, s.wall);
  PanelContext ctx{vm, s.str, s.act, ScreenId::EVENTS};
  REQUIRE(s.panel.find_event(ctx, 1'000'001));
  REQUIRE(investigation.selected);
  CHECK(investigation.selected->track == 4);
  CHECK(investigation.selected->inspected == 2'000'000);
  REQUIRE_FALSE(s.act.seeks.empty());
  CHECK(s.act.seeks.back() == 2'000'000);
  const auto count = s.act.seeks.size();
  CHECK_FALSE(s.panel.find_event(ctx, 2'000'001));
  CHECK(s.panel.find_feedback() == "No matching event at or after 2.000 s.");
  CHECK(s.act.seeks.size() == count);
  CHECK(investigation.selected->track == 4);
}

TEST_CASE("Replay opens at its first eligible event and restores the chosen row without a new seek", "[gui_tables]") {
  Screen screen;
  for (int i = 0; i < 80; ++i)
    screen.f.add_event({.t_us = 3'000'000 + i, .event = "RUN_END", .source = "ENGINE"});
  const auto vm = screen.f.view(0, false, GuiState::REPLAY, 0, ViewSource::REPLAY);
  PanelContext ctx{vm, screen.str, screen.act, ScreenId::EVENTS};
  RunInspection inspection;
  screen.panel.investigation = &inspection;
  auto draw = [&] { screen.ui.frame([&] { screen.panel.draw(ctx); }); };
  auto scroll = [&] {
    auto& tables = ImGui::GetCurrentContext()->Tables;
    REQUIRE(tables.GetAliveCount() == 1);
    return tables.GetByIndex(0)->InnerWindow->Scroll.y;
  };
  draw();
  draw();
  CHECK(scroll() == 0.0f);
  CHECK(screen.act.seeks.empty());
  REQUIRE(screen.panel.find_event(ctx, 3'000'079));
  draw();
  draw();
  REQUIRE(scroll() > 0.0f);
  const auto restore = screen.panel.bookmark();
  const auto selected = inspection;
  REQUIRE(screen.panel.find_event(ctx, 0));
  draw();
  draw();
  CHECK(scroll() == 0.0f);
  restore();
  inspection = selected;
  const auto requests = screen.act.seeks.size();
  draw();
  draw();
  REQUIRE(inspection.selected);
  CHECK(inspection.selected->inspected == 3'000'079);
  CHECK(scroll() > 0.0f);
  CHECK(screen.act.seeks.size() == requests);
}

TEST_CASE("A recorded minimum-separation warning identifies the verified input pair in both viewpoints", "[gui_tables][events_panel]") {
  Screen screen;
  screen.f.add_event({.t_us = 2'500'000, .event = "CFG_WARNING", .source = "ENGINE", .target = 65543, .code = "W-MINSEP"});
  RunInspection inspection;
  screen.panel.investigation = &inspection;
  const auto vm = screen.f.view(2'500'000, true, GuiState::REPLAY, 0, ViewSource::REPLAY);
  PanelContext ctx{vm, screen.str, screen.act, ScreenId::EVENTS};
  screen.ui.frame([&] { screen.panel.draw(ctx); });
  REQUIRE(screen.panel.find_event(ctx, 2'500'000));
  REQUIRE(inspection.selected);
  CHECK(inspection.selected->outcome.find("65547") == std::string::npos);
  screen.panel.separation_partner = [](const ViewModel&, std::size_t) -> std::optional<std::int64_t> { return 65547; };
  REQUIRE(screen.panel.find_event(ctx, 2'500'000));
  REQUIRE(inspection.selected);
  CHECK(inspection.selected->outcome.find("65543") != std::string::npos);
  CHECK(inspection.selected->outcome.find("65547") != std::string::npos);
  inspection.restrict_viewpoint();
  REQUIRE(inspection.selected);
  CHECK(inspection.selected->outcome.starts_with("Closer than the minimum separation: "));
  CHECK(inspection.selected->outcome.find("65547") != std::string::npos);
  CHECK_FALSE(inspection.selected->aircraft);
}
