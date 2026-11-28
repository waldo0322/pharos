// SPDX-License-Identifier: MIT
// sim_platform console and interrupt functions (CH02 Algorithm 2.4, 2.5.6, 2.5.7, 2.6.6; the platform part of
// TST-ARC-006 "interrupt signal injection"). Each case runs in pu_platform_child.exe on a console of its own.
#include <cstdint>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "app/platform/platform.hpp"
#include "unit/platform/child_process.hpp"
#include "unit/platform/platform_test_util.hpp"

using platform_test::ChildConsole;
using platform_test::run_child;

namespace {

void require_exit(const platform_test::ChildResult& r, std::uint32_t code) {
  INFO("child exit code " << r.exit_code << ", stderr: " << r.err);
  REQUIRE(r.started);
  CHECK_FALSE(r.timed_out);
  CHECK(r.exit_code == code);
}

}  // namespace

TEST_CASE("console_init: UTF-8 code page and LF-only standard output and error", "[platform][console]") {
  const auto d = platform_test::scratch_dir("console_init");
  const auto r = run_child("console", ChildConsole::own, d);
  require_exit(r, 0);
  CHECK(r.out == "key=value\n\xEB\x85\xBC\xEB\xAC\xB8\n");  // no CR before LF, UTF-8 bytes unchanged
  CHECK(r.err == "E-RES FMA3_DISABLE\n");
}

TEST_CASE("detach_console_if_sole_user detaches only the sole user of a console (2.5.7)", "[platform][console]") {
  const auto d = platform_test::scratch_dir("console_detach");
  require_exit(run_child("detach_own", ChildConsole::own, d), 0);
  require_exit(run_child("detach_shared", ChildConsole::shared, d), 0);
}

TEST_CASE("interrupt handler: first Ctrl+C counted, second ends with exit code 5 (2.6.6)", "[platform][signal]") {
  const auto d = platform_test::scratch_dir("signal_c");
  require_exit(run_child("ctrl_c", ChildConsole::own, d), sim::platform::kInterruptExitCode);
}

TEST_CASE("interrupt handler: Ctrl+Break to the process group behaves the same", "[platform][signal]") {
  const auto d = platform_test::scratch_dir("signal_break");
  require_exit(run_child("ctrl_break", ChildConsole::own_new_group, d), sim::platform::kInterruptExitCode);
}

TEST_CASE("interrupt handler: a counter preset to 1 ends at the first signal (other commands)",
          "[platform][signal]") {
  const auto d = platform_test::scratch_dir("signal_preset");
  require_exit(run_child("ctrl_c_preset", ChildConsole::own, d), sim::platform::kInterruptExitCode);
}

TEST_CASE("install_interrupt_handler refuses a null counter", "[platform][signal]") {
  CHECK_FALSE(sim::platform::install_interrupt_handler(nullptr));
  CHECK(sim::platform::kInterruptExitCode == 5);  // EQ-02-003, second signal
}
