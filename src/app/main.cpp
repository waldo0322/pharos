// SPDX-License-Identifier: MIT
// src/app/main.cpp (target pharos). The entry point of pharos.exe, CH02 Algorithm 2.4 MAIN up to the conversion of
// the arguments; the rest is sim::app::cli::main_procedure (src/app/cli.hpp).
#include <atomic>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "app/cli.hpp"
#include "app/platform/platform.hpp"

#ifdef PHAROS_WITH_GUI
#include <memory>

#include "app/run_launcher.hpp"
#include "gui/app/gui_main.hpp"
#include "gui/model/shell_services.hpp"
#endif

namespace {

// The interrupt counter of CH02 2.6.6: owned by sim_app for the whole process, its address handed to the platform
// layer (CH02 2.4.6 exception (2) to the rule of no mutable namespace-scope variable). Constant-initialised.
std::atomic<int> g_interrupts{0};

#ifdef PHAROS_WITH_GUI
// GUI_MAIN(REG) of Algorithm 2.4: the window on the engine services (scenario editor on the resolver, Start through
// run_one, replay and compare), with the embedded registry and schema, the plug-in table, the deployment root and
// the executable constants of the main procedure. session.toml and layout.ini go to <root>/gui/ (CH13 13.1.5).
int gui_entry(const sim::app::cli::Process& p) {
  const sim::app::GuiEngineSetup setup = sim::app::gui_engine_setup(
      p.schema, p.registry, p.plugins, p.deploy_root, p.spec_version, p.exe_sha256, p.fma3_enable_ret);
  sim::gui::GuiLaunch launch;
  launch.services = [&setup](const sim::gui::Session& session) {
    return std::unique_ptr<sim::gui::IGuiServices>(std::make_unique<sim::app::GuiEngineServices>(setup, session));
  };
  return sim::gui::gui_main(launch);
}
#endif

template <class Char>
sim::app::cli::Startup startup_of(int argc, Char** argv, int fma3_enable_ret) {
  sim::app::cli::Startup s;
  s.fma3_enable_ret = fma3_enable_ret;
  s.interrupts = &g_interrupts;
  s.exe_path = sim::platform::executable_path();
#ifdef PHAROS_WITH_GUI
  s.gui = &gui_entry;
#endif
  for (int i = 1; i < argc; ++i) {
    if constexpr (std::is_same_v<Char, wchar_t>) {
      std::optional<std::string> a = sim::platform::utf16_to_utf8(std::wstring_view(argv[i]));
      if (!a && s.bad_arg == 0) s.bad_arg = static_cast<std::size_t>(i);
      s.args.push_back(a ? std::move(*a) : std::string());
    } else {
      s.args.emplace_back(argv[i]);   // the portable build reads its arguments as UTF-8 (CH02 2.5.3)
    }
  }
  return s;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
  const int fma3_enable_ret = _set_FMA3_enable(0);   // first statement: before any math call and any thread
  if (fma3_enable_ret != 0) {                         // CH03 REQ-EXE-021, CH02 2.4b.1
    std::fputs("E-RES FMA3_DISABLE\n", stderr);
    return 1;
  }
  sim::platform::console_init();
  sim::platform::install_interrupt_handler(&g_interrupts);
  sim::app::cli::StdStreams io;
  return sim::app::cli::main_procedure(startup_of(argc, argv, fma3_enable_ret), io);
}
#else
int main(int argc, char** argv) {
  // The portable build has no _set_FMA3_enable; env.fma3_enable_ret is 0 (CH02 2.10.6).
  sim::platform::console_init();
  sim::platform::install_interrupt_handler(&g_interrupts);
  sim::app::cli::StdStreams io;
  return sim::app::cli::main_procedure(startup_of(argc, argv, 0), io);
}
#endif
