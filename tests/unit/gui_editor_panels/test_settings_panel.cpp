// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/test_settings_panel.cpp: the SETTINGS screen of CH13 13.2.2 drawn headless over the real
// editor model: no editor link, the filter box (Ctrl+F) and exact copy of a selected effective cell (Ctrl+C,
// 13.3.6, 13.4.4), and the edit lock of 13.3.1 under a click sweep in RUNNING (REQ-GUI-006).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <imgui_internal.h>
#include <string>
#include <vector>

#include "gui/panels/editor/settings_panel.hpp"
#include "gui/panels/editor/setup_inspector.hpp"
#include "unit/gui_editor_panels/panels_fixture.hpp"

using namespace eptest;
using sim::gui::GuiState;
using sim::gui::Panel;
using sim::gui::PanelContext;
using sim::gui::PanelShortcut;
using sim::gui::ScreenId;
using sim::gui::Strings;
using sim::gui::ViewModel;

namespace {

struct Screen {
  ed::EditorService editor{editor_config()};
  LinkedActions act{&editor};
  Strings str;
  HeadlessUi ui;
  std::unique_ptr<Panel> panel = sim::gui::panels::make_settings_panel();
  ViewModel vm;
  bool truth = false;

  Screen() {
    std::int64_t w = 0;
    open_settled(editor, scenario_file("scn_arc_single"), w);
    vm.state = GuiState::READY;
  }
  void draw() {
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::SETTINGS, 1.0f, false};
      panel->draw(ctx);
      truth = ctx.truth_drawn;
    });
  }
  bool shortcut(PanelShortcut k) {
    PanelContext ctx{vm, str, act, ScreenId::SETTINGS, 1.0f, false};
    return panel->on_shortcut(k, ctx);
  }
};

}  // namespace

TEST_CASE("Settings reveals a field excluded by the current search", "[gui_editor_panels][highlight]") {
  Screen s;
  s.draw();
  s.shortcut(PanelShortcut::FILTER);
  s.draw();
  s.draw();
  s.ui.type("does-not-match-any-key");
  s.draw();
  ImGui::ClearActiveID();
  s.act.reveal({ScreenId::SETTINGS, sim::gui::DestinationKind::FIELD, "radar.pt_w"});
  for (int i = 0; i < 8; ++i) s.draw();
  REQUIRE_FALSE(s.act.navigation->pending);
  auto* win = GImGui->NavWindow;
  REQUIRE(win != nullptr);
  CHECK(GImGui->NavId != 0);
  CHECK(win->InnerClipRect.Overlaps(ImGui::WindowRectRelToAbs(win, win->NavRectRel[0])));
}

TEST_CASE("SETTINGS without an editor link says so and acts on nothing", "[gui_editor_panels][settings_panel]") {
  sim::gui::editor_panels::EditorScreens none;
  CHECK(none.editor == nullptr);
  HeadlessUi ui;
  ed::EditorService e(editor_config());
  LinkedActions act(nullptr);
  Strings str;
  ViewModel vm;
  vm.state = GuiState::EDIT;
  auto panel = sim::gui::panels::make_settings_panel();
  for (int i = 0; i < 3; ++i) {
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::SETTINGS, 1.0f, false};
      panel->draw(ctx);
      CHECK_FALSE(ctx.truth_drawn);
    });
  }
  PanelContext ctx{vm, str, act, ScreenId::SETTINGS, 1.0f, false};
  CHECK_FALSE(panel->on_shortcut(PanelShortcut::COPY, ctx));
  CHECK(act.events.empty());
}

