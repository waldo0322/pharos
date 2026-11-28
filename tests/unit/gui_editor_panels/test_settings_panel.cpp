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
          "[gui_editor_panels][settings_panel][TST-GUI-005]") {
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
