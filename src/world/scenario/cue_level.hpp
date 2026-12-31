// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/cue_level.hpp (sim_world). The cue-range rule PD-LEVEL of CH10 10.3.8 (EQ-10-013): the mean
// SNR S_req at which the single-dwell detection probability of INF-NUM-v1 N5 equals p* (bisection in dB, CH03
// 3.10.7), and the slant range where the unit-gain link SNR with the run's STC law (CH06 EQ-06-002, reference keys
// radar.stc.range_m and radar.stc.exponent) equals S_req.

#include <cstdint>
#include <optional>

#include "core/num/pd_series.hpp"

namespace sim::world::scenario {

struct CueSnr {
  double s_req = 0.0;          // S_req (linear)
  double hi_db = 0.0;          // the returned bracket end (dB)
  std::int64_t halvings = 0;   // bisection steps
  bool numbound = false;       // the iteration limit num.bisect.max_iter (200, CH03 3.10.7) was reached
};

// S_req for p* with threshold eta_1 = Q^-1(1, P_fa) (N4) and the run's fluctuation (m only for Scan and Pulse).
// Nothing when h(-30) >= 0 or h(80) < 0 or when N4 / N5 fail. For Swerling 0 - 4 inside the key ranges of p* and
// P_fa the bracket always holds (10.3.8); the caller treats nothing as an internal error.
std::optional<CueSnr> cue_snr_required(double p_star, double pfa, num::Fluct fluct, std::int64_t m);

struct CueRange {
  double r_m = 0.0;      // R_cue after the clamp
  double raw_m = 0.0;    // EQ-10-013 before the clamp
  bool clamped = false;  // outside [kCueRangeMinM, max_m] (W-CUECLAMP)
};

// The limits of the PD-LEVEL range. The upper one depends on the dwell rule (MDL-RAD-DWELL-v1): BLAIR, BY-RANGE.
inline constexpr double kCueRangeMinM = 1000.0;    // CH05 target.cue_range_m range
inline constexpr double kCueRangeMaxM = 200000.0;
inline constexpr double kCueRangeMaxByRangeM = 500000.0;

// EQ-10-013 range from S_req: K = (Omega0 * tau_e) * sigma, R4 = (K / S_req)^(1/4), R4 when R4 >= R_stc; inside
// the STC range the second line with n_stc = radar.stc.exponent: K / (S_req * ((R_stc * R_stc) * R_stc)) for the
// reference value 3. max_m is the upper limit of the range.
CueRange cue_range_from_snr(double s_req, double omega0, double tau_e_s, double sigma_m2, double r_stc_m,
                            std::int64_t n_stc, double max_m = kCueRangeMaxM);

}  // namespace sim::world::scenario
