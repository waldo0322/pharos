// SPDX-License-Identifier: MIT
// src/app/cli.hpp (sim_app). The command line of pharos.exe (CH02 2.5): the grammar and the six rule tokens of 2.5.3
// with the option table of 2.5.2, the main procedure of Algorithm 2.4 after the entry point's first steps, the
// start self-check (2.7a.2, 2.8.3), the exit code of EQ-02-003, and the commands --run, --campaign (CH03
// Algorithm 3.9 on src/app/campaign.hpp), --validate of a scenario or a campaign file, --version, --help, --list,
// --model-card and --verify (smoke, vectors, golden, all; src/app/verify.hpp). The entry point itself is
// src/app/main.cpp (target pharos).
//
// A command whose code does not exist yet passes the grammar check and then answers the command-level E-CFG
// CLI_NOT_BUILT with exit code 2: --replay, --gui-script and --model-card of a campaign folder.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/config/plugin_views.hpp"
#include "core/config/schema.hpp"
#include "core/errors.hpp"
#include "core/registry/registry.hpp"
#include "log/log_api.hpp"

namespace sim::world {
class IScenarioResolver;
}

namespace sim::app::cli {

// ---- grammar (CH02 2.5.3) ----------------------------------------------------------------------------------------

enum class Command : std::uint8_t {
  kNone,  // no argument: GUI mode
  kRun, kCampaign, kReplay, kGuiScript, kValidate, kModelCard, kVerify, kList, kVersion, kHelp,
};
[[nodiscard]] std::string_view command_token(Command c) noexcept;   // "--run", ...; "" for kNone

// The options of 2.5.2, in the order of its table.
enum class Option : std::uint8_t {
  kSet, kAllowUnknownKeys, kSeed, kRunIndex, kOut, kThreads, kRerunAborted, kVerifyDone, kOverwrite,
};
[[nodiscard]] std::string_view option_token(Option o) noexcept;      // "--set", ...

// The six rule tokens of 2.5.3, all E-CFG with exit code 2.
enum class Rule : std::uint8_t { kCommands, kUnknownOption, kValue, kDuplicate, kNotApplicable, kRequired };
[[nodiscard]] std::string_view rule_token(Rule r) noexcept;          // "CLI_COMMANDS", ...

enum class Bundle : std::uint8_t { kSmoke, kVectors, kGolden, kAll };   // --verify [<bundle>]
enum class ListKind : std::uint8_t { kModels, kPlugins };               // --list <kind>

struct GivenOption {
  Option option;
  std::size_t arg;   // 1-based argv index of the option token
};

// A command line that passed the checks of 2.5.3. Values are the UTF-8 argument bytes as the operating system gave
// them (paths are not normalised).
struct CommandLine {
  Command command = Command::kNone;
  std::size_t command_arg = 0;            // 1-based argv index of the command token; 0 for kNone
  std::string path;                       // value of --run, --campaign, --replay, --gui-script, --validate,
                                          // --model-card
  Bundle bundle = Bundle::kSmoke;         // --verify; kSmoke when no bundle token follows
  ListKind list = ListKind::kModels;
  std::vector<std::string> set_list;      // --set, left to right (layer L5)
  bool allow_unknown_keys = false;
  std::optional<std::int64_t> seed;       // [0, 2^63 - 1]
  std::optional<std::uint32_t> run_index; // [0, 2^32 - 1]
  std::optional<std::string> out;
  std::optional<std::int32_t> threads;    // [1, 256]
  bool rerun_aborted = false;
  bool verify_done = false;
  bool overwrite = false;
  std::vector<GivenOption> options;       // every option token in argument order

