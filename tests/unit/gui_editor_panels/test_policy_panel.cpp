// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/test_policy_panel.cpp: the POLICY screen of CH13 13.2.3 drawn headless over the real
// editor model in the editor states (a multi-layer item in the slots, an empty L1), the edit lock under a click sweep
// in RUNNING (REQ-GUI-006), and Ctrl+C of a PluginMeta cell. The slot edits themselves are test_policy_view.cpp's.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <imgui_internal.h>
#include <string>
#include <vector>

#include "core/config/values.hpp"
#include "gui/panels/editor/policy_panel.hpp"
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
  Screen() {
    open_settled(editor, scenario_file("scn_arc_single"), wall);
    vm.state = GuiState::EDIT;
  }
  void draw() {
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::POLICY, 1.0f, false};
      panel->draw(ctx);
      CHECK_FALSE(ctx.truth_drawn);
    });
  }
  void click(float x, float y) {
    ui.click(x, y, [&] {
      PanelContext ctx{vm, str, act, ScreenId::POLICY, 1.0f, false};
      panel->draw(ctx);
    });
  }
  std::int64_t wall = 0;
  ed::EditorService editor{editor_config()};
  LinkedActions act{&editor};
  Strings str;
  HeadlessUi ui;
  std::unique_ptr<Panel> panel = sim::gui::panels::make_policy_panel();
  ViewModel vm;
};

std::string plugins_of(const ed::EditorService& e) {
  const auto* v = e.doc()->find("policy.plugins");
  return v != nullptr ? sim::core::config::value_text(*v) : std::string("-");
}

}  // namespace

TEST_CASE("POLICY draws over the slots of the document in every editor state (13.2.3)",
          "[gui_editor_panels][policy_panel]") {
  Screen s;
  for (const GuiState st : {GuiState::EDIT, GuiState::READY, GuiState::RUNNING, GuiState::FINISHED}) {
    s.vm.state = st;
    for (int i = 0; i < 2; ++i) s.draw();
  }
  // A multi-layer item in the slots (locked L2), and an empty L1 (the CFG_PLUGIN verdict lines).
  s.vm.state = GuiState::EDIT;
  s.editor.queue_edit([](ed::ScenarioDoc& d) { return d.set_value("policy.plugins", "[\"ALG-MWMR-v1\"]"); });
  apply_settled(s.editor, s.wall);
  for (int i = 0; i < 2; ++i) s.draw();
  s.editor.queue_edit([](ed::ScenarioDoc& d) { return d.set_value("policy.plugins", "[]"); });
  apply_settled(s.editor, s.wall);
  CHECK_FALSE(s.editor.last_validation()->valid);
  for (int i = 0; i < 2; ++i) s.draw();
  CHECK(s.act.events.empty());  // drawing raises nothing
  CHECK(plugins_of(s.editor) == "[]");
}

TEST_CASE("POLICY in RUNNING: a click sweep changes nothing (REQ-GUI-006); Ctrl+C copies the selected layer owner",
          "[gui_editor_panels][policy_panel][TST-GUI-005]") {
  Screen s;
  s.vm.state = GuiState::RUNNING;
  for (int i = 0; i < 2; ++i) s.draw();
  const std::uint64_t rev = s.editor.doc()->revision();
  for (float y = 10.0f; y < 1300.0f; y += 8.0f) {
    for (const float x : {40.0f, 300.0f, 450.0f, 880.0f}) s.click(x, y);
  }
  CHECK(std::none_of(s.act.events.begin(), s.act.events.end(), [](GuiEvent e) { return e == GuiEvent::EDIT_VALUE; }));
  CHECK(s.editor.doc()->revision() == rev);
  Screen fresh;  // the sweep closed the collapsing headers it clicked
  fresh.vm.state = GuiState::RUNNING;
  for (int i = 0; i < 2; ++i) fresh.draw();
  const auto scope = ImHashStr("policy",0,ImHashStr("screen"));
  auto* table = GImGui->Tables.GetByKey(ImHashStr("##slots",0,scope));
  REQUIRE(table);
  const auto& roles = table->Columns[0];
  const float line = ImGui::GetTextLineHeightWithSpacing();
  fresh.click((roles.MinX + roles.MaxX)*.5f,table->OuterRect.Min.y + 1.8f*line);
  fresh.ui.mouse_at(-100.f,-100.f);
  fresh.draw();
  PanelContext ctx{fresh.vm,fresh.str,fresh.act,ScreenId::POLICY,1.f,false};
  REQUIRE(fresh.panel->on_shortcut(PanelShortcut::COPY,ctx));
  CHECK(fresh.act.copies.back() == "ALG-EDF-v1");
}

TEST_CASE("Scheduling policy shows inactive declarations and a component without parameters",
          "[gui_editor_panels][policy_panel]") {
  Screen s;
  s.editor.queue_edit([](ed::ScenarioDoc& doc) {
    doc.set_value("alg.wb.lambda","0.7");
    return doc.set_value("policy.plugins", R"(["ALG-EDF-v1","ALG-EXT-TL3-v1"])");
  });
  apply_settled(s.editor,s.wall);
  s.draw();
  std::string visible;
  s.ui.frame([&] {
    PanelContext ctx{s.vm,s.str,s.act,ScreenId::POLICY,1.0f};
    ImGui::LogToBuffer();
    s.panel->draw(ctx);
    visible = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
  });
  CHECK(visible.find("Test plug-in taking L3 has no parameters.") != std::string::npos);
  CHECK(visible.find("Unused policy settings · Watson–Blair revisit rule") != std::string::npos);
  CHECK(visible.find("Observation requests (L1)") != std::string::npos);
  CHECK(visible.find("Job dispatch (L2)") != std::string::npos);
  CHECK(visible.find("Admission and resources (L3)") != std::string::npos);
}
