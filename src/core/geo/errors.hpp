// SPDX-License-Identifier: MIT
// src/core/geo/errors.hpp (sim_base, internal). The exception of the sim::geo functions (CH04 4.4.6,
// ADR-0401). Unlike the other sim_base functions, which return a status (CH02 2.4b.4), a geo function
// throws DomainError on an input outside its domain. run_one (CH02 Algorithm 2.3) and the plugin host
// turn it into RunAbort{NUM} with rule = DomainError::rule at engine.now() (CH02 2.4b.3).
#pragma once

#include <exception>

namespace sim::geo {

// Record tokens of the domain table (CH04 4.4.5, 4.7.1).
inline constexpr const char* kRuleRMin = "GEO_R_MIN";            // EQ-04-009, 014, 031, 033, 034: r < 1 m
inline constexpr const char* kRuleZenith = "GEO_ZENITH";         // EQ-04-031, 033: rho < 1e-6 r
inline constexpr const char* kRuleUvEdge = "GEO_UV_EDGE";        // EQ-04-016, 035: (1 - u^2) - v^2 < 1e-12
inline constexpr const char* kRuleEcefCore = "GEO_ECEF_CORE";    // EQ-04-004: r_V <= 0
inline constexpr const char* kRuleLlaHeight = "GEO_LLA_HEIGHT";  // EQ-04-003: h outside [-1e5, 1e8] m
inline constexpr const char* kRuleBasisPole = "GEO_BASIS_POLE";  // EQ-04-025: |k x u| < 1e-3
inline constexpr const char* kRuleHorizonH = "GEO_HORIZON_H";    // EQ-04-029: h < 0

class DomainError final : public std::exception {
 public:
  explicit DomainError(const char* rule_token) noexcept : rule(rule_token) {}
  const char* what() const noexcept override { return rule; }
  const char* rule;  // one of the kRule* tokens above (a string literal)
};

}  // namespace sim::geo
