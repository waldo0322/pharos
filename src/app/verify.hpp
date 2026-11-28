// SPDX-License-Identifier: MIT
// src/app/verify.hpp (sim_app). The built-in verification bundles of pharos.exe --verify (CH02 2.5.5) with the
// runner table, the smoke set, the golden runner and the verdict table:
//   smoke    TV-EXE-006, TV-ARC-001, 002, 008, 013; the H_reg of the deployed registry copy against the embedded one
//            (EQ-02-001); the compile-option check of EQ-02-010; the result hashes of SCN-BLAIR-T1 and SCN-ARC-SINGLE
//            against the result row of their golden folders (CH14 14.7.1; a missing folder is SKIP)
//   vectors  every TV file of <deploy root>/tests/vectors (CH14 14.1.6), judged with its declared tolerance
//   golden   the five stream hashes and the result hash of every golden folder <deploy root>/tests/golden/<SCN ID>/
//            against a run of its scenario (CH14 14.7.1, REQ-VV-018); a scenario of the CH14 golden set without a
//            folder is SKIP
//            Only a folder the file system reports absent is SKIP: a golden path whose status cannot be read, or a
//            listing of tests/golden/ that fails, is a FAIL row naming the path.
//   all      the rows of the three bundles; a row of a later bundle (smoke, vectors, golden) replaces the row of an
//            earlier one with the same id and kind, so that a golden scenario runs once and is judged on all six hashes
// Each test vector is evaluated by its entry in the binding table of the test-vector harness; a vector without an
// entry, or whose entry needs the test executable (Runner::kTests), is NOT-RUN and does not fail the bundle.
// SPEC-GAP: CH14 14.2.4 rule S6 keeps tests/harness out of pharos.exe, while the loader and binding table live
// there. Until they move to src/app/verify/, pharos links them as they are.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/registry/registry.hpp"

namespace sim::app {
class SharedData;
}

namespace sim::app::verify {

enum class Status : std::uint8_t { kPass, kFail, kNotRun, kSkip };
[[nodiscard]] std::string_view status_token(Status s) noexcept;   // PASS, FAIL, NOT-RUN, SKIP

// One row of the verdict table.
struct Row {
  std::string id;       // TV ID, equation ID or golden scenario ID
  std::string kind;     // vector, registry, options, golden
  Status status = Status::kNotRun;
  std::string detail;   // English, one line
};

struct Report {
  std::vector<Row> rows;   // sorted by id bytes
  [[nodiscard]] bool failed() const noexcept;   // a FAIL row: exit code 4 (EQ-02-003)
};

struct Context {
  const core::registry::Registry& registry;   // the embedded registry
  std::filesystem::path deploy_root;          // tests/vectors, tests/golden, registry/ and the golden scenarios are
                                              // read below it
  std::string_view build_config;              // Release or Debug (kappa of EQ-02-010)
  std::string_view compile_options;           // O of the executable (build.compile_options)
};

// ---- golden folders (CH14 14.7.1) -----------------------------------------------------------------------------------

// The golden set of CH14 14.7.1 in ID byte order (SCN-VV-VARIANTS is its experimental member) and the two goldens of
// the smoke bundle.
inline constexpr std::array<std::string_view, 4> kGoldenSet = {"SCN-ARC-SINGLE", "SCN-BLAIR-T1", "SCN-VV-OVERLOAD",
                                                               "SCN-VV-VARIANTS"};
inline constexpr std::array<std::string_view, 2> kSmokeGoldens = {"SCN-ARC-SINGLE", "SCN-BLAIR-T1"};

// What the deployment holds at a golden path: a folder; an established absence (the path does not exist, or names
// something that is not a folder); or a path whose status the file system did not give.
enum class Presence : std::uint8_t { kFolder, kAbsent, kUnreadable };

// One golden ID of a bundle. id is the SCN ID, or "tests/golden" for a listing of that folder that failed; detail is
// the FAIL detail of a kUnreadable entry.
struct GoldenEntry {
  std::string id;
  Presence presence = Presence::kAbsent;
  std::string detail;
};

// The golden IDs a bundle judges, in ID byte order: the two smoke goldens, or the CH14 14.7.1 set and every further
// folder of <deploy root>/tests/golden/ (CH02 2.5.5), each with what the deployment holds for it.
[[nodiscard]] std::vector<GoldenEntry> golden_entries(const Context& ctx, bool smoke_only);

// The work folder of the golden runs of a --verify without --out (CH02 2.5.5), made by one directory creation: of two
// commands that ask for the same folder exactly one gets kMade. kExists: an entry of that name was there (a folder,
// a file or a link), and nothing was made; kFailed: the creation failed and no entry exists.
enum class Reservation : std::uint8_t { kMade, kExists, kFailed };
[[nodiscard]] Reservation reserve_work_folder(const std::filesystem::path& dir);

// One row of hashes.csv (columns stream, major, sha256) or the same values of a run's manifest (results.streams,
// results.result_hash). The result row has an empty major: the result hash has no record-format MAJOR (CH03
// EQ-03-025).
struct HashRow {
  std::string stream;
  std::string major;
  std::string sha256;
};

// What the golden comparison of one scenario has: the six rows of its hashes.csv and the six rows of its run, or the
// reason there are none (a folder or a run that does not give them).
struct GoldenRun {
  std::string problem;           // non-empty: the FAIL detail
  std::vector<HashRow> golden;   // truth, timeline, meas, track, eval, result
  std::vector<HashRow> run;      // the same streams, in the same order
};

// The golden runs of one --verify command (CH02 2.5.5): the folder's scenario, scenarios/<file> or else
// tests/scenarios/<file> of the deployment root (<file> the SCN ID in lower case with '_' for '-', .toml), run through
// run_one with golden.toml's master_seed and run_index into a run folder below out_root, at most once per SCN ID.
// For a scenario of the CH14 14.7.1 golden set the golden is run 0: a golden.toml with another run_index is a
// malformed golden. out_root is made at the first run.
class GoldenRunner {
 public:
  GoldenRunner(const SharedData& shared, std::filesystem::path out_root);
  [[nodiscard]] const GoldenRun& get(const Context& ctx, std::string_view scn_id);

