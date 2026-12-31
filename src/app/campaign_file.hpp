// SPDX-License-Identifier: MIT
// src/app/campaign_file.hpp (sim_app). INF-CAMPAIGN-v1 of CH10 10.8, the parts that need only the campaign file:
// stages S0 and S1 of the file (10.8.1 schema, CFG_CAMPAIGN, CFG_CAMPAIGN_CONFLICT), the cells of EQ-10-020 with
// their layer L4 values, [[exclude]] matching, the run numbers and run IDs of EQ-10-021, the detail-run rule
// (12.1a.2), the campaign definition hash H_cdef (10.8.6) and the t1_double rule of 10.8.5.
// The resolution of every cell (S0 - S2 with L4), the cross-cell rules and the runs are in campaign.hpp.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/messages.hpp"
#include "core/config/path.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::app::campaign {

enum class CellKind : std::uint8_t { kDecision, kLook };   // campaign.cell_kind
enum class ArmRole : std::uint8_t { kGeneral, kPolicy };   // campaign.arm_role

[[nodiscard]] std::string_view token(CellKind k) noexcept;

// One {key, value} element of a set-list (campaign.set, arm.set, exclude.match).
struct SetItem {
  std::string key;
  serial::TomlValue value;
  serial::SourcePos pos;                       // position of the element in the campaign file
};

struct Axis {
  std::vector<std::string> keys;               // axis.key (one) or axis.keys (zipped)
  bool zipped = false;
  std::vector<std::vector<serial::TomlValue>> values;   // values[i][q]: value of keys[q] at axis index i
  std::string name;                            // axis.name or its default (not hashed)
  serial::SourcePos pos;
};

struct Arm {
  std::string name;
  std::string label;
  std::vector<SetItem> set;
  serial::SourcePos pos;
};

struct Exclude {
  std::vector<SetItem> match;
};

struct Pair {
  std::string hypothesis;
  std::string base;                            // arm name of cell B
  std::vector<std::string> arms;               // compared arms; empty = every arm but base, in file order
  std::vector<serial::SourcePos> arm_pos;      // position of each element of arms in the campaign file
  std::vector<std::int64_t> metrics;           // CH11 metric numbers, in listed order
  std::string where;                           // "pair[<i>]": the table's place among the [[pair]] tables
  serial::SourcePos pos;
};

// The campaign file after S0 and S1.
struct CampaignFile {
  std::filesystem::path path;                  // absolute
  std::string rel_path;                        // the <source> spelling of CH10 10.5.3
  std::string file_sha256;                     // SHA-256 of the file bytes (manifest campaign.file_sha256)
  serial::TomlValue tree;                      // the parsed file (for H_cdef)
  std::string id;
  std::filesystem::path base;                  // the base scenario, absolute
  ArmRole arm_role = ArmRole::kGeneral;
  std::int64_t master_seed = 0;
  CellKind cell_kind = CellKind::kDecision;
  std::int64_t run_index_base = 0;             // r0
  std::vector<SetItem> set;
  std::vector<Axis> axes;
  std::vector<Arm> arms;
  std::vector<Exclude> excludes;
  std::vector<Pair> pairs;
};

struct CampaignFileResult {
  std::optional<CampaignFile> file;            // present when the file has no E-CFG
  core::config::ValidationLog log;             // sorted (CH10 10.5.1)
};

// S0 and S1 of a campaign file (CH10 10.8.1). Messages have source rank 2 and the campaign file's 10.5.3 path
// (relative to deploy_root, else to the campaign folder). Rules judged here: the file kind and format version, the
// schema rows of the campaign keys (type, enumeration, range, pattern, length), CFG_UNKNOWN_KEY and
// CFG_SECTION_NOT_ALLOWED for other sections, and the campaign rules that need the file alone: CFG_CAMPAIGN
// (missing base scenario, axis shape, keys that must be equal in every cell set by an arm or an axis, [[exclude]]
// keys, [[pair]] values) and CFG_CAMPAIGN_CONFLICT; a repeated element of pair.arms or pair.metrics is CFG_RANGE at
// that element.
CampaignFileResult read_campaign_file(const std::filesystem::path& file, const core::config::Schema& schema,
                                      const core::config::FileSource& files,
                                      const std::filesystem::path& deploy_root);

