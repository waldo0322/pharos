// SPDX-License-Identifier: MIT
// src/app/cli.cpp (sim_app). See cli.hpp.
#include "core/config/writer.hpp"
#include "app/cli.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <exception>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <system_error>
#include <typeinfo>

#include <pharos/plugin_api.hpp>

#include "app/bindings/model_bindings.hpp"
#include "app/campaign.hpp"
#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "app/run.hpp"
#include "app/scenario_check.hpp"
#include "app/shared_data.hpp"
#include "app/unit_config.hpp"
#include "app/verify.hpp"
#include "core/config/resolve.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/bindings.hpp"
#include "core/registry/ids.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/number.hpp"
#include "core/serial/toml_tree.hpp"
#include "core/utf8_path.hpp"
#include "generated/build_info.hpp"
#include "log/manifest.hpp"
#include "log/manifest_models.hpp"
#include "log/model_card.hpp"
#include "log/run_folder.hpp"
#include "world/scenario/env.hpp"

namespace sim::app::cli {

namespace {

namespace fs = std::filesystem;
namespace cfg = core::config;
namespace reg = core::registry;

// =====================================================================================================================
// Grammar tables (CH02 2.5.2, 2.5.3)
// =====================================================================================================================

enum class CommandValue : std::uint8_t { kNone, kPath, kKind, kBundle };
struct CommandSpec {
  std::string_view token;
  Command command;
  CommandValue value;
};
constexpr std::array<CommandSpec, 10> kCommands = {{
    {"--run", Command::kRun, CommandValue::kPath},
    {"--campaign", Command::kCampaign, CommandValue::kPath},
    {"--replay", Command::kReplay, CommandValue::kPath},
    {"--gui-script", Command::kGuiScript, CommandValue::kPath},
    {"--validate", Command::kValidate, CommandValue::kPath},
    {"--model-card", Command::kModelCard, CommandValue::kPath},
    {"--verify", Command::kVerify, CommandValue::kBundle},
    {"--list", Command::kList, CommandValue::kKind},
    {"--version", Command::kVersion, CommandValue::kNone},
    {"--help", Command::kHelp, CommandValue::kNone},
}};

enum class OptionValue : std::uint8_t { kNone, kText, kUint };
struct OptionSpec {
  std::string_view token;
  Option option;
  OptionValue value;
  std::uint64_t lo = 0, hi = 0;   // kUint range
};
// The order of the 2.5.2 table; CLI_REQUIRED names the first missing option in this order.
constexpr std::array<OptionSpec, 9> kOptions = {{
    {"--set", Option::kSet, OptionValue::kText},
    {"--allow-unknown-keys", Option::kAllowUnknownKeys, OptionValue::kNone},
    {"--seed", Option::kSeed, OptionValue::kUint, 0, 9223372036854775807ULL},
    {"--run-index", Option::kRunIndex, OptionValue::kUint, 0, 4294967295ULL},
    {"--out", Option::kOut, OptionValue::kText},
    {"--threads", Option::kThreads, OptionValue::kUint, 1, 256},
    {"--rerun-aborted", Option::kRerunAborted, OptionValue::kNone},
    {"--verify-done", Option::kVerifyDone, OptionValue::kNone},
    {"--overwrite", Option::kOverwrite, OptionValue::kNone},
}};

const CommandSpec* find_command(std::string_view t) noexcept {
  for (const CommandSpec& c : kCommands)
    if (c.token == t) return &c;
  return nullptr;
}

const OptionSpec* find_option(std::string_view t) noexcept {
  for (const OptionSpec& o : kOptions)
    if (o.token == t) return &o;
  return nullptr;
}

const OptionSpec& spec_of(Option o) noexcept {
  for (const OptionSpec& s : kOptions)
    if (s.option == o) return s;
  return kOptions.front();
}

// The "Applicable commands" column of 2.5.2.
enum class Use : std::uint8_t { kNo, kOptional, kRequired };
Use use_of(Option o, Command c) noexcept {
  const auto any = [c](std::initializer_list<Command> cs) { return std::find(cs.begin(), cs.end(), c) != cs.end(); };
  switch (o) {
    case Option::kSet:
    case Option::kAllowUnknownKeys:
      return any({Command::kRun, Command::kCampaign, Command::kValidate}) ? Use::kOptional : Use::kNo;
    case Option::kSeed: return any({Command::kRun, Command::kValidate}) ? Use::kOptional : Use::kNo;
    case Option::kRunIndex:
    case Option::kOverwrite: return c == Command::kRun ? Use::kOptional : Use::kNo;
    case Option::kOut:
      if (c == Command::kVerify) return Use::kOptional;
      return any({Command::kRun, Command::kCampaign}) ? Use::kRequired : Use::kNo;
    case Option::kThreads:
    case Option::kRerunAborted:
    case Option::kVerifyDone: return c == Command::kCampaign ? Use::kOptional : Use::kNo;
  }
  return Use::kNo;
}

// uint of 2.5.3: decimal digits only, no sign; nullopt when out of [lo, hi].
std::optional<std::uint64_t> parse_uint(std::string_view s, std::uint64_t lo, std::uint64_t hi) noexcept {
  if (s.empty()) return std::nullopt;
  for (const char c : s)
    if (c < '0' || c > '9') return std::nullopt;
  std::uint64_t v = 0;
  const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc() || ptr != s.data() + s.size() || v < lo || v > hi) return std::nullopt;
  return v;
}

std::string range_text(const OptionSpec& o) { return "[" + std::to_string(o.lo) + ", " + std::to_string(o.hi) + "]"; }

// =====================================================================================================================
// Small helpers
// =====================================================================================================================

bool read_file(const fs::path& p, std::string& out) {
  std::ifstream in(p, std::ios::binary);
  if (!in.good()) return false;
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return !in.bad();
}

bool write_file(const fs::path& p, std::string_view bytes) {
  std::ofstream os(p, std::ios::binary | std::ios::trunc);
  if (!os.is_open()) return false;
  os.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  os.close();
  return !os.fail();
}

// The output root of a command (2.5.2 --out: "create if absent"). A root that cannot be made is a process-level
// error (CH02 2.4b.1).
bool make_out_root(const fs::path& root) {
  std::error_code ec;
  fs::create_directories(root, ec);
  return fs::is_directory(root, ec);
}

int command_error(const Process& p, std::string rule, std::size_t arg, std::string text) {
  p.io.err(CliError{std::move(rule), arg, std::move(text)}.line() + "\n");
  core::ExitFacts f;
  f.command_cfg_error = true;
  return core::exit_code(f);
}

// A process-level error (CH02 2.4b.1): one line "<class> <rule>" on standard error, exit code 1.
// Output failures of --verify and --model-card use VERIFY_WRITE and MODELCARD_WRITE, respectively.
int process_error(const Process& p, std::string_view cls_rule) {
  p.io.err(std::string(cls_rule) + "\n");
  core::ExitFacts f;
  f.process_internal_error = true;
  return core::exit_code(f);
}

// A command (or bundle) whose code does not exist yet.
int not_built(const Process& p, std::size_t arg, std::string_view what) {
  return command_error(p, "CLI_NOT_BUILT", arg, std::string(what) + " is not built in this executable");
}

void print_lines(const Process& p, const std::vector<std::string>& lines) {
  std::string text;
  for (const std::string& l : lines) text += l + '\n';
  p.io.out(text);
}

std::string_view status_word(reg::Status s) noexcept {
  switch (s) {
    case reg::Status::kActive: return "ACTIVE";
    case reg::Status::kDeferred: return "DEFERRED";
    case reg::Status::kDeprecated: return "DEPRECATED";
  }
  return "ACTIVE";
}

std::string number_text(double x) {
  const serial::NumberText t = serial::format_txt(x);
  return t.ok ? std::string(t.view()) : std::string("-");
}

std::optional<std::string> sha256_of_file(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in.good()) return std::nullopt;
  hash::Sha256 h;
  std::vector<char> buf(std::size_t{1} << 16);
  while (in) {
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const std::streamsize n = in.gcount();
    if (n > 0) h.update(buf.data(), static_cast<std::size_t>(n));
  }
  if (in.bad()) return std::nullopt;
  return hash::to_hex(h.finish());
}

