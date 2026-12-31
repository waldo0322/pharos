// SPDX-License-Identifier: MIT
// src/app/campaign.hpp (sim_app). INF-CAMPAIGN-v1 (CH10 10.8) and its execution (CH03 Algorithm 3.9):
//   prepare_campaign   the campaign file (campaign_file.hpp), stages S0 - S2 of every cell with its layer L4 values,
//                      the static-period tables of campaign.base for the load estimate (CH10 10.5.4), the S2 campaign
//                      rules (run-number range, evaluation.cap.axis), the cross-cell rules CFG_FAIRNESS and CFG_CAMPDUP
//                      (10.8.6), N1 and N2, H_cdef, t1_double (10.8.5);
//   resume_plan        CH12 Algorithm 12.2;
//   run_campaign       Algorithm 3.9: the main-thread MXCSR checks, resume, the worker threads over run_one, the
//                      aggregation of Algorithm 12.5 with the batch files and the campaign manifest (CH12 12.10),
//                      the two-stage rule of EQ-10-022, and the exit code of CH02 EQ-02-003.
// The command line (CH02 2.5) belongs to the cli unit: --campaign calls run_campaign once, and --validate of a
// campaign file calls prepare_campaign, then stage S3 per cell.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "app/aggregate.hpp"
#include "app/campaign_file.hpp"
#include "app/shared_data.hpp"
#include "core/config/messages.hpp"
#include "core/config/resolve.hpp"
#include "core/errors.hpp"
#include "eval/stats/stat_types.hpp"
#include "log/log_api.hpp"
#include "log/manifest_campaign.hpp"
#include "world/scenario/env.hpp"

