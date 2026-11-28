// SPDX-License-Identifier: MIT
// The folder check of the COMPARE screen (CH13 13.2.13 open check 1): CH12 12.11.4 checks (1) - (4) at any log level.
// Replay's check_run_folder (gui/replay/open_checks.hpp) adds the 12.11.4 level rule (L2 or higher) and the L2 file
// set, which 13.2.13 asks only for the time-axis comparison; a summary-only comparison opens L0 and L1 folders too.
//   (1) DONE exists, has the three-line form of CH12 12.1.3 and its status is not REJECTED;
//   (2) the SHA-256 of manifest.json equals DONE's manifest_sha256, the manifest passes the embedded schema and DONE's
//       status and result hash are the manifest's run.status and results.result_hash (log::done_contradiction);
//   (3) every file of log.files exists inside the folder and the SHA-256 of its content equals sha256_content;
//   (4) the MAJOR of every CSV schema the folder uses (schemas.csv and log.files[].schema) equals the program's.
// The summary comparison and the per-target table need summary.csv and targets.csv, which every level writes
// (CH12 12.1a.2, L0 row); the time axis needs the replay index inputs (the L2 file set and the two resolved files).
#pragma once

#include <filesystem>
#include <string>

#include "core/serial/schema.hpp"
#include "gui/replay/open_checks.hpp"

namespace sim::gui::compare {

// A folder that passed the checks, with its files in memory. time_axis is the replay
// requirement of 12.11.4 and 13.2.15: level L2 or higher, the L2 file set in log.files and check (5), both resolved
// TOML files present, listed in config.files and equal to their hashes there; time_axis_block says which one failed.
struct CompareFolder {
  replay::RunFolder folder;
  std::string manifest_hash;
  bool time_axis = false;
  replay::OpenError time_axis_block;   // LEVEL, FILE_SET or CONFIG_FILE when !time_axis
};

replay::OpenError read_compare_manifest(const std::filesystem::path& dir, const serial::JsonSchema& manifest_schema,
                                        replay::RunFolder& folder, std::string& manifest_hash);

// Runs checks (1) - (4) on dir and reads every file of log.files. On failure out is unspecified.
replay::OpenError check_compare_folder(const std::filesystem::path& dir, const serial::JsonSchema& manifest_schema,
                                       CompareFolder& out);
// Verify retained evidence using the staging marker when DONE could not be published.
replay::OpenError check_staging_folder(const std::filesystem::path& dir, const serial::JsonSchema& manifest_schema,
                                       CompareFolder& out);

}  // namespace sim::gui::compare
