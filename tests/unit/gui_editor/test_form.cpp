// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/test_form.cpp: the settings form model of CH13 13.2.2 (REQ-GUI-029, TST-GUI-023 first part):
// one field per embedded schema element with the widget of the type table, the input rules, the marks, the [models]
// variant lists, the per-kind target forms and the message-to-field mapping of REQ-GUI-037.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "gui/editor/doc_writer.hpp"
#include "gui/editor/form_model.hpp"
#include "unit/gui_editor/editor_test_util.hpp"

using namespace edtest;
using ed::FieldKind;
using ed::FormModel;
using sim::serial::TomlValue;

namespace {

// The 13.2.2 table row of a schema type text (the type column of the table, read independently of the model).
FieldKind expected_kind(std::string_view type) {
  if (type == "int64") return FieldKind::INT;
  if (type == "float64") return FieldKind::FLOAT;
  if (type == "bool") return FieldKind::BOOL;
  if (type == "string") return FieldKind::STRING;
  if (type.substr(0, 5) == "enum{") return FieldKind::ENUM;
  if (type.substr(0, 6) == "array<") return FieldKind::ARRAY;
  if (type == "table") return FieldKind::TABLE;
  if (type == "breakpoints") return FieldKind::BREAKPOINTS;
  if (type == "macro-list") return FieldKind::MACRO_LIST;
  if (type == "turn-list") return FieldKind::TURN_LIST;
  if (type == "set-list") return FieldKind::SET_LIST;
  return FieldKind::ANY;
}

ed::ScenarioDoc arc_single() {
  const fs::path p = scenario_file("scn_arc_single");
  ed::OpenResult r = ed::open_scenario(read_text(p), p, "scenarios/scn_arc_single.toml");
  REQUIRE(r.doc.has_value());
  return std::move(*r.doc);
}

}  // namespace

TEST_CASE("TST-GUI-023: one field per embedded schema element, its kind from the 13.2.2 type table",
          "[gui_editor][form][TST-GUI-023][REQ-GUI-029]") {
  const FormModel form(schema());
  REQUIRE(form.fields().size() == schema().elements().size());
  std::map<FieldKind, int> kinds;
  for (std::size_t i = 0; i < form.fields().size(); ++i) {
    const ed::FieldSpec& f = form.fields()[i];
    const cfg::Element& e = schema().elements()[i];
    INFO(e.path << " : " << e.type.text);
    CHECK(f.element == &e);
    CHECK(f.path == e.path);
    CHECK(f.kind == expected_kind(e.type.text));
    ++kinds[f.kind];
    if (f.kind == FieldKind::ARRAY) {  // the element field is the row of T (array<enum{...}> is a list per element)
      REQUIRE(f.item != nullptr);
      CHECK(f.item->kind == expected_kind(e.type.element->text));
    }
    if (f.kind == FieldKind::ENUM) {
      CHECK(f.options == e.type.values);
      if (e.default_value && e.default_value->is_string()) {
        REQUIRE(f.default_option.has_value());
        CHECK(f.options[*f.default_option] == e.default_value->as_string());
      }
    }
    if (f.kind == FieldKind::INT) CHECK(f.unit_input == (e.path.size() > 3 && e.path.ends_with("_us")));
    CHECK(f.declaration_required == e.required());
    CHECK(f.unit == e.unit);
    CHECK(f.range == e.range.text());
    CHECK_FALSE(f.doc.empty());  // the defining chapter (doc) of the embedded schema file
    if (e.default_value) CHECK_FALSE(f.default_text.empty());
    CHECK(form.find(e.path) == &f);
  }
  CHECK(kinds[FieldKind::INT] > 0);
  CHECK(kinds[FieldKind::FLOAT] > 0);
  CHECK(kinds[FieldKind::BREAKPOINTS] == 3);
  CHECK(kinds[FieldKind::TURN_LIST] == 1);
  CHECK(kinds[FieldKind::MACRO_LIST] == 1);
  CHECK(kinds[FieldKind::SET_LIST] == 3);
  // The 13.2.1 split: every scenario-file key is on exactly one screen; campaign keys on none.
  for (const ed::FieldSpec& f : form.fields()) {
    INFO(f.path);
    CHECK((f.screen == ed::Screen::NONE) == !f.element->allows(cfg::kFileScenario));
  }
  CHECK(form.find("meta.id")->screen == ed::Screen::SETTINGS);
  CHECK(form.find("policy.plugins")->screen == ed::Screen::POLICY);
  CHECK(form.find("alg.edf.*.k")->screen == ed::Screen::POLICY);
  CHECK(form.find("models.MDL-RRM-DECOVH-v1")->screen == ed::Screen::POLICY);
  CHECK(form.find("models.MDL-RAD-LOOKCOMB-v1")->screen == ed::Screen::SETTINGS);
  CHECK(form.find("track_class.*.dwells")->screen == ed::Screen::SETTINGS);
  CHECK(form.find("meta.resolution")->hidden);
  const auto shown = form.screen_fields(ed::Screen::SCENARIO);
  CHECK(std::is_sorted(shown.begin(), shown.end(),
                       [](const ed::FieldSpec* a, const ed::FieldSpec* b) { return a->section_order < b->section_order; }));
}

