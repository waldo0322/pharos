// SPDX-License-Identifier: MIT
// src/log/manifest_campaign.hpp (sim_log). campaign_manifest.json (CH12 12.10.2) and the campaign hash H_camp
// (EQ-12-012): the members in table order, counts / excluded / exploratory_reasons derived from the run list, the
// warning message template, manifest_digest by the EQ-12-004 rule, the check against the embedded
// schemas/campaign_manifest.schema.json and the CH12 12.2.3 text.
//
// The aggregation that produces the cells, the stage-2 decisions and the batch files (Algorithm 12.5) is the
// campaign driver's (sim_app); this file only assembles and writes what it hands over.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/json.hpp"
#include "core/serial/schema.hpp"
#include "log/log_api.hpp"
#include "log/manifest_inputs.hpp"

namespace sim::log {

inline constexpr std::string_view kCampaignManifestSchemaUrn = "urn:x-pharos:campaign-manifest:1.0";

struct CampaignAxis {                      // campaign.axes[]
  std::vector<std::string> keys;
  std::vector<serial::Value> values;       // J values
};

struct CampaignSetItem {                   // campaign.arms[].set[]
  std::string key;
  serial::Value value;                     // J value
};

struct CampaignArm {
  std::string name;
  std::vector<CampaignSetItem> set;
};

struct CampaignDefinition {                // campaign.*
  std::string id;
  std::string file_sha256;
  std::string def_hash;                    // H_cdef (CH10 10.8.6)
  std::vector<FileDigest> base_files;      // the builder sorts by path bytes
  std::int64_t master_seed = 0;
  std::string cell_kind;                   // DECISION | LOOK
  std::int64_t run_index_base = 0;
  std::int64_t runs_per_cell = 1;
  std::int64_t runs_total = 1;
  LogLevel log_level = LogLevel::L1;
  std::int64_t detail_runs_per_cell = 0;
  std::vector<CampaignAxis> axes;          // file order
  std::vector<CampaignArm> arms;           // file order
  bool t1_double = false;
};

struct CampaignCellRecord {                // cells[]
  std::int64_t cell = 0;
  std::optional<std::string> arm;
  serial::Value values = serial::Value::object();   // axis key -> value (the builder sorts the keys)
  std::string config_hash;                 // H_cfg of the cell
  bool excluded = false;
  std::int64_t n_stage1 = 0;
  std::int64_t n_stage2 = 0;
  std::optional<std::string> decision;     // PASS | FAIL | UNDECIDED | INVALID; nullopt = null
  std::int64_t n_rejected = 0;
};

struct Stage2Cell {                        // stage2.cells[]
  std::int64_t cell = 0;
  std::string criterion;                   // POOLED | PER-CLASS-MAX
  std::string decision1;
  std::optional<double> lower;             // nullopt = null (PER-CLASS-MAX)
  std::optional<double> upper;
  std::int64_t n_stopped = 0;
  std::int64_t add_runs = 0;
};

struct CampaignRun {                       // one planned run: H_camp record, counts, excluded, reasons
  std::int64_t cell = 0;
  std::uint32_t run = 0;
  std::uint8_t stage = 1;
  RunStatus status = RunStatus::OK;
  std::array<std::uint8_t, 32> result_hash{};   // DONE result hash H_{c,r} (zero bytes for REJECTED, EQ-12-012)
  std::vector<std::string> exploratory_reasons; // flags.exploratory_reasons of its manifest
};

struct CampaignWarning {                   // warnings[]
  std::string code;
  std::optional<std::int64_t> cell;        // nullopt = null
  std::string message;
};

struct BatchFile {                         // batch_files[]
  std::string path;
  std::int64_t rows = 0;
  std::string sha256;
};

struct CampaignRunRef {
  std::int64_t cell = 0;
  std::uint32_t run = 0;
};

struct CampaignEnv {
  std::int64_t threads = 1;
  std::string cpu_model;
  std::string os;
  std::string wall_start_utc;
  std::string wall_end_utc;
  double wall_s = 0.0;
  std::vector<CampaignRunRef> finalize_failures;
};

struct CampaignManifestInputs {
  ToolInfo tool = executable_tool();
  BuildInfo build;
  CampaignDefinition campaign;
  std::vector<CampaignCellRecord> cells;   // every cell, excluded ones included
  std::optional<std::vector<Stage2Cell>> stage2;   // nullopt = null (LOOK campaign or stage-2 rule OFF)
  std::vector<CampaignRun> runs;           // every planned run
  bool mixed_build = false;                // the runs differ in tool.code.commit, tool.spec_version, build or
                                           // registry.hash (12.10.4)
  std::vector<CampaignWarning> warnings;   // in the order they arose
  std::vector<BatchFile> batch_files;
  CampaignEnv env;
};

// EQ-12-012 over the runs in plan order ((cell, run) ascending): SHA-256 of frame("campaign/1") then frame(rho) per
// run, rho = u32 c || u32 r || u8 stage || u16 status || H (REJECTED: 32 zero bytes).
std::array<std::uint8_t, 32> campaign_hash(std::span<const CampaignRun> runs);
// The record rho of one run (43 bytes).
std::array<std::uint8_t, 43> campaign_record(const CampaignRun& r);

// The warnings[] message template (12.10.2): "<category> campaign:c<cell> <name> = <value>: <text>", or
// "<category> campaign <name> = <value>: <text>" when the warning concerns no cell.
CampaignWarning campaign_warning(std::string_view code, std::optional<std::int64_t> cell, std::string_view name,
                                 std::string_view value, std::string_view text);
CampaignWarning warn_campdup(std::int64_t cell, std::string_view cell_config_hash, std::int64_t prev_cell);
CampaignWarning warn_emptycell(std::int64_t cell);
// The W-BOOTUNDEF of one batch_cells.csv row, named by its e, row_kind and group. count: the undefined replicates of
// the row, nullopt when the cell has no run to resample.
CampaignWarning warn_bootundef(std::int64_t cell, std::int64_t metric_index, std::string_view row_kind,
                               std::string_view group, std::optional<std::int64_t> count, std::int64_t replicates);
// The W-BOOTUNDEF of one batch_pairs.csv row. It concerns two cells, so warnings[].cell is null.
CampaignWarning warn_bootundef_pair(std::int64_t cell_a, std::int64_t cell_b, std::int64_t metric_index,
                                    std::int64_t count, std::int64_t replicates);
CampaignWarning warn_aborted(std::int64_t cell, std::int64_t n_stopped);

// The campaign manifest object with manifest_digest (not checked).
serial::Value build_campaign_manifest(const CampaignManifestInputs& in);

struct CampaignManifestResult {
  std::string bytes;                       // CH12 12.2.3 text; a value the writer refuses is written null
  bool schema_ok = true;
  std::string failure_path;                // JSON Pointer of the first failure when !schema_ok
};
// Builds the manifest, checks that every value can be written and then checks the schema. On a failure schema_ok is
// false and failure_path names the first failing value. The campaign driver then reports E-IO MANIFEST_SCHEMA and does
// not write the file (CH12 12.10.4).
CampaignManifestResult write_campaign_manifest(const CampaignManifestInputs& in, const serial::JsonSchema& schema);

}  // namespace sim::log
