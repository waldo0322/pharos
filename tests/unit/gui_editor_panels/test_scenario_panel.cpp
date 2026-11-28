// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/test_scenario_panel.cpp: the SCENARIO screen of CH13 13.2.1 drawn headless over the
// real editor model: the states in which it is visible, the TRUTH badge rule of its preview (13.3.2), the edit lock
// under a click sweep in a run state (REQ-GUI-006), and the "open" button of a section another screen edits.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <imgui_internal.h>

#include <string>
#include <vector>

#include "gui/panels/editor/scenario_panel.hpp"
#include "unit/gui_editor_panels/panels_fixture.hpp"
#if defined(GUI_EDITOR_HAVE_SCENARIO)
#include "unit/gui_editor/world_stage.hpp"
#endif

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
  explicit Screen(ed::EditorConfig c, const char* scenario = "scn_arc_single") : editor(std::move(c)) {
    std::int64_t w = 0;
    open_settled(editor, scenario_file(scenario), w);
    vm.state = GuiState::READY;
  }
  bool draw() {
    bool truth = false;
    ui.frame([&] {
      PanelContext ctx{vm, str, act, ScreenId::SCENARIO, 1.0f, false};
      panel->draw(ctx);
      truth = ctx.truth_drawn;
    });
    return truth;
  }
  ed::EditorService editor;
  LinkedActions act{&editor};
  Strings str;
  HeadlessUi ui;
  std::unique_ptr<Panel> panel = sim::gui::panels::make_scenario_panel();
  ViewModel vm;
};

}  // namespace

TEST_CASE("A route expands the selected target and scrolls its nested cell into keyboard focus",
          "[gui_editor_panels][scenario_panel]") {
  Screen s(editor_config());
  s.act.reveal({ScreenId::SCENARIO, sim::gui::DestinationKind::FIELD, "target[t1].arc.turns", {}, "[0].t_on_us"});
  for (int i = 0; i < 8; ++i) s.draw();
  REQUIRE(s.act.navigation);
  REQUIRE_FALSE(s.act.navigation->pending);
  auto* window = GImGui->NavWindow;
  REQUIRE(window != nullptr);
  REQUIRE(GImGui->NavId != 0);
  CHECK(window->InnerClipRect.Overlaps(ImGui::WindowRectRelToAbs(window, window->NavRectRel[0])));
  const auto cell = GImGui->NavId;
  const auto center = ImGui::WindowRectRelToAbs(window, window->NavRectRel[0]).GetCenter();
  INFO(window->Name << "  cell=" << cell << " at " << center.x << ", " << center.y
       << "  address=" << s.act.navigation->to.subfield);
  ImGui::ActivateItemByID(cell);
  s.draw();
  auto* input = ImGui::GetInputTextState(cell);
  REQUIRE(input != nullptr);
  REQUIRE(std::string(input->TextA.Data) == "40,000,000");
  REQUIRE(ImGui::GetActiveID() == cell);
  auto& io = ImGui::GetIO();
  io.AddKeyEvent(ImGuiMod_Ctrl, true);
  io.AddKeyEvent(ImGuiKey_A, true);
  s.draw();
  io.AddKeyEvent(ImGuiKey_A, false);
  io.AddKeyEvent(ImGuiMod_Ctrl, false);
  s.draw();
  s.ui.type("41 s");
  s.draw();
  s.draw();
  INFO("typed=" << GImGui->InputTextState.TextA.Data << " active=" << ImGui::GetActiveID());
  REQUIRE(s.act.typed_edit);
  REQUIRE(s.act.commit_typed());
  const auto* turns = s.editor.doc()->element(ed::Section::TARGET, 0)->find_path("arc.turns");
  CHECK(turns->as_array().front().find("t_on_us")->as_int() == 41'000'000);
}

TEST_CASE("SCENARIO draws in every state it is visible in, in English", "[gui_editor_panels][scenario_panel]") {
  Screen s(editor_config());
  for (const GuiState st : {GuiState::EDIT, GuiState::READY, GuiState::RUNNING, GuiState::PAUSED, GuiState::FINISHED,
                            GuiState::ABORTED}) {
    s.vm.state = st;
    for (int i = 0; i < 2; ++i) CHECK_FALSE(s.draw());  // no preview without stage S3: no truth element
  }
  s.vm.state = GuiState::EDIT;
  for (int i = 0; i < 2; ++i) s.draw();
  CHECK(s.act.events.empty());
  PanelContext ctx{s.vm, s.str, s.act, ScreenId::SCENARIO, 1.0f, false};
  CHECK_FALSE(s.panel->on_shortcut(PanelShortcut::FILTER, ctx));
  CHECK_FALSE(s.panel->on_shortcut(PanelShortcut::FOLLOW, ctx));
}

TEST_CASE("SCENARIO in FINISHED: a click sweep changes nothing (REQ-GUI-006); aircraft fields have one owner",
          "[gui_editor_panels][scenario_panel][TST-GUI-005]") {
  Screen s(editor_config());
  s.vm.state = GuiState::FINISHED;
  for (int i = 0; i < 2; ++i) s.draw();
  const std::uint64_t rev = s.editor.doc()->revision();
  for (float y = 20.0f; y < 1300.0f; y += 7.0f) {
    for (const float x : {30.0f, 200.0f, 450.0f, 700.0f}) s.ui.click(x, y, [&] {
        PanelContext ctx{s.vm, s.str, s.act, ScreenId::SCENARIO, 1.0f, false};
        s.panel->draw(ctx);
      });
  }
  CHECK(std::none_of(s.act.events.begin(), s.act.events.end(), [](GuiEvent e) {
    return e == GuiEvent::EDIT_VALUE || e == GuiEvent::SAVE || e == GuiEvent::NEW;
  }));
  CHECK(s.editor.doc()->revision() == rev);
  CHECK(s.act.opened.empty());  // The aircraft editor contains no foreign sections.
}

