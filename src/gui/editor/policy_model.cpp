// SPDX-License-Identifier: MIT
#include "app/plugin_table.hpp"
#include "gui/editor/policy_model.hpp"

#include <algorithm>
#include <memory>
#include <utility>

#include <xmmintrin.h>

#include "core/config/path.hpp"
#include "core/registry/ids.hpp"
#include "gui/editor/form_model.hpp"

namespace sim::gui::editor {
namespace {

using serial::TomlValue;
namespace reg = sim::core::registry;

constexpr std::uint8_t bit(Slot s) noexcept { return static_cast<std::uint8_t>(1u << static_cast<unsigned>(s)); }

std::uint8_t layer_bits(const reg::Entry& e) {
  std::uint8_t m = 0;
  for (const std::string& l : e.layers) {
    if (l == "L1") m |= bit(Slot::L1);
    else if (l == "L2") m |= bit(Slot::L2);
    else if (l == "L3") m |= bit(Slot::L3);
  }
  return m;
}

const plugin::detail::Registration* registration(cfg::RegistrationTable t, std::string_view id) {
  for (const plugin::detail::Registration* r : t) {
    if (r != nullptr && r->alg_id == id) return r;
  }
  return nullptr;
}

std::string id_name_part(std::string_view id) {  // "ALG-EDF-v1" -> "EDF"
  const auto v = id.rfind("-v");
  if (id.substr(0, 4) != "ALG-" || v == std::string_view::npos || v < 4) return std::string(id);
  return std::string(id.substr(4, v - 4));
}

bool inspect_plugin(const auto& fn) noexcept {
  const unsigned mxcsr = _mm_getcsr();
  bool ok = false;
  try {
    fn();
    ok = true;
  } catch (...) {
    // The inspector can still show the registry entry.
  }
  _mm_setcsr(mxcsr);   // after the temporary object and the exception handler
  return ok;
}

std::string text_at(const TomlValue* t, std::string_view path) {
  const TomlValue* v = t != nullptr ? t->find_path(path) : nullptr;
  return v != nullptr && v->is_string() ? v->as_string() : std::string();
}

}  // namespace

PolicyModel::PolicyModel(const reg::Registry& r, cfg::RegistrationTable plugins) : reg_(&r), plugins_(plugins) {
  for (const reg::Entry& e : r.entries()) {
    if (!e.is_alg() || e.status != reg::Status::kActive || registration(plugins, e.id) == nullptr) continue;
    SlotItem it;
    it.alg_id = e.id;
    it.title = e.title;
    it.layers = layer_bits(e);
    it.extension = reg::is_extension_id(e.id);
    for (const Slot s : {Slot::L1, Slot::L2, Slot::L3}) {
      if ((it.layers & bit(s)) != 0) items_[static_cast<std::size_t>(s)].push_back(it);
    }
  }
}

const SlotItem* PolicyModel::item(std::string_view alg_id) const {
  for (const auto& list : items_) {
    for (const SlotItem& it : list) {
      if (it.alg_id == alg_id) return &it;
    }
  }
  return nullptr;
}

void PolicyModel::load(std::span<const std::string> plugins, const TomlValue* order) {
  chosen_ = {};
  order_ = order && order->is_array() ? std::optional(*order) : std::nullopt;
  std::uint8_t occupied = 0;
  for (const std::string& id : plugins) {
    const SlotItem* it = item(id);
    if (!it || (occupied & it->layers)) continue;
    occupied |= it->layers;
    for (const Slot s : {Slot::L1, Slot::L2, Slot::L3}) {
      if ((it->layers & bit(s)) != 0) {
        chosen_[static_cast<std::size_t>(s)] = id;
      }
    }
  }
}

const SlotItem* PolicyModel::chosen(Slot s) const {
  const std::string& id = chosen_[static_cast<std::size_t>(s)];
  return id.empty() ? nullptr : item(id);
}

bool PolicyModel::locked(Slot s) const {
  const SlotItem* it = chosen(s);
  return it != nullptr && (it->layers & (it->layers - 1)) != 0;
}

bool PolicyModel::choose(Slot s, std::string_view alg_id) {
  const auto& list = items_[static_cast<std::size_t>(s)];
  const auto it = std::find_if(list.begin(), list.end(), [&](const SlotItem& x) { return x.alg_id == alg_id; });
  if (it == list.end()) return false;
  for (const Slot t : {Slot::L1, Slot::L2, Slot::L3}) {
    if ((it->layers & bit(t)) != 0 && chosen(t) != nullptr) clear(t);
  }
  for (const Slot t : {Slot::L1, Slot::L2, Slot::L3}) {
    if ((it->layers & bit(t)) != 0) chosen_[static_cast<std::size_t>(t)] = it->alg_id;
  }
  return true;
}

void PolicyModel::clear(Slot s) {
  const std::string id = chosen_[static_cast<std::size_t>(s)];
  if (id.empty()) return;
  for (std::string& c : chosen_) {
    if (c == id) c.clear();
  }
}

std::vector<std::string> PolicyModel::plugins() const {
  std::vector<std::string> out;
  for (const std::string& id : chosen_) {
    if (!id.empty() && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
  }
  return out;
}

std::string PolicyModel::short_name(std::string_view alg_id) const {
  std::string name = id_name_part(alg_id);   // used when the short name is unavailable
  if (const plugin::detail::Registration* r = registration(plugins_, alg_id); r != nullptr && r->factory != nullptr) {
    inspect_plugin([&] {
      if (const auto obj = r->factory()) name = obj->meta().short_name;
    });
  }
  return name;
}

std::string PolicyModel::policy_name() const {
  std::array<control::PolicyOwnerName, 3> owners{};
  for (std::size_t i = 0; i < chosen_.size(); ++i) {
    const auto& id = chosen_[i];
    if (id.empty()) continue;
    const auto* reg = registration(plugins_, id);
    owners[i] = {id, id_name_part(id), false};
    if (reg && reg->factory) {
      inspect_plugin([&] {
        if (const auto obj = reg->factory())
          owners[i] = {id, std::string(obj->meta().short_name), obj->policy() != nullptr};
      });
    }
  }
  if (chosen_[0].empty()) owners[0].short_name = "?";
  return app::display_policy_name(std::move(owners));
}

std::optional<MetaRow> PolicyModel::meta_row(std::string_view alg_id, const ScenarioDoc& doc, const TomlValue* c,
                                             const cfg::Schema& schema, std::span<const std::string> classes) const {
  const plugin::detail::Registration* r = registration(plugins_, alg_id);
  if (r == nullptr) return std::nullopt;
  const reg::Entry* e = reg_->find(alg_id);
  MetaRow row;
  const bool ok = inspect_plugin([&] {
    const auto obj = r->factory != nullptr ? r->factory() : nullptr;
    plugin::MayChangeMask required_mask = 0;
    if (obj != nullptr) {
      const plugin::PluginMeta& m = obj->meta();  // construction fields only (CH08 8.6.5)
      row.short_name = std::string(m.short_name);
      if ((m.layers & static_cast<plugin::LayerMask>(plugin::Layer::L2)) != 0) {
        row.l2_mode = m.l2_mode == plugin::L2Mode::KEY ? "KEY" : "SELECT";
      }
      required_mask = m.requires_may_change;
      for (const plugin::DecisionKindDecl& d : m.decision_kinds) row.decision_kinds.push_back({std::string(d.name), d.wcet_us});
      for (const plugin::CounterDecl& k : m.counters) row.counters.emplace_back(k.name);
      row.uses_rng = m.uses_rng;
      for (std::string_view x : m.citations) row.citations.emplace_back(x);
      row.admission_release_rule = std::string(m.admission_release_rule);
    }
    if (c != nullptr && r->requires_may_change_of != nullptr) {
      const cfg::ConfigParamSet params(*c, schema, reg::config_prefix(alg_id), classes);
      required_mask = r->requires_may_change_of(params);
      row.requires_from_validation = !params.violated();
    }
    row.requires_may_change = may_change_tokens(required_mask);
  });
  if (!ok) row = {};
  if (row.short_name.empty()) row.short_name = id_name_part(alg_id);
  row.alg_id = std::string(alg_id);
  row.variant = text_at(&doc.tree(), "models." + row.alg_id);
  if (row.variant.empty() && e != nullptr) row.variant = e->default_variant;
  if (e != nullptr) {   // 13.2.3: registry basis and deviation PRM IDs
    row.basis = std::string(to_token(e->basis));
    row.deviation = e->deviation;
  }
  const std::uint8_t layers = e != nullptr ? layer_bits(*e) : 0;
  for (const Slot s : {Slot::L1, Slot::L2, Slot::L3}) {
    if ((layers & bit(s)) != 0) row.layers.push_back("L" + std::to_string(static_cast<int>(s) + 1));
  }
  row.api = std::to_string(r->api.major) + "." + std::to_string(r->api.minor);
  std::string decovh = text_at(&doc.tree(), "models.MDL-RRM-DECOVH-v1");
  if (decovh.empty()) decovh = text_at(c, "models.MDL-RRM-DECOVH-v1");
  if (decovh.empty()) {
    if (const reg::Entry* d = reg_->find("MDL-RRM-DECOVH-v1"); d != nullptr) decovh = d->default_variant;
  }
  row.decision_overhead_zero = decovh == "ZERO";
  return row;
}

serial::TomlValue policy_values(std::span<const std::string> components, const TomlValue* order) {
  auto values = TomlValue::table();
  std::vector<std::string> ids;
  auto plugins = TomlValue::array();
  for (const auto& id : components) {
    if (std::find(ids.begin(), ids.end(), id) != ids.end()) continue;
    ids.push_back(id);
    plugins.as_array().push_back(TomlValue::string(id));
  }
  values.set("plugins", std::move(plugins));
  if (order && order->is_array() && !order->as_array().empty()) {
    auto sorted = TomlValue::array();
    for (const auto& old : order->as_array()) {
      if (!old.is_string()) continue;
      const auto found = std::find(ids.begin(), ids.end(), old.as_string());
      if (found == ids.end()) continue;
      sorted.as_array().push_back(old);
      ids.erase(found);
    }
    for (const auto& id : ids) sorted.as_array().push_back(TomlValue::string(id));
    values.set("order", std::move(sorted));
  }
  return values;
}

EditResult write_policy(ScenarioDoc& doc, const PolicyModel& m) {
  const auto* order = doc.find("policy.order");
  const auto fields = policy_values(m.plugins(), order ? order : m.explicit_order());
  auto copy = doc;
  EditResult result;
  for (const auto& field : fields.as_table()) {
    const auto update = copy.set("policy." + field.key, field.value);
    if (!update.ok()) return update;
    result.changed |= update.changed;
  }
  if (result.changed) doc = std::move(copy);
  return result;
}

std::vector<std::string> may_change_tokens(plugin::MayChangeMask m) {
  static constexpr std::pair<plugin::MayChange, std::string_view> kTokens[] = {
      {plugin::MayChange::K, "K"}, {plugin::MayChange::SHED, "SHED"}, {plugin::MayChange::REJECT, "REJECT"}};
  std::vector<std::string> out;
  for (const auto& [b, t] : kTokens) {
    if ((m & static_cast<plugin::MayChangeMask>(b)) != 0) out.emplace_back(t);
  }
  return out;
}

std::optional<std::vector<std::string>> missing_may_change(const cfg::Message& m) {
  if (m.rule != "CFG_COMBINATION" || m.path != "radar_control.policy_may_change") return std::nullopt;
  constexpr std::string_view kRequires = " requires ";
  constexpr std::string_view kTail = ", which radar_control.policy_may_change does not allow";
  const std::string_view text = m.text;
  const auto at = text.find(kRequires);
  if (at == std::string_view::npos || text.size() < at + kRequires.size() + kTail.size() ||
      text.substr(text.size() - kTail.size()) != kTail) {
    return std::nullopt;
  }
  std::string_view list = text.substr(at + kRequires.size(), text.size() - kTail.size() - at - kRequires.size());
  std::vector<std::string> out;
  while (true) {  // comma-space separated, enumeration order K, SHED, REJECT (CH10 10.5.2)
    const auto sep = list.find(", ");
    const std::string_view token = list.substr(0, sep);
    if (token != "K" && token != "SHED" && token != "REJECT") return std::nullopt;
    out.emplace_back(token);
    if (sep == std::string_view::npos) break;
    list.remove_prefix(sep + 2);
  }
  return out;
}

EditResult add_may_change(ScenarioDoc& doc, const cfg::Message& m) {
  const auto missing = missing_may_change(m);
  if (!missing || missing->empty()) return {EditError::VALUE, false};
  serial::TomlArray list;
  if (m.value != "-") {
    cfg::ParsedSet ps = cfg::parse_set("x=" + m.value);
    if (ps.issues.empty() && ps.assignment.value.is_array()) list = ps.assignment.value.as_array();
  }
  for (const std::string& t : *missing) list.push_back(TomlValue::string(t));
  return doc.set("radar_control.policy_may_change", TomlValue::array(std::move(list)));
}

}  // namespace sim::gui::editor