TEST_CASE("TST-GUI-023: every GLOBAL default entered through its field keeps SCN-ARC-SINGLE valid",
          "[gui_editor][form][TST-GUI-023][REQ-GUI-029]") {
  // REQ-GUI-029: fill the defaults where present and the SCN-ARC-SINGLE values for required declarations; the saved
  // scenario passes validation. Every GLOBAL scenario-file key with an unconditional default gets its default typed
  // into its field (display text -> input rule -> value); the declaration-required keys keep the SCN-ARC-SINGLE
  // values. Keys with conditional defaults (default_if) are left out: their default depends on the configuration, so
  // typing the fallback would change C.
  const FormModel form(schema());
  ed::ScenarioDoc doc = arc_single();
  // The eligible paths, read from the text of schemas/config.schema.toml alone: scope GLOBAL, files with SCENARIO,
  // an unconditional default and no default_if, not a writer-only key of 13.2.1, not set by SCN-ARC-SINGLE.
  std::vector<std::string> eligible;
  {
    const sim::serial::TomlParseResult parsed =
        sim::serial::parse_toml(read_text(repo_root() / "schemas" / "config.schema.toml"));
    REQUIRE(parsed.ok());
    const TomlValue* elements = parsed.root.find("element");
    REQUIRE(elements != nullptr);
    for (const TomlValue& el : elements->as_array()) {
      const std::string path = el.find("path")->as_string();
      const bool writer_only = path == "meta.resolution" || path == "meta.resolved_from" || path == "meta.generator" ||
                               path.rfind("meta.campaign.", 0) == 0;
      bool scenario_file = false;
      for (const TomlValue& f : el.find("files")->as_array()) {
        scenario_file = scenario_file || f.as_string() == "SCENARIO";
      }
      if (el.find("scope")->as_string() != "GLOBAL" || !scenario_file || el.find("default") == nullptr ||
          el.find("default_if") != nullptr || writer_only || doc.find(path) != nullptr) {
        continue;
      }
      eligible.push_back(path);
    }
  }
  REQUIRE_FALSE(eligible.empty());
  std::vector<std::string> typed;
  for (const ed::FieldSpec& f : form.fields()) {
    const cfg::Element& e = *f.element;
    if (e.scope != cfg::Scope::kGlobal || !e.allows(cfg::kFileScenario) || !e.default_value || !e.default_if.empty() ||
        f.hidden || f.screen == ed::Screen::NONE || doc.find(e.path) != nullptr) {
      continue;
    }
    INFO(e.path << " default " << f.default_text);
    const std::string shown = ed::display_text(f, *e.default_value);
    const ed::FieldInput in = ed::parse_field_text(f, shown);
    INFO("shown as " << shown);
    REQUIRE(in.ok);
    CHECK_FALSE(ed::range_mark(f, in.value, {}).out_of_range);
    REQUIRE(doc.set(e.path, in.value).ok());
    typed.push_back(e.path);
  }
  std::sort(eligible.begin(), eligible.end());
  std::sort(typed.begin(), typed.end());
  CHECK(typed == eligible);   // every eligible path is typed and nothing else
  const fs::path dir = scratch("tst_gui_023_defaults");
  const fs::path out = dir / "all_defaults.toml";
  write_text(out, ed::save_text(doc.tree(), schema(), kVersion));
  std::int64_t w = 0;
  ed::EditorService e(editor_config());
  REQUIRE(e.open(utf8(out)));
  const auto ev = settle(e, w);
  REQUIRE(e.last_validation() != nullptr);
  std::vector<cfg::Message> errors;
  for (const cfg::Message& m : e.last_validation()->messages) {
    if (m.error()) errors.push_back(m);
  }
  INFO(lines(errors));
  CHECK(errors.empty());
  CHECK(validation_done(ev).attrs.valid);
}

