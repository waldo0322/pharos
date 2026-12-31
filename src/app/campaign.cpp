// SPDX-License-Identifier: MIT
// src/app/campaign.cpp (sim_app). See campaign.hpp. CH10 10.8, CH03 Algorithm 3.9, CH12 Algorithms 12.2 and 12.5,
// CH12 12.10.
#include "app/campaign.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>

#include "app/platform/platform.hpp"
#include "app/run.hpp"
#include "core/records/codes.hpp"
#include "generated/build_info.hpp"
#include "core/config/values.hpp"
#include "core/hash/sha256.hpp"
#include "core/serial/jcs.hpp"
#include "core/utf8_path.hpp"
#include "log/level.hpp"
#include "log/manifest.hpp"
#include "log/manifest_models.hpp"
#include "log/output_guide.hpp"
#include "log/run_folder.hpp"
#include "log/summary_rows.hpp"
#include "world/scenario/load_estimate.hpp"

namespace sim::app::campaign {

namespace {

namespace cfg = core::config;
namespace fs = std::filesystem;
using serial::TomlValue;

std::string text_at(const cfg::ResolvedConfig& c, std::string_view path, std::string_view fallback = {}) {
  const TomlValue* v = c.find(path);
  return v != nullptr && v->is_string() ? v->as_string() : std::string(fallback);
}
std::int64_t int_at(const cfg::ResolvedConfig& c, std::string_view path, std::int64_t fallback) {
  const TomlValue* v = c.find(path);
  return v != nullptr && v->is_int() ? v->as_int() : fallback;
}
double real_at(const cfg::ResolvedConfig& c, std::string_view path, double fallback) {
  const TomlValue* v = c.find(path);
  if (v == nullptr) return fallback;
  if (v->is_float()) return v->as_float();
  if (v->is_int()) return static_cast<double>(v->as_int());
  return fallback;
}
std::vector<double> reals_at(const cfg::ResolvedConfig& c, std::string_view path, std::vector<double> fallback) {
  const TomlValue* v = c.find(path);
  if (v == nullptr || !v->is_array()) return fallback;
  std::vector<double> out;
  for (const TomlValue& x : v->as_array()) {
    if (x.is_float()) out.push_back(x.as_float());
    else if (x.is_int()) out.push_back(static_cast<double>(x.as_int()));
  }
  return out;
}

cfg::Source file_source(const CampaignFile& f) {
  cfg::Source s;
  s.rank = cfg::SourceRank::kCampaignFile;
  s.where = f.rel_path;
  return s;
}

// CFG_FAIRNESS: the policy keys of 10.5.2.
bool policy_key(std::string_view path) noexcept {
  if (path.starts_with("track_class.")) {
    const std::string_view rest = path.substr(12);
    const auto dot = rest.find('.');
    return dot != std::string_view::npos && dot > 0 && rest.substr(dot) == ".dwells";
  }
  return path.substr(0, 7) == "policy." || path.substr(0, 4) == "alg." || path.substr(0, 11) == "models.ALG-" ||
         path == "models.MDL-RRM-DECOVH-v1";
}

// The leaves of J(C) (objects descended, arrays are leaves) as path -> JCS text.
void leaves(const serial::Value& v, const std::string& prefix, std::map<std::string, std::string>& out) {
  if (v.is_object()) {
    for (const serial::Member& m : v.as_object()) leaves(m.value, prefix.empty() ? m.name : prefix + "." + m.name, out);
    return;
  }
  std::string text;
  if (serial::write_jcs(v, text).ok()) out[prefix] = std::move(text);
}

stats::StatParams stat_params(const cfg::ResolvedConfig& c, std::int64_t master_seed) {
  stats::StatParams p;
  p.master_seed = static_cast<std::uint64_t>(master_seed);
  p.alpha = real_at(c, "evaluation.stat.alpha", p.alpha);
  p.ci_level = real_at(c, "evaluation.stat.ci_level", p.ci_level);
  p.two_stage = text_at(c, "evaluation.stat.two_stage", "ON") == "ON";
  p.runs_stage1 = int_at(c, "evaluation.stat.runs_stage1", p.runs_stage1);
  p.runs_total_stage2 = int_at(c, "evaluation.stat.runs_total_stage2", p.runs_total_stage2);
  p.f_max = real_at(c, "evaluation.cap.f_max", p.f_max);
  return p;
}

std::string decimal(std::int64_t v) { return std::to_string(v); }

// ---------------------------------------------------------------------------------------------------- preparation

class Preparer {
 public:
  Preparer(const SharedData& shared, std::span<const std::string> set_list, bool allow_unknown)
      : shared_(shared), set_list_(set_list), allow_unknown_(allow_unknown) {}

  PrepareResult run(const fs::path& file) {
    PrepareResult res;
    CampaignFileResult fr = read_campaign_file(file, shared_.schema(), files_, shared_.deploy_root());
    res.file_log = fr.log;
    for (const cfg::Message& m : fr.log.messages()) res.lines.push_back(m.line());
    if (!fr.file) {
      res.error = true;
      return res;
    }
    PreparedCampaign pc;
    pc.file = std::move(*fr.file);
    const std::optional<std::int64_t> n_cells = cell_count(pc.file);
    if (!n_cells) {
      pc.campaign_log.error(cfg::Stage::kS1, "CFG_CAMPAIGN", file_source(pc.file), "axis", "-",
                            "the campaign has more than " + std::to_string(kMaxCells) + " cells");
      finish(res, pc);
      return res;
    }
    resolve_cells(pc, *n_cells);
    // A faulty --set keeps its own message, so the check of a possible conflict needs resolved cells.
    if (std::all_of(pc.cells.begin(), pc.cells.end(), [](const PreparedCell& c) { return c.resolved.config.has_value(); }))
      check_command_line(pc.file, set_list_, shared_.schema(), pc.campaign_log);
    if (pc.campaign_log.has_error()) {
      finish(res, pc);
      return res;
    }
    resolve_base(pc);
    campaign_rules(pc);
    finish(res, pc);
    return res;
  }

 private:
  // The static-period tables of campaign.base for the load estimate of stage S3 (CH10 10.5.4), taken once per
  // campaign: the alg.edf.* declarations of the base scenario and its presets (layers 2 - 3) before stage S2 drops
  // the keys of an item outside U, without the cells' layer L4 and without --set, from the bytes the cells were
  // resolved from. Empty when the base declares none.
  void resolve_base(PreparedCampaign& pc) {
    pc.base_edf = world::scenario::base_edf_tables(cfg::ScenarioInput{pc.file.base, std::nullopt},
                                                   shared_.deploy_root(), files_);
  }

