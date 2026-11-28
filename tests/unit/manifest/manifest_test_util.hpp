// SPDX-License-Identifier: MIT
// tests/unit/manifest/manifest_test_util.hpp: shared helpers of the manifest unit tests: test data and output folders
// (UTF-8 paths of the build tree), SHA-256 text, the compiled embedded schemas, and the inputs that reproduce the
// TV-LOG-006 sample manifest (CH12 12.7.7) through the builder.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/hash/record_hasher.hpp"
#include "core/hash/sha256.hpp"
#include "core/serial/json.hpp"
#include "core/serial/schema.hpp"
#include "log/csv_writer.hpp"
#include "log/log_sink.hpp"
#include "log/manifest.hpp"
#include "log/manifest_inputs.hpp"

#ifndef PILOT_MANIFEST_DATA_DIR_U8
#error "PILOT_MANIFEST_DATA_DIR_U8 must name the copied test data folder (cmake/units/manifest.cmake)"
#endif
#ifndef PILOT_MANIFEST_OUT_DIR_U8
#error "PILOT_MANIFEST_OUT_DIR_U8 must name the test output folder (cmake/units/manifest.cmake)"
#endif

namespace mt {

namespace fs = std::filesystem;

inline fs::path data_path(std::string_view name) {
  return fs::path(PILOT_MANIFEST_DATA_DIR_U8) / fs::path(std::u8string(name.begin(), name.end()));
}

inline std::string read_file(const fs::path& p) {
  std::ifstream is(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(is), std::istreambuf_iterator<char>());
}

inline std::string read_data(std::string_view name) { return read_file(data_path(name)); }

// A fresh, empty folder under the test output root.
inline fs::path fresh_dir(std::string_view name) {
  const fs::path p = fs::path(PILOT_MANIFEST_OUT_DIR_U8) / fs::path(std::u8string(name.begin(), name.end()));
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p);
  return p;
}

inline std::string sha_hex(std::string_view bytes) { return sim::hash::to_hex(sim::hash::sha256(bytes)); }

inline std::vector<std::byte> unhex(std::string_view hex) {
  std::vector<std::byte> out;
  auto nib = [](char c) -> int { return c <= '9' ? c - '0' : c - 'a' + 10; };
  for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
    out.push_back(static_cast<std::byte>(nib(hex[i]) * 16 + nib(hex[i + 1])));
  }
  return out;
}

inline std::vector<std::string> lines_of(std::string_view text) {
  std::vector<std::string> out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t nl = text.find('\n', pos);
    out.emplace_back(text.substr(pos, nl - pos));
    if (nl == std::string_view::npos) break;
    pos = nl + 1;
  }
  return out;
}

inline sim::serial::Value parse(std::string_view text) {
  sim::serial::JsonParseResult r = sim::serial::parse_json(text);
  if (!r.ok) throw std::runtime_error("test JSON: " + r.error.message);
  return std::move(r.value);
}

// Compiled embedded schemas (compiled once per test process).
const sim::serial::JsonSchema& manifest_schema();
const sim::serial::JsonSchema& campaign_schema();

// SHA-256 of an ASCII text: the format example hashes of TV-LOG-006 / TV-LOG-010 ("registry example", ...).
inline std::string example_hash(std::string_view text) { return sha_hex(text); }

// The TV-LOG-003 records through a RecordHasher (the results member of TV-LOG-006).
sim::hash::ResultSummary tv003_results();

// log.files of the TV-LOG-006 sample: the six L1 files of TV-LOG-004 (CH12 12.12.2).
std::vector<sim::log::FileStats> tv004_l1_files();

// The PRM records of the TV-LOG-006 sample (generator PRM_RECORDS) as the J form of registry/deviations.toml.
sim::serial::Value tv006_deviations();

// The inputs of the TV-LOG-006 sample: every value as CH12 12.7.7 and its generator give it.
std::unique_ptr<sim::log::ManifestInputs> tv006_inputs();

// A request over the given inputs: status OK, no stop, TV-LOG-003 results, level L1 (the level the bus was opened
// with), the TV-LOG-004 files.
struct Tv006Request {
  std::unique_ptr<sim::log::ManifestInputs> inputs = tv006_inputs();
  sim::hash::ResultSummary results = tv003_results();
  std::vector<sim::log::FileStats> files = tv004_l1_files();
  sim::log::RunStatus status = sim::log::RunStatus::OK;
  const sim::log::RunStop* stop = nullptr;
  sim::log::LogLevel level = sim::log::LogLevel::L1;
  std::vector<std::pair<std::string, double>> extra_perf;
  sim::log::ManifestRequest request() const {
    return sim::log::ManifestRequest{status, stop, results, level, files, extra_perf, *inputs};
  }
};

// A minimal schema-valid input set (constants of the executable and the run identity) for status-rule tests.
std::unique_ptr<sim::log::ManifestInputs> minimal_inputs();

}  // namespace mt
