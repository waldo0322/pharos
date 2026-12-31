// SPDX-License-Identifier: MIT
// tests/unit/cli/cli_test_util.hpp: fixtures of the command-line tests. The commands run in-process through
// sim::app::cli::run_arguments with a Process built here (output captured in strings), or end to end through
// pharos.exe started as a child process (standard output and error captured in files, exit code returned).
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "app/cli.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/json.hpp"

namespace clitest {

namespace fs = std::filesystem;

fs::path repo_root();      // the tree
fs::path deploy_root();    // the build folder: parent of bin/, staged by sim_stage
fs::path out_root();       // <build>/cli_test_out
fs::path pharos_exe();

const sim::core::config::Schema& schema();
const sim::core::registry::Registry& embedded_registry();
// The embedded registry with one entry title changed: another H_reg, the same models (the W-REGISTRY case of
// CH12 12.9.1).
const sim::core::registry::Registry& other_registry();

// A fresh empty folder <out_root>/<name> (removed first).
fs::path fresh_dir(std::string_view name);
std::string read_text(const fs::path& p);
std::vector<std::string> lines_of(std::string_view text);   // split at LF; no empty last element
std::string u8string(const fs::path& p);
sim::serial::Value read_json(const fs::path& p);            // null when missing or not JSON

class StringOutput final : public sim::app::cli::Output {
 public:
  void out(std::string_view text) override { out_ += text; }
  void err(std::string_view text) override { err_ += text; }
  const std::string& out_text() const noexcept { return out_; }
  const std::string& err_text() const noexcept { return err_; }

 private:
  std::string out_, err_;
};

struct Result {
  int code = -1;
  std::string out;
  std::string err;
};

// run_arguments in this process with the embedded schema, the given registry, the build's registration table, the
// deploy root given (default: the tree, which holds presets/, scenarios/, registry/ and tests/vectors/) and
// fma3_enable_ret 0.
Result run_in_process(const std::vector<std::string>& args, const sim::core::registry::Registry& reg,
                      const fs::path& deploy = repo_root());
Result run_in_process(const std::vector<std::string>& args);
// The same with another registration table (in ALG ID byte order, CH02 2.7a.1), for the plug-in of a user's copy.
Result run_in_process(const std::vector<std::string>& args, const sim::core::registry::Registry& reg,
                      sim::core::config::RegistrationTable table);

// pharos.exe with these arguments (UTF-16 strings, so a test can pass an argument that is not well-formed), in the
// working folder cwd.
Result run_exe(const std::vector<std::wstring>& args, const fs::path& cwd);
std::wstring wide(std::string_view utf8);

// SELF_CHECK of the build's executable (the embedded registry and the registration table): empty when pharos.exe
// starts. The end-to-end tests that need a started executable SKIP with these lines otherwise.
const std::vector<std::string>& exe_self_check();
std::string self_check_text();

// A LOOK campaign file <dir>/two_arms.toml on SCN-BLAIR-T1 (campaign.id CLI-TWO-ARMS) with two policy arms (EDF and
// EDF with the L2 plug-in WMDD), 10 runs per cell (the least evaluation.stat.runs_look_metric allows), runs shortened
// to 20 s, and one [[pair]] over metrics 1, 27, 32, 89. Returns the file path in UTF-8.
std::string write_two_arm_campaign(const fs::path& dir);

// A junction (an NTFS mount point) at link that points to target, which need not exist: a name that exists while
// std::filesystem::exists, which follows it, reports nothing. FSCTL_SET_REPARSE_POINT makes it without privileges.
bool make_junction(const fs::path& link, const fs::path& target);

// TV-ARC-010 of CH02 2.5.3: the six rule tokens x cases 1 - 4 (every case exits with 2), and the valid cases (1), (2),
// (4) and (5).
struct TvArc010Row {
  std::string_view expected;
  std::string_view line;
};
inline constexpr TvArc010Row kTvArc010[] = {
    {"CLI_COMMANDS", "--seed 1"},
    {"CLI_COMMANDS", "--run a.toml --campaign c.toml --out o"},
    {"CLI_COMMANDS", "--run a.toml --run b.toml --out o"},
    {"CLI_COMMANDS", "--version --help"},
    {"CLI_UNKNOWN_OPTION", "--run a.toml --out o --fast"},
    {"CLI_UNKNOWN_OPTION", "--run a.toml --out=o"},
    {"CLI_UNKNOWN_OPTION", "-run a.toml --out o"},
    {"CLI_UNKNOWN_OPTION", "--list models extra"},
    {"CLI_VALUE", "--run a.toml --out o --seed -1"},
    {"CLI_VALUE", "--run a.toml --out o --seed 9223372036854775808"},
    {"CLI_VALUE", "--campaign c.toml --out o --threads 0"},
    {"CLI_VALUE", "--list scenarios"},
    {"CLI_DUPLICATE", "--run a.toml --out o --seed 1 --seed 2"},
    {"CLI_DUPLICATE", "--run a.toml --out o --out p"},
    {"CLI_DUPLICATE", "--campaign c.toml --out o --threads 2 --threads 4"},
    {"CLI_DUPLICATE", "--run a.toml --out o --overwrite --overwrite"},
    {"CLI_NOT_APPLICABLE", "--campaign c.toml --out o --seed 1"},
    {"CLI_NOT_APPLICABLE", "--campaign c.toml --out o --overwrite"},
    {"CLI_NOT_APPLICABLE", "--run a.toml --out o --threads 2"},
    {"CLI_NOT_APPLICABLE", "--version --out o"},
    {"CLI_REQUIRED", "--run a.toml"},
    {"CLI_REQUIRED", "--campaign c.toml"},
    {"CLI_REQUIRED", "--run a.toml --seed 3"},
    {"CLI_REQUIRED", "--campaign c.toml --threads 2"},
};
inline constexpr std::string_view kTvArc010Pass[] = {
    "--run a.toml --out o --seed 9223372036854775807 --run-index 4294967295",
    "--verify",
    "--validate a.toml --seed 3",
    "--campaign c.toml --out o --threads 256 --rerun-aborted --verify-done",
};

}  // namespace clitest