SharedData shared_of(const Process& p) {
  SharedData s(p.schema, p.registry, p.plugins, p.deploy_root, p.spec_version);
  s.fma3_enable_ret = p.fma3_enable_ret;
  s.exe_sha256 = p.exe_sha256;
  return s;
}

// =====================================================================================================================
// --run (Algorithm 2.4 line "if cmd = --run")
// =====================================================================================================================

// r of a --run without --run-index: the scenario's run.index (2.5.2; default 0; registry files = SCENARIO, so no
// preset or --set can hold it). A value outside [0, 2^32 - 1] or of another type is left to stage S1, which rejects
// the run; r is 0 then.
std::uint32_t scenario_run_index(const fs::path& file) {
  const std::optional<std::string> bytes = cfg::DiskFileSource().read(file);
  if (!bytes) return 0;
  const serial::TomlParseResult toml = serial::parse_toml(*bytes);
  if (!toml.ok()) return 0;
  const serial::TomlValue* v = toml.root.find_path("run.index");
  if (v == nullptr || !v->is_int() || v->as_int() < 0 || v->as_int() > std::int64_t{0xFFFFFFFF}) return 0;
  return static_cast<std::uint32_t>(v->as_int());
}

int cmd_run(const CommandLine& cmd, const Process& p) {
  const fs::path out = core::path_from_utf8(*cmd.out);
  if (!make_out_root(out)) return process_error(p, "E-IO OUTPUT_ROOT");
  RunSpec spec{};
  spec.mode = RunMode::RUN;
  spec.scenario_file = core::path_from_utf8(cmd.path);
  spec.set_list = cmd.set_list;
  spec.master_seed = cmd.seed;
  spec.run_index = cmd.run_index ? *cmd.run_index : scenario_run_index(spec.scenario_file);
  spec.out_root = out;
  spec.overwrite = cmd.overwrite;
  spec.allow_unknown_keys = cmd.allow_unknown_keys;
  const SharedData shared = shared_of(p);
  const RunResult r = run_one(spec, shared, nullptr);
  if (!r.recovery_error.empty()) {
    p.io.err("ABORT_IO " + r.recovery_error + "\n");
  } else if (r.status == log::RunStatus::REJECTED) {
    for (const std::string& line : r.errors) p.io.err(line + "\n");
  } else if (r.status != log::RunStatus::OK && !r.run_id.empty()) {
    const std::u8string folder = (out / core::path_from_utf8(r.run_id)).make_preferred().u8string();
    const std::string path(folder.begin(), folder.end());
    if (!r.renamed) {
      p.io.err("ABORT_IO could not write the final files or rename the working folder " + path + ".tmp\n");
    } else if (r.stop) {
      // The message begins with the rule.
      p.io.err(std::string(r.stop->status) + " t_us=" + std::to_string(r.stop->t_us) + " " +
               std::string(r.stop->message.view()) + " " + path + "\n");
    }
  }
  const log::RunStatus planned[] = {r.status};
  return core::exit_code(facts_of_runs(planned));
}

// =====================================================================================================================
// --campaign (Algorithm 2.4 line "if cmd = --campaign": CH03 Algorithm 3.9)
// =====================================================================================================================

int cmd_campaign(const CommandLine& cmd, const Process& p) {
  const fs::path out = core::path_from_utf8(*cmd.out);
  if (!make_out_root(out)) return process_error(p, "E-IO OUTPUT_ROOT");
  campaign::CampaignRequest req;
  req.campaign_file = core::path_from_utf8(cmd.path);
  req.out_root = out;
  req.set_list = cmd.set_list;
  req.allow_unknown_keys = cmd.allow_unknown_keys;
  req.threads = cmd.threads.value_or(0);   // 2.5.2 default: the logical processor count, 1 to 256
  req.rerun_aborted = cmd.rerun_aborted;
  req.verify_done = cmd.verify_done;
  req.interrupts = p.interrupts;
  const SharedData shared = shared_of(p);
  const campaign::CampaignOutcome o =
      campaign::run_campaign(req, shared, [&p](std::string_view line) { p.io.err(std::string(line) + "\n"); });
  using S = log::RunStatus;
  if (o.all_read && std::any_of(o.planned.begin(), o.planned.end(), [](S s) { return s != S::OK; })) {
    std::string line = "campaign";
    for (S s : {S::OK, S::REJECTED, S::ABORT_PLUGIN, S::ABORT_NUMERIC, S::ABORT_RESOURCE, S::ABORT_IO, S::ABORT_USER}) {
      const auto count = std::count(o.planned.begin(), o.planned.end(), s);
      line += " " + std::string(campaign::status_token(s)) + "=" + std::to_string(count);
    }
    p.io.err(line + "\n" + o.first_failure + "\n");
  }
  return o.exit_code;
}

// =====================================================================================================================
// --validate (2.5.3 output lines)
// =====================================================================================================================

std::string file_kind(const fs::path& file) {
  const std::optional<std::string> bytes = cfg::DiskFileSource().read(file);
  if (!bytes) return std::string();
  const serial::TomlParseResult toml = serial::parse_toml(*bytes);
  if (!toml.ok()) return std::string();
  const serial::TomlValue* k = toml.root.find_path("meta.kind");
  return k != nullptr && k->is_string() ? k->as_string() : std::string();
}

