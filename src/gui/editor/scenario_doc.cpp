// SPDX-License-Identifier: MIT
#include "gui/editor/scenario_doc.hpp"
#include "gui/model/strings.hpp"

#include <algorithm>
#include <utility>

#include "core/config/values.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::editor {
namespace {

namespace fs = std::filesystem;

bool is_element_section(std::string_view name) noexcept { return name == "target" || name == "target_group"; }

// The selector grammar of CH10 10.1.3: [A-Za-z][A-Za-z0-9_-]{0,31}.
bool is_selector(std::string_view s) noexcept {
  if (s.empty() || s.size() > 32) return false;
  const auto alpha = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
  if (!alpha(s[0])) return false;
  for (char c : s) {
    if (!(alpha(c) || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  }
  return true;
}

std::vector<std::string> split_dotted(std::string_view s) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (start <= s.size()) {
    const auto dot = s.find('.', start);
    out.emplace_back(s.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start));
    if (dot == std::string_view::npos) break;
    start = dot + 1;
  }
  return out;
}

const std::string* name_of(const TomlValue& el) {
  const TomlValue* n = el.is_table() ? el.find("name") : nullptr;
  return n != nullptr && n->is_string() ? &n->as_string() : nullptr;
}

// Sets keys[0..] below table t, creating tables on the way.
EditResult set_below(TomlValue& t, const std::vector<std::string>& keys, TomlValue v) {
  TomlValue* cur = &t;
  for (std::size_t k = 0; k + 1 < keys.size(); ++k) {
    TomlValue* next = cur->find(keys[k]);
    if (next == nullptr) next = &cur->set(keys[k], TomlValue());
    if (!next->is_table()) return {EditError::CONFLICT, false};
    cur = next;
  }
  if (const TomlValue* old = cur->find(keys.back()); old != nullptr && cfg::same_value(*old, v)) {
    return {EditError::NONE, false};
  }
  cur->set(keys.back(), std::move(v));
  return {EditError::NONE, true};
}

// Removes keys[0..] below table t and prunes the tables it leaves empty (t itself stays).
bool erase_below(TomlValue& t, const std::vector<std::string>& keys, std::size_t k = 0) {
  TomlValue* child = t.find(keys[k]);
  if (child == nullptr) return false;
  if (k + 1 == keys.size()) return t.erase(keys[k]);
  if (!child->is_table()) return false;
  const bool erased = erase_below(*child, keys, k + 1);
  if (erased && child->as_table().empty()) t.erase(keys[k]);
  return erased;
}

const TomlValue* find_below(const TomlValue& t, const std::vector<std::string>& keys) {
  const TomlValue* cur = &t;
  for (const std::string& k : keys) {
    if (cur == nullptr || !cur->is_table()) return nullptr;
    cur = cur->find(k);
  }
  return cur;
}

void leaves(const TomlValue& t, const std::string& prefix, std::vector<std::string>& out) {
  for (const serial::TomlMember& m : t.as_table()) {
    const std::string p = prefix.empty() ? m.key : prefix + "." + m.key;
    if (m.value.is_table() && !m.value.as_table().empty()) {
      leaves(m.value, p, out);
    } else if (m.value.is_array() && prefix.empty() && is_element_section(m.key)) {
      for (std::size_t i = 0; i < m.value.as_array().size(); ++i) {
        const TomlValue& el = m.value.as_array()[i];
        const std::string ep = m.key + "[" + std::to_string(i) + "]";
        if (el.is_table() && !el.as_table().empty()) leaves(el, ep, out);
        else out.push_back(ep);
      }
    } else {
      out.push_back(p);
    }
  }
}

}  // namespace

std::string_view section_key(Section s) noexcept { return s == Section::TARGET ? "target" : "target_group"; }

std::string_view edit_error_key(EditError e) noexcept {
  switch (e) {
    case EditError::NONE: return K("editor.edit.ok");
    case EditError::PATH: return K("editor.edit.path");
    case EditError::VALUE: return K("editor.edit.value");
    case EditError::NO_ELEMENT: return K("editor.edit.no_element");
    case EditError::CONFLICT: return K("editor.edit.conflict");
  }
  return K("editor.edit.path");
}

