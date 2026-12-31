// SPDX-License-Identifier: MIT
// src/log/manifest_inputs.hpp (sim_log). ManifestInputs: what run_one records for manifest.json (CH12 12.7.1,
// CH02 Algorithm 2.8, CH02 2.4.4), one member group per stage of Algorithm 2.8. Only run_one writes it, through
// ILogSink::manifest(), each group as soon as its inputs exist; FINALIZE hands it to the manifest builder
// (log/manifest.hpp) together with what only the bus knows (status, run.stop, results, log.level, log.files,
// extra_perf).
//
// A group that was never filled takes the CH12 12.7.5 value of a REJECTED run: resolved -> config.resolved {} and its
// three hashes the JCS hash of {}, log L1, run.policy_name NONE, models [], logmeta.tracker_modes [], tables {eta_k: []},
// flags.experimental_marks [] and flags.reference_marks []; scenario -> config.hash_scenario the hash of {} and
// scenario {null, [], null}; plugins and rng.draws stay [] until filled.
//
// Contract: tool, build, registry, run and the env start values (cpu_model, os, fma3_enable_ret, mxcsr_start,
// threads, wall_start_utc) must be set before the bus is opened (CH12 12.7.1, the env bullet). They have no
// schema-valid default, and every run, a REJECTED one included, writes them (REQ-LOG-016): a manifest written without
// them fails the schema check and the run ends ABORT_IO (MANIFEST_SCHEMA).
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <pharos/types.hpp>

#include "core/serial/json.hpp"
#include "log/envelope.hpp"
#include "log/level.hpp"

