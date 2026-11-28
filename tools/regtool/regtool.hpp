// SPDX-License-Identifier: MIT
// tools/regtool/regtool.hpp. The build tool sim_regtool (CH02 2.8.2 Algorithm 2.7, INF-REGISTRY-v1): parses the
// registry files, checks the fields of CH02 2.8.1 and the cross checks, computes H_reg (EQ-02-001), and writes
// generated/registry_blob.cpp and generated/schema_blob.cpp.
// Links sim_serial, sim_base and sim_api only (CH02 2.1.3), plus the dependency-free condition grammar.
#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/toml_tree.hpp"

namespace sim::regtool {

// One input file: path(f) of Algorithm 2.7 ("registry/rad.toml") and bytes.
struct InputFile {
  std::string path;
  std::string bytes;
};

struct ParsedFile {
  std::string path;
  serial::TomlValue tree;
};

// One build error: the file (and field) it concerns and an English message.
struct Problem {
  std::string where;
  std::string message;
};

// TOML 1.0 parse of every file with the S0 rules of sim_serial (date-time values, inf, nan and non-finite reals
// are errors, Algorithm 2.7). Files that fail are left out of out.
void parse_files(const std::vector<InputFile>& in, std::vector<ParsedFile>& out, std::vector<Problem>& problems);

// EQ-02-001: blob = UTF8(JCS({path(f): J(T(f))})) and H_reg = SHA-256(blob).
struct Blob {
  std::string jcs;
  std::string hash_hex;
  bool ok = false;  // false when JCS refused a value (a programming error in the inputs)
};
Blob registry_blob(const std::vector<ParsedFile>& files);

// The field rules of CH02 2.8.1 (REGISTRY files), of appendix E E.1.3 (registry/deviations.toml) and the MODEL-DATA
// header, and the cross checks of Algorithm 2.7. files: every registry file of the build. config_schema: the
// committed schemas/config.schema.toml (its elements must repeat type, unit, default and range of every param key);
// nullptr skips that check. plugin_ids: the ALG IDs of SIM_PLUGIN_LIST.
void check_registry(const std::vector<ParsedFile>& files, const serial::TomlValue* config_schema,
                    const std::vector<std::string>& plugin_ids, std::vector<Problem>& problems);

// Number of [[entry]] elements over the files.
std::size_t entry_count(const std::vector<ParsedFile>& files);

// ------------------------------------------------------------------------------------------ generated sources

// Text of generated/registry_blob.cpp (CH02 2.10.2): the blob, H_reg, the entry count.
std::string registry_blob_source(const Blob& blob, std::size_t entries);
// Text of generated/schema_blob.cpp: every file of schemas/ (path byte order).
std::string schema_blob_source(const std::vector<InputFile>& schema_files);

// ------------------------------------------------------------------------------------------ the whole build step

struct BuildOptions {
  std::filesystem::path root;        // repository root: registry/, schemas/
  std::filesystem::path out;         // folder of the generated files
  std::vector<std::string> plugins;  // SIM_PLUGIN_LIST
};

struct BuildResult {
  std::vector<Problem> problems;  // empty on success
  std::size_t files = 0;          // registry files in F
  std::size_t entries = 0;
  std::string hash_hex;           // H_reg
};

// Algorithm 2.7: reads F, checks it, and writes registry_blob.cpp and schema_blob.cpp to o.out when no problem was
// found (each only when its bytes change).
BuildResult run_build(const BuildOptions& o);

}  // namespace sim::regtool
