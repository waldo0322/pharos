// SPDX-License-Identifier: MIT
// src/app/run.cpp (sim_app). run_one: CH02 Algorithm 2.3 RUN_ONE, the one code path of a run for the command line,
// the campaign workers and the GUI engine thread, with the observer calls of CH13 Algorithm 13.1.
#include "app/run.hpp"

#include <cstdio>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "app/platform/platform.hpp"
#include "app/run_context.hpp"
#include "app/run_manifest.hpp"
#include "app/run_observer.hpp"
#include "app/run_probe.hpp"
#include "app/shared_data.hpp"
#include "app/unit_config.hpp"
#include "core/config/resolve.hpp"
#include "core/config/writer.hpp"
#include "core/errors.hpp"
#include "core/failure.hpp"
#include "core/hash/sha256.hpp"
#include "core/serial/toml_tree.hpp"
#include "core/utf8_path.hpp"
#include "log/log_sink.hpp"
#include "log/run_folder.hpp"
#include "world/scenario/resolver.hpp"

namespace sim::app {

namespace {

namespace cfg = core::config;
namespace fs = std::filesystem;

void to_stderr(std::string_view line) {
  std::fwrite(line.data(), 1, line.size(), stderr);
  std::fputc('\n', stderr);
}

RunResult no_folder(log::RunStatus status, RejectRule reject) { return RunResult{status, reject, {}, std::string()}; }

// The folder with the separator of the system.
std::string folder_text(fs::path dir) {
  const std::u8string s = dir.make_preferred().u8string();
  return std::string(s.begin(), s.end());
}

struct Recovery {
  bool restored = false;   // the folder that an interrupted overwrite displaced has its name back
  std::string error{};     // not empty: the run cannot start, and every folder is as it was
};

// Recover a displaced single run before open_work_folder can remove any results. A .trash folder without DONE is the
// rest of a deletion (log::remove_tree removes DONE first): it holds no run, and the next publication deletes it.
Recovery recover_run_folder(const fs::path& dir) {
  const fs::path trash = log::trash_folder(dir);
  const fs::path tmp = log::work_folder(dir);
  const std::string folders = folder_text(dir) + ", " + folder_text(trash) + ", " + folder_text(tmp);
  std::error_code ec;
  const bool displaced = fs::exists(trash / "DONE", ec);
  if (!ec && !displaced) return {};
  const bool present = !ec && fs::exists(dir, ec);
  const bool complete = !ec && fs::exists(tmp / "DONE", ec);
  if (ec) return {false, "could not check the run folders " + folders + ". Make sure that they can be read, then run again."};
  if (!present) {
    if (platform::rename_write_through(trash, dir).ok()) return {true};
    std::string error = "could not restore " + folder_text(trash) + " to " + folder_text(dir) +
                        ". Close the programs that use it, then run again.";
    if (complete) error += " Copy the new results in " + folder_text(tmp) + " before you overwrite the run.";
    return {false, std::move(error)};
  }
  if (!complete) return {};
  return {false, "conflicting run folders " + folders +
                     ". No folder was removed. Move or delete the folders you do not need, then run again."};
}

// meta.id pattern of the configuration schema (CH10 10.2.2).
bool scenario_id_ok(std::string_view s) noexcept {
  if (s.size() < 5 || s.substr(0, 4) != "SCN-") return false;
  bool prev_dash = true;
  for (const char ch : s.substr(4)) {
    if (ch == '-') {
      if (prev_dash) return false;
      prev_dash = true;
    } else if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
      prev_dash = false;
    } else {
      return false;
    }
  }
  return !prev_dash;
}

// campaign.id pattern of CH12 12.1.1.
bool campaign_id_ok(std::string_view s) noexcept {
  if (s.empty() || s.size() > 64 || s.front() == '-') return false;
  for (const char ch : s) {
    const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-';
    if (!ok) return false;
  }
  return true;
}

// What the run folder path needs (CH12 12.1.1): the scenario ID and M. A configuration that S0 - S2 rejected still
// gets its folder when both can be read from the scenario file itself.
struct PathIdentity {
  std::string scenario_id;
  std::int64_t master_seed = 0;
};

std::optional<PathIdentity> identity_of(const cfg::ResolvedConfig& c) {
  const serial::TomlValue* id = c.tree.find_path("meta.id");
  if (id == nullptr || !id->is_string() || !scenario_id_ok(id->as_string()) || c.master_seed < 0) return std::nullopt;
  return PathIdentity{id->as_string(), c.master_seed};
}

std::optional<PathIdentity> identity_of(const RunSpec& spec, const cfg::FileSource& files) {
  const std::optional<std::string> bytes = files.read(spec.scenario_file);
  if (!bytes) return std::nullopt;
  const serial::TomlParseResult toml = serial::parse_toml(*bytes);
  if (!toml.ok()) return std::nullopt;
  const serial::TomlValue* id = toml.root.find_path("meta.id");
  if (id == nullptr || !id->is_string() || !scenario_id_ok(id->as_string())) return std::nullopt;
  PathIdentity out{id->as_string(), 0};
  if (spec.master_seed) {
    out.master_seed = *spec.master_seed;
  } else {
    const serial::TomlValue* m = toml.root.find_path("run.master_seed");
    if (m == nullptr || !m->is_int()) return std::nullopt;   // M undeclared
    out.master_seed = m->as_int();
  }
  if (out.master_seed < 0) return std::nullopt;
  return out;
}

void write_file(const fs::path& p, std::string_view bytes, std::string_view name) {
  std::ofstream os(p, std::ios::binary | std::ios::out | std::ios::trunc);
  if (os.is_open()) os.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  os.close();
  if (os.fail()) core::abort_run(core::ErrorClass::IO, -1, "FILE_WRITE", "{}", name);
}

// CH03 EQ-03-022 at the start of the run: the control bits of MXCSR of this thread. The message is the
// "MXCSR_START: start=0x<hex4>" of the CH02 2.4b.3 stop table.
std::uint32_t check_fp_environment_start() {
  const std::uint32_t mxcsr = platform::read_mxcsr();
  if ((mxcsr & platform::kMxcsrControlMask) != platform::kMxcsrStandard) {
    char hex[5];
    constexpr char kHex[] = "0123456789ABCDEF";
    for (int i = 0; i < 4; ++i) hex[i] = kHex[(mxcsr >> (12 - 4 * i)) & 0xFu];
    hex[4] = '\0';
    core::abort_run(core::ErrorClass::RES, -1, "MXCSR_START", "start=0x{}", static_cast<const char*>(hex));
  }
  return mxcsr;
}

// The finaliser takes the status as a code; the stop record carries its token (core::run_status_of, errors.hpp).
// Every row of the 2.4b.3 table carries a known token, so the NONE branch is not reached.
log::RunStatus status_of(const core::StopRecord& stop) noexcept {
  const core::records::RunStatus code = core::run_status_of(stop);
  return code == core::records::RunStatus::NONE ? log::RunStatus::ABORT_RESOURCE : static_cast<log::RunStatus>(code);
}

// The logging keys the record bus is opened with. They are read before stage S3, when the unit configurations do
// not exist yet; build_unit_configs reads the same keys of the same tree again for the units.
log::LogSinkSetup bus_setup(const RunSpec& spec, const fs::path& run_dir, const cfg::ResolvedConfig* c) {
  log::LogSinkSetup s;
  s.run_dir = run_dir;
  s.run = spec.run_index;
  s.overwrite = spec.overwrite && !spec.cell;
  if (c == nullptr) return s;   // rejected before S2: the level of CH12 12.7.5 (L1) and summary.csv only
  const auto text = [&](std::string_view path) {
    const serial::TomlValue* v = c->tree.find_path(path);
    return v != nullptr && v->is_string() ? std::string_view(v->as_string()) : std::string_view();
  };
  const auto integer = [&](std::string_view path, std::int64_t fallback) {
    const serial::TomlValue* v = c->tree.find_path(path);
    return v != nullptr && v->is_int() ? v->as_int() : fallback;
  };
  log::LoggingConfig l;
  l.level = log::parse_level(text("logging.level")).value_or(l.level);
  l.detail_runs_per_cell = integer("logging.detail_runs_per_cell", l.detail_runs_per_cell);
  std::optional<log::CampaignRunPos> pos;
  if (spec.cell) pos = log::CampaignRunPos{spec.cell->stage == 2, spec.run_index, spec.cell->run_index_base};
  s.level = log::effective_level(l, pos);
  s.files.gospa_enable = text("evaluation.gospa.enable") == "ON";
  s.t_end_us = integer("run.end_us", 0);
  return s;
}

// The static-period tables of the base scenario for the load estimate of stage S3 (CH10 10.5.4): the layer 2 - 3
// declarations of alg.edf.*, whatever layers 4 and 5 and the policy list do to them. For a campaign cell those of
// campaign.base that the campaign gave the cell; for a single run those of the scenario file and its presets, from
// the bytes stages S0 - S2 read (files).
world::scenario::EdfTables base_edf(const RunSpec& spec, const SharedData& shared, const cfg::ResolveOptions& opt,
                                    const cfg::FileSource& files) {
  if (shared.cell != nullptr) return shared.cell->base_edf;
  return world::scenario::base_edf_tables(cfg::ScenarioInput{spec.scenario_file, std::nullopt}, opt.deploy_root, files);
}

// stop: run.stop of the final status (ILogSink::finalize can change both, CH12 Algorithm 12.1); nullptr for OK and
// REJECTED.
RunEnd run_end_of(const log::FinalResult& fin, const core::StopRecord* stop) {
  RunEnd end{fin.status, std::string(), std::nullopt};
  if (fin.status != log::RunStatus::REJECTED) {
    hash::HashValue h;
    h.bytes = fin.result_hash;
    end.result_hash_hex = h.hex();
  }
  if (stop != nullptr) {
    StopInfo info{stop->t_us, std::nullopt, std::string(stop->rule), std::string(stop->message.view())};
    if (!stop->code.empty()) info.code = std::string(stop->code);
    end.stop = std::move(info);
  }
  return end;
}

}  // namespace

