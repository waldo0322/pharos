// SPDX-License-Identifier: MIT
// The policy screen model (CH13 13.2.3, REQ-GUI-049): three layer slots (L1 required, L2 and L3 optional) listing every
// ALG item of the embedded registry that is ACTIVE, in the plug-in registration table and takes that layer; a
// multi-layer item fills and locks all its slots and clearing it frees them; the result is policy.plugins in plug-in
// order; the policy-name preview of CH08 8.6.2; the PluginMeta table; the "add that item" fix of CFG_COMBINATION
// rule 11. Whether a combination is allowed is the validation's verdict (CFG_PLUGIN), not this model's.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/messages.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/toml_tree.hpp"
#include "gui/editor/scenario_doc.hpp"

namespace sim::gui::editor {

enum class Slot : std::uint8_t { L1 = 0, L2 = 1, L3 = 2 };

// Decision overhead is a policy key (CH01 REQ-SYS-012).
inline constexpr std::string_view kCommonPolicyModels[] = {"MDL-RRM-DECOVH-v1"};

struct SlotItem {
  std::string alg_id;
  std::string title;              // registry title
  std::uint8_t layers = 0;        // plugin::Layer bits of the registry entry
  bool extension = false;         // ALG-EXT- item (CH00 0.6.3)
};

// One row of the PluginMeta table (CH08 8.6.4 fields and the registry fields of the CH13 13.2.3 list).
struct MetaRow {
  std::string alg_id;
  std::string variant;                    // the edited [models] value, else the registry default variant
  std::string short_name;
  std::vector<std::string> layers;        // "L1", "L2", "L3"
  std::string api;                        // "<major>.<minor>"
  std::string l2_mode;                    // "KEY" / "SELECT" when the item takes L2, else ""
  std::vector<std::string> requires_may_change;  // tokens
  bool requires_from_validation = false;  // computed from resolved parameters, not the construction mask
  bool permissions_pending = false;
  std::vector<std::string> missing_permissions;  // rule 11 can name missing grants even without a resolved configuration
  struct Decision {
    std::string name;
    std::int64_t wcet_us = 0;             // construction-time value ("registry default")
  };
  std::vector<Decision> decision_kinds;
  bool decision_overhead_zero = false;    // MDL-RRM-DECOVH-v1 = ZERO: "not charged (ZERO)"
  std::vector<std::string> counters;
  std::optional<bool> uses_rng;            // absent without construction metadata
  std::vector<std::string> citations;
  std::string admission_release_rule;
  std::string basis;                      // registry basis token (SOURCE, CORRECTED, DERIVED, DESIGN); "" without entry
  std::vector<std::string> deviation;     // registry deviation PRM IDs, registry order
};

class PolicyModel {
 public:
  PolicyModel(const core::registry::Registry& reg, cfg::RegistrationTable plugins);

  // REQ-GUI-049: the items of a slot, ALG ID byte order.
  std::span<const SlotItem> items(Slot s) const noexcept { return items_[static_cast<std::size_t>(s)]; }
  const SlotItem* item(std::string_view alg_id) const;

  // The slots from a policy.plugins list (items that take no listed slot are ignored).
  void load(std::span<const std::string> plugins, const serial::TomlValue* order = nullptr);
  const serial::TomlValue* explicit_order() const { return order_ ? &*order_ : nullptr; }
  // The item in a slot; nullptr when the slot is empty (L2: host NP-EDF, L3: every confirmed track accepted).
  const SlotItem* chosen(Slot s) const;
  // The slot is filled by an item that takes more than one layer (13.2.3: it locks them).
  bool locked(Slot s) const;
  // Chooses an item of the slot's list: it fills every slot it takes; items it displaces are cleared from all
  // their slots. False when the item is not in the list of s.
  bool choose(Slot s, std::string_view alg_id);
  // Clears the slot and every other slot of the same item.
  void clear(Slot s);
  // policy.plugins in plug-in order (lowest layer, CH08 8.6.2), each item once.
  std::vector<std::string> plugins() const;
  // CH08 8.6.2 policy name of the slots.
  std::string policy_name() const;
  // The short name of an item: PluginMeta::short_name of a factory object, else the name part of the ALG ID.
  std::string short_name(std::string_view alg_id) const;

  // The PluginMeta row of an item. With a resolved configuration c, compute the permissions from its run classes
  // and parameters (Algorithm 2.6). A failed inspection leaves only the registration and registry fields.
  std::optional<MetaRow> meta_row(std::string_view alg_id, const ScenarioDoc& doc, const serial::TomlValue* c,
                                  const cfg::Schema& schema, std::span<const std::string> classes) const;

 private:
  const core::registry::Registry* reg_;
  cfg::RegistrationTable plugins_;
  std::array<std::vector<SlotItem>, 3> items_;
  std::array<std::string, 3> chosen_;
  std::optional<serial::TomlValue> order_;
};

// A single assignment shared by validation, launch and scenario copies.
serial::TomlValue policy_values(std::span<const std::string> components, const serial::TomlValue* order);

// Writes the slots to the document (13.2.3: the selections go to policy.plugins).
EditResult write_policy(ScenarioDoc& doc, const PolicyModel& m);

// MayChange tokens of a mask (CH08 8.6.3 order: K, SHED, REJECT).
std::vector<std::string> may_change_tokens(plugin::MayChangeMask m);

// CFG_COMBINATION rule 11 (13.2.3 "Add missing permissions"): the tokens to add to radar_control.policy_may_change
// for this message, read from <tokens> of its text "<id> requires <tokens>, which radar_control.policy_may_change does
// not allow"; nullopt when the message is not rule 11.
std::optional<std::vector<std::string>> missing_may_change(const cfg::Message& m);
// Applies the fix: radar_control.policy_may_change = the validated list (the message value) plus the tokens.
EditResult add_may_change(ScenarioDoc& doc, const cfg::Message& m);

}  // namespace sim::gui::editor