bool is_standard_scenario_id(std::string_view id) noexcept {
  static constexpr std::string_view kFixed[] = {
      "SCN-BLAIR-T1", "SCN-BLAIR-T2",  "SCN-BLAIR-T3",   "SCN-BLAIR-T4",  "SCN-BLAIR-T5",
      "SCN-BLAIR-T6", "SCN-BLAIR-ALL", "SCN-ARC-SINGLE", "SCN-LOAD-BASE", "SCN-LOAD-W2-BASE",
      "SCN-OVERLOAD-DEMO", "SCN-DEMO-50AC"};
  for (std::string_view f : kFixed) {
    if (id == f) return true;
  }
  const auto digits_after = [&](std::string_view prefix) {
    if (id.size() <= prefix.size() || id.substr(0, prefix.size()) != prefix) return false;
    for (char c : id.substr(prefix.size())) {
      if (c < '0' || c > '9') return false;
    }
    return true;
  };
  return digits_after("SCN-LOAD-") || digits_after("SCN-LOAD-W2-");
}

bool has_toml_comment(std::string_view b) noexcept {
  const std::size_t n = b.size();
  const auto at = [&](std::size_t i, std::string_view s) { return b.substr(i, s.size()) == s; };
  std::size_t i = 0;
  while (i < n) {
    const char c = b[i];
    if (c == '#') return true;
    if (c == '"' && at(i, "\"\"\"")) {  // multi-line basic string
      i += 3;
      while (i < n && !at(i, "\"\"\"")) i += b[i] == '\\' ? 2 : 1;
      i += 3;
      while (i < n && b[i] == '"') ++i;  // up to two quotes may close the content
    } else if (c == '"') {
      ++i;
      while (i < n && b[i] != '"' && b[i] != '\n') i += b[i] == '\\' ? 2 : 1;
      ++i;
    } else if (c == '\'' && at(i, "'''")) {
      i += 3;
      while (i < n && !at(i, "'''")) ++i;
      i += 3;
      while (i < n && b[i] == '\'') ++i;
    } else if (c == '\'') {
      ++i;
      while (i < n && b[i] != '\'' && b[i] != '\n') ++i;
      ++i;
    } else {
      ++i;
    }
  }
  return false;
}

OpenResult open_scenario(std::optional<std::string> bytes, fs::path path, std::string rel_source) {
  OpenResult r;
  cfg::Source src;
  src.rank = cfg::SourceRank::kScenario;
  src.where = std::move(rel_source);
  if (!bytes) {
    // An unreadable scenario file gives CFG_TOML_SYNTAX at S0 (CH10 10.5.2).
    r.log.error(cfg::Stage::kS0, "CFG_TOML_SYNTAX", src, "-", "-", "the file cannot be read");
    return r;
  }
  serial::TomlParseResult parsed = serial::parse_toml(*bytes);
  for (const serial::TomlIssue& i : parsed.issues) {
    cfg::Source s = src;
    if (i.pos.line > 0) {
      s.line = i.pos.line;
      s.column = i.pos.column;
    }
    r.log.error(cfg::Stage::kS0, i.rule, std::move(s), i.path.empty() ? "-" : i.path, "-", i.detail);
  }
  r.log.sort();
  if (!parsed.ok()) return r;
  // The saved document is an ordinary scenario without meta.resolution. A resolved file that names no dwell rule describes
  // a run with one length of all dwells (CH10 10.1.6), so the document must name that rule. The records origin and derived
  // of a target belong to resolved files only (CH10 10.1.8), so the document has none. Nor does it name the presets, whose
  // values the file holds.
  const bool from_run = is_resolved_scenario(parsed.root);
  if (from_run) {
    parsed.root.find("meta")->erase("presets");
    if (parsed.root.find_path("models.MDL-RAD-DWELL-v1") == nullptr)
      set_below(parsed.root, {"models", "MDL-RAD-DWELL-v1"}, TomlValue::string("BLAIR"));
    if (TomlValue* targets = parsed.root.find("target"); targets != nullptr && targets->is_array()) {
      for (TomlValue& target : targets->as_array()) {
        target.erase("origin");
        target.erase("derived");
      }
    }
  }
  r.doc.emplace(std::move(parsed.root), std::move(path), has_toml_comment(*bytes), from_run);
  return r;
}

ScenarioDoc::ScenarioDoc(TomlValue tree, fs::path path, bool has_comments, bool from_run)
    : tree_(std::move(tree)), file_(path), base_(std::move(path)), had_comments_(has_comments), from_run_(from_run) {
  standard_ = is_standard_scenario_id(meta_id());
  saved_ = std::make_shared<ScenarioDoc>(*this);
}

