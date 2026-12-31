// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/s3_checks.hpp (sim_world). The working state of stage S3 and the checks it makes on one resolved
// target (CH10 10.5.2): the PD-LEVEL cue range (10.3.8: W-CUECLAMP; an unbracketed root is an internal error), the
// truth checks of CH05 5.10 (SCN_ALT_NEG, SCN_AIRCRAFT_DOMAIN, W-AIRLIM, SCN_MACRO), SCN_SPAWN_COVERAGE / W-SPAWNOUT
// and SCN_NEVER_COVERED for explicit aircraft, W-NOCUE (EQ-05-060) and SCN_TRACK_CLASS.

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "core/serial/toml_tree.hpp"
#include "world/scenario/cue_level.hpp"
#include "world/scenario/env.hpp"
#include "world/scenario/minsep.hpp"
#include "world/scenario/s3_messages.hpp"
#include "world/scenario/scenario.hpp"
#include "world/scenario/target_defaults.hpp"
#include "world/scenario/truth_grid.hpp"

namespace sim::world::scenario {

struct S3Context {
  S3Context(const ScenarioEnv& e, std::uint64_t m, std::uint64_t r, S3Log& l, const std::atomic<bool>* c)
      : env(e), master(m), run(r), log(l), cancel(c), index(minsep_params(e), kCheckGridUs, e.t_end_us) {}

  const ScenarioEnv& env;
  std::uint64_t master;              // M
  std::uint64_t run;                 // r
  S3Log& log;
  const std::atomic<bool>* cancel;   // the caller's cancel request (CH02 2.4.2); nullptr: never cancelled
  bool cancelled = false;            // a cancel request was seen; S3 stops at the next check
  // Accepted targets in acceptance order (explicit first, then members by group and m): S elements, run forms and
  // truth grids (stable addresses for the index).
  std::vector<serial::TomlValue> elements;
  std::vector<ScenarioTarget> targets;
  std::vector<std::unique_ptr<TargetGrid>> grids;
  MinsepIndex index;                 // the accepted list A of Algorithm 10.2
  // Every target name met so far, explicit targets first, then members (SCN_TARGET_NAME, 10.3.1, 10.3.7).
  std::set<std::string, std::less<>> names;
  // The per-target defaults of fill for generated members (10.4.1); null without a schema.
  const TargetDefaults* target_defaults = nullptr;
#if defined(PHAROS_TEST_HOOKS)
  // The test's observer of the generator's candidates; null when none is attached.
  ICandidateObserver* candidates = nullptr;
#endif
  // EXPERIMENTAL_VARIANT marks of S3 (SCN_BLAIRGEO, CH10 10.1.6).
  std::set<std::string, std::less<>> experimental_marks;
  std::map<double, std::optional<CueSnr>> cue_snr;  // S_req per p* (the fluctuation is the run's)

  // S_req for p* with the run's fluctuation, computed once per p*.
  std::optional<CueSnr> snr_for(double p_star);
  // The cancel request is checked between stages and between targets. True when S3 stops here.
  bool stop_requested();
};

// 10.3.8 on one element of S: PD-LEVEL becomes DECLARED with cue_range_m = R_cue (EQ-10-013, clamped with
// W-CUECLAMP) and origin.cue_range_rule / origin.cue_pd. The messages go to log (the generator keeps those of an
// accepted member only). Returns false on an E-CFG. A root that is not bracketed is the internal assertion of 10.3.8:
// E-RES INTERNAL (core::RunAbort).
bool resolve_cue_range(S3Context& ctx, S3Log& log, serial::TomlValue& el, std::string_view name, TargetId id,
                       std::int64_t t_us);

struct TargetCheck {
  bool ok = false;                   // no E-CFG from this target
  ScenarioTarget target;
  std::unique_ptr<TargetGrid> grid;
  double spawn_range_m = 0.0;        // derived.spawn_* (EQ-04-009 of the spawn position)
  double spawn_bearing_rad = 0.0;
  double spawn_elev_rad = 0.0;
};

// The run form of an aircraft element of S, its truth and grid, and the per-target checks, whose messages go to log
// (the generator passes a scratch log per attempt and keeps the messages of the accepted attempt only).
// explicit_target adds SCN_SPAWN_COVERAGE / W-SPAWNOUT and SCN_NEVER_COVERED (10.5.2: explicit targets); an explicit
// target with origin.kind = GROUP (a member of a re-read FULL file, 10.1.8) is not judged by SCN_NEVER_COVERED.
// The grid is null after an error in the record itself and for a path that is not finite.
TargetCheck check_target(S3Context& ctx, S3Log& log, const serial::TomlValue& el, bool explicit_target);

// Writes derived.spawn_range_m, derived.spawn_bearing_deg, derived.spawn_elev_deg (10.4.4) into the element.
void write_spawn_derived(serial::TomlValue& el, const TargetCheck& c);

// Adds a checked target to the accepted list (S element, run form, grid, minimum-separation index).
void accept(S3Context& ctx, serial::TomlValue el, TargetCheck c);

// SCN_TRACK_CLASS (10.2.5): the class is one of class_names() of C (declared, or predefined and used).
bool class_known(const ScenarioEnv& env, std::string_view cls);

}  // namespace sim::world::scenario
