// SPDX-License-Identifier: MIT
// src/control/trackmgmt/deletion.hpp (sim_control, internal). MDL-TRK-DELETE-v1 (CH07 7.10): primary rules
// (EXISTENCE, EQ-07-055 COUNT-K, EQ-07-056 SCORE, EQ-07-057 NO-UPDATE), the covariance guard (EQ-07-058) and the
// decision order of 7.10.3.
#pragma once

#include <cstdint>

#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "control/tracker/tracker_config.hpp"

namespace sim::control {

// EQ-07-058 from the combined prediction: S_p = H_p P_pp H_p^T (no R); sigma_r = sqrt(S_p,rr);
// sigma_ang = sqrt(eigmax(D S_p,BE D)), D = diag(1/theta_B, 1/theta_E).
struct CovGuard {
  double sigma_r_m;
  double sigma_b_rad;
  double sigma_e_rad;
  double sigma_ang;
  bool del;
};
[[nodiscard]] CovGuard cov_guard(const Mat<3, 3>& s_p, double theta_b_rad, double theta_e_rad, double cg,
                                 double gate_len_m) noexcept;

// Beamwidth argument rule of 7.0.1: min(|x|, 60 deg).
[[nodiscard]] double clip_broadside(double x_rad) noexcept;

enum class DecisionTime : std::uint8_t { LOOK_END = 0, TM_TICK = 1 };

// 7.10.3: the first true check gives the reason. INIT tracks are checked for COVERAGE_EXIT at TM_TICK only; a track
// with a running look is skipped at TM_TICK. The conditions (TV-TRK-026 symbols) are member functions of c, called
// only when the order reaches them and at most once each: coverage_out() C (EQ-07-059), exist_low() E (p < tau_del),
// count_k() K, score() S, no_update() N, cov() V (EQ-07-058). The guard is not defined outside the coverage (CH04
// Jacobian domain), so a later condition is never computed when an earlier one decides.
template <class Conditions>
[[nodiscard]] EndReason decide_deletion(DecisionTime when, TrackStatus status, DeleteRule rule, bool covguard,
                                        bool look_running, Conditions& c) {
  if (when == DecisionTime::TM_TICK && look_running) return EndReason::NONE;
  if (status == TrackStatus::INIT) {
    if (when == DecisionTime::TM_TICK && c.coverage_out()) return EndReason::COVERAGE_EXIT;
    return EndReason::NONE;
  }
  if (c.coverage_out()) return EndReason::COVERAGE_EXIT;
  if (when == DecisionTime::LOOK_END) {
    switch (rule) {
      case DeleteRule::EXISTENCE:
        if (c.exist_low()) return EndReason::EXISTENCE;
        break;
      case DeleteRule::COUNT_K:
        if (c.count_k()) return EndReason::COUNT_K;
        break;
      case DeleteRule::SCORE:
        if (c.score()) return EndReason::SCORE;
        break;
      case DeleteRule::NO_UPDATE:
        if (c.no_update()) return EndReason::NO_UPDATE;
        break;
    }
  } else if (rule == DeleteRule::NO_UPDATE && c.no_update()) {
    return EndReason::NO_UPDATE;
  }
  if (covguard && c.cov()) return EndReason::COVARIANCE;
  return EndReason::NONE;
}

// EQ-07-056 running drop update for one own look: hit -> 0, miss -> drop - ln(1 - pd P_G), P_G = track_mgmt.exist.pg.
[[nodiscard]] double score_drop_update(double drop, bool hit, double pd, double pg) noexcept;

// EQ-07-057: (t - t_post)/1e6 > T_nu.
[[nodiscard]] bool no_update_due(Time t, Time t_post, double t_nu_s) noexcept;

}  // namespace sim::control
