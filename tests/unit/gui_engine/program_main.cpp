// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/program_main.cpp: pharos_gui_engine.exe, the GUI on the real engine for development. pharos.exe
// without arguments (src/app/main.cpp, CH02 Algorithm 2.4) opens the same window on the same services
// (app::gui_engine_setup, app::GuiEngineServices); this program stays for its hidden-window checks until the
// --gui-script runner exists.
//
//   pharos_gui_engine.exe                      the window (session.toml and layout.ini in gui/ next to bin/)
//   pharos_gui_engine.exe --self-test <dir>    hidden-window self-test on scenarios/scn_blair_t1.toml; PNG frames
//                                              and the --run comparison under <dir>; exit 0 pass, 4 fail, 1 error
//   pharos_gui_engine.exe --integrate <dir> <scenario file name> <tag> [--log-level L2]
//                                              hidden-window check of the whole application (integrate_selftest.hpp):
//                                              run, FINISHED screens, replay, a second run, COMPARE; PNG frames
//                                              <dir>/<tag>_<capture>.png; --log-level:
//                                              a copy of the scenario with [logging] level (replay needs L2, CH12
//                                              12.11.4; SCN-BLAIR-T1 runs at L1)
//
// The deploy root is the executable's (platform::deploy_root: the parent of bin/, CH10 10.1.2): a deployed folder or
// the build folder of a source build, where sim_stage copies presets/, scenarios/, ... (CH02 2.10.2). The program
// holds no path of the build machine.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>

#include <math.h>

#include "app/bindings/model_bindings.hpp"
#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "app/run_launcher.hpp"
#include "core/config/schema.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "generated/build_info.hpp"
#include "gui/app/gui_main.hpp"
#include "gui/app/window.hpp"
#include "unit/gui_engine/engine_selftest.hpp"
#include "unit/gui_engine/integrate_selftest.hpp"
#include "unit/gui_engine/scene_accept.hpp"

