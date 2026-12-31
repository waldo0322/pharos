// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/test_key_rows.cpp: the key rows of CH13 13.2.1 and 13.2.2 on the real editor model:
// path, scenario-layer value, resolved value with the layer that set it (registry, preset:<name>, scenario), the
// "inherited" mark of class keys, revert through the screen edits, the text of the 13.2.2 marks, and the row groups of
// the three screens.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <regex>
#include <set>
#include "gui/editor/doc_writer.hpp"
#include "gui/panels/editor/scenario_model.hpp"
#include <string>
#include <string_view>
#include <vector>

#include "core/config/values.hpp"
#include "core/registry/ids.hpp"
#include "gui/panels/editor/field_input.hpp"
#include "gui/panels/editor/key_rows.hpp"
#include "gui/panels/editor/screen_rows.hpp"
#include "unit/gui_editor_panels/panels_fixture.hpp"
#if defined(PHAROS_TEST_SETUP_RENDERERS)
#include "gui/panels/editor/policy_panel.hpp"
#include "gui/panels/editor/scenario_panel.hpp"
#include "gui/panels/editor/settings_panel.hpp"
#include "gui/panels/editor/setup_inspector.hpp"
#endif

using namespace eptest;
using namespace sim::gui::editor_panels;
using sim::gui::GuiState;
using sim::gui::Strings;

namespace {

const ed::FieldSpec& field(const ed::EditorService& e, std::string_view path) {
  const ed::FieldSpec* f = e.form().find(path);
  INFO(path);
  REQUIRE(f != nullptr);
  return *f;
}

std::string resolved_text(const KeyRow& r) { return r.resolved != nullptr ? sim::core::config::value_text(*r.resolved) : "-"; }

}  // namespace

TEST_CASE("key rows of SCN-ARC-SINGLE: value, resolved value and its layer (13.2.1)", "[gui_editor_panels][rows]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  const EditorView v = make_view(e, GuiState::READY);
  REQUIRE(v.result != nullptr);
  REQUIRE(v.result->valid);
  const Strings en{};

  const KeyRow end = key_row(v, field(e, "run.end_us"));
  CHECK(end.path == "run.end_us");
  REQUIRE(end.doc_value != nullptr);
  CHECK(end.doc_value->as_int() == 180'000'000);
  CHECK(resolved_text(end) == "180000000");
  CHECK(layer_text(end, {}, en) == "scenario");
  CHECK(end.revertable());
  CHECK_FALSE(end.highlighted());

  const KeyRow pfa = key_row(v, field(e, "radar_control.pfa_lin"));
  CHECK(pfa.doc_value == nullptr);
  CHECK_FALSE(pfa.revertable());
  CHECK(layer_text(pfa, {}, en) == "registry");  // SCN-ARC-SINGLE has no presets (CH10 10.7.6)
  CHECK(resolved_text(pfa) == "1e-06");  // the canonical real text (CH10 10.1.8 rule 4, CH12 12.2.4)
  const KeyRow permissions = key_row(v, field(e, "radar_control.policy_may_change"));
  CHECK(permissions.doc_value == nullptr);
  CHECK(layer_text(permissions, {}, en) == "registry");
  REQUIRE(effective_value(permissions));
  CHECK(cfg::value_text(*effective_value(permissions)) == "[\"K\", \"SHED\", \"REJECT\"]");
  const KeyRow lat = key_row(v, field(e, "site.lat_deg"));
  CHECK(layer_text(lat, {}, en) == "registry");
  const KeyRow face = key_row(v, field(e, "site.face_azimuth_deg"));
  CHECK(layer_text(face, {}, en) == "registry");
  REQUIRE(effective_value(face) != nullptr);  // the input shows the resolved value as its hint

  // A class key: the scenario value replaces the value of preset std_control (13.2.1 "the scenario value wins").
  const KeyRow dwells = key_row(v, field(e, "track_class.*.dwells"), "aircraft");
  CHECK(dwells.path == "track_class.aircraft.dwells");
  CHECK(dwells.cls == "aircraft");
  CHECK(resolved_text(dwells) == "2");
  CHECK(layer_text(dwells, {}, en) == "scenario");
  std::vector<ed::PresetLayer> presets(1);
  presets[0].name = "std_control";
  presets[0].tree.set("track_class", sim::serial::TomlValue()).set("aircraft", sim::serial::TomlValue())
      .set("dwells", sim::serial::TomlValue::integer(1));
  const std::vector<std::string> shadow = shadowed_presets(dwells, presets);
  CHECK(shadow == std::vector<std::string>{"std_control"});
  CHECK(layer_text(dwells, shadow, en) == "scenario replaces preset:std_control");
  CHECK(shadowed_presets(pfa, presets).empty());  // the file does not set it

  const KeyRow k = key_row(v, field(e, "alg.edf.*.k"), "aircraft");
  CHECK(k.path == "alg.edf.aircraft.k");
  CHECK(resolved_text(k) == "[2]");

  // An element field by selector, with the TargetId order of C behind it.
  const ed::FieldSpec& alt = field(e, "target.arc.alt_m");
  const KeyRow t1 = element_row(v, ed::Section::TARGET, 0, alt);
  CHECK(t1.path == "target[t1].arc.alt_m");
  CHECK(t1.rel == "arc.alt_m");
  CHECK(resolved_text(t1) == "5000.0");
  CHECK(layer_text(t1, {}, en) == "scenario");

  // A key of a preset: SCN-BLAIR-T1 reads blair96_geometry, which sets the site (CH10 10.7.1).
  ed::EditorService b(editor_config());
  open_settled(b, scenario_file("scn_blair_t1"), w);
  const EditorView vb = make_view(b, GuiState::READY);
  REQUIRE(vb.result != nullptr);
  const KeyRow blat = key_row(vb, field(b, "site.lat_deg"));
  CHECK(blat.doc_value == nullptr);
  CHECK(layer_text(blat, {}, en) == "preset:blair96_geometry");
}