// The cell line of 2.5.3 for one cell resolved to S3 (or as far as it got).
// After S3, --validate applies the same unit configuration checks as run_one. Their errors count as S2 failures.
std::string cell_line(std::string_view cell, const cfg::ResolvedConfig* c, const world::scenario::ResolvedScenario* s,
                      const cfg::ValidationLog& log, const Process& p, bool allow_unknown_keys) {
  const bool stop_s2 = c == nullptr || log.has_error(cfg::Stage::kS0) || log.has_error(cfg::Stage::kS1) ||
                       log.has_error(cfg::Stage::kS2);
  const bool stop_s3 = stop_s2 || s == nullptr || !s->ok || log.has_error(cfg::Stage::kS3);
  std::string line = "cell=" + std::string(cell) + " config_hash=" + (stop_s2 ? std::string("-") : c->config_hash);
  if (stop_s3 || !s->load) {
    line += " load_estimate=- load_max=- load_q10=- load_q50=- load_q90=- n_cov=-";
  } else {
    const world::scenario::LoadSummary& l = *s->load;
    line += " load_estimate=" + number_text(l.mean) + " load_max=" + number_text(l.max) + " load_q10=" +
            number_text(l.q10) + " load_q50=" + number_text(l.q50) + " load_q90=" + number_text(l.q90) + " n_cov=";
    for (std::size_t i = 0; i < l.n_cov.size(); ++i) {
      if (i != 0) line += ',';
      line += l.n_cov[i] ? std::to_string(*l.n_cov[i]) : std::string("-");
    }
  }
  line += " exploratory=";
  if (stop_s3 || log.has_error()) return line + "-";
  log::ManifestInputs in;
  in.resolved = log::resolved_inputs(*c, p.schema, p.registry, cfg::kResolvedFileVersion);
  in.flags.allow_unknown_keys = allow_unknown_keys;
  log::set_config_flags(in.flags, *c);
  const hash::ResultSummary results{};
  const log::ManifestRequest req{log::RunStatus::OK, nullptr, results, log::LogLevel::L0, {}, {}, in};
  const auto reasons = log::exploratory_reasons(log::build_manifest(req));
  if (reasons.empty()) return line + "-";
  for (std::size_t i = 0; i < reasons.size(); ++i) {
    if (i != 0) line += ',';
    line += reasons[i];
  }
  return line;
}

// Stage S3 of a configuration that passed S0 - S2 (M and r are those of C), then the run assembler's unit
// configuration checks, as run_one does them; the messages go to log. base_edf: the static-period tables of the base
// scenario for the load estimate (CH10 10.5.4), world::scenario::base_edf_tables.
world::scenario::ResolvedScenario stage_s3(cfg::ResolvedConfig& c, world::scenario::EdfTables base_edf,
                                           bool set_list_used, const Process& p, cfg::ValidationLog& log) {
  world::scenario::ScenarioResolverOptions so;
  so.version = cfg::kResolvedFileVersion;
  so.set_list_used = set_list_used;
  so.schema = &p.schema;
  so.base_edf = std::move(base_edf);
  auto s = check_s3(c, c.master_seed, static_cast<std::uint32_t>(c.run_index), std::move(so), log, nullptr,
                    p.validation_resolver);
  world::scenario::add_scenario_marks(c, s);
  if (s.ok) {
    UnitConfigs units;
    (void)build_unit_configs(c, s, p.registry, units, log);
  }
  return s;
}

struct MessageCount {
  std::size_t errors = 0;
  std::size_t warnings = 0;
};

void add_messages(const cfg::ValidationLog& log, std::vector<std::string>& lines, MessageCount& n) {
  for (const cfg::Message& m : log.messages()) {
    lines.push_back(m.line());
    if (m.error()) ++n.errors;
    else ++n.warnings;
  }
}

// --validate of a campaign file (2.5.3, CH10 10.1.5, 10.8.6): the campaign rules and S0 - S2 of every cell, then S3
// per cell with M = campaign.master_seed and r = campaign.run_index_base. Lines: the messages of the campaign file,
// then per cell in ascending number its cell line and its messages, then the messages of the campaign-wide rules,
// then the summary line.
// Skip S3 for excluded cells and cells with S0 - S2 errors. Their load fields are "-".
int cmd_validate_campaign(const CommandLine& cmd, const Process& p, const fs::path& file) {
  const SharedData shared = shared_of(p);
  campaign::PrepareResult pr = campaign::prepare_campaign(file, cmd.set_list, cmd.allow_unknown_keys, shared);
  std::vector<std::string> lines;
  MessageCount n;
  add_messages(pr.file_log, lines, n);
  std::size_t cells = 0;
  if (pr.campaign) {
    campaign::PreparedCampaign& pc = *pr.campaign;
    cells = pc.cells.size();
    for (campaign::PreparedCell& cell : pc.cells) {
      cfg::ValidationLog& log = cell.resolved.log;
      std::optional<world::scenario::ResolvedScenario> scenario;
      if (cell.resolved.config && !log.has_error() && !cell.excluded) {
        scenario = stage_s3(*cell.resolved.config, pc.base_edf, !cmd.set_list.empty() || !cell.values.empty(), p, log);
      }
      lines.push_back(cell_line(std::to_string(cell.cell), cell.resolved.config ? &*cell.resolved.config : nullptr,
                                scenario ? &*scenario : nullptr, log, p, cmd.allow_unknown_keys));
      add_messages(log, lines, n);
    }
    add_messages(pc.campaign_log, lines, n);
  }
  lines.push_back("summary cells=" + std::to_string(cells) + " errors=" + std::to_string(n.errors) +
                  " warnings=" + std::to_string(n.warnings));
  print_lines(p, lines);
  return n.errors != 0 ? 2 : 0;
}