TEST_CASE("13.2.2 input rules: int64, unit input of _us keys, float64 from_chars, enum, bool, TOML values",
          "[gui_editor][form]") {
  const FormModel form(schema());
  const ed::FieldSpec& end = *form.find("run.end_us");
  CHECK(end.unit_input);
  CHECK(ed::parse_field_text(end, "180 s").value.as_int() == 180000000);
  CHECK(ed::parse_field_text(end, "0.0001245 s").value.as_int() == 125);  // TV-GUI-011 half-way case
  CHECK_FALSE(ed::parse_field_text(end, " 1").ok);
  CHECK_FALSE(ed::parse_field_text(end, "+1").ok);
  const ed::FieldSpec& seed = *form.find("run.master_seed");
  CHECK(ed::parse_field_text(seed, "9223372036854775807").ok);
  CHECK_FALSE(ed::parse_field_text(seed, "9223372036854775808").ok);
  const ed::FieldSpec& pfa = *form.find("radar_control.pfa_lin");
  CHECK(pfa.kind == FieldKind::FLOAT);
  CHECK(ed::parse_field_text(pfa, "4e-324").ok);   // a nonzero subnormal
  CHECK_FALSE(ed::parse_field_text(pfa, "1e400").ok);
  CHECK_FALSE(ed::parse_field_text(pfa, "1e-400").ok);
  CHECK_FALSE(ed::parse_field_text(pfa, "inf").ok);
  CHECK(ed::parse_field_text(pfa, "1e-4").error_key.empty());
  CHECK(ed::display_text(pfa, TomlValue::real(1e-4)) == "1e-04");
  CHECK(ed::display_text(pfa, TomlValue::real(100.0)) == "100.0");
  // Out-of-range values can be typed; the field shows CFG_RANGE at once (the verdict comes from the validation).
  const ed::FieldInput big = ed::parse_field_text(pfa, "0.5");
  REQUIRE(big.ok);
  CHECK(ed::range_mark(pfa, big.value, {}).out_of_range);
  CHECK(ed::range_mark(pfa, big.value, {}).rule == "CFG_RANGE");
  const ed::FieldSpec& mode = *form.find("scenario.minsep.mode");
  CHECK(mode.options == std::vector<std::string>{"REDRAW", "WARN", "OFF"});
  CHECK(mode.default_option == 0u);
  CHECK(ed::parse_field_text(mode, "WARN").ok);
  CHECK_FALSE(ed::parse_field_text(mode, "warn").ok);
  const ed::FieldSpec& oracle = *form.find("oracle.enabled");
  CHECK(ed::parse_field_text(oracle, "true").value.as_bool());
  CHECK_FALSE(ed::parse_field_text(oracle, "1").ok);
  const ed::FieldSpec& plugins = *form.find("policy.plugins");
  const ed::FieldInput list = ed::parse_field_text(plugins, "[\"ALG-EDF-v1\", \"ALG-DM-v1\"]");
  REQUIRE(list.ok);
  CHECK(ed::display_text(plugins, list.value) == "[\"ALG-EDF-v1\", \"ALG-DM-v1\"]");
  CHECK_FALSE(ed::parse_field_text(plugins, "[1, 2]").ok);  // array<string>
  // Class keys: the class range (6 is outside [1, 5] of dwells).
  const ed::FieldMatch dw = form.match("track_class.aircraft.dwells");
  REQUIRE(dw.field != nullptr);
  CHECK(dw.cls == "aircraft");
  CHECK(ed::range_mark(*dw.field, TomlValue::integer(6), "aircraft").out_of_range);
  // Strings: the schema pattern is a range mark.
  const ed::FieldSpec& name = *form.find("target.name");
  CHECK(ed::range_mark(name, TomlValue::string("9bad"), {}).out_of_range);
  CHECK_FALSE(ed::range_mark(name, TomlValue::string("t1"), {}).out_of_range);
  // Table fields: bare-key names, one inline table.
  const std::vector<std::pair<std::string, std::string>> rows = {{"a", "1"}, {"b-c", "\"x\""}};
  const ed::FieldInput t = ed::build_table(rows);
  REQUIRE(t.ok);
  CHECK(t.value.find("b-c")->as_string() == "x");
  const std::vector<std::pair<std::string, std::string>> bad = {{"a b", "1"}};
  CHECK_FALSE(ed::build_table(bad).ok);
  // Structured columns.
  CHECK(form.find("target.arc.turns")->columns.size() == 5);
  CHECK(form.find("target.segments.a_h")->columns[0].unit_input);
}

