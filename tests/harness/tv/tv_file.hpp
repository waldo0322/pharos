// SPDX-License-Identifier: MIT
// tests/harness/tv/tv_file.hpp. Loader of the test-vector files of CH14 14.1.6 (tests/vectors/<TV ID>.toml and the
// [[data]] files under tests/vectors/data/), with the strict schema check of REQ-VV-001 and the freeze hash of
// CH14 14.1.4. Conventions: tests/vectors/README.md. No test framework here: the --verify vectors front end of
// sim_app can use the same code.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/serial/toml_tree.hpp"

namespace sim::test::tv {

// A TV file or a binding violates the conventions (missing or mistyped key, bad hex text, ...).
class TvError : public std::runtime_error {
 public:
  using std::runtime_error::runtime_error;
};

enum class Mode : std::uint8_t { kExact, kUlp, kTol, kStat };

struct Tolerance {  // one table of case.tolerance (CH14 14.1.6)
  Mode mode = Mode::kExact;
  double abs = 0.0;        // eps_abs of EQ-14-001 (0 when absent)
  double rel = 0.0;        // eps_rel of EQ-14-001 (0 when absent)
  std::uint64_t ulp = 0;   // bound of EQ-14-002 for mode ULP
  std::string basis;       // EXACT, APPROX-FN, NUMERICAL, ROUNDING, FIGURE, STATISTICAL
};

struct Case {
  std::string name;
  serial::TomlValue input;     // table
  serial::TomlValue expected;  // table without the <key>_hex twins (their bits were checked against <key>)
  std::vector<std::pair<std::string, Tolerance>> tolerance;  // one entry per expected key, in key order
  bool has_stat = false;       // case.stat present (mode STAT)

  const Tolerance& tolerance_of(std::string_view key) const;  // TvError for an unknown key
};

struct DataFile {  // one [[data]] element with the file bytes (SHA-256 checked)
  std::string path;     // repository-relative, under tests/vectors/data/
  std::string sha256;
  std::string format;   // JSON or CSV
  std::string bytes;
};

struct TvFile {
  std::string id;
  std::string title;
  std::vector<std::string> models;
  std::string evidence;
  std::string tag;
  std::string generator_script;
  std::vector<Case> cases;
  std::vector<DataFile> data;
  std::string file_sha256;    // SHA-256 of the file bytes (h_v of EQ-14-004)
  std::string freeze_sha256;  // CH14 14.1.4 TV line hash
  std::filesystem::path repo_root;  // vectors_dir/../..: the tree whose product files (schemas/, scenarios/,
                                    // presets/) a binding may read as the code under test does

  const DataFile& data_file(std::string_view path) const;  // TvError when the TV lists no such file
  // Bytes of a repository-relative file ("schemas/manifest.schema.json", '/' separators, UTF-8). Product inputs
  // only; expected values never come from such a file. TvError when it cannot be read.
  std::string repo_file(std::string_view rel_path) const;
};

struct LoadResult {
  std::optional<TvFile> tv;          // set when errors is empty
  std::vector<std::string> errors;   // schema violations, I/O and parse errors
};

// tests/vectors of the tree: vectors_dir. The repository root is vectors_dir/../.. (paths in [[data]] are relative
// to it). Reads tests/vectors/<id>.toml and every [[data]] file in binary mode.
LoadResult load_tv(const std::filesystem::path& vectors_dir, std::string_view id);

// TV IDs of the files tests/vectors/TV-*.toml, sorted.
std::vector<std::string> list_tv_ids(const std::filesystem::path& vectors_dir);

// CH14 14.1.4: SHA-256 of JCS(J({"cases": [...], "data": [{path, sha256}...]})) of a parsed TV file.
std::string freeze_hash(const serial::TomlValue& doc);

// Text forms fixed by tests/vectors/README.md.
std::optional<double> parse_hex_double(std::string_view text);         // C99 hex float, optional '-', "0x" required
std::optional<std::uint64_t> parse_u64_text(std::string_view text);    // "0x" + exactly 16 lower-case hex digits
std::string u64_text(std::uint64_t v);                                 // the inverse
std::string hex_double_text(double x);                                 // float.hex() form, for messages

}  // namespace sim::test::tv
