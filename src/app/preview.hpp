// SPDX-License-Identifier: MIT
// src/app/preview.hpp (sim_app). The scenario preview of the editor (CH13 13.2.1, Algorithm 13.7 BUILD_PREVIEW) and
// the stage-S3 port of the GUI validation worker (CH13 Algorithm 13.3, CH10 Algorithm 10.1 with write_files = false).
//
// BUILD_PREVIEW reads S3 products only: the U_scn series of CH10 EQ-10-019 (the values manifest scenario.load is made
// from), and per target its truth on the absolute check grid G_i with the membership i in V(t), t_stop,i and the cue
// time of CH05 EQ-05-060. It draws no random number and changes neither C nor S, so the same input gives the same
// preview (ADR-0134).
//
// SPEC-GAP: CH13 13.2.1 names "S3 products" without a type. PreviewInputs below is the smallest set Algorithm 13.7
// needs; IScenarioStage puts it in front of the scenario resolver of sim_world (src/world/scenario/), so the editor
// and this file do not depend on that unit's internal structs.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <pharos/types.hpp>

#include "core/config/messages.hpp"
#include "core/config/resolve.hpp"

namespace sim::app {

// One target of S with its truth on G_i = {Delta_g m : t_spawn,i <= Delta_g m < t_stop,i} (CH10 10.2.3).
struct PreviewTargetInput {
  std::int64_t target_id = 0;
  std::string name;                          // target.name (the name tag of Algorithm 13.7)
  std::string track_class;                   // target.track_class
  std::int64_t m0 = 0;                       // index of the first grid time: Delta_g * m0 >= t_spawn,i
  Time t_stop_us = 0;                        // t_stop,i (CH05 EQ-05-059)
  std::vector<std::array<double, 3>> p_enu;  // p_i(t) site ENU m at Delta_g * (m0 + j)
  std::vector<std::uint8_t> visible;         // 1 when i is in V(t) of EQ-10-019 (alive and inside the coverage)
  Time t_cue_us = -1;                        // CH05 EQ-05-060 with the cue range of S; -1 when there is none
};

struct PreviewInputs {
  std::int64_t grid_us = 50000;              // Delta_g = scenario.check_grid_us
  Time t_end_us = 0;                         // run.end_us
  bool load_estimated = false;               // CH10 10.5.4 estimates the load (manifest scenario.load is not null)
  std::vector<double> u_scn;                 // U_scn(Delta_g m), m = 0, 1, ..., Delta_g m < T_end (EQ-10-019)
  std::vector<PreviewTargetInput> targets;   // TargetId order
};

struct PreviewTarget {
  std::int64_t target_id = 0;
  std::string label;
  std::string cls;
  std::vector<std::pair<Time, std::array<double, 3>>> trail;  // (t, p_i(t)) ENU m
  std::vector<std::pair<Time, Time>> coverage;                 // [t_in_us, t_out_us)
  std::optional<Time> t_cue_us;
};

struct Preview {
  bool load_estimated = false;
  std::vector<std::pair<Time, double>> u_scn;  // (t, U_scn(t)); empty when the load is not estimated
  std::vector<PreviewTarget> targets;          // TargetId order
};

// Algorithm 13.7. truth_trail_every = gui.truth_trail_every (>= 1); trail points are the grid times t of G_i with
// (t / Delta_g) mod truth_trail_every = 0.
Preview build_preview(const PreviewInputs& in, std::int64_t truth_trail_every);

// The three load values that REQ-GUI-048 compares with manifest scenario.load (CH10 10.5.4): the maximum, the time
// mean (grid-ordered sum divided once by the point count) and the first grid time of the maximum. All zero for an
// empty series.
struct LoadStats {
  double max = 0.0;
  double mean = 0.0;
  Time t_max_us = 0;
};
LoadStats load_stats(const std::vector<std::pair<Time, double>>& u_scn);

// Stage S3 of the validation worker on a resolved configuration C (CH10 Algorithm 10.1 S3, write_files = false).
struct ScenarioStageResult {
  bool ok = false;                       // no E-CFG at S3
  bool cancelled = false;                // the cancel flag was seen; no product and no message is valid
  std::string scenario_hash;             // H_scn (EQ-10-004); empty when not computed
  std::vector<std::string> experimental_marks;  // the marks S3 found, which join those of S2 in C (CH10 10.1.6)
  std::map<std::int64_t, std::string> source_groups;  // TargetId -> authored group for editor navigation
  std::optional<PreviewInputs> preview;  // present when ok
};

class IScenarioStage {
 public:
  virtual ~IScenarioStage() = default;
  // Appends the S3 messages to log (and sorts it, CH10 10.5.1). The implementation checks cancel between targets
  // (CH13 13.3.4) and returns cancelled = true when it stopped early. input, deploy_root and files are those S0 - S2
  // resolved C from; the base tables of the load estimate come from them (CH10 10.5.4: the editor has no campaign
  // cell and no --set, so the base scenario is the edited scenario with its presets).
  virtual ScenarioStageResult run(const core::config::ResolvedConfig& c, const core::config::ScenarioInput& input,
                                  const std::filesystem::path& deploy_root, const core::config::FileSource& files,
                                  std::int64_t master_seed, std::uint32_t run_index, const std::atomic<bool>& cancel,
                                  core::config::ValidationLog& log) const = 0;
};

}  // namespace sim::app
