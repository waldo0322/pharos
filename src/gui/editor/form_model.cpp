// SPDX-License-Identifier: MIT
#include "gui/editor/form_model.hpp"
#include "gui/editor/setup_pages.hpp"

#include <algorithm>
#include <charconv>
#include <map>
#include <regex>
#include <utility>

#include "core/config/path.hpp"
#include "core/config/values.hpp"
#include "core/registry/embedded.hpp"
#include "gui/display/input_parse.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::editor {
namespace {

using serial::TomlValue;
using cfg::TypeSpec;

// CH10 10.2.1 section table, in its order.
constexpr std::string_view kSectionRows[] = {
    "meta",   "run",     "site",   "geo",        "models",  "target_model", "radar",  "radar_control", "search",
    "cue",    "tracker", "track_mgmt", "track_class", "scenario", "policy", "plugins", "alg",    "evaluation",
    "oracle", "logging", "test",   "target_group", "target"};

std::string_view first_segment(std::string_view path) { return path.substr(0, path.find('.')); }

std::size_t section_row(std::string_view path) {
  const std::string_view top = first_segment(path);
  for (std::size_t i = 0; i < std::size(kSectionRows); ++i) {
    if (kSectionRows[i] == top) return i;
  }
  return std::size(kSectionRows);
}

bool ends_with(std::string_view s, std::string_view suffix) {
  return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

bool starts_with(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

// CH10 10.3.4 turn and 10.3.3 macro element fields, set-list {key, value} (10.8.1).
// SPEC-GAP: the config unit keeps these tables private (core/config/values.cpp); they are repeated here for the
// column heads of the 13.2.2 table with the element fields as columns.
std::vector<Column> turn_columns() {
  return {{"t_on_us", FieldKind::INT, {}, true},
          {"n_g", FieldKind::FLOAT, {}, false},
          {"a_pl_mps2", FieldKind::FLOAT, {}, false},
          {"angle_deg", FieldKind::FLOAT, {}, false},
          {"side", FieldKind::ENUM, {"TOWARD", "AWAY"}, false}};
}
std::vector<Column> macro_columns() {
  return {{"type", FieldKind::ENUM, {"TURN", "PITCH-TRI", "PITCH-TRAP"}, false},
          {"t_on_us", FieldKind::INT, {}, true},
          {"t_off_us", FieldKind::INT, {}, true},
          {"dir", FieldKind::ENUM, {"RIGHT", "LEFT"}, false},
          {"a_pl_mps2", FieldKind::FLOAT, {}, false},
          {"n_g", FieldKind::FLOAT, {}, false},
          {"a_pk_mps2", FieldKind::FLOAT, {}, false},
          {"t0_us", FieldKind::INT, {}, true},
          {"tp_us", FieldKind::INT, {}, true},
          {"t1_us", FieldKind::INT, {}, true},
          {"t2_us", FieldKind::INT, {}, true},
          {"t3_us", FieldKind::INT, {}, true},
          {"dgamma_deg", FieldKind::FLOAT, {}, false},
          {"level", FieldKind::BOOL, {}, false}};
}

FieldSpec field_of(const TypeSpec& t, std::string_view path) {
  FieldSpec f;
  f.type = &t;
  f.path = std::string(path);
  switch (t.kind) {
    case TypeSpec::Kind::kInt:
      f.kind = FieldKind::INT;
      f.unit_input = ends_with(path, "_us");
      break;
    case TypeSpec::Kind::kFloat: f.kind = FieldKind::FLOAT; break;
    case TypeSpec::Kind::kBool: f.kind = FieldKind::BOOL; break;
    case TypeSpec::Kind::kString: f.kind = FieldKind::STRING; break;
    case TypeSpec::Kind::kEnum:
      f.kind = FieldKind::ENUM;
      f.options = t.values;
      break;
    case TypeSpec::Kind::kArray:
      f.kind = FieldKind::ARRAY;
      if (t.element) f.item = std::make_shared<const FieldSpec>(field_of(*t.element, path));
      break;
    case TypeSpec::Kind::kTable: f.kind = FieldKind::TABLE; break;
    case TypeSpec::Kind::kBreakpoints:
      f.kind = FieldKind::BREAKPOINTS;
      f.columns = {{"t_us", FieldKind::INT, {}, true}, {"value", FieldKind::FLOAT, {}, false}};
      break;
    case TypeSpec::Kind::kMacroList:
      f.kind = FieldKind::MACRO_LIST;
      f.columns = macro_columns();
      break;
    case TypeSpec::Kind::kTurnList:
      f.kind = FieldKind::TURN_LIST;
      f.columns = turn_columns();
      break;
    case TypeSpec::Kind::kSetList:
      f.kind = FieldKind::SET_LIST;
      f.columns = {{"key", FieldKind::STRING, {}, false}, {"value", FieldKind::ANY, {}, false}};
      break;
    case TypeSpec::Kind::kAny: f.kind = FieldKind::ANY; break;
  }
  return f;
}

// Each supported field is edited by its semantic Setup destination.
Screen screen_of(const cfg::Element& e) {
  if (!e.allows(cfg::kFileScenario)) return Screen::NONE;
  const auto page = field_owner(e.path).page;
  if (page == SetupPage::None) return Screen::NONE;
  switch (destination(page).screen) {
    case ScreenId::SCENARIO: return Screen::SCENARIO;
    case ScreenId::POLICY: return Screen::POLICY;
    default: return Screen::SETTINGS;
  }
}

// Keys only the recorder writes (CH13 13.2.1): resolved-file metadata and campaign origin.
bool recorder_key(std::string_view path) {
  return path == "meta.resolution" || path == "meta.resolved_from" || path == "meta.generator" ||
         starts_with(path, "meta.campaign.");
}

// Segment-wise prefix match of a concrete path against a schema path, "*" matching any segment; the segment the
// first "*" matched goes to cls.
bool prefix_match(std::string_view schema_path, std::string_view concrete, std::string* cls) {
  std::size_t a = 0, b = 0;
  std::string star;
  while (b <= concrete.size()) {
    if (a > schema_path.size()) return false;
    const auto ea = schema_path.find('.', a);
    const auto eb = concrete.find('.', b);
    const std::string_view sa = schema_path.substr(a, ea == std::string_view::npos ? std::string_view::npos : ea - a);
    const std::string_view sb = concrete.substr(b, eb == std::string_view::npos ? std::string_view::npos : eb - b);
    if (sa == "*") {
      if (star.empty()) star = std::string(sb);
    } else if (sa != sb) {
      return false;
    }
    if (eb == std::string_view::npos) {
      if (cls != nullptr) *cls = star;
      return ea != std::string_view::npos;  // the schema path goes on: concrete is a table above it
    }
    if (ea == std::string_view::npos) return false;
    a = ea + 1;
    b = eb + 1;
  }
  return false;
}

std::string strip_indices(std::string_view p) {  // "arc.turns[0].n_g" -> "arc.turns.n_g"
  std::string out;
  bool skip = false;
  for (char c : p) {
    if (c == '[') skip = true;
    else if (c == ']') skip = false;
    else if (!skip) out.push_back(c);
  }
  return out;
}

bool target_field_allowed(std::string_view kind, std::string_view rel) {
  const std::string_view top = first_segment(rel);
  const bool aircraft_kind = kind == "AIRCRAFT-SEGMENTS" || kind == "AIRCRAFT-RANDOM";
  if (top == "origin" || top == "derived") return false;  // resolved files only (10.4.4)
  if (top == "preset") return kind == "BLAIR-PRESET";
  if (top == "arc") return kind == "AIRCRAFT-ARC";
  if (top == "aircraft") return kind == "AIRCRAFT-RANDOM";
  if (top == "segments") {
    if (rel == "segments.a_t" || rel == "segments.a_h" || rel == "segments.q" || rel == "segments.macros") {
      return kind == "AIRCRAFT-SEGMENTS";
    }
    return aircraft_kind;
  }
  return true;  // common fields, rcs_mean_m2, rcs.*, cue_range_m
}

bool group_field_allowed(std::string_view kind, std::string_view rel) {
  static constexpr std::string_view kAircraft[] = {"slant_range_m", "bearing_max_deg", "alt_m",      "speed_mps",
                                                   "course_spread_deg", "rcs_set_m2", "turn_g_set", "maneuver"};
  for (std::string_view a : kAircraft) {
    if (rel == a) return kind == "AIRCRAFT";
  }
  return true;
}

// Target fields a group passes to its members (CH10 10.3.7, first bullet after the table).
bool group_pass_through(std::string_view kind, std::string_view rel) {
  if (rel == "cue_range_rule" || rel == "cue_pd" || rel == "cue_range_m" || starts_with(rel, "rcs.")) return true;
  if (starts_with(rel, "aircraft.markov.") || starts_with(rel, "aircraft.singer.") ||
      starts_with(rel, "aircraft.weave.")) {
    return kind == "AIRCRAFT";
  }
  return false;
}

bool pattern_ok(const cfg::Element& e, const TomlValue& v) {
  if (!e.pattern || !v.is_string()) return true;
  return std::regex_match(v.as_string(), *e.pattern);
}

// SPEC-GAP: core::config::Element does not keep the doc field of CH10 10.1.7; the defining chapter is read from the
// embedded schemas/config.schema.toml (the same bytes the schema was parsed from).
std::map<std::string, std::string, std::less<>> embedded_docs() {
  std::map<std::string, std::string, std::less<>> out;
  for (const reg::embedded::EmbeddedFile& f : reg::embedded::schema_files()) {
    if (f.path != "schemas/config.schema.toml") continue;
    const serial::TomlParseResult parsed =
        serial::parse_toml(std::string_view(reinterpret_cast<const char*>(f.bytes.data()), f.bytes.size()));
    const TomlValue* elements = parsed.ok() ? parsed.root.find("element") : nullptr;
    if (elements == nullptr || !elements->is_array()) break;
    for (const TomlValue& el : elements->as_array()) {
      const TomlValue* p = el.is_table() ? el.find("path") : nullptr;
      const TomlValue* d = el.is_table() ? el.find("doc") : nullptr;
      if (p != nullptr && p->is_string() && d != nullptr && d->is_string()) out.emplace(p->as_string(), d->as_string());
    }
  }
  return out;
}

bool numbers_inside(const cfg::RangeSpec& r, const TomlValue& v) {
  if (v.is_array()) {
    for (const TomlValue& x : v.as_array()) {
      if (!numbers_inside(r, x)) return false;
    }
    return true;
  }
  return r.contains(v);
}

}  // namespace

std::span<const std::string_view> section_rows() noexcept { return kSectionRows; }

std::string_view to_token(FieldKind k) noexcept {
  switch (k) {
    case FieldKind::INT: return "int64";
    case FieldKind::FLOAT: return "float64";
    case FieldKind::BOOL: return "bool";
    case FieldKind::ENUM: return "enum";
    case FieldKind::STRING: return "string";
    case FieldKind::ARRAY: return "array";
    case FieldKind::TABLE: return "table";
    case FieldKind::BREAKPOINTS: return "breakpoints";
    case FieldKind::MACRO_LIST: return "macro-list";
    case FieldKind::TURN_LIST: return "turn-list";
    case FieldKind::SET_LIST: return "set-list";
    case FieldKind::ANY: return "any";
  }
  return "any";
}

std::string_view to_token(Screen s) noexcept {
  switch (s) {
    case Screen::SCENARIO: return "SCENARIO";
    case Screen::SETTINGS: return "SETTINGS";
    case Screen::POLICY: return "POLICY";
    case Screen::NONE: return "NONE";
  }
  return "NONE";
}

FormModel::FormModel(const cfg::Schema& schema) : schema_(&schema) {
  const std::map<std::string, std::string, std::less<>> docs = embedded_docs();
  fields_.reserve(schema.elements().size());
  for (const cfg::Element& e : schema.elements()) {
    FieldSpec f = field_of(e.type, e.path);
    f.element = &e;
    f.unit = e.unit;
    f.range = e.range.text();
    if (e.default_value) {
      f.default_text = cfg::value_text(*e.default_value);
      if (f.kind == FieldKind::ENUM && e.default_value->is_string()) {
        const auto it = std::find(f.options.begin(), f.options.end(), e.default_value->as_string());
        if (it != f.options.end()) f.default_option = static_cast<std::size_t>(it - f.options.begin());
      }
    }
    f.declaration_required = e.required();
    if (const auto d = docs.find(e.path); d != docs.end()) f.doc = d->second;
    f.screen = screen_of(e);
    f.hidden = recorder_key(e.path);
    f.section_order = section_row(e.path);
    f.layer = e.layer;
    fields_.push_back(std::move(f));
  }
}

const FieldSpec* FormModel::find(std::string_view schema_path) const {
  for (const FieldSpec& f : fields_) {
    if (f.path == schema_path) return &f;
  }
  return nullptr;
}

FieldMatch FormModel::match(std::string_view concrete_path) const {
  const cfg::SchemaMatch m = schema_->match(concrete_path);
  if (m.element == nullptr) return {};
  const auto i = static_cast<std::size_t>(m.element - schema_->elements().data());
  return {i < fields_.size() ? &fields_[i] : nullptr, m.cls};
}

std::vector<const FieldSpec*> FormModel::screen_fields(Screen s) const {
  std::vector<const FieldSpec*> out;
  for (const FieldSpec& f : fields_) {
    if (f.screen == s && !f.hidden) out.push_back(&f);
  }
  std::stable_sort(out.begin(), out.end(),
                   [](const FieldSpec* a, const FieldSpec* b) { return a->section_order < b->section_order; });
  return out;
}

std::vector<const FieldSpec*> FormModel::kind_fields(Section s, std::string_view kind) const {
  std::vector<const FieldSpec*> out;
  const std::string_view own = s == Section::TARGET ? "target." : "target_group.";
  for (const FieldSpec& f : fields_) {
    if (f.hidden || !starts_with(f.path, own)) continue;
    const std::string_view rel = std::string_view(f.path).substr(own.size());
    if (s == Section::TARGET ? target_field_allowed(kind, rel) : group_field_allowed(kind, rel)) out.push_back(&f);
  }
  if (s == Section::GROUP) {
    for (const FieldSpec& f : fields_) {
      if (f.hidden || !starts_with(f.path, "target.")) continue;
      const std::string_view rel = std::string_view(f.path).substr(7);
      if (group_pass_through(kind, rel)) out.push_back(&f);
    }
  }
  return out;
}

std::optional<FieldLocation> FormModel::locate(std::string_view message_path, const ScenarioDoc& doc) const {
  if (message_path.empty() || message_path == "-") return std::nullopt;
  FieldLocation loc;
  std::string concrete;
  for (const Section s : {Section::TARGET, Section::GROUP}) {
    const std::string head = std::string(section_key(s)) + "[";
    if (!starts_with(message_path, head)) continue;
    const auto close = message_path.find(']', head.size());
    if (close == std::string_view::npos) return std::nullopt;
    const std::string_view sel = message_path.substr(head.size(), close - head.size());
    const bool index = !sel.empty() && std::all_of(sel.begin(), sel.end(), [](char c) { return c >= '0' && c <= '9'; });
    loc.section = s;
    if (index) {
      std::size_t i = 0;
      const auto parsed = std::from_chars(sel.data(), sel.data() + sel.size(), i);
      if (parsed.ec == std::errc{} && i < doc.element_count(s)) loc.element = i;
    } else {
      loc.element = doc.element_by_name(s, sel);
    }
    std::string_view rest = message_path.substr(close + 1);
    if (!rest.empty() && rest.front() == '.') rest.remove_prefix(1);
    loc.field_path = strip_indices(rest.empty() ? std::string_view("name") : rest);
    concrete = std::string(section_key(s)) + "." + loc.field_path;
  }
  if (!loc.section) {
    concrete = strip_indices(message_path);
    loc.field_path = concrete;
  }
  // The field itself, else the closest enclosing field (a value inside a structured field), else the first field
  // of the table the path names (W-CFGINACTIVE of a whole class or plug-in table).
  for (std::string p = concrete; !p.empty();) {
    const FieldMatch m = match(p);
    if (m.field != nullptr) {
      if (m.field->screen == Screen::NONE) {
        if (!doc.find(message_path)) return std::nullopt;
        loc.unknown_key = true;
        return loc;
      }
      loc.field = m.field;
      loc.cls = m.cls;
      return loc;
    }
    const auto dot = p.rfind('.');
    if (dot == std::string::npos) break;
    p.resize(dot);
  }
  for (const FieldSpec& f : fields_) {
    std::string cls;
    if (prefix_match(f.path, concrete, &cls)) {
      loc.field = &f;
      loc.cls = std::move(cls);
      return loc;
    }
  }
  // A key the schema does not know (CFG_UNKNOWN_KEY) that the document holds: its row of the unknown-keys list.
  const bool in_doc = loc.section && loc.element
                          ? (doc.element(*loc.section, *loc.element) != nullptr &&
                             doc.element(*loc.section, *loc.element)->find_path(loc.field_path) != nullptr)
                          : doc.find(message_path) != nullptr;
  if (in_doc) {
    loc.unknown_key = true;
    return loc;
  }
  return std::nullopt;
}

FieldInput parse_field_text(const FieldSpec& f, std::string_view text) {
  FieldInput in;
  switch (f.kind) {
    case FieldKind::INT: {
      const display::IntInput r = f.unit_input ? display::parse_us_input(text) : display::parse_int_field(text);
      if (!r.ok) {
        in.error_key = display::input_error_key(r.error);
        return in;
      }
      in.value = TomlValue::integer(r.value);
      break;
    }
    case FieldKind::FLOAT: {
      const display::FloatInput r = display::parse_float_field(text);
      if (!r.ok) {
        in.error_key = display::input_error_key(r.error);
        return in;
      }
      in.value = TomlValue::real(r.value);
      break;
    }
    case FieldKind::BOOL:
      if (text != "true" && text != "false") {
        in.error_key = K("editor.input.bool");
        return in;
      }
      in.value = TomlValue::boolean(text == "true");
      break;
    case FieldKind::ENUM:
      if (std::find(f.options.begin(), f.options.end(), text) == f.options.end()) {
        in.error_key = K("editor.input.enum");
        return in;
      }
      in.value = TomlValue::string(std::string(text));
      break;
    case FieldKind::STRING:
      in.value = TomlValue::string(std::string(text));  // the pattern is a range mark, not an input rule
      break;
    default: {
      std::string arg = "x=";
      arg.append(text);
      cfg::ParsedSet ps = cfg::parse_set(arg);
      if (!ps.issues.empty() || !ps.has_equals) {
        in.error_key = K("editor.input.toml");
        return in;
      }
      in.value = std::move(ps.assignment.value);
      if (f.type != nullptr && cfg::check_type(*f.type, in.value).issue != cfg::TypeIssue::kNone) {
        in.error_key = K("editor.input.type");
        return in;
      }
      break;
    }
  }
  in.ok = true;
  return in;
}

FieldInput build_table(std::span<const std::pair<std::string, std::string>> rows) {
  FieldInput in;
  TomlValue t;
  for (const auto& [name, text] : rows) {
    const bool bare = !name.empty() && std::all_of(name.begin(), name.end(), [](char c) {
      return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
    if (!bare) {
      in.error_key = K("editor.input.field_name");
      return in;
    }
    cfg::ParsedSet ps = cfg::parse_set("x=" + text);
    if (!ps.issues.empty() || !ps.has_equals) {
      in.error_key = K("editor.input.toml");
      return in;
    }
    if (t.find(name) != nullptr) {
      in.error_key = K("editor.input.field_twice");
      return in;
    }
    t.set(name, std::move(ps.assignment.value));
  }
  in.ok = true;
  in.value = std::move(t);
  return in;
}

std::string display_text(const FieldSpec& f, const TomlValue& v) {
  switch (f.kind) {
    case FieldKind::INT:
      if (v.is_int()) return std::to_string(v.as_int());
      break;
    case FieldKind::FLOAT:
      if (v.is_float()) return display::float_field_text(v.as_float());
      if (v.is_int()) return display::float_field_text(static_cast<double>(v.as_int()));
      break;
    case FieldKind::BOOL:
      if (v.is_bool()) return v.as_bool() ? "true" : "false";
      break;
    case FieldKind::ENUM:
    case FieldKind::STRING:
      if (v.is_string()) return v.as_string();
      break;
    default: break;
  }
  return cfg::value_text(v);
}

RangeMark range_mark(const FieldSpec& f, const TomlValue& v, std::string_view cls) {
  if (f.element == nullptr) return {};
  const cfg::Element& e = *f.element;
  const cfg::RangeSpec& r = (e.scope == cfg::Scope::kClass && !cls.empty()) ? e.class_range(cls) : e.range;
  bool inside = numbers_inside(r, v);
  if (v.is_array()) {
    if (e.len.kind == cfg::LenSpec::Kind::kMinMax) {
      inside = inside && v.as_array().size() >= e.len.min && v.as_array().size() <= e.len.max;
    }
    for (const TomlValue& x : v.as_array()) inside = inside && pattern_ok(e, x);
  } else {
    inside = inside && pattern_ok(e, v);
  }
  if (inside) return {};
  return {true, "CFG_RANGE"};
}

ModelField model_field(const reg::Entry& e) {
  ModelField m;
  m.entry = &e;
  m.declaration_required = e.default_variant.empty();
  const auto choice = [&](const reg::Variant& v) {
    VariantChoice c;
    c.name = v.name;
    c.is_default = !e.default_variant.empty() && v.name == e.default_variant;
    if (e.status != reg::Status::kActive) c.reason_key = K("editor.models.not_active");
    else if (!v.implemented) c.reason_key = K("editor.models.no_code");
    c.selectable = c.reason_key.empty();
    c.cls = v.cls;
    return c;
  };
  if (const reg::Variant* d = e.find_variant(e.default_variant); d != nullptr) m.choices.push_back(choice(*d));
  for (const reg::Variant& v : e.variants) {
    if (v.name != e.default_variant) m.choices.push_back(choice(v));
  }
  return m;
}

std::string_view class_label_key(reg::VariantClass c) noexcept {
  switch (c) {
    case reg::VariantClass::kStandard: return {};
    case reg::VariantClass::kValidation: return K("editor.models.validation");
    case reg::VariantClass::kExperimental: return K("editor.models.experimental");
  }
  return {};
}

std::vector<const reg::Entry*> model_items(const reg::Registry& r) {
  std::vector<const reg::Entry*> out;
  for (const reg::Entry& e : r.entries()) {
    if ((e.is_mdl() || e.is_alg()) && !e.variants.empty()) out.push_back(&e);
  }
  return out;
}

std::string_view to_token(reg::Role r) noexcept {
  switch (r) {
    case reg::Role::kWorld: return "WORLD";
    case reg::Role::kControl: return "CONTROL";
    case reg::Role::kPlan: return "PLAN";
    case reg::Role::kEval: return "EVAL";
    case reg::Role::kInf: return "INF";
  }
  return "INF";
}

std::string_view to_token(reg::ResultImpact r) noexcept {
  switch (r) {
    case reg::ResultImpact::kResult: return "RESULT";
    case reg::ResultImpact::kOracle: return "ORACLE";
    case reg::ResultImpact::kNone: return "NONE";
  }
  return "NONE";
}

std::string_view to_token(reg::Basis b) noexcept {
  switch (b) {
    case reg::Basis::kSource: return "SOURCE";
    case reg::Basis::kCorrected: return "CORRECTED";
    case reg::Basis::kDerived: return "DERIVED";
    case reg::Basis::kDesign: return "DESIGN";
  }
  return "DESIGN";
}

std::string_view to_token(reg::Status s) noexcept {
  switch (s) {
    case reg::Status::kActive: return "ACTIVE";
    case reg::Status::kDeferred: return "DEFERRED";
    case reg::Status::kDeprecated: return "DEPRECATED";
  }
  return "DEPRECATED";
}

EditResult add_class(ScenarioDoc& doc, std::string_view name, std::string_view parent) {
  if (!cfg::is_class_name(name)) return {EditError::PATH, false};
  const std::string base = "track_class." + std::string(name);
  // SPEC-GAP: 13.2.2 "a class table can be added" names no first key; a table without a value is not written
  // (CH10 10.1.8 rule 2), so the new table declares inherit, or dwells = 1 (the "other class" default, CH10 10.2.5).
  if (!parent.empty()) return doc.set(base + ".inherit", TomlValue::string(std::string(parent)));
  return doc.set(base + ".dwells", TomlValue::integer(1));
}

EditResult delete_class(ScenarioDoc& doc, std::string_view name) {
  if (!cfg::is_class_name(name)) return {EditError::PATH, false};
  return doc.revert("track_class." + std::string(name));
}

std::string_view new_id_error(const FormModel& form, std::string_view id) {
  if (id.empty()) return K("editor_panels.template.id_empty");
  if (is_standard_scenario_id(id)) return K("editor_panels.template.id_standard");
  if (const FieldSpec* f = form.find("meta.id");
      f != nullptr && range_mark(*f, TomlValue::string(std::string(id)), {}).out_of_range) {
    return K("editor_panels.template.id_pattern");
  }
  return {};
}

}  // namespace sim::gui::editor
