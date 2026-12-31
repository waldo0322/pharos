// SPDX-License-Identifier: MIT
// src/core/config/fill.hpp (sim_core). The S2 steps of CH10 Algorithm 10.1 between merge and the rule list:
// select_variants (10.1.6), expand_class_inheritance (10.2.5), used_items U (10.1.6a, CH02 2.8.3), the track classes
// of the run (10.2.5, CH02 2.7.2 class_names) and fill (EQ-10-001: active keys, defaults, CFG_REQUIRED,
// W-CFGINACTIVE, [models] = U).
#pragma once

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "core/config/context.hpp"
#include "core/config/layers.hpp"
#include "core/config/schema.hpp"
#include "core/constants.hpp"
#include "core/registry/registry.hpp"

namespace sim::core::config {

// track_mgmt.exist.p_clamp, epsilon_p of CH07 EQ-07-045: an internal constant (CH07 7.8.4), not a configuration
// key, defined once in core/constants.hpp. Read here for the default of track_mgmt.p0 (CH07 7.7.5) and cross-key rule
// X20 (CH10 10.5.2a).
inline constexpr double kExistProbClamp = sim::constants::EXIST_P_CLAMP;

// The registry default of a GLOBAL or PLUGIN key for the merged tree: the first default_if that holds, else default;
// for track_mgmt.p0 the CH07 7.7.5 default 1 - epsilon_p. Nothing when the key has none.
std::optional<serial::TomlValue> global_default(const Element& e, const TreeContext& ctx);
// The registry default of a target or group field for one element: the first default_if that holds for the
// element (element evaluation, CH10 10.1.6a), else default. Nothing when the field has none.
std::optional<serial::TomlValue> element_default(const Element& e, const TreeContext& element_ctx);
// The registry default a group gives its members for a target field it passes and does not write (CH10 10.3.7):
// the field's default for a member of the group, with the group's other fields and the member kind
// AIRCRAFT-RANDOM. ctx is the tree-wide context.
std::optional<serial::TomlValue> member_default(const Element& target_field, const serial::TomlValue& group,
                                                const TreeContext& ctx);

// Run variant of every ACTIVE entry; declarations that name no ACTIVE item, an item of fewer than two variants, no
// variant of it or a variant without code in this build are CFG_MODEL_ID and leave the default (CH10 10.1.6).
VariantMap select_variants(const Merged& d, const registry::Registry& reg, ValidationLog& log);

// One level of track-class inheritance (CH10 10.2.5): the child gets the parent's registry class defaults, then the
// parent's declared values, then its own. The expansion removes inherit. Violations are CFG_RANGE.
void expand_class_inheritance(Merged& d, const Schema& schema, ValidationLog& log);

// U: ACTIVE entries whose result impact is not ORACLE and whose used_if holds for d, plus those in forced (the
// [models] retained after target expansion, CH10 10.1.8) whose used_if would hold with other targets or groups: only
// the atoms on policy.plugins, variants and other keys are tested. ID byte order.
std::vector<std::string> used_items(const Merged& d, const Schema& schema, const registry::Registry& reg,
                                    const VariantMap& variants, std::span<const std::string> forced);

// The run variants of U: an undeclared item whose default variant has no code in this build is CFG_MODEL_ID
// (CH10 10.1.6).
void check_used_variants(const Merged& d, const registry::Registry& reg, const VariantMap& variants,
                         std::span<const std::string> used, ValidationLog& log);

// Classes named by targets and groups, plus the track_class tables retained after expansion (10.2.5), in byte order.
std::vector<std::string> used_classes(const Merged& d, const Schema& schema, const VariantMap& variants,
                                      const serial::TomlValue* retained);

// A key is active when its used_if holds (or, without one, one of its items is in U) and its variants hold the
// run variant of the defining item (CH10 10.1.6a).
bool key_active(const Element& e, const TreeContext& ctx, std::span<const std::string> used,
                const VariantMap& variants);

// fill(L1, D) of EQ-10-001: C holds every active key of the layer files (declared value or default), [models] = the
// items of U with two or more variants at their run variants, meta = the L3 meta with the 10.2.2 defaults, kind
// SCENARIO and the program format version.
// run.master_seed and run.index are left as declared (the resolver sets M and r).
serial::TomlValue fill(const Merged& d, const Schema& schema, const registry::Registry& reg, const VariantMap& variants,
                       std::span<const std::string> used, std::span<const std::string> classes, ValidationLog& log);

// Mean RCS and life of the BLAIR-PRESET targets T1 - T6 (CH10 10.3.2): the fill defaults of rcs_mean_m2, life_us.
struct BlairDefaults {
  double rcs_mean_m2;
  std::int64_t life_us;
};
const BlairDefaults* blair_defaults(std::string_view preset) noexcept;

// Sets a value at a dotted path below a table, creating the tables on the way.
void set_path(serial::TomlValue& table, std::string_view dotted, serial::TomlValue v);

}  // namespace sim::core::config
