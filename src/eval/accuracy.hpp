// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/accuracy.hpp (sim_eval). MDL-EVL-ACC-v1 (CH11 11.6) and MDL-EVL-COST-v1 (CH11 11.8) per target: the NEES of
// EQ-11-021, the maneuver input a-dagger of EQ-11-022, the accumulation of update, pointing and grid samples into the
// EvalTargetRecord sums (EQ-11-019, EQ-11-020, EQ-11-052, EQ-11-053), track completeness (EQ-11-026, EQ-11-054) and
// the Blair cost terms (EQ-11-034 - EQ-11-037).

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <pharos/types.hpp>

namespace sim::eval {

inline constexpr std::size_t kMaxManeuverThresholds = 4;   // evaluation.acc.maneuver_thr_mps2: 1 - 4 elements

[[nodiscard]] double sq_norm(const Vec<3>& v) noexcept;   // (v0^2 + v1^2) + v2^2

// EQ-11-021: eta^(3) = e_p^T P_pp^-1 e_p and eta^(6) = e^T P^-1 e by INF-NUM-v1 N1 Cholesky; ok is false when P or
// its position block is not positive definite (W-NEESPD).
struct Nees {
  bool ok;
  double eta3;
  double eta6;
};
[[nodiscard]] Nees nees(const Vec<3>& e_p, const Vec<3>& e_v, const Mat<6, 6>& p) noexcept;

// One updated look (EQ-11-019, EQ-11-021): t_l, its LOOK_END and the errors at t_l.
struct UpdateSample {
  Time t_l;
  Time proc_us;
  Vec<3> e_p, e_v, e_a;
  std::array<bool, kMaxManeuverThresholds> man;   // kappa_{a_th}(t_l) per declared threshold
  bool nees_ok;
  double nees3, nees6;                             // eta / d
  std::vector<double> nis;                         // d^2_u / m_u of the look's updates, in record order
};

struct PointingSample {                            // EQ-11-020, one executed own TRACK look of the primary
  Time t_s;
  double eps_r_m, eps_x_m, nu, ploss_db;
  bool norow;                                      // the first dwell had no TruthSidecar row of the target
};

struct GridSample {                                // EQ-11-052, EQ-11-053 at one grid instant of the primary
  Time t;
  TrackId track;
  double e2_pos, e2_vel, e2_acc;
  double a_hat_norm;                               // ||a_hat_c(t)||
  bool kappa1;                                     // kappa_{a_th,1}(t)
};

// The accuracy sums of one target (EvalTargetRecord, CH11 11.12).
struct AccuracySums {
  std::int64_t n_acc = 0;
  double sse_pos = 0.0, sse_vel = 0.0, sse_acc = 0.0;
  std::array<double, kMaxManeuverThresholds> sse_pos_man{}, sse_vel_man{};
  std::array<std::int64_t, kMaxManeuverThresholds> n_acc_man{};
  std::int64_t n_nees = 0;
  double sum_nees3 = 0.0, sum_nees6 = 0.0;
  std::int64_t n_nis = 0;
  double sum_nis = 0.0;
  std::int64_t n_pt = 0;
  double sse_ptr = 0.0, sse_ptx = 0.0, sum_nu = 0.0, sum_ploss = 0.0;
  std::int32_t n_pl = 0, n_norow = 0;
  std::int64_t n_grid = 0;
  double sse_pos_grid = 0.0, sse_vel_grid = 0.0, sse_acc_grid = 0.0;
  std::int32_t n_man_on = 0, n_man_undet = 0;
  std::int64_t sum_lambda_man = 0;                 // us, a sum of detection delays (not a Time value)
};

// Adds the samples of the target's judgement window: update samples with t_in <= t_l < t_evt and LOOK_END > t_conf,
// pointing samples with t_in <= t_s < t_evt, grid samples with t_a <= t < t_evt (samples in time order). n_thr is the
// number of declared maneuver thresholds. Maneuver onsets and detection delays follow EQ-11-053 with a_th1.
void add_update_samples(AccuracySums& s, std::span<const UpdateSample> samples, Time t_in, Time t_evt, Time t_conf,
                        std::size_t n_thr);
void add_pointing_samples(AccuracySums& s, std::span<const PointingSample> samples, Time t_in, Time t_evt);
// Returns the samples kept (the grid_err.csv rows of the target).
std::vector<GridSample> add_grid_samples(AccuracySums& s, std::span<const GridSample> samples, Time t_a, Time t_evt,
                                         double a_th1);

// EQ-11-026: |[lo, hi) n [t_in, t_out)| / (t_out - t_in); 0 when the window or the denominator is empty.
[[nodiscard]] double completeness(Time t_in, Time t_out, Time lo, Time hi) noexcept;
struct Interval {
  Time lo, hi;
};
// EQ-11-054: the measure of the union of the intervals inside [t_in, t_out), divided by t_out - t_in.
[[nodiscard]] double completeness_any(Time t_in, Time t_out, std::vector<Interval> ivs);

// EQ-11-034 - EQ-11-037 of one target. h_us = t_out^G - t_in.
struct CostTerms {
  bool has_cost;          // H_i > 0
  double e_bar_jps, t_bar, c1, c2;
  bool has_samp;          // H_i > 0 and |J_i| > 0
  double t_samp_s;
};
[[nodiscard]] CostTerms cost_terms(Time h_us, std::int64_t n_looks, double energy_j, double radar_time_s,
                                   double c1_weight, double c2_weight) noexcept;
// EQ-11-036: sum v_i C_i / sum v_i in index order.
[[nodiscard]] double weighted_target_mean(std::span<const double> c, std::span<const double> v) noexcept;

}  // namespace sim::eval
