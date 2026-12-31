// SPDX-License-Identifier: MIT
// src/app/run.hpp  (sim_app) -- the run entry point of CH02 2.4.5. The declarations are those of the CH02 2.4.5
// block; CampaignCellRef is one of the internal types the section leaves to the implementation.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "core/config/resolve.hpp"
#include "log/log_api.hpp"   // log::RunStatus (CH12 12.11.1; declared in log_api.hpp)

namespace sim::app {

enum class RunMode : std::uint8_t { GUI = 0, RUN = 1, CAMPAIGN = 2 };          // CH12 manifest run.mode

// The campaign position of a run (CH02 2.4.5 internal type): campaign id, cell, stage and arm for the run folder,
// the manifest and the effective log level. The layer L4 values of the cell are not here: a campaign worker takes
// the cell's resolved configuration and its S0 - S2 messages from SharedData (Algorithm 2.3).
struct CampaignCellRef {
  std::string campaign_id;                              // campaign.id
  std::uint64_t cell = 0;
  std::int64_t stage = 1;                               // 1 or 2 (CH10 10.8)
  std::optional<std::string> arm;                       // manifest run.campaign.arm; nullopt = null
  std::uint32_t run_index_base = 0;                     // r0 = campaign.run_index_base (CH12 12.1a.2)
  bool has_assignments = false;                         // the cell supplies layer L4 values
};

struct RunSpec {
  RunMode mode;
  std::filesystem::path scenario_file;                  // or the campaign base scenario
  std::vector<std::string> presets_search_roots;        // CH10 10.1.2 order
  std::optional<CampaignCellRef> cell;                  // campaign id, cell, stage, arm and first run index
  std::vector<std::string> set_list;                    // layer L5, left to right (CH10 10.1.3)
  std::optional<std::int64_t> master_seed;              // --seed, or the campaign file value; [0, 2^63-1]
  std::uint32_t run_index;                              // --run-index, or the campaign run number
  std::filesystem::path out_root;                       // --out
  bool overwrite; bool allow_unknown_keys;
  std::int32_t threads = 1;                             // --threads of a campaign (manifest env.threads); 1 otherwise
};

enum class RejectRule : std::uint8_t { NONE = 0, OUTPUT_EXISTS = 1, PATH = 2, CFG = 3 };   // why a run is REJECTED
struct RunResult {
  log::RunStatus status;
  RejectRule reject;                                    // NONE unless status = REJECTED (Algorithm 2.3)
  std::array<std::uint8_t, 32> result_hash;             // all zero without a folder
  std::string run_id;                                   // empty without a folder
  std::vector<std::string> errors{};                    // validation errors of a rejected run
  std::optional<log::RunStop> stop{};                   // recorded stop, if any
  bool renamed = false;                                // the working folder received its final name
  std::string recovery_error{};                        // folders to preserve after a failed overwrite
  std::string output_error{};                          // reason the output lock could not be acquired
};

class SharedData;                                       // process- or campaign-wide, immutable after construction
class IRunObserver;                                     // src/app/run_observer.hpp (CH13 13.1.3); derives from
                                                        // core::IStepObserver (2.4.1)

// The only way to execute a run. CLI --run, every campaign worker and the GUI engine thread call it.
RunResult run_one(const RunSpec&, const SharedData&, IRunObserver* observer_or_null);

// One snapshot of the input files of a preparation (stages S0 - S2 of a run, or of every cell of a campaign, and the
// base tables of the load estimate, CH10 10.5.4): the first read of a path goes to the disk, every later read of the
// same lexically normal path returns those bytes, so that config.files and every value taken from the files describe
// the same bytes (CH12 12.7.1). One preparation on one thread.
class SnapshotFileSource final : public core::config::FileSource {
 public:
  std::optional<std::string> read(const std::filesystem::path& p) const override;

 private:
  mutable std::map<std::filesystem::path, std::optional<std::string>> seen_;
};
}  // namespace sim::app