TEST_CASE("the inherited mark of a class key that takes its parent's value (13.2.2)", "[gui_editor_panels][rows]") {
  const fs::path root = own_root("inherit");
  std::string text = read_text(scenario_file("scn_arc_single"));
  // t1 flies in class fighter, which inherits from aircraft (CH10 10.2.5) and has its own EDF band.
  replace(text, "kind = \"AIRCRAFT-ARC\"", "kind = \"AIRCRAFT-ARC\"\ntrack_class = \"fighter\"");
  replace(text, "[[target]]",
          "[track_class.fighter]\ninherit = \"aircraft\"\n\n[alg.edf.fighter]\nband_edges_m = [0.0]\n"
          "period_us = [1_000_000]\nk = [2]\n\n[[target]]");
  const fs::path file = root / "scenarios" / "inherit.toml";
  write_text(file, text);
  ed::EditorService e(config_at(root));
  std::int64_t w = 0;
  open_settled(e, file, w);
  INFO(lines(e.last_validation()->messages));
  REQUIRE(e.last_validation()->valid);
  const EditorView v = make_view(e, GuiState::EDIT);
  const std::vector<std::string> classes = track_classes(v);
  CHECK(classes == std::vector<std::string>{"aircraft", "fighter"});
  CHECK(declared_classes(*v.doc) == std::vector<std::string>{"aircraft", "fighter"});
  const KeyRow r = key_row(v, field(e, "track_class.*.dwells"), "fighter");
  INFO(lines(v.result->messages));
  REQUIRE(r.origin != nullptr);
  CHECK(r.origin->inherited);
  CHECK(resolved_text(r) == "2");  // the parent's value
  const Strings en{};
  CHECK(layer_text(r, {}, en) == "scenario (inherited)");
  const std::string marks = field_marks(*r.field, "fighter", en);
  CHECK(marks.find("track_class.*.dwells") == 0);
  CHECK(marks.find("unit ") != std::string::npos);
}