  void resolve_cells(PreparedCampaign& pc, std::int64_t n_cells) {
    const CampaignFile& f = pc.file;
    pc.cells.reserve(static_cast<std::size_t>(n_cells));
    for (std::int64_t nu = 0; nu < n_cells; ++nu) {
      PreparedCell c;
      c.cell = nu;
      c.pos = cell_pos(f, nu);
      c.values = cell_values(f, nu);
      c.excluded = excluded(f, shared_.schema(), nu);
      cfg::ResolveOptions opt;
      opt.deploy_root = shared_.deploy_root();
      opt.set_list.assign(set_list_.begin(), set_list_.end());
      opt.campaign_cell = cfg::CampaignCell{nu, c.values};
      opt.master_seed = f.master_seed;
      opt.run_index = f.run_index_base;
      opt.allow_unknown_keys = allow_unknown_;
      opt.plugins = shared_.plugins();
      c.resolved = cfg::resolve_config(cfg::ScenarioInput{f.base, std::nullopt}, opt, shared_.schema(),
                                       shared_.registry(), files_);
      pc.cells.push_back(std::move(c));
    }
  }

  // The S2 rules of the campaign (10.8.1, 10.8.5) on the resolved cells, and the cross-cell rules (10.8.6).
  void campaign_rules(PreparedCampaign& pc) {
    const CampaignFile& f = pc.file;
    const cfg::ResolvedConfig* c0 = nullptr;
    for (const PreparedCell& c : pc.cells) {
      if (c.resolved.config) {
        c0 = &*c.resolved.config;
        break;
      }
    }
    if (c0 == nullptr) return;   // every cell failed S0 - S2; their messages say why
    cfg::ValidationLog& log = pc.campaign_log;
    const cfg::Source src = file_source(f);

    // Runs per cell (10.8.1) and the run-number range r0 + N2 - 1 <= 2^32 - 1.
    pc.params = stat_params(*c0, f.master_seed);
    if (f.cell_kind == CellKind::kDecision) {
      pc.n1 = pc.params.runs_stage1;
      pc.n2 = pc.params.two_stage ? pc.params.runs_total_stage2 : pc.n1;
    } else {
      pc.n1 = pc.n2 = int_at(*c0, "evaluation.stat.runs_look_metric", 50);
    }
    if (f.run_index_base + pc.n2 - 1 > std::int64_t{0xFFFFFFFF}) {
      log.error(cfg::Stage::kS2, "CFG_CAMPAIGN", src, "campaign.run_index_base", decimal(f.run_index_base),
                "the last run number r0 + N2 - 1 = " + decimal(f.run_index_base + pc.n2 - 1) +
                    " exceeds 4294967295");
    }
    pc.criterion = text_at(*c0, "evaluation.cap.criterion", "POOLED") == "PER-CLASS-MAX" ? stats::Criterion::kPerClassMax
                                                                                       : stats::Criterion::kPooled;
    // evaluation.cap.axis: one axis key of this campaign, with numeric values (10.8.1, 10.8.5).
    if (const TomlValue* cap = c0->find("evaluation.cap.axis"); cap != nullptr && cap->is_string()) {
      const std::optional<AxisKeyRef> ref = find_axis_key(f, cap->as_string());
      if (!ref) {
        log.error(cfg::Stage::kS2, "CFG_CAMPAIGN", src, "evaluation.cap.axis", cfg::value_text(*cap),
                  "evaluation.cap.axis is not an axis key of this campaign");
      } else {
        bool numeric = true;
        for (const auto& row : f.axes[ref->axis].values) {
          const TomlValue& v = row[ref->key];
          // The capacity axis accepts integers and integral reals of magnitude below 9e15 (CH10 10.5.2, CH11 EQ-11-027).
          numeric = numeric && (v.is_int() || (v.is_float() && std::trunc(v.as_float()) == v.as_float() &&
                                               std::fabs(v.as_float()) < 9.0e15));
        }
        if (!numeric) {
          log.error(cfg::Stage::kS2, "CFG_CAMPAIGN", src, "evaluation.cap.axis", cfg::value_text(*cap),
                    "the capacity axis needs integers, or reals without a fraction and of magnitude below 9e15");
        } else {
          pc.capacity_key = ref;
        }
      }
    }
    // t1_double (10.8.5): ON exactly when conditions 1 - 2 hold; there is no configuration selector.
    bool any_excluded = false;
    for (const PreparedCell& c : pc.cells) any_excluded = any_excluded || c.excluded;
    if (const std::optional<std::string> bytes = files_.read(f.base)) {
      const serial::TomlParseResult base = serial::parse_toml(*bytes);
      pc.t1_double = base.ok() && t1_double_conditions(f, base.root, any_excluded);
    }
    pc.def_hash = definition_hash(f);
    for (const cfg::InputFile& in : c0->files) pc.base_files.push_back(log::FileDigest{in.rel_path, in.sha256});
    std::sort(pc.base_files.begin(), pc.base_files.end(),
              [](const log::FileDigest& a, const log::FileDigest& b) { return a.path < b.path; });
    cross_cell(pc);
  }

  void cross_cell(PreparedCampaign& pc) {
    cfg::ValidationLog& log = pc.campaign_log;
    // CFG_CAMPDUP (W-CAMPDUP): two cells that run share H_cfg (excluded cells are not compared).
    std::map<std::string, std::int64_t> first_of;
    for (const PreparedCell& c : pc.cells) {
      if (c.excluded || !c.resolved.config) continue;
      const std::string& h = c.resolved.config->config_hash;
      const auto [it, fresh] = first_of.emplace(h, c.cell);
      if (fresh) continue;
      log.warning(cfg::Stage::kCampaign, "CFG_CAMPDUP", cfg::Source::campaign_cell(it->second), "-", "-",
                  "cell " + decimal(c.cell) + " has the same configuration hash " + h.substr(0, 16));
      pc.warnings.push_back(log::warn_campdup(c.cell, h, it->second));
    }
    // CFG_FAIRNESS (POLICY campaigns): cells with the same position on every axis differ only in policy keys.
    if (pc.file.arm_role != ArmRole::kPolicy || pc.file.arms.size() < 2) return;
    std::map<std::vector<std::size_t>, std::vector<const PreparedCell*>> by_axes;
    for (const PreparedCell& c : pc.cells) {
      if (!c.excluded && c.resolved.config) by_axes[c.pos.index].push_back(&c);
    }
    for (const auto& [index, group] : by_axes) {
      std::vector<std::map<std::string, std::string>> flat(group.size());
      for (std::size_t i = 0; i < group.size(); ++i) leaves(serial::to_json(group[i]->resolved.config->tree), "", flat[i]);
      for (std::size_t a = 0; a < group.size(); ++a) {
        for (std::size_t b = a + 1; b < group.size(); ++b) {
          std::set<std::string> paths;
          for (const auto& leaf : flat[a]) paths.insert(leaf.first);
          for (const auto& leaf : flat[b]) paths.insert(leaf.first);
          for (const std::string& path : paths) {
            if (policy_key(path)) continue;
            const auto va = flat[a].find(path);
            const auto vb = flat[b].find(path);
            const bool in_a = va != flat[a].end();
            const bool in_b = vb != flat[b].end();
            if (in_a && in_b && va->second == vb->second) continue;
            // A leaf of one cell only is no difference when the other cell removed it with W-CFGINACTIVE.
            if (!in_b && removed_inactive(*group[b], path)) continue;
            if (!in_a && removed_inactive(*group[a], path)) continue;
            const std::string value_a = in_a ? va->second : std::string("-");
            const std::string value_b = in_b ? vb->second : std::string("-");
            log.error(cfg::Stage::kCampaign, "CFG_FAIRNESS", cfg::Source::campaign_cell(group[a]->cell), path, value_a,
                      "differs from cell " + decimal(group[b]->cell) + " (" + value_b + ") outside the policy keys");
          }
        }
      }
    }
  }

