// SPDX-License-Identifier: MIT
// src/world/scenario/s3_messages.cpp (sim_world). See s3_messages.hpp.
#include "world/scenario/s3_messages.hpp"

namespace sim::world::scenario {

namespace cfg = core::config;

void S3Log::add(cfg::Message m, Sev sev) {
  const cfg::RuleInfo* r = cfg::find_rule(m.rule);
  m.stage = cfg::Stage::kS3;
  if (sev == Sev::Error) {
    m.severity = (r != nullptr && !r->error_class.empty()) ? std::string(r->error_class) : std::string("E-CFG");
    error_ = true;
  } else {
    m.severity = (r != nullptr && !r->warning_class.empty()) ? std::string(r->warning_class) : std::string("W-CFG");
  }
  log_.add(std::move(m));
}

void S3Log::target(std::string_view rule, Sev sev, std::string_view name, TargetId id, std::int64_t t_us,
                   std::string text) {
  cfg::Message m;
  m.rule = std::string(rule);
  m.source.rank = cfg::SourceRank::kTarget;
  m.source.number = 0;
  m.source.where = "target[" + std::string(name) + "]#" + std::to_string(id) + "@" + std::to_string(t_us);
  m.target_id = static_cast<std::int64_t>(id);
  m.t_us = t_us;
  m.path = "target[" + std::string(name) + "]";
  m.text = std::move(text);
  add(std::move(m), sev);
}

void S3Log::scenario(std::string_view rule, Sev sev, std::int64_t t_us, std::string text) {
  cfg::Message m;
  m.rule = std::string(rule);
  m.source.rank = cfg::SourceRank::kScenario;
  m.source.where = scenario_rel_;
  m.source.line = 1;
  m.source.column = 1;
  m.t_us = t_us;
  m.text = std::move(text);
  add(std::move(m), sev);
}

void S3Log::group(std::string_view rule, Sev sev, std::string_view name, const serial::TomlValue& element,
                  std::string text) {
  cfg::Message m;
  m.rule = std::string(rule);
  m.source.rank = cfg::SourceRank::kScenario;
  m.source.where = scenario_rel_;
  if (element.pos().line > 0) {
    m.source.line = element.pos().line;
    m.source.column = element.pos().column;
  }
  m.path = "target_group[" + std::string(name) + "]";
  m.text = std::move(text);
  add(std::move(m), sev);
}

void S3Log::registry(std::string_view rule, std::string path, std::string text) {
  cfg::Message m;
  m.rule = std::string(rule);
  m.source = cfg::Source::registry();
  m.path = std::move(path);
  m.text = std::move(text);
  add(std::move(m), Sev::Error);
}

void S3Log::append(const S3Log& scratch) {
  for (const cfg::Message& m : scratch.log_.messages()) log_.add(m);
  if (scratch.error_) error_ = true;
}

void S3Log::findings(const target::Findings& f, std::string_view name, TargetId id, std::int64_t t_default) {
  for (const target::Finding& x : f)
    target(x.rule, x.severity == target::Severity::Error ? Sev::Error : Sev::Warning, name, id,
           x.t_us >= 0 ? x.t_us : t_default, x.message);
}

}  // namespace sim::world::scenario
