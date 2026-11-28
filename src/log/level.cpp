// SPDX-License-Identifier: MIT
// src/log/level.cpp (sim_log). INF-LOGLEVEL-v1 tables (CH12 12.1a).
#include "log/level.hpp"

#include <algorithm>

#include "core/records/log_codes.hpp"
#include "core/records/log_schema.hpp"

namespace sim::log {

namespace rec = core::records;

LogLevel effective_level(const LoggingConfig& cfg, const std::optional<CampaignRunPos>& campaign) noexcept {
  if (!campaign || campaign->stage2) return cfg.level;
  // r >= r0 for every planned run (CH10 EQ-10-021); the difference is taken in 64 bits.
  const std::int64_t offset = std::int64_t{campaign->run_index} - std::int64_t{campaign->run_index_base};
  if (offset >= 0 && offset < cfg.detail_runs_per_cell) return std::max(cfg.level, kDetailLevel);
  return cfg.level;
}

std::string_view level_token(LogLevel l) noexcept {
  switch (l) {
    case LogLevel::L0: return "L0";
    case LogLevel::L1: return "L1";
    case LogLevel::L2: return "L2";
    case LogLevel::L3: return "L3";
  }
  return "L1";
}

std::optional<LogLevel> parse_level(std::string_view token) noexcept {
  for (LogLevel l : {LogLevel::L0, LogLevel::L1, LogLevel::L2, LogLevel::L3}) {
    if (level_token(l) == token) return l;
  }
  return std::nullopt;
}

bool file_in_level(core::FileId f, LogLevel level, const FileSetSwitches& sw) noexcept {
  const rec::FileSchema* s = rec::log_schema(f);
  if (s == nullptr) return false;
  if (f == core::file_id::kGospa && !sw.gospa_enable) return false;
  return s->min_level <= static_cast<std::uint8_t>(level);
}

std::optional<LogLevel> event_min_level(std::string_view event) noexcept {
  const std::optional<rec::Event> e = rec::find_event(event);
  if (!e) return std::nullopt;
  return static_cast<LogLevel>(rec::event_info(*e).min_level);
}

std::optional<LogLevel> warn_min_level(std::string_view w_class) noexcept {
  const std::optional<std::size_t> i = rec::find_warn_class(w_class);
  if (!i) return std::nullopt;
  return static_cast<LogLevel>(rec::kWarnClasses[*i].min_level);
}

}  // namespace sim::log
