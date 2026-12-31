// SPDX-License-Identifier: MIT
#include "gui/panels/editor/key_rows.hpp"
#include "gui/panels/editor/recording_files.hpp"
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <cctype>
#include <utility>

#include "core/config/schema.hpp"
#include "core/config/values.hpp"

namespace sim::gui::editor_panels {
namespace {

bool starts_with(std::string_view s, std::string_view p) noexcept { return s.substr(0, p.size()) == p; }

const TomlValue* elements_of(const TomlValue* tree, ed::Section s) {
  const TomlValue* a = tree != nullptr ? tree->find(ed::section_key(s)) : nullptr;
  return a != nullptr && a->is_array() ? a : nullptr;
}

void add_marks(const EditorView& v, KeyRow& r) {
  for (const MessageMark& m : v.marks) {
    const ed::FieldLocation& l = m.loc;
    bool hit = false;
    if (r.field == nullptr) {
      hit = l.unknown_key && l.section == r.section && (!r.section || l.element == r.element) &&
            l.field_path == r.rel;
    } else {
      hit = !l.unknown_key && l.field == r.field && l.cls == r.cls && l.section == r.section &&
            (!r.section || l.element == r.element);
    }
    if (!hit) continue;
    r.rules.push_back(m.message->rule);
    r.error = r.error || m.message->error();
  }
}

}  // namespace

const TomlValue* EditorView::resolved_tree() const noexcept {
  return result != nullptr && result->config ? &result->config->tree : nullptr;
}

EditorView make_view(const ed::ScenarioDoc* doc, const ed::FormModel& form, const ed::ValidationResult* result,
                     GuiState state, std::vector<std::string> unknown_keys) {
  EditorView v;
  v.doc = doc;
  v.form = &form;
  v.result = result;
  v.unknown_keys = std::move(unknown_keys);
  v.editable = doc != nullptr && can_edit_scenario(state);
  if (doc != nullptr) {
    if (result != nullptr) {
      for (const cfg::Message& m : result->messages) {
        if (std::optional<ed::FieldLocation> loc = form.locate(m.path, *doc)) v.marks.push_back({std::move(*loc), &m});
      }
    }
  }
  return v;
}

EditorView make_view(const ed::EditorService& e, GuiState state) {
  return make_view(e.doc(), e.form(), e.last_validation(), state, e.unknown_keys());
}

std::string concrete_path(std::string_view schema_path, std::string_view cls) {
  std::string out(schema_path);
  const auto star = out.find('*');
  if (star != std::string::npos) out.replace(star, 1, cls);
  return out;
}

std::string_view element_relative(std::string_view schema_path) noexcept {
  for (std::string_view head : {std::string_view("target_group."), std::string_view("target.")}) {
    if (starts_with(schema_path, head)) return schema_path.substr(head.size());
  }
  return schema_path;
}

KeyRow key_row(const EditorView& v, const ed::FieldSpec& f, std::string_view cls) {
  KeyRow r;
  r.field = &f;
  r.cls = std::string(cls);
  r.path = concrete_path(f.path, cls);
  r.rel = r.path;
  if (v.doc != nullptr) r.doc_value = v.doc->find(r.path);
  if (const TomlValue* c = v.resolved_tree()) r.resolved = c->find_path(r.path);
  else if (v.result) {
    for (const auto& preset : v.result->presets)
      if (const auto* value = preset.tree.find_path(r.path)) r.resolved = value;
  }
  if (v.result != nullptr && v.result->provenance) r.origin = v.result->provenance->of(r.path);
  if (v.doc && v.doc->revision()) {
    if (const auto* saved = v.doc->saved_document()) {
      r.file_value = saved->find(r.path);
      if (r.doc_value && !r.file_value && !r.cls.empty() && r.path.starts_with("track_class."))
        r.new_entry = !saved->find("track_class." + r.cls);
    }
    r.edited = r.file_value && r.doc_value ? !cfg::same_value(*r.file_value,*r.doc_value) : r.file_value != r.doc_value;
  }
  r.from_template = v.doc && v.doc->file().empty() && r.doc_value && !r.edited;
  add_marks(v, r);
  return r;
}

KeyRow element_row(const EditorView& v, ed::Section s, std::size_t index, const ed::FieldSpec& f) {
  KeyRow r;
  r.field = &f;
  r.section = s;
  r.element = index;
  r.rel = std::string(element_relative(f.path));
  if (v.doc != nullptr) {
    r.path = v.doc->element_path(s, index, r.rel);
    if (r.path.empty()) r.path = std::string(ed::section_key(s)) + "[" + std::to_string(index) + "]." + r.rel;
    if (const TomlValue* el = v.doc->element(s, index); el != nullptr && el->is_table()) r.doc_value = el->find_path(r.rel);
  }
  if (v.result != nullptr && v.result->provenance) {
    r.origin = v.result->provenance->of_element(s, index, r.rel);
    const std::optional<std::size_t> ci = v.result->provenance->resolved_index(s, index);
    const TomlValue* list = elements_of(v.resolved_tree(), s);
    if (ci && list != nullptr && *ci < list->as_array().size() && list->as_array()[*ci].is_table()) {
      r.resolved = list->as_array()[*ci].find_path(r.rel);
    }
  }
  if (v.doc && v.doc->revision()) {
    if (const auto* saved = v.doc->saved_document()) {
      r.file_value = saved->find(r.path);
      if (r.doc_value && !r.file_value) r.new_entry = !saved->find(v.doc->element_path(s, index, {}));
    }
    r.edited = r.file_value && r.doc_value ? !cfg::same_value(*r.file_value,*r.doc_value) : r.file_value != r.doc_value;
  }
  r.from_template = v.doc && v.doc->file().empty() && r.doc_value && !r.edited;
  add_marks(v, r);
  return r;
}

KeyRow unknown_row(const EditorView& v, std::string path) {
  KeyRow r;
  r.path = std::move(path);
  r.rel = r.path;
  for (const ed::Section s : {ed::Section::TARGET, ed::Section::GROUP}) {  // "target[2].x" (leaf_paths form)
    const std::string head = std::string(ed::section_key(s)) + "[";
    if (!starts_with(r.path, head)) continue;
    const auto close = r.path.find(']', head.size());
    if (close == std::string::npos || close + 1 >= r.path.size()) break;
    const std::string index = r.path.substr(head.size(), close - head.size());
    if (index.empty() || !std::all_of(index.begin(), index.end(), [](char c) { return c >= '0' && c <= '9'; })) break;
    r.section = s;
    r.element = static_cast<std::size_t>(std::stoull(index));
    r.rel = r.path.substr(close + 2);
  }
  if (v.doc != nullptr) {
    if (r.section) {
      const TomlValue* el = v.doc->element(*r.section, r.element);
      r.doc_value = el != nullptr && el->is_table() ? el->find_path(r.rel) : nullptr;
    } else {
      r.doc_value = v.doc->find(r.path);
    }
  }
  if (v.doc && v.doc->revision()) {
    if (const auto* saved = v.doc->saved_document()) r.file_value = saved->find(r.path);
    r.edited = r.file_value && r.doc_value ? !cfg::same_value(*r.file_value,*r.doc_value) : r.file_value != r.doc_value;
  }
  r.from_template = v.doc && v.doc->file().empty() && r.doc_value && !r.edited;
  add_marks(v, r);
  return r;
}

bool row_passes(const KeyRow& r, std::string_view filter) noexcept {
  return filter.empty() || r.path.find(filter) != std::string::npos;
}

const TomlValue* effective_value(const KeyRow& r) noexcept {
  if (r.doc_value != nullptr) return r.doc_value;
  if (r.resolved != nullptr) return r.resolved;
  if (r.field == nullptr || r.field->element == nullptr) return nullptr;
  const cfg::Element& e = *r.field->element;
  if (e.scope == cfg::Scope::kClass && !r.cls.empty()) {
    const std::optional<TomlValue>& d = e.class_default(r.cls);
    return d ? &*d : nullptr;
  }
  return e.default_value ? &*e.default_value : nullptr;
}

std::string_view models_item(const KeyRow& r) noexcept {
  constexpr std::string_view kHead = "models.";
  return r.field != nullptr && !r.section && starts_with(r.path, kHead) ? std::string_view(r.path).substr(kHead.size())
                                                                         : std::string_view();
}

std::string_view variant_owner(const KeyRow& r) noexcept {
  const auto model = models_item(r);
  return model.empty() && r.field ? std::string_view(r.field->path) : model;
}

std::vector<std::string> declared_classes(const ed::ScenarioDoc& doc) {
  std::vector<std::string> out;
  const TomlValue* t = doc.tree().find("track_class");
  if (t == nullptr || !t->is_table()) return out;
  for (const serial::TomlMember& m : t->as_table()) {
    if (m.value.is_table()) out.push_back(m.key);
  }
  return out;  // TomlTable keeps key byte order
}

std::vector<std::string> track_classes(const EditorView& v) {
  std::vector<std::string> extra;
  if (v.doc != nullptr) extra = declared_classes(*v.doc);
  if (v.result != nullptr && v.result->config) {
    extra.insert(extra.end(), v.result->config->classes.begin(), v.result->config->classes.end());
  }
  std::sort(extra.begin(), extra.end());
  extra.erase(std::unique(extra.begin(), extra.end()), extra.end());
  std::vector<std::string> out{"aircraft"};
  for (std::string& c : extra) {
    if (!cfg::is_predefined_class(c)) out.push_back(std::move(c));
  }
  return out;
}

std::string value_text(const KeyRow& r, const TomlValue& v) {
  if (v.is_string() && r.field && (r.field->kind == ed::FieldKind::ENUM || !models_item(r).empty())) {
    const auto variant = variant_text(v.as_string(), variant_owner(r));
    if (variant.recognized) return variant.name;
  }
  if (v.is_float()) return plain_number(v.as_float());
  if (v.is_array() && r.field && r.field->kind == ed::FieldKind::ARRAY) {
    if (v.as_array().empty()) return "None";
    std::string entries;
    for (const auto& item : v.as_array()) {
      if (!entries.empty()) entries += ", ";
      if (item.is_int()) entries += grouped_integer(item.as_int());
      else if (item.is_float()) entries += plain_number(item.as_float());
      else if (item.is_string()) {
        const auto choice = variant_text(item.as_string(), variant_owner(r));
        entries += choice.recognized ? choice.name : item.as_string();
      } else return cfg::value_text(v);
    }
    return entries;
  }
  return r.field != nullptr ? ed::display_text(*r.field, v) : cfg::value_text(v);
}

std::string display_field_value(const KeyRow& row, const TomlValue& value) {
  const auto unit = row.field ? unit_label(*row.field) : std::string{};
  if (row.path == "logging.level" && value.is_string()) return recording_description(value.as_string());
  if (value.is_array()) {
    std::vector<double> numbers;
    for (const auto& member : value.as_array()) {
      if (!member.is_int() && !member.is_float()) return value_text(row, value);
      numbers.push_back(member.is_int() ? static_cast<double>(member.as_int()) : member.as_float());
    }
    return numeric_list(row.path, numbers, unit);
  }
  if (value.is_int() && (unit == "µs" || unit == "us")) return plain_number(value.as_int() / 1e6) + " s";
  if (value.is_string() && (row.path.ends_with(".class") || row.path.ends_with(".track_class"))) {
    const auto label = variant_text(value.as_string(), variant_owner(row));
    if (label.recognized) return label.name;
  }
  const bool degrees = unit == "deg" || unit == "°";
  return value_text(row, value) + (unit.empty() ? "" : degrees ? "°" : " " + unit);
}

std::string copy_text(const TomlValue& v) { return cfg::value_text(v); }

std::vector<std::string> shadowed_presets(const KeyRow& r, std::span<const ed::PresetLayer> presets) {
  std::vector<std::string> out;
  if (r.doc_value == nullptr || r.section) return out;  // targets and groups come from the scenario file only
  for (const ed::PresetLayer& p : presets) {
    if (p.tree.find_path(r.path) != nullptr) out.push_back(p.name);
  }
  return out;
}

std::string layer_text(const KeyRow& r, std::span<const std::string> shadowed, const Strings& str) {
  if (r.origin == nullptr) return {};
  std::string s = r.origin->tag();
  if (r.origin->inherited) s += std::string(" (") + str.tr("editor.field.inherited") + ")";
  if (!shadowed.empty()) {
    std::string names;
    for (const std::string& n : shadowed) names += (names.empty() ? "preset:" : ", preset:") + n;
    s += " " + str.fmt("editor_panels.row.replaces", {{"presets", names}});
  }
  return s;
}

static std::string field_string_key(std::string key, std::string_view path) {
  for (char c : path) {
    if (c == '*') key += "class";
    else if (c == '.' || c == '-') key += '_';
    else key += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  return key;
}

std::string field_label(const KeyRow& row, const Strings& str) {
  if (!row.field) return row.path;
  const auto key = field_string_key("editor_fields.",row.field->path);
  const auto* label = str.tr(key);
  return label == key.data() ? row.path : std::string(label);
}

std::optional<TomlValue> run_override_value(const ed::EditorService& editor, std::string_view path) {
  if (path == "run.master_seed" && editor.seed_overridden() && editor.master_seed())
    return TomlValue::integer(*editor.master_seed());
  if (path == "run.index" && editor.index_overridden()) return TomlValue::integer(editor.run_index());
  if (path == "policy.plugins" && editor.policy_override()) {
    TomlValue list = TomlValue::array();
    for (const auto& id : *editor.policy_override()) list.as_array().push_back(TomlValue::string(id));
    return list;
  }
  return std::nullopt;
}

const TomlValue* inherited_value(const KeyRow& row, const ed::ValidationResult* result) {
  if (!row.field || row.section) return nullptr;
  auto cleared = row;
  cleared.doc_value = cleared.resolved = nullptr;
  auto* value = effective_value(cleared);
  if (result) for (const auto& preset : result->presets)
    if (const auto* layer_value = preset.tree.find_path(row.path)) value = layer_value;
  return value;
}

std::string preset_title(const ed::ValidationResult* result, std::string_view name) {
  if (name == "std_edf_cal_ladder") return "Static revisit table · 1 s starting period";
  if (name == "std_edf_cal_ladder_t2") return "Static revisit table · 2 s starting period";
  if (name == "std_edf_cal_ladder_t05") return "Static revisit table · 0.5 s starting period";
  if (result) for (const auto& preset : result->presets) if (preset.name == name) {
    const auto* title = preset.tree.find_path("meta.title");
    if (title && title->is_string()) return title->as_string();
  }
  return std::string(name);
}

std::string source_text(const KeyRow& r, const ed::ValidationResult* result, const Strings&) {
  const auto preset_source = [result](std::string_view id) {
    return "Preset · \"" + preset_title(result, id) + "\"";
  };
  if (r.new_entry) return "New, not saved";
  if (!effective_value(r)) return "Not set";
  if (r.edited) return "Edited, not saved";
  if (r.from_template) return "Template";
  if (r.origin) {
    const auto& origin = *r.origin;
    std::string name = origin.layer == ed::LayerKind::PRESET ? preset_source(origin.preset) :
                       origin.layer == ed::LayerKind::SCENARIO ? "Scenario" : "Default";
    if (origin.inherited) name += " (inherited)";
    return name;
  }
  if (r.doc_value) return "Scenario";
  if (result) {
    for (auto it = result->presets.rbegin(); it != result->presets.rend(); ++it)
      if (it->tree.find_path(r.path)) return preset_source(it->name);
  }
  return "Default";
}

std::string unit_label(const ed::FieldSpec& field) {
  if (field.path.ends_with(".cue_pd")) return {};
  if (field.path == "target_group.turn_g_set") return "g";
  const std::string_view unit = field.unit;
  if (unit == "-" || unit.empty()) return {};
  if (unit == "us") return "µs";
  if (unit == "m2") return "m²";
  if (unit == "mps") return "m/s";
  if (unit == "mps2" || unit == "m/s2") return "m/s²";
  if (unit == "radps") return "rad/s";
  if (unit == "perm") return "m⁻¹";
  if (unit == "prad") return "rad⁻¹";
  if (unit == "per_s") return "s⁻¹";
  if (unit == "m2ps4") return "m²/s⁴";
  if (unit == "rad2ps2") return "rad²/s²";
  if (unit == "us,mps2") return "µs, m/s²";
  if (unit == "us,radps") return "µs, rad/s";
  if (unit == "db") return "dB";
  if (unit == "w") return "W";
  if (unit == "k") return "K";
  return std::string(unit);
}

std::string field_tip(const KeyRow& r, const Strings& str, const core::registry::Registry* registry) {
  if (!r.field) return "PHAROS does not use this input. Remove it to start the run.";
  const auto& p = r.field->path;
  const auto unit = unit_label(*r.field);
  std::string title = field_label(r, str) + (unit.empty() ? "" : " (" + unit + ")");
  if (p == "evaluation.cost.c1_time_weight_w" || p == "evaluation.cost.c2_time_weight_w")
    return title + ". Radar-time weight in watts for the evaluation cost.";
  if (p.starts_with("evaluation.gospa.")) return title + ". Generalized optimal subpattern assignment measures errors in target positions and counts.";
  if (p == "alg.edf.*.k") return "Dwells requested per tracking look in this range band. If the scenario withholds K, use the track class count.";
  if (p == "track_class.*.dwells") return "Dwells per tracking look when the policy requests k = 0 for this class.";
  if (p == "alg.edf.*.period_us")
    return "Revisit period (s): time between tracking looks at a target in this range band.";
  if (p == "tracker.gate.gamma")
    return "Gate threshold (chi-square units). Measurements beyond this distance from the prediction cannot be associated with the track.";
  if (p == "run.master_seed") return "Every random stream in the run is derived from the seed and run number.";
  if (p == "models.MDL-RRM-SEARCH-v1") return "Chooses how search jobs share the antenna with tracking jobs.";
  if (p == "target_group.name") {
    const auto* v = effective_value(r);
    const std::string name = v && v->is_string() && !v->as_string().empty() ? v->as_string() : "ac";
    return "Generated targets take the group name, for example " + name + "-0 and " + name + "-1.";
  }
  if (p == "logging.level") return str.tr("editor_field_tips.logging_level");
  if (p == "logging.perf_probe")
    return "Not available in this version. The setting has no effect.";
  if (p == "logging.detail_runs_per_cell")
    return "Detailed runs per campaign cell. Sets how many runs retain detailed records in each campaign cell. Campaigns run from the command line: pharos --campaign <file>.";
  if (const auto* row = str.find(field_string_key("editor_field_tips.", p)))
    return row->en;
  if (registry) {
    auto key = p;
    if (auto pos = key.find('*'); pos != key.npos) key.replace(pos, 1, "<class>");
    if (const auto* param = registry->find_param(key); param && !param->meaning_en.empty()) {
      auto text = param->meaning_en;
      text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
      if (!text.ends_with('.')) text += '.';
      return text;
    }
    if (const auto* model = registry->find(models_item(r))) return "Selects the implementation of the " + model->title + " model.";
  }
  return title + ". Select this setting to inspect its value and source.";
}

std::string field_marks(const ed::FieldSpec& f, std::string_view cls, const Strings& str) {
  std::string out = f.path;
  const auto line = [&out](std::string s) { out += "\n" + s; };
  const auto unit = unit_label(f);
  line(str.fmt("editor.field.unit", {{"unit", unit.empty() ? std::string_view("-") : std::string_view(unit)}}));
  std::string range = f.range;
  if (f.element != nullptr && f.element->scope == cfg::Scope::kClass && !cls.empty()) {
    range = f.element->class_range(cls).text();
  }
  if (!range.empty()) line(str.fmt("editor.field.range", {{"range", range}}));
  std::string def = f.default_text;
  if (f.element != nullptr && f.element->scope == cfg::Scope::kClass && !cls.empty()) {
    const std::optional<TomlValue>& d = f.element->class_default(cls);
    def = d ? cfg::value_text(*d) : std::string();
  }
  if (!def.empty()) line(str.fmt("editor.field.default", {{"value", def}}));
  else if (f.declaration_required) line(str.tr("editor.field.declaration_required"));
  return out;
}

std::string validation_status(const EditorView& v, bool validating, const Strings& str) {
  if (validating) return str.tr("editor_panels.status.validating");
  if (v.result == nullptr) return str.tr("editor_panels.status.not_validated");
  std::size_t errors = 0;
  std::size_t warnings = 0;
  for (const cfg::Message& m : v.result->messages) (m.error() ? errors : warnings) += 1;
  const auto e = count_text(errors, "error", "errors");
  const auto w = count_text(warnings, "warning", "warnings");
  if (errors > 0) return str.fmt("editor_panels.status.failed", {{"errors", e}, {"warnings", w}});
  if (warnings > 0) return str.fmt("editor_panels.status.passed_warnings", {{"warnings", w}});
  return str.tr("editor_panels.status.passed");
}

}  // namespace sim::gui::editor_panels