  // True when stage S2 of the cell removed the leaf, or a table above it, with W-CFGINACTIVE (CFG_INACTIVE_KEY at that
  // path, CH10 10.1.4, 10.5.2 CFG_FAIRNESS).
  static bool removed_inactive(const PreparedCell& c, std::string_view leaf) {
    for (const cfg::Message& m : c.resolved.log.messages()) {
      if (m.rule != "CFG_INACTIVE_KEY") continue;
      const std::string_view p = m.path;
      if (leaf == p || (leaf.size() > p.size() && leaf.substr(0, p.size()) == p && leaf[p.size()] == '.')) return true;
    }
    return false;
  }

  void finish(PrepareResult& res, PreparedCampaign& pc) {
    pc.campaign_log.sort();
    bool error = res.file_log.has_error() || pc.campaign_log.has_error();
    for (const PreparedCell& c : pc.cells) {
      if (c.resolved.config && !c.resolved.log.has_error()) continue;   // its warnings are no reason for the refusal
      error = true;
      res.lines.push_back("cell=" + decimal(c.cell));
      for (const cfg::Message& m : c.resolved.log.messages()) res.lines.push_back(m.line());
    }
    for (const cfg::Message& m : pc.campaign_log.messages()) res.lines.push_back(m.line());
    res.error = error;
    res.campaign = std::move(pc);
  }