namespace {

namespace fs = std::filesystem;

std::string sha256_of_file(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return sim::hash::to_hex(sim::hash::sha256(bytes));
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  const int fma3_ret = _set_FMA3_enable(0);   // first statement (CH02 Algorithm 2.4)
  const auto launched = std::chrono::steady_clock::now();
  SetConsoleOutputCP(CP_UTF8);
  std::wstring scene_dir, scene_size, workflow_dir, input_mode;
  std::array<std::string, 4> partners;
  std::wstring self_test_dir;
  std::wstring integrate_dir;
  std::wstring integrate_scenario;
  std::wstring integrate_tag;
  std::string integrate_level;
  bool integrate_compact = false;
  bool light_large = false;
  bool explorer_proof = false;
  for (int i = 1; i < argc; ++i) {
    const std::wstring a = argv[i];
    if (a == L"--workflow" && i + 3 < argc) {
      workflow_dir = argv[++i];
      input_mode = argv[++i];
      scene_size = argv[++i];
    } else if (a == L"--explorer-proof" && !workflow_dir.empty()) {
      explorer_proof = true;
    } else if (a == L"--scenes" && i + 6 < argc) {
      scene_dir = argv[++i];
      scene_size = argv[++i];
      for (auto& partner : partners) partner = sim::gui::utf8_from_wide(argv[++i]);
    } else if (a == L"--self-test" && i + 1 < argc) {
      self_test_dir = argv[++i];
    } else if (a == L"--integrate" && i + 3 < argc) {
      integrate_dir = argv[++i];
      integrate_scenario = argv[++i];
      integrate_tag = argv[++i];
    } else if (a == L"--light-large" && !integrate_dir.empty()) {
      light_large = true;
    } else if (a == L"--1280" && !integrate_dir.empty()) {
      integrate_compact = true;
    } else if (a == L"--log-level" && i + 1 < argc) {
      integrate_level = sim::gui::utf8_from_wide(argv[++i]);
    } else {
      std::fprintf(stderr, "E-CFG CLI unknown or incomplete argument: %s\n", sim::gui::utf8_from_wide(a).c_str());
      return 2;
    }
  }

  std::string err;
  const std::optional<sim::core::config::Schema> schema = sim::core::config::Schema::load_embedded(&err);
  sim::core::registry::LoadError reg_err;
  const std::optional<sim::core::registry::Registry> registry = sim::core::registry::load_embedded_registry(&reg_err);
  if (!schema || !registry) {
    std::fprintf(stderr, "E-RES EMBEDDED %s%s\n", err.c_str(), reg_err.message.c_str());
    return 1;
  }
  // CH02 2.8.3 at start. pharos.exe refuses to start on a line; this development program prints them and goes on,
  // because the embedded registry still marks two implemented scenario variants unimplemented,
  // which no GUI run of the single-target scenarios uses.
  for (const std::string& line : sim::app::check_model_bindings(*registry)) {
    std::fprintf(stderr, "W MODEL_BINDING %s\n", line.c_str());
  }

  const fs::path tree = sim::platform::deploy_root();
  if (tree.empty()) {
    std::fputs("E-RES DEPLOY_ROOT\n", stderr);
    return 1;
  }
  sim::app::GuiEngineSetup setup = sim::app::gui_engine_setup(
      *schema, *registry, sim::app::registration_table(), tree, std::string(sim::build_info::kSpecVersion),
      sha256_of_file(sim::platform::executable_path()), fma3_ret);

  sim::gui::GuiLaunch launch;
  std::unique_ptr<gtest::EngineSelfTest> script;
  std::unique_ptr<gtest::IntegrateSelfTest> integrate;
  std::unique_ptr<sim::gui::IGuiScript> scenes;
  if (!workflow_dir.empty()) {
    const auto dir = fs::absolute(workflow_dir);
    fs::create_directories(dir);
    const bool reopen = input_mode.starts_with(L"reopen-");
    const auto mode = reopen ? input_mode.substr(7) : input_mode;
    if (mode != L"keys" && mode != L"mouse") return 2;
    launch.resume_script_session = reopen;
    launch.script_explorer = explorer_proof;
    launch.script_dpi = 96;
    if (scene_size == L"wide") { launch.width = 1600; launch.height = 900; }
    else if (scene_size == L"text") launch.font_scale = 1.5;
    else if (scene_size == L"narrow") { launch.width = 980; launch.script_dpi = 144; }
    else if (scene_size != L"launch") return 2;
    launch.script_dir = sim::gui::utf8_from_wide(dir.wstring());
    launch.out_root = sim::gui::utf8_from_wide((dir / "runs").wstring());
    scenes = gtest::workflow(dir, mode == L"keys", reopen);
    launch.script = scenes.get();
  } else if (!scene_dir.empty()) {
    const fs::path dir = fs::absolute(scene_dir);
    fs::create_directories(dir);
    const bool busy = scene_size.starts_with(L"busy-");
    if (busy) scene_size.erase(0, scene_size.find(L'-') + 1);
    const bool policy_rerun = scene_size.starts_with(L"policy-");
    if (policy_rerun) scene_size.erase(0, scene_size.find(L'-') + 1);
    const bool defaults = scene_size == L"default";
    if (!defaults && scene_size != L"normal" && scene_size != L"large" && scene_size != L"narrow") return 2;
    scenes = gtest::scene_accept(dir, std::move(partners), defaults || (busy && !policy_rerun && scene_size == L"normal"), launched, busy, policy_rerun);
    launch.script = scenes.get();
    launch.script_dir = sim::gui::utf8_from_wide(dir.wstring());
    if (!defaults) launch.out_root = sim::gui::utf8_from_wide((dir / "runs").wstring());
    if (!defaults) launch.script_dpi = scene_size == L"large" ? 144u : 96u;
    if (scene_size == L"narrow") launch.width = 840;
  } else if (!integrate_dir.empty()) {
    const fs::path dir(integrate_dir);
    std::error_code ec;
    fs::create_directories(dir, ec);
    gtest::IntegrateOptions o;
    o.out_dir = dir;
    o.scenario = tree / "scenarios" / fs::path(integrate_scenario);
    if (!integrate_level.empty()) {  // the same scenario with [logging] level (the file has no [logging] table)
      std::ifstream in(o.scenario, std::ios::binary);
      std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      text += "\n[logging]\nlevel = \"" + integrate_level + "\"\n";
      o.scenario = dir / fs::path(integrate_scenario).stem().wstring().append(L"_log.toml");
      std::ofstream(o.scenario, std::ios::binary) << text;
    }
    o.tag = sim::gui::utf8_from_wide(integrate_tag);
    integrate = std::make_unique<gtest::IntegrateSelfTest>(o);
    setup.threaded_validation = true;
    launch.script = integrate.get();
    launch.script_dir = sim::gui::utf8_from_wide((dir / (L"gui_" + integrate_tag)).wstring());
    launch.out_root = sim::gui::utf8_from_wide((dir / (L"gui_out_" + integrate_tag)).wstring());
    launch.script_dpi = 96;
    if (light_large) {
      const auto session_dir = dir / (L"gui_" + integrate_tag) / L"gui";
      fs::create_directories(session_dir);
      sim::gui::Session session;
      session.theme = sim::gui::Theme::LIGHT;
      session.font_scale = 1.25;
      if (!sim::gui::save_session_file(session_dir / L"session.toml", session).empty()) return 1;
      launch.resume_script_session = true;
    }
    launch.width = integrate_compact ? 1280 : 1600;
    launch.height = integrate_compact ? 760 : 900;
    fs::remove_all(dir / (L"gui_out_" + integrate_tag), ec);
    fs::remove_all(dir / (L"gui_out_" + integrate_tag + L"_b"), ec);  // the third run's root (OTHER_ROOT answer)
  } else if (!self_test_dir.empty()) {
    const fs::path dir(self_test_dir);
    std::error_code ec;
    fs::create_directories(dir, ec);
    script = std::make_unique<gtest::EngineSelfTest>(dir, tree / "scenarios" / "scn_blair_t1.toml", nullptr);
    setup.compute_checksum = true;
    launch.script = script.get();
    launch.script_dir = sim::gui::utf8_from_wide(dir.wstring());
    launch.out_root = sim::gui::utf8_from_wide((dir / "gui_out").wstring());
    launch.width = 1600;
    launch.height = 1000;
    fs::remove_all(dir / "gui_out", ec);
  } else {
    FreeConsole();
  }
  gtest::EngineSelfTest* s = script.get();
  launch.services = [&setup, s](const sim::gui::Session& session) {
    auto services = std::make_unique<sim::app::GuiEngineServices>(setup, session);
    if (s != nullptr) s->set_shared(&services->shared());
    return std::unique_ptr<sim::gui::IGuiServices>(std::move(services));
  };
  return sim::gui::gui_main(launch);
}