RunResult detail::run_one_probed(const RunSpec& spec, const SharedData& shared, IRunObserver* observer,
                                 IRunProbe* probe) {
  // 1. Stages S0 - S2 in memory; a campaign worker takes the cell's result from shared. No file is written before
  //    the folder path is known and free. The input files are read once (files) for S0 - S2 and the base tables of S3.
  cfg::ResolveResult resolved;
  cfg::ResolveOptions opt;
  SnapshotFileSource files;
  if (shared.cell != nullptr) {
    resolved.config = shared.cell->config;
    resolved.log = shared.cell->log;
    // The cell's C is shared by its runs: M and r of this run are set in the copy. Both keys are outside H_cfg.
    cfg::ResolvedConfig& c = *resolved.config;
    c.run_index = spec.run_index;
    if (spec.master_seed) c.master_seed = *spec.master_seed;
    if (serial::TomlValue* run = c.tree.find("run")) {
      run->set("index", serial::TomlValue::integer(c.run_index));
      run->set("master_seed", serial::TomlValue::integer(c.master_seed));
    }
  } else {
    opt.deploy_root = spec.presets_search_roots.empty() ? shared.deploy_root()
                                                        : core::path_from_utf8(spec.presets_search_roots.back());
    opt.set_list = spec.set_list;
    opt.master_seed = spec.master_seed;
    opt.run_index = spec.run_index;
    opt.allow_unknown_keys = spec.allow_unknown_keys;
    opt.plugins = shared.plugins();
    resolved = cfg::resolve_config(cfg::ScenarioInput{spec.scenario_file, std::nullopt}, opt, shared.schema(),
                                   shared.registry(), files);
  }
  cfg::ValidationLog& msgs = resolved.log;

  std::optional<PathIdentity> identity = resolved.config ? identity_of(*resolved.config) : identity_of(spec, files);
  if (spec.cell && !campaign_id_ok(spec.cell->campaign_id)) identity.reset();
  if (!identity) {
    for (const cfg::Message& m : msgs.messages()) to_stderr(m.line());
    return no_folder(log::RunStatus::REJECTED, RejectRule::PATH);
  }
  const std::string run_id = spec.cell ? log::campaign_run_folder(spec.cell->campaign_id, spec.cell->cell, spec.run_index)
                                       : log::single_run_folder(identity->scenario_id, identity->master_seed,
                                                                spec.run_index);
  const fs::path run_dir = spec.out_root / fs::path(run_id);
  std::string restored;
  platform::FileLock lock;
  if (!spec.cell) {
    lock = log::lock_output(run_dir);
    if (lock.status() != platform::FileLock::Status::held) {
      RunResult r = no_folder(log::RunStatus::ABORT_IO, RejectRule::NONE);
      r.output_error = log::lock_refusal(lock, "run");
      to_stderr("E-IO OUTPUT_CREATE " + run_id + ": " + r.output_error);
      return r;
    }
    Recovery recovery = recover_run_folder(run_dir);
    if (!recovery.error.empty()) {
      RunResult r = no_folder(log::RunStatus::ABORT_IO, RejectRule::NONE);
      r.recovery_error = std::move(recovery.error);
      return r;
    }
    if (recovery.restored) restored = " (restored from " + run_id + ".trash after an interrupted overwrite)";
  }
  {
    std::error_code ec;
    if (fs::exists(run_dir, ec) && !(spec.overwrite && !spec.cell)) {
      to_stderr("E-CFG OUTPUT_EXISTS " + run_id + ": the run folder exists" + restored);
      return no_folder(log::RunStatus::REJECTED, RejectRule::OUTPUT_EXISTS);
    }
  }

  // 2. The objects that outlive every try block (CH02 2.4.6): the manifest inputs, the bus, the resolved scenario
  //    and unit configurations the run context refers to, and the run context itself, destroyed in reverse.
  RunManifest manifest(spec, shared);
  manifest.set_identity(identity->scenario_id, identity->master_seed, spec.run_index, run_id);
  world::scenario::ResolvedScenario scenario;
  UnitConfigs units;
  std::optional<log::LogSink> bus;
  std::optional<RunContext> rc;
  log::RunStatus status = log::RunStatus::OK;
  std::optional<core::StopRecord> stop;
  const log::LogSinkSetup setup = bus_setup(spec, run_dir, resolved.config ? &*resolved.config : nullptr);

  if (!log::open_work_folder(run_dir)) {
    to_stderr("E-IO OUTPUT_CREATE " + run_id);
    return no_folder(log::RunStatus::ABORT_IO, RejectRule::NONE);
  }
  const fs::path work_dir = log::work_folder(run_dir);
  // The bus is the last object made before the run's try blocks; a failure here (an allocation, a manifest schema
  // that cannot be read) leaves no folder: the work folder goes and the run is the E-IO OUTPUT_CREATE of
  // Algorithm 2.3, so that no exception leaves run_one (CH02 2.4.5).
  try {
    bus.emplace(setup, manifest.inputs(), manifest.manifest_writer(), manifest.model_card_writer());
  } catch (...) {
    bus.reset();
    std::error_code ec;
    fs::remove_all(work_dir, ec);
    to_stderr("E-IO OUTPUT_CREATE " + run_id);
    return no_folder(log::RunStatus::ABORT_IO, RejectRule::NONE);
  }

  try {
    // CH02 Algorithm 2.8: the manifest groups filled "at configuration resolution" (config.*, validation, flags.*,
    // log.*) come from stages S0 - S2, which ran before the start check of the floating-point environment. A run
    // stopped by that check (MXCSR_START) therefore keeps the identity of its configuration, which campaign resume
    // compares (CH12 Algorithm 12.2); it writes no config.resolved.toml.
    const bool configured = resolved.config && !msgs.has_error();
    manifest.set_validation(msgs.messages());
    if (configured) manifest.set_resolved(*resolved.config);
    const std::uint32_t mxcsr_start = check_fp_environment_start();
    manifest.inputs().env.mxcsr_start = mxcsr_start;
    do {   // one pass; `break` is the "goto FINAL" of Algorithm 2.3
      if (!configured) {
        status = log::RunStatus::REJECTED;
        break;
      }
      cfg::ResolvedConfig& c = *resolved.config;
      // run.policy_name and tables.eta_k from S2 (CH12 12.7.5): kept when stage S3 rejects the run.
      manifest.set_run_tables(c);
      const std::string config_text =
          cfg::write_canonical(cfg::config_file_tree(c.tree, cfg::kResolvedFileVersion), cfg::kResolvedFileVersion);
      write_file(work_dir / "config.resolved.toml", config_text, "config.resolved.toml");
      manifest.add_written_file("config.resolved.toml", config_text);

      // Stage S3, then the unit configurations of the run from C and S. The experimental marks S3 found join those of
      // S2 before the manifest flags are taken again (CH10 10.1.6, CH12 12.7.1).
      world::scenario::ScenarioResolverOptions so;
      so.version = cfg::kResolvedFileVersion;
      so.set_list_used = !spec.set_list.empty() || (spec.cell && spec.cell->has_assignments);
      so.schema = &shared.schema();
      so.base_edf = base_edf(spec, shared, opt, files);
      scenario = world::scenario::ScenarioResolver(so).resolve(c, c.master_seed, static_cast<std::uint32_t>(c.run_index), msgs);
      world::scenario::add_scenario_marks(c, scenario);
      manifest.set_flags(c);
      const bool accepted = scenario.ok && build_unit_configs(c, scenario, shared.registry(), units, msgs);
      manifest.set_validation(msgs.messages());
      if (!accepted) {
        status = log::RunStatus::REJECTED;   // scenario.resolved.toml is not written
        break;
      }
      manifest.set_scenario(scenario);
      const std::string scenario_text = world::scenario::full_file_text(scenario, cfg::kResolvedFileVersion);
      write_file(work_dir / "scenario.resolved.toml", scenario_text, "scenario.resolved.toml");
      manifest.add_written_file("scenario.resolved.toml", scenario_text);

      rc.emplace(units, c, scenario, shared, *bus, observer);
      rc->wire();
      if (probe != nullptr) probe->context_ready(*rc);
      const std::string policy_name = rc->plugin_host().policy_name();
      bus->begin_run(log::ManifestView{identity->scenario_id, run_id, policy_name, identity->master_seed,
                                       spec.run_index, setup.level});
      bus->attach(manifest.tap(observer != nullptr ? observer->tap() : nullptr));   // before the first row
      if (observer != nullptr) {
        RunStatic st = rc->run_static();
        st.run_rel_path = run_id;
        // The reasons of the run's manifest, with the S3 marks already in its flags (CH13 13.2.0 indicator).
        st.exploratory_reasons = manifest.exploratory_reasons(setup.level);
        observer->on_run_start(st);
      }
      rc->write_run_start(msgs.messages());
      rc->enqueue_initial_items();              // CH03 3.3.2 steps 1 - 5
      rc->init_plugins();                       // step 6
      const core::EndState end = rc->engine().run();
      if (end == core::EndState::SCENARIO_END) {
        // End check of CH03 EQ-03-022: a mismatch stops the run here with MXCSR_END at T_end; no on_run_ending, no
        // plug-in finalize, no run-end records.
        const std::uint32_t mxcsr_end = platform::read_mxcsr();
        manifest.inputs().env.mxcsr_end = mxcsr_end;
        if ((mxcsr_end & platform::kMxcsrControlMask) != platform::kMxcsrStandard) {
          stop = core::stop_of_mxcsr_end(units.t_end_us, mxcsr_start, mxcsr_end);
          status = log::RunStatus::ABORT_RESOURCE;
          break;
        }
        status = log::RunStatus::OK;
      } else {
        const core::StopPoint at = rc->engine().stop_point();
        stop = core::stop_of_user(at.t_us, at.step_in_instant);
        status = log::RunStatus::ABORT_USER;
      }
      if (observer != nullptr) observer->on_run_ending(status, rc->read_view());   // never after a RunAbort
      if (status == log::RunStatus::OK) rc->finish_run();                          // run-end stage
    } while (false);
  } catch (...) {
    // The table of CH02 2.4b.3. The engine time is -1 until the first instant, T_end in the run-end stage.
    stop = core::stop_of_current_exception(rc ? rc->engine().now() : Time{-1});
    status = status_of(*stop);
  }

  // FINAL: every path that opened the bus. What runs before the finalisation can still fail (an allocation, an
  // observer defect); such a failure of a run that was OK until then stops it by the same table, and a run that had
  // already stopped keeps its first stop.
  std::vector<std::pair<std::string, double>> perf;
  try {
    if (rc) {
      // plugins[] of CH12 12.7.5: the plug-ins whose init returned, also when a later one stopped the run in init.
      manifest.set_plugins(*rc, *resolved.config);
      manifest.set_rng(*rc);
    }
    if (observer != nullptr) perf = observer->perf();
  } catch (...) {
    if (status == log::RunStatus::OK) {
      stop = core::stop_of_current_exception(rc ? rc->engine().now() : Time{-1});
      status = status_of(*stop);
    }
  }
  const log::FinalResult fin = bus->finalize(status, stop ? &*stop : nullptr, perf);
  if (probe != nullptr && rc) probe->context_gone();
  rc.reset();                                            // reverse construction order; no I/O in destructors
  platform::restore_mxcsr(platform::kMxcsrStandard);     // the next run of this thread starts from EQ-03-022
  // The observer gets the stop that the folder records: the finalisation may have turned the run into another
  // status with its own run.stop (a file that could not be closed, a manifest that fails its schema). The folder is
  // final here, so an observer that throws changes nothing of the run; the exception stays inside run_one.
  if (observer != nullptr) {
    try {
      observer->on_run_end(run_end_of(fin, bus->final_stop()));
    } catch (...) {
    }
  }
  RunResult r{fin.status, fin.status == log::RunStatus::REJECTED ? RejectRule::CFG : RejectRule::NONE,
              fin.result_hash, run_id};
  if (fin.status == log::RunStatus::REJECTED) {
    for (const cfg::Message& m : msgs.messages())
      if (m.error()) r.errors.push_back(m.line());
  }
  if (const auto* recorded = bus->final_stop()) r.stop = *recorded;
  r.renamed = fin.renamed;
  if (fin.restore_failed) {
    r.recovery_error = "could not publish the new run or restore the previous run. Previous results are in " +
                       folder_text(log::trash_folder(run_dir)) + ". New results are in " + folder_text(work_dir) +
                       ". Copy the new results before you overwrite the run again.";
  }
  return r;
}

RunResult run_one(const RunSpec& spec, const SharedData& shared, IRunObserver* observer_or_null) {
  return detail::run_one_probed(spec, shared, observer_or_null, nullptr);
}

std::optional<std::string> SnapshotFileSource::read(const fs::path& p) const {
  std::error_code ec;
  const fs::path a = fs::absolute(p, ec);
  const fs::path key = (ec ? p : a).lexically_normal();
  if (const auto it = seen_.find(key); it != seen_.end()) return it->second;
  std::optional<std::string> bytes = cfg::DiskFileSource().read(p);
  seen_.emplace(key, bytes);
  return bytes;
}

}  // namespace sim::app
