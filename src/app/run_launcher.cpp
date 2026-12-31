// SPDX-License-Identifier: MIT
// src/app/run_launcher.cpp -- see run_launcher.hpp. CH13 Algorithm 13.4, 13.1.3; CH02 Algorithm 2.3.
#include "core/config/writer.hpp"
#include "app/run_launcher.hpp"

#include <set>
#include <utility>

#include <pharos/geo.hpp>

#include "app/run_static.hpp"
#include "app/scenario_check.hpp"
#include "core/utf8_path.hpp"
#include "generated/build_info.hpp"
#include "log/run_folder.hpp"
#include "gui/model/shell_core.hpp"
#include "gui/replay/run_static_build.hpp"

namespace sim::app {

namespace {

namespace fs = std::filesystem;

std::string utf8_of(const fs::path& p) {
  const std::u8string u = p.u8string();
  return std::string(u.begin(), u.end());
}

}  // namespace

fs::path gui_out_folder(std::string_view out_root_utf8, std::string_view config_hash, const fs::path& base_dir) {
  fs::path root = core::path_from_utf8(out_root_utf8);
  if (root.is_relative()) root = base_dir / root;
  if (config_hash.size() < 12) return root;
  // EQ-13-006: <out_root>/h<first 12 hex digits of H_cfg>. operator/ adds no separator after a trailing one.
  return root / fs::path(std::u8string(u8"h") + std::u8string(config_hash.begin(), config_hash.begin() + 12));
}

RunSpec gui_run_spec(const gui::StartRequest& req, const fs::path& base_dir) {
  RunSpec spec{};
  spec.mode = RunMode::GUI;
  spec.scenario_file = core::path_from_utf8(req.scenario_file);
  spec.presets_search_roots = {};       // as --run: the deploy root of SharedData (CH10 10.1.2)
  spec.cell = std::nullopt;
  if (req.policy_assignment) spec.set_list.push_back(*req.policy_assignment);
  spec.master_seed = req.master_seed;
  spec.run_index = req.run_index;
  spec.out_root = gui_out_folder(req.out_root, req.config_hash, base_dir);
  spec.overwrite = req.overwrite;
  spec.allow_unknown_keys = false;
  return spec;
}

gui::EngineSession::RunFn RunLauncher::make_run(const gui::StartRequest& req) {
  const RunSpec spec = gui_run_spec(req, opt_.base_dir);
  const GuiObserverConfig cfg{req.speed_pm, opt_.compute_checksum};
  const SharedData* shared = &shared_;
  return [spec, cfg, shared, scenario = req.scenario_id, policy = req.display_policy](gui::EngineChannels& ch) {
    GuiObserver observer(ch, cfg);
    gui::RunOutcome out;
    out.result = run_one(spec, *shared, &observer);   // the same function as --run (CH02 Algorithm 2.3)
    const auto& end = observer.run_end();
    auto& diagnosis = out.diagnosis;
    diagnosis.scenario = scenario;
    diagnosis.policy = policy;
    diagnosis.seed = spec.master_seed.value_or(-1);
    diagnosis.run_index = spec.run_index;
    if (!scenario.empty() && diagnosis.seed >= 0)
      diagnosis.destination = utf8_of(spec.out_root / log::single_run_folder(scenario, diagnosis.seed, spec.run_index));
    if (end && end->stop) {
      const auto& stop = *end->stop;
      diagnosis.stop = gui::StopInfo{stop.t_us, stop.code, stop.rule, stop.message};
      diagnosis.operation = stop.rule;
    } else if (!end && out.result.status == log::RunStatus::ABORT_IO && out.result.run_id.empty()) {
      if (out.result.recovery_error.empty()) {
        diagnosis.operation = "OUTPUT_CREATE";
        diagnosis.stop = gui::StopInfo{-1, "E-IO", "OUTPUT_CREATE",
            out.result.output_error.empty() ? "PHAROS could not create the output folder or initialize its files."
                                            : out.result.output_error};
      } else {   // the folders of an earlier overwrite kept the run from starting: no rule belongs to this
        diagnosis.stop = gui::StopInfo{-1, "E-IO", {}, out.result.recovery_error};
      }
    }
    out.perf = observer.last_perf();
    if (!out.result.run_id.empty()) {   // the run_id's '/' as the platform separator: one form of the path on screen
      out.run_folder = utf8_of((spec.out_root / core::path_from_utf8(out.result.run_id)).make_preferred());
    }
    return out;
  };
}

ScenarioStageResult WorldScenarioStage::run(const core::config::ResolvedConfig& c,
                                            const core::config::ScenarioInput& input, const fs::path& deploy_root,
                                            const core::config::FileSource& files, std::int64_t master_seed,
                                            std::uint32_t run_index, const std::atomic<bool>& cancel,
                                            core::config::ValidationLog& log) const {
  namespace scn = world::scenario;
  ScenarioStageResult out;
  if (cancel.load(std::memory_order_acquire)) {
    out.cancelled = true;
    return out;
  }
  scn::ScenarioResolverOptions o;
  o.version = version_;
  o.schema = schema_;
  o.keep_grids = true;
  // The base tables of the load estimate (CH10 10.5.4): the layer 2 - 3 declarations of the edited scenario, read
  // as run_one reads them for a run of the same file.
  o.base_edf = scn::base_edf_tables(input, deploy_root, files);
  const scn::ResolvedScenario s = check_s3(c, master_seed, run_index, std::move(o), log, &cancel);
  if (s.cancelled || cancel.load(std::memory_order_acquire)) {
    out.cancelled = true;
    return out;
  }
  out.ok = s.ok;
  out.scenario_hash = s.scenario_hash;
  out.experimental_marks = s.experimental_marks;
  // The targets of a resolved file keep the name of their group in origin, but the file itself declares no group.
  std::set<std::string> declared;
  if (const auto* groups = c.tree.find("target_group"); groups && groups->is_array())
    for (const auto& group : groups->as_array())
      if (const auto* name = group.find("name"); name && name->is_string()) declared.insert(name->as_string());
  if (const auto* targets = s.tree.find("target"); targets && targets->is_array()) {
    for (const auto& target : targets->as_array()) {
      const auto* group = target.find_path("origin.group");
      const auto* id = target.find("id");
      if (group && group->is_string() && declared.contains(group->as_string()) && id && id->is_int())
        out.source_groups.emplace(id->as_int(), group->as_string());
    }
  }
  if (!s.ok || s.env == nullptr) return out;
  PreviewInputs in;
  in.grid_us = scn::kCheckGridUs;
  in.t_end_us = s.env->t_end_us;
  in.load_estimated = s.load.has_value();
  if (in.load_estimated) in.u_scn = s.load_series.u;
  for (std::size_t i = 0; i < s.grids.size() && i < s.targets.size(); ++i) {
    const scn::TargetGrid& g = s.grids[i];
    const scn::ScenarioTarget& t = s.targets[i];
    PreviewTargetInput p;
    p.target_id = static_cast<std::int64_t>(g.id);
    p.name = t.name;
    p.track_class = t.track_class;
    p.m0 = g.m0;
    p.t_stop_us = g.t_stop_us;
    p.visible = g.cov;   // on G_i the target is alive, so its membership of V(t) is the coverage flag (EQ-10-019)
    p.t_cue_us = g.t_cue_us;
    // Recover trail positions from grid range and angles (CH04 EQ-04-010).
    p.p_enu.reserve(g.size());
    for (std::size_t j = 0; j < g.size(); ++j) {
      const Vec<3> e = geo::rbe_to_enu(s.env->geo.site, geo::Rbe{g.r_m[j], g.b_rad[j], g.e_rad[j]});
      p.p_enu.push_back({e.v[0], e.v[1], e.v[2]});
    }
    in.targets.push_back(std::move(p));
  }
  out.preview = std::move(in);
  return out;
}

gui::replay::RunStaticBuilder replay_run_static(const SharedData& shared) {
  return [&shared](const gui::replay::RunFolder& f, std::string* error) -> std::optional<gui::RunStatic> {
    std::optional<RunStatic> rs = build_run_static(ResolvedRunFiles{f.dir, f.config_toml, f.scenario_toml,
                                                                    f.manifest.find("models")},
                                                   shared.schema(), shared.registry(), shared.plugins(),
                                                   core::config::kResolvedFileVersion, error);
    if (!rs) return std::nullopt;
    // The 13.3b.4 "Run identity" fields the live run takes from RunSpec and the plug-in host (run.cpp, RunContext).
    const gui::replay::RunIdentity id = gui::replay::run_identity(f.manifest);
    rs->run_rel_path = id.run_rel_path;
    rs->policy_name = id.policy_name;
    rs->log_level = id.log_level;
    rs->exploratory_reasons = id.exploratory_reasons;
    if (const serial::Value* plugins = f.manifest.find("plugins"); plugins != nullptr && plugins->is_array()) {
      const std::vector<serial::Value>& list = plugins->as_array();
      for (std::size_t i = 0; i < list.size() && i < rs->plugins.size(); ++i) {
        if (const auto* name = list[i].find("short_name"); name && name->is_string())
          rs->plugins[i].short_name = name->as_string();
        const serial::Value* counters = list[i].find("counters");
        if (counters == nullptr || !counters->is_array()) continue;
        for (const serial::Value& c : counters->as_array()) {
          if (const serial::Value* n = c.find("name"); n != nullptr && n->is_string()) {
            rs->plugins[i].counter_names.push_back(n->as_string());
          }
        }
      }
    }
    return gui_run_static(*rs);
  };
}

GuiEngineSetup gui_engine_setup(const core::config::Schema& schema, const core::registry::Registry& registry,
                                core::config::RegistrationTable plugins, fs::path deploy_root, std::string spec_version,
                                std::string exe_sha256, int fma3_enable_ret) {
  GuiEngineSetup s;
  s.schema = &schema;
  s.registry = &registry;
  s.plugins = plugins;
  s.default_template = deploy_root / "scenarios" / fs::path(kDefaultTemplateFile);
  s.deploy_root = std::move(deploy_root);
  s.spec_version = std::move(spec_version);
  s.exe_sha256 = std::move(exe_sha256);
  s.fma3_enable_ret = fma3_enable_ret;
  s.threaded_validation = true;
  s.compute_checksum = false;
  return s;
}

GuiEngineServices::GuiEngineServices(const GuiEngineSetup& setup, const gui::Session& session)
    : setup_(setup),
      shared_(*setup.schema, *setup.registry, setup.plugins, setup.deploy_root, setup.spec_version),
      stage_(*setup.schema, core::config::kResolvedFileVersion),
      launcher_(shared_, RunLauncherOptions{setup.deploy_root, setup.compute_checksum}),
      replay_(std::make_unique<gui::compare::CompareService>(strings_, replay_run_static(shared_))) {
  shared_.exe_sha256 = setup.exe_sha256;
  shared_.fma3_enable_ret = setup.fma3_enable_ret;
  gui::editor::EditorConfig ec;
  ec.schema = setup.schema;
  ec.registry = setup.registry;
  ec.plugins = setup.plugins;
  ec.deploy_root = setup.deploy_root;      // the same preset roots as run_one (REQ-GUI-003)
  ec.default_template = setup.default_template;
  ec.scenario_stage = &stage_;
  ec.version = core::config::kResolvedFileVersion;
  const auto commit = build_info::kCodeCommit;
  if (build_info::kCodeHasTag) ec.program_version = build_info::kCodeTag;
  else ec.program_version = commit.find_first_not_of('0') == commit.npos ? build_info::kProgramVersion : commit;
  ec.debounce_us = session.validate_debounce_us;
  ec.threaded = setup.threaded_validation;
  ec.out_root = session.out_root;
  editor_ = std::make_unique<gui::editor::EditorService>(std::move(ec));
}

void GuiEngineServices::attach(gui::ShellCore& shell) {
  shell.make_side_recording = [this] {
    return std::make_unique<gui::replay::ReplayService>(strings_, replay_run_static(shared_));
  };
  shell.set_editor_screens(gui::editor_panels::EditorScreens{editor_.get(), setup_.registry, setup_.schema,
                                                             setup_.deploy_root / "scenarios"});
}

}  // namespace sim::app