TEST_CASE("revert through the screen edit removes the key from the scenario layer (13.2.1)", "[gui_editor_panels][rows]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  EditorView v = make_view(e, GuiState::EDIT);
  const KeyRow search = key_row(v, field(e, "models.MDL-RRM-SEARCH-v1"));
  REQUIRE(search.doc_value != nullptr);
  CHECK(models_item(search) == "MDL-RRM-SEARCH-v1");
  CHECK(widget_of(search) == Widget::VARIANT_LIST);

  // Set a key, then revert it: the inherited value comes back with its layer (SCN-ARC-SINGLE has no presets).
  const KeyRow pfa = key_row(v, field(e, "radar_control.pfa_lin"));
  e.queue_edit(edit_of(pfa, FieldEdit::set(sim::serial::TomlValue::real(2e-6))));
  apply_settled(e, w);
  v = make_view(e, GuiState::EDIT);
  KeyRow now = key_row(v, field(e, "radar_control.pfa_lin"));
  REQUIRE(now.doc_value != nullptr);
  REQUIRE(now.origin != nullptr);
  CHECK(now.origin->tag() == "scenario");
  CHECK(resolved_text(now) == "2e-06");
  CHECK(e.has_unsaved_edits());
  e.queue_edit(edit_of(now, FieldEdit::revert()));
  apply_settled(e, w);
  CHECK(e.doc()->find("radar_control.pfa_lin") == nullptr);
  v = make_view(e, GuiState::EDIT);
  const KeyRow again = key_row(v, field(e, "radar_control.pfa_lin"));
  CHECK(again.doc_value == nullptr);
  REQUIRE(again.origin != nullptr);
  CHECK(again.origin->tag() == "registry");
  CHECK(resolved_text(again) == "1e-06");

  // A set through the same path, then an element field.
  e.queue_edit(edit_of(key_row(v, field(e, "run.end_us")), FieldEdit::set(sim::serial::TomlValue::integer(60'000'000))));
  const KeyRow alt = element_row(v, ed::Section::TARGET, 0, field(e, "target.arc.alt_m"));
  e.queue_edit(edit_of(alt, FieldEdit::set(sim::serial::TomlValue::real(6000.0))));
  apply_settled(e, w);
  CHECK(e.doc()->find("run.end_us")->as_int() == 60'000'000);
  CHECK(e.doc()->element(ed::Section::TARGET, 0)->find_path("arc.alt_m")->as_float() == 6000.0);
  INFO(lines(e.last_validation()->messages));
  CHECK(e.last_validation()->valid);
}

TEST_CASE("row groups: SETTINGS sections in CH10 10.2.1 order, POLICY plug-in forms, SCENARIO tree",
          "[gui_editor_panels][rows]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  const EditorView v = make_view(e, GuiState::READY);

  const std::vector<RowGroup> settings = settings_groups(v);
  REQUIRE_FALSE(settings.empty());
  for (const auto& g : settings) for (const auto& r : g.specs)
    CHECK(ed::field_owner(r.field->path).page == g.page);
  const auto classes = std::count_if(settings.begin(), settings.end(), [](const RowGroup& g) { return g.kind == GroupKind::CLASS; });
  CHECK(classes == 1);  // aircraft

  const std::vector<std::string> chosen{"ALG-EDF-v1"};
  const std::vector<RowGroup> policy = policy_groups(v, chosen);
  const auto has = [&](std::string_view title) {
    return std::any_of(policy.begin(), policy.end(), [&](const RowGroup& g) { return g.title == title; });
  };
  CHECK(has("Components and policy name"));
  CHECK(has("Scheduling options"));
  CHECK(has("Policy permissions"));
  CHECK(has("Policy parameters · edf / aircraft"));
  CHECK_FALSE(has("Policy parameters · qram"));
  const auto scenario = scenario_groups(v);
  for (const auto& g : scenario) CHECK((g.page == ed::SetupPage::Flights || g.page == ed::SetupPage::Presets));
  const auto t1 = std::find_if(scenario.begin(), scenario.end(), [](const RowGroup& g) { return g.kind == GroupKind::ELEMENT; });
  REQUIRE(t1 != scenario.end());
  CHECK(t1->title == "t1");
  CHECK(t1->kind_value == "AIRCRAFT-ARC");
  for (const KeyRow& r : build_rows(v, *t1)) CHECK(r.path.rfind("target[t1].", 0) == 0);
}