#if defined(GUI_EDITOR_HAVE_SCENARIO)
TEST_CASE("A generated member's validation link identifies its authored group and preview time",
          "[gui_editor_panels][scenario_panel][preview]") {
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  auto config = editor_config();
  config.scenario_stage = &stage;
  Screen s(std::move(config), "scn_load_base");
  const auto& messages = s.editor.last_validation()->messages;
  const auto it = std::find_if(messages.begin(), messages.end(), [](const auto& m) { return m.target_id >= 0; });
  REQUIRE(it != messages.end());
  const auto route = s.editor.validation_destination(static_cast<std::size_t>(it - messages.begin()));
  CHECK(route.kind == sim::gui::DestinationKind::FIELD);
  CHECK(route.path == "target_group[ac].name");
  CHECK(route.target_id == it->target_id);
  CHECK(route.time_us == it->t_us);
  CHECK(route.detail.find(it->source.text()) != std::string::npos);
  s.act.reveal(route);
  for (int i = 0; i < 10; ++i) s.draw();
  REQUIRE_FALSE(s.act.navigation->pending);
  auto* win = GImGui->NavWindow;
  REQUIRE(win != nullptr);
  CHECK(win->InnerClipRect.Overlaps(ImGui::WindowRectRelToAbs(win, win->NavRectRel[0])));
  const auto id = GImGui->NavId;
  ImGui::ActivateItemByID(id);
  s.draw();
  const auto* input = ImGui::GetInputTextState(id);
  REQUIRE(input != nullptr);
  CHECK(std::string(input->TextA.Data) == "ac");
}

TEST_CASE("SCENARIO preview: drawn with stage S3; the TRUTH badge only while the truth display is on (13.3.2)",
          "[gui_editor_panels][scenario_panel][preview]") {
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  ed::EditorConfig c = editor_config();
  c.scenario_stage = &stage;
  Screen s(c);
  REQUIRE(s.editor.preview() != nullptr);
  s.vm.truth_shown = false;
  for (int i = 0; i < 2; ++i) CHECK_FALSE(s.draw());
  s.vm.truth_shown = true;
  CHECK(s.draw());
}

TEST_CASE("Workload preview releases the aircraft controls and restoring Flight paths restores its subject",
          "[gui_editor_panels][scenario_panel][preview]") {
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  auto config = editor_config();
  config.scenario_stage = &stage;
  Screen s(std::move(config), "scn_load_base");
  ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  REQUIRE(s.editor.preview());
  const auto& aircraft = s.editor.preview()->targets.front();
  sim::gui::Destination subject{ScreenId::SCENARIO, sim::gui::DestinationKind::SCREEN, "Scenario preview"};
  subject.target_id = aircraft.target_id;
  subject.time_us = 145'550'000;
  s.act.reveal(subject);
  std::string text;
  ImGuiID plot_choice = 0, visible_paths = 0;
  const auto draw = [&] {
    s.ui.frame([&] {
      ImGui::PushID("scenario");
      ImGui::PushID("preview");
      plot_choice = ImGui::GetID("##preview_plot");
      visible_paths = ImGui::GetID("Visible paths...");
      ImGui::PopID();
      ImGui::PopID();
      PanelContext ctx{s.vm, s.str, s.act, ScreenId::SCENARIO, 1.f};
      ctx.portion = PanelContext::Portion::Preview;
      ImGui::LogToBuffer();
      s.panel->draw(ctx);
      text = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
  };
  draw();
  draw();
  REQUIRE(s.editor.visible_preview_subject);
  CHECK(s.editor.visible_preview_subject->first == aircraft.target_id);
  CHECK(s.editor.visible_preview_subject->second == subject.time_us);
  CHECK(text.find("Edit source group") != std::string::npos);
  ImGui::ActivateItemByID(visible_paths);
  draw();
  draw();
  REQUIRE_FALSE(GImGui->OpenPopupStack.empty());
  auto* paths = GImGui->OpenPopupStack.back().Window;
  REQUIRE(paths != nullptr);
  const auto select_only = paths->GetID("Show selected only");
  const auto show_all = paths->GetID("Show all");
  ImGui::ActivateItemByID(select_only);
  draw();
  CHECK(text.find("1 of 100 paths visible") != std::string::npos);
  ImGui::ActivateItemByID(show_all);
  draw();
  CHECK(text.find("100 of 100 paths visible") != std::string::npos);
  draw();  // Release Show all before the next keyboard action.
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
  draw();
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
  draw();
  REQUIRE(GImGui->OpenPopupStack.empty());
  auto restore = s.panel->bookmark();
  ImGui::ActivateItemByID(plot_choice);
  draw();
  draw();
  REQUIRE_FALSE(GImGui->OpenPopupStack.empty());
  ImGui::ActivateItemByID(GImGui->OpenPopupStack.back().Window->GetID("Estimated utilization"));
  draw();
  draw();
  CHECK_FALSE(s.editor.visible_preview_subject);
  CHECK(text.find("Estimated requested utilization") != std::string::npos);
  CHECK(text.find("Edit source group") == std::string::npos);
  CHECK(text.find("Visible paths") == std::string::npos);
  restore();
  draw();
  REQUIRE(s.editor.visible_preview_subject);
  CHECK(s.editor.visible_preview_subject->first == aircraft.target_id);
  CHECK(s.editor.visible_preview_subject->second == subject.time_us);
}
#endif
