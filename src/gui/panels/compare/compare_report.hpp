// SPDX-License-Identifier: MIT
// The comparison of two checked run folders as the COMPARE screen shows it (CH13 13.2.13): the identity of both runs,
// the difference list, the "different build" fields, the verdicts, the summary difference, the per-target table (CRN
// pairs only) and whether the time axis is available. Built once when the pair opens; read-only afterwards. Also the
// structured copy of all of it for the script dump (DUMP_VIEW member "compare").
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "gui/panels/compare/compare_folder.hpp"
#include "gui/panels/compare/compare_logic.hpp"

namespace sim::gui::compare {

// What the screen head shows of one run (manifest run.*, log.level, results.result_hash, DONE status).
struct RunHead {
  std::string folder;        // the run folder as shown: the path components that differ from the other run's (UTF-8)
  std::string folder_path;   // the whole path (UTF-8): the copy text
  std::string run_id;        // run.run_id
  std::string scenario_id;
  std::string policy_name;
  std::string build, dispatch, manifest_hash, identity, saved, layers;
  std::array<std::string, 3> owners;
  std::map<std::int64_t, std::string> target_names;
  bool replay_available = false;
  std::string outcomes_error;
  std::string master_seed;   // decimal text
  std::int64_t run_index = 0;
  std::string level;         // "L0" ... "L3"
  std::string status;        // DONE status
  std::string result_hash;   // 64 hex (DONE's value when the manifest has none)
  std::vector<std::string> evaluation_seconds;
  std::array<std::string, 2> manoeuvre_thresholds;  // recorded acceleration thresholds in m/s²
  std::array<std::string, 3> quantiles;  // recorded lateness probabilities
};
RunHead run_head(const replay::RunFolder& f);

// summary.csv (CH12 12.6.4) and targets.csv rows through the replay loader's schema-checked CSV reader.
std::optional<std::vector<SummaryRow>> parse_summary(std::string_view csv, std::string& error);
std::optional<std::vector<TargetRow>> parse_targets(std::string_view csv, std::string& error);

enum class DeadlineCheck { Unknown, Different, Comparable };
DeadlineCheck deadline_check(const serial::Value& a, const serial::Value& b, std::span<const SummaryLine> summary, int metric = 7, std::string* reason = nullptr);

struct CompareReport {
  std::array<RunHead, 2> runs;
  bool same_folder = false;
  std::vector<KeyDiff> keys;
  std::vector<FieldDiff> build;
  Verdict verdict;
  std::vector<SummaryLine> summary;
  std::string deadline_reason, requested_deadline_reason;
  DeadlineCheck deadlines = DeadlineCheck::Unknown;
  DeadlineCheck requested_deadlines = DeadlineCheck::Unknown;
  std::array<std::string, 3> role_changes;
  TargetPairs targets;                 // empty unless verdict.crn (REQ-GUI-031)
  std::string summary_error, target_error;
  std::string table_error;             // summary.csv or targets.csv did not parse ("" when both did)
  bool time_axis = false;              // both runs can be replayed (13.2.13: both L2 or higher)
  Side time_axis_side = Side::A;       // the run that blocks it
  replay::OpenError time_axis_block;   // LEVEL, FILE_SET or CONFIG_FILE
};

// The comparison of two folders that passed check 1 and the pair checks. k0: result_key_exclusions of the build's
// configuration schema.
CompareReport make_report(const CompareFolder& a, const CompareFolder& b, std::span<const std::string> k0);

// Token of a key class ("POLICY", "NON_POLICY", "NOT_COUNTED").
std::string_view to_token(KeyClass c) noexcept;

// The structured copy for the script dump: verdict flags, the difference list, the build fields, the 2 x 2 counts and
// the time-axis flag (13.3b.9).
serial::Value compare_dump(const CompareReport& r);

}  // namespace sim::gui::compare