TEST_CASE("Radar settings identify the echo choices and the validation variant", "[gui_editor_panels][rows][echo]") {
  ed::EditorService e(editor_config());
  std::int64_t wall = 0;
  open_settled(e, scenario_file("scn_arc_single"), wall);
  const auto view = make_view(e, GuiState::EDIT);
  const auto row = key_row(view, field(e, "models.MDL-RAD-MULTITGT-v1"));
  CHECK(field_label(row, Strings{}) == "Target echoes");
  REQUIRE(effective_value(row) != nullptr);
  CHECK(display_field_value(row, *effective_value(row)) == "Combine all returns");
  CHECK(display_field_value(row, sim::serial::TomlValue::string("OWN-ECHO")) == "Own echo only");
  const auto* entry = test_registry().find(models_item(row));
  REQUIRE(entry != nullptr);
  const auto model = ed::model_field(*entry);
  REQUIRE(model.choices.size() == 2);
  CHECK(model.choices[0].is_default);
  CHECK(model.choices[1].selectable);
  CHECK(model.choices[1].cls == sim::core::registry::VariantClass::kValidation);
}

TEST_CASE("The dwell length rule stands before the four values it uses", "[gui_editor_panels][rows]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  const EditorView v = make_view(e, GuiState::EDIT);
  REQUIRE_FALSE(v.show_all);  // the page as it opens
  const auto groups = settings_groups(v);
  const auto timing = std::find_if(groups.begin(), groups.end(),
                                   [](const RowGroup& g) { return g.title == "Beam timing and pointing"; });
  REQUIRE(timing != groups.end());
  CHECK(timing->page == ed::SetupPage::Radar);
  const auto rows = build_rows(v, *timing);
  struct Expected { const char *path, *label, *unit, *value; };
  const Expected want[]{{"models.MDL-RAD-DWELL-v1", "Dwell length rule", "", "Dwell length by range"},
                        {"radar.dwell_time_us", "Shortest dwell", "µs", "0.001 s"},
                        {"radar.dwell_step_us", "Dwell length step", "µs", "0.0005 s"},
                        {"radar.dwell_max_us", "Longest dwell", "µs", "0.002 s"},
                        {"radar.dwell_margin_m", "Range margin of a dwell", "m", "5000 m"}};
  REQUIRE(rows.size() > std::size(want));
  for (std::size_t i = 0; i < std::size(want); ++i) {
    CAPTURE(want[i].path);
    CHECK(rows[i].path == want[i].path);
    CHECK(field_label(rows[i], Strings{}) == want[i].label);
    CHECK(unit_label(*rows[i].field) == want[i].unit);
    REQUIRE(effective_value(rows[i]) != nullptr);
    CHECK(display_field_value(rows[i], *effective_value(rows[i])) == want[i].value);
  }
  CHECK(display_field_value(rows[0], sim::serial::TomlValue::string("BLAIR")) == "One length for all dwells");
}

TEST_CASE("Recording shows the unavailable performance probe only when the file sets it", "[gui_editor_panels][rows]") {
  const fs::path root = own_root("perf_probe");
  ed::EditorService e(config_at(root));
  UserEventArgs args;
  args.path = utf8(scenario_file("scn_arc_single"));
  e.create(args);
  REQUIRE(e.doc() != nullptr);
  const auto probe_rows = [](const EditorView& view) {
    std::vector<KeyRow> rows;
    for (const auto& group : settings_groups(view)) {
      if (group.page != ed::SetupPage::Recording) continue;
      for (const auto& row : build_rows(view, group))
        if (row.path == "logging.perf_probe") rows.push_back(row);
    }
    return rows;
  };
  auto fresh = make_view(e, GuiState::EDIT);
  CHECK(probe_rows(fresh).empty());
  fresh.show_all = true;
  CHECK(probe_rows(fresh).empty());

  const auto file = root / "scenarios" / "probe.toml";
  write_text(file, read_text(scenario_file("scn_arc_single")) + "\n[logging]\nperf_probe = \"FULL\"\n");
  std::int64_t wall = 0;
  open_settled(e, file, wall);
  const auto view = make_view(e, GuiState::EDIT);
  const auto rows = probe_rows(view);
  REQUIRE(rows.size() == 1);
  const auto& probe = rows.front();
  REQUIRE(probe.doc_value != nullptr);
  constexpr std::string_view help = "Not available in this version. The setting has no effect.";
  CHECK(field_tip(probe, Strings{}, &test_registry()) == help);
  CHECK(display_field_value(probe, *probe.doc_value) == "Full");
  CHECK(models_item(probe).empty());
  for (const auto* code : {"LOOK", "FULL"}) {
    const auto option = sim::gui::variant_text(code, variant_owner(probe));
    CHECK(std::string_view(option.tooltip) == help);
  }
  const auto resolution = key_row(view, field(e, "meta.resolution"));
  CHECK(display_field_value(resolution, *probe.doc_value) == "Fully resolved scenario");
}