ScenarioDoc ScenarioDoc::from_template(const ScenarioDoc& tmpl, std::string_view new_id) {
  ScenarioDoc d;
  d.tree_ = tmpl.tree_;
  d.base_ = tmpl.base_;
  if (const auto* title = supplied_template_text(tmpl.meta_id()))
    set_below(d.tree_, {"meta", "title"}, TomlValue::string(title));
  set_below(d.tree_, {"meta", "id"}, TomlValue::string(std::string(new_id)));
  set_below(d.tree_, {"logging", "level"}, TomlValue::string("L3"));
  d.revision_ = 1;  // Unsaved, with the template values as the editing baseline.
  d.saved_ = std::make_shared<ScenarioDoc>(d);
  return d;
}

const char* ScenarioDoc::supplied_text(std::string_view field) const {
  // The settings of a run can differ from those of the supplied example with the same ID.
  if (!standard_origin() || from_run_ || (field != "meta.title" && field != "meta.description")) return nullptr;
  const auto id = meta_id();
  if (field == "meta.title") {
    if (const char* title = supplied_example_title(Strings{}, id)) return title;
    return supplied_template_text(id);
  }
  if (id == "SCN-LOAD-BASE") return Strings{}.tr("scene.busy_description");
  if (id == "SCN-ARC-SINGLE") return Strings{}.tr("scene.arc_description");
  return supplied_template_text(id, true);
}

void ScenarioDoc::identify_copy(const std::string& id) {
  if (standard_origin()) {
    if (const auto* title = supplied_text("meta.title"))
      set("meta.title", TomlValue::string(std::string(title) + " (copy)"));
    if (const auto* description = supplied_text("meta.description"))
      set("meta.description", TomlValue::string(description));
  }
  set("meta.id", TomlValue::string(id));
}

void ScenarioDoc::saved_as(const fs::path& path) {
  file_ = path;
  base_ = path;
  had_comments_ = false;  // the saved file holds no comment (13.3.3)
  standard_ = is_standard_scenario_id(meta_id());
  from_run_ = false;
  edited_ = false;
  saved_.reset();
  saved_ = std::make_shared<ScenarioDoc>(*this);
}

bool ScenarioDoc::comment_question_due(const fs::path& target) const {
  if (!had_comments_ || comments_confirmed_ || file_.empty()) return false;
  return (target.empty() ? file_ : target).lexically_normal() == file_.lexically_normal();
}

void ScenarioDoc::touch() noexcept {
  ++revision_;
  edited_ = true;
}

EditResult ScenarioDoc::resolve_target(const cfg::ConfigPath& p, TomlValue*& table, std::vector<std::string>& rest) {
  table = &tree_;
  rest.clear();
  std::size_t first = 0;
  if (is_element_section(p.segments[0].name)) {
    if (p.segments[0].selector.empty() || p.segments.size() < 2) return {EditError::PATH, false};
    const Section s = p.segments[0].name == "target" ? Section::TARGET : Section::GROUP;
    const auto i = element_by_name(s, p.segments[0].selector);
    if (!i) return {EditError::NO_ELEMENT, false};
    table = element_mut(s, *i);
    first = 1;
  }
  for (std::size_t k = first; k < p.segments.size(); ++k) {
    if (!p.segments[k].selector.empty()) return {EditError::PATH, false};
    rest.push_back(p.segments[k].name);
  }
  return {};
}

EditResult ScenarioDoc::set_value(std::string_view path, std::string_view value_text) {
  std::string arg(path);
  arg.push_back('=');
  arg.append(value_text);
  cfg::ParsedSet ps = cfg::parse_set(arg);
  if (!ps.issues.empty()) return {EditError::VALUE, false};
  return set(path, std::move(ps.assignment.value));
}

EditResult ScenarioDoc::set(std::string_view path, TomlValue v) {
  const auto p = cfg::parse_path(path);
  if (!p || p->segments.empty()) return {EditError::PATH, false};
  TomlValue* table = nullptr;
  std::vector<std::string> rest;
  if (EditResult r = resolve_target(*p, table, rest); !r.ok()) return r;
  if (rest.empty()) return {EditError::PATH, false};
  v.set_pos({});
  EditResult r = set_below(*table, rest, std::move(v));
  if (r.changed) touch();
  return r;
}

EditResult ScenarioDoc::revert(std::string_view path) {
  const auto p = cfg::parse_path(path);
  if (!p || p->segments.empty()) return {EditError::PATH, false};
  TomlValue* table = nullptr;
  std::vector<std::string> rest;
  if (EditResult r = resolve_target(*p, table, rest); !r.ok()) return r;
  if (rest.empty()) return {EditError::PATH, false};
  const bool erased = erase_below(*table, rest);
  if (erased) touch();
  return {EditError::NONE, erased};
}

