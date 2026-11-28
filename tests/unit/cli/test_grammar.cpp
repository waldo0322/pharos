// SPDX-License-Identifier: MIT
// The command-line grammar of CH02 2.5.3 with the option table of 2.5.2: TV-ARC-010 (24 rule-token cases, 4 passing
// command lines, all from the spec tables), the tokens outside the v1 grammar (CH02 "Excluded and deferred scope"),
// the parsed values, and the message line of a command-level E-CFG.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

#include "app/cli.hpp"
#include "unit/cli/cli_test_util.hpp"

namespace {

namespace cli = sim::app::cli;

std::vector<std::string> split(std::string_view s) {
  std::vector<std::string> out;
  std::size_t i = 0;
  while (i < s.size()) {
    while (i < s.size() && s[i] == ' ') ++i;
    const std::size_t from = i;
    while (i < s.size() && s[i] != ' ') ++i;
    if (i > from) out.emplace_back(s.substr(from, i - from));
  }
  return out;
}

// "OK" when the command line passes the checks, else the rule token.
std::string verdict(std::string_view line) {
  const std::vector<std::string> args = split(line);
  const cli::ParseResult r = cli::parse_command_line(args);
  return r.error ? r.error->rule : std::string("OK");
}

}  // namespace

TEST_CASE("TV-ARC-010: 24 command lines give their rule token, exit code 2, no folder", "[cli][tv][TV-ARC-010]") {
  REQUIRE(std::size(clitest::kTvArc010) == 24);
  for (const clitest::TvArc010Row& row : clitest::kTvArc010) {
    INFO(row.line);
    CHECK(verdict(row.line) == row.expected);
    // Through the command path: one E-CFG line on standard error with the token, exit code 2, nothing on standard
    // output (the command never runs, so no folder can be made).
    const clitest::Result r = clitest::run_in_process(split(row.line));
    CHECK(r.code == 2);
    CHECK(r.out.empty());
    const std::vector<std::string> lines = clitest::lines_of(r.err);
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].rfind("E-CFG " + std::string(row.expected) + " argv#", 0) == 0);
  }
}

TEST_CASE("TV-ARC-010: the 4 passing command lines raise no grammar error", "[cli][tv][TV-ARC-010]") {
  // Valid cases (1), (2), (4) and (5) (CH02 2.5.5).
  REQUIRE(std::size(clitest::kTvArc010Pass) == 4);
  for (const std::string_view line : clitest::kTvArc010Pass) {
    INFO(line);
    CHECK(verdict(line) == "OK");
  }
}

TEST_CASE("CH02 2.5.3: tokens outside the v1 grammar (excluded and deferred scope)", "[cli][grammar]") {
  // The CH15 analysis commands and their options, the exporter list kind, unknown verification bundles and their options
  // --conformance are no command, option, kind or bundle of 2.5.3.
  for (const char* line : {"--hypotheses p.toml --out o", "--margins p.toml --out o", "--edf-calibrate e.toml --out o",
                           "--report i.toml --out o", "--repro-judge smoke --out o", "--run a.toml --out o --campaigns d",
                           "--run a.toml --out o --mode CONFIRM", "--run a.toml --out o --lineage l.json",
                           "--run a.toml --out o --self-test", "--run a.toml --out o --conformance q.toml",
                           "--verify unknown-bundle ALG-EDF-v1"}) {
    INFO(line);
    CHECK(verdict(line) == "CLI_UNKNOWN_OPTION");
  }
  CHECK(verdict("--list exporters") == "CLI_VALUE");
}