TEST_CASE("Setup displays symbols for the units of all schema fields", "[gui_editor_panels][rows]") {
  ed::EditorService e(editor_config());
  const std::set<std::string> symbols{"m", "s", "deg", "rad"};
  for (const auto& f : e.form().fields()) {
    CAPTURE(f.path, f.unit);
    if (!symbols.contains(f.unit)) CHECK(unit_label(f) != f.unit);
  }
  ed::FieldSpec rate;
  rate.unit = "per_s";
  CHECK(unit_label(rate) == "s⁻¹");
  CHECK(unit_label(field(e, "track_mgmt.exist.lambda_per_s")).empty());
  CHECK(unit_label(field(e, "geo.los.dndh_perm")) == "m⁻¹");
  CHECK(unit_label(field(e, "radar.monopulse.km0_prad")) == "rad⁻¹");
  CHECK(unit_label(field(e, "tracker.imm.zero_fill_var_acc_m2ps4")) == "m²/s⁴");
  CHECK(unit_label(field(e, "tracker.imm.zero_fill_var_omega_rad2ps2")) == "rad²/s²");
  CHECK(unit_label(field(e, "target.segments.a_h")) == "µs, m/s²");
  CHECK(unit_label(field(e, "target.segments.a_t")) == "µs, m/s²");
  CHECK(unit_label(field(e, "target.segments.q")) == "µs, rad/s");
}

