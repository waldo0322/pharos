// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/s3_messages.hpp (sim_world). Messages of stage S3 in the 10.5.3 line form with the source
// attribution of CH10 10.5.3: a check on one resolved target (explicit or generated) has the target source
// "target[<name>]#<TargetId>@<t_us>" (rank 6) and path target[<name>]; <t_us> is the first violation time where
// the rule has one, else spawn_us. Whole-scenario checks use the scenario file at 1:1 with path "-"; a check on a
// group element uses the scenario file at the element's position and path target_group[<name>].

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "core/config/messages.hpp"
#include "core/serial/toml_tree.hpp"
#include "world/ids.hpp"
#include "world/target/findings.hpp"

namespace sim::world::scenario {

enum class Sev : std::uint8_t { Error = 0, Warning = 1 };

class S3Log {
 public:
  S3Log(core::config::ValidationLog& log, std::string scenario_rel) : log_(log), scenario_rel_(std::move(scenario_rel)) {}

  void target(std::string_view rule, Sev sev, std::string_view name, TargetId id, std::int64_t t_us, std::string text);
  void scenario(std::string_view rule, Sev sev, std::int64_t t_us, std::string text);
  void group(std::string_view rule, Sev sev, std::string_view name, const serial::TomlValue& element, std::string text);
  // The value-free registry form (CFG_MODEL_ID for an item without code reached at S3).
  void registry(std::string_view rule, std::string path, std::string text);
  // Copies model findings (CH05 5.10) as target messages; findings without a time use t_default.
  void findings(const target::Findings& f, std::string_view name, TargetId id, std::int64_t t_default);
  // Moves the messages of a scratch log (one generator attempt) into this log.
  void append(const S3Log& scratch);

  bool error() const noexcept { return error_; }
  const std::string& scenario_rel() const noexcept { return scenario_rel_; }

 private:
  void add(core::config::Message m, Sev sev);
  core::config::ValidationLog& log_;
  std::string scenario_rel_;
  bool error_ = false;
};

}  // namespace sim::world::scenario