const TomlValue* ScenarioDoc::find(std::string_view path) const {
  const auto p = cfg::parse_path(path);
  if (!p || p->segments.empty()) return nullptr;
  const TomlValue* table = &tree_;
  std::vector<std::string> rest;
  std::size_t first = 0;
  if (is_element_section(p->segments[0].name)) {
    if (p->segments[0].selector.empty()) return nullptr;
    const Section s = p->segments[0].name == "target" ? Section::TARGET : Section::GROUP;
    const auto i = element_by_name(s, p->segments[0].selector);
    if (!i) return nullptr;
    table = element(s, *i);
    first = 1;
  }
  for (std::size_t k = first; k < p->segments.size(); ++k) {
    if (!p->segments[k].selector.empty()) return nullptr;
    rest.push_back(p->segments[k].name);
  }
  return rest.empty() ? table : find_below(*table, rest);
}

std::string ScenarioDoc::meta_id() const {
  const TomlValue* id = tree_.find_path("meta.id");
  return id != nullptr && id->is_string() ? id->as_string() : std::string();
}

std::vector<std::string> ScenarioDoc::presets() const {
  std::vector<std::string> out;
  const TomlValue* list = tree_.find_path("meta.presets");
  if (list == nullptr || !list->is_array()) return out;
  for (const TomlValue& v : list->as_array()) {
    if (v.is_string()) out.push_back(v.as_string());
  }
  return out;
}

EditResult ScenarioDoc::set_presets(const std::vector<std::string>& names) {
  serial::TomlArray a;
  for (const std::string& n : names) a.push_back(TomlValue::string(n));
  return set("meta.presets", TomlValue::array(std::move(a)));
}

std::size_t ScenarioDoc::element_count(Section s) const {
  const TomlValue* a = tree_.find(section_key(s));
  return a != nullptr && a->is_array() ? a->as_array().size() : 0;
}

const TomlValue* ScenarioDoc::element(Section s, std::size_t i) const {
  const TomlValue* a = tree_.find(section_key(s));
  if (a == nullptr || !a->is_array() || i >= a->as_array().size()) return nullptr;
  return &a->as_array()[i];
}

TomlValue* ScenarioDoc::element_mut(Section s, std::size_t i) {
  TomlValue* a = tree_.find(section_key(s));
  if (a == nullptr || !a->is_array() || i >= a->as_array().size()) return nullptr;
  return &a->as_array()[i];
}

TomlValue& ScenarioDoc::elements_mut(Section s) {
  TomlValue* a = tree_.find(section_key(s));
  if (a == nullptr || !a->is_array()) a = &tree_.set(section_key(s), TomlValue::array());
  return *a;
}

std::optional<std::size_t> ScenarioDoc::element_by_name(Section s, std::string_view name) const {
  std::optional<std::size_t> found;
  for (std::size_t i = 0; i < element_count(s); ++i) {
    const std::string* n = name_of(*element(s, i));
    if (n == nullptr || *n != name) continue;
    if (found) return std::nullopt;  // CFG_PATH: more than one element (CH10 10.1.3)
    found = i;
  }
  return found;
}

std::string ScenarioDoc::unique_name(Section s) const {
  const char prefix = s == Section::TARGET ? 't' : 'g';
  for (std::size_t n = 1;; ++n) {
    std::string candidate = prefix + std::to_string(n);
    bool used = false;
    for (std::size_t i = 0; i < element_count(s) && !used; ++i) {
      const std::string* x = name_of(*element(s, i));
      used = x != nullptr && *x == candidate;
    }
    if (!used) return candidate;
  }
}

std::size_t ScenarioDoc::add_element(Section s, std::string_view kind) {
  TomlValue el;
  el.set("name", TomlValue::string(unique_name(s)));
  el.set("kind", TomlValue::string(std::string(kind)));
  TomlValue& a = elements_mut(s);
  a.as_array().push_back(std::move(el));
  touch();
  return a.as_array().size() - 1;
}

EditResult ScenarioDoc::duplicate_element(Section s, std::size_t i) {
  const TomlValue* src = element(s, i);
  if (src == nullptr || !src->is_table()) return {EditError::NO_ELEMENT, false};
  TomlValue copy = *src;
  copy.set("name", TomlValue::string(unique_name(s)));
  if (const TomlValue* id = copy.find("id"); id != nullptr && id->is_int()) {
    std::int64_t max_id = id->as_int();
    for (std::size_t k = 0; k < element_count(s); ++k) {
      const TomlValue* x = element(s, k)->is_table() ? element(s, k)->find("id") : nullptr;
      if (x != nullptr && x->is_int()) max_id = std::max(max_id, x->as_int());
    }
    copy.set("id", TomlValue::integer(max_id + 1));
  }
  serial::TomlArray& a = elements_mut(s).as_array();
  a.insert(a.begin() + static_cast<std::ptrdiff_t>(i) + 1, std::move(copy));
  touch();
  return {EditError::NONE, true};
}