TEST_CASE("Every scenario pattern and concrete input has exactly one Setup owner", "[gui_editor_panels][ownership]") {
  using P = ed::SetupPage;
  ed::EditorService e(editor_config());
  std::int64_t wall = 0;
  open_settled(e, scenario_file("scn_arc_single"), wall);
  ed::ScenarioDoc doc = *e.doc();
  for (const auto section : {ed::Section::GROUP, ed::Section::TARGET}) {
    for (const auto& kind : element_kinds(e.form(), section)) doc.add_element(section,kind);
  }
  for (const auto& f : e.form().fields()) if (f.hidden) doc.set(f.path, sim::serial::TomlValue::string("recorded"));
  doc.set_value("track_class.extra.inherit", "\"aircraft\"");
  doc.set_value("alg.edf.extra.k","[2]");
  // Include a declaration for each parameter family, including builds that do not register that plug-in.
  for (const auto& f : e.form().fields()) if (f.path.starts_with("alg.")) {
    doc.set_value(concrete_path(f.path,"aircraft"),"1");
  }
  doc.set_value("target[t1].unrecognized","1");
  const auto unknown = ed::unknown_keys(doc.tree(),schema());
  auto view = make_view(&doc,e.form(),nullptr,GuiState::EDIT,unknown);
  view.show_all = true;
  std::vector<std::string> plugins;
  for (auto slot : {ed::Slot::L1,ed::Slot::L2,ed::Slot::L3})
    for (const auto& item : e.policy().items(slot)) plugins.push_back(item.alg_id);
  CHECK(unit_label(field(e,"target.cue_pd")).empty());
  CHECK(unit_label(field(e,"target_group.rcs_set_m2")) == "m²");
  const std::map<P,int> counts{{P::Details,16},{P::Presets,1},{P::Flights,58},{P::Search,9},
      {P::Site,10},{P::AircraftModels,10},{P::Radar,45},{P::Tracking,43},{P::Classes,11},
      {P::Policy,68},{P::Evaluation,33},{P::Run,3},{P::Recording,2},{P::Audit,1}};
  std::map<P,int> actual;
  std::map<std::string,std::set<P>> owners;
  std::set<std::string> concrete, pass_through;
  std::map<std::string,P> destinations;
  const std::regex reference(R"(\b(CH[0-9]+|EQ-[0-9]+-[0-9]+)\b)");
  for (const auto& groups : {settings_groups(view),scenario_groups(view),policy_groups(view,plugins)}) {
    for (const auto& g : groups) for (const auto& r : build_rows(view,g)) {
      CAPTURE(r.path,g.title);
      REQUIRE(concrete.insert(r.path).second);
      destinations.emplace(r.path,g.page);
      if (!r.field) { CHECK(g.page == P::Repair); continue; }
      // The string table has no names for the settings of an added policy. They show their key.
      const auto& item = r.field->element->item;
      const bool added = !item.empty() && reg::is_extension_id(item.front());
      CHECK((field_label(r,Strings{}) == r.path) == added);
      const auto tip = field_tip(r, Strings{}, &test_registry());
      CAPTURE(tip);
      CHECK_FALSE(std::regex_search(tip, reference));
      owners[r.field->path].insert(g.page);
      if (r.section == ed::Section::GROUP && r.field->path.starts_with("target.")) pass_through.insert(r.rel);
    }
  }
  int outside = 0, conditional = 0;
  std::size_t extension_fields = 0;
  for (const auto& f : e.form().fields()) {
    CAPTURE(f.path);
    const auto& item = f.element->item;
    const bool builtin = item.empty() || !reg::is_extension_id(item.front());
    if (!f.element->allows(cfg::kFileScenario)) {
      if (builtin) ++outside;
      CHECK_FALSE(owners.contains(f.path));
      continue;
    }
    REQUIRE(owners[f.path].size() == 1);
    CHECK(*owners[f.path].begin() == ed::field_owner(f.path).page);
    if (!builtin) { ++extension_fields; continue; }
    ++actual[*owners[f.path].begin()];
    conditional += f.hidden;
  }
  CHECK(actual == counts);
  CHECK(owners.size() == 310 + extension_fields);
  CHECK(outside == 21);
  CHECK(conditional == 7);
  CHECK(pass_through.size() == 16);
  CHECK(concrete.contains("alg.edf.extra.k"));
  CHECK(concrete.contains("alg.wb.lambda"));
  CHECK(concrete.contains("target[0].unrecognized"));

#if defined(PHAROS_TEST_SETUP_RENDERERS)
  using namespace sim::gui;
  e.queue_edit([&](ed::ScenarioDoc& current) {
    current = doc;
    return ed::EditResult{ed::EditError::NONE,true};
  });
  apply_settled(e,wall);
  LinkedActions actions(&e);
  Strings strings;
  ViewModel vm;
  vm.state = GuiState::EDIT;
  HeadlessUi ui(1800,20000);
  auto scenario = panels::make_scenario_panel();
  auto settings = panels::make_settings_panel();
  auto policy = panels::make_policy_panel();
  auto launch_options = make_launch_options();
  for (const auto& [path,page] : destinations) {
    CAPTURE(path,ed::destination(page).name);
    const auto screen = ed::destination(page).screen;
    actions.reveal({screen,DestinationKind::FIELD,path});
    REQUIRE(e.page_for(screen,actions.navigation) == page);
    auto& panel = screen == ScreenId::SCENARIO ? scenario : screen == ScreenId::POLICY ? policy : settings;
    for (int frame = 0; frame < 5 && actions.navigation->pending; ++frame) {
      ui.frame([&] {
        PanelContext ctx{vm,strings,actions,screen,1.0f};
        ctx.portion = PanelContext::Portion::ScenarioEditor;
        panel->draw(ctx);
        if (page == P::Run && e.random_run_only) {
          PanelContext options{vm,strings,actions,ScreenId::RUN_CONTROL,1.f};
          launch_options->draw(options);
        }
      });
    }
    CHECK_FALSE(actions.navigation->pending);
  }
#endif
}