int cmd_validate(const CommandLine& cmd, const Process& p) {
  const fs::path file = core::path_from_utf8(cmd.path);
  if (file_kind(file) == "CAMPAIGN") {
    // 2.5.3: --seed on a campaign file is rejected once the file kind is known.
    if (const GivenOption* seed = cmd.find(Option::kSeed)) {
      return command_error(p, std::string(rule_token(Rule::kNotApplicable)), seed->arg,
                           "--seed does not apply to a campaign file. The campaign supplies the seed.");
    }
    return cmd_validate_campaign(cmd, p, file);
  }
  // A scenario file: M = --seed or run.master_seed, r = 0 (CH10 10.1.5), stages S0 - S3.
  cfg::ResolveOptions opt;
  opt.deploy_root = p.deploy_root;
  opt.set_list = cmd.set_list;
  opt.master_seed = cmd.seed;
  opt.run_index = 0;
  opt.allow_unknown_keys = cmd.allow_unknown_keys;
  opt.plugins = p.plugins;
  // One snapshot of the input files for S0 - S2 and the base tables of S3, as a single run reads them (CH12 12.7.1).
  SnapshotFileSource files;
  cfg::ResolveResult rr = cfg::resolve_config(cfg::ScenarioInput{file, std::nullopt}, opt, p.schema, p.registry, files);
  cfg::ValidationLog& log = rr.log;
  std::optional<world::scenario::ResolvedScenario> scenario;
  if (rr.config && !log.has_error()) {
    // The base scenario of a single run is the scenario file with its presets (CH10 10.5.4), whatever --set does.
    scenario = stage_s3(*rr.config,
                        world::scenario::base_edf_tables(cfg::ScenarioInput{file, std::nullopt}, p.deploy_root, files),
                        !cmd.set_list.empty(), p, log);
  }
  std::vector<std::string> lines;
  lines.push_back(cell_line("-", rr.config ? &*rr.config : nullptr, scenario ? &*scenario : nullptr, log, p,
                            cmd.allow_unknown_keys));
  MessageCount n;
  add_messages(log, lines, n);
  lines.push_back("summary cells=1 errors=" + std::to_string(n.errors) + " warnings=" + std::to_string(n.warnings));
  print_lines(p, lines);
  return n.errors != 0 ? 2 : 0;
}

// =====================================================================================================================
// --model-card (CH12 12.9.1, run folders)
// =====================================================================================================================

// The E-IO OUTPUT_CREATE line for a run folder without a manifest while a program still writes the run or its campaign;
// otherwise empty. Only an existing lock file for the resolved run path is tried, so the command creates nothing.
std::string writer_line(const fs::path& run) {
  const auto digits = [](std::wstring_view s) {
    return !s.empty() && s.find_first_not_of(L"0123456789") == std::wstring_view::npos;
  };
  const std::wstring leaf = run.filename().wstring();
  const std::wstring parent = run.parent_path().filename().wstring();
  const std::size_t sep = leaf.find(L"-r");
  const std::size_t first = leaf.starts_with(L"s-") ? 2 : 1;
  const bool single = !parent.empty() && leaf.starts_with(L's') && sep != std::wstring::npos && sep > first &&
                      digits(leaf.substr(first, sep - first)) && digits(leaf.substr(sep + 2));
  const bool member = parent.starts_with(L'c') && digits(parent.substr(1)) &&
                      leaf.starts_with(L'r') && digits(leaf.substr(1));
  if (!single && !member) return {};
  const fs::path folder = single ? run : run.parent_path().parent_path();
  fs::path file = folder;
  file += ".lock";
  std::error_code ec;
  if (!folder.has_filename() || !fs::is_regular_file(file, ec)) return {};
  const platform::FileLock lock = log::lock_output(folder);
  if (lock.status() != platform::FileLock::Status::busy) return {};
  const fs::path name = single ? run.parent_path().filename() / run.filename() : folder.filename();
  const std::u8string text = name.generic_u8string();
  return "E-IO OUTPUT_CREATE " + std::string(text.begin(), text.end()) + ": " +
         log::lock_refusal(lock, single ? "run" : "campaign");
}

int cmd_model_card(const CommandLine& cmd, const Process& p) {
  const fs::path dir = log::real_output_folder(core::path_from_utf8(cmd.path));
  std::string bytes;
  if (!read_file(dir / "manifest.json", bytes)) {
    std::error_code ec;
    if (fs::is_regular_file(dir / "campaign_manifest.json", ec))
      return not_built(p, cmd.command_arg, "--model-card of a campaign folder");
    // A run that is still being written has no manifest yet.
    if (const std::string busy = writer_line(dir); !busy.empty()) return process_error(p, busy);
    return command_error(p, "MODELCARD_INPUT", cmd.command_arg, "the folder holds no readable manifest.json");
  }
  // The manifest tells which lock covers the folder. Read it again under that lock, since a run can have replaced it.
  const log::RunLock lock = log::lock_finished_run(dir, bytes);
  if (!lock.busy.empty()) return process_error(p, "E-IO OUTPUT_CREATE " + lock.name + ": " + lock.busy);
  if (lock.file.status() != platform::FileLock::Status::held) return process_error(p, "E-IO MODELCARD_WRITE");
  if (!read_file(lock.dir / "manifest.json", bytes))
    return command_error(p, "MODELCARD_INPUT", cmd.command_arg, "the folder holds no readable manifest.json");
  std::string schema_error;
  const std::optional<serial::JsonSchema> schema = log::load_embedded_schema(log::kManifestSchemaPath, &schema_error);
  if (!schema) return process_error(p, "E-RES SCHEMA_EMBEDDED " + schema_error);
  log::RunCard card;
  try {
    card = log::make_run_card(bytes, p.registry.hash_hex(), &*schema);
  } catch (const log::ModelCardError& e) {
    return command_error(p, "MODELCARD_INPUT", cmd.command_arg, e.what());
  }
  // CH12 12.9.1: the W-REGISTRY line on standard error.
  if (card.w_registry) p.io.err("W-REGISTRY registry of this executable differs from the manifest\n");
  if (!write_file(lock.dir / "model_card.md", card.md) || !write_file(lock.dir / "model_card.tex", card.tex))
    return process_error(p, "E-IO MODELCARD_WRITE");
  return 0;
}

// =====================================================================================================================
// --list, --version, --help
// =====================================================================================================================

int cmd_list(const CommandLine& cmd, const Process& p) {
  std::vector<std::string> lines;
  switch (cmd.list) {
    case ListKind::kModels:
      // 2.5.1: "<id> <status> <default_variant>" per entry, ID byte order; "-" without a default variant.
      for (const reg::Entry& e : p.registry.entries()) {
        lines.push_back(e.id + ' ' + std::string(status_word(e.status)) + ' ' +
                        (e.default_variant.empty() ? std::string("-") : e.default_variant));
      }
      break;
    case ListKind::kPlugins:
      // 2.5.1: table order, "<alg_id> api=<MAJOR.MINOR> validate_of=<yes|no>".
      for (const plugin::detail::Registration* r : p.plugins) {
        if (r == nullptr) continue;
        lines.push_back(std::string(r->alg_id) + " api=" + std::to_string(r->api.major) + '.' +
                        std::to_string(r->api.minor) +
                        " validate_of=" + (r->validate_of != &plugin::detail::validate_none ? "yes" : "no"));
      }
      break;
  }
  print_lines(p, lines);
  return 0;
}

