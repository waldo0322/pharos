// SPDX-License-Identifier: MIT
// The checks before replay reads a run folder (CH12 12.11.4, REQ-LOG-027; CH13 13.2.15), in the order of the spec:
//   (1) DONE exists, has the three-line form of CH12 12.1.3 and its status is not REJECTED;
//   (2) the SHA-256 of manifest.json equals DONE's manifest_sha256, the manifest passes the embedded schema
//       (schemas/manifest.schema.json, CH12 12.7.6) and DONE's status and result hash are the manifest's run.status
//       and results.result_hash (CH12 12.1.3, 12.7.1); then the effective level log.level is at least L2 and the
//       minimum L2 file set is in log.files;
//   (3) every file of log.files exists and the SHA-256 of its content equals sha256_content;
//   (4) the MAJOR of every CSV schema the folder uses (schemas.csv and log.files[].schema) equals the program's;
//   (5) config.resolved.toml and scenario.resolved.toml exist, each has a config.files entry, and their SHA-256 values
//       equal those entries.
// Any failure refuses the folder with its reason. A folder that passes is returned with every file read into memory, so
// the index worker never reopens the folder.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "core/serial/json.hpp"
#include "core/serial/schema.hpp"
#include "core/services.hpp"
#include "gui/replay/run_files.hpp"
#include "log/log_api.hpp"

namespace sim::gui::replay {

enum class OpenFailure : std::uint8_t {
  NONE,
  NOT_A_FOLDER,      // the path is not a folder
  NO_DONE,           // (1) DONE missing
  DONE_FORMAT,       // (1) DONE is not the three-line form
  REJECTED,          // (1) the run was REJECTED
  NO_MANIFEST,       // (2) manifest.json missing
  MANIFEST_HASH,     // (2) SHA-256 of manifest.json differs from DONE
  MANIFEST_JSON,     // (2) manifest.json is not JSON
  MANIFEST_SCHEMA,   // (2) manifest.json fails the schema
  DONE_MANIFEST,     // (2) DONE's status or result hash differs from the manifest's run.status or results
  LEVEL,             // 12.11.4: effective level L1 or lower
  FILE_SET,          // 12.11.4: a file of the minimum L2 set is not in log.files
  FILE_MISSING,      // (3) a file of log.files does not exist (or its path leaves the folder)
  FILE_HASH,         // (3) sha256_content differs
  SCHEMA_MAJOR,      // (4) a schema MAJOR differs from the program's
  CONFIG_FILE,       // (5) config.resolved.toml or scenario.resolved.toml missing, not in config.files or not equal
};

std::string_view to_token(OpenFailure f) noexcept;       // "NO_DONE", ...
std::string_view message_key(OpenFailure f) noexcept;    // string-table key "replay.error.<token in lower case>"

struct OpenError {
  OpenFailure reason = OpenFailure::NONE;
  std::string file;     // the file concerned, relative to the run folder ("" when none)
  std::string detail;   // a token, version or level for the message ("" when none)
  bool ok() const noexcept { return reason == OpenFailure::NONE; }
};

// A run folder that passed the checks, with its files in memory.
struct RunFolder {
  std::filesystem::path dir;
  std::string done_status;                                   // DONE status token (the manifest's run.status)
  std::string result_hash;                                   // DONE result_hash (the manifest's results.result_hash)
  std::string manifest_hash;                                 // digest of the verified manifest bytes
  serial::Value manifest;                                    // parsed manifest.json
  log::LogLevel level = log::LogLevel::L2;                   // log.level
  std::array<std::optional<std::string>, core::file_id::kCount> csv;  // content of each CSV log present
  bool looks_1_0 = false;                                    // looks.csv is recorded as version 1.0 (no dwell_us column)
  std::string config_toml;                                   // config.resolved.toml
  std::string scenario_toml;                                 // scenario.resolved.toml
  std::uint64_t csv_bytes() const noexcept;                  // total CSV bytes (index progress)
};

// The minimum file set of CH12 12.11.4 besides DONE and manifest.json.
inline constexpr std::array<core::FileId, 8> kRequiredL2Files{
    core::file_id::kSummary, core::file_id::kQuant,      core::file_id::kTargets, core::file_id::kTracks,
    core::file_id::kEvents,  core::file_id::kEvalEvents, core::file_id::kLooks,   core::file_id::kTruth};

// The embedded manifest schema (registry unit's schema blob), compiled. nullopt (and *error) when it is missing.
std::optional<serial::JsonSchema> embedded_manifest_schema(std::string* error = nullptr);

// MAJOR of a "MAJOR.MINOR" version text; nullopt when the text has another form.
std::optional<std::uint32_t> version_major(std::string_view version) noexcept;

// A reader-facing diagnosis for DONE bytes already rejected by parse_done.
std::string damaged_done_detail(std::string_view bytes);

// Runs the checks on dir. On success out holds the folder; on failure out is unspecified.
OpenError check_run_folder(const std::filesystem::path& dir, const serial::JsonSchema& manifest_schema,
                           RunFolder& out);

// Check (4) alone, on the parsed manifest of the folder: sets out.looks_1_0; the SCHEMA_MAJOR failure of the first CSV
// log whose recorded version has another MAJOR than the program's, else nullopt.
std::optional<OpenError> csv_versions_check(const serial::Value& manifest, RunFolder& out);

// Check (5) alone, on the parsed manifest of the folder: reads both resolved files into out.config_toml and
// out.scenario_toml; the CONFIG_FILE failure of the first file that is missing, has no config.files entry or does not
// match it, else nullopt.
std::optional<OpenError> resolved_files_check(const std::filesystem::path& dir, const serial::Value& manifest,
                                              RunFolder& out);

}  // namespace sim::gui::replay