 private:
  const SharedData& shared_;
  std::filesystem::path out_root_;
  std::map<std::string, GoldenRun, std::less<>> done_;
};

[[nodiscard]] Report run_smoke(const Context& ctx, GoldenRunner& goldens);
[[nodiscard]] Report run_vectors(const Context& ctx);
[[nodiscard]] Report run_golden(const Context& ctx, GoldenRunner& goldens);
[[nodiscard]] Report run_all(const Context& ctx, GoldenRunner& goldens);

// The verdict table <out>/verify.csv: header "id,kind,status,detail", one row per Row, LF line ends, RFC 4180
// quoting of a cell that holds a comma or a double quote.
[[nodiscard]] std::string verdict_csv(const Report& r);
// The lines written to standard output: "<status> <id> <kind>: <detail>" per row, then
// "summary rows=<n> pass=<n> fail=<n> not_run=<n> skip=<n>" (CH02 2.5.5).
[[nodiscard]] std::vector<std::string> verdict_lines(const Report& r);

// ---- EQ-02-010 ------------------------------------------------------------------------------------------------------

struct OptionCheck {
  std::vector<std::string> o;          // the canonical option string O as tokens
  std::vector<std::string> missing;    // required options (O_req(kappa)) not in O, table order
  std::vector<std::string> forbidden;  // tokens of O in O_forb, in O order
  [[nodiscard]] bool valid() const noexcept { return missing.empty() && forbidden.empty(); }
};

// O from the option tokens (leading '-' becomes '/', tokens starting with /D, /I or /external:I are dropped) and
// valid(O, kappa) of EQ-02-010. config: "Release" or "Debug".
[[nodiscard]] OptionCheck check_compile_options(std::span<const std::string> tokens, std::string_view config);
// Splits a space-separated option string into tokens.
[[nodiscard]] std::vector<std::string> split_options(std::string_view s);

// ---- EQ-02-001 of the deployed copy ---------------------------------------------------------------------------------

// H_reg of <deploy_root>/registry (every *.toml below it except registry/status/, CH02 2.8.2) computed with the same
// code as sim_regtool; nullopt and *error when the folder is missing or a file does not parse.
[[nodiscard]] std::optional<std::string> deployed_registry_hash(const std::filesystem::path& deploy_root,
                                                                std::string* error);

}  // namespace sim::app::verify
