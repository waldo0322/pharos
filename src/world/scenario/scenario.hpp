// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/scenario.hpp (sim_world). The result of stage S3 (CH02 2.4.2 world::ResolvedScenario, "members
// implementation-defined"): the resolved scenario tree S of scenario.resolved.toml (CH10 10.4.4) with H_scn
// (EQ-10-004), the run's targets in TargetId order built from the written fields only (10.1.8 rule 6), the load
// estimate of manifest scenario.load (10.5.4), the group statistics of manifest scenario.groups (10.8.6a) and the
// generator's attempt record per member. The test-hooks build (PHAROS_TEST_HOOKS, CH14 14.1.2) adds the interface
// through which a test observes the generator's candidates; pharos.exe has neither the interface nor its call sites
// (CH14 14.2.4 rule S6).

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <pharos/types.hpp>

#include "core/serial/toml_tree.hpp"
#include "world/ids.hpp"
#include "world/scenario/env.hpp"
#include "world/scenario/load_estimate.hpp"
#include "world/scenario/truth_grid.hpp"
#include "world/target/aircraft_seg.hpp"

namespace sim::world::scenario {

// One target of S in run form.
struct ScenarioTarget {
  TargetId id = 0;
  std::string name;
  std::string track_class;
  std::string origin_kind;        // origin.kind (10.4.4)
  Time t_spawn_us = 0;
  Time life_us = -1;              // target.life_us, -1 when not declared
  Time t_stop_us = 0;             // EQ-05-059
  target::AircraftMotion motion;  // segments.* in rad (EQ-04-012, once) and the channels as written
  double rcs_mean_m2 = 0.0;
  double cue_range_m = 0.0;
  double covered_range_max_m = 0.0;  // largest slant range inside the coverage on the check grid (10.2.3), 0 if none
  std::size_t element = 0;        // index of the target's element in S [[target]]
};

// manifest scenario.groups element (10.8.6a): attempts_mean is the mean attempt count of the accepted members (0 when
// none is accepted); the reject counters count the failed attempts of every member of the group.
struct GroupStats {
  std::string name;
  std::int64_t count = 0;
  double attempts_mean = 0.0;
  std::int64_t reject_spawn = 0;     // spawn check S failed (EQ-10-015)
  std::int64_t reject_minsep = 0;    // minimum separation failed (REDRAW mode only)
};

enum class AttemptOutcome : std::uint8_t { ACCEPTED = 0, SPAWN = 1, MINSEP = 2 };

struct Attempt {
  AttemptOutcome outcome = AttemptOutcome::ACCEPTED;
  TargetId conflict = kNoTarget;  // MINSEP: the first conflicting accepted target
  std::int64_t conflict_us = -1;  // its first violation time
};

// The generator's record of one member (Algorithm 10.2).
struct MemberRecord {
  std::size_t group = 0;          // g (file order)
  std::int64_t member = 0;        // m
  TargetId id = 0;
  bool accepted = false;
  std::vector<Attempt> attempts;
  TargetId warned_conflict = kNoTarget;  // WARN mode: the conflict of the accepted sample (W-MINSEP)
};

#if defined(PHAROS_TEST_HOOKS)
// One candidate of a group member as Algorithm 10.2 judged it: the samples R0, B0 and h0 of attempt `attempt` (the
// draws of parameters 1, 2 and 3, EQ-10-014) and the outcome of the spawn and minimum-separation checks (EQ-10-015).
struct MemberCandidate {
  TargetId id = 0;
  std::int64_t attempt = 0;  // 1, 2, ... as origin.attempts counts (10.4.4)
  AttemptOutcome outcome = AttemptOutcome::ACCEPTED;
  double r0_m = 0.0;
  double b0_deg = 0.0;
  double h0_m = 0.0;
};

// Receives every candidate of stage S3 when it has been judged, the discarded ones (SPAWN, MINSEP) and the accepted
// one, in generation order. Reading them changes nothing in S3; a test attaches one through
// ScenarioResolverOptions::candidates.
class ICandidateObserver {
 public:
  virtual ~ICandidateObserver() = default;
  virtual void candidate(const MemberCandidate& c) = 0;
};
#endif

struct ResolvedScenario {
  bool ok = false;                       // no E-CFG at S3 (the run is REJECTED otherwise) and not cancelled
  bool cancelled = false;                // the caller's cancel request stopped S3; the other members are incomplete
  // EXPERIMENTAL_VARIANT marks found at S3 for flags.experimental_marks (CH10 10.1.6, CH12 12.7.4): SCN_BLAIRGEO.
  // ASCII order, no duplicates.
  std::vector<std::string> experimental_marks;
  serial::TomlValue tree;                // S (meta.resolution = FULL)
  std::string scenario_hash;             // H_scn (EQ-10-004); empty without a schema
  std::vector<ScenarioTarget> targets;   // TargetId order
  std::vector<GroupStats> groups;        // file order
  std::vector<MemberRecord> members;     // generation order
  std::optional<LoadSummary> load;       // manifest scenario.load; null without every class table (10.5.4)
  LoadSeries load_series;                // U_scn(t) on {Delta_g m < T_end} (GUI preview u_scn)
  std::vector<TargetGrid> grids;         // truth on G_i of every target (ResolverOptions::keep_grids)
  std::shared_ptr<const ScenarioEnv> env;  // the S3 values of C (beamwidth tables of the cue parameters)
};

}  // namespace sim::world::scenario
