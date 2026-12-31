// SPDX-License-Identifier: MIT
// Fixtures of the gui_compare tests: manifests of synthetic policy runs (the configuration, plug-in metadata and
// validation entries that the 13.2.13 rules read), and finished run folders built from the TV-LOG-004 files by the
// gui_replay test helpers (tests/unit/gui_replay/replay_test_util.hpp), edited afterwards with the manifest and DONE
// kept consistent. Plug-ins that the build does not have (ALG-VKB-v1, ALG-WB-v1, ALG-QRAM-v1) appear only as manifest
// data, which is all the COMPARE logic reads.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "gui/panels/compare/compare_logic.hpp"
#include "replay_test_util.hpp"

namespace ct {

namespace fs = std::filesystem;
using sim::serial::Value;

Value json(std::string_view text);  // parses or throws

// The policies of TST-GUI-014 (REQ-GUI-032 (f), (g)) as configuration and plug-in metadata.
enum class Policy { EDF, EDF_OTHER_TABLE, VKB, WB, QRAM };

struct RunSpec {
  Policy policy = Policy::EDF;
  std::string decovh;                // models.MDL-RRM-DECOVH-v1 variant; "" = the policy's usual one
  std::string overload = "DEFER-MINREV";
  std::string build_config = "Release";
  std::string truth_digest = "e41bbc5a02abebcfaf14d6151dddc58293aab96a70139278f907853ec3cd79c6";
  std::string result_hash;           // "" = from the policy
  std::string level = "L3";          // logging.level in config.resolved (hash-excluded)
  bool extra_group = false;          // a target_group only this run has (rule 3, non-policy)
  bool inactive_group = false;       // a W-CFGINACTIVE entry for target_group (rule 3, not counted)
};

// config.resolved of a run (CH12 12.7.1: TOML integers as decimal strings).
Value resolved_config(const RunSpec& r);
// The TV-LOG-006 manifest with r applied: config.resolved, run.policy_name, plugins[], validation, results, build.
void apply(Value& manifest, const RunSpec& r);
Value manifest_of(const RunSpec& r);

// The K_0 the tests use: the build's own (embedded configuration schema), so that labels and recording settings drop out as in
// EQ-12-013.
const std::vector<std::string>& k0();

// A finished run folder (TV-LOG-004 files, L3 unless spec.level says otherwise) with r applied to its manifest.
fs::path run_folder(std::string_view name, const RunSpec& r, replay_test::FinishSpec spec = {});
// Replaces one log file of a finished folder and keeps log.files, manifest.json and DONE consistent.
void replace_log_file(const fs::path& dir, std::string_view file, std::string_view content);

// targets.csv with one row per (id, state, cause), the other columns from the TV-LOG-004 row.
std::string targets_csv(std::span<const sim::gui::compare::TargetRow> rows);
// summary.csv of the TV-LOG-004 rows with the value column of row i replaced by values[i] (empty: keep).
std::string summary_csv(std::span<const std::string> values);

}  // namespace ct