  [[nodiscard]] const GivenOption* find(Option o) const noexcept;
};

// A command-level E-CFG (CH02 2.4b.6): one of the six rule tokens, or CLI_NOT_BUILT, CLI_NO_GUI.
struct CliError {
  std::string rule;
  std::size_t arg = 0;   // 1-based argv index of the token at fault; 0 when no single token is
  std::string text;      // English; holds option and command names and numbers, never a path (CH02 2.4b.1)
  // The CH10 10.5.3 line "E-CFG <rule> argv#<n> - = -: <text>".
  // Use the argument position as the source and "-" for both path and value.
  [[nodiscard]] std::string line() const;
};

struct ParseResult {
  CommandLine line;
  std::optional<CliError> error;   // the first rule that applies, in the decision order of 2.5.3
};

// args: argv[1], argv[2], ... in UTF-8. No argument gives Command::kNone without error.
[[nodiscard]] ParseResult parse_command_line(std::span<const std::string> args);

// ---- exit code (CH02 EQ-02-003) -----------------------------------------------------------------------------------

// The facts of the planned runs of a --run or --campaign command (EQ-02-003 lines 6 and 7).
[[nodiscard]] core::ExitFacts facts_of_runs(std::span<const log::RunStatus> planned);

// ---- process context ----------------------------------------------------------------------------------------------

// Standard output and standard error of the command. Each call writes the bytes as given (console_init put both
// streams into binary mode, so "\n" is LF, CH02 2.5.6).
class Output {
 public:
  virtual ~Output() = default;
  virtual void out(std::string_view text) = 0;
  virtual void err(std::string_view text) = 0;
};

class StdStreams final : public Output {
 public:
  void out(std::string_view text) override;
  void err(std::string_view text) override;
};

struct Process;

// GUI_MAIN(REG) of Algorithm 2.4; nullptr in an executable built without the GUI (CH02 2.10.2 SIM_BUILD_GUI = OFF).
// It receives the whole process context: the GUI on the engine needs the schema, the plug-in table, the deployment
// root and the executable constants besides the registry (src/app/main.cpp, app::GuiEngineServices).
using GuiEntry = int (*)(const Process& p);

// What every command reads: built once by the main procedure (or by a test) and never changed.
struct Process {
  const core::registry::Registry& registry;
  const core::config::Schema& schema;
  core::config::RegistrationTable plugins;
  std::filesystem::path deploy_root;     // platform::deploy_root_of(the executable) (CH10 10.1.2)
  std::string spec_version;              // tool.spec_version
  std::string exe_sha256;                // build.exe_sha256
  int fma3_enable_ret = 0;               // env.fma3_enable_ret
  std::atomic<int>* interrupts = nullptr;   // the interrupt counter of 2.6.6 (sim_app owns it); may be null
  GuiEntry gui = nullptr;
  Output& io;
  const world::IScenarioResolver* validation_resolver = nullptr;  // --validate only
};

// The --version lines of 2.5.6 (14, in order, each "key=value" without the line end).
[[nodiscard]] std::vector<std::string> version_lines(const Process& p);

// Runs a command line that passed the grammar check and returns the exit code (EQ-02-003).
[[nodiscard]] int execute(const CommandLine& cmd, const Process& p);
// parse_command_line, the interrupt rule of 2.6.6, then execute. A grammar error prints its line to standard error
// and returns 2.
[[nodiscard]] int run_arguments(std::span<const std::string> args, const Process& p);

// ---- start self-check (CH02 2.7a.2, 2.8.3) ------------------------------------------------------------------------

// SELF_CHECK of Algorithm 2.4: the code binding table against the registry (2.8.3), then the plug-in registration
// table: 2.7a.2 condition 1 and an ACTIVE ALG entry per registered ID, and conditions 2 - 7 on one object of each
// plug-in made by its factory (init is not called). The short name and layers of that object are kept as the
// registered naming of the process (app::keep_registered_naming), so that no run constructs an object for them.
// Empty when everything holds; else one English line per violation.
[[nodiscard]] std::vector<std::string> self_check(const core::registry::Registry& reg,
                                                  core::config::RegistrationTable plugins);

// ---- main procedure (CH02 Algorithm 2.4) --------------------------------------------------------------------------

// What wmain did before the main procedure: the return value of _set_FMA3_enable(0), console_init, the interrupt
// handler and the UTF-16 to UTF-8 conversion of the arguments.
struct Startup {
  std::vector<std::string> args;          // argv[1..] in UTF-8
  std::size_t bad_arg = 0;                // 1-based index of the first argument that is not well-formed UTF-16
  int fma3_enable_ret = 0;
  std::atomic<int>* interrupts = nullptr;
  std::filesystem::path exe_path;         // platform::executable_path()
  GuiEntry gui = nullptr;
};

// Algorithm 2.4 from load_embedded_registry on: the embedded registry and schema, SELF_CHECK, the SHA-256 of the
// executable file, then run_arguments. Every process-level failure prints one line to standard error and returns 1;
// so does an exception that escapes a command.
[[nodiscard]] int main_procedure(const Startup& s, Output& io);

}  // namespace sim::app::cli
