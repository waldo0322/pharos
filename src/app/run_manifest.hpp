// SPDX-License-Identifier: MIT
// src/app/run_manifest.hpp (sim_app). What run_one records for manifest.json (CH02 Algorithm 2.8): one member group
// of log::ManifestInputs per stage, each filled as soon as its inputs exist, and the manifest and model-card writers
// that the record bus calls in FINALIZE (CH12 Algorithm 12.1).
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "app/run.hpp"
#include "app/shared_data.hpp"
#include "core/config/messages.hpp"
#include "core/config/resolve.hpp"
#include "core/services.hpp"
#include "log/envelope.hpp"
#include "log/log_sink.hpp"
#include "log/manifest_inputs.hpp"
#include "world/scenario/scenario.hpp"

namespace sim::app {

class RunContext;

class RunManifest {
 public:
  // Constants of the executable, the registry and the run environment at the start (wall clock, CPU, MXCSR).
  RunManifest(const RunSpec& spec, const SharedData& shared);
  RunManifest(const RunManifest&) = delete;
  RunManifest& operator=(const RunManifest&) = delete;

  [[nodiscard]] log::ManifestInputs& inputs() noexcept { return in_; }

  // run.*: known when the run folder path is formed.
  void set_identity(std::string scenario_id, std::int64_t master_seed, std::uint32_t run_index, std::string run_id);
  // validation[]: the S0 - S3 messages so far, in message order (replaces the earlier list).
  void set_validation(std::span<const core::config::Message> messages);
  // After S2: config.resolved and its hashes, config.files, flags, log settings, logmeta, models[].
  void set_resolved(const core::config::ResolvedConfig& c);
  // flags.*: again after stage S3 added its experimental marks to C (world::scenario::add_scenario_marks).
  void set_flags(const core::config::ResolvedConfig& c);
  // config.files: a file run_one wrote into the run folder (the two resolved files), by its name and bytes.
  void add_written_file(std::string_view name, std::string_view bytes);
  // After S3: config.hash_scenario, scenario.load, scenario.groups.
  void set_scenario(const world::scenario::ResolvedScenario& s);
  // Right after S2 (CH12 12.7.5): run.policy_name (CH08 8.6.2) and tables.eta_k from C, so that a run that stage S3
  // rejects keeps them. The plug-in host and the resource manager form the same name and table from the same inputs.
  void set_run_tables(const core::config::ResolvedConfig& c);
  // At FINAL: plugins[] from the metadata copies of the plug-ins whose init returned and passed the checks of CH08
  // 8.6.5 (CH12 12.7.5), also when a later plug-in stopped the run in init (PluginHost::initialized_count).
  void set_plugins(const RunContext& rc, const core::config::ResolvedConfig& c);
  // flags.exploratory_reasons of CH12 Algorithm 12.3 over the groups recorded so far, as FINALIZE derives them; at
  // the run start after the S3 marks (set_flags) they are the reasons of the run's manifest (CH13 13.2.0 indicator).
  [[nodiscard]] std::vector<std::string> exploratory_reasons(log::LogLevel level);
  // At FINAL: rng.draws from the run ledger.
  void set_rng(const RunContext& rc);

  // The consumer to attach to the bus (ILogSink::attach): it feeds the truth envelope of the manifest from the
  // truth.csv rows and passes every call on to `next` (the GUI tap) when there is one.
  [[nodiscard]] core::IRecordSink* tap(core::IRecordSink* next);

  [[nodiscard]] log::ManifestWriter manifest_writer() const;
  [[nodiscard]] log::ModelCardWriter model_card_writer() const;

 private:
  const SharedData& shared_;
  log::ManifestInputs in_;
  std::optional<log::EnvelopeTap> tap_;
  std::chrono::steady_clock::time_point wall_start_;
};

}  // namespace sim::app