// 2.5.1: --help lists the commands and options available in this release.
const char* const kUsage[] = {
    "PHAROS - phased-array radar open simulator",
    "",
    "usage: pharos.exe                                      GUI mode",
    "       pharos.exe <command> [<option> ...]",
    "",
    "commands:",
    "  --run <scenario_file> --out <DIR>                    one run (folder <DIR>/<scenario_id>/s<M>-r<run>/)",
    "  --campaign <campaign_file> --out <DIR>               a campaign",
    "  --validate <scenario_or_campaign_file>               validation messages of stages S0 - S3",
    "  --model-card <run_dir>                               model_card.md and model_card.tex",
    "  --verify [smoke|vectors|golden|all]                  built-in verification bundle (default smoke)",
    "                                                       Golden cases are skipped when their fixtures are absent.",
    "                                                       This release ships none.",
    "  --list models|plugins                                registry entries, plug-ins",
    "  --version                                            version lines",
    "  --help                                               this text",
    "",
    "options:",
    "  --set <path>=<text>          configuration layer L5 (--run, --campaign, --validate; repeatable)",
    "  --allow-unknown-keys         unknown keys become W-CFGUNKNOWN (--run, --campaign, --validate)",
    "  --seed <M>                   master seed, 0 to 9223372036854775807 (--run, --validate with a scenario file)",
    "  --run-index <r>              run number, 0 to 4294967295 (--run)",
    "  --out <DIR>                  output root, made when missing",
    "  --threads <N>                campaign workers, 1 to 256 (--campaign)",
    "  --rerun-aborted              run deterministic stops again (--campaign)",
    "  --verify-done                compare manifests and file hashes on resume (--campaign)",
    "  --overwrite                  replace an existing run folder after the new run ends (--run)",
    "",
    "Options take their value as the next argument; --name=value is not accepted. A string value of --set is a",
    "TOML literal string inside double quotes, for example --set \"logging.level='L3'\".",
    "Exit codes: 0 success, 1 internal error, 2 configuration or command-line error or a rejected run,",
    "3 a stopped run, 4 a failed verification, 5 interrupted.",
};

// =====================================================================================================================
// --verify (2.5.5)
// =====================================================================================================================

int cmd_verify(const CommandLine& cmd, const Process& p) {
  const verify::Context ctx{p.registry, p.deploy_root, build_info::kBuildConfig, build_info::kCompileOptions};
  // The run folders of the golden runs (2.5.5): below --out, or else below verify_tmp/ in the deployment root, which
  // is made only when a golden folder is compared and is removed at the end. Making it is the reservation: a
  // verify_tmp that is there already belongs to another command and is left as it is.
  fs::path runs_root;
  bool runs_in_tmp = false;
  if (cmd.out) {
    runs_root = core::path_from_utf8(*cmd.out);
  } else if (cmd.bundle != Bundle::kVectors) {
    const std::vector<verify::GoldenEntry> entries = verify::golden_entries(ctx, cmd.bundle == Bundle::kSmoke);
    const bool runs_due = std::any_of(entries.begin(), entries.end(), [](const verify::GoldenEntry& e) {
      return e.presence == verify::Presence::kFolder;
    });
    if (runs_due) {
      runs_root = p.deploy_root / "verify_tmp";
      switch (verify::reserve_work_folder(runs_root)) {
        case verify::Reservation::kMade: runs_in_tmp = true; break;
        case verify::Reservation::kExists:
          return command_error(p, "OUTPUT_EXISTS", cmd.command_arg,
                               "the work folder verify_tmp of the golden runs exists in the deployment root");
        case verify::Reservation::kFailed: return process_error(p, "E-IO OUTPUT_ROOT");
      }
    }
  }
  const SharedData shared = shared_of(p);
  verify::GoldenRunner goldens(shared, runs_root);
  verify::Report rep;
  switch (cmd.bundle) {
    case Bundle::kSmoke: rep = verify::run_smoke(ctx, goldens); break;
    case Bundle::kVectors: rep = verify::run_vectors(ctx); break;
    case Bundle::kGolden: rep = verify::run_golden(ctx, goldens); break;
    case Bundle::kAll: rep = verify::run_all(ctx, goldens); break;
  }
  if (runs_in_tmp) {
    std::error_code ec;
    fs::remove_all(runs_root, ec);
  }
  if (cmd.out) {
    const fs::path out = core::path_from_utf8(*cmd.out);
    if (!make_out_root(out)) return process_error(p, "E-IO OUTPUT_ROOT");
    if (!write_file(out / "verify.csv", verify::verdict_csv(rep))) return process_error(p, "E-IO VERIFY_WRITE");
  }
  print_lines(p, verify::verdict_lines(rep));
  core::ExitFacts f;
  f.verify_failed = rep.failed();
  return core::exit_code(f);
}

// =====================================================================================================================
// GUI mode
// =====================================================================================================================

int gui_mode(const Process& p) {
  if (p.gui == nullptr) return command_error(p, "CLI_NO_GUI", 0, "GUI not built");
  platform::detach_console_if_sole_user();   // started from Explorer: keep only the window (2.5.7)
  return p.gui(p);
}

// =====================================================================================================================
// Self-check (CH02 2.7a.2 conditions 2 - 7)
// =====================================================================================================================

struct Decl {
  std::string key, type, unit, default_value, range;
  plugin::ParamScope scope = plugin::ParamScope::PLUGIN;
  friend bool operator==(const Decl&, const Decl&) = default;
};

std::string decl_text(const Decl& d) {
  return "{" + d.key + " | " + d.type + " | " + d.unit + " | " + d.default_value + " | " + d.range + " | " +
         (d.scope == plugin::ParamScope::PLUGIN ? "PLUGIN" : "CLASS") + "}";
}

// CH08 8.6.4 canonical ParamDecl of the registry parameters of an ALG entry: key without "alg.<s>." (and without
// the class segment for CLASS scope), unit "-" as "", default as JCS of J, range as written; order by key bytes,
// PLUGIN before CLASS. nullopt when a parameter key is not under alg.<s>.
std::optional<std::vector<Decl>> registry_decls(const reg::Entry& e) {
  const std::string prefix = "alg." + reg::config_prefix(e.id) + ".";
  std::vector<Decl> out;
  for (const reg::Param& prm : e.params) {
    if (prm.key.rfind(prefix, 0) != 0) return std::nullopt;
    Decl d;
    d.key = prm.key.substr(prefix.size());
    d.scope = prm.scope == reg::Scope::kClass ? plugin::ParamScope::CLASS : plugin::ParamScope::PLUGIN;
    if (d.scope == plugin::ParamScope::CLASS) {
      const std::size_t dot = d.key.find('.');
      if (dot == std::string::npos) return std::nullopt;
      d.key = d.key.substr(dot + 1);
    }
    d.type = prm.type;
    d.unit = prm.unit == "-" ? std::string() : prm.unit;
    if (prm.default_value && !serial::write_jcs(serial::to_json(*prm.default_value), d.default_value).ok())
      return std::nullopt;
    d.range = prm.range;
    out.push_back(std::move(d));
  }
  std::sort(out.begin(), out.end(), [](const Decl& a, const Decl& b) {
    return a.key != b.key ? a.key < b.key : a.scope < b.scope;
  });
  return out;
}