EditResult ScenarioDoc::delete_element(Section s, std::size_t i) {
  if (element(s, i) == nullptr) return {EditError::NO_ELEMENT, false};
  serial::TomlArray& a = elements_mut(s).as_array();
  a.erase(a.begin() + static_cast<std::ptrdiff_t>(i));
  if (a.empty()) tree_.erase(section_key(s));
  touch();
  return {EditError::NONE, true};
}

EditResult ScenarioDoc::move_element(Section s, std::size_t from, std::size_t to) {
  const std::size_t n = element_count(s);
  if (from >= n || to >= n) return {EditError::NO_ELEMENT, false};
  if (from == to) return {EditError::NONE, false};
  serial::TomlArray& a = elements_mut(s).as_array();
  TomlValue el = std::move(a[from]);
  a.erase(a.begin() + static_cast<std::ptrdiff_t>(from));
  a.insert(a.begin() + static_cast<std::ptrdiff_t>(to), std::move(el));
  touch();
  return {EditError::NONE, true};
}

EditResult ScenarioDoc::set_element_field(Section s, std::size_t i, std::string_view field, TomlValue v) {
  TomlValue* el = element_mut(s, i);
  if (el == nullptr || !el->is_table()) return {EditError::NO_ELEMENT, false};
  if (field.empty()) return {EditError::PATH, false};
  v.set_pos({});
  EditResult r = set_below(*el, split_dotted(field), std::move(v));
  if (r.changed) touch();
  return r;
}

EditResult ScenarioDoc::revert_element_field(Section s, std::size_t i, std::string_view field) {
  TomlValue* el = element_mut(s, i);
  if (el == nullptr || !el->is_table()) return {EditError::NO_ELEMENT, false};
  if (field.empty()) return {EditError::PATH, false};
  const bool erased = erase_below(*el, split_dotted(field));
  if (erased) touch();
  return {EditError::NONE, erased};
}

std::string ScenarioDoc::element_path(Section s, std::size_t i, std::string_view field) const {
  const TomlValue* el = element(s, i);
  const std::string* n = el != nullptr ? name_of(*el) : nullptr;
  if (n == nullptr || !is_selector(*n) || element_by_name(s, *n) != i) return {};
  std::string p(section_key(s));
  p += "[" + *n + "]";
  if (!field.empty()) p += "." + std::string(field);
  return p;
}

std::vector<std::string> ScenarioDoc::changed_settings() const {
  std::vector<std::string> changes;
  if (!saved_) return changes;
  const auto diff = [&](auto&& self, const std::string& path, const TomlValue* a, const TomlValue* b) -> void {
    if (a && b && a->is_table() && b->is_table()) {
      const auto key = [&](const std::string& name) { return path.empty() ? name : path + "." + name; };
      for (const auto& member : a->as_table())
        self(self, key(member.key), &member.value, b->find(member.key));
      for (const auto& member : b->as_table())
        if (!a->find(member.key)) self(self, key(member.key), nullptr, &member.value);
    } else if (is_element_section(path) && a && b && a->is_array() && b->is_array() &&
               a->as_array().size() == b->as_array().size()) {
      for (std::size_t i = 0; i < a->as_array().size(); ++i)
        self(self, path + "[" + std::to_string(i) + "]", &a->as_array()[i], &b->as_array()[i]);
    } else if (!a || !b || !cfg::same_value(*a, *b)) {
      if ((!a || a->is_table()) && (!b || b->is_table())) {
        const auto& table = a ? *a : *b;
        for (const auto& member : table.as_table())
          self(self, path + "." + member.key, a ? &member.value : nullptr, b ? &member.value : nullptr);
        if (!table.as_table().empty()) return;
      }
      changes.push_back(path);
    }
  };
  diff(diff, "", &saved_->tree(), &tree_);
  return changes;
}

EditResult ScenarioDoc::restore_saved() {
  if (!saved_) return {EditError::NO_ELEMENT, false};
  tree_ = saved_->tree();
  touch();
  edited_ = false;
  return {EditError::NONE, true};
}

std::vector<std::string> ScenarioDoc::leaf_paths() const {
  std::vector<std::string> out;
  leaves(tree_, {}, out);
  return out;
}

}  // namespace sim::gui::editor