  const SharedData& shared_;
  std::span<const std::string> set_list_;
  bool allow_unknown_;
  SnapshotFileSource files_;   // the input files of this preparation, each read once
};

// ---------------------------------------------------------------------------------------------------- run folders

fs::path run_dir(const fs::path& out_root, const CampaignFile& f, std::int64_t cell, std::uint32_t run) {
  return out_root / fs::path(run_id(f.id, static_cast<std::uint64_t>(cell), run));
}

// True when the folder is gone afterwards.
bool remove_tree(const fs::path& p) {
  std::error_code ec;
  fs::remove_all(p, ec);
  if (ec) return false;
  return !fs::exists(p, ec) && !ec;
}

std::optional<std::string> read_bytes(const fs::path& p) { return cfg::DiskFileSource().read(p); }

std::string sha256_hex(std::string_view bytes) { return hash::to_hex(hash::sha256(bytes)); }

const serial::Value* member(const serial::Value& v, std::initializer_list<std::string_view> names) {
  const serial::Value* x = &v;
  for (const std::string_view n : names) {
    x = x->find(n);
    if (x == nullptr) return nullptr;
  }
  return x;
}

std::string member_text(const serial::Value& v, std::initializer_list<std::string_view> names) {
  const serial::Value* x = member(v, names);
  if (x == nullptr) return "null";
  if (x->is_string()) return x->as_string();
  std::string out;
  return serial::write_jcs(*x, out).ok() ? out : std::string("-");
}

// The config.files entries a run writes into its own folder (CH12 12.1.4: the resolved files); the scenario file and
// the presets are outside it.
bool run_local(std::string_view path) noexcept {
  return path == "config.resolved.toml" || path == "scenario.resolved.toml";
}

// The sha256 text of a manifest file entry (12.7.6 filedigest and logfile): 64 lower-case hexadecimal digits.
bool sha256_text(std::string_view s) noexcept {
  return s.size() == 64 &&
         std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// --verify-done (Algorithm 12.2): manifest against DONE (its SHA-256, and DONE status and result hash against
// run.status and results.result_hash), every log.files entry and the two resolved files in config.files against the
// bytes of their files, which must exist. Of two config.files entries with the name of a resolved file the last one
// counts, because an input of this name comes first. A run whose config.hash_scenario is the hash of {} wrote no
// scenario.resolved.toml, so an entry of this name is an input. Both lists are required arrays whose every entry has a
// string path and a sha256 of 64 lower-case hexadecimal digits (12.7.6); a missing or malformed list or entry fails
// the check before the files outside the run folder are left out. An OK run writes both resolved files at every log
// level (12.1.2), so its config.files must list them (12.7.1).
bool verify_folder(const fs::path& d, const DoneFile& s) {
  const std::optional<std::string> bytes = read_bytes(d / "manifest.json");
  if (!bytes || sha256_hex(*bytes) != s.manifest_sha256) return false;
  const serial::JsonParseResult m = serial::parse_json(*bytes);
  if (!m.ok) return false;
  const log::DoneLines done{std::string(status_token(s.status)), s.result_hash, s.manifest_sha256};
  if (log::done_contradiction(done, m.value)) return false;
  bool listed_config = false;
  bool listed_scenario = false;
  auto check_list = [&](const serial::Value* list, bool run_local_only) {
    if (list == nullptr || !list->is_array()) return false;
    const auto& files = list->as_array();
    // config.files is read from its end, so the first entry met with a name is the file that the run wrote.
    for (std::size_t i = 0; i < files.size(); ++i) {
      const serial::Value& f = files[run_local_only ? files.size() - 1 - i : i];
      const serial::Value* p = f.find("path");
      const serial::Value* h = f.find("sha256");
      if (p == nullptr || !p->is_string() || h == nullptr || !h->is_string() || !sha256_text(h->as_string()))
        return false;
      if (run_local_only && !run_local(p->as_string())) continue;
      if (run_local_only) {
        if (p->as_string() == "config.resolved.toml") {
          if (listed_config) continue;
          listed_config = true;
        } else {
          if (listed_scenario || member_text(m.value, {"config", "hash_scenario"}) == log::kEmptyObjectHash) continue;
          listed_scenario = true;
        }
      }
      const fs::path file = d / core::path_from_utf8(p->as_string());
      const std::optional<std::string> b = read_bytes(file);
      if (!b || sha256_hex(*b) != h->as_string()) return false;
    }
    return true;
  };
  if (!check_list(member(m.value, {"log", "files"}), false) || !check_list(member(m.value, {"config", "files"}), true))
    return false;
  return s.status != log::RunStatus::OK || (listed_config && listed_scenario);
}

// ---------------------------------------------------------------------------------------------------- execution

struct AggregatePass {
  enum class Kind : std::uint8_t { kWritten, kEnvStop, kIoError };
  Kind kind = Kind::kWritten;
  AggregateResult result;
  std::vector<log::RunStatus> statuses;   // per planned run, plan order
};

class Driver {
 public:
  Driver(const CampaignRequest& req, const SharedData& shared, const LineSink& err) : req_(req), shared_(shared), err_(err) {}

  CampaignOutcome run() {
    wall_start_ = std::chrono::steady_clock::now();
    wall_start_utc_ = platform::utc_now_text();
    if (!main_mxcsr_ok()) return internal_error();
    PrepareResult pr = prepare_campaign(req_.campaign_file, req_.set_list, req_.allow_unknown_keys, shared_);
    if (pr.error) {
      for (const std::string& l : pr.lines) err_(l);
      out_.facts.command_cfg_error = true;
      return finish();
    }
    pc_ = std::move(*pr.campaign);
    out_.campaign_dir = req_.out_root / core::path_from_utf8(pc_.file.id);
    const auto lock = log::lock_output(out_.campaign_dir);
    if (lock.status() != platform::FileLock::Status::held) {
      err_("E-IO OUTPUT_CREATE " + pc_.file.id + ": " + log::lock_refusal(lock, "campaign"));
      return internal_error();
    }
    {
      std::error_code ec;
      fs::create_directories(out_.campaign_dir, ec);
      if (ec) {
        err_("E-IO OUTPUT_CREATE " + pc_.file.id);
        return internal_error();
      }
    }
    threads_ = req_.threads > 0 ? req_.threads : static_cast<std::int32_t>(std::clamp(std::thread::hardware_concurrency(), 1u, 256u));
    for (const PreparedCell& c : pc_.cells) {
      cell_configs_.push_back(c.resolved.config
                                  ? SharedData::CellConfig{*c.resolved.config, c.resolved.log, pc_.base_edf}
                                  : SharedData::CellConfig{});
    }

    // Stage 1.
    plan_ = stage1_plan(pc_);
    if (!execute(plan_)) return finish();
    AggregatePass a1 = aggregate_pass();
    if (a1.kind != AggregatePass::Kind::kWritten) return finish();
    stage1_ = a1.result.decisions;

    // Stage 2 (EQ-10-022): UNDECIDED decision cells, decided from the stage-1 files only.
    if (pc_.file.cell_kind == CellKind::kDecision && pc_.params.two_stage) {
      std::vector<std::int64_t> extend;
      for (const CellDecisionSummary& d : stage1_)
        if (stats::extend_to_stage2(d.decision)) extend.push_back(d.cell);
      out_.stage2_cells = static_cast<std::int64_t>(extend.size());
      const std::vector<PlannedRun> plan2 = stage2_plan(pc_, extend);
      if (!plan2.empty()) {
        plan_.insert(plan_.end(), plan2.begin(), plan2.end());
        if (interrupted()) {
          err_(decimal(static_cast<std::int64_t>(plan2.size())) + " planned stage-2 runs were not started (interrupt)");
          out_.facts.interrupted_with_unstarted_runs = true;
          return finish();
        }
        if (!execute(plan2)) return finish();
        const AggregatePass a2 = aggregate_pass();
        if (a2.kind != AggregatePass::Kind::kWritten) return finish();
      }
    }
    return finish();
  }

 private:
  bool main_mxcsr_ok() {
    if ((platform::read_mxcsr() & platform::kMxcsrControlMask) == platform::kMxcsrStandard) return true;
    err_("E-RES MXCSR_MAIN");
    return false;
  }

  CampaignOutcome internal_error() {
    out_.facts.process_internal_error = true;
    return finish();
  }

  CampaignOutcome finish() {
    for (const log::RunStatus s : out_.planned) {
      if (s == log::RunStatus::REJECTED) out_.facts.any_rejected = true;
      else if (s != log::RunStatus::OK) out_.facts.any_abort = true;
    }
    out_.all_read = out_.planned.size() == plan_.size();
    out_.exit_code = core::exit_code(out_.facts);
    return std::move(out_);
  }

  bool interrupted() const noexcept {
    return req_.interrupts != nullptr && req_.interrupts->load(std::memory_order_relaxed) >= 1;
  }

  // RESUME_PLAN, then the worker threads over the runs to do (Algorithm 3.9). False when the command ends here.
  bool execute(const std::vector<PlannedRun>& plan) {
    if (!main_mxcsr_ok()) {   // Algorithm 3.9: before any folder or file of this pass is written
      out_.facts.process_internal_error = true;
      return false;
    }
    ResumeResult rr = resume_plan(pc_, req_.out_root, plan, shared_, req_.rerun_aborted, req_.verify_done);
    if (rr.mismatch) {
      err_(*rr.mismatch);
      out_.facts.command_cfg_error = true;
      return false;
    }
    if (rr.io_error) {
      err_(*rr.io_error);
      out_.facts.process_internal_error = true;
      return false;
    }
    for (auto& [key, stop] : rr.prev) prev_[key] = stop;
    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> started{0};
    std::atomic<bool> failed{false};
    std::atomic<bool> stop{false};
    std::mutex progress;
    std::vector<PlannedRun> no_folder;   // runs whose run_one returned without a run folder of its own
    auto worker = [&]() {
      for (;;) {
        if (interrupted() || stop.load()) return;
        const std::size_t i = next.fetch_add(1);
        if (i >= rr.todo.size()) return;
        started.fetch_add(1);
        const PlannedRun& p = rr.todo[i];
        try {
          const PreparedCell& cell = pc_.cells[static_cast<std::size_t>(p.cell)];
          SharedData local(shared_);
          local.cell = &cell_configs_[static_cast<std::size_t>(p.cell)];
          RunSpec spec{};
          spec.mode = RunMode::CAMPAIGN;
          spec.scenario_file = pc_.file.base;
          std::optional<std::string> arm;
          if (cell.pos.arm) arm = pc_.file.arms[*cell.pos.arm].name;
          spec.cell = CampaignCellRef{pc_.file.id, static_cast<std::uint64_t>(p.cell), p.stage, arm,
                                      static_cast<std::uint32_t>(pc_.file.run_index_base), !cell.values.empty()};
          spec.set_list = req_.set_list;
          spec.master_seed = pc_.file.master_seed;
          spec.run_index = p.run;
          spec.out_root = req_.out_root;
          spec.overwrite = false;
          spec.allow_unknown_keys = req_.allow_unknown_keys;
          spec.threads = threads_;
          const RunResult r = run_one(spec, local, nullptr);
          const std::lock_guard<std::mutex> lock(progress);
          if (r.run_id.empty()) no_folder.push_back(p);
          if (req_.on_run_done) req_.on_run_done(p.cell, p.run, r.status);
        } catch (...) {
          failed.store(true);
        }
      }
    };
    const std::size_t n = std::min<std::size_t>(static_cast<std::size_t>(threads_), std::max<std::size_t>(rr.todo.size(), 1));
    const std::size_t running = run_pool(n, stop, [&] { return std::thread(worker); });
    if (running < n) {
      err_("E-RES INTERNAL a campaign worker thread could not be started");
      out_.facts.process_internal_error = true;
      return false;
    }
    if (failed.load()) {
      err_("E-RES INTERNAL a campaign worker failed outside run_one");
      out_.facts.process_internal_error = true;
      return false;
    }
    if (!no_folder.empty()) {
      // The run left no folder of its own: the folder of (cell, run) is not this run's (CH12 12.10.4 AGGREGATE_DONE).
      std::sort(no_folder.begin(), no_folder.end(), [](const PlannedRun& a, const PlannedRun& b) {
        return std::pair(a.cell, a.run) < std::pair(b.cell, b.run);
      });
      for (const PlannedRun& p : no_folder) {
        err_("E-IO AGGREGATE_DONE " + run_id(pc_.file.id, static_cast<std::uint64_t>(p.cell), p.run) +
             ": the run produced no run folder");
      }
      out_.facts.process_internal_error = true;
      return false;
    }
    if (started.load() < rr.todo.size()) {
      err_(decimal(static_cast<std::int64_t>(rr.todo.size() - started.load())) +
           " planned runs were not started (interrupt)");
      out_.facts.interrupted_with_unstarted_runs = true;
      return false;
    }
    return true;
  }

  // Algorithm 12.5 over plan_ and the campaign-level files (12.10.1).
  AggregatePass aggregate_pass() {
    AggregatePass pass;
    if (!main_mxcsr_ok()) {
      out_.facts.process_internal_error = true;
      pass.kind = AggregatePass::Kind::kIoError;
      return pass;
    }
    AggregateInput in = aggregate_input();
    // Cells of a paired comparison: a stopped run there needs its scenario target count (12.10.4).
    std::set<std::int64_t> pair_cells;
    for (const PairDecl& p : in.pairs) {
      for (const PreparedCell& c : pc_.cells) {
        if (!c.pos.arm) continue;
        const std::string& arm = pc_.file.arms[*c.pos.arm].name;
        if (arm == p.base || std::find(p.arms.begin(), p.arms.end(), arm) != p.arms.end()) pair_cells.insert(c.cell);
      }
    }
    std::vector<log::CampaignRunRef> finalize_failures;
    std::vector<std::string> env_lines;
    out_.planned.clear();
    out_.first_failure.clear();
    std::map<std::int64_t, std::vector<PlannedRun>> by_cell;
    // First pass over every planned run: DONE and the manifest only (status, stop, environment cause).
    for (const PlannedRun& p : plan_) {
      by_cell[p.cell].push_back(p);
      const fs::path d = run_dir(req_.out_root, pc_.file, p.cell, p.run);
      std::error_code ec;
      if (!fs::exists(d, ec) && fs::exists(log::work_folder(d) / "DONE", ec)) {
        // The final rename of Algorithm 12.1 failed; retry it once with the same rule (12.10.4).
        finalize_failures.push_back(log::CampaignRunRef{p.cell, p.run});
        (void)log::publish_run_folder(d, false);
      }
      const RunRead rr = read_run_folder(d, p.cell, p.run, p.stage, false, false);
      if (rr.kind == RunRead::Kind::kNoDone) {
        err_("E-IO AGGREGATE_DONE " + run_id(pc_.file.id, static_cast<std::uint64_t>(p.cell), p.run) +
             ": no run folder with a valid DONE");
        out_.facts.process_internal_error = true;
        pass.kind = AggregatePass::Kind::kIoError;
        return pass;
      }
      if (rr.kind == RunRead::Kind::kMismatch) {
        err_("E-IO AGGREGATE_HASH " + run_id(pc_.file.id, static_cast<std::uint64_t>(p.cell), p.run) + ": " +
             rr.detail);
        out_.facts.process_internal_error = true;
        pass.kind = AggregatePass::Kind::kIoError;
        return pass;
      }
      out_.planned.push_back(rr.data.status);
      if (rr.data.status != log::RunStatus::OK && out_.first_failure.empty()) {
        const PreparedCell& cell = pc_.cells[static_cast<std::size_t>(p.cell)];
        const std::u8string folder = fs::path(d).make_preferred().u8string();
        out_.first_failure = std::string(status_token(rr.data.status)) +
                             (cell.pos.arm ? " arm=" + pc_.file.arms[*cell.pos.arm].name : std::string()) +
                             " run_index=" + decimal(p.run) + (rr.reason.empty() ? "" : " " + rr.reason) + " " +
                             std::string(folder.begin(), folder.end());
      }
      if (environment_stop(rr.stop.status, rr.stop.rule)) {
        const auto it = prev_.find({p.cell, p.run});
        const bool repeated = it != prev_.end() && it->second == rr.stop;
        env_lines.push_back(std::string(repeated ? "REPEATED" : "ENV_STOP") + " c" + decimal(p.cell) + " r" +
                            decimal(p.run) + " " + std::string(status_token(rr.stop.status)) + " " + rr.stop.rule +
                            " t=" + rr.stop.t_us);
      }
    }
    if (!env_lines.empty()) {
      for (const std::string& l : env_lines) err_(l);
      pass.kind = AggregatePass::Kind::kEnvStop;
      return pass;
    }
    // The cells are read one at a time, with the CSV checks of 12.10.4 (Algorithm 12.5).
    const bool decision_campaign = pc_.file.cell_kind == CellKind::kDecision;
    in.load = [&](std::int64_t cell) {
      std::vector<RunData> runs;
      for (const PlannedRun& p : by_cell[cell]) {
        const fs::path d = run_dir(req_.out_root, pc_.file, p.cell, p.run);
        const std::optional<DoneFile> done = read_done(d);
        const bool stopped = done && done->status != log::RunStatus::OK && done->status != log::RunStatus::REJECTED;
        RunRead rr = read_run_folder(d, p.cell, p.run, p.stage, true,
                                     stopped && (decision_campaign || pair_cells.count(p.cell) != 0));
        if (rr.kind != RunRead::Kind::kOk) {
          throw AggregateReadError(run_id(pc_.file.id, static_cast<std::uint64_t>(p.cell), p.run) + ": " + rr.detail);
        }
        runs.push_back(std::move(rr.data));
      }
      return runs;
    };
    try {
      pass.result = aggregate(in);
    } catch (const stats::StatsError& e) {
      err_(std::string("E-RES AGGREGATE ") + e.rule);
      out_.facts.process_internal_error = true;
      pass.kind = AggregatePass::Kind::kIoError;
      return pass;
    } catch (const AggregateReadError& e) {
      err_(std::string("E-IO AGGREGATE_HASH ") + e.what());
      out_.facts.process_internal_error = true;
      pass.kind = AggregatePass::Kind::kIoError;
      return pass;
    }
    if (!write_outputs(pass.result, finalize_failures)) {
      out_.facts.process_internal_error = true;
      pass.kind = AggregatePass::Kind::kIoError;
      return pass;
    }
    out_.aggregated = true;
    return pass;
  }

  AggregateInput aggregate_input() const {
    AggregateInput in;
    for (const Axis& a : pc_.file.axes) in.axis_sizes.push_back(a.values.size());
    for (const Arm& a : pc_.file.arms) in.arms.push_back(a.name);
    in.decision = pc_.file.cell_kind == CellKind::kDecision;
    in.params = pc_.params;
    in.criterion = pc_.criterion;
    if (pc_.capacity_key && in.decision) {
      CapacityAxis cap;
      cap.axis = pc_.capacity_key->axis;
      for (const auto& row : pc_.file.axes[cap.axis].values) {
        const TomlValue& v = row[pc_.capacity_key->key];
        cap.n.push_back(v.is_int() ? v.as_int() : static_cast<std::int64_t>(v.as_float()));
      }
      in.capacity = std::move(cap);
    }
    for (const Pair& p : pc_.file.pairs) {
      PairDecl d{p.hypothesis, p.base, p.arms, p.metrics};
      if (d.arms.empty()) {
        for (const Arm& a : pc_.file.arms)
          if (a.name != p.base) d.arms.push_back(a.name);
      }
      in.pairs.push_back(std::move(d));
    }
    for (const PreparedCell& c : pc_.cells) in.cells.push_back(cell_setup(c));
    in.stage1_runs = pc_.n1;
    in.run_index_base = pc_.file.run_index_base;
    return in;
  }

  CellSetup cell_setup(const PreparedCell& c) const {
    CellSetup s;
    s.cell = c.cell;
    if (c.pos.arm) s.arm = pc_.file.arms[*c.pos.arm].name;
    s.excluded = c.excluded;
    s.axis_index = c.pos.index;
    const cfg::ResolvedConfig& rc = *c.resolved.config;
    s.acc = text_at(rc, "evaluation.acc.sample_set", "MAINTAINED") == "PRE-FAILURE" ? stats::AccSampleSet::kPreFailure
                                                                                   : stats::AccSampleSet::kMaintained;
    s.cost = text_at(rc, "evaluation.cost.sample_set", "MAINTAINED") == "ALL" ? stats::CostSampleSet::kAll
                                                                           : stats::CostSampleSet::kMaintained;
    s.rt_quantiles = reals_at(rc, "evaluation.rt.quantiles", s.rt_quantiles);
    const std::vector<double> tau = reals_at(rc, "evaluation.survival.report_times_s", {60.0, 120.0, 180.0});
    // Round report times in seconds to the nearest microsecond with llround.
    for (const double t : tau) s.report_times_us.push_back(std::llround(t * 1.0e6));
    s.survival_metrics = survival_metric_list(tau.size());
    for (const core::records::SummaryRowDef& d : log::summary_row_set()) {
      SummaryRow r;
      if (d.e != 0) r.e = d.e;
      r.metric = std::string(d.metric);
      r.group = std::string(d.group);
      r.form = std::string(core::records::token(d.form));
      s.fixed_rows.push_back(std::move(r));
    }
    // Search occupancy uses only the timing keys, even in a cell rejected during antenna setup.
    world::scenario::ScenarioEnv timing;
    const auto search = rc.variant_of("MDL-RRM-SEARCH-v1");
    if (search == "SCHEDULED") {
      timing.search = world::scenario::SearchVariant::SCHEDULED;
      timing.ref.dwell_time_us = int_at(rc, "radar.dwell_time_us", timing.ref.dwell_time_us);
      timing.beam_switch_us = int_at(rc, "radar.beam_switch_us", 0);
      timing.frame_us = int_at(rc, "search.frame_us", 0);
      timing.dwells_per_frame = int_at(rc, "search.dwells_per_frame", 0);
    } else if (search == "RESERVED") {
      timing.search = world::scenario::SearchVariant::RESERVED;
      timing.block_us = int_at(rc, "search.block_us", 0);
      timing.block_period_us = int_at(rc, "search.block_period_us", 0);
    }
    s.rho_s = world::scenario::search_occupancy(timing);
    return s;
  }

  // The five batch files, README.txt and campaign_manifest.json, each written as <file>.part and renamed (12.10.4).
  bool write_outputs(const AggregateResult& r, const std::vector<log::CampaignRunRef>& finalize_failures) {
    struct Out {
      std::string_view name;
      BatchText text;
    };
    const Out files[] = {{"batch_capacity.csv", batch_capacity_csv(r.capacity)},
                         {"batch_cells.csv", batch_cells_csv(r.cells)},
                         {"batch_pairs.csv", batch_pairs_csv(r.pairs)},
                         {"batch_runs.csv", r.runs_csv},
                         {"batch_timeseries.csv", batch_timeseries_csv(r.timeseries)}};
    log::CampaignManifestInputs m = manifest_inputs(r, finalize_failures);
    for (const Out& f : files) {
      if (!write_file(f.name, f.text.text)) return false;
      m.batch_files.push_back(log::BatchFile{std::string(f.name), f.text.rows, sha256_hex(f.text.text)});
    }
    std::string schema_error;
    const std::optional<serial::JsonSchema> schema =
        log::load_embedded_schema(log::kCampaignManifestSchemaPath, &schema_error);
    if (!schema) {
      err_("E-RES SCHEMA_EMBEDDED " + schema_error);
      return false;
    }
    const log::CampaignManifestResult mr = log::write_campaign_manifest(m, *schema);
    if (!mr.schema_ok || mr.bytes.empty()) {
      err_("E-IO MANIFEST_SCHEMA campaign_manifest.json " + mr.failure_path);
      return false;
    }
    std::vector<std::string_view> names{"campaign_manifest.json"};
    for (const Out& f : files) names.push_back(f.name);
    std::string guide = log::output_guide(names);
    bool first = true;
    for (const auto& pair : r.pairs) {
      if (pair.comparable) continue;
      if (first) guide += "\nPairs that cannot be ranked (batch_pairs.csv)\n";
      first = false;
      const auto& row = pair.row;
      guide += row.hypothesis + " cells " + std::to_string(row.cell_a) + " and " + std::to_string(row.cell_b) +
               " " + row.metric + "  " + pair.reason + "\n";
    }
    return write_file("README.txt", guide) && write_file("campaign_manifest.json", mr.bytes);
  }

  bool write_file(std::string_view name, std::string_view bytes) {
    const fs::path target = out_.campaign_dir / fs::path(name);
    const fs::path part = out_.campaign_dir / fs::path(std::string(name) + ".part");
    {
      std::ofstream os(part, std::ios::binary | std::ios::trunc);
      if (os.is_open()) os.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      os.close();
      if (os.fail()) {
        err_("E-IO FILE_WRITE " + std::string(name));
        return false;
      }
    }
    std::error_code ec;
    fs::remove(target, ec);   // the stage-1 file before its stage-2 rewrite
    if (!platform::rename_write_through(part, target).ok()) {
      err_("E-IO FILE_RENAME " + std::string(name));
      return false;
    }
    return true;
  }

  log::CampaignManifestInputs manifest_inputs(const AggregateResult& r,
                                              const std::vector<log::CampaignRunRef>& finalize_failures) const {
    namespace bi = build_info;
    log::CampaignManifestInputs m;
    m.tool.name = std::string(bi::kToolName);
    m.tool.spec_version = shared_.spec_version();
    if (bi::kCodeHasTag) m.tool.tag = std::string(bi::kCodeTag);
    m.tool.commit = std::string(bi::kCodeCommit);
    m.tool.dirty = bi::kCodeDirty;
    m.build.config = std::string(bi::kBuildConfig);
    m.build.msc_full_ver = std::string(bi::kMscFullVer);
    m.build.windows_sdk = std::string(bi::kWindowsSdk);
    m.build.crt_link = std::string(bi::kCrtLink);
    m.build.compile_options = std::string(bi::kCompileOptions);
    m.build.cmake_version = std::string(bi::kCmakeVersion);
    m.build.generator = std::string(bi::kGenerator);
    m.build.exe_sha256 = shared_.exe_sha256;

    const CampaignFile& f = pc_.file;
    const cfg::ResolvedConfig& c0 = first_config();
    log::CampaignDefinition& d = m.campaign;
    d.id = f.id;
    d.file_sha256 = f.file_sha256;
    d.def_hash = pc_.def_hash;
    d.base_files = pc_.base_files;
    d.master_seed = f.master_seed;
    d.cell_kind = std::string(token(f.cell_kind));
    d.run_index_base = f.run_index_base;
    d.runs_per_cell = pc_.n1;
    d.runs_total = pc_.n2;
    d.log_level = log::parse_level(text_at(c0, "logging.level", "L1")).value_or(log::LogLevel::L1);
    d.detail_runs_per_cell = int_at(c0, "logging.detail_runs_per_cell", 2);
    for (const Axis& a : f.axes) {
      log::CampaignAxis x;
      x.keys = a.keys;
      for (const auto& row : a.values) {
        if (!a.zipped) {
          x.values.push_back(serial::to_json(row.front()));
          continue;
        }
        serial::Value arr = serial::Value::array();
        for (const TomlValue& v : row) arr.push_back(serial::to_json(v));
        x.values.push_back(std::move(arr));
      }
      d.axes.push_back(std::move(x));
    }
    for (const Arm& a : f.arms) {
      log::CampaignArm x;
      x.name = a.name;
      for (const SetItem& it : a.set) x.set.push_back(log::CampaignSetItem{it.key, serial::to_json(it.value)});
      d.arms.push_back(std::move(x));
    }
    d.t1_double = pc_.t1_double;

    std::map<std::int64_t, const CellDecisionSummary*> final_decision;
    for (const CellDecisionSummary& s : r.decisions) final_decision[s.cell] = &s;
    for (const PreparedCell& c : pc_.cells) {
      log::CampaignCellRecord rec;
      rec.cell = c.cell;
      if (c.pos.arm) rec.arm = f.arms[*c.pos.arm].name;
      rec.values = cell_axis_values(f, c.cell);
      rec.config_hash = c.resolved.config->config_hash;
      rec.excluded = c.excluded;
      for (std::size_t i = 0; i < plan_.size() && i < out_.planned.size(); ++i) {
        if (plan_[i].cell != c.cell) continue;
        if (plan_[i].stage == 1) ++rec.n_stage1;
        else ++rec.n_stage2;
        if (out_.planned[i] == log::RunStatus::REJECTED) ++rec.n_rejected;
      }
      if (const auto it = final_decision.find(c.cell); it != final_decision.end()) {
        rec.decision = std::string(stats::token(it->second->decision));
      }
      m.cells.push_back(std::move(rec));
    }
    if (f.cell_kind == CellKind::kDecision && pc_.params.two_stage) {
      std::vector<log::Stage2Cell> cells;
      for (const CellDecisionSummary& s : stage1_.empty() ? r.decisions : stage1_) {
        log::Stage2Cell x;
        x.cell = s.cell;
        x.criterion = std::string(stats::token(pc_.criterion));
        x.decision1 = std::string(stats::token(s.decision));
        if (pc_.criterion == stats::Criterion::kPooled) {
          x.lower = s.lower;
          x.upper = s.upper;
        }
        x.n_stopped = s.n_stopped;
        x.add_runs = stats::extend_to_stage2(s.decision) ? pc_.n2 - pc_.n1 : 0;
        cells.push_back(std::move(x));
      }
      m.stage2 = std::move(cells);
    }
    m.runs = r.hash_runs;
    m.mixed_build = r.mixed_build;
    m.warnings = pc_.warnings;
    m.warnings.insert(m.warnings.end(), r.warnings.begin(), r.warnings.end());
    m.env.threads = threads_;
    m.env.cpu_model = platform::cpu_model();
    m.env.os = platform::os_string();
    m.env.wall_start_utc = wall_start_utc_;
    m.env.wall_end_utc = platform::utc_now_text();
    m.env.wall_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_start_).count();
    m.env.finalize_failures = finalize_failures;
    return m;
  }

  const cfg::ResolvedConfig& first_config() const {
    for (const PreparedCell& c : pc_.cells)
      if (c.resolved.config) return *c.resolved.config;
    return *pc_.cells.front().resolved.config;
  }

  const CampaignRequest& req_;
  const SharedData& shared_;
  const LineSink& err_;
  PreparedCampaign pc_;
  std::vector<SharedData::CellConfig> cell_configs_;
  std::vector<PlannedRun> plan_;
  std::vector<CellDecisionSummary> stage1_;
  std::map<std::pair<std::int64_t, std::uint32_t>, StopTriple> prev_;
  std::int32_t threads_ = 1;
  std::chrono::steady_clock::time_point wall_start_;
  std::string wall_start_utc_;
  CampaignOutcome out_;
};

}  // namespace

PrepareResult prepare_campaign(const fs::path& campaign_file, std::span<const std::string> set_list,
                               bool allow_unknown_keys, const SharedData& shared) {
  return Preparer(shared, set_list, allow_unknown_keys).run(campaign_file);
}

std::vector<PlannedRun> stage1_plan(const PreparedCampaign& c) {
  std::vector<PlannedRun> plan;
  for (const PreparedCell& cell : c.cells) {
    if (cell.excluded) continue;
    for (std::int64_t j = 0; j < c.n1; ++j) {
      plan.push_back(PlannedRun{cell.cell, static_cast<std::uint32_t>(stage1_run(c.file.run_index_base, j)), 1});
    }
  }
  return plan;
}

std::vector<PlannedRun> stage2_plan(const PreparedCampaign& c, std::span<const std::int64_t> cells) {
  std::vector<PlannedRun> plan;
  std::vector<std::int64_t> sorted(cells.begin(), cells.end());
  std::sort(sorted.begin(), sorted.end());
  for (const std::int64_t cell : sorted) {
    for (std::int64_t j = 0; j < c.n2 - c.n1; ++j) {
      plan.push_back(PlannedRun{cell, static_cast<std::uint32_t>(stage2_run(c.file.run_index_base, c.n1, j)), 2});
    }
  }
  return plan;
}

ResumeResult resume_plan(const PreparedCampaign& c, const fs::path& out_root, std::span<const PlannedRun> plan,
                         const SharedData& shared, bool rerun_aborted, bool verify_done) {
  ResumeResult res;
  // Pass 1: identity of every finished run, before any run starts and before any folder is deleted.
  for (const PlannedRun& p : plan) {
    const fs::path d = run_dir(out_root, c.file, p.cell, p.run);
    if (!read_done(d)) continue;
    const std::optional<std::string> bytes = read_bytes(d / "manifest.json");
    // Skip the identity comparison for an unreadable manifest. Pass 2 schedules the run again (CH12 12.1.4).
    if (!bytes) continue;
    const serial::JsonParseResult m = serial::parse_json(*bytes);
    if (!m.ok) continue;
    const std::string& h_cfg = c.cells[static_cast<std::size_t>(p.cell)].resolved.config->config_hash;
    struct Field {
      std::string_view name;
      std::string have;
      std::string want;
    };
    const serial::Value* ri = member(m.value, {"run", "run_index"});
    const Field fields[] = {
        {"config.hash_cell", member_text(m.value, {"config", "hash_cell"}), h_cfg},
        {"run.master_seed", member_text(m.value, {"run", "master_seed"}), decimal(c.file.master_seed)},
        {"run.run_index", ri != nullptr && ri->is_int() ? decimal(ri->as_int()) : std::string("-"), decimal(p.run)},
        {"build.exe_sha256", member_text(m.value, {"build", "exe_sha256"}), shared.exe_sha256},
        {"registry.hash", member_text(m.value, {"registry", "hash"}), std::string(shared.registry().hash_hex())},
    };
    for (const Field& f : fields) {
      if (f.have == f.want) continue;
      res.mismatch = "E-CFG RESUME_MISMATCH campaign:c" + decimal(p.cell) + " " + std::string(f.name) + " = \"" +
                     f.have + "\": run " + decimal(p.run) + " of this folder was made by another plan, executable " +
                     "or registry (expected \"" + f.want + "\")";
      return res;
    }
  }
  // Pass 2: the runs to execute. A folder that has to go and cannot be deleted ends the pass: its run could not
  // write its new folder, and the aggregation would read the old one.
  const auto delete_or_fail = [&](const fs::path& folder, const PlannedRun& p) {
    if (remove_tree(folder)) return true;
    res.io_error = "E-IO RESUME_DELETE " + run_id(c.file.id, static_cast<std::uint64_t>(p.cell), p.run) +
                   ": the folder of the run cannot be deleted";
    return false;
  };
  for (const PlannedRun& p : plan) {
    const fs::path d = run_dir(out_root, c.file, p.cell, p.run);
    std::error_code ec;
    if (fs::exists(log::work_folder(d), ec) && !delete_or_fail(log::work_folder(d), p)) return res;
    if (!fs::exists(d, ec)) {
      res.todo.push_back(p);
      continue;
    }
    const std::optional<DoneFile> s = read_done(d);
    const std::optional<std::string> bytes = s ? read_bytes(d / "manifest.json") : std::nullopt;
    const serial::JsonParseResult m = bytes ? serial::parse_json(*bytes) : serial::JsonParseResult{};
    if (!s || !m.ok || (verify_done && !verify_folder(d, *s))) {
      if (!delete_or_fail(d, p)) return res;
      res.todo.push_back(p);
      continue;
    }
    if (s->status == log::RunStatus::OK || s->status == log::RunStatus::REJECTED) continue;
    const StopTriple stop{s->status, member_text(m.value, {"run", "stop", "rule"}),
                          member_text(m.value, {"run", "stop", "t_us"})};
    if (environment_stop(s->status, stop.rule) || rerun_aborted) {
      res.prev[{p.cell, p.run}] = stop;
      if (!delete_or_fail(d, p)) return res;
      res.todo.push_back(p);
    }
  }
  return res;
}

CampaignOutcome run_campaign(const CampaignRequest& req, const SharedData& shared, const LineSink& err) {
  return Driver(req, shared, err).run();
}

}  // namespace sim::app::campaign