plugin::LayerMask layers_of(const reg::Entry& e) noexcept {
  plugin::LayerMask m = 0;
  for (const std::string& l : e.layers) {
    if (l == "L1") m |= static_cast<plugin::LayerMask>(plugin::Layer::L1);
    if (l == "L2") m |= static_cast<plugin::LayerMask>(plugin::Layer::L2);
    if (l == "L3") m |= static_cast<plugin::LayerMask>(plugin::Layer::L3);
  }
  return m;
}

// The ParamSet of the registry defaults (condition 6): every PLUGIN-scope parameter with an unconditional default.
// No track class is declared, so CLASS-scope keys are absent.
cfg::ConfigParamSet default_params(const reg::Entry& e) {
  cfg::ConfigParamSet ps;
  const std::string prefix = "alg." + reg::config_prefix(e.id) + ".";
  for (const reg::Param& prm : e.params) {
    if (!prm.default_value || prm.scope == reg::Scope::kClass || prm.key.rfind(prefix, 0) != 0) continue;
    const std::string key = prm.key.substr(prefix.size());
    const serial::TomlValue& v = *prm.default_value;
    if (v.is_int()) {
      ps.set_int(key, v.as_int());
    } else if (v.is_float()) {
      ps.set_float(key, v.as_float());
    } else if (v.is_bool()) {
      ps.set_bool(key, v.as_bool());
    } else if (v.is_string()) {
      ps.set_string(key, v.as_string());
    } else if (v.is_array()) {
      const serial::TomlArray& a = v.as_array();
      const std::string_view t = prm.type;
      if (t.find("int64") != std::string_view::npos) {
        std::vector<std::int64_t> x;
        for (const serial::TomlValue& el : a) x.push_back(el.is_int() ? el.as_int() : 0);
        ps.set_int_array(key, std::move(x));
      } else if (t.find("float64") != std::string_view::npos) {
        std::vector<double> x;
        for (const serial::TomlValue& el : a) x.push_back(el.is_float() ? el.as_float() : el.is_int() ? static_cast<double>(el.as_int()) : 0.0);
        ps.set_float_array(key, std::move(x));
      } else if (t.find("bool") != std::string_view::npos) {
        std::vector<bool> x;
        for (const serial::TomlValue& el : a) x.push_back(el.is_bool() && el.as_bool());
        ps.set_bool_array(key, x);
      } else {
        std::vector<std::string> x;
        for (const serial::TomlValue& el : a) x.push_back(el.is_string() ? el.as_string() : std::string());
        ps.set_string_array(key, std::move(x));
      }
    }
  }
  return ps;
}

bool printable_ascii(std::string_view s) noexcept {
  return std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c <= 0x7E; });
}

void check_plugin(const plugin::detail::Registration& r, const reg::Entry& e, std::vector<std::string>& lines) {
  const std::string who = "plug-in " + std::string(r.alg_id) + ": ";
  const char* call = "factory";
  const auto check = [&] {
    const std::unique_ptr<plugin::IPlugin> obj = r.factory();
    call = nullptr;
    if (!obj) {
      lines.push_back(who + "the factory returned no object");
      return;
    }
    call = "meta";
    const plugin::PluginMeta& m = obj->meta();
    // The naming fixed at construction (short name, layers) is kept for the runs of this process, which then
    // construct no object before their plug-in host does (CH02 2.7a.2, CH08 8.6.5).
    call = "policy";
    const bool policy_interface = obj->policy() != nullptr;
    call = nullptr;
    keep_registered_naming(r, m, policy_interface);
    // 2. ALG ID and API version of the registration.
    if (m.alg_id != r.alg_id) lines.push_back(who + "meta().alg_id is " + std::string(m.alg_id));
    if (m.api_required.major != r.api.major || m.api_required.minor != r.api.minor)
      lines.push_back(who + "meta().api_required differs from the registration");
    // 3. The variant is one of the entry's variants.
    if (e.find_variant(m.variant) == nullptr)
      lines.push_back(who + "meta().variant " + std::string(m.variant) + " is no variant of the entry");
    // 4. params equal the canonical form of the registry parameters, in order.
    const std::optional<std::vector<Decl>> want = registry_decls(e);
    std::vector<Decl> got;
    for (const plugin::ParamDecl& d : m.params) {
      got.push_back(Decl{std::string(d.key), std::string(d.type), std::string(d.unit), std::string(d.default_value),
                         std::string(d.range), d.scope});
    }
    if (!want) {
      lines.push_back(who + "a registry parameter key is not under alg." + reg::config_prefix(e.id));
    } else if (got != *want) {
      std::string detail = "meta().params has " + std::to_string(got.size()) + " elements, the registry " +
                           std::to_string(want->size());
      for (std::size_t i = 0; i < std::min(got.size(), want->size()); ++i) {
        if (got[i] == (*want)[i]) continue;
        detail = "element " + std::to_string(i) + " is " + decl_text(got[i]) + ", the registry gives " + decl_text((*want)[i]);
        break;
      }
      lines.push_back(who + detail);
    }
    // 5. layers.
    if (m.layers == 0 || m.layers != layers_of(e))
      lines.push_back(who + "meta().layers differs from the registry layers");
    // 6. requires_may_change_of on the registry defaults.
    const cfg::ConfigParamSet defaults = default_params(e);
    call = "requires_may_change_of";
    const plugin::MayChangeMask mask = r.requires_may_change_of(defaults);
    call = nullptr;
    if (defaults.violated())
      lines.push_back(who + "requires_may_change_of read " + std::string(defaults.refused_key()) +
                      ", which is absent, undeclared or has another type");
    if (mask != m.requires_may_change)
      lines.push_back(who + "requires_may_change_of(registry defaults) differs from meta().requires_may_change");
    // 7. admission_release_rule.
    if (m.admission_release_rule.size() > 200 || !printable_ascii(m.admission_release_rule))
      lines.push_back(who + "admission_release_rule is not printable ASCII of at most 200 bytes");
  };
  const std::uint32_t mxcsr = platform::read_mxcsr();
  core::PluginText what;
  std::exception_ptr host_error;
  try {
    check();
  } catch (...) {
    if (call != nullptr) what = core::current_exception_text();
    else host_error = std::current_exception();
  }
  platform::restore_mxcsr(mxcsr);   // after destruction and the exception handler, before reporting a failure
  if (host_error) std::rethrow_exception(host_error);
  if (call != nullptr)
    lines.push_back(who + call + " threw" + (what.size() == 0 ? "" : ": ") + std::string(what.view()));
}

}  // namespace

