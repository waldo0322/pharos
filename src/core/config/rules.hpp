// SPDX-License-Identifier: MIT
// src/core/config/rules.hpp (sim_core). Stage-S2 rules of CH10 10.5.2 that judge the filled configuration C:
// explicit TargetIds (EQ-10-006, SCN_TARGET_ID), SCN_SPAWN_TIME, the combination rules (CFG_COMBINATION) and the
// cross-key rules of 10.5.2a (CFG_CROSS_KEY) that need no model outside this unit, and CFG_LAMBDA. The plug-in rules
// (CFG_PLUGIN, rule 11, CFG_PLUGIN_RULE) are in plugin_views.hpp; the rules whose conditions are other chapters'
// formulas are in model_rules.hpp.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "core/config/context.hpp"
#include "core/config/layers.hpp"
#include "core/config/schema.hpp"

namespace sim::core::config {

// Block size B_ID of EQ-10-006.
inline constexpr std::int64_t kTargetIdBlock = std::int64_t{1} << 16;

// EQ-10-006 second line: TargetId of member m of group g (both 0-based, file order). Assigned at S3.
constexpr std::int64_t member_target_id(std::int64_t g, std::int64_t m) noexcept { return (g + 1) * kTargetIdBlock + m; }

// EQ-10-006 first line (Algorithm 10.1 assign_explicit_target_ids): every explicit target gets target.id, its
// file index when no target declares one; all or none declare it, declared ids are distinct and below B_ID when
// the file has groups (SCN_TARGET_ID).
void assign_explicit_target_ids(serial::TomlValue& c, const Merged& d, ValidationLog& log);

// [[target]] of C in ascending TargetId, so that a file and its resolved file hash alike (CH10 10.3.6).
void sort_targets_by_id(serial::TomlValue& c);

// The source of the decision kind at position i among the entries of alg.<s>.wcet_source (CH08 8.13.2). By convention a
// missing or empty entry counts as DESIGN, in the check of alg.<s>.wcet_basis (X26) and in the manifest.
inline std::string_view wcet_source_at(std::span<const std::string> entries, std::size_t i) noexcept {
  return i < entries.size() && !entries[i].empty() ? std::string_view(entries[i]) : std::string_view("DESIGN");
}

// Inputs of the rules: C, the merged tree D (sources, declarations), U and the track classes of the run.
struct RuleInput {
  const serial::TomlValue& c;
  const Merged& d;
  const Schema& schema;
  std::span<const std::string> used;
  std::span<const std::string> classes;
};

// SCN_SPAWN_TIME, CFG_COMBINATION rules 2, 4 - 6, 8, 16, 17, 24, 25, CFG_CROSS_KEY X1 - X4, X6, X7, X9 - X15,
// X18 - X20, X22, X23, X25 - X30 and CFG_LAMBDA.
void check_global_rules(const RuleInput& in, ValidationLog& log);

// k_max,cfg of CH10 10.5.2 rule 17 (CH07 7.6.7 item 1).
std::int64_t k_max_cfg(const RuleInput& in);

}  // namespace sim::core::config
