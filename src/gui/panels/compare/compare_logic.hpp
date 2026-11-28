// SPDX-License-Identifier: MIT
// The logic of the COMPARE screen (CH13 13.2.13, REQ-GUI-020, 031, 032, 050) without a window: the open checks 2
// and 3, the CRN test, the leaf difference of the two resolved configurations over the result-related keys, the
// classification of each difference by rules 1 - 3, the two explanatory marks, the "different build" fields, the
// verdict banners, the summary difference and the per-target two-by-two table. Everything reads the two manifests
// (CH12 12.7.1) and rows of summary.csv and targets.csv; nothing here opens a file.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "gui/replay/open_checks.hpp"

namespace sim::gui::compare {

enum class Side : std::uint8_t { A, B };
constexpr std::size_t side_index(Side s) noexcept { return static_cast<std::size_t>(s); }

// ------------------------------------------------------------------------------------------------ open checks

enum class RefusalKind : std::uint8_t {
  FOLDER,     // check 1: CH12 12.11.4 (1) - (4) failed for that folder
  STATUS,     // check 2: the run's status is not OK (ABORT_* and REJECTED are left out, CH12 12.1.2)
  SEED,       // check 3: run.master_seed differs
  RUN_INDEX,  // check 3: run.run_index differs
};

struct Refusal {
  RefusalKind kind = RefusalKind::FOLDER;
  Side side = Side::A;        // FOLDER, STATUS
  replay::OpenError folder;   // FOLDER
  std::string a, b;           // STATUS: the status token in a; SEED, RUN_INDEX: the two values
};

// Checks 2 and 3 for two folders that passed check 1: the DONE status of each, then run.master_seed and
// run.run_index of the two manifests. Every failing check gives one refusal (the screen shows all reasons).
std::vector<Refusal> pair_refusals(std::string_view status_a, const serial::Value& manifest_a,
                                   std::string_view status_b, const serial::Value& manifest_b);

// ------------------------------------------------------------------------------------------- key differences

// Rules 1 - 3 of 13.2.13.
enum class KeyClass : std::uint8_t {
  POLICY,       // rule 1: a policy key, both sides or one side
  NON_POLICY,   // rule 2 (other key on both sides) and rule 3 (other key on one side, not inactive on the other)
  NOT_COUNTED,  // rule 3: other key on one side that the other run dropped with W-CFGINACTIVE
};

struct KeyDiff {
  std::string path;                 // leaf path of CH10 EQ-10-002 J (object names joined by '.', an array is a value)
  std::optional<std::string> a, b;  // RFC 8785 text of the value; nullopt: the key is not in that run
  KeyClass cls = KeyClass::NON_POLICY;
  bool one_side() const noexcept { return !a.has_value() || !b.has_value(); }
};

// The policy keys of CH01 REQ-SYS-012 and CH10 CFG_FAIRNESS: policy.*, alg.* (the shared static period table keys
// alg.edf.<class>.* included), models.ALG-*, models.MDL-RRM-DECOVH-v1. radar_control.policy_may_change is not one.
bool is_policy_key(std::string_view path) noexcept;
// The shared static period table keys alg.edf.<class>.* (CH09 9.2.1: band_edges_m, period_us, k).
bool is_static_table_key(std::string_view path) noexcept;

// K_0 of CH12 EQ-12-013: the hash-exclusion set X of CH10 10.1.9 (core::config::hash_exclusions) without
// run.master_seed and run.index, as prune patterns.
std::vector<std::string> result_key_exclusions(std::span<const std::string> x);

// The leaves of v (an object) as (path, RFC 8785 text) in path byte order. Arrays and empty objects are leaves.
std::vector<std::pair<std::string, std::string>> leaves(const serial::Value& v);

// True when the manifest's validation holds a W-CFGINACTIVE entry for path: its key equals path or names a table
// above it. SPEC-GAP: 13.2.13 rule 3 says "W-CFGINACTIVE of that path"; a key dropped with its whole table (CH10
// 10.2.4: alg.edf.<class> of an unused class) is reported at the table path, so a table prefix matches too.
bool inactive_in(const serial::Value& manifest, std::string_view path);

// The difference list of 13.2.13 over the union of the result-related keys of config.resolved (prune(J(C), K_0) of
// EQ-12-013) of the two manifests, path byte order, each classified by rules 1 - 3.
std::vector<KeyDiff> key_differences(const serial::Value& manifest_a, const serial::Value& manifest_b,
                                     std::span<const std::string> k0);

// -------------------------------------------------------------------------------------------- different build

struct FieldDiff {
  std::string field;                // "tool.code.commit", "tool.spec_version", "build.<member>", "registry.hash"
  std::optional<std::string> a, b;  // RFC 8785 text; nullopt: absent in that manifest
};

// The fields of 13.2.13 "Different build" that differ: tool.code.commit, tool.spec_version, every member of build,
// registry.hash.
std::vector<FieldDiff> build_differences(const serial::Value& manifest_a, const serial::Value& manifest_b);

// ------------------------------------------------------------------------------------------------- verdicts

std::optional<std::string> truth_digest(const serial::Value& manifest);   // results.streams.truth.digest
std::optional<std::string> result_hash(const serial::Value& manifest);    // results.result_hash
// CH12 12.7.2: some plugins[] element has a non-empty decision_kinds.
bool declares_decision_kinds(const serial::Value& manifest);

struct Verdict {
  bool crn = false;                  // the truth stream hashes are equal ("CRN pair")
  std::optional<std::string> truth_a, truth_b;
  bool bit_exact = false;            // empty difference list and equal result hashes ("bit-exact reproduction")
  bool different_build = false;      // a field of build_differences differs ("different build" warning)
  bool policy_only = false;          // no non-policy difference, a policy difference, not a different build
  bool non_policy = false;           // a non-policy difference ("non-policy difference" warning)
  bool decovh_differs = false;       // both policies declare decision kinds and MDL-RRM-DECOVH-v1 differs
  bool static_table_differs = false; // a shared static period table key is in both runs with different values
  std::size_t n_policy = 0, n_non_policy = 0, n_not_counted = 0;
  std::vector<std::string> non_policy_keys;  // the keys of the warning, list order
};

Verdict judge(const serial::Value& manifest_a, const serial::Value& manifest_b, std::span<const KeyDiff> keys,
              std::span<const FieldDiff> build);

// ------------------------------------------------------------------------------------------ summary difference

// One summary.csv row (CH12 12.6.4) as the comparison needs it; value is the CSV text ("" = empty cell).
struct SummaryRow {
  std::optional<std::int64_t> e;
  std::string metric, group, form;
  std::string value;
  std::int64_t n = 0;
};

// One line of the summary comparison: A value, B value, B - A (13.2.13 summary comparison, the value column).
struct SummaryLine {
  std::optional<std::int64_t> e;
  std::string metric, group, form;
  std::optional<std::string> a, b;  // CSV text of value; nullopt: the row is not in that run
  std::string delta;                // EQ-12-001 text of B - A in binary64; "" when a side is absent or empty
  std::optional<std::int64_t> n_a, n_b;
};

// Rows matched by (metric, group): A's file order, then the rows only B has in B's order.
std::vector<SummaryLine> summary_lines(std::span<const SummaryRow> a, std::span<const SummaryRow> b);

// --------------------------------------------------------------------------------------- per-target pair table

struct TargetRow {
  std::int64_t target_id = 0;
  std::string state;   // targets.csv state: FAILED, CENSORED, EXCLUDED
  std::string cause;   // targets.csv cause: F0, F1, F2A, F2B, F3, NONE
  std::string reason;  // recorded subcause or censoring reason
  std::optional<std::int64_t> time, track;
};

struct TargetLine {
  std::int64_t target_id = 0;
  std::optional<TargetRow> a, b;
  bool counted = false;  // in the two-by-two counts
};

// The 2 x 2 counts of 13.2.13. SPEC-GAP: 13.2.13 does not say what success is. As in CH11 EQ-11-048, a target is a
// failure when its state is FAILED and a success when it is CENSORED; a target EXCLUDED in either run, or present in
// one run only, is not counted (exclusion does not depend on the policy, EQ-11-002).
struct PairCounts {
  std::size_t both_success = 0, a_only_fail = 0, b_only_fail = 0, both_fail = 0, not_counted = 0;
};

struct TargetPairs {
  std::vector<TargetLine> lines;  // TargetId ascending
  PairCounts counts;
};

TargetPairs target_pairs(std::span<const TargetRow> a, std::span<const TargetRow> b);

}  // namespace sim::gui::compare
