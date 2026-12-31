// SPDX-License-Identifier: MIT
// src/app/run_manifest.cpp (sim_app). See run_manifest.hpp. The manifest object itself, its status rules and its
// schema check are the manifest builder's (log/manifest.hpp); this file only records the inputs of CH02
// Algorithm 2.8 at the stages of Algorithm 2.3.
#include "app/run_manifest.hpp"

#include <array>
#include <optional>
#include <stdexcept>
#include <utility>

#include <pharos/plugin_api.hpp>

#include "app/bindings/model_bindings.hpp"
#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "app/run_context.hpp"
#include "app/unit_config.hpp"
#include "control/policy_name.hpp"
#include "control/rrm/threshold.hpp"
#include "core/config/rules.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "generated/build_info.hpp"
#include "log/manifest.hpp"
#include "log/manifest_models.hpp"
#include "core/config/writer.hpp"
#include "log/model_card.hpp"

namespace sim::app {

namespace {

namespace ph = control::plugin_host;

log::RunMode mode_of(RunMode m) noexcept {
  switch (m) {
    case RunMode::GUI: return log::RunMode::GUI;
    case RunMode::RUN: return log::RunMode::RUN;
    case RunMode::CAMPAIGN: return log::RunMode::CAMPAIGN;
  }
  return log::RunMode::RUN;
}

// plugins[] element from the host's metadata copy taken after init (CH08 8.6.5).
log::PluginRecord plugin_record(std::int64_t index, const ph::MetaCopy& meta, const std::vector<std::string>& wcet_source,
                                const std::vector<std::string>& wcet_basis) {
  log::PluginRecord p;
  p.index = index;
  p.alg_id = meta.alg_id;
  p.variant = meta.variant;
  p.short_name = meta.short_name;
  constexpr std::pair<plugin::Layer, std::string_view> kLayers[] = {
      {plugin::Layer::L1, "L1"}, {plugin::Layer::L2, "L2"}, {plugin::Layer::L3, "L3"}};
  for (const auto& [bit, name] : kLayers)
    if ((meta.layers & static_cast<plugin::LayerMask>(bit)) != 0) p.layers.emplace_back(name);
  p.api_required = std::to_string(meta.api_required.major) + "." + std::to_string(meta.api_required.minor);
  if ((meta.layers & static_cast<plugin::LayerMask>(plugin::Layer::L2)) != 0)
    p.l2_mode = meta.l2_mode == plugin::L2Mode::SELECT ? "SELECT" : "KEY";
  constexpr std::pair<plugin::MayChange, std::string_view> kMay[] = {
      {plugin::MayChange::K, "K"}, {plugin::MayChange::SHED, "SHED"}, {plugin::MayChange::REJECT, "REJECT"}};
  for (const auto& [bit, name] : kMay)
    if ((meta.requires_may_change & static_cast<plugin::MayChangeMask>(bit)) != 0) p.requires_may_change.emplace_back(name);
  for (std::size_t i = 0; i < meta.decision_kinds.size(); ++i) {
    const ph::MetaCopy::Decision& d = meta.decision_kinds[i];
    p.decision_kinds.push_back(log::DecisionKindRecord{d.name, d.wcet_us,
                                                       std::string(core::config::wcet_source_at(wcet_source, i)),
                                                       i < wcet_basis.size() ? wcet_basis[i] : std::string()});
  }
  for (const ph::MetaCopy::Counter& c : meta.counters) p.counters.push_back(log::CounterRecord{c.name, c.integer});
  p.uses_rng = meta.uses_rng;
  p.reads_class_meta = meta.reads_class_meta;
  if (!meta.admission_release_rule.empty()) p.admission_release_rule = meta.admission_release_rule;
  return p;
}

// run.policy_name of CH08 8.6.2 from C: the owners of L1, L2 and L3 among the plug-ins of policy.plugins, by the
// registered naming of their registrations (short name and layers, fixed at construction, CH08 8.6.5). No plug-in
// object is made here: the run's objects are those the plug-in host constructs after stage S3 (CH02 Algorithm 2.6),
// which forms the name from the same fields.
std::string policy_name_of(const core::config::ResolvedConfig& c, const SharedData& shared) {
  constexpr plugin::Layer kLayers[] = {plugin::Layer::L1, plugin::Layer::L2, plugin::Layer::L3};
  std::array<control::PolicyOwnerName, 3> owner;
  for (const std::string& id : c.plugins) {
    const plugin::detail::Registration* reg = shared.find_plugin(id);
    if (reg == nullptr) continue;
    const std::optional<RegisteredNaming> naming = registered_naming(*reg);
    if (!naming) continue;
    for (std::size_t l = 0; l < owner.size(); ++l)
      if ((naming->layers & static_cast<plugin::LayerMask>(kLayers[l])) != 0) owner[l] = {id, naming->short_name, naming->policy_interface};
  }
  return control::compose_policy_name(owner);
}

// The inputs of the resource manager's threshold table (MDL-RRM-PFA-v1, CH08 EQ-08-028) in C: radar_control.pfa_lin,
// radar.max_dwells_per_look and the MDL-RAD-LOOKCOMB-v1 variant, mapped by the code binding table as for the run.
// nullopt when C does not hold one of them.
struct TableInputs {
  double pfa;
  LookCombine combine;
  int k_max;
};

std::optional<TableInputs> threshold_inputs(const core::config::ResolvedConfig& c) {
  const serial::TomlValue* pfa = c.find("radar_control.pfa_lin");
  const serial::TomlValue* k_max = c.find("radar.max_dwells_per_look");
  const ModelBinding* b = find_model_binding("MDL-RAD-LOOKCOMB-v1", c.variant_of("MDL-RAD-LOOKCOMB-v1"));
  if (pfa == nullptr || !(pfa->is_float() || pfa->is_int()) || k_max == nullptr || !k_max->is_int() || b == nullptr)
    return std::nullopt;
  UnitConfigs u;
  b->apply(u);
  // A float64 place holds an integer as its exact binary64 (CH10 10.1.1), as the unit configurations read it.
  const double p = pfa->is_float() ? pfa->as_float() : static_cast<double>(pfa->as_int());
  return TableInputs{p, u.rrm.look_combine, static_cast<int>(k_max->as_int())};
}

}  // namespace

RunManifest::RunManifest(const RunSpec& spec, const SharedData& shared)
    : shared_(shared), wall_start_(std::chrono::steady_clock::now()) {
  namespace bi = build_info;
  in_.tool.name = std::string(bi::kToolName);
  in_.tool.spec_version = shared.spec_version();
  if (bi::kCodeHasTag) in_.tool.tag = std::string(bi::kCodeTag);
  in_.tool.commit = std::string(bi::kCodeCommit);
  in_.tool.dirty = bi::kCodeDirty;
  in_.build.config = std::string(bi::kBuildConfig);
  in_.build.msc_full_ver = std::string(bi::kMscFullVer);
  in_.build.windows_sdk = std::string(bi::kWindowsSdk);
  in_.build.crt_link = std::string(bi::kCrtLink);
  in_.build.compile_options = std::string(bi::kCompileOptions);
  in_.build.cmake_version = std::string(bi::kCmakeVersion);
  in_.build.generator = std::string(bi::kGenerator);
  in_.build.exe_sha256 = shared.exe_sha256;
  in_.registry = log::embedded_registry_info(shared.registry());

  in_.run.mode = mode_of(spec.mode);
  if (spec.cell) {
    in_.run.campaign = log::CampaignRef{spec.cell->campaign_id, static_cast<std::int64_t>(spec.cell->cell),
                                        spec.cell->stage, spec.cell->arm};
  }
  in_.flags.allow_unknown_keys = spec.allow_unknown_keys;

  in_.env.cpu_model = platform::cpu_model();
  in_.env.os = platform::os_string();
  in_.env.fma3_enable_ret = shared.fma3_enable_ret;
  in_.env.mxcsr_start = platform::read_mxcsr();
  in_.env.threads = spec.threads;
  in_.env.wall_start_utc = platform::utc_now_text();
}

void RunManifest::set_identity(std::string scenario_id, std::int64_t master_seed, std::uint32_t run_index,
                               std::string run_id) {
  in_.run.scenario_id = std::move(scenario_id);
  in_.run.master_seed = master_seed;
  in_.run.run_index = run_index;
  in_.run.run_id = std::move(run_id);
}

void RunManifest::set_validation(std::span<const core::config::Message> messages) {
  in_.validation = log::validation_records(messages);
}

void RunManifest::set_resolved(const core::config::ResolvedConfig& c) {
  in_.resolved = log::resolved_inputs(c, shared_.schema(), shared_.registry(), core::config::kResolvedFileVersion);
  log::set_config_flags(in_.flags, c);
  in_.config_files.clear();
  for (const core::config::InputFile& f : c.files) in_.config_files.push_back(log::FileDigest{f.rel_path, f.sha256});
}

void RunManifest::set_flags(const core::config::ResolvedConfig& c) { log::set_config_flags(in_.flags, c); }

void RunManifest::add_written_file(std::string_view name, std::string_view bytes) {
  in_.config_files.push_back(log::FileDigest{std::string(name), hash::to_hex(hash::sha256(bytes))});
}

void RunManifest::set_scenario(const world::scenario::ResolvedScenario& s) {
  log::ScenarioInputs x;
  x.hash_scenario = s.scenario_hash;
  if (s.load) {
    x.load = log::ScenarioLoad{s.load->max, s.load->mean, s.load->t_max_us, s.load->q10, s.load->q50, s.load->q90,
                               s.load->n_cov};
  }
  for (const world::scenario::GroupStats& g : s.groups) {
    x.groups.push_back(log::GroupStat{g.name, g.count, g.attempts_mean, g.reject_spawn, g.reject_minsep});
  }
  in_.scenario = std::move(x);
}

void RunManifest::set_run_tables(const core::config::ResolvedConfig& c) {
  if (!in_.resolved) return;
  in_.resolved->policy_name = policy_name_of(c, shared_);
  // tables.eta_k (CH03 3.10, CH12 12.7.1): the thresholds of the run's dwell commands, k = 1 .. k_max, each with
  // the false-alarm probability of the decision unit it was made from (radar_control.pfa_lin for every k,
  // EQ-08-028).
  in_.resolved->eta_k.clear();
  const std::optional<TableInputs> t = threshold_inputs(c);
  if (!t) return;
  const control::rrm::ThresholdTable eta(t->pfa, t->combine, t->k_max);
  for (int k = 1; k <= t->k_max; ++k)
    in_.resolved->eta_k.push_back(log::EtaRow{k, eta.track_pfa(k), eta.track_threshold(k)});
}

std::vector<std::string> RunManifest::exploratory_reasons(log::LogLevel level) {
  const hash::ResultSummary results{};
  const log::ManifestRequest req{log::RunStatus::OK, nullptr, results, level, {}, {}, in_};
  return log::exploratory_reasons(log::build_manifest(req));
}

void RunManifest::set_plugins(const RunContext& rc, const core::config::ResolvedConfig& c) {
  const ph::PluginHost& host = rc.plugin_host();
  const ph::AdmissionStats& a = host.admission_stats();
  if (a.deferred != 0)
    in_.admission = log::AdmissionCounts{static_cast<std::int64_t>(a.deferred), static_cast<std::int64_t>(a.admitted),
                                         static_cast<std::int64_t>(a.auto_admitted), static_cast<std::int64_t>(a.rejected),
                                         static_cast<std::int64_t>(a.ended)};
  in_.plugins.clear();
  for (std::size_t i = 0; i < host.initialized_count(); ++i) {
    const ph::MetaCopy& meta = host.meta_of(i);
    in_.plugins.push_back(plugin_record(static_cast<std::int64_t>(i), meta,
                                        log::wcet_strings(c, meta.alg_id, "wcet_source"),
                                        log::wcet_strings(c, meta.alg_id, "wcet_basis")));
    log::PluginRecord& p = in_.plugins.back();
    p.uses_rng = meta.uses_rng || host.called_rng(i);   // declared or used
    if (host.uses_policy_interface(i)) {   // role owners are `layers`; the events the plug-in receives
      p.policy_interface = true;
      constexpr std::pair<plugin::PolicyEvent, std::string_view> kEvents[] = {
          {plugin::PolicyEvent::TRACK_CONFIRMED, "TRACK_CONFIRMED"}, {plugin::PolicyEvent::LOOK_END, "LOOK_END"},
          {plugin::PolicyEvent::JOB_DISCARDED, "JOB_DISCARDED"},     {plugin::PolicyEvent::TRACK_DELETED, "TRACK_DELETED"},
          {plugin::PolicyEvent::FRAME, "FRAME"},                     {plugin::PolicyEvent::TIMER, "TIMER"},
          {plugin::PolicyEvent::BEAM_IDLE, "BEAM_IDLE"}};
      for (const auto& [bit, name] : kEvents)
        if ((meta.events & static_cast<plugin::EventMask>(bit)) != 0) p.events.emplace_back(name);
    }
    const std::vector<std::string>& order = host.explicit_order();   // policy.order, when the run sets it
    for (std::size_t k = 0; k < order.size(); ++k)
      if (order[k] == meta.alg_id) p.order = static_cast<std::int64_t>(k);
  }
}

void RunManifest::set_rng(const RunContext& rc) {
  in_.rng_draws.clear();
  const RngService& rng = rc.rng();
  for (std::size_t code = 1; code <= RngService::kPurposeCount; ++code) {
    const rng::DrawSlot& cell = rng.cell(code);
    if (cell.streams == 0 && cell.draws == 0) continue;   // purposes that were not used are not listed
    in_.rng_draws.push_back(log::RngDraw{static_cast<std::int64_t>(code), std::string(RngService::purpose_name(code)),
                                         static_cast<std::int64_t>(cell.streams),
                                         static_cast<std::int64_t>(cell.draws)});
  }
}

core::IRecordSink* RunManifest::tap(core::IRecordSink* next) {
  tap_.emplace(in_.envelope, next);
  return &*tap_;
}

log::ManifestWriter RunManifest::manifest_writer() const {
  std::string error;
  std::optional<serial::JsonSchema> schema = log::load_embedded_schema(log::kManifestSchemaPath, &error);
  if (!schema) {
    // Without the embedded schema the manifest cannot be checked: FINALIZE leaves the folder as <name>.tmp and the
    // run ABORT_IO (CH12 Algorithm 12.1).
    return [error](const log::ManifestRequest&) -> log::ManifestResult {
      throw std::runtime_error("manifest schema: " + error);
    };
  }
  const std::chrono::steady_clock::time_point start = wall_start_;
  return log::make_manifest_writer(std::move(*schema), [start](log::EnvInputs& env) {
    env.wall_end_utc = platform::utc_now_text();
    env.wall_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!env.mxcsr_end) env.mxcsr_end = platform::read_mxcsr();
  });
}

log::ModelCardWriter RunManifest::model_card_writer() const {
  return log::make_model_card_writer(std::string(shared_.registry().hash_hex()));
}

}  // namespace sim::app
