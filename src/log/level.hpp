// SPDX-License-Identifier: MIT
// src/log/level.hpp (sim_log). INF-LOGLEVEL-v1 (CH12 12.1a): the logging.* keys, the effective level of a run, the
// file set of each level and the level filters of the record bus (events.csv rows, warning rows). truth.csv takes
// every grid time (CH12 12.1a.3).
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include <pharos/types.hpp>

#include "core/services.hpp"   // FileId
#include "log/log_api.hpp"     // LogLevel

namespace sim::log {

// logging.detail_level, an internal constant of INF-LOGLEVEL-v1 (CH12 12.1a internal constants table): the
// effective level of a detail run (12.1a.2).
inline constexpr LogLevel kDetailLevel = LogLevel::L3;

// The logging.* keys of the resolved configuration (CH12 12.1a).
struct LoggingConfig {
  LogLevel level = LogLevel::L1;                 // logging.level
  std::int64_t detail_runs_per_cell = 2;         // logging.detail_runs_per_cell, n_dr in [0, 1000000]
};

// Where a campaign run sits (CH12 12.1a.2); nullopt for a single run.
struct CampaignRunPos {
  bool stage2;                    // second-stage run (CH10 10.8): never a detail run
  std::uint32_t run_index;        // r
  std::uint32_t run_index_base;   // r0 = campaign.run_index_base (CH10 EQ-10-021)
};

// Effective level (CH12 12.1a.2): kDetailLevel (L3) for a first-stage campaign run with r - r0 < n_dr, else level.
LogLevel effective_level(const LoggingConfig& cfg, const std::optional<CampaignRunPos>& campaign) noexcept;

std::string_view level_token(LogLevel l) noexcept;                     // "L0" ... "L3"
std::optional<LogLevel> parse_level(std::string_view token) noexcept;

// The run's file set (CH12 12.1.2, 12.1a.1): gospa.csv only with evaluation.gospa.enable = ON.
struct FileSetSwitches {
  bool gospa_enable = false;   // evaluation.gospa.enable
};
bool file_in_level(core::FileId f, LogLevel level, const FileSetSwitches& sw) noexcept;

// events.csv filters (CH12 12.3.1, 12.3.2): the minimum level of an event, and of the WARNING row of a warning class
// (L3 for the high-frequency classes W-NUMBOUND, W-SAMEBIN, W-MONODOMAIN, W-BACKPRED, L1 for the others).
std::optional<LogLevel> event_min_level(std::string_view event) noexcept;
std::optional<LogLevel> warn_min_level(std::string_view w_class) noexcept;

}  // namespace sim::log
