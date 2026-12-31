// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/resolver.hpp (sim_world). Stage S3 of CH10 Algorithm 10.1 (CH02 2.4.2 IScenarioResolver):
// explicit targets (BLAIR-PRESET 10.3.2, AIRCRAFT-SEGMENTS with EQ-10-007, AIRCRAFT-ARC 10.3.4, AIRCRAFT-RANDOM
// 10.3.5) and PD-LEVEL (10.3.8), the S3 rules of 10.5.2 for explicit and generated aircraft, the generator (10.4),
// the minimum-separation warnings of explicit pairs (EQ-10-017), the load estimate (10.5.4), the experimental mark
// SCN_BLAIRGEO (10.1.6) and the resolved scenario tree S of scenario.resolved.toml with origin.* and derived.*
// (10.4.4) and H_scn (EQ-10-004). Also the configuration of the run's target simulation built from S (CH05
// TargetSim).

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/config/messages.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "world/scenario/env.hpp"
#include "world/scenario/scenario.hpp"
#include "world/scenario/scenario_api.hpp"
#include "world/target/target_sim.hpp"

namespace sim::world::scenario {

struct ScenarioResolverOptions {
  std::string version;                         // manifest tool.spec_version (meta.generator, 10.1.8 rule 1)
  bool set_list_used = false;                  // campaign or --set assignments give a FULL input the cell H_cfg (10.1.8)
  // X of 10.1.9 for H_scn, and the registry defaults of member fields (10.3.7, 10.4.1). Every caller passes the schema
  // its configuration resolution used; without it there is no H_scn and members carry the group's declared fields only.
  const core::config::Schema* schema = nullptr;
  std::string scenario_source;                 // <rel_path> of whole-scenario messages; default C's first file
  bool keep_grids = false;                     // keep the truth grids in the result (GUI preview, tests)
  // The static-period tables of the base scenario for the load estimate (CH10 10.5.4): the layer 2 - 3 declarations
  // that base_edf_tables() reads; an empty map is the empty baseline (no load estimate). Without them the tables of C
  // are used, which are those of the base only when C is the base scenario alone and its policy keeps ALG-EDF-v1.
  std::optional<EdfTables> base_edf;
#if defined(PHAROS_TEST_HOOKS)
  // Receives every candidate the generator judges (the TV-SCN-009 binding); null: none is reported.
  ICandidateObserver* candidates = nullptr;
#endif
};

class ScenarioResolver final : public IScenarioResolver {
 public:
  explicit ScenarioResolver(ScenarioResolverOptions opt) : opt_(std::move(opt)) {}
  // CH02 2.4.2 IScenarioResolver::resolve. Appends the S3 messages to log and sorts it (10.5.1). The result's ok is
  // false when an S3 message is E-CFG (the run is REJECTED and scenario.resolved.toml is not written) or when cancel
  // stopped S3 (cancelled; the result is incomplete).
  ResolvedScenario resolve(const core::config::ResolvedConfig& c, std::int64_t master_seed, std::uint32_t run_index,
                           core::config::ValidationLog& log,
                           const std::atomic<bool>* cancel = nullptr) const override;

 private:
  ScenarioResolverOptions opt_;
};

// The experimental marks that S3 found (ResolvedScenario::experimental_marks) join those of S2 in C (CH10 10.1.6,
// CH12 12.7.4: flags.experimental_marks, then Algorithm 12.3 again). The run assembly calls it after resolve.
void add_scenario_marks(core::config::ResolvedConfig& c, const ResolvedScenario& s);

// The text of scenario.resolved.toml (10.1.8 canonical form).
std::string full_file_text(const ResolvedScenario& s, std::string_view version);

// The target simulation of the run from S (CH05 5.1 - 5.9): one spec per target, built from the written fields, and
// the shared configuration (site, earth, aircraft keys, cue parameters with the run's beamwidth tables). The
// configuration points into s.env, which must outlive the target simulation.
std::vector<target::AircraftTargetSpec> target_specs(const ResolvedScenario& s);
target::TargetSimConfig target_sim_config(const ResolvedScenario& s, std::uint64_t master, std::uint64_t run);

}  // namespace sim::world::scenario
