// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/ids.hpp (sim_world). The only declaration of TargetId (CH02 2.3.1, 2.4.2; CH05 5.1.1).
// The SPDX identifier occupies line 1. The firewall guard (CH02 2.3.1) follows it immediately.

#include <cstdint>

namespace sim::world {

using TargetId = std::uint32_t;                     // CH02 2.4a; assigned by CH10 EQ-10-006, not necessarily contiguous
inline constexpr TargetId kNoTarget = 0xFFFFFFFFu;  // provenance NONE (CH12 12.8.3)

enum class TargetClass : std::uint8_t { AIRCRAFT = 1 };  // CH05 5.1.1; = CH12 12.8.2 target_class code

enum class TruthEndReason : std::uint8_t { DECLARED_END = 1 };  // = CH12 12.8.2 truth_end_reason 1

}  // namespace sim::world