// =====================================================================================================================
// Public functions
// =====================================================================================================================

std::string_view command_token(Command c) noexcept {
  for (const CommandSpec& s : kCommands)
    if (s.command == c) return s.token;
  return std::string_view();
}

std::string_view option_token(Option o) noexcept { return spec_of(o).token; }

std::string_view rule_token(Rule r) noexcept {
  switch (r) {
    case Rule::kCommands: return "CLI_COMMANDS";
    case Rule::kUnknownOption: return "CLI_UNKNOWN_OPTION";
    case Rule::kValue: return "CLI_VALUE";
    case Rule::kDuplicate: return "CLI_DUPLICATE";
    case Rule::kNotApplicable: return "CLI_NOT_APPLICABLE";
    case Rule::kRequired: return "CLI_REQUIRED";
  }
  return "CLI_COMMANDS";
}

const GivenOption* CommandLine::find(Option o) const noexcept {
  for (const GivenOption& g : options)
    if (g.option == o) return &g;
  return nullptr;
}

std::string CliError::line() const {
  return "E-CFG " + rule + " argv#" + std::to_string(arg) + " - = -: " + text;
}

ParseResult parse_command_line(std::span<const std::string> args) {
  ParseResult res;
  CommandLine& cl = res.line;
  std::vector<std::pair<Command, std::size_t>> commands;   // command, argv index
  const auto fail = [&res](Rule r, std::size_t arg, std::string text) {
    res.error = CliError{std::string(rule_token(r)), arg, std::move(text)};
    return res;
  };

  // Left to right; stop at the first CLI_UNKNOWN_OPTION or CLI_VALUE (2.5.3 decision order).
  std::size_t i = 0;
  while (i < args.size()) {
    const std::string& t = args[i];
    const std::size_t n = i + 1;   // argv index
    const bool has_next = i + 1 < args.size();
    if (const CommandSpec* c = find_command(t)) {
      const bool first = commands.empty();
      commands.emplace_back(c->command, n);
      if (first) {
        cl.command = c->command;
        cl.command_arg = n;
      }
      switch (c->value) {
        case CommandValue::kNone:
          i += 1;
          break;
        case CommandValue::kPath:
          if (!has_next) return fail(Rule::kValue, n, std::string(t) + " needs a file or folder path");
          if (first) cl.path = args[i + 1];
          i += 2;
          break;
        case CommandValue::kKind: {
          constexpr std::array<std::pair<std::string_view, ListKind>, 2> kKinds = {
              {{"models", ListKind::kModels}, {"plugins", ListKind::kPlugins}}};
          const auto k = has_next ? std::find_if(kKinds.begin(), kKinds.end(),
                                                 [&](const auto& x) { return x.first == args[i + 1]; })
                                  : kKinds.end();
          if (k == kKinds.end()) return fail(Rule::kValue, n, "--list needs one of models, plugins");
          if (first) cl.list = k->second;
          i += 2;
          break;
        }
        case CommandValue::kBundle: {
          // 2.5.3: only these tokens are read as the bundle; otherwise the default bundle smoke.
          constexpr std::array<std::pair<std::string_view, Bundle>, 4> kBundles = {
              {{"smoke", Bundle::kSmoke}, {"vectors", Bundle::kVectors}, {"golden", Bundle::kGolden},
               {"all", Bundle::kAll}}};
          const auto k = has_next ? std::find_if(kBundles.begin(), kBundles.end(),
                                                 [&](const auto& x) { return x.first == args[i + 1]; })
                                  : kBundles.end();
          if (k != kBundles.end()) {
            if (first) cl.bundle = k->second;
            i += 2;
          } else {
            if (first) cl.bundle = Bundle::kSmoke;
            i += 1;
          }
          break;
        }
      }
      continue;
    }
    if (const OptionSpec* o = find_option(t)) {
      cl.options.push_back(GivenOption{o->option, n});
      if (o->value == OptionValue::kNone) {
        if (o->option == Option::kAllowUnknownKeys) cl.allow_unknown_keys = true;
        if (o->option == Option::kRerunAborted) cl.rerun_aborted = true;
        if (o->option == Option::kVerifyDone) cl.verify_done = true;
        if (o->option == Option::kOverwrite) cl.overwrite = true;
        i += 1;
        continue;
      }
      if (!has_next) return fail(Rule::kValue, n, std::string(o->token) + " needs a value");
      const std::string& v = args[i + 1];
      switch (o->value) {
        case OptionValue::kUint: {
          const std::optional<std::uint64_t> x = parse_uint(v, o->lo, o->hi);
          if (!x) {
            return fail(Rule::kValue, n + 1,
                        std::string(o->token) + " needs a decimal integer in " + range_text(*o));
          }
          if (o->option == Option::kSeed) cl.seed = static_cast<std::int64_t>(*x);
          if (o->option == Option::kRunIndex) cl.run_index = static_cast<std::uint32_t>(*x);
          if (o->option == Option::kThreads) cl.threads = static_cast<std::int32_t>(*x);
          break;
        }
        case OptionValue::kText:
          if (o->option == Option::kSet) cl.set_list.push_back(v);
          if (o->option == Option::kOut) cl.out = v;
          break;
        case OptionValue::kNone:
          break;
      }
      i += 2;
      continue;
    }
    return fail(Rule::kUnknownOption, n,
                "argument #" + std::to_string(n) + " is not a command or an option. See pharos.exe --help.");
  }

  if (commands.empty()) {
    if (args.empty()) return res;   // GUI mode
    return fail(Rule::kCommands, 0, "options without a command");
  }
  if (commands.size() > 1) {
    return fail(Rule::kCommands, commands[1].second,
                "one command only: " + std::string(command_token(commands[0].first)) + " and " +
                    std::string(command_token(commands[1].first)));
  }
  const Command c = cl.command;
  for (std::size_t a = 0; a < cl.options.size(); ++a) {
    const GivenOption& g = cl.options[a];
    if (g.option == Option::kSet) continue;   // the only repeatable option
    for (std::size_t b = 0; b < a; ++b) {
      if (cl.options[b].option == g.option)
        return fail(Rule::kDuplicate, g.arg, std::string(option_token(g.option)) + " given twice");
    }
  }
  for (const GivenOption& g : cl.options) {
    if (use_of(g.option, c) == Use::kNo) {
      return fail(Rule::kNotApplicable, g.arg,
                  std::string(option_token(g.option)) + " does not apply to " + std::string(command_token(c)));
    }
  }
  for (const OptionSpec& o : kOptions) {
    if (use_of(o.option, c) == Use::kRequired && cl.find(o.option) == nullptr)
      return fail(Rule::kRequired, cl.command_arg, std::string(command_token(c)) + " needs " + std::string(o.token));
  }
  return res;
}

