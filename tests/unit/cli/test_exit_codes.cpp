// SPDX-License-Identifier: MIT
// The exit code of CH02 EQ-02-003 as pharos.exe forms it: TV-ARC-003 (13 rows of 2.4b.6) through facts_of_runs and
// core::exit_code, and the codes the commands return in-process (0, 1, 2, 4, 5; 3 needs a stopped run, which the
// --run test of test_commands.cpp does not make, so it is covered by the row facts here).
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <vector>

#include "app/cli.hpp"
#include "app/plugin_table.hpp"
#include "app/platform/platform.hpp"
#include "core/errors.hpp"
#include "generated/build_info.hpp"
#include "unit/cli/cli_test_util.hpp"

namespace {

namespace cli = sim::app::cli;
using S = sim::log::RunStatus;

struct Row {
  bool gui;
  bool gui_script_failed;
  bool internal_error;
  int command_cfg_errors;
  std::vector<S> planned;
  bool interrupted;
  bool verify_failed;
  int expected;
};

int exit_of(const Row& r) {
  sim::core::ExitFacts f = cli::facts_of_runs(r.planned);
  f.process_internal_error = r.internal_error;
  f.command_cfg_error = r.command_cfg_errors > 0;
  f.gui_script_failed = r.gui_script_failed;
  f.gui_mode = r.gui;
  f.interrupted_with_unstarted_runs = r.interrupted;
  f.verify_failed = r.verify_failed;
  return sim::core::exit_code(f);
}

}  // namespace

TEST_CASE("TV-ARC-003: EQ-02-003 for the 13 rows of CH02 2.4b.6", "[cli][tv][TV-ARC-003]") {
  const std::vector<Row> rows = {
      {false, false, false, 0, {S::OK, S::OK, S::OK}, false, false, 0},
      {false, false, false, 0, {S::OK, S::ABORT_NUMERIC, S::OK}, false, false, 3},
      {false, false, false, 0, {S::REJECTED, S::ABORT_IO}, false, false, 2},
      {false, false, false, 1, {}, false, false, 2},
      {false, false, true, 0, {S::ABORT_PLUGIN}, false, false, 1},
      {false, false, false, 0, {S::OK, S::ABORT_RESOURCE}, true, false, 5},
      {false, false, false, 0, {}, false, true, 4},
      {false, false, false, 0, {S::OK, S::OK, S::OK, S::OK}, false, false, 0},   // resume, no run left
      {true, false, false, 0, {S::ABORT_USER}, false, false, 0},                  // GUI
      {true, false, false, 1, {}, false, false, 2},                               // --gui-script syntax error
      {false, false, false, 1, {S::OK, S::OK, S::OK, S::OK}, false, false, 2},   // RESUME_MISMATCH
      {false, false, true, 0, {S::OK, S::OK, S::OK, S::OK}, false, false, 1},    // hash mismatch before aggregation
      {true, true, false, 0, {S::ABORT_USER}, false, false, 4},                   // --gui-script step timeout
  };
  for (std::size_t i = 0; i < rows.size(); ++i) {
    INFO("row " << i + 1);
    CHECK(exit_of(rows[i]) == rows[i].expected);
  }
  // A single --run: the code is that of its one run (2.4b.6, first interrupt signal included).
  for (const S s : {S::OK, S::REJECTED, S::ABORT_PLUGIN, S::ABORT_NUMERIC, S::ABORT_RESOURCE, S::ABORT_IO,
                    S::ABORT_USER}) {
    const S one[] = {s};
    const int want = s == S::OK ? 0 : s == S::REJECTED ? 2 : 3;
    CHECK(sim::core::exit_code(cli::facts_of_runs(one)) == want);
  }
}

TEST_CASE("CH02 2.6.6: commands other than --run and --campaign treat the first interrupt signal as the second",
          "[cli][interrupt]") {
  clitest::StringOutput io;
  std::atomic<int> interrupts{0};
  const cli::Process p{clitest::embedded_registry(), clitest::schema(), sim::app::registration_table(),
                       clitest::repo_root(), std::string(sim::build_info::kSpecVersion), std::string(64, '0'), 0,
                       &interrupts, nullptr, io};
  const std::vector<std::string> version = {"--version"};
  CHECK(cli::run_arguments(version, p) == 0);
  CHECK(interrupts.load() == 1);   // the next signal ends the process (platform layer)
  // A signal that arrived before the command started: the command does not run.
  interrupts.store(1);
  clitest::StringOutput io2;
  const cli::Process p2{clitest::embedded_registry(), clitest::schema(), sim::app::registration_table(),
                        clitest::repo_root(), std::string(sim::build_info::kSpecVersion), std::string(64, '0'), 0,
                        &interrupts, nullptr, io2};
  CHECK(cli::run_arguments(version, p2) == sim::platform::kInterruptExitCode);
  CHECK(io2.out_text().empty());
  // --run keeps the counter: the first signal lets the run finish (here a run REJECTED without a folder, PATH: the
  // scenario file does not exist).
  interrupts.store(0);
  const std::filesystem::path scratch = clitest::fresh_dir("interrupt_run");
  const std::vector<std::string> run = {"--run", clitest::u8string(scratch / "none.toml"), "--out",
                                        clitest::u8string(scratch / "o")};
  CHECK(cli::run_arguments(run, p2) == 2);
  CHECK(interrupts.load() == 0);
}
