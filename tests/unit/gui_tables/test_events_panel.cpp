// SPDX-License-Identifier: MIT
// EVENTS screen in a headless Dear ImGui context: the TRUTH badge rule (13.3.2), the validation mode in EDIT and READY
// (13.2.10), Ctrl+C of the cell under the mouse (13.3.6), the track selection of a row (13.2.10), and the texts, the
// tooltips and the column widths of the list.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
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
  // One frame of the replay in the analyst view and all its text. open: the popup that the frame opens.
  std::string text(const char* open = nullptr) {
    wall += 300'000;
    const ViewModel vm = f.view(3'000'000, true, GuiState::REPLAY, wall, ViewSource::REPLAY);
    PanelContext ctx{vm, str, act, ScreenId::EVENTS, 1.0f, false};
    std::string all;
    ui.frame([&] {
      if (open != nullptr) ImGui::OpenPopup(open);
      ImGui::LogToBuffer(0);
      panel.draw(ctx);
      all = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return all;
  }
  static ImGuiWindow* popup() {
    REQUIRE_FALSE(GImGui->OpenPopupStack.empty());
    REQUIRE(GImGui->OpenPopupStack.back().Window);
    return GImGui->OpenPopupStack.back().Window;
  }
  void show_columns(std::initializer_list<const char*> heads) {
    text();
    for (const char* head : heads) {
      text("event_columns");
      text();
      ImGui::ActivateItemByID(popup()->GetID(head));
      text();
      text();
    }
  }
  static const ImGuiTable& table() {
    auto& tables = GImGui->Tables;
    REQUIRE(tables.GetAliveCount() == 1);
    return *tables.GetByIndex(0);
  }
  static const ImGuiTableColumn& column(std::string_view head) {
    for (int c = 0; c < table().ColumnsCount; ++c)
      if (ImGui::TableGetColumnName(&table(), c) == head) return table().Columns[c];
    FAIL("no column " << head);
    return table().Columns[0];
  }
  // The text while the mouse rests on a cell: with the tooltip. row: counted from the last row of the list.
  std::string text_at(std::string_view head, int row) {
    text();
    const float height = table().RowPosY2 - table().RowPosY1;
    ui.mouse_at(column(head).WorkMinX + 3.0f, table().RowPosY2 - (static_cast<float>(row) + 0.5f) * height);
    for (int i = 0; i < 30; ++i) text();
    return text();
  }
};

bool has(const std::string& text, std::string_view part) { return text.find(part) != text.npos; }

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

TEST_CASE("Reasons and issue codes without a name appear as recorded in the table and the filter",
          "[gui_tables][events_panel]") {
  Screen s;
  s.f.add_event({.t_us = 2'050'000, .event = "CFG_WARNING", .source = "ENGINE", .reason = "CFG_LAMBDA",
                 .code = "W-LAMBDA"});
  s.f.add_event({.t_us = 2'100'000, .event = "PLUGIN_ERROR", .source = "PLUGIN", .reason = "ERR_NOT_SUBSCRIBED",
                 .code = "E-PLG", .i1 = 0});
  s.f.add_event({.t_us = 2'200'000, .event = "TRACK_DELETE", .source = "TRACK_MGMT", .track = 4,
                 .reason = "EXISTENCE"});
  s.f.add_event({.t_us = 2'300'000, .event = "WARNING", .source = "SENSOR", .job = 13, .code = "W-MONODOMAIN"});
  s.show_columns({"Reason", "Issue code"});
  s.text();
  const auto table = s.text();
  INFO(table);
  for (const char* code : {"CFG_LAMBDA", "W-LAMBDA", "ERR_NOT_SUBSCRIBED", "E-PLG"}) CHECK(has(table, code));
  for (const char* other : {"Cfg lambda", "W-lambda", "Err not subscribed", "E-plg", "EXISTENCE", "W-MONODOMAIN"})
    CHECK_FALSE(has(table, other));
  CHECK(has(table, variant_text("EXISTENCE").name));
  CHECK(has(table, variant_text("W-MONODOMAIN").name));

  s.text("event_filters");
  s.text();
  ImGui::ActivateItemByID(Screen::popup()->GetID("##code"));
  s.text();
  s.text();
  const auto filter = s.text();
  INFO(filter);
  const auto label = filter.find("Issue code");   // the choices follow the label, before the box of the track ID
  REQUIRE(label != filter.npos);
  const auto choices = filter.substr(label, filter.find("Track ID", label) - label);
  CHECK(has(choices, "W-LAMBDA"));
  CHECK(has(choices, "E-PLG"));
  CHECK(has(choices, variant_text("W-MONODOMAIN").name));
  CHECK_FALSE(has(choices, "W-lambda"));
  CHECK_FALSE(has(choices, "E-plg"));
}

TEST_CASE("A column that is switched on appears beside the events", "[gui_tables][events_panel]") {
  Screen s;
  s.f.add_event({.t_us = 2'100'000, .event = "PLUGIN_ERROR", .source = "PLUGIN", .reason = "ERR_NOT_SUBSCRIBED",
                 .code = "E-PLG", .i1 = 0});
  s.text();
  s.text();
  const float full = Screen::column("Event").WidthGiven;
  REQUIRE(full > 0.5f * ImGui::GetIO().DisplaySize.x);
  s.show_columns({"Reason"});
  CHECK(has(s.text(), "ERR_NOT_SUBSCRIBED"));
  CHECK(Screen::column("Event").WidthGiven < full);
}

TEST_CASE("The columns of the reasons and codes are as wide as the values on screen", "[gui_tables][events_panel]") {
  Screen s;
  s.show_columns({"Reason", "Issue code"});
  s.text();
  const auto width_of = [](std::string_view text) { return ImGui::CalcTextSize(text.data(), text.data() + text.size()).x; };
  // The values that a frame shows give the widths of the next one.
  const std::string status = "ERR_FORBIDDEN_FOR_LAYER", code = variant_text("W-MONODOMAIN").name;
  REQUIRE(width_of(status) > width_of("DECLARED_END"));
  REQUIRE(width_of(code) > width_of("W-MONODOMAIN"));
  s.f.add_event({.t_us = 2'100'000, .event = "PLUGIN_ERROR", .source = "PLUGIN", .reason = status, .code = "E-PLG", .i1 = 0});
  s.f.add_event({.t_us = 2'300'000, .event = "WARNING", .source = "SENSOR", .job = 13, .code = "W-MONODOMAIN"});
  s.text();
  auto table = s.text();
  INFO(table);
  CHECK(Screen::column("Reason").WidthGiven >= width_of(status));
  CHECK(Screen::column("Issue code").WidthGiven >= width_of(code));
  CHECK(has(table, status));
  CHECK(has(table, code));
  // The list scrolls sideways where the columns need more room than the window.
  CHECK((Screen::table().Flags & ImGuiTableFlags_ScrollX) != 0);

  // A longer value stops at 24 times the height of the letters, and the tooltip has the full text.
  const std::string longest = "A_REASON_LONGER_THAN_THE_WIDEST_COLUMN_OF_THE_LIST_ON_ANY_SCREEN";
  const float limit = 24.0f * ImGui::GetFontSize();
  REQUIRE(width_of(longest) > limit);
  s.f.add_event({.t_us = 2'900'000, .event = "PLUGIN_ERROR", .source = "PLUGIN", .reason = longest, .code = "E-PLG", .i1 = 0});
  s.text();
  table = s.text();
  CHECK(Screen::column("Reason").WidthGiven == limit);
  CHECK_FALSE(has(table, longest));
  CHECK(has(table, "A_REASON_LONGER_THAN"));
  CHECK(has(s.text_at("Reason", 0), longest));
}

TEST_CASE("A warning about the policy is explained by its code, and the interface reports it", "[gui_tables][events_panel]") {
  Screen s;
  // The two causes: an action refused in the lenient mode, and the end of the time for an admission decision.
  s.f.add_event({.t_us = 2'100'000, .event = "WARNING", .source = "PLUGIN", .reason = "ERR_NO_TRACK", .code = "W-PLG",
                 .tag = "on_look_complete:request_look", .i1 = 0, .i2 = 1});
  s.f.add_event({.t_us = 2'200'000, .event = "WARNING", .source = "PLUGIN", .reason = "ERR_NOT_ADMITTED", .code = "W-PLG",
                 .tag = "admission_timeout:4", .i1 = 0, .i2 = 9});
  const VariantText warning = variant_text("W-PLG");
  REQUIRE(std::string_view(warning.tooltip) != variant_text("WARNING").tooltip);
  RunInspection inspection;
  s.panel.investigation = &inspection;
  s.text();
  for (const int row : {0, 1}) {
    CAPTURE(row);
    const auto text = s.text_at("Event", row);
    INFO(text);
    CHECK(has(text, warning.tooltip));
    CHECK_FALSE(has(text, variant_text("WARNING").tooltip));
  }
  // Also where the title is cut: the tooltip gives the full title first.
  ImGui::GetIO().DisplaySize.x = 420.0f;
  s.ui.mouse_at(5.0f, 690.0f);
  s.text();
  CHECK_FALSE(has(s.text(), warning.name));
  for (const int row : {0, 1}) {
    CAPTURE(row);
    const auto text = s.text_at("Event", row);
    INFO(text);
    const auto title = text.find(warning.name);
    REQUIRE(title != text.npos);
    CHECK(text.find(warning.tooltip) > title);
    CHECK(has(text, warning.tooltip));
  }
  // The details of both events.
  const auto vm = s.f.view(3'000'000, true, GuiState::REPLAY, s.wall, ViewSource::REPLAY);
  PanelContext ctx{vm, s.str, s.act, ScreenId::EVENTS, 1.0f, false};
  for (const sim::Time t : {2'100'000, 2'200'000}) {
    CAPTURE(t);
    REQUIRE(s.panel.find_event(ctx, t));
    REQUIRE(inspection.selected);
    CHECK(inspection.selected->outcome == warning.name);
    const auto& fields = inspection.selected->fields;
    const auto field = [&](std::string_view name) {
      const auto it = std::find_if(fields.begin(), fields.end(), [&](const InspectionField& f) { return f.name == name; });
      REQUIRE(it != fields.end());
      return *it;
    };
    CHECK(field("Reported by").value == "Policy interface");
    CHECK(field("Reported by").exact == "PLUGIN");
    CHECK(field("Issue code").explanation == warning.tooltip);
    // The explanation refers to the status of the interface, so the status is among the normal details.
    CHECK(field("Reason").exact == (t == 2'100'000 ? "ERR_NO_TRACK" : "ERR_NOT_ADMITTED"));
    CHECK_FALSE(field("Reason").exact_only);
  }
}

TEST_CASE("The details of an event name an outcome and keep the names of a policy", "[gui_tables][events_panel]") {
  Screen s;
  s.f.add_event({.t_us = 2'100'000, .event = "DECISION_REPORT", .source = "PLUGIN", .reason = "HOLD-DECLARED",
                 .tag = "VKB-REVISIT", .i1 = 0, .i2 = 4000});
  s.f.add_event({.t_us = 2'200'000, .event = "TRACK_DELETE", .source = "TRACK_MGMT", .track = 4, .reason = "SHED"});
  s.f.add_event({.t_us = 2'300'000, .event = "PLUGIN_COUNT", .source = "PLUGIN", .tag = "LOOK", .i1 = 0, .f1 = 3.0});
  RunInspection inspection;
  s.panel.investigation = &inspection;
  s.text();
  const auto vm = s.f.view(3'000'000, true, GuiState::REPLAY, s.wall, ViewSource::REPLAY);
  PanelContext ctx{vm, s.str, s.act, ScreenId::EVENTS, 1.0f, false};
  const auto field = [&](sim::Time t, std::string_view name) {
    REQUIRE(s.panel.find_event(ctx, t));
    REQUIRE(inspection.selected);
    const auto& fields = inspection.selected->fields;
    const auto it = std::find_if(fields.begin(), fields.end(), [&](const InspectionField& f) { return f.name == name; });
    REQUIRE(it != fields.end());
    return *it;
  };
  CHECK(field(2'100'000, "Decision").value == "VKB-REVISIT");
  CHECK(field(2'300'000, "Counter").value == "LOOK");
  const auto reason = field(2'200'000, "Reason");
  CHECK(reason.value == "Dropped by the policy");
  CHECK(reason.explanation == "The policy dropped a previously admitted track.");
  CHECK(reason.exact == "SHED");
}

TEST_CASE("Other views and the event list agree on the events that the search finds", "[gui_tables][events_panel]") {
  Screen s;
  s.f.add_event({.t_us = 2'500'000, .event = "TRACK_DELETE", .source = "TRACK_MGMT", .track = 4, .reason = "SCENARIO_END"});
  s.text();
  const auto vm = s.f.view(3'000'000, true, GuiState::REPLAY, s.wall, ViewSource::REPLAY);
  PanelContext ctx{vm, s.str, s.act, ScreenId::EVENTS, 1.0f, false};
  REQUIRE(s.panel.on_shortcut(PanelShortcut::FILTER, ctx));
  s.text();
  s.text();
  ImGui::GetIO().AddInputCharactersUTF8("scenario ended");
  s.text();
  s.text();
  REQUIRE(s.panel.filter().text == "scenario ended");
  REQUIRE(s.panel.index().size() == 1);
  for (std::size_t row = 0; row < s.f.stores[Ring::EVENT].size(); ++row) {
    CAPTURE(row);
    CHECK(s.panel.includes_event(vm, row) == (row == 3));
  }
}

TEST_CASE("An input warning about an acceleration limit gives its cause", "[gui_tables][events_panel]") {
  Screen s;
  s.f.add_event({.t_us = 2'500'000, .event = "CFG_WARNING", .source = "ENGINE", .target = 3, .reason = "SCN_AIRLIM",
                 .code = "W-AIRLIM"});
  RunInspection inspection;
  s.panel.investigation = &inspection;
  s.frame(true);
  const auto vm = s.f.view(3'000'000, true, GuiState::RUNNING, s.wall);
  PanelContext ctx{vm, s.str, s.act, ScreenId::EVENTS};
  REQUIRE(s.panel.find_event(ctx, 2'500'000));
  REQUIRE(inspection.selected);
  CHECK(inspection.selected->outcome == "Input warning · a target exceeds its acceleration limit");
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
