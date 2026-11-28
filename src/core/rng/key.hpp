// SPDX-License-Identifier: MIT
// src/core/rng/key.hpp (sim_base, internal). INF-RNG-v1 key derivation (CH03 3.5.1, 3.6.1).
// Plugin sources never include this header (CH02 2.7.3).
#pragma once

#include <cstdint>

namespace sim::rng {

// Purpose codes of CH03 3.6.1. Values are fixed; new purposes get new numbers only. Code 7 is unused and never
// reused. FalseAlarm (8) is the experimental part of INF-RNG-v1: only MDL-RAD-FA-v1:ON uses it.
enum class Purpose : std::uint64_t {
  Scenario = 1, Trajectory = 2, Rcs = 3, RxNoise = 4, Phase = 5,
  Plugin = 6, FalseAlarm = 8, Cue = 9, Eval = 10, Test = 99 };

inline constexpr std::uint64_t kGamma = 0x9E3779B97F4A7C15ull;  // SplitMix64 increment (EQ-03-013)

// Run column value reserved for campaign-level EVAL streams (CH03 3.5, 3.6.1).
inline constexpr std::uint64_t kCampaignRun = 0xFFFFFFFFFFFFFFFFull;

// EQ-03-011. Defined here (not only declared as in CH03 3.5.1) so that Stream::next inlines it;
// /GL is forbidden (CH02 2.10.5), so a definition in key.cpp would cost a call per draw.
constexpr std::uint64_t mix64(std::uint64_t z) noexcept {
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31);
}

std::uint64_t derive_key(std::uint64_t master, std::uint64_t run, Purpose p,
                         std::uint64_t entity, std::uint64_t index);        // EQ-03-012

// EQ-03-019: index of an RX-NOISE stream, 2^16 i + b with i < 2^8 (dwell in the look) and b < 2^16 (bin).
// SPEC-GAP: the spec gives the formula, not a function. The ranges are not checked here: an argument
// outside them silently gives the key of another (dwell, bin) pair (a REQ-EXE-017 collision), so the
// caller guarantees them (bin count checked at validation, E-CFG; at most five dwells per look).
constexpr std::uint64_t rx_noise_index(std::uint64_t dwell_in_look, std::uint64_t bin) noexcept {
  return (dwell_in_look << 16) + bin;
}

}  // namespace sim::rng