// CFG_CAMPAIGN_CONFLICT for each --set argument that sets a key of an axis or of an arm, or renames an element that one of
// them names (CH10 10.8.1): it would reach every cell, while the tables name each cell by its axis entry and arm. An
// element that an axis or arm renames counts under each of its names. For arguments that every cell has accepted.
void check_command_line(const CampaignFile& f, std::span<const std::string> set_list, const core::config::Schema& schema,
                        core::config::ValidationLog& log);

// --- cells (EQ-10-020) ----------------------------------------------------------------------------------------------

// Above this many cells a campaign is refused (CH10 10.8.1: N_c of EQ-10-020 at most 1 000 000, CFG_CAMPAIGN).
inline constexpr std::int64_t kMaxCells = 1'000'000;

// N_c = N_a * prod n_l (N_a = 1 without arms); nullopt when N_c exceeds kMaxCells. Each factor is checked against
// the limit left by the product so far before it is multiplied, so no product exceeds the limit.
[[nodiscard]] std::optional<std::int64_t> cell_count(const CampaignFile& f) noexcept;

struct CellPos {
  std::optional<std::size_t> arm;              // arm index j_a; nullopt without arms
  std::vector<std::size_t> index;              // i_l per axis, file order
};
// nu of EQ-10-020 and its inverse (arm first, last axis fastest).
[[nodiscard]] std::int64_t cell_number(const CampaignFile& f, const CellPos& p) noexcept;
[[nodiscard]] CellPos cell_pos(const CampaignFile& f, std::int64_t cell);

// The layer L4 values of a cell: campaign.set, then the arm's set, then every axis key in file order (10.8.2).
[[nodiscard]] std::vector<core::config::Assignment> cell_values(const CampaignFile& f, std::int64_t cell);

// True when some [[exclude]] matches the cell (10.8.1): every element of its match equals the cell's value, values
// compared as JCS of J after the conversion to the path's schema type.
[[nodiscard]] bool excluded(const CampaignFile& f, const core::config::Schema& schema, std::int64_t cell);

// cells[].values of the campaign manifest: axis key -> J of the cell's value (every key of a zipped axis).
[[nodiscard]] serial::Value cell_axis_values(const CampaignFile& f, std::int64_t cell);

// --- run numbers (EQ-10-021) ----------------------------------------------------------------------------------------

// r_j of stage 1 (j = 0 .. N1 - 1) and of stage 2 (j = 0 .. N2 - N1 - 1).
[[nodiscard]] constexpr std::int64_t stage1_run(std::int64_t r0, std::int64_t j) noexcept { return r0 + j; }
[[nodiscard]] constexpr std::int64_t stage2_run(std::int64_t r0, std::int64_t n1, std::int64_t j) noexcept {
  return r0 + n1 + j;
}
// <campaign_id>/c<nu>_5/r<r>_5 (zero-padded to at least five digits, never truncated).
[[nodiscard]] std::string run_id(std::string_view campaign_id, std::uint64_t cell, std::uint64_t run);
// Detail runs (10.8.3, CH12 12.1a.2) are chosen by run_one through log::effective_level with the run's stage, run
// number and r0 (CampaignCellRef): stage 1 and stage-1 index j = r - r0 below logging.detail_runs_per_cell.

// --- definition hash and the t1_double rule ---------------------------------------------------------------------------

// H_cdef (10.8.6): SHA-256 of JCS(J(tree)) with meta.title, meta.description, axis.name and arm.label removed.
[[nodiscard]] std::string definition_hash(const CampaignFile& f);

// Conditions 1 and 2 of 10.8.5 (the AUTO rule) on the base scenario's parsed tree (target declarations come from
// the scenario file only: presets and layers 4 - 5 add no target). any_cell_excluded: some [[exclude]] matched a cell.
[[nodiscard]] bool t1_double_conditions(const CampaignFile& f, const serial::TomlValue& base_tree,
                                        bool any_cell_excluded);

// The capacity axis value list of evaluation.cap.axis: the axis index and key index of the path (nullopt when the
// path is no axis key of the campaign).
struct AxisKeyRef {
  std::size_t axis = 0;
  std::size_t key = 0;
};
[[nodiscard]] std::optional<AxisKeyRef> find_axis_key(const CampaignFile& f, std::string_view path);

}  // namespace sim::app::campaign
