// SPDX-License-Identifier: MIT
// src/core/rng/plugin_key.hpp (sim_base, internal). One-way key of plugin streams (CH02 EQ-02-011).
// SPEC-GAP: CH02 2.7.4 defines K_plg and says it uses the sim_base SHA-256, but names no function
// or file for it. It sits here so that the plugin random factory (sim_core RngService) and the
// tests share one implementation.
#pragma once

#include <cstdint>

namespace sim::rng {

// K_plg = LE64^-1(first 8 bytes of SHA-256("PHAROS-PLUGIN-RNG" || LE64(k))), k = purpose-6 key.
std::uint64_t plugin_stream_key(std::uint64_t k);

}  // namespace sim::rng
