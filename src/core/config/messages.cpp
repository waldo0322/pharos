// SPDX-License-Identifier: MIT
// src/core/config/messages.cpp (sim_core). See messages.hpp.
#include "core/config/messages.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

namespace sim::core::config {
namespace {

// CH10 10.5.2, table order.
constexpr RuleInfo kRules[] = {
    {"CFG_TOML_SYNTAX", "E-CFG", ""},
    {"CFG_BOM", "E-CFG", ""},
    {"CFG_FORBIDDEN_TYPE", "E-CFG", ""},
    {"CFG_FILE_KIND", "E-CFG", ""},
    {"CFG_FORMAT_VERSION", "E-CFG", ""},
    {"CFG_UNKNOWN_KEY", "E-CFG", "W-CFGUNKNOWN"},
    {"CFG_TYPE", "E-CFG", ""},
    {"CFG_ENUM", "E-CFG", ""},
    {"CFG_RANGE", "E-CFG", ""},
    {"CFG_SECTION_NOT_ALLOWED", "E-CFG", ""},
    {"CFG_PRESET_NOT_FOUND", "E-CFG", ""},
    {"CFG_PRESET_AMBIGUOUS", "E-CFG", ""},
    {"CFG_PATH", "E-CFG", ""},
    {"CFG_REQUIRED", "E-CFG", ""},
    {"CFG_INACTIVE_KEY", "", "W-CFGINACTIVE"},
    {"CFG_MODEL_ID", "E-CFG", ""},
    {"CFG_PLUGIN", "E-CFG", ""},
    {"CFG_COMBINATION", "E-CFG", ""},
    {"CFG_CROSS_KEY", "E-CFG", ""},
    {"CFG_REVISIT_MIN", "E-CFG", ""},
    {"CFG_SEARCH_GRID", "E-CFG", ""},
    {"CFG_BIN_COUNT", "E-CFG", ""},
    {"CFG_LAMBDA", "", "W-LAMBDA"},
    {"CFG_QRAMK", "", "W-QRAMK"},
    {"CFG_RUNS", "", "W-RUNS"},
    {"CFG_PLUGIN_RULE", "E-CFG", "W-PLGRULE"},
    {"CFG_CAMPAIGN", "E-CFG", ""},
    {"CFG_FAIRNESS", "E-CFG", ""},
    {"CFG_CAMPDUP", "", "W-CAMPDUP"},
    {"CFG_CAMPAIGN_CONFLICT", "E-CFG", ""},
    {"SCN_NO_TARGET", "E-CFG", ""},
    {"SCN_TARGET_FIELD", "E-CFG", ""},
    {"SCN_TARGET_NAME", "E-CFG", ""},
    {"SCN_TARGET_ID", "E-CFG", ""},
    {"SCN_TRACK_CLASS", "E-CFG", ""},
    {"SCN_SPAWN_TIME", "E-CFG", ""},
    {"SCN_MACRO", "E-CFG", ""},
    {"SCN_TEMPLATE", "E-CFG", ""},
    {"SCN_GEN_PARAM", "E-CFG", ""},
    {"SCN_ALT_NEG", "E-CFG", ""},
    {"SCN_AIRCRAFT_DOMAIN", "E-CFG", ""},
    {"SCN_SPAWN_COVERAGE", "E-CFG", "W-SPAWNOUT"},
    {"SCN_NEVER_COVERED", "E-CFG", ""},
    {"SCN_REDRAW_LIMIT", "E-CFG", ""},
    {"SCN_MINSEP", "", "W-MINSEP"},
    {"SCN_AIRLIM", "", "W-AIRLIM"},
    {"SCN_NOCUE", "", "W-NOCUE"},
    {"SCN_CUECLAMP", "", "W-CUECLAMP"},
    {"SCN_BLAIRGEO", "", "W-BLAIRGEO"},
    {"SCN_HIGHLOAD", "", "W-HIGHLOAD"},
};

auto sort_key(const Message& m) {
  return std::make_tuple(static_cast<int>(m.stage), static_cast<int>(m.source.rank), m.source.number, m.source.line,
                         m.source.column, std::string_view(m.rule), m.target_id, m.t_us, std::string_view(m.path));
}

}  // namespace

std::string Source::text() const {
  if (line < 0) return where;
  return where + ":" + std::to_string(line) + ":" + std::to_string(column < 0 ? 0 : column);
}

Source Source::cli(std::int64_t q) {
  Source s;
  s.rank = SourceRank::kCli;
  s.number = q;
  s.where = "--set#" + std::to_string(q);
  return s;
}

Source Source::campaign_cell(std::int64_t cell) {
  Source s;
  s.rank = SourceRank::kCampaignCell;
  s.number = cell;
  s.where = "campaign:c" + std::to_string(cell);
  return s;
}

std::span<const RuleInfo> rule_catalog() noexcept { return kRules; }

const RuleInfo* find_rule(std::string_view token) noexcept {
  for (const RuleInfo& r : kRules) {
    if (r.token == token) return &r;
  }
  return nullptr;
}

std::string Message::line() const {
  std::string s;
  s.reserve(64 + path.size() + value.size() + text.size());
  s.append(severity).append(" ").append(rule).append(" ").append(source.text()).append(" ");
  s.append(path).append(" = ").append(value).append(": ").append(text);
  return s;
}

void ValidationLog::error(Stage stage, std::string_view rule, Source source, std::string path, std::string value,
                          std::string text) {
  const RuleInfo* r = find_rule(rule);
  Message m;
  m.stage = stage;
  m.severity = (r != nullptr && !r->error_class.empty()) ? std::string(r->error_class) : std::string("E-CFG");
  m.rule = std::string(rule);
  m.source = std::move(source);
  m.path = std::move(path);
  m.value = std::move(value);
  m.text = std::move(text);
  messages_.push_back(std::move(m));
}

void ValidationLog::warning(Stage stage, std::string_view rule, Source source, std::string path, std::string value,
                            std::string text) {
  const RuleInfo* r = find_rule(rule);
  Message m;
  m.stage = stage;
  m.severity = (r != nullptr && !r->warning_class.empty()) ? std::string(r->warning_class) : std::string("W-CFG");
  m.rule = std::string(rule);
  m.source = std::move(source);
  m.path = std::move(path);
  m.value = std::move(value);
  m.text = std::move(text);
  messages_.push_back(std::move(m));
}

void ValidationLog::add(Message m) { messages_.push_back(std::move(m)); }

void ValidationLog::sort() {
  std::stable_sort(messages_.begin(), messages_.end(),
                   [](const Message& a, const Message& b) { return sort_key(a) < sort_key(b); });
}

bool ValidationLog::has_error() const noexcept {
  return std::any_of(messages_.begin(), messages_.end(), [](const Message& m) { return m.error(); });
}

bool ValidationLog::has_error(Stage stage) const noexcept {
  return std::any_of(messages_.begin(), messages_.end(),
                     [stage](const Message& m) { return m.stage == stage && m.error(); });
}

void ValidationLog::drop_stage(Stage stage) {
  std::erase_if(messages_, [stage](const Message& m) { return m.stage == stage; });
}

std::size_t ValidationLog::count(std::string_view rule) const noexcept {
  return static_cast<std::size_t>(
      std::count_if(messages_.begin(), messages_.end(), [rule](const Message& m) { return m.rule == rule; }));
}

}  // namespace sim::core::config
