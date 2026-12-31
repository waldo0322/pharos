// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/records/stream_id.hpp (sim_core, internal). The five hash streams of INF-HASH-v2 in the
// CH03 3.8.1 order. The declaration is the one of CH02 2.4.4.
// The record hasher and IRecordSink share this enumeration without a dependency on the plug-in API.
#pragma once

#include <cstddef>
#include <cstdint>

namespace sim::core {

enum class StreamId : std::uint8_t { TRUTH = 0, TIMELINE = 1, MEAS = 2, TRACK = 3, EVAL = 4 };  // CH03 3.8.1 order

inline constexpr std::size_t kStreamCount = 5;

constexpr std::size_t stream_index(StreamId s) noexcept { return static_cast<std::size_t>(s); }

}  // namespace sim::core
