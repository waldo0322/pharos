// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/cue.hpp (sim_world). Target lifetime (CH05 5.9.1, EQ-05-059) and MDL-TGT-CUE-v1:SEARCH-FIRST
// (5.9.2, EQ-05-060 - EQ-05-062). The Cue message itself is core::Cue (src/core/messages.hpp, kernel unit).

#include <array>
#include <cstdint>
#include <functional>
#include <optional>

#include <pharos/geo_types.hpp>
#include <pharos/rng.hpp>
#include <pharos/types.hpp>

#include "core/messages.hpp"
#include "world/ids.hpp"

namespace sim::world::target {

// ---- 5.9.1 lifetime ----

// EQ-05-059: t_stop = min(t_spawn + L_decl, t_scn_end); life_us = -1 (no L_decl) leaves its term out.
Time truth_stop_us(Time t_spawn_us, Time life_us, Time t_scn_end_us);

struct TruthEndPlan {  // TRUTH_END to insert when TRUTH_SPAWN is processed (CH03 3.2.4, CH05 5.9.1)
  Time t_us;
};

// TRUTH_END only when t_stop < t_scn_end; its reason is always DECLARED_END (CH05 5.9.1).
std::optional<TruthEndPlan> plan_truth_end(Time t_spawn_us, Time life_us, Time t_scn_end_us);

// ---- 5.9.2 cue ----

enum class BeamSpacingMode : std::uint8_t { BEAMWIDTH = 0, DECLARED = 1 };  // cue.beam_spacing_mode

inline constexpr Time kCueGridUs = 50000;  // EQ-05-060 grid t = m * 50 000 us (the EVAL_TICK grid)

struct CueParams {
  std::uint8_t search_waveform = 8;  // radar.waveform.id (CH06): the waveform of the abstracted search
  double tau_e_s = 0.0;              // its pulse length (s), for the coverage C(p; tau_e,s, 0) of EQ-04-038
  double dr_m = 0.0;                 // its range resolution radar.waveform.dr_m[w_s] (EQ-05-061)
  BeamSpacingMode mode = BeamSpacingMode::BEAMWIDTH;
  double spacing_rad = 0.0;          // cue.beam_spacing_rad (DECLARED)
  // BEAMWIDTH: one-way 3 dB beamwidth tables theta^a_1w of the bearing and elevation axes (CH06 6.4.5, 601 nodes),
  // read with num::bw_table_read.
  // SPEC-GAP: the tables are built by the radar model (CH06 EQ-06-027), which is not in this unit; the caller
  // passes them. 5.9.2 names one function theta^a_1w; the axis of each table (a = bearing, elevation) is assumed.
  const std::array<double, 601>* bw_one_way_b = nullptr;
  const std::array<double, 601>* bw_one_way_e = nullptr;
};

// EQ-05-060 over the grid times t = m * 50 000 us with t_spawn <= t < t_stop. pos_enu(t) is the site ENU truth.
// No value when no grid time satisfies the condition: the target gets no cue. The warning W-NOCUE for that case is
// written by scenario interpretation (stage S3), not by the run (CH05 5.9.2, CH10 10.5.2).
std::optional<Time> scan_cue_time(const geo::GeoConfig& cfg, const CueParams& prm,
                                  const std::function<Vec<3>(Time)>& pos_enu, Time t_spawn_us, Time t_stop_us,
                                  double r_cue_m);

struct CueSpacing {
  double s_b_rad;
  double s_e_rad;
};
// Error widths of EQ-05-062: BEAMWIDTH at the broadside angles |B| and |E - e_b|, or the declared spacing.
CueSpacing cue_spacing(const CueParams& prm, const geo::Site& site, double b_rad, double e_rad);

struct CueMeasurement {
  double range_m;        // r_cue (EQ-05-061)
  double bearing_rad;    // B_cue (EQ-05-062)
  double elevation_rad;  // E_cue (EQ-05-062)
};

// EQ-05-061, EQ-05-062 from the true range, bearing and elevation. Draws u1 then u2 from s, which is the stream
// RNG(master, run, 9 CUE, TargetId, 0) (5.9.2).
CueMeasurement cue_measurement(double r_m, double b_rad, double e_rad, double dr_m, const CueSpacing& sp, rng::Stream& s);

// True if the cued angles lie inside the scan limits and the cued position is above the horizon: the angle and
// line-of-sight terms of the coverage test (EQ-04-038) that the tracker applies to a new track.
bool cue_pointing_inside(const geo::GeoConfig& cfg, const CueMeasurement& m);

// Upper bound on cue draws for one target. A draw outside cue_pointing_inside is redrawn; after this many draws the
// truth angles are used (they are inside coverage at t_cue).
inline constexpr int kCueMaxDraws = 64;

// The control-side message of the cue of target tid at t_cue (cue_id 0: RunContext sets it when the CUE item is
// processed, CH02 2.3.2a). The cued angles are those of cue_measurement, redrawn while they point outside the scan
// limits or below the horizon.
core::Cue make_cue(const geo::GeoConfig& cfg, const CueParams& prm, const Vec<3>& p_enu_at_cue, Time t_cue_us,
                   std::uint64_t master, std::uint64_t run, TargetId tid, const ClassId& class_id,
                   rng::DrawSlot* slot = nullptr);

}  // namespace sim::world::target