namespace sim::log {

// --- constants of the executable (copied at run start; generated/build_info.hpp, CH02 2.10.2) ----------------------

struct ToolInfo {                          // tool.*
  std::string name;                        // "PHAROS"
  std::string spec_version;                // MAJOR.MINOR.PATCH[-draft]
  std::optional<std::string> tag;          // tool.code.tag; nullopt = null (untagged)
  std::string commit;                      // 40 lower-case hexadecimal digits
  bool dirty = true;
  serial::Value policy_folders;            // null when the build has no policy folders
};

ToolInfo executable_tool();

struct BuildInfo {                         // build.*
  std::string config;                      // Release | Debug
  std::string msc_full_ver;                // decimal _MSC_FULL_VER
  std::string windows_sdk;
  std::string crt_link;                    // STATIC | DYNAMIC
  std::string compile_options;             // O of CH02 EQ-02-010, tokens joined by one space
  std::string cmake_version;
  std::string generator;
  std::string exe_sha256;                  // SHA-256 of pharos.exe, computed once at process start (Algorithm 2.4)
};

struct RegistryInfo {                      // registry.*
  std::string hash;                        // H_reg (EQ-02-001)
  std::int64_t n_entries = 0;
  std::vector<std::string> deviations_doc; // ACTIVE PRMs with models = [], ascending number
};

// --- the run (RunSpec and C) ------------------------------------------------------------------------------------

enum class RunMode : std::uint8_t { GUI = 0, RUN = 1, CAMPAIGN = 2 };

struct CampaignRef {                       // run.campaign
  std::string id;
  std::int64_t cell = 0;
  std::int64_t stage = 1;                  // 1 or 2
  std::optional<std::string> arm;          // nullopt = null
};

struct RunIdentity {
  RunMode mode = RunMode::RUN;
  std::string scenario_id;                 // meta.id
  std::int64_t master_seed = 0;            // M, written as a decimal string
  std::uint32_t run_index = 0;             // r
  std::string run_id;                      // run folder relative to <out> (CH12 12.1.1)
  std::optional<CampaignRef> campaign;
};

struct Flags {                             // flags.* except exploratory and exploratory_reasons
  bool oracle = false;
  bool plugin_lenient = false;
  bool allow_unknown_keys = false;
  // The resolver's EXPERIMENTAL_VARIANT and REFERENCE_CHANGED causes that models[] does not show (CH12 12.7.1,
  // CH10 10.1.6): key paths (an element field without its selector), optionally "=VALUE", or a rule token; ASCII
  // order, no duplicates (set_config_flags in log/manifest_models.hpp). S3 adds SCN_BLAIRGEO to experimental_marks.
  std::vector<std::string> experimental_marks;
  std::vector<std::string> reference_marks;
};

struct FileDigest {                        // config.files[] (and campaign base_files[])
  std::string path;
  std::string sha256;
};

struct ValidationRecord {                  // validation[] (CH12 12.7.1, CH10 10.8.6a)
  std::string severity;                    // ERROR | WARNING
  std::string code;                        // <class> of the 10.5.3 line (E-CFG, W-<category>)
  std::string rule;
  std::optional<std::string> key;          // <path>; nullopt when the line has none
  std::string message;                     // the whole 10.5.3 line
};

// --- models[] and plugins[] (CH12 12.7.2) ---------------------------------------------------------------------------

struct ModelRecord {
  std::string id;
  std::int64_t version = 0;
  std::string variant;
  std::string title;
  std::string role;                        // WORLD | CONTROL | PLAN | EVAL | INF
  std::string result_impact;               // RESULT | ORACLE | NONE
  std::string status;                      // ACTIVE | DEFERRED
  std::string basis;                       // SOURCE | CORRECTED | DERIVED | DESIGN
  std::vector<std::string> deviations;
  std::vector<std::string> adr;
  std::vector<std::string> deviations_run; // applicable PRMs in ascending numeric order
  std::vector<std::string> citations;
  std::vector<std::string> equations;
  std::vector<std::string> tv;
  std::vector<std::string> tst;
  std::string approx;
  serial::Value params = serial::Value::object();   // key -> J value (the builder sorts the keys)
  std::vector<std::string> params_changed;
  std::vector<std::string> card_params;
  std::string cls;                         // class: STANDARD | VALIDATION | EXPERIMENTAL (of the run variant)
  std::vector<std::string> experimental_values;   // "<key>=<VALUE>", ASCII order
  std::vector<std::string> validation_values;     // "<key>=<VALUE>", ASCII order
  std::vector<std::string> reference_changed;     // ASCII order
};

struct DecisionKindRecord {
  std::string name;
  Time wcet_us = 0;                        // written as a decimal string
  std::string source;                      // MEASURED | PUBLISHED | DESIGN
  std::string basis;
};

struct CounterRecord {
  std::string name;
  bool integer = false;
};

struct AdmissionCounts {
  std::int64_t deferred, admitted, auto_admitted, rejected, ended;  // ended includes tracks still deferred at T_end
};

struct PluginRecord {                      // the PluginMeta copy taken right after init (CH08 8.6.5)
  std::int64_t index = 0;
  std::string alg_id;
  std::string variant;
  std::string short_name;
  std::vector<std::string> layers;         // L1, L2, L3 subsequence
  std::string api_required;                // MAJOR.MINOR
  std::optional<std::string> l2_mode;      // KEY | SELECT; nullopt without L2
  std::vector<std::string> requires_may_change;   // K, SHED, REJECT subsequence
  std::vector<DecisionKindRecord> decision_kinds;
  std::vector<CounterRecord> counters;
  bool uses_rng = false;
  bool reads_class_meta = false;
  std::optional<std::string> admission_release_rule;   // nullopt for the empty metadata string
  // Policy interface. Written only when set, so the record of a layer-interface plug-in in a run without policy.order
  // has the members above and no other.
  bool policy_interface = false;           // the plug-in is called through IPolicy: "interface": "POLICY"
  std::vector<std::string> events;         // its subscription, PolicyEvent order; written with "interface"
  std::optional<std::int64_t> order;       // position in policy.order (0-based) when the key is set
};

// --- tables, scenario, rng, env -----------------------------------------------------------------------------------------

struct EtaRow {                            // tables.eta_k[] (CH03 3.10)
  std::int64_t k = 1;
  double pfa = 0.0;
  double eta = 0.0;                        // written as 0x and its 16 binary64 hex digits
};

struct ScenarioLoad {                      // scenario.load (CH10 EQ-10-019, 10.8.6a)
  double max = 0.0;
  double mean = 0.0;
  Time t_max_us = 0;
  double q10 = 0.0, q50 = 0.0, q90 = 0.0;
  std::array<std::optional<std::int64_t>, 3> n_cov;
};

struct GroupStat {                         // scenario.groups[] (CH10 10.4.5)
  std::string name;
  std::int64_t count = 0;
  double attempts_mean = 0.0;
  std::int64_t reject_spawn = 0, reject_minsep = 0;
};

struct RngDraw {                           // rng.draws[] (CH03 3.6): purposes that were used, purpose order
  std::int64_t purpose = 0;
  std::string name;
  std::int64_t streams = 0;
  std::int64_t draws = 0;
};

struct EnvInputs {                         // env.* (not in the digest)
  std::string cpu_model;
  std::int64_t fma3_enable_ret = 0;
  std::uint32_t mxcsr_start = 0;
  std::optional<std::uint32_t> mxcsr_end;  // nullopt when it could not be read
  std::int64_t threads = 1;
  std::string os;
  std::string wall_start_utc;              // YYYY-MM-DDThh:mm:ssZ
  std::string wall_end_utc;
  double wall_s = 0.0;
  std::vector<std::pair<std::string, double>> perf;   // INF-PERF-v1 values (before the extra_perf entries)
};

// --- stage groups ----------------------------------------------------------------------------------------------------

struct ResolvedInputs {                    // known right after S2 (CH12 12.7.5)
  serial::Value config = serial::Value::object();   // config.resolved: J of the config.resolved.toml tree
  std::string hash;                        // config.hash (EQ-02-002)
  std::string hash_result_keys;            // EQ-12-013
  std::string hash_cell;                   // H_cfg (CH10 EQ-10-003)
  Time t_end_us = 0;                       // T_end (run.end_us)
  std::string policy_name = "NONE";        // CH08 8.6.2
  std::vector<std::string> tracker_modes;  // logmeta.tracker_modes (looks.csv mu_0 - mu_2 order)
  std::vector<ModelRecord> models;         // one per item of U
  std::vector<EtaRow> eta_k;
};

struct ScenarioInputs {                    // known after S3
  std::string hash_scenario;               // H_scn (CH10 EQ-10-004)
  std::optional<ScenarioLoad> load;        // nullopt = null (not estimated)
  std::vector<GroupStat> groups;           // file order
};

struct ManifestInputs {
  ToolInfo tool = executable_tool();       // constants of the executable
  BuildInfo build;
  RegistryInfo registry;
  RunIdentity run;                         // RunSpec: set before the bus exists
  Flags flags;
  std::vector<ValidationRecord> validation;   // S0 - S3 messages in message order
  std::vector<FileDigest> config_files;    // config.files so far (the builder sorts by path bytes)
  std::optional<ResolvedInputs> resolved;
  std::optional<ScenarioInputs> scenario;
  std::optional<AdmissionCounts> admission;  // present only when the host counted a deferral
  std::vector<PluginRecord> plugins;       // plug-ins whose init returned, plug-in index order
  std::vector<RngDraw> rng_draws;          // RngService ledger; [] without RngService
  EnvInputs env;
  TruthEnvelope envelope;                  // fed by EnvelopeTap (log/envelope.hpp)
};

}  // namespace sim::log
