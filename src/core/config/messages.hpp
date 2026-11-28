// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/config/messages.hpp (sim_core). Validation messages of the configuration resolution (CH10 10.5):
// the rule catalog of 10.5.2 (token -> class), the message record with the sort key of 10.5.1, the line form of
// 10.5.3 and the list that every stage S0 - S3 appends to (core::ValidationLog, CH02 2.4.5).
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sim::core::config {

// Stages of CH10 10.1.5. kCampaign is the "campaign-wide" stage of 10.5.2 (after the S2 of every cell, 10.8.6).
enum class Stage : std::uint8_t { kS0 = 0, kS1 = 1, kS2 = 2, kS3 = 3, kCampaign = 4 };

// Source ranks of CH10 10.5.1.
enum class SourceRank : std::uint8_t {
  kPreset = 0,        // number = position in meta.presets (0-based)
  kScenario = 1,
  kCampaignFile = 2,
  kCampaignCell = 3,  // number = cell number
  kCli = 4,           // number = q of the q-th --set (1-based)
  kRegistry = 5,
  kTarget = 6,
};

// <source> of CH10 10.5.3: where the value was set last.
struct Source {
  SourceRank rank = SourceRank::kRegistry;
  std::int64_t number = 0;
  std::string where = "registry";  // file: relative path or "<unsaved>"; "--set#<q>", "campaign:c<cell>",
                                   // "registry", "target[<name>]#<TargetId>@<t_us>"
  std::int64_t line = -1;          // -1: none (10.5.1)
  std::int64_t column = -1;        // UTF-8 byte column of the first byte of the key
  // "<where>:<line>:<col>" for files with a position, else <where>.
  std::string text() const;

  static Source registry() { return {}; }
  static Source cli(std::int64_t q);
  static Source campaign_cell(std::int64_t cell);
};

// Error and warning classes of one rule token (CH10 10.5.2). A token with both is an error by default and a
// warning in the mode the table names (CFG_UNKNOWN_KEY with --allow-unknown-keys, CFG_PLUGIN_RULE for warnings
// of validate_of).
struct RuleInfo {
  std::string_view token;
  std::string_view error_class;    // "E-CFG" or empty
  std::string_view warning_class;  // "W-<category>" or empty
};

// Every token of the 10.5.2 table, in table order.
std::span<const RuleInfo> rule_catalog() noexcept;
const RuleInfo* find_rule(std::string_view token) noexcept;

struct Message {
  Stage stage = Stage::kS2;
  std::string severity;  // "E-CFG" or "W-<category>"
  std::string rule;
  Source source;
  std::int64_t target_id = -1;
  std::int64_t t_us = -1;
  std::string path = "-";   // configuration path (10.1.3)
  std::string value = "-";  // canonical TOML text of the value (10.1.8), "-" without a value
  std::string text;         // English sentence of the rule

  bool error() const noexcept { return severity == "E-CFG"; }
  // "<class> <rule> <source> <path> = <value>: <text>" (10.5.3).
  std::string line() const;
};

// The message list of one resolution (CH02 2.4.5 core::ValidationLog).
class ValidationLog {
 public:
  // E-CFG message of a rule that has an error class.
  void error(Stage stage, std::string_view rule, Source source, std::string path, std::string value, std::string text);
  // W-* message of a rule that has a warning class.
  void warning(Stage stage, std::string_view rule, Source source, std::string path, std::string value,
               std::string text);
  void add(Message m);

  // Stable sort by the key of 10.5.1 (stage, source rank, source number, line, column, rule token, TargetId,
  // time, path bytes).
  void sort();
  bool has_error() const noexcept;
  bool has_error(Stage stage) const noexcept;
  // Removes the messages of a stage (messages queued for a stage that does not run, 10.1.5).
  void drop_stage(Stage stage);
  std::span<const Message> messages() const noexcept { return messages_; }
  std::size_t count(std::string_view rule) const noexcept;

 private:
  std::vector<Message> messages_;
};

}  // namespace sim::core::config
