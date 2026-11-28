// SPDX-License-Identifier: MIT
// src/app/unit_config.hpp (sim_app). The resolved configuration C as the units read it: one object that holds every
// unit's configuration structure, filled from the one resolved tree (CH02 2.4.5 "RunContext is built from
// core::ResolvedConfig and world::ResolvedScenario").
//
// A key that two units read (for example MDL-RAD-LOOKCOMB-v1, radar.max_dwells_per_look, track_mgmt.init_dwells)
// is read from C once and written to every copy here, so the copies cannot disagree. A key that a unit needs under
// the run's variants is read as required: the default of the unit's structure is never used in its place, and a key
// that C does not hold rejects the run (E-CFG CFG_REQUIRED). The run variants of the model items come through the
// code binding table (app/bindings/model_bindings.hpp, CH02 2.8.3).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "control/plugin_host/host.hpp"
#include "control/rrm/rrm_config.hpp"
#include "control/tracker/tracker_config.hpp"
#include "core/config/messages.hpp"
#include "core/config/resolve.hpp"
#include "core/registry/registry.hpp"
#include "eval/eval_config.hpp"
#include "log/level.hpp"
#include "world/radar/radar_params.hpp"
#include "world/scenario/scenario.hpp"
#include "world/target/rcs_fluct.hpp"

namespace sim::app {

struct PluginUnit {                  // one element of policy.plugins, plug-in order (CH10 10.2.4)
  std::string alg_id;
  std::string short_name;            // the <s> of alg.<s>.* (registry short name)
  std::string variant;               // [models] variant of the ALG item
  std::vector<std::string> layers;   // registry layers of the item (L1, L2, L3)
};

struct RcsTarget {                   // target.rcs.* of one scenario target (CH05 5.8.3)
  world::TargetId id = 0;
  world::target::RcsTargetParams params;
};

struct UnitConfigs {
  // Run identity.
  std::string scenario_id;                     // meta.id
  std::int64_t master_seed = 0;                // M
  std::uint32_t run_index = 0;                 // r
  Time t_end_us = 0;                           // run.end_us
  // CH04. The GeoConfig is the one stage S3 built (world::scenario::ScenarioEnv); earth and los are the run
  // variants from the binding table, checked against it.
  geo::GeoConfig geo{};
  geo::EarthVariant earth = geo::EarthVariant::CurvedSphere;
  geo::LosVariant los = geo::LosVariant::Spherical;
  // CH05, CH06. rcs holds the run variants and h_c; rcs_targets the per-target keys of every scenario target, in
  // TargetId order, each read as required under the variant that needs it.
  world::target::RcsFluctParams rcs;
  std::vector<RcsTarget> rcs_targets;
  world::radar::RadarConfig radar;
  // CH07.
  control::TrackerConfig tracker;
  std::vector<control::ClassParams> classes;   // class_names() order (byte order)
  // CH08.
  control::rrm::RrmConfig rrm;
  control::plugin_host::HostConfig host;
  std::vector<PluginUnit> plugins;             // plug-in index order
  // CH11.
  eval::EvaluatorConfig eval;
  // CH12.
  log::LoggingConfig logging;
  log::FileSetSwitches files;
};

// Fills the unit configurations of a run from C and S. Appends an E-CFG message to `log` for every key that a unit
// needs and C (or, for a per-target key, the target's element of S) does not hold (CFG_REQUIRED), for a radar
// configuration that CH06 refuses (world::radar::check_radar_config: CFG_RANGE, CFG_BIN_COUNT, CFG_COMBINATION), for
// a run variant without a code binding or a model path this build does not have (CFG_MODEL_ID), and for an
// inconsistency between the binding
// table and stage S3 or a combination the units cannot run (CFG_COMBINATION, CFG_REQUIRED of CH05 5.8.2 per target).
// Returns false when it appended an error: the run is REJECTED. `log` is sorted again when messages were added.
bool build_unit_configs(const core::config::ResolvedConfig& c, const world::scenario::ResolvedScenario& s,
                        const core::registry::Registry& reg, UnitConfigs& out, core::config::ValidationLog& log);

}  // namespace sim::app