TEST_CASE("13.2.1 kind forms follow the CH10 10.3.1 kind matrix", "[gui_editor][form]") {
  const FormModel form(schema());
  const auto names = [&](ed::Section s, std::string_view kind) {
    std::vector<std::string> out;
    for (const ed::FieldSpec* f : form.kind_fields(s, kind)) out.push_back(f->path);
    return out;
  };
  const auto has = [](const std::vector<std::string>& v, std::string_view p) {
    return std::find(v.begin(), v.end(), p) != v.end();
  };
  const auto arc = names(ed::Section::TARGET, "AIRCRAFT-ARC");
  CHECK(has(arc, "target.arc.slant_range_m"));
  CHECK(has(arc, "target.cue_range_m"));
  CHECK_FALSE(has(arc, "target.segments.x0_m"));
  CHECK_FALSE(has(arc, "target.preset"));
  const auto blair = names(ed::Section::TARGET, "BLAIR-PRESET");
  CHECK(has(blair, "target.preset"));
  CHECK_FALSE(has(blair, "target.segments.alt_m"));
  const auto seg = names(ed::Section::TARGET, "AIRCRAFT-SEGMENTS");
  CHECK(has(seg, "target.segments.macros"));
  const auto rnd = names(ed::Section::TARGET, "AIRCRAFT-RANDOM");
  CHECK(has(rnd, "target.segments.alt_m"));
  CHECK_FALSE(has(rnd, "target.segments.macros"));
  CHECK(has(rnd, "target.aircraft.markov.turn_min_s"));
  const auto gac = names(ed::Section::GROUP, "AIRCRAFT");
  CHECK(has(gac, "target_group.slant_range_m"));
  CHECK(has(gac, "target.aircraft.markov.turn_min_s"));  // passed to the members (10.3.7)
}