TEST_CASE("CH02 2.5.3: decision order, values and argument positions", "[cli][grammar]") {
  // Left to right: the first CLI_UNKNOWN_OPTION or CLI_VALUE stops the reading, before the command count.
  CHECK(verdict("--run a.toml --run b.toml --fast") == "CLI_UNKNOWN_OPTION");
  CHECK(verdict("--seed x --version --help") == "CLI_VALUE");
  // After the reading: CLI_COMMANDS, CLI_DUPLICATE, CLI_NOT_APPLICABLE, CLI_REQUIRED in this order.
  CHECK(verdict("--run a.toml --seed 1 --seed 2 --threads 3") == "CLI_DUPLICATE");
  CHECK(verdict("--run a.toml --threads 3") == "CLI_NOT_APPLICABLE");
  CHECK(verdict("--campaign c.toml --overwrite") == "CLI_NOT_APPLICABLE");
  // uint: decimal digits only.
  CHECK(verdict("--run a.toml --out o --seed +1") == "CLI_VALUE");
  CHECK(verdict("--run a.toml --out o --seed 0x10") == "CLI_VALUE");
  CHECK(verdict("--run a.toml --out o --seed 007") == "OK");
  CHECK(verdict("--run a.toml --out o --run-index 4294967296") == "CLI_VALUE");
  CHECK(verdict("--campaign c.toml --out o --threads 257") == "CLI_VALUE");
  CHECK(verdict("--run a.toml --out o --seed 99999999999999999999999") == "CLI_VALUE");
  // Missing values, --verify bundles, --set repeatable, no command at all.
  CHECK(verdict("--run") == "CLI_VALUE");
  CHECK(verdict("--run a.toml --out") == "CLI_VALUE");
  CHECK(verdict("--verify unknown-bundle") == "CLI_UNKNOWN_OPTION");   // unknown bundle token
  CHECK(verdict("--verify vectors --out o") == "OK");
  CHECK(verdict("--verify golden") == "OK");
  CHECK(verdict("--run a.toml --out o --set a.b=1 --set c.d=2") == "OK");
  CHECK(verdict("--allow-unknown-keys") == "CLI_COMMANDS");
  CHECK(verdict("") == "OK");   // GUI mode

  const std::vector<std::string> args = split(
      "--set x=1 --run s.toml --seed 12 --run-index 3 --out o --overwrite --allow-unknown-keys --set y='z'");
  const cli::ParseResult r = cli::parse_command_line(args);
  REQUIRE_FALSE(r.error);
  const cli::CommandLine& c = r.line;
  CHECK(c.command == cli::Command::kRun);
  CHECK(c.command_arg == 3);
  CHECK(c.path == "s.toml");
  CHECK(c.seed == 12);
  CHECK(c.run_index == 3u);
  CHECK(c.out == "o");
  CHECK(c.overwrite);
  CHECK(c.allow_unknown_keys);
  CHECK(c.set_list == std::vector<std::string>{"x=1", "y='z'"});
  REQUIRE(c.find(cli::Option::kSeed) != nullptr);
  CHECK(c.find(cli::Option::kSeed)->arg == 5);

  const cli::ParseResult v = cli::parse_command_line(split("--verify golden"));
  REQUIRE_FALSE(v.error);
  CHECK(v.line.bundle == cli::Bundle::kGolden);
  const cli::ParseResult l = cli::parse_command_line(split("--list plugins"));
  REQUIRE_FALSE(l.error);
  CHECK(l.line.list == cli::ListKind::kPlugins);
  CHECK(cli::parse_command_line(split("--verify")).line.bundle == cli::Bundle::kSmoke);
  const cli::ParseResult camp =
      cli::parse_command_line(split("--campaign c.toml --out o --threads 8 --rerun-aborted --verify-done --set a.b=1"));
  REQUIRE_FALSE(camp.error);
  CHECK(camp.line.command == cli::Command::kCampaign);
  CHECK(camp.line.path == "c.toml");
  CHECK(camp.line.threads == 8);
  CHECK(camp.line.rerun_aborted);
  CHECK(camp.line.verify_done);
  CHECK(camp.line.set_list == std::vector<std::string>{"a.b=1"});

  // The argument at fault and the CH10 10.5.3 line.
  const cli::ParseResult e = cli::parse_command_line(split("--run a.toml --out o --seed -1"));
  REQUIRE(e.error);
  CHECK(e.error->arg == 6);
  CHECK(e.error->line() == "E-CFG CLI_VALUE argv#6 - = -: --seed needs a decimal integer in [0, 9223372036854775807]");
  const cli::ParseResult d = cli::parse_command_line(split("--run a.toml --out o --out p"));
  REQUIRE(d.error);
  CHECK(d.error->arg == 5);
  // No path value is echoed in a message (CH02 2.4b.1).
  const cli::ParseResult u = cli::parse_command_line(split("--run secret/dir/a.toml --out=o"));
  REQUIRE(u.error);
  CHECK(u.error->line().find("secret") == std::string::npos);
  CHECK(u.error->line().find("--out=o") == std::string::npos);
}

TEST_CASE("CH02 2.5.1: command and option tokens", "[cli][grammar]") {
  CHECK(cli::command_token(cli::Command::kNone).empty());
  CHECK(cli::command_token(cli::Command::kHelp) == "--help");
  CHECK(cli::option_token(cli::Option::kOverwrite) == "--overwrite");
  CHECK(cli::rule_token(cli::Rule::kNotApplicable) == "CLI_NOT_APPLICABLE");
  // Every command token of the grammar parses with its value.
  for (const char* line : {"--run a --out o", "--campaign c --out o", "--replay r", "--gui-script g", "--validate v",
                           "--model-card m", "--verify all", "--list plugins", "--version", "--help"}) {
    INFO(line);
    CHECK(verdict(line) == "OK");
  }
}
