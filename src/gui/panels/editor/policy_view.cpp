// SPDX-License-Identifier: MIT
#include "gui/display/policy_identity.hpp"
#include "gui/panels/editor/policy_view.hpp"

#include <utility>

namespace sim::gui::editor_panels {
namespace {

bool starts_with(std::string_view s, std::string_view p) noexcept { return s.substr(0, p.size()) == p; }

std::vector<std::string> strings_of(const TomlValue* list) {
  std::vector<std::string> out;
  if (list == nullptr || !list->is_array()) return out;
  for (const TomlValue& v : list->as_array()) {
    if (v.is_string()) out.push_back(v.as_string());
  }
  return out;
}

std::string joined(const std::vector<std::string>& v, std::string_view sep) {
  std::string s;
  for (const std::string& x : v) s += (s.empty() ? "" : std::string(sep)) + x;
  return s.empty() ? std::string("\xE2\x80\x94") : s;
}

}  // namespace

std::vector<std::string> document_plugins(const EditorView& v) {
  if (v.doc != nullptr) {
    if (const TomlValue* d = v.doc->find("policy.plugins"); d != nullptr && d->is_array()) return strings_of(d);
  }
  if (v.result) {
    for (auto it = v.result->presets.rbegin(); it != v.result->presets.rend(); ++it) {
      if (const auto* p = it->tree.find_path("policy.plugins"); p && p->is_array()) return strings_of(p);
    }
  }
  if (const TomlValue* c = v.resolved_tree(); c && (!v.result || !v.result->input.policy_assignment)) {
    if (const TomlValue* p = c->find_path("policy.plugins"); p != nullptr && p->is_array()) return strings_of(p);
  }
  const ed::FieldSpec* f = v.form != nullptr ? v.form->find("policy.plugins") : nullptr;
  return f != nullptr && f->element != nullptr && f->element->default_value ? strings_of(&*f->element->default_value)
                                                                             : std::vector<std::string>{};
}

ed::PolicyModel loaded_policy(const ed::PolicyModel& base, const EditorView& v) {
  ed::PolicyModel m = base;
  const std::vector<std::string> plugins = document_plugins(v);
  const auto* order = v.doc ? v.doc->find("policy.order") : nullptr;
  if (!order && v.result) {
    for (auto it = v.result->presets.rbegin(); it != v.result->presets.rend() && !order; ++it)
      order = it->tree.find_path("policy.order");
  }
  m.load(plugins, order);
  return m;
}

std::array<SlotView, 3> slot_views(const ed::PolicyModel& m) {
  std::array<SlotView, 3> out;
  for (const ed::Slot s : {ed::Slot::L1, ed::Slot::L2, ed::Slot::L3}) {
    SlotView& sv = out[static_cast<std::size_t>(s)];
    sv.slot = s;
    sv.chosen = m.chosen(s);
    sv.locked = m.locked(s);
    sv.items = m.items(s);
    if (sv.chosen != nullptr) {
      const unsigned lowest = static_cast<unsigned>(sv.chosen->layers) & (0u - static_cast<unsigned>(sv.chosen->layers));
      sv.owner = lowest == (1u << static_cast<unsigned>(s));
    }
  }
  return out;
}

std::string item_label(const ed::SlotItem& it) {
  auto name = display::component_label(it.alg_id, it.title);
  if (it.layers && (it.layers & (it.layers - 1))) {
    std::string roles;
    for (unsigned i = 0; i < 3; ++i) if (it.layers & (1u << i))
      roles += (roles.empty() ? "L" : " + L") + std::to_string(i+1);
    name += " (" + roles + ")";
  }
  return name;
}

std::string component_description(const ed::SlotItem& item) {
  return display::component_tooltip(item.alg_id, item.title);
}

std::string parameter_component(const ed::FieldSpec& field, const ed::PolicyModel& model) {
  if (field.element) for (const auto& id : field.element->item) {
    if (!id.starts_with("ALG-")) continue;
    if (const auto* item = model.item(id)) return display::component_label(id, item->title);
    return display::component_label(id, model.short_name(id));
  }
  return {};
}

ed::DocEditFn choose_edit(ed::PolicyModel m, ed::Slot s, std::string alg_id) {
  return [m = std::move(m), s, id = std::move(alg_id)](ed::ScenarioDoc& d) mutable {
    if (!m.choose(s, id)) return ed::EditResult{ed::EditError::VALUE, false};
    return ed::write_policy(d, m);
  };
}

ed::DocEditFn clear_edit(ed::PolicyModel m, ed::Slot s) {
  return [m = std::move(m), s](ed::ScenarioDoc& d) mutable {
    m.clear(s);
    return ed::write_policy(d, m);
  };
}

std::vector<const cfg::Message*> policy_messages(const EditorView& v) {
  std::vector<const cfg::Message*> out;
  if (!v.result || (v.doc && v.result->input.revision != v.doc->revision())) return out;
  for (const cfg::Message& m : v.result->messages) {
    if (m.rule == "CFG_PLUGIN" || m.rule == "CFG_COMBINATION" || starts_with(m.path, "policy.") ||
        starts_with(m.path, "plugins.") || starts_with(m.path, "alg.")) {
      out.push_back(&m);
    }
  }
  return out;
}

std::vector<Rule11> rule11_messages(const EditorView& v) {
  std::vector<Rule11> out;
  if (!v.result || (v.doc && v.result->input.revision != v.doc->revision())) return out;
  for (const cfg::Message& m : v.result->messages) {
    std::optional<std::vector<std::string>> missing = ed::missing_may_change(m);
    if (missing && !missing->empty()) out.push_back({&m, std::move(*missing)});
  }
  return out;
}

ed::DocEditFn rule11_edit(const cfg::Message& m) {
  return [m](ed::ScenarioDoc& d) { return ed::add_may_change(d, m); };
}

std::optional<ed::MetaRow> component_details(const ed::PolicyModel& model, std::string_view alg_id, const EditorView& v,
                                            const cfg::Schema& schema, bool validating) {
  if (!v.doc) return std::nullopt;
  // Opening another document clears the result. Saving the checked bytes under a new name in the same folder
  // keeps the result and revision (CH13 row 6).
  const bool current = v.result && v.result->input.revision == v.doc->revision();
  const bool pending = validating || !current;
  const auto* config = !pending && v.result->config ? &*v.result->config : nullptr;
  // Only classes used by targets enter the S2 parameter set.
  const auto classes = config ? std::span<const std::string>(config->classes) : std::span<const std::string>{};
  auto row = model.meta_row(alg_id, *v.doc, config ? &config->tree : nullptr, schema, classes);
  if (!row) return std::nullopt;
  row->permissions_pending = pending;
  if (current && !config) {
    for (const auto& fix : rule11_messages(v)) {
      if (fix.message->text.starts_with(row->alg_id + " requires ")) {
        row->missing_permissions = fix.missing;
        break;
      }
    }
  }
  return row;
}

std::vector<std::pair<std::string_view, std::string>> meta_table(const ed::MetaRow& m, const Strings& str) {
  std::vector<std::pair<std::string_view, std::string>> rows;
  rows.emplace_back(K("editor_panels.meta.alg_id"), m.alg_id);
  rows.emplace_back(K("editor_panels.meta.variant"), variant_text(m.variant).name);
  rows.emplace_back(K("editor_panels.meta.short_name"), app::display_component_name(m.alg_id, m.short_name));
  auto layers = m.layers;
  for (auto& layer : layers) {
    if (layer == "L1") layer = "Observation requests (L1)";
    else if (layer == "L2") layer = "Job dispatch (L2)";
    else if (layer == "L3") layer = "Admission and resources (L3)";
  }
  rows.emplace_back(K("editor_panels.meta.layers"), joined(layers, " + "));
  rows.emplace_back(K("editor_panels.meta.api"), m.api);
  const char* dispatch = nullptr;
  if (!m.l2_mode.empty()) {
    static constexpr std::pair<std::string_view, const char*> rules[]{
      {"ALG-DM-v1", "editor_panels.policy.dispatch_dm"}, {"ALG-WEDD-v1", "editor_panels.policy.dispatch_wedd"}, {"ALG-WMDD-v1", "editor_panels.policy.dispatch_wmdd"},
      {"ALG-TB-v1", "editor_panels.policy.dispatch_tb"}, {"ALG-HPEDF-v1", "editor_panels.policy.dispatch_hpedf"}, {"ALG-MWMR-v1", "editor_panels.policy.dispatch_mwmr"},
      {"ALG-EXT-CLASSFP-v1", "editor_panels.policy.dispatch_classfp"}};
    for (auto [id, key] : rules) if (m.alg_id == id) dispatch = str.tr(key);
  }
  rows.emplace_back(K("editor_panels.meta.l2_mode"), dispatch ? dispatch : "—");
  std::vector<std::string> permissions;
  const auto& tokens = m.requires_from_validation ? m.requires_may_change : m.missing_permissions;
  for (const auto& code : tokens) permissions.emplace_back(variant_text(code).name);
  std::string required;
  if (m.requires_from_validation) {
    required = permissions.empty() ? "None" : joined(permissions, ", ");
  } else {
    required = m.permissions_pending ? "Pending" : "Unavailable";
    if (!permissions.empty()) required += " (missing: " + joined(permissions, ", ") + ")";
  }
  rows.emplace_back(K("editor_panels.meta.requires_may_change"), std::move(required));
  std::vector<std::string> kinds;
  for (const ed::MetaRow::Decision& d : m.decision_kinds) kinds.push_back(d.name + " " + std::to_string(d.wcet_us) + " \xC2\xB5s");
  std::string decisions = joined(kinds, ", ");
  if (!m.decision_kinds.empty() && m.decision_overhead_zero) decisions += std::string("; ") + str.tr("editor.policy.not_charged");
  rows.emplace_back(K("editor_panels.meta.decisions"), std::move(decisions));
  rows.emplace_back(K("editor_panels.meta.counters"), joined(m.counters, ", "));
  rows.emplace_back(K("editor_panels.meta.uses_rng"),
                    m.uses_rng ? str.tr(*m.uses_rng ? K("editor_panels.meta.yes") : K("editor_panels.meta.no")) : "—");
  rows.emplace_back(K("editor_panels.meta.citations"), joined(m.citations, ", "));
  rows.emplace_back(K("editor_panels.meta.admission_release_rule"),
                    m.admission_release_rule.empty() ? std::string("\xE2\x80\x94") : m.admission_release_rule);
  rows.emplace_back(K("editor_panels.meta.basis"), m.basis.empty() ? std::string("\xE2\x80\x94") : variant_text(m.basis).name);
  rows.emplace_back(K("editor_panels.meta.deviation"),
                    m.deviation.empty() ? std::string("\xE2\x80\x94") : joined(m.deviation, ", "));
  return rows;
}

}  // namespace sim::gui::editor_panels
