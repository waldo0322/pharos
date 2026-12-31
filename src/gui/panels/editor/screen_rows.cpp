// SPDX-License-Identifier: MIT
#include "gui/panels/editor/screen_rows.hpp"

#include <algorithm>
#include <array>
#include <utility>

#include "core/registry/ids.hpp"

namespace sim::gui::editor_panels {
namespace {

bool starts_with(std::string_view s, std::string_view p) noexcept { return s.substr(0, p.size()) == p; }

std::string_view top_of(std::string_view path) noexcept { return path.substr(0, path.find_first_of(".[")); }

std::size_t section_order_of(std::string_view section) noexcept {
  const std::span<const std::string_view> rows = ed::section_rows();
  for (std::size_t i = 0; i < rows.size(); ++i) {
    if (rows[i] == section) return i;
  }
  return rows.size();
}

std::size_t segment_count(std::string_view p) noexcept {
  return static_cast<std::size_t>(std::count(p.begin(), p.end(), '.')) + 1;
}

// Recorder metadata and the deferred performance probe appear only when set in the document.
bool shown(const EditorView& v, const ed::FieldSpec& f) {
  if (!f.hidden) return true;
  return v.doc != nullptr && f.path.find('*') == std::string::npos && v.doc->find(f.path) != nullptr;
}

RowGroup group(GroupKind k, std::string_view section, std::string title) {
  RowGroup g;
  g.kind = k;
  g.section = std::string(section);
  g.section_order = section_order_of(section);
  g.title = std::move(title);
  return g;
}

bool has_spec(const RowGroup& g, const ed::FieldSpec* f, std::string_view cls) {
  return std::any_of(g.specs.begin(), g.specs.end(), [&](const RowSpec& s) { return s.field == f && s.cls == cls; });
}

// The fields of a top-level section on one screen, in schema order (CLASS and plug-in class keys excluded).
void add_section_fields(const EditorView& v, RowGroup& g, ed::Screen screen) {
  for (const ed::FieldSpec& f : v.form->fields()) {
    if (f.screen != screen || top_of(f.path) != g.section || f.path.find('*') != std::string::npos) continue;
    if (shown(v, f)) g.specs.push_back({&f, {}, {}});
  }
}

// The keys the document sets below a prefix ("radar", "target[2]"), as (field, class) specs; unknown keys excluded.
void add_doc_keys(const EditorView& v, RowGroup& g, std::string_view prefix) {
  if (v.doc == nullptr) return;
  for (const std::string& leaf : v.doc->leaf_paths()) {
    if (!starts_with(leaf, prefix) || (leaf.size() > prefix.size() && leaf[prefix.size()] != '.' && leaf[prefix.size()] != '[')) {
      continue;
    }
    const std::optional<ed::FieldLocation> loc = v.form->locate(leaf, *v.doc);
    if (!loc || loc->field == nullptr || loc->unknown_key) continue;
    // A field found by walking up from the leaf (a value inside a structured field), not one found below it (the
    // first field of an empty table).
    const std::string_view field_rel = loc->section ? element_relative(loc->field->path) : std::string_view(loc->field->path);
    const std::string_view leaf_rel = loc->section ? std::string_view(loc->field_path) : std::string_view(leaf);
    if (segment_count(field_rel) > segment_count(leaf_rel)) continue;
    if (!has_spec(g, loc->field, loc->cls)) g.specs.push_back({loc->field, loc->cls, {}});
  }
}

// A message of the last result names the field (class cls; not an element field).
bool named_by_message(const EditorView& v, const ed::FieldSpec& f, std::string_view cls) {
  return std::any_of(v.marks.begin(), v.marks.end(), [&](const MessageMark& m) {
    return !m.loc.unknown_key && !m.loc.section && m.loc.field == &f && m.loc.cls == cls;
  });
}

}  // namespace

bool default_view_field(const EditorView& v, const ed::FieldSpec& f, std::string_view cls) {
  const auto owner = ed::field_owner(f.path).page;
  // Keep a useful first screen on model pages even when all their values are inherited.
  if (owner == ed::SetupPage::Run || owner == ed::SetupPage::Recording || owner == ed::SetupPage::Search ||
      f.path.starts_with("site.") || f.path.starts_with("models.") || f.path.starts_with("radar.dwell_") ||
      f.path == "track_class.*.dwells" || f.path.ends_with(".weight") ||
      f.path == "evaluation.survival.report_times_s" || f.path == "oracle.enabled") return true;
  if (f.layer == core::registry::Layer::kExperiment) return true;
  const auto path = concrete_path(f.path,cls);
  if (v.doc && v.doc->find(path)) return true;
  if (v.result) for (const auto& preset : v.result->presets)
    if (preset.tree.find_path(path)) return true;
  return named_by_message(v, f, cls);
}

std::vector<KeyRow> build_rows(const EditorView& v, const RowGroup& g) {
  std::vector<KeyRow> rows;
  rows.reserve(g.specs.size());
  for (const RowSpec& s : g.specs) {
    if (s.field == nullptr) rows.push_back(unknown_row(v, s.unknown_path));
    else if (g.element_section) rows.push_back(element_row(v, *g.element_section, g.element, *s.field));
    else rows.push_back(key_row(v, *s.field, s.cls));
    rows.back().locked = g.reference_lock && s.field != nullptr && s.field->layer == core::registry::Layer::kReference;
  }
  const auto rank = [&](const KeyRow& r) -> std::size_t {
    if (g.element_section) {
      constexpr std::array order{"name","count","kind","maneuver","bearing_max_deg","course_spread_deg","slant_range_m","spawn_us","weave_start_us","weave_end_us"};
      return std::find(order.begin(), order.end(), r.rel) - order.begin();
    }
    if (r.path == "logging.level" || r.path == "meta.title" || r.path == "run.master_seed") return 0;
    if (r.path == "meta.id" || r.path == "run.index") return 1;
    if (r.path == "meta.purpose") return 2;
    // The dwell length rule comes before the values it uses.
    constexpr std::array dwell{"models.MDL-RAD-DWELL-v1", "radar.dwell_time_us", "radar.dwell_step_us",
                               "radar.dwell_max_us", "radar.dwell_margin_m"};
    return std::find(dwell.begin(), dwell.end(), r.path) - dwell.begin();
  };
  std::stable_sort(rows.begin(), rows.end(), [&](const auto& a, const auto& b){ return rank(a) < rank(b); });
  return rows;
}

std::size_t group_marks(const EditorView& v, const RowGroup& g) {
  std::size_t n = 0;
  for (const MessageMark& m : v.marks) {
    const ed::FieldLocation& l = m.loc;
    for (const RowSpec& s : g.specs) {
      bool hit = false;
      if (s.field == nullptr) {
        if (l.unknown_key) {
          const KeyRow u = unknown_row(v, s.unknown_path);
          hit = u.section == l.section && (!l.section || u.element == l.element) && u.rel == l.field_path;
        }
      } else if (!l.unknown_key && l.field == s.field && l.cls == s.cls) {
        hit = g.element_section ? (l.section == g.element_section && l.element == g.element) : !l.section;
      }
      if (hit) {
        ++n;
        break;
      }
    }
  }
  return n;
}

std::vector<RowGroup> settings_groups(const EditorView& v) {
  std::vector<RowGroup> out;
  if (v.form == nullptr) return out;
  for (const auto& f : v.form->fields()) {
    if (f.screen != ed::Screen::SETTINGS || !shown(v, f)) continue;
    const auto owner = ed::field_owner(f.path);
    const bool by_class = owner.page == ed::SetupPage::Classes;
    const auto append = [&](const std::string& cls) {
      std::string title = by_class ? cls : owner.group;
      auto it = std::find_if(out.begin(), out.end(), [&](const RowGroup& g) { return g.title == title && g.page == owner.page; });
      if (it == out.end()) {
        out.push_back(group(by_class ? GroupKind::CLASS : GroupKind::PLAIN, top_of(f.path), title));
        it = std::prev(out.end());
        it->page = owner.page;
        it->cls = cls;
      }
      it->specs.push_back({&f, cls, {}});
    };
    if (by_class) {
      for (const auto& cls : track_classes(v)) append(cls);
    } else append({});
  }
  if (v.show_all) return out;
  // 13.2.2 default view: EXPERIMENT-layer keys, keys the document sets, keys messages name; REFERENCE fields locked.
  for (RowGroup& g : out) {
    std::erase_if(g.specs, [&](const RowSpec& s) { return !default_view_field(v, *s.field, s.cls); });
    g.reference_lock = true;
  }
  std::erase_if(out, [](const RowGroup& g) { return g.specs.empty() && g.kind != GroupKind::CLASS; });
  return out;
}

std::vector<RowGroup> policy_groups(const EditorView& v, std::span<const std::string> chosen_alg_ids) {
  std::vector<RowGroup> out;
  if (v.form == nullptr) return out;
  for (const auto section : {"policy", "radar_control", "plugins", "models"}) {
    RowGroup g = group(GroupKind::PLAIN, section, "");
    add_section_fields(v, g, ed::Screen::POLICY);
    if (g.specs.empty()) continue;
    g.title = ed::field_owner(g.specs.front().field->path).group;
    out.push_back(std::move(g));
  }

  // Plug-in sections: the chosen items and every [alg.<s>] table the document has, in the order of the configuration prefixes.
  std::vector<std::string> names;
  for (const std::string& id : chosen_alg_ids) {
    if (std::string s = core::registry::config_prefix(id); !s.empty()) names.push_back(std::move(s));
  }
  if (v.doc != nullptr) {
    if (const TomlValue* alg = v.doc->tree().find("alg"); alg != nullptr && alg->is_table()) {
      for (const serial::TomlMember& m : alg->as_table()) names.push_back(m.key);
    }
  }
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
  const std::vector<std::string> classes = track_classes(v);
  for (const std::string& s : names) {
    const std::string head = "alg." + s + ".";
    RowGroup g = group(GroupKind::PLUGIN, "alg", "Policy parameters · " + s);
    g.plugin = s;
    bool class_keys = false;
    for (const ed::FieldSpec& f : v.form->fields()) {
      if (!starts_with(f.path, head)) continue;
      if (f.path.find('*') == std::string::npos) g.specs.push_back({&f, {}, {}});
      else class_keys = true;
    }
    add_doc_keys(v, g, "alg." + s);  // keys of a plug-in the schema has no element for land in the unknown list
    std::erase_if(g.specs, [](const RowSpec& r) { return r.field->path.find('*') != std::string::npos; });
    if (!g.specs.empty()) out.push_back(std::move(g));
    if (!class_keys) continue;
    for (const std::string& c : classes) {
      RowGroup gc = group(GroupKind::PLUGIN_CLASS, "alg", "Policy parameters · " + s + " / " + c);
      gc.plugin = s;
      gc.cls = c;
      for (const ed::FieldSpec& f : v.form->fields()) {
        if (starts_with(f.path, head) && f.path.find('*') != std::string::npos) gc.specs.push_back({&f, c, {}});
      }
      out.push_back(std::move(gc));
    }
  }
  for (auto& g : out) g.page = ed::SetupPage::Policy;
  return out;
}

std::string element_kind(const ed::ScenarioDoc& doc, ed::Section s, std::size_t i) {
  const TomlValue* el = doc.element(s, i);
  const TomlValue* k = el != nullptr && el->is_table() ? el->find("kind") : nullptr;
  return k != nullptr && k->is_string() ? k->as_string() : std::string();
}

std::string element_label(const ed::ScenarioDoc& doc, ed::Section s, std::size_t i) {
  const TomlValue* el = doc.element(s, i);
  const TomlValue* n = el != nullptr && el->is_table() ? el->find("name") : nullptr;
  return n != nullptr && n->is_string() ? n->as_string() : "#" + std::to_string(i);
}

std::vector<RowGroup> scenario_groups(const EditorView& v) {
  std::vector<RowGroup> out;
  if (v.form == nullptr || v.doc == nullptr) return out;
  for (std::string_view section : ed::section_rows()) {
    if (section == "target" || section == "target_group") {
      const ed::Section s = section == "target" ? ed::Section::TARGET : ed::Section::GROUP;
      for (std::size_t i = 0; i < v.doc->element_count(s); ++i) {
        RowGroup g = group(GroupKind::ELEMENT, section, element_label(*v.doc, s, i));
        g.page = ed::SetupPage::Flights;
        g.element_section = s;
        g.element = i;
        g.kind_value = element_kind(*v.doc, s, i);
        for (const ed::FieldSpec* f : v.form->kind_fields(s, g.kind_value)) g.specs.push_back({f, {}, {}});
        add_doc_keys(v, g, std::string(section) + "[" + std::to_string(i) + "]");
        out.push_back(std::move(g));
      }
    } else if (section == "meta") {
      RowGroup g = group(GroupKind::PLAIN, "meta", "Presets");
      g.page = ed::SetupPage::Presets;
      add_section_fields(v, g, ed::Screen::SCENARIO);
      out.push_back(std::move(g));
    }
  }
  if (!v.unknown_keys.empty()) {
    RowGroup g = group(GroupKind::UNKNOWN, "", {});
    g.page = ed::SetupPage::Repair;
    g.section_order = ed::section_rows().size();
    for (const std::string& k : v.unknown_keys) g.specs.push_back({nullptr, {}, k});
    out.push_back(std::move(g));
  }
  return out;
}

}  // namespace sim::gui::editor_panels