namespace sim::app::campaign {

// One line of standard error (without the LF). The cli unit passes its Output::err.
using LineSink = std::function<void(std::string_view line)>;

struct CampaignRequest {
  std::filesystem::path campaign_file;              // --campaign
  std::filesystem::path out_root;                   // --out; the campaign folder is <out>/<campaign.id>
  std::vector<std::string> set_list;                // --set (layer L5, applied to every cell above L4)
  bool allow_unknown_keys = false;                  // --allow-unknown-keys
  std::int32_t threads = 0;                         // --threads; 0: hardware_concurrency, 1 if 0, at most 256
  bool rerun_aborted = false;                       // --rerun-aborted
  bool verify_done = false;                         // --verify-done
  const std::atomic<int>* interrupts = nullptr;     // CH02 2.6.6 counter: >= 1 means no new run starts
  // Called after every finished run from the worker thread that ran it (calls are serialised). Display only.
  std::function<void(std::int64_t cell, std::uint32_t run, log::RunStatus status)> on_run_done;
};

// A cell after S0 - S2.
struct PreparedCell {
  std::int64_t cell = 0;
  CellPos pos;
  bool excluded = false;
  std::vector<core::config::Assignment> values;     // layer L4
  core::config::ResolveResult resolved;             // C and the S0 - S2 messages (10.5.1 order)
};

struct PreparedCampaign {
  CampaignFile file;
  std::vector<PreparedCell> cells;                  // every cell, cell order
  core::config::ValidationLog campaign_log;         // messages of the campaign-wide stage and the S2 campaign rules
  std::vector<log::CampaignWarning> warnings;       // W-CAMPDUP (campaign manifest warnings)
  std::int64_t n1 = 0;                              // runs per cell, stage 1
  std::int64_t n2 = 0;                              // runs per cell after stage 2
  stats::StatParams params;
  stats::Criterion criterion = stats::Criterion::kPooled;
  std::optional<AxisKeyRef> capacity_key;           // evaluation.cap.axis
  std::string def_hash;                             // H_cdef
  bool t1_double = false;                           // the 10.8.5 judgement
  std::vector<log::FileDigest> base_files;          // base scenario and presets (cell 0), path order
  // The static-period tables of campaign.base for the load estimate (CH10 10.5.4, world::scenario::base_edf_tables);
  // a class whose layer 2 - 3 table is incomplete or unusable has none (no load is estimated for its targets then).
  world::scenario::EdfTables base_edf;
};

struct PrepareResult {
  std::optional<PreparedCampaign> campaign;         // present when the campaign file passed S0 and S1, with every
                                                    // cell and its messages also when error is set (--validate)
  core::config::ValidationLog file_log;             // S0 and S1 of the campaign file
  std::vector<std::string> lines;                   // what a refused campaign prints (CH10 10.8.6): the messages of the
                                                    // file, those of each refused cell in cell order below a line
                                                    // cell=<number>, then those of the campaign-wide stage
  bool error = false;                               // an E-CFG exists (command-level, exit code 2)
};

// The campaign file and every cell through S2, then the campaign rules (CH10 10.8.6). Nothing is written.
[[nodiscard]] PrepareResult prepare_campaign(const std::filesystem::path& campaign_file,
                                             std::span<const std::string> set_list, bool allow_unknown_keys,
                                             const SharedData& shared);

// One planned run: (cell, run number, stage).
struct PlannedRun {
  std::int64_t cell = 0;
  std::uint32_t run = 0;
  std::uint8_t stage = 1;
};

// The planned runs of a stage in cell-major, run-minor order (CH03 Algorithm 3.9): stage 1 r0 .. r0 + N1 - 1 for
// every cell that is not excluded; stage 2 r0 + N1 .. r0 + N2 - 1 for the given cells.
[[nodiscard]] std::vector<PlannedRun> stage1_plan(const PreparedCampaign& c);
[[nodiscard]] std::vector<PlannedRun> stage2_plan(const PreparedCampaign& c, std::span<const std::int64_t> cells);

// CH12 Algorithm 12.2.
struct ResumeResult {
  std::vector<PlannedRun> todo;
  std::map<std::pair<std::int64_t, std::uint32_t>, StopTriple> prev;   // stop triple of each deleted stopped folder
  std::optional<std::string> mismatch;              // the RESUME_MISMATCH line (nothing was deleted then)
  // The E-IO line of a run folder (or its <name>.tmp) that pass 2 had to delete and could not: the run cannot be
  // done again, and the old folder must not reach the aggregation. todo is not complete then; no run starts.
  std::optional<std::string> io_error;
};
// out_root: the --out folder (run folders are <out>/<campaign.id>/c<cell>/r<run>).
[[nodiscard]] ResumeResult resume_plan(const PreparedCampaign& c, const std::filesystem::path& out_root,
                                       std::span<const PlannedRun> plan, const SharedData& shared, bool rerun_aborted,
                                       bool verify_done);

// The worker pool of CH03 Algorithm 3.9: starts n workers, each the std::thread that spawn() returns, and joins every
// one that started. When a thread cannot be created (spawn throws), stop is set before the join, so that the workers
// already running take no further run; the campaign then ends with an error instead of leaving joinable threads.
// Returns the number of workers started.
template <class Spawn>
std::size_t run_pool(std::size_t n, std::atomic<bool>& stop, Spawn&& spawn) {
  std::vector<std::thread> pool;
  try {
    pool.reserve(n);
    while (pool.size() < n) pool.push_back(spawn());
  } catch (...) {
    stop.store(true);
  }
  for (std::thread& t : pool) t.join();
  return pool.size();
}

struct CampaignOutcome {
  int exit_code = 0;                                // CH02 EQ-02-003
  core::ExitFacts facts;
  std::filesystem::path campaign_dir;               // <out>/<campaign.id>; empty before the file was read
  std::vector<log::RunStatus> planned;              // final status of the planned runs that were read (both stages)
  bool all_read = false;                            // planned holds every planned run
  std::string first_failure;                        // status, arm, run index, reason and folder of the first planned
                                                    // run that is not OK; empty when there is none
  bool aggregated = false;                          // the campaign-level files were written
  std::int64_t stage2_cells = 0;                    // cells extended to stage 2
};

// CH03 Algorithm 3.9 for one --campaign command. Writes standard-error lines through err.
[[nodiscard]] CampaignOutcome run_campaign(const CampaignRequest& req, const SharedData& shared, const LineSink& err);

}  // namespace sim::app::campaign
