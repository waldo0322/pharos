// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/test_widgets.cpp: REQ-GUI-029 at screen level (TST-GUI-023 first part): every element
// of the embedded schema gets the input of its 13.2.2 type row, read independently from the type text, and appears on
// the screen that edits it; the cell rules of the structured editors; the list operations; the edit lock of the
// screen edits (REQ-GUI-006).
#include "gui/editor/setup_pages.hpp"

#include <catch2/catch_test_macros.hpp>
#include <imgui_internal.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/config/values.hpp"
#include "core/registry/ids.hpp"
#include "gui/panels/editor/field_widgets.hpp"
#include "gui/panels/editor/band_editor.hpp"
#include "gui/panels/editor/panel_common.hpp"
#include "gui/app/navigation_ui.hpp"
#include "gui/panels/editor/scenario_model.hpp"
#include "gui/panels/editor/screen_rows.hpp"
#include "gui/model/view_model.hpp"
#include "unit/gui_editor_panels/panels_fixture.hpp"

using namespace eptest;
using namespace sim::gui::editor_panels;
using sim::gui::GuiState;
using sim::serial::TomlValue;

namespace {

bool starts_with(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

// The 13.2.2 row of a type text, read from the text alone.
Widget expected_widget(const cfg::Element& e) {
  const std::string& t = e.type.text;
  if (t == "int64") return e.path.size() > 3 && e.path.substr(e.path.size() - 3) == "_us" ? Widget::UNIT_BOX : Widget::INT_BOX;
  if (t == "float64") return Widget::FLOAT_BOX;
  if (t == "bool") return Widget::CHECK_BOX;
  if (starts_with(t, "enum{")) return starts_with(e.path, "models.") ? Widget::VARIANT_LIST : Widget::LIST;
  if (t == "string") return Widget::TEXT_BOX;
  if (starts_with(t, "array<")) return Widget::LIST_EDITOR;
  if (t == "table") return Widget::FIELD_EDITOR;
  if (t == "breakpoints") return Widget::TWO_COLUMN_TABLE;
  if (t == "macro-list" || t == "turn-list" || t == "set-list") return Widget::COLUMN_TABLE;
  return Widget::TOML_BOX;  // any
}

using Count = std::map<const ed::FieldSpec*, int>;
void count(const std::vector<RowGroup>& groups, Count& c) {
  for (const RowGroup& g : groups) {
    for (const RowSpec& s : g.specs) {
      if (s.field != nullptr && (s.cls.empty() || s.cls == "aircraft")) ++c[s.field];
    }
  }
}

}  // namespace

TEST_CASE("A selected run override keeps its exact value when the pointer moves", "[gui_editor_panels][widgets]") {
  using namespace sim::gui;
  ed::EditorService editor(editor_config());
  std::int64_t wall = 0;
  open_settled(editor, scenario_file("scn_arc_single"), wall);
  UserEventArgs seed;
  seed.field = UserEventArgs::RunField::SEED;
  seed.value = 918273645;
  editor.edit(seed);
  const auto view = make_view(editor, GuiState::READY);
  const std::vector rows{key_row(view, *editor.form().find("run.end_us")),
                         key_row(view, *editor.form().find("run.master_seed"))};
  LinkedActions actions(&editor);
  HeadlessUi ui;
  Strings strings;
  ViewModel vm;
  PanelContext ctx{vm, strings, actions, ScreenId::SETTINGS, 1.f, false};
  WidgetEnv env;
  env.editor = &editor;
  env.str = &strings;
  env.editable = false;
  FieldStates states;
  ImVec2 seed_pos{}, duration_pos{}, paste_pos{};
  char paste[32] = "native selection";
  auto draw = [&] {
    RowTableOut edits;
    draw_row_table("settings",rows,states,env,edits);
    ImGui::PushID(0);
    auto* table = GImGui->Tables.GetByKey(ImGui::GetID("settings"));
    ImGui::PopID();
    REQUIRE(table);
    seed_pos = {(table->Columns[1].MinX + table->Columns[1].MaxX) * .5f,
                (table->RowPosY1 + table->RowPosY2) * .5f};
    duration_pos = {seed_pos.x,seed_pos.y - (table->RowPosY2 - table->RowPosY1)};
    ImGui::InputText("Paste",paste,sizeof paste);
    paste_pos = GImGui->LastItemData.Rect.GetCenter();
  };
  ui.frame(draw);
  ui.frame(draw);
  ui.click(duration_pos.x,duration_pos.y,draw);
  REQUIRE(copy_selected_cell(ctx));
  CHECK(actions.copies.back() == "180.000000");
  ui.click(seed_pos.x,seed_pos.y,draw);
  REQUIRE(editor.selected_cell);
  CHECK(editor.selected_cell->field == "run.master_seed");
  CHECK(editor.selected_cell->source == "This run only");
  ui.mouse_at(duration_pos.x,duration_pos.y);
  ui.frame(draw);
  ui.mouse_at(-100,-100);
  ui.frame(draw);
  REQUIRE(copy_selected_cell(ctx));
  CHECK(actions.copies.back() == "918273645");
  CHECK(editor.doc()->find("run.master_seed")->as_int() != seed.value);

  ui.click(paste_pos.x,paste_pos.y,draw);
  auto* native = ImGui::GetInputTextState(ImGui::GetActiveID());
  REQUIRE(native);
  native->SelectAll();
  CHECK_FALSE(copy_selected_cell(ctx));
  editor.close();
  CHECK_FALSE(editor.selected_cell);
}

TEST_CASE("REQ-GUI-029: every embedded schema element gets the input of its 13.2.2 type row and one screen",
          "[gui_editor_panels][widgets][REQ-GUI-029]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  const EditorView v = make_view(e, GuiState::EDIT);
  const ed::FormModel& form = e.form();
  REQUIRE(form.fields().size() == schema().elements().size());

  std::map<Widget, int> per_widget;
  for (const ed::FieldSpec& f : form.fields()) {
    INFO(f.path << " : " << f.element->type.text);
    const Widget want = expected_widget(*f.element);
    CHECK(to_token(widget_of(f, starts_with(f.path, "models."))) == to_token(want));
    ++per_widget[want];
    if (f.kind == ed::FieldKind::ARRAY) {  // the element input of row T (13.2.2 array<T>)
      REQUIRE(f.item != nullptr);
      CHECK(item_column(*f.item).kind == f.item->kind);
    }
  }
  CHECK(per_widget.size() >= 10);  // the table rows this schema uses

  // Each field a scenario file may hold is on the screen that edits it, once (class and plug-in class keys once per
  // class), or, for element fields, in the form of some target or group kind.
  std::vector<std::string> all_alg;
  for (const ed::SlotItem& it : e.policy().items(ed::Slot::L1)) all_alg.push_back(it.alg_id);
  for (const ed::SlotItem& it : e.policy().items(ed::Slot::L2)) all_alg.push_back(it.alg_id);
  for (const ed::SlotItem& it : e.policy().items(ed::Slot::L3)) all_alg.push_back(it.alg_id);
  all_alg.push_back("ALG-QRAM-v1");
  EditorView all = v;   // SETTINGS with Show all reveals every element (13.2.2)
  all.show_all = true;
  Count shown;
  count(settings_groups(all), shown);
  count(policy_groups(v, all_alg), shown);
  count(scenario_groups(v), shown);
  std::set<const ed::FieldSpec*> element_fields;
  for (const ed::Section s : {ed::Section::TARGET, ed::Section::GROUP}) {
    for (const std::string& kind : element_kinds(form, s)) {
      for (const ed::FieldSpec* f : form.kind_fields(s, kind)) element_fields.insert(f);
    }
  }
  std::set<std::string> offered;  // configuration prefixes of the plug-ins the slots offer
  for (const std::string& id : all_alg) offered.insert(sim::core::registry::config_prefix(id));
  int scenario_fields = 0;
  int not_offered = 0;
  for (const ed::FieldSpec& f : form.fields()) {
    if (f.screen == ed::Screen::NONE || f.hidden) continue;
    ++scenario_fields;
    INFO(f.path << " on " << ed::to_token(f.screen));
    if (starts_with(f.path, "target.") || starts_with(f.path, "target_group.")) {
      CHECK(element_fields.contains(&f));
      continue;
    }
    if (starts_with(f.path, "alg.")) {
      const std::string s = f.path.substr(4, f.path.find('.', 4) - 4);
      if (!offered.contains(s)) {  // a plug-in the build does not register: its form appears only when the file sets it
        ++not_offered;
        CHECK(shown[&f] == 0);
        continue;
      }
    }
    CHECK(shown[&f] == 1);
  }
  CHECK(scenario_fields > 292);
  CHECK(not_offered > 0);
}

TEST_CASE("REQ-GUI-029 default view: EXPERIMENT-layer keys, file keys and message keys; Show all unlocks REFERENCE",
          "[gui_editor_panels][widgets][REQ-GUI-029]") {
  // TV-SCN-012 #8 on SCN-ARC-SINGLE: radar_control.pfa_lin = 1 is set by the file and named by its CFG_RANGE message.
  std::int64_t w = 0;
  const fs::path root = own_root("default_view");
  std::string text = read_text(scenario_file("scn_arc_single"));
  text += "\n[radar_control]\npfa_lin = 1\n";
  const fs::path file = root / "scenarios" / "default_view.toml";
  write_text(file, text);
  ed::EditorService ed_e(config_at(root));
  open_settled(ed_e, file, w);
  const EditorView v = make_view(ed_e, GuiState::EDIT);
  REQUIRE(v.result != nullptr);
  // The expected set, from the schema layer, the document and the message paths (independent of the row builder).
  std::set<std::string> want;
  for (const ed::FieldSpec& f : ed_e.form().fields()) {
    if (f.screen != ed::Screen::SETTINGS || f.hidden) continue;
    const bool cls_key = f.path.rfind("track_class.*.", 0) == 0;
    for (const std::string& c : cls_key ? track_classes(v) : std::vector<std::string>{std::string()}) {
      const std::string path =
          cls_key ? "track_class." + c + f.path.substr(std::string("track_class.*").size()) : f.path;
      bool named = false;
      for (const cfg::Message& m : v.result->messages) named = named || m.path == path;
      const auto page = ed::field_owner(f.path).page;
      const bool summary = page == ed::SetupPage::Run || page == ed::SetupPage::Recording || page == ed::SetupPage::Search ||
          f.path.starts_with("site.") || f.path.starts_with("models.") || f.path.starts_with("radar.dwell_") ||
          f.path == "track_class.*.dwells" || f.path.ends_with(".weight") || f.path == "evaluation.survival.report_times_s" ||
          f.path == "oracle.enabled";
      if (summary || f.element->layer == sim::core::registry::Layer::kExperiment || ed_e.doc()->find(path) != nullptr || named) {
        want.insert(path);
      }
    }
  }
  std::set<std::string> got;
  std::size_t locked = 0;
  for (const RowGroup& g : settings_groups(v)) {
    for (const KeyRow& r : build_rows(v, g)) {
      got.insert(r.path);
      CHECK(r.locked == (r.field->element->layer == sim::core::registry::Layer::kReference));
      locked += r.locked ? 1 : 0;
      CHECK(r.revertable() == (r.doc_value != nullptr && !r.locked));
    }
  }
  CHECK(got == want);
  CHECK(got.contains("radar_control.pfa_lin"));        // file key and message key
  CHECK_FALSE(got.contains("radar.pt_w"));             // REFERENCE, not in the file, named by no message
  CHECK(locked > 0);                                    // radar_control.pfa_lin is a REFERENCE key
  // Show all: every SETTINGS element, none locked.
  EditorView all = v;
  all.show_all = true;
  bool pt_w = false;
  for (const RowGroup& g : settings_groups(all)) {
    for (const KeyRow& r : build_rows(all, g)) {
      CHECK_FALSE(r.locked);
      pt_w = pt_w || r.path == "radar.pt_w";
    }
  }
  CHECK(pt_w);
}

TEST_CASE("cells of the structured editors read by the rule of their kind (13.2.2)", "[gui_editor_panels][widgets]") {
  ed::Column us{"t_on_us", ed::FieldKind::INT, {}, true};
  CellInput c = parse_cell(us, "40 s");
  REQUIRE(c.ok);
  CHECK(c.value.as_int() == 40'000'000);
  CHECK_FALSE(parse_cell(us, "40.5x").ok);
  ed::Column plain_int{"count", ed::FieldKind::INT, {}, false};
  CHECK(parse_cell(plain_int, "7").value.as_int() == 7);
  CHECK_FALSE(parse_cell(plain_int, " 7").ok);  // 13.2.2: no leading space
  ed::Column real{"n_g", ed::FieldKind::FLOAT, {}, false};
  CHECK(parse_cell(real, "3").value.as_float() == 3.0);
  CHECK_FALSE(parse_cell(real, "inf").ok);
  ed::Column side{"side", ed::FieldKind::ENUM, {"TOWARD", "AWAY"}, false};
  CHECK(parse_cell(side, "AWAY").ok);
  CHECK(parse_cell(side, "LEFT").error_key == "editor.input.enum");
  ed::Column any{"value", ed::FieldKind::ANY, {}, false};
  CHECK(parse_cell(any, "[1, 2]").value.is_array());
  CHECK(parse_cell(any, "[1, ").error_key == "editor.input.toml");
  CHECK(cell_text(real, TomlValue::real(0.1)) == "0.1");
  CHECK(cell_text(us, TomlValue::integer(5)) == "5");
  CHECK(cell_text(any, TomlValue::array({TomlValue::integer(1)})) == "[1]");

  CHECK(new_element(us, nullptr).as_int() == 0);
  CHECK(new_element(side, nullptr).as_string() == "TOWARD");
  const TomlValue last = TomlValue::array({TomlValue::integer(3), TomlValue::real(0.5)});
  const TomlValue bp = new_breakpoint(&last);
  CHECK(sim::core::config::value_text(bp) == "[1000003, 0.5]");
  CHECK(sim::core::config::value_text(new_breakpoint(nullptr)) == "[0, 0.0]");

  const TomlValue a = TomlValue::array({TomlValue::integer(1), TomlValue::integer(2), TomlValue::integer(3)});
  CHECK(sim::core::config::value_text(swapped(a, 0, 2)) == "[3, 2, 1]");
  CHECK(sim::core::config::value_text(without_element(a, 1)) == "[1, 3]");
  CHECK(sim::core::config::value_text(with_element(a, 2, TomlValue::integer(9))) == "[1, 2, 9]");
  CHECK(sim::core::config::value_text(appended(a, TomlValue::integer(4))) == "[1, 2, 3, 4]");
  CHECK(sim::core::config::value_text(without_element(a, 7)) == "[1, 2, 3]");
}

TEST_CASE("Typed values survive a disappearing editor and invalid text keeps the original value",
          "[gui_editor_panels][widgets]") {
  using namespace sim::gui;
  ed::EditorService editor(editor_config());
  std::int64_t wall = 0;
  open_settled(editor, scenario_file("scn_arc_single"), wall);
  LinkedActions actions(&editor);
  Strings str;
  HeadlessUi ui;
  FieldState state;
  WidgetEnv env;
  env.editor = &editor;
  env.actions = &actions;
  env.str = &str;
  bool visible = true;
  auto draw = [&] {
    env.navigation = actions.navigation ? &*actions.navigation : nullptr;
    if (visible) {
      const auto row = key_row(make_view(editor, GuiState::READY), *editor.form().find("run.end_us"));
      draw_value(row, state, env);
    }
    ImGui::Button("Elsewhere");
    finish_typed_frame(actions);
  };
  ui.frame(draw);
  ui.frame(draw);
  ui.click(45, 16, draw);
  REQUIRE(state.active);
  ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
  ImGui::GetIO().AddKeyEvent(ImGuiKey_A, true);
  ui.frame(draw);
  ImGui::GetIO().AddKeyEvent(ImGuiKey_A, false);
  ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
  ui.frame(draw);
  ui.frame(draw);
  const auto revision = editor.doc()->revision();
  SECTION("click away") {
    ui.type("42 s");
    ui.frame(draw);
    ui.frame(draw);
    INFO(state.text << " active=" << state.active);
    REQUIRE(actions.typed_edit);
    CHECK(editor.doc()->revision() == revision);
    ui.click(25, 110, draw);
    CHECK(editor.doc()->find("run.end_us")->as_int() == 42'000'000);
    CHECK(editor.doc()->revision() == revision + 1);
  }
  SECTION("switch tab before the field is submitted again") {
    ui.type("17 ms");
    ui.frame(draw);
    ui.frame(draw);
    REQUIRE(actions.typed_edit);
    visible = false;
    ui.frame(draw);
    CHECK(editor.doc()->find("run.end_us")->as_int() == 17'000);
  }
  SECTION("invalid value") {
    ui.type("invalid");
    ui.frame(draw);
    ui.frame(draw);
    REQUIRE_FALSE(actions.commit_typed());
    REQUIRE(actions.navigation);
    CHECK(actions.navigation->to.path == "run.end_us");
    CHECK(state.text == "invalid");
    ui.click(25, 110, draw);
    for (int i = 0; i < 8 && !state.active; ++i) ui.frame(draw);
    REQUIRE(state.active);
    CHECK(ImGui::GetActiveID() == actions.typed_edit->owner.widget);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
    ui.frame(draw);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
    ui.frame(draw);
    CHECK_FALSE(actions.typed_edit);
    CHECK(editor.doc()->revision() == revision);
  }
}

TEST_CASE("REQ-GUI-006: screen edits are queued only in EDIT and READY", "[gui_editor_panels][widgets]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  LinkedActions act(&e);
  const sim::gui::Strings str;
  const KeyRow end = key_row(make_view(e, GuiState::EDIT), *e.form().find("run.end_us"));
  for (const GuiState s : {GuiState::STARTING, GuiState::RUNNING, GuiState::PAUSED, GuiState::STEPPING,
                           GuiState::FINALIZING, GuiState::FINISHED, GuiState::ABORTED, GuiState::REPLAY,
                           GuiState::COMPARE}) {
    sim::gui::ViewModel vm;
    vm.state = s;
    sim::gui::PanelContext ctx{vm, str, act, sim::gui::ScreenId::SCENARIO, 1.0f, false};
    CHECK_FALSE(submit(ctx, e, edit_of(end, FieldEdit::set(TomlValue::integer(1)))));
    CHECK_FALSE(make_view(e, s).editable);
  }
  CHECK(act.events.empty());
  CHECK(e.doc()->find("run.end_us")->as_int() == 180'000'000);
  for (const GuiState s : {GuiState::EDIT, GuiState::READY}) {
    sim::gui::ViewModel vm;
    vm.state = s;
    sim::gui::PanelContext ctx{vm, str, act, sim::gui::ScreenId::SCENARIO, 1.0f, false};
    CHECK(make_view(e, s).editable);
    CHECK(submit(ctx, e, edit_of(end, FieldEdit::set(TomlValue::integer(120'000'000)))));
  }
  CHECK(act.events == std::vector<GuiEvent>{GuiEvent::EDIT_VALUE, GuiEvent::EDIT_VALUE});
  CHECK(act.args.front().key.empty());  // the queued edits, not one path (gui_editor_core)
  CHECK(e.doc()->find("run.end_us")->as_int() == 120'000'000);
}

TEST_CASE("The information about the dwell length rule uses the words of the page", "[gui_editor_panels][widgets]") {
  const auto* model = test_registry().find("MDL-RAD-DWELL-v1");
  REQUIRE(model);
  HeadlessUi ui;
  std::string text;
  ui.frame([&] {
    ImGui::LogToBuffer(0);
    draw_registry_info(*model, sim::gui::Strings{});
    text = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
  });
  INFO(text);
  CHECK(text.find("By range, a job takes its dwell length from the range predicted") != text.npos);
  for (const char* code : {"BY-RANGE", "BLAIR", "CH06", "MDL-"}) {
    INFO(code);
    CHECK(text.find(code) == text.npos);
  }
}

TEST_CASE("Band changes commit all three policy arrays together", "[gui_editor_panels][widgets]") {
  ed::ScenarioDoc doc(TomlValue::table(), {}, false);
  const std::array<std::string,3> paths{"alg.edf.aircraft.band_edges_m","alg.edf.aircraft.k","alg.edf.aircraft.period_us"};
  const std::array<TomlValue,3> initial{TomlValue::array({TomlValue::real(0.)}),
      TomlValue::array({TomlValue::integer(2)}), TomlValue::array({TomlValue::integer(1000000)})};
  ed::Column period;
  period.kind = ed::FieldKind::INT;
  REQUIRE(parse_band_number(period,"1,234,567").ok);
  CHECK_FALSE(parse_band_number(period,"1,23,456").ok);
  CHECK_FALSE(parse_band_number(period,"1,234,56").ok);
  REQUIRE(band_edit(paths,initial)(doc).changed);
  const auto revision = doc.revision();
  auto broken = paths;
  broken[2] = "target[missing].range";
  auto changed = initial;
  changed[1].as_array().push_back(TomlValue::integer(3));
  CHECK_FALSE(band_edit(broken,changed)(doc).ok());
  CHECK(doc.revision() == revision);
  REQUIRE(doc.find(paths[1]));
  CHECK(doc.find(paths[1])->as_array().size() == 1);
}