TEST_CASE("Input audit copies the selected override value after the pointer leaves the table",
          "[gui_editor_panels][settings_panel]") {
  Screen s;
  sim::gui::UserEventArgs override_seed;
  override_seed.field = sim::gui::UserEventArgs::RunField::SEED;
  override_seed.value = 345678;
  s.editor.edit(override_seed);
  for (int i = 0; i < 3; ++i) s.draw();
  CHECK_FALSE(s.truth);  // the form draws no truth element (13.3.2)
  CHECK_FALSE(s.shortcut(PanelShortcut::FOLLOW));
  CHECK_FALSE(s.shortcut(PanelShortcut::FIT));
  CHECK(s.shortcut(PanelShortcut::FILTER));
  for (int i = 0; i < 2; ++i) s.draw();
  s.ui.type("run.master_seed");
  for (int i = 0; i < 3; ++i) s.draw();
  auto* table = GImGui->Tables.GetByKey(ImHashStr("##audit",0,ImHashStr("settings",0,ImHashStr("screen"))));
  REQUIRE(table);
  REQUIRE(table->CurrentRow == 2);  // header, owner, matching setting
  const auto& column = table->Columns[1];
  s.ui.click((column.MinX + column.MaxX)*.5f,(table->RowPosY1 + table->RowPosY2)*.5f,[&] {
    PanelContext ctx{s.vm,s.str,s.act,ScreenId::SETTINGS,1.f,false};
    s.panel->draw(ctx);
  });
  s.ui.mouse_at(-100.f,-100.f);
  s.draw();
  REQUIRE(s.shortcut(PanelShortcut::COPY));
  CHECK(s.act.copies.back() == "345678");
  CHECK(s.editor.inspected_path == "run.master_seed");
  CHECK(s.act.events.empty());  // looking edits nothing
}

TEST_CASE("SETTINGS in RUNNING: a click sweep over the open form changes nothing (REQ-GUI-006)",
          "[gui_editor_panels][settings_panel]") {
  Screen s;
  s.vm.state = GuiState::RUNNING;
  s.draw();
  CHECK(s.shortcut(PanelShortcut::FILTER));
  s.draw();
  s.ui.type("track_class.aircraft");
  for (int i = 0; i < 3; ++i) s.draw();
  const std::uint64_t rev = s.editor.doc()->revision();
  for (float y = 30.0f; y < 900.0f; y += 9.0f) {
    for (const float x : {60.0f, 300.0f, 420.0f, 860.0f}) s.ui.click(x, y, [&] {
        PanelContext ctx{s.vm, s.str, s.act, ScreenId::SETTINGS, 1.0f, false};
        s.panel->draw(ctx);
      });
  }
  CHECK(std::none_of(s.act.events.begin(), s.act.events.end(),
                     [](GuiEvent e) { return e == GuiEvent::EDIT_VALUE || e == GuiEvent::SAVE || e == GuiEvent::NEW; }));
  CHECK(s.editor.doc()->revision() == rev);
  CHECK_FALSE(s.editor.has_unsaved_edits());
}

