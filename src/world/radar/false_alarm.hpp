// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/false_alarm.hpp (sim_world). MDL-RAD-FA-v1:ON (experimental; CH06 6.7, EQ-06-046): the exact
// sampling procedure FA_SAMPLE for the noise-only bins of one decision unit (a BLAIR-OR dwell, an NCI look).

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <pharos/rng.hpp>

#include "world/radar/iq.hpp"
#include "world/radar/radar_params.hpp"
#include "world/radar/range_gate.hpp"

namespace sim::world::radar {

struct FaDwell {  // dwell l of a candidate (l = dwell index i for NCI)
  Cplx s;
  Cplx de;
  Cplx db;
  double r = 0.0;  // R_l
};

struct FaCandidate {
  std::int32_t j = 0;  // bin number
  int k = 1;           // k_t
  double z = 0.0;      // decision statistic Z
  std::array<FaDwell, kMaxDwellsPerLook> d{};
};

// The receive-window filter of FA_SAMPLE: bins whose centre is outside [rmin, rmax] of CH04 EQ-04-037 (both ends
// included) are left out.
struct FaWindow {
  double rmin_m = 0.0;
  double rmax_m = 0.0;
  RangeVariant range = RangeVariant::GATE_RELATIVE;  // bin centre c_j = r_hat + j dr, or j dr for ABS-GRID
  double r_hat_m = 0.0;
  double dr_m = 0.0;
};

// The per-bin part of FA_SAMPLE: u, Z, the exponential split for k_t > 1, then psi and four normals per dwell, in the
// normative order. p0 = Q(k_t, eta_t). E-NUM (RunAbort{NUM}) at t_us if N4 fails for the target u p0.
void fa_draw_bin(rng::Stream& st, int k_t, double eta_t, double p0, FaCandidate& c, Time t_us);

// FA_SAMPLE (6.7). computed: the bins computed for the decision unit, ascending. The candidates are appended to out in
// ascending bin order. scratch holds the choose_sorted positions (kept between calls).
void fa_sample(rng::Stream& st, const GateBins& bins, std::span<const std::int32_t> computed, int k_t, double eta_t,
               const FaWindow& win, std::vector<FaCandidate>& out, std::vector<std::int32_t>& e_scratch,
               std::vector<std::int64_t>& idx_scratch, Time t_us);

}  // namespace sim::world::radar
