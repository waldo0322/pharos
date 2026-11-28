// SPDX-License-Identifier: MIT
// src/log/manifest_models.hpp (sim_log). The manifest groups that come from the registry, the resolved
// configuration and the plug-in metadata (CH12 12.7.1, 12.7.2; CH02 Algorithm 2.8): models[] (one element per item
// of U, with deviations_run by appendix E Algorithm E.2), plugins[]
// (the PluginMeta copy after init), the registry constants, validation[] from the S0 - S3 messages, and the
// configuration group of a resolved run (config.resolved and its hashes, log settings, logmeta, flags).
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/messages.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/json.hpp"
#include "log/manifest_inputs.hpp"

namespace sim::log {

// Appendix E Algorithm E.2 (EQ-E-015): item ID -> PRM IDs that apply to the run, for every item of used (ID ->
// run variant). deviations: J of registry/deviations.toml (null: no such file, nothing applies). resolved: J(C)
// (config.resolved); a "models.<ID>" key reads the run variant from it.
std::vector<std::pair<std::string, std::vector<std::string>>> run_prm(
    const serial::Value& deviations, std::span<const std::pair<std::string, std::string>> used,
    const serial::Value& resolved);
// The ACTIVE PRMs with models = [], ascending number (registry.deviations_doc).
std::vector<std::string> document_prms(const serial::Value& deviations);
// J of the embedded registry/deviations.toml, or null when the registry has none.
const serial::Value* deviations_document(const core::registry::Registry& reg);

// registry.* from the embedded registry (registry_blob.cpp, CH02 Algorithm 2.7).
RegistryInfo embedded_registry_info(const core::registry::Registry& reg);

// models[] for a resolved run (CH12 12.7.2). params: the registry parameters that the item defines (item[0]) and C
// holds, class placeholders expanded over the classes of the run, element fields left out; params_changed: those
// whose value differs from the default the registry gives for that key in this run (keys without default,
// run.master_seed and run.index left out); card_params: the card = true keys among params; class: the class of the run
// variant; experimental_values, validation_values: "<key>=<VALUE>" of the enumeration values of params whose class is
// EXPERIMENTAL or VALIDATION; reference_changed: the keys of params_changed of layer REFERENCE, without the keys of
// those two lists.
std::vector<ModelRecord> build_models(const core::registry::Registry& reg, const core::config::ResolvedConfig& rc,
                                      const core::config::Schema& schema,
                                      const serial::Value& resolved_json);

// plugins[] element from the metadata copy and the plug-in's wcet_source / wcet_basis arrays (CH08 8.13.2, same
// order as decision_kinds; missing elements read as MEASURED and "").
PluginRecord plugin_record(std::int64_t index, const plugin::PluginMeta& meta,
                           std::span<const std::string> wcet_source, std::span<const std::string> wcet_basis);
// alg.<s>.wcet_source and alg.<s>.wcet_basis of C for an ALG ID (empty when C holds neither).
std::vector<std::string> wcet_strings(const core::config::ResolvedConfig& rc, std::string_view alg_id,
                                      std::string_view name);

// validation[] from the S0 - S3 messages (CH10 10.5.3 lines, message order).
std::vector<ValidationRecord> validation_records(std::span<const core::config::Message> messages);

// The group known right after S2: config.resolved = J(config.resolved.toml tree), config.hash (EQ-02-002),
// config.hash_result_keys (EQ-12-013), config.hash_cell (H_cfg), T_end, logmeta.tracker_modes (MDL-TRK-IMM-v1 run
// variant) and models[]. policy_name and eta_k are left to the caller (plug-in host, shared tables), who must set them
// right after S2 as well (CH12 12.7.5): otherwise a run rejected at S3 or stopped before its run context exists writes
// run.policy_name NONE and empty tables although C is known.
ResolvedInputs resolved_inputs(const core::config::ResolvedConfig& rc, const core::config::Schema& schema,
                               const core::registry::Registry& reg, std::string_view spec_version);
// flags.oracle and flags.plugin_lenient of C, and flags.experimental_marks and flags.reference_marks from the
// resolver's exploratory marks (ResolvedConfig::exploratory, CH10 10.1.6; CH12 12.7.1): the experimental marks the
// resolver keeps for the manifest, and the REFERENCE_CHANGED causes on scenario element fields ([[target]],
// [[target_group]]; models[].params holds no element field, CH12 12.7.2), both with element fields written as key
// paths (target[r1].kind=X -> target.kind=X).
void set_config_flags(Flags& f, const core::config::ResolvedConfig& rc);
// An element field path of the resolver's messages (target[<name>].<field>, CH10 10.5.3) as a key path
// (target.<field>); other paths unchanged.
std::string key_path_of(std::string_view selector_path);
// logmeta.tracker_modes of an MDL-TRK-IMM-v1 variant: the mode names in the order of the variant name ("CV-CT-CA").
std::vector<std::string> tracker_modes_of(std::string_view imm_variant);

}  // namespace sim::log
