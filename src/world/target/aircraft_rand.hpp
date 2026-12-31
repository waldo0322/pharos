// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/aircraft_rand.hpp (sim_world). MDL-TGT-AIRRAND-v1 (CH05 5.4): random aircraft manoeuvres. All three
// variants draw only from the TRAJECTORY stream RNG(master, run, 2, TargetId, 0) (5.4.1, REQ-TGT-014).
//   MARKOV-CT  (EQ-05-024): a TURN macro list, written to the resolved scenario at interpretation.
//   SINGER-LAT (EQ-05-025): a_h breakpoints at the truth grid nodes t_spawn + n h_ac, made again at run time.
//   WEAVE      (EQ-05-027): no draws; the a_h term is evaluated by AircraftTruth (WeaveSpec).

#include <cstdint>
#include <vector>

#include <pharos/rng.hpp>
#include <pharos/types.hpp>

#include "world/ids.hpp"
#include "world/target/aircraft_seg.hpp"
#include "world/target/findings.hpp"

namespace sim::world::target {

struct MarkovCtParams {       // target.aircraft.markov.* (5.4.5); defaults are the registry defaults of 5.4.5
  double mean_straight_s = 30.0;      // mu_cv
  double turn_min_s = 5.0;            // D_min
  double turn_max_s = 20.0;           // D_max
  double accel_min_mps2 = 19.6133;    // a_min = 2 g0
  double accel_max_mps2 = 68.64655;   // a_max = 7 g0
};

struct SingerParams {         // target.aircraft.singer.* (5.4.5)
  double sigma_mps2 = 0.0;        // sigma_m
  double tau_s = 0.0;             // tau_m
};

// The three checks write their findings with the rules named below; the scenario resolver (src/world/scenario/) logs
// the messages under its own rule token.
// Generator conditions of 5.4.2 (D_min >= tau_r, 0 < a_min <= a_max <= a_lat,max), as CFG_CROSS_KEY findings.
bool check_markov(const AircraftModelParams& prm, const MarkovCtParams& mk, Findings& findings, TargetId tid);
// 5.4.3 range (0 <= sigma_m <= a_lat,max, tau_m > 0), as a CFG_CROSS_KEY finding.
bool check_singer(const AircraftModelParams& prm, const SingerParams& sg, Findings& findings, TargetId tid);
// 5.4.4 conditions: end > start and 0 < A_w < omega_w pi / 2 as CFG_CROSS_KEY. A_w v_0 <= a_lat,max and an end inside
// the time range after the spawn time is added (both need values that can be sampled) as SCN_GEN_PARAM.
bool check_weave(const AircraftModelParams& prm, const WeaveSpec& w, double v0_mps, Time t_spawn_us, Findings& findings,
                 TargetId tid);

// MARKOV-CT (5.4.2 pseudocode). Returns TURN macros without peak, times relative to t_spawn. a_max_i is the member's
// upper bound min(a_max, a(n_i)) of a group with a type binding (5.11.2), or a_max. slot: ledger cell of purpose 2.
std::vector<Macro> markov_ct_turns(const AircraftModelParams& prm, const MarkovCtParams& mk, double a_max_i,
                                   std::uint64_t master, std::uint64_t run, TargetId tid, Time t_spawn_us, Time t_stop_us,
                                   rng::DrawSlot* slot = nullptr);

struct SingerSamples {
  std::vector<double> raw;  // a^S_n before clipping, n = 0 .. M_s
  Channel a_h;              // clipped values at t_n - t_spawn = n h_ac (relative breakpoints)
};

// SINGER-LAT (EQ-05-025): nodes n = 0 .. M_s, M_s = ceil((t_stop - t_spawn) / h_ac).
SingerSamples singer_lat(const AircraftModelParams& prm, const SingerParams& sg, std::uint64_t master, std::uint64_t run,
                         TargetId tid, Time life_us, rng::DrawSlot* slot = nullptr);

}  // namespace sim::world::target
