// SPDX-License-Identifier: MIT
// src/core/rng/plugin_key.hpp (sim_base, internal). One-way key of plugin streams (CH02 EQ-02-011).
// RngService and the tests share this implementation of the plug-in key derivation.
#pragma once

#include <cstdint>

namespace sim::rng {

// K_plg = LE64^-1(first 8 bytes of SHA-256("PHAROS-PLUGIN-RNG" || LE64(k))), k = purpose-6 key.
std::uint64_t plugin_stream_key(std::uint64_t k);

}  // namespace sim::rng