TEST_CASE("The radar page shows the dwell length rule and only the values that it uses",
          "[gui_editor_panels][settings_panel]") {
  Screen s;
  const auto root = own_root("dwell_rule_page");
  const auto open = [&](const char* rule) {
    std::string text = read_text(scenario_file("scn_arc_single"));
    replace(text, "id = \"SCN-ARC-SINGLE\"", "id = \"SCN-DWELL-RULE\"");  // a scenario of the user, which can be edited
    replace(text, "[models]\n", std::string("[models]\nMDL-RAD-DWELL-v1 = \"") + rule + "\"\n");
    const auto file = root / "scenarios" / (std::string(rule) + ".toml");
    write_text(file, text);
    std::int64_t w = 0;
    open_settled(s.editor, file, w);
    s.editor.rendered_page = ed::SetupPage::Radar;
  };
  const auto visible = [&] {
    std::string text;
    for (int i = 0; i < 3; ++i) s.draw();
    s.ui.frame([&] {
      PanelContext ctx{s.vm,s.str,s.act,ScreenId::SETTINGS,1.f,false};
      ImGui::LogToBuffer(0);
      s.panel->draw(ctx);
      text = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return text;
  };
  const auto has = [](const std::string& text, std::string_view part) { return text.find(part) != text.npos; };
  constexpr std::string_view kSentence =
      "The dwell length rule belongs to the radar and is the same for every scheduling policy.";

  open("BY-RANGE");
  std::string text = visible();
  CHECK(has(text, kSentence));
  CHECK(has(text, "Dwell length by range"));
  for (const char* label :
       {"Dwell length rule", "Shortest dwell", "Dwell length step", "Longest dwell", "Range margin of a dwell"}) {
    CAPTURE(label);
    CHECK(has(text, label));
  }
  // The check box "Edit reference values" makes the four values editable. An editable time shows its seconds after "= ".
  CHECK_FALSE(has(text, "= 0.002 s"));
  for (float y = 5.0f; y < 200.0f && !has(text, "= 0.002 s"); y += 5.0f) {
    s.ui.click(16.0f, y, [&] {
      PanelContext ctx{s.vm,s.str,s.act,ScreenId::SETTINGS,1.f,false};
      s.panel->draw(ctx);
    });
    text = visible();
  }
  CHECK(has(text, "= 0.002 s"));

  // With one length, the three values of the rule by range are not listed.
  open("BLAIR");
  text = visible();
  CHECK(has(text, kSentence));
  CHECK(has(text, "One length for all dwells"));
  CHECK(has(text, "Shortest dwell"));
  CHECK(has(text, "= 0.001 s"));
  for (const char* label : {"Dwell length step", "Longest dwell", "Range margin of a dwell"}) {
    CAPTURE(label);
    CHECK_FALSE(has(text, label));
  }
  // A link to one of them shows it, but it cannot be edited.
  s.act.reveal({ScreenId::SETTINGS, sim::gui::DestinationKind::FIELD, "radar.dwell_max_us"});
  text = visible();
  CHECK(has(text, "Longest dwell"));
  CHECK_FALSE(has(text, "= 0.002 s"));
}

TEST_CASE("The scenario can drop a setting that the selected method does not use",
          "[gui_editor_panels][settings_panel]") {
  // One length for all dwells uses no step and no longest dwell; a run without search uses no block and no frame. Two of
  // the values are also outside their range, so that the scenario cannot run while it holds them.
  struct Unused {
    ed::SetupPage page;
    const char *section, *path, *name;
    bool valid;
  };
  Screen s;
  const auto root = own_root("unused_setting");
  int n = 0;
  for (const Unused& u :
       {Unused{ed::SetupPage::Radar, "[radar]\ndwell_step_us = 0\n", "radar.dwell_step_us", "Dwell length step", false},
        Unused{ed::SetupPage::Radar, "[radar]\ndwell_max_us = 3000\n", "radar.dwell_max_us", "Longest dwell", true},
        Unused{ed::SetupPage::Search, "[search]\nblock_us = 0\n", "search.block_us", "Reservation duration", false},
        Unused{ed::SetupPage::Search, "[search]\nframe_us = 5_000_000\n", "search.frame_us", "Frame duration", true}}) {
    CAPTURE(u.path);
    std::string text = read_text(scenario_file("scn_arc_single"));
    replace(text, "id = \"SCN-ARC-SINGLE\"", "id = \"SCN-UNUSED-SETTING\"");
    replace(text, "[models]\n", "[models]\nMDL-RAD-DWELL-v1 = \"BLAIR\"\n");
    const auto file = root / "scenarios" / (std::to_string(n++) + ".toml");
    write_text(file, text + "\n" + u.section);
    std::int64_t wall = 0;
    open_settled(s.editor, file, wall);
    s.editor.rendered_page = u.page;
    const auto findings = [&] {
      std::vector<std::string> rules;
      for (const auto& m : s.editor.last_validation()->messages) if (m.path == u.path) rules.push_back(m.rule);
      return rules;
    };
    CHECK_FALSE(findings().empty());
    CHECK(s.editor.last_validation()->valid == u.valid);

    // The finding leads to the setting. Its row has one link, which removes it, and no field to change it.
    s.act.reveal({ScreenId::SETTINGS, sim::gui::DestinationKind::FIELD, u.path});
    for (int i = 0; i < 3; ++i) s.draw();
    std::string page;
    s.ui.frame([&] {
      PanelContext ctx{s.vm, s.str, s.act, ScreenId::SETTINGS, 1.0f, false};
      ImGui::LogToBuffer(0);
      s.panel->draw(ctx);
      page = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    INFO(page);
    CHECK(page.find("Remove input") != page.npos);
    CHECK(page.find("Remove input") == page.rfind("Remove input"));
    const auto name = page.find(u.name);
    REQUIRE(name != page.npos);
    const auto row = page.substr(name, page.find(" ] |", name) - name);
    INFO(row);
    CHECK(row.find("| Scenario") != row.npos);
    CHECK(row.find("Use default") == row.npos);
    CHECK(row.ends_with("[ Remove input"));

    // Click down the last column from the top of the row, which has the focus, until the link is hit.
    auto* window = GImGui->NavWindow;
    REQUIRE(window != nullptr);
    const ImRect focus = ImGui::WindowRectRelToAbs(window, window->NavRectRel[0]);
    const ImGuiTable* table = nullptr;
    for (int i = 0; i < GImGui->Tables.GetMapSize(); ++i) {
      const auto* t = GImGui->Tables.TryGetMapData(i);
      if (t && t->LastFrameActive == ImGui::GetFrameCount() && t->ColumnsCount == 3 && t->OuterRect.Contains(focus)) table = t;
    }
    REQUIRE(table != nullptr);
    REQUIRE(s.editor.doc()->find(u.path) != nullptr);
    const float x = table->Columns[2].WorkMinX + 12.0f;
    for (float y = focus.Min.y; y < focus.Min.y + 60.0f && s.editor.doc()->find(u.path); y += 5.0f) s.ui.click(x, y, [&] {
        PanelContext ctx{s.vm, s.str, s.act, ScreenId::SETTINGS, 1.0f, false};
        s.panel->draw(ctx);
      });
    CHECK(s.editor.doc()->find(u.path) == nullptr);
    apply_settled(s.editor, wall);
    CHECK(findings().empty());
    CHECK(s.editor.last_validation()->valid);
  }
}

TEST_CASE("The details of a dwell value give its unit and its limits", "[gui_editor_panels][settings_panel]") {
  Screen s;
  const auto inspector = sim::gui::editor_panels::make_setup_inspector();
  struct Expected { const char *path, *heading, *allowed; };
  for (const Expected& want : {Expected{"radar.dwell_time_us", "Shortest dwell (µs)", "Allowed   188 – 1000000 µs"},
                               Expected{"radar.dwell_step_us", "Dwell length step (µs)", "Allowed   1 – 1000000 µs"},
                               Expected{"radar.dwell_max_us", "Longest dwell (µs)", "Allowed   1 – 1000000 µs"},
                               Expected{"radar.dwell_margin_m", "Range margin of a dwell (m)", "Allowed   0 – 100000 m"}}) {
    CAPTURE(want.path);
    s.editor.inspected_path = want.path;
    std::string text;
    for (int i = 0; i < 2; ++i) {
      s.ui.frame([&] {
        PanelContext ctx{s.vm, s.str, s.act, ScreenId::SETTINGS, 1.0f, false};
        ImGui::LogToBuffer(0);
        inspector->draw(ctx);
        text = GImGui->LogBuffer.c_str();
        ImGui::LogFinish();
      });
    }
    CHECK(text.find(want.heading) != text.npos);
    CHECK(text.find(want.allowed) != text.npos);
  }
}

TEST_CASE("Single-run recording offers a level and omits the campaign-cell setting",
          "[gui_editor_panels][settings_panel]") {
  Screen s;
  s.editor.rendered_page = ed::SetupPage::Recording;
  s.draw();
  std::string visible;
  s.ui.frame([&] {
    PanelContext ctx{s.vm,s.str,s.act,ScreenId::SETTINGS,1.f,false};
    ImGui::LogToBuffer(0);
    s.panel->draw(ctx);
    visible = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
  });
  CHECK(visible.find("Recording level") != std::string::npos);
  CHECK(visible.find("Detailed runs per campaign cell") == std::string::npos);
  CHECK_FALSE(s.shortcut(PanelShortcut::FILTER));
  CHECK_FALSE(s.act.navigation.has_value());
}
