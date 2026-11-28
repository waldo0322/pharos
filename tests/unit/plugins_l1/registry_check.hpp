// SPDX-License-Identifier: MIT
// Test support of the unit "policies_l1": the start self-check of CH02 2.7a.2 (conditions 2 - 7) for one plug-in
// against the embedded registry, the parameter set of the registry defaults (CH02 2.7a.2 condition 6), which the
// tests also use as the stage-S2 filled ParamSet of a run with default parameters, the citation keys of CH08 8.6.4
// and the registry classes of an entry's variants, keys and enumeration values.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/plugin_views.hpp"
#include "core/registry/registry.hpp"

namespace l1test {

// The embedded registry of this test program (loaded once per call; REQUIREs success).
const sim::core::registry::Registry& registry();

// CH08 8.6.4 ParamDecl canonical form of the registry parameters of entry id, in the order of CH08 8.6.4: one
// "key|type|unit|default_value|range|scope" line per parameter.
std::vector<std::string> canonical_params(std::string_view alg_id);
// The same lines for the metadata of a plug-in.
std::vector<std::string> meta_params(const sim::plugin::PluginMeta& m);

// ConfigParamSet of the unconditional registry defaults of entry id (keys without a default are absent).
std::shared_ptr<sim::core::config::ConfigParamSet> default_params(std::string_view alg_id);

// CH02 2.7a.2 conditions 2 - 7 for a plug-in object made by reg (init not called). Empty when all hold, else one line
// per violation.
std::vector<std::string> self_check(const sim::plugin::detail::Registration& reg);

// CH08 8.6.4 PluginMeta::citations of entry id: the part of each registry citation before the first comma, registry
// order, each key once.
std::vector<std::string> canonical_citations(std::string_view alg_id);
std::vector<std::string> meta_citations(const sim::plugin::PluginMeta& m);

// The registry classes of entry id that are not STANDARD (CH00 0.6.3, CH10 10.1.7), sorted: "variant <name> <class>"
// for a variant, "<key> <class>" for a key, "<key>=<value> <class>" for an enumeration value.
std::vector<std::string> non_standard_classes(std::string_view alg_id);

}  // namespace l1test
