// SPDX-License-Identifier: MIT
// The layer that set each resolved value (CH13 13.2.1 key rows: "the resolved value and the layer that decided it",
// registry, preset:<name> or scenario), from the layers of CH10 EQ-10-001 that the validation read.
//
// SPEC-GAP: the resolver result does not carry the per-key layer yet. The validation worker recomputes it
// from C and the layer trees with the merge rule of EQ-10-001 (a later layer replaces an earlier one, tables merge key
// by key, arrays replace whole, [meta] comes from the scenario file only, targets and groups from the scenario file
// only). Class keys a child received through track_class.<c>.inherit (CH10 10.2.5) carry the parent's layer and the
// "inherited" mark.
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/toml_tree.hpp"
#include "gui/editor/scenario_doc.hpp"

namespace sim::gui::editor {

enum class LayerKind : std::uint8_t { REGISTRY, PRESET, SCENARIO };

struct KeyOrigin {
  LayerKind layer = LayerKind::REGISTRY;
  std::string preset;      // PRESET: the preset name
  bool inherited = false;  // a class key received from the parent class (13.2.2 "inherited" mark)
  // "registry", "preset:<name>" or "scenario" (13.2.1; tokens, not translated).
  std::string tag() const;
};

struct PresetLayer {
  std::string name;
  serial::TomlValue tree;
};

class Provenance {
 public:
  // c: the resolved configuration C; scenario: the layer L3 that was validated; presets: the preset trees read, in
  // meta.presets order.
  static Provenance compute(const serial::TomlValue& c, const serial::TomlValue& scenario,
                            std::span<const PresetLayer> presets);

  // A key outside the arrays of tables, by its dotted path ("radar.dwell_time_us", "track_class.aircraft.dwells").
  const KeyOrigin* of(std::string_view path) const;
  // A field of element `index` (file order of the scenario layer) of a section.
  const KeyOrigin* of_element(Section s, std::size_t index, std::string_view field) const;
  // The element of C that element `index` of the scenario layer became (targets are sorted by TargetId in C).
  std::optional<std::size_t> resolved_index(Section s, std::size_t index) const;
  std::size_t size() const noexcept { return keys_.size(); }

 private:
  std::map<std::string, KeyOrigin, std::less<>> keys_;
  std::vector<std::map<std::string, KeyOrigin, std::less<>>> fields_[2];
  std::vector<std::optional<std::size_t>> c_index_[2];
};

}  // namespace sim::gui::editor