core::ExitFacts facts_of_runs(std::span<const log::RunStatus> planned) {
  core::ExitFacts f;
  for (const log::RunStatus s : planned) {
    if (s == log::RunStatus::REJECTED) f.any_rejected = true;
    else if (s != log::RunStatus::OK) f.any_abort = true;   // every ABORT_* status
  }
  return f;
}

void StdStreams::out(std::string_view text) {
  std::fwrite(text.data(), 1, text.size(), stdout);
  std::fflush(stdout);
}

void StdStreams::err(std::string_view text) {
  std::fwrite(text.data(), 1, text.size(), stderr);
  std::fflush(stderr);
}

std::vector<std::string> version_lines(const Process& p) {
  namespace bi = build_info;
  const log::RegistryInfo info = log::embedded_registry_info(p.registry);
  return {
      "tool.name=" + std::string(bi::kToolName),
      "tool.spec_version=" + p.spec_version,
      "tool.code.tag=" + (bi::kCodeHasTag ? std::string(bi::kCodeTag) : std::string()),
      "tool.code.commit=" + std::string(bi::kCodeCommit),
      std::string("tool.code.dirty=") + (bi::kCodeDirty ? "true" : "false"),
      "build.config=" + std::string(bi::kBuildConfig),
      "build.msc_full_ver=" + std::string(bi::kMscFullVer),
      "build.windows_sdk=" + std::string(bi::kWindowsSdk),
      "build.crt_link=" + std::string(bi::kCrtLink),
      "build.compile_options=" + std::string(bi::kCompileOptions),
      "plugin_api=" + std::to_string(SIM_PLUGIN_API_MAJOR) + "." + std::to_string(SIM_PLUGIN_API_MINOR),
      "registry.hash=" + info.hash,
      "registry.n_entries=" + std::to_string(info.n_entries),
      "env.fma3_enable_ret=" + std::to_string(p.fma3_enable_ret),
  };
}

int execute(const CommandLine& cmd, const Process& p) {
  switch (cmd.command) {
    case Command::kNone: return gui_mode(p);
    case Command::kRun: return cmd_run(cmd, p);
    case Command::kCampaign: return cmd_campaign(cmd, p);
    case Command::kValidate: return cmd_validate(cmd, p);
    case Command::kModelCard: return cmd_model_card(cmd, p);
    case Command::kVerify: return cmd_verify(cmd, p);
    case Command::kList: return cmd_list(cmd, p);
    case Command::kVersion: print_lines(p, version_lines(p)); return 0;
    case Command::kHelp: print_lines(p, std::vector<std::string>(std::begin(kUsage), std::end(kUsage))); return 0;
    case Command::kReplay:
    case Command::kGuiScript:
      break;
  }
  return not_built(p, cmd.command_arg, command_token(cmd.command));
}

int run_arguments(std::span<const std::string> args, const Process& p) {
  const ParseResult r = parse_command_line(args);
  if (r.error) {
    p.io.err(r.error->line() + "\n");
    core::ExitFacts f;
    f.command_cfg_error = true;
    return core::exit_code(f);
  }
  // 2.6.6: a command-line command other than --run and --campaign treats the first interrupt signal as the second.
  // GUI modes leave the interrupt counter unchanged.
  const Command c = r.line.command;
  const bool gui_mode_cmd = c == Command::kNone || c == Command::kReplay || c == Command::kGuiScript;
  if (p.interrupts != nullptr && c != Command::kRun && c != Command::kCampaign && !gui_mode_cmd) {
    if (p.interrupts->exchange(1) >= 1) return platform::kInterruptExitCode;   // a signal came before this point
  }
  return execute(r.line, p);
}

std::vector<std::string> self_check(const core::registry::Registry& r, core::config::RegistrationTable plugins) {
  std::vector<std::string> lines = check_model_bindings(r);
  std::vector<std::string_view> ids;
  for (const plugin::detail::Registration* x : plugins) {
    if (x == nullptr) {
      lines.emplace_back("registration table: null entry");
      continue;
    }
    ids.push_back(x->alg_id);
  }
  for (std::string& l : reg::check_registered_plugins(r, ids)) lines.push_back(std::move(l));
  for (const plugin::detail::Registration* x : plugins) {
    if (x == nullptr) continue;
    const reg::Entry* e = r.find(x->alg_id);
    if (e == nullptr || !e->is_alg() || e->status != reg::Status::kActive) continue;   // reported above
    check_plugin(*x, *e, lines);
  }
  return lines;
}

int main_procedure(const Startup& s, Output& io) {
  try {
    reg::LoadError load_error;
    const std::optional<reg::Registry> registry = reg::load_embedded_registry(&load_error);
    if (!registry) {   // 2.8.2 integrity check
      io.err("E-RES REGISTRY_EMBEDDED " + load_error.path + ": " + load_error.message + "\n");
      return 1;
    }
    std::string schema_error;
    const std::optional<cfg::Schema> schema = cfg::Schema::load_embedded(&schema_error);
    if (!schema) {
      io.err("E-RES SCHEMA_EMBEDDED " + schema_error + "\n");
      return 1;
    }
    const cfg::RegistrationTable plugins = registration_table();
    const std::vector<std::string> problems = self_check(*registry, plugins);
    if (!problems.empty()) {
      std::string text;
      for (const std::string& l : problems) text += "E-RES SELF_CHECK " + l + "\n";
      io.err(text);
      return 1;
    }
    const std::optional<std::string> exe_sha256 =
        s.exe_path.empty() ? std::nullopt : sha256_of_file(s.exe_path);
    if (!exe_sha256) {
      io.err("E-IO EXE_READ\n");
      return 1;
    }
    const Process p{*registry,
                    *schema,
                    plugins,
                    platform::deploy_root_of(s.exe_path),   // the parent of bin/ (CH10 10.1.2)
                    std::string(build_info::kSpecVersion),
                    *exe_sha256,
                    s.fma3_enable_ret,
                    s.interrupts,
                    s.gui,
                    io};
    if (s.bad_arg != 0) {
      // 2.5.3: an argument with an unpaired surrogate has no UTF-8 form (CLI_VALUE before the grammar check).
      io.err(CliError{std::string(rule_token(Rule::kValue)), s.bad_arg, "the argument is not well-formed UTF-16"}.line() +
             "\n");
      return 2;
    }
    return run_arguments(s.args, p);
  } catch (const std::exception& e) {
    io.err(std::string("E-RES UNHANDLED_EXCEPTION ") + typeid(e).name() + "\n");
  } catch (...) {
    io.err("E-RES UNHANDLED_EXCEPTION unknown\n");
  }
  return 1;
}

}  // namespace sim::app::cli