TEST_CASE("[models] variant lists: default first, only ACTIVE implemented variants selectable (13.2.2)",
          "[gui_editor][form]") {
  const auto items = ed::model_items(registry());
  REQUIRE_FALSE(items.empty());
  for (const reg::Entry* e : items) {
    INFO(e->id);
    const ed::ModelField m = ed::model_field(*e);
    CHECK(m.declaration_required == e->default_variant.empty());
    REQUIRE(m.choices.size() == e->variants.size());
    if (!e->default_variant.empty()) CHECK(m.choices.front().is_default);
    for (const ed::VariantChoice& c : m.choices) {
      const reg::Variant* v = e->find_variant(c.name);
      REQUIRE(v != nullptr);
      const bool want = e->status == reg::Status::kActive && v->implemented;
      CHECK(c.selectable == want);
      CHECK(c.reason_key.empty() == want);
      CHECK(c.cls == v->cls);   // 13.2.2: the registry class goes with the choice
    }
  }
  // 13.2.2 / 13.2.3 labels of the common policy variants (registry/rrm.toml classes): OVERLOAD SKIP and CATCHUP
  // experimental, RELOOK FAST validation, the defaults standard.
  const auto class_of = [](std::string_view id, std::string_view variant) {
    const reg::Entry* e = registry().find(id);
    REQUIRE(e != nullptr);
    for (const ed::VariantChoice& c : ed::model_field(*e).choices) {
      if (c.name == variant) return c.cls;
    }
    FAIL("no variant " << variant);
    return reg::VariantClass::kStandard;
  };
  CHECK(class_of("MDL-RRM-OVERLOAD-v1", "SKIP") == reg::VariantClass::kExperimental);
  CHECK(class_of("MDL-RRM-OVERLOAD-v1", "CATCHUP") == reg::VariantClass::kExperimental);
  CHECK(class_of("MDL-RRM-OVERLOAD-v1", "DEFER-MINREV") == reg::VariantClass::kStandard);
  CHECK(class_of("MDL-RRM-RELOOK-v1", "FAST") == reg::VariantClass::kValidation);
  CHECK(class_of("MDL-RRM-DECOVH-v1", "HOLD-DECLARED") == reg::VariantClass::kExperimental);
  CHECK(ed::class_label_key(reg::VariantClass::kExperimental) == "editor.models.experimental");
  CHECK(ed::class_label_key(reg::VariantClass::kValidation) == "editor.models.validation");
  CHECK(ed::class_label_key(reg::VariantClass::kStandard).empty());
  // The test registry implements MARKOV-CT; the embedded one may not: the reason names the missing code.
  const reg::Entry* air = test_registry().find("MDL-TGT-AIRRAND-v1");
  REQUIRE(air != nullptr);
  const ed::ModelField m = ed::model_field(*air);
  const auto it = std::find_if(m.choices.begin(), m.choices.end(), [](const auto& c) { return c.name == "MARKOV-CT"; });
  REQUIRE(it != m.choices.end());
  CHECK(it->selectable);
  CHECK(ed::to_token(air->role) == "WORLD");
}

TEST_CASE("REQ-GUI-037: a message path points at one input field", "[gui_editor][form][REQ-GUI-037]") {
  const FormModel form(schema());
  const ed::ScenarioDoc doc = arc_single();
  const auto at = [&](std::string_view p) { return form.locate(p, doc); };
  CHECK_FALSE(at("-").has_value());
  REQUIRE(at("radar_control.pfa_lin"));
  CHECK(at("radar_control.pfa_lin")->field->path == "radar_control.pfa_lin");
  REQUIRE(at("track_class.aircraft.dwells"));
  CHECK(at("track_class.aircraft.dwells")->field->path == "track_class.*.dwells");
  CHECK(at("track_class.aircraft.dwells")->cls == "aircraft");
  REQUIRE(at("alg.edf.aircraft.period_us"));
  CHECK(at("alg.edf.aircraft.period_us")->field->path == "alg.edf.*.period_us");
  REQUIRE(at("alg.edf.fighter"));  // a whole class table (W-CFGINACTIVE): its first field
  CHECK(at("alg.edf.fighter")->cls == "fighter");
  const auto t = at("target[t1].arc.alt_m");
  REQUIRE(t);
  CHECK(t->field->path == "target.arc.alt_m");
  CHECK(t->section == ed::Section::TARGET);
  CHECK(t->element == 0u);
  CHECK(t->field_path == "arc.alt_m");
  const auto by_index = at("target[0].arc.turns");
  REQUIRE(by_index);
  CHECK(by_index->element == 0u);
  REQUIRE(at("models.MDL-RAD-LOOKCOMB-v1"));
  CHECK(at("models.MDL-RAD-LOOKCOMB-v1")->field->path == "models.MDL-RAD-LOOKCOMB-v1");
  CHECK_FALSE(at("radar.no_such_key_at_all").has_value());
}

TEST_CASE("class tables: add with or without a parent, delete (13.2.2)", "[gui_editor][form]") {
  ed::ScenarioDoc doc = arc_single();
  CHECK(ed::add_class(doc, "fast", "aircraft").ok());
  CHECK(doc.find("track_class.fast.inherit")->as_string() == "aircraft");
  CHECK(ed::add_class(doc, "other", "").ok());
  CHECK(doc.find("track_class.other.dwells")->as_int() == 1);
  CHECK(ed::add_class(doc, "Bad", "").error == ed::EditError::PATH);
  CHECK(ed::delete_class(doc, "fast").changed);
  CHECK(doc.find("track_class.fast") == nullptr);
}
