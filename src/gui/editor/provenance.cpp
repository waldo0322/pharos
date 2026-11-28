// SPDX-License-Identifier: MIT
#include "gui/editor/provenance.hpp"

namespace sim::gui::editor {
namespace {

using serial::TomlValue;

void leaves(const TomlValue& t, const std::string& prefix, std::vector<std::string>& out) {
  for (const serial::TomlMember& m : t.as_table()) {
    if (prefix.empty() && (m.key == "target" || m.key == "target_group")) continue;
    const std::string p = prefix.empty() ? m.key : prefix + "." + m.key;
    if (m.value.is_table() && !m.value.as_table().empty()) leaves(m.value, p, out);
    else out.push_back(p);
  }
}

// The last layer that declares path; scenario first because it is applied last.
std::optional<KeyOrigin> declared(std::string_view path, const TomlValue& scenario, std::span<const PresetLayer> presets) {
  if (scenario.find_path(path) != nullptr) return KeyOrigin{LayerKind::SCENARIO, {}, false};
  for (std::size_t k = presets.size(); k-- > 0;) {
    if (presets[k].tree.find_path(path) != nullptr) return KeyOrigin{LayerKind::PRESET, presets[k].name, false};
  }
  return std::nullopt;
}

// track_class.<c>.<rest>: the parent class of c from the last layer that declares track_class.<c>.inherit.
std::optional<std::string> parent_class(std::string_view path, const TomlValue& scenario,
                                        std::span<const PresetLayer> presets, std::string* rest) {
  constexpr std::string_view kPrefix = "track_class.";
  if (path.substr(0, kPrefix.size()) != kPrefix) return std::nullopt;
  const std::string_view tail = path.substr(kPrefix.size());
  const auto dot = tail.find('.');
  if (dot == std::string_view::npos) return std::nullopt;
  const std::string inherit = std::string(kPrefix) + std::string(tail.substr(0, dot)) + ".inherit";
  const TomlValue* v = scenario.find_path(inherit);
  for (std::size_t k = presets.size(); v == nullptr && k-- > 0;) v = presets[k].tree.find_path(inherit);
  if (v == nullptr || !v->is_string()) return std::nullopt;
  *rest = std::string(tail.substr(dot + 1));
  return v->as_string();
}

const TomlValue* elements(const TomlValue& root, Section s) {
  const TomlValue* a = root.find(section_key(s));
  return a != nullptr && a->is_array() ? a : nullptr;
}

}  // namespace

std::string KeyOrigin::tag() const {
  switch (layer) {
    case LayerKind::REGISTRY: return "registry";
    case LayerKind::PRESET: return "preset:" + preset;
    case LayerKind::SCENARIO: return "scenario";
  }
  return "registry";
}

Provenance Provenance::compute(const TomlValue& c, const TomlValue& scenario, std::span<const PresetLayer> presets) {
  Provenance p;
  std::vector<std::string> paths;
  leaves(c, {}, paths);
  for (const std::string& path : paths) {
    KeyOrigin o;
    if (path.rfind("meta.", 0) == 0) {  // [meta] is not merged (CH10 10.1.4)
      if (scenario.find_path(path) != nullptr) o.layer = LayerKind::SCENARIO;
    } else if (auto d = declared(path, scenario, presets)) {
      o = std::move(*d);
    } else {
      std::string rest;
      if (auto parent = parent_class(path, scenario, presets, &rest)) {
        if (auto d2 = declared("track_class." + *parent + "." + rest, scenario, presets)) o = std::move(*d2);
        o.inherited = true;
      }
    }
    p.keys_.emplace(path, std::move(o));
  }

  for (const Section s : {Section::TARGET, Section::GROUP}) {
    const auto si = static_cast<std::size_t>(s);
    const TomlValue* l3 = elements(scenario, s);
    const TomlValue* cs = elements(c, s);
    const std::size_t n = l3 != nullptr ? l3->as_array().size() : 0;
    p.fields_[si].resize(n);
    p.c_index_[si].assign(n, std::nullopt);
    if (cs == nullptr) continue;
    // Targets of C are in TargetId order: element i of the file has id i unless every target declares its id.
    bool by_id = s == Section::TARGET && n > 0;
    for (std::size_t i = 0; i < n && by_id; ++i) {
      const TomlValue& el = l3->as_array()[i];
      const TomlValue* id = el.is_table() ? el.find("id") : nullptr;
      by_id = id != nullptr && id->is_int();
    }
    for (std::size_t i = 0; i < n; ++i) {
      const std::int64_t want =
          by_id ? l3->as_array()[i].find("id")->as_int() : static_cast<std::int64_t>(i);
      for (std::size_t j = 0; j < cs->as_array().size(); ++j) {
        const TomlValue& ce = cs->as_array()[j];
        if (s == Section::TARGET) {
          const TomlValue* id = ce.is_table() ? ce.find("id") : nullptr;
          if (id == nullptr || !id->is_int() || id->as_int() != want) continue;
        } else if (j != i) {
          continue;
        }
        p.c_index_[si][i] = j;
        std::vector<std::string> fields;
        if (ce.is_table()) leaves(ce, {}, fields);
        const TomlValue& le = l3->as_array()[i];
        for (const std::string& f : fields) {
          KeyOrigin o;
          if (le.is_table() && le.find_path(f) != nullptr) o.layer = LayerKind::SCENARIO;
          p.fields_[si][i].emplace(f, std::move(o));
        }
        break;
      }
    }
  }
  return p;
}

const KeyOrigin* Provenance::of(std::string_view path) const {
  const auto it = keys_.find(path);
  return it != keys_.end() ? &it->second : nullptr;
}

const KeyOrigin* Provenance::of_element(Section s, std::size_t index, std::string_view field) const {
  const auto& f = fields_[static_cast<std::size_t>(s)];
  if (index >= f.size()) return nullptr;
  const auto it = f[index].find(field);
  return it != f[index].end() ? &it->second : nullptr;
}

std::optional<std::size_t> Provenance::resolved_index(Section s, std::size_t index) const {
  const auto& c = c_index_[static_cast<std::size_t>(s)];
  return index < c.size() ? c[index] : std::nullopt;
}

}  // namespace sim::gui::editor
