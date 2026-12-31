// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/test_launcher.cpp: the run launcher (CH13 Algorithm 13.4): the output folder of EQ-13-006
// (TV-GUI-003 rows 1 - 2 with CH12 12.1.1's run folder), the RunSpec that differs from --run only in mode, out_root
// and overwrite (REQ-GUI-001), and the start outcomes of 13.3b.10 from real run_one results: START_FOLDER_EXISTS
// (OUTPUT_EXISTS), START_REJECTED (PATH and CFG), overwrite; the setup of the window of pharos.exe on the deployment
// root of the executable (app::gui_engine_setup).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <fstream>
#include <string>

#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "app/run_launcher.hpp"
#include "core/utf8_path.hpp"
#include "gui/panels/compare/compare_folder.hpp"
#include "gui/replay/open_checks.hpp"
#include "log/run_folder.hpp"
#include "unit/app/app_test_util.hpp"
#include "unit/gui_engine/engine_test_util.hpp"

namespace {

namespace gui = sim::gui;
namespace app = sim::app;
namespace fs = std::filesystem;

const std::string kHcfg = "d7b8592f5c02e474" + std::string(48, '0');   // CH10 TV-SCN-001 H_cfg: its first 16 digits

std::string u8(const fs::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

}  // namespace

TEST_CASE("TV-GUI-003 rows 1 - 2, REQ-GUI-023: <out_root>/h<hex12(H_cfg)>/<scenario_id>/s<M>-r<rho>",
          "[gui_engine][launcher][TV-GUI-003]") {
  const fs::path base = fs::path(u8"C:/deploy");
  const fs::path out = app::gui_out_folder("D:/runs", kHcfg, base);
  CHECK(out == fs::path(u8"D:/runs/hd7b8592f5c02"));
  CHECK((out / sim::log::single_run_folder("SCN-TV-001", 9223372036854775807, 7)).generic_u8string() ==
        u8"D:/runs/hd7b8592f5c02/SCN-TV-001/s9223372036854775807-r00007");
  CHECK((out / sim::log::single_run_folder("SCN-OTHER", 1, 3)).generic_u8string() ==
        u8"D:/runs/hd7b8592f5c02/SCN-OTHER/s1-r00003");
  // 13.6.2: a relative session.out_root is under the deploy root; a trailing separator adds no second one.
  CHECK(app::gui_out_folder("out", kHcfg, base) == base / "out" / "hd7b8592f5c02");
  CHECK(app::gui_out_folder("D:/runs/", kHcfg, base).generic_u8string() == u8"D:/runs/hd7b8592f5c02");
  // A non-ASCII root keeps its bytes (UTF-8 in, wide path out).
  CHECK(app::gui_out_folder("D:/\uACB0\uACFC", kHcfg, base).generic_u8string() == u8"D:/\uACB0\uACFC/hd7b8592f5c02");
  // An empty configuration hash selects the output root itself.
  CHECK(app::gui_out_folder("D:/runs", "", base) == fs::path(u8"D:/runs"));
}

TEST_CASE("gui_engine_setup: the window of pharos.exe on the executable's deployment root (CH10 10.1.2, 13.2.1)",
          "[gui_engine][launcher][root]") {
  // This executable sits in <build folder>/bin/; the build folder is the deployment root of a source build, where
  // sim_stage copied the data folders (CH02 2.10.2). No path of the tree is involved.
  const fs::path root = sim::platform::deploy_root();
  INFO(u8(root));
  REQUIRE_FALSE(root.empty());
  const std::string sha(64, 'a');
  const app::GuiEngineSetup s = app::gui_engine_setup(apptest::schema(), apptest::embedded_registry(),
                                                      app::registration_table(), root, "1.0.0", sha, 0);
  CHECK(s.schema == &apptest::schema());
  CHECK(s.registry == &apptest::embedded_registry());
  CHECK(s.plugins.size() == app::registration_table().size());
  CHECK(s.deploy_root == root);
  CHECK(s.spec_version == "1.0.0");
  CHECK(s.exe_sha256 == sha);
  CHECK(s.fma3_enable_ret == 0);
  CHECK(s.threaded_validation);
  CHECK_FALSE(s.compute_checksum);
  CHECK(s.default_template == root / "scenarios" / "scn_blair_t1.toml");
  CHECK(fs::is_regular_file(s.default_template));
  for (const char* d : {"registry", "schemas", "scenarios", "presets", "campaigns", "gui"}) {
    INFO(d);
    CHECK(fs::is_directory(root / d));
  }
  // The services of that setup are the engine's (CH02 Algorithm 2.4 GUI_MAIN), not the demonstration stand-ins, and
  // run_one gets the same root as --run (the second preset root, CH10 10.1.2).
  app::GuiEngineSetup t = s;
  t.threaded_validation = false;   // no worker thread in this check
  gui::Session session;
  const app::GuiEngineServices services(t, session);
  CHECK_FALSE(services.stand_ins());
  CHECK(services.shared().deploy_root() == root);
}

TEST_CASE("REQ-GUI-001: the GUI RunSpec is the --run spec except mode, out_root and overwrite",
          "[gui_engine][launcher][REQ-GUI-001]") {
  gui::StartRequest req;
  req.scenario_file = "D:/s/scn_blair_t1.toml";
  req.master_seed = 1996;
  req.run_index = 4;
  req.out_root = "D:/runs";
  req.overwrite = true;
  req.speed_pm = 0;
  req.config_hash = kHcfg;
  const app::RunSpec s = app::gui_run_spec(req, fs::path(u8"C:/deploy"));
  CHECK(s.mode == app::RunMode::GUI);
  CHECK(s.scenario_file == fs::path(u8"D:/s/scn_blair_t1.toml"));
  CHECK(s.presets_search_roots.empty());   // as --run: the deploy root of SharedData
  CHECK_FALSE(s.cell.has_value());
  CHECK(s.set_list.empty());
  REQUIRE(s.master_seed.has_value());
  CHECK(*s.master_seed == 1996);
  CHECK(s.run_index == 4);
  CHECK(s.out_root == fs::path(u8"D:/runs/hd7b8592f5c02"));
  CHECK(s.overwrite);
  CHECK_FALSE(s.allow_unknown_keys);
}

TEST_CASE("13.3b.10 start outcomes on run_one: START_FOLDER_EXISTS, overwrite, START_REJECTED for PATH and CFG",
          "[gui_engine][launcher][13.3b.10]") {
  gtest::GuiRunCase c;
  c.tag = "launcher_exists";
  const gtest::GuiRunOut first = gtest::run_gui(c);
  REQUIRE(first.outcome.result.status == sim::log::RunStatus::OK);

  c.keep_out = true;   // the same (H_cfg, M, rho): the folder exists
  const gtest::GuiRunOut second = gtest::run_gui(c);
  CHECK(second.outcome.result.status == sim::log::RunStatus::REJECTED);
  CHECK(second.outcome.result.reject == app::RejectRule::OUTPUT_EXISTS);
  CHECK(second.outcome.run_folder.empty());
  CHECK(second.events == std::vector<gui::GuiEvent>{gui::GuiEvent::START_FOLDER_EXISTS});
  CHECK(second.snapshots == 0);

  c.overwrite = true;   // row 16, then START with overwrite
  const gtest::GuiRunOut third = gtest::run_gui(c);
  CHECK(third.outcome.result.status == sim::log::RunStatus::OK);
  CHECK(third.outcome.result.result_hash == first.outcome.result.result_hash);
  CHECK(third.state == gui::GuiState::FINISHED);

  // PATH: the scenario ID cannot be read (no file): no folder.
  gtest::GuiRunCase missing;
  missing.tag = "launcher_path";
  missing.scenario = "no_such_scenario";
  missing.config_hash = kHcfg;
  const gtest::GuiRunOut path = gtest::run_gui(missing);
  CHECK(path.outcome.result.status == sim::log::RunStatus::REJECTED);
  CHECK(path.outcome.result.reject == app::RejectRule::PATH);
  CHECK(path.events == std::vector<gui::GuiEvent>{gui::GuiEvent::START_REJECTED});

  // CFG: a file whose S0 - S2 fail after the folder path is known: a REJECTED folder with DONE.
  const fs::path bad = gtest::test_out_root() / "launcher_cfg_input" / "scn_bad.toml";
  fs::create_directories(bad.parent_path());
  {
    std::ofstream os(bad, std::ios::binary);
    os << "[meta]\nkind = \"SCENARIO\"\nformat_version = \"1.0\"\nid = \"SCN-GUI-BAD\"\n"
          "[run]\nmaster_seed = 5\nend_us = 1000000\nno_such_key = 1\n";
  }
  app::RunLauncher launcher(gtest::shared_data(), app::RunLauncherOptions{apptest::repo_root(), true});
  gui::StartRequest req;
  req.scenario_file = u8(bad);
  req.master_seed = 5;
  req.out_root = u8(gtest::test_out_root() / "launcher_cfg");
  req.config_hash = kHcfg;
  gtest::GuiRunCase cfg;
  cfg.tag = "launcher_cfg";
  cfg.run_fn = launcher.make_run(req);
  const gtest::GuiRunOut rejected = gtest::run_gui(cfg);
  CHECK(rejected.outcome.result.status == sim::log::RunStatus::REJECTED);
  CHECK(rejected.outcome.result.reject == app::RejectRule::CFG);
  CHECK_FALSE(rejected.outcome.run_folder.empty());
  CHECK(gtest::read_file(rejected.run_dir / "DONE").rfind("status=REJECTED\n", 0) == 0);
  CHECK(rejected.events == std::vector<gui::GuiEvent>{gui::GuiEvent::START_REJECTED});
}

TEST_CASE("An output file obstructing a GUI run carries the worker diagnosis without a saved folder",
          "[gui_engine][launcher]") {
  const auto base = gtest::test_out_root() / "blocked_destination_fixture";
  fs::create_directories(base);
  const auto obstruction = base / "file";
  { std::ofstream out(obstruction); REQUIRE(out.good()); }
  app::RunLauncher launcher(gtest::shared_data(), {apptest::repo_root(), true});
  gui::StartRequest req;
  req.scenario_file = u8(apptest::repo_root() / "scenarios" / "scn_blair_t1.toml");
  req.scenario_id = "SCN-BLAIR-T1";
  req.display_policy = "Static+EDF";
  req.master_seed = 1996;
  req.run_index = 7;
  req.out_root = u8(obstruction);
  req.config_hash = kHcfg;
  gtest::GuiRunCase c;
  c.tag = "blocked_launcher";
  c.run_fn = launcher.make_run(req);
  const auto outcome = gtest::run_gui(c).outcome;
  REQUIRE(outcome.result.status == sim::log::RunStatus::ABORT_IO);
  CHECK(outcome.run_folder.empty());
  REQUIRE(outcome.diagnosis.stop);
  CHECK(outcome.diagnosis.operation == "OUTPUT_CREATE");
  CHECK(outcome.diagnosis.stop->code == "E-IO");
  CHECK(outcome.diagnosis.policy == req.display_policy);
  CHECK(outcome.diagnosis.scenario == req.scenario_id);
  CHECK(outcome.diagnosis.seed == 1996);
  CHECK(outcome.diagnosis.run_index == 7);
  CHECK(sim::core::path_from_utf8(outcome.diagnosis.destination) ==
        app::gui_out_folder(req.out_root, kHcfg, apptest::repo_root()) / sim::log::single_run_folder(req.scenario_id, 1996, 7));
}

TEST_CASE("RunLauncher shows the reason when another program is writing the run", "[gui_engine][launcher][lock]") {
  gtest::GuiRunCase c;
  c.tag = "busy_launcher";
  c.config_hash = kHcfg;
  c.keep_out = true;
  c.overwrite = true;
  const fs::path parent = gtest::test_out_root() / c.tag / "hd7b8592f5c02" / "SCN-BLAIR-T1";
  fs::create_directories(parent);
  const sim::platform::FileLock lock(parent / "s1996-r00000.lock");
  REQUIRE(lock.status() == sim::platform::FileLock::Status::held);
  const auto outcome = gtest::run_gui(c).outcome;
  CHECK(outcome.result.status == sim::log::RunStatus::ABORT_IO);
  CHECK(outcome.run_folder.empty());
  REQUIRE(outcome.diagnosis.stop);
  CHECK(outcome.diagnosis.operation == "OUTPUT_CREATE");
  CHECK(outcome.diagnosis.stop->code == "E-IO");
  CHECK(outcome.diagnosis.stop->message ==
        "Another PHAROS program is writing this run. Wait for it to finish or choose another output folder.");
}

TEST_CASE("Replay and comparison can read a finished run during an overwrite", "[gui_engine][launcher][lock]") {
  const auto run = apptest::run(apptest::Case{.set_list = {"logging.level=\"L2\"", "run.end_us=2000000"},
                                               .tag = "locked_read", .observe = false});
  REQUIRE(run.result.status == sim::log::RunStatus::OK);
  const auto lock = sim::log::lock_output(run.run_dir);
  REQUIRE(lock.status() == sim::platform::FileLock::Status::held);
  const auto schema = gui::replay::embedded_manifest_schema();
  REQUIRE(schema);
  gui::replay::RunFolder replay;
  gui::compare::CompareFolder comparison;
  CHECK(gui::replay::check_run_folder(run.run_dir, *schema, replay).ok());
  CHECK(gui::compare::check_compare_folder(run.run_dir, *schema, comparison).ok());
}

TEST_CASE("RunLauncher: folders of an interrupted overwrite are the recorded reason", "[gui_engine][launcher]") {
  const fs::path root = gtest::test_out_root() / "launcher_conflict";
  fs::remove_all(root);
  app::RunLauncher launcher(gtest::shared_data(), {apptest::repo_root(), true});
  gui::StartRequest req;
  req.scenario_file = u8(apptest::repo_root() / "scenarios" / "scn_blair_t1.toml");
  req.scenario_id = "SCN-BLAIR-T1";
  req.display_policy = "Static+EDF";
  req.master_seed = 1996;
  req.run_index = 7;
  req.out_root = u8(root);
  req.config_hash = kHcfg;
  req.overwrite = true;
  const fs::path dir = app::gui_out_folder(req.out_root, kHcfg, apptest::repo_root()) /
                       sim::log::single_run_folder(req.scenario_id, 1996, 7);
  fs::create_directories(dir);
  for (const fs::path& folder : {sim::log::trash_folder(dir), sim::log::work_folder(dir)}) {
    fs::create_directory(folder);
    std::ofstream(folder / "DONE") << "done";
  }
  gtest::GuiRunCase c;
  c.tag = "conflict_launcher";
  c.run_fn = launcher.make_run(req);
  const auto outcome = gtest::run_gui(c).outcome;
  REQUIRE(outcome.result.status == sim::log::RunStatus::ABORT_IO);
  CHECK(outcome.run_folder.empty());
  REQUIRE(outcome.diagnosis.stop);
  CHECK(outcome.diagnosis.stop->code == "E-IO");
  CHECK(outcome.diagnosis.stop->rule.empty());
  CHECK(outcome.diagnosis.stop->message == outcome.result.recovery_error);
  CHECK(outcome.diagnosis.stop->message.starts_with("conflicting run folders "));
  CHECK(outcome.diagnosis.operation.empty());
  CHECK(fs::exists(sim::log::trash_folder(dir) / "DONE"));
  CHECK(fs::exists(sim::log::work_folder(dir) / "DONE"));
}

TEST_CASE("WorldScenarioStage: an edited policy without ALG-EDF-v1 keeps the declared tables of the load (CH10 10.5.4)",
          "[gui_engine][launcher][preview]") {
  namespace cfg = sim::core::config;
  const app::SharedData& sh = gtest::shared_data();
  // SCN-ARC-SINGLE declares alg.edf.aircraft (one band, T = 1 s, k = 2); the unsaved edit selects ALG-WB-v1 as L1, so
  // C keeps no alg.edf table. The load estimate takes the declaration, 2 x 1000 us per second, as a run of the file.
  const fs::path file = sh.deploy_root() / "scenarios" / "scn_arc_single.toml";
  std::string text = gtest::read_file(file);
  const std::size_t at = text.find("[models]\n");
  REQUIRE(at != std::string::npos);
  text.insert(at, "[policy]\nplugins = [\"ALG-WB-v1\"]\n\n");
  const cfg::ScenarioInput si{file, text};
  cfg::ResolveOptions opt;
  opt.deploy_root = sh.deploy_root();
  opt.plugins = sh.plugins();
  const cfg::DiskFileSource disk;
  cfg::ResolveResult res = cfg::resolve_config(si, opt, sh.schema(), sh.registry(), disk);
  INFO(res.log.messages().size());
  REQUIRE(res.config);
  CHECK(sim::world::scenario::edf_tables(res.config->tree).empty());
  const app::WorldScenarioStage stage(sh.schema(), sh.spec_version());
  const std::atomic<bool> cancel{false};
  const app::ScenarioStageResult s =
      stage.run(*res.config, si, sh.deploy_root(), disk, res.config->master_seed,
                static_cast<std::uint32_t>(res.config->run_index), cancel, res.log);
  REQUIRE(s.ok);
  REQUIRE(s.preview.has_value());
  CHECK(s.preview->load_estimated);
  REQUIRE_FALSE(s.preview->u_scn.empty());
  CHECK(*std::max_element(s.preview->u_scn.begin(), s.preview->u_scn.end()) == 2000.0 / 1000000.0);
}
