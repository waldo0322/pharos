// SPDX-License-Identifier: MIT
// src/core/config/model_rules.hpp (sim_core). Stage-S2 rules of CH10 10.5.2 whose conditions are formulas of other
// chapters: CFG_SEARCH_GRID (CH08 8.16.3), CFG_BIN_COUNT (CH03 3.6.1, CH06 EQ-06-038), the combination rule 19 (CH09
// 9.9) and the planned-work rules CFG_QRAMK (CH09 9.5.3) and combination rule 12 (CH08 8.16.3). CH02 2.1.3 keeps
// sim_core off sim_world and sim_control, so every condition is computed here from C and the registry.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "core/config/plugin_views.hpp"
#include "core/config/rules.hpp"
#include "core/registry/registry.hpp"

namespace sim::core::config {

struct ModelRuleInput {
  const RuleInput& base;
  const registry::Registry& reg;
  RegistrationTable plugins;   // for the API version of an L2 plug-in under PLANNED (rule 12)
};

void check_model_rules(const ModelRuleInput& in, ValidationLog& log);

// The test. section (CH11 11.3, e.g. test.eval.prepoint_off): test-harness switches outside the registry, which S1
// passes unchecked. With meta.purpose = TEST the merged section is copied into C; otherwise every declared leaf is
// CFG_COMBINATION rule 20.
void apply_test_section(serial::TomlValue& c, const Merged& d, ValidationLog& log);

// Bins of a dwell's gate (CH06 EQ-06-038): 2J + 1 with J = rd[h_g / dr] (GATE-RELATIVE, SNR-GAUSS), or the integers
// of [(r_hat - h_g) / dr, (r_hat + h_g) / dr] (ABS-GRID). Without a gate centre (a track gate) the ABS-GRID count is
// the largest over all centres, floor(2 h_g / dr) + 1.
std::int64_t gate_bin_count(std::string_view range_variant, double h_g_m, double dr_m, std::optional<double> r_hat_m);

}  // namespace sim::core::config
