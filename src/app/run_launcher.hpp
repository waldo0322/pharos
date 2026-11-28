// SPDX-License-Identifier: MIT
// src/app/run_launcher.hpp -- Start in the GUI on the real engine (CH13 Algorithm 13.4 START_RUN): the run launcher
// whose engine-thread function is run_one(spec, shared, &gui_observer) (CH02 Algorithm 2.3, REQ-GUI-001,
// REQ-ARC-011), and the service set of the GUI program on the engine: the scenario editor on the real resolver with
// its stage-S3 port, this launcher, and replay and compare (gui_panel_compare's CompareService).
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include "app/gui_observer.hpp"
#include "app/preview.hpp"
#include "app/run.hpp"
#include "app/shared_data.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "gui/editor/editor_service.hpp"
#include "gui/model/session.hpp"
#include "gui/model/shell_services.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/compare/compare_service.hpp"
#include "gui/replay/replay_index.hpp"

namespace sim::app {

// <out_root>/h<hex12(H_cfg)> of EQ-13-006 (Algorithm 13.4 step 1). out_root is UTF-8; a relative one is taken against
// base_dir (13.6.2: relative to the deploy root). A root that ends in a separator gets no second one.
// SPEC-GAP: without a recorded H_cfg (empty config_hash) the output root itself is used.
std::filesystem::path gui_out_folder(std::string_view out_root_utf8, std::string_view config_hash,
                                     const std::filesystem::path& base_dir);

// The RunSpec of Algorithm 13.4 step 1: the --run spec of the same scenario file, M and rho except mode = GUI,
// out_root = the folder above and overwrite = the user's choice (REQ-GUI-001).
RunSpec gui_run_spec(const gui::StartRequest& req, const std::filesystem::path& base_dir);

struct RunLauncherOptions {
  std::filesystem::path base_dir;   // base of a relative session.out_root (the deploy root)
  bool compute_checksum = false;    // snapshot checksum (test builds, CH13 13.3b.4)
};

class RunLauncher final : public gui::IRunLauncher {
 public:
  // shared outlives every run this launcher starts.
  RunLauncher(const SharedData& shared, RunLauncherOptions opt) : shared_(shared), opt_(std::move(opt)) {}
  // Algorithm 13.4 step 2: the engine-thread function. It builds the GUI observer on the run's channels, calls
  // run_one and leaves the RunResult, the observer's env.perf entries and the run folder in the outcome cell.
  gui::EngineSession::RunFn make_run(const gui::StartRequest& req) override;

 private:
  const SharedData& shared_;
  RunLauncherOptions opt_;
};

// Stage S3 of the editor's validation worker (app::IScenarioStage, CH13 Algorithm 13.3) over the scenario resolver of
// sim_world, with the grids the preview reads (Algorithm 13.7).
class WorldScenarioStage final : public IScenarioStage {
 public:
  WorldScenarioStage(const core::config::Schema& schema, std::string version)
      : schema_(&schema), version_(std::move(version)) {}
  ScenarioStageResult run(const core::config::ResolvedConfig& c, const core::config::ScenarioInput& input,
                          const std::filesystem::path& deploy_root, const core::config::FileSource& files,
                          std::int64_t master_seed, std::uint32_t run_index, const std::atomic<bool>& cancel,
                          core::config::ValidationLog& log) const override;

 private:
  const core::config::Schema* schema_;
  std::string version_;
};

// What the GUI program reads from its process (CH02 Algorithm 2.4 before GUI_MAIN).
struct GuiEngineSetup {
  const core::config::Schema* schema = nullptr;          // the embedded configuration schema
  const core::registry::Registry* registry = nullptr;    // the embedded registry
  core::config::RegistrationTable plugins;               // registration_table() of the build
  std::filesystem::path deploy_root;                     // CH10 10.1.2 second preset root, base of session.out_root
  std::string spec_version;                              // tool.spec_version
  std::string exe_sha256;                                // build.exe_sha256: SHA-256 of the executable file
  int fma3_enable_ret = 0;                               // env.fma3_enable_ret
  std::filesystem::path default_template;                // NEW without a path (13.2.1)
  bool threaded_validation = true;                       // false: validation inside poll() (scripts, tests)
  bool compute_checksum = false;
};

// The template of NEW without a path (CH13 13.2.1: a standard scenario of the deployed scenarios/ folder).
inline constexpr std::string_view kDefaultTemplateFile = "scn_blair_t1.toml";

// The setup of the GUI program from what the main procedure holds (CH02 Algorithm 2.4 before GUI_MAIN). The deploy
// root is the executable's (platform::deploy_root_of, CH10 10.1.2): the second preset root, the base of a relative
// session.out_root (CH13 13.6.2) and the folder of the NEW template (<root>/scenarios/kDefaultTemplateFile). The
// window validates on its worker thread and computes no snapshot checksum.
GuiEngineSetup gui_engine_setup(const core::config::Schema& schema, const core::registry::Registry& registry,
                                core::config::RegistrationTable plugins, std::filesystem::path deploy_root,
                                std::string spec_version, std::string exe_sha256, int fma3_enable_ret);

// The RunStatic of a replayed run folder (CH13 13.2.15): build_run_static of app/run_static.hpp on the folder's two
// resolved files, the same function as the live run's RunContext::run_static, with the fields the live run takes
// from the plug-in host and the run specification read from the manifest (run.run_id, run.policy_name, log.level,
// flags.exploratory_reasons, plugins[].counters[].name), converted to the GUI copy (gui_run_static).
gui::replay::RunStaticBuilder replay_run_static(const SharedData& shared);

// The services of the GUI program on the engine (gui::IGuiServices). One per window; it outlives the shell.
class GuiEngineServices final : public gui::IGuiServices {
 public:
  GuiEngineServices(const GuiEngineSetup& setup, const gui::Session& session);
  gui::IEditorService& editor() override { return *editor_; }
  gui::IRunLauncher& launcher() override { return launcher_; }
  gui::IReplayService& replay() override { return *replay_; }
  // The link of the three editor screens; the replay and compare service takes the shell's string table.
  void attach(gui::ShellCore& shell) override;

  [[nodiscard]] gui::editor::EditorService& editor_service() noexcept { return *editor_; }
  [[nodiscard]] gui::compare::CompareService& replay_service() noexcept { return *replay_; }
  [[nodiscard]] const SharedData& shared() const noexcept { return shared_; }

 private:
  GuiEngineSetup setup_;
  SharedData shared_;
  WorldScenarioStage stage_;
  std::unique_ptr<gui::editor::EditorService> editor_;   // owns the validation worker thread
  RunLauncher launcher_;
  gui::Strings strings_;   // English text for replay and compare refusal messages
  // REPLAY and COMPARE (13.2.15, 13.2.13): one run to gui_replay's ReplayService, a pair to a CompareSession; the
  // index workers build RunStatic with replay_run_static().
  std::unique_ptr<gui::compare::CompareService> replay_;
};

}  // namespace sim::app
