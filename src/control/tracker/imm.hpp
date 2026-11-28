// SPDX-License-Identifier: MIT
// src/control/tracker/imm.hpp (sim_control, internal). MDL-TRK-IMM-v1 (CH07 7.4): mode transition (EQ-07-019,
// EQ-07-020), stationary start (EQ-07-022), mixing of modes of different dimension (EQ-07-023 - EQ-07-025),
// prediction (EQ-07-026, EQ-07-027), EKF update, mode likelihood and mode probabilities (EQ-07-028 - EQ-07-030),
// combined posterior (EQ-07-031), IMM initial state (EQ-07-039) and the mode-implied acceleration (EQ-07-062).
// The functions are pure: a prediction never changes the state (7.1.2, REQ-TRK-003).
#pragma once

#include <array>
#include <cstdint>

#include <pharos/geo_types.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "control/tracker/measurement.hpp"
#include "control/tracker/motion.hpp"
#include "control/tracker/tracker_config.hpp"
#include "core/num/status.hpp"

namespace sim::control {

// kMaxModes (largest n_M) is in tracker_config.hpp.

// One mode estimate in the compact layout of the mode (7.3.1); entries beyond mode_dim are zero.
struct ModeEst {
  Vec<10> x{};
  Mat<10, 10> p{};
};

struct ImmModel {
  int n = 2;                                                // n_M
  std::array<ModeId, kMaxModes> kind{ModeId::CV, ModeId::CT, ModeId::NONE};
  std::array<ModeNoise, kMaxModes> noise{};
  std::array<double, kMaxModes> sojourn_s{30.0, 10.0, 10.0};   // T^s_j
  NoiseTime noise_time = NoiseTime::DWNA;
  MixingRule mixing = MixingRule::AUGMENT_OWN;
  double fill_var_omega = 0.0304617419787;
  double fill_var_acc = 100.0;
  const geo::Site* site = nullptr;                          // for h(x)
};

// The IMM model of a class (7.4.1 mode sets, EQ-07-016 noise sizes).
[[nodiscard]] ImmModel make_imm_model(const TrackerConfig& cfg, const ClassNoise& cn, const geo::Site* site) noexcept;

struct ImmState {
  std::array<double, kMaxModes> mu{};
  std::array<ModeEst, kMaxModes> m{};
  Time t_post = 0;
};

// EQ-07-022: mu_j = T_j / sum_i T_i.
void stationary_mu(const ImmModel& model, double* mu_out) noexcept;

// EQ-07-019, EQ-07-020 (CTMC, the one transition rule of 7.4.2): Pi(dt), rows = from-mode. n = 1 gives [1].
struct TransitionResult {
  num::Status status;
  Mat<3, 3> pi;
};
[[nodiscard]] TransitionResult transition_matrix(const ImmModel& model, double dt) noexcept;

struct ImmPrediction {
  num::Status status = num::Status::Ok;
  double dt = 0.0;
  bool backward = false;                         // t < t_post: dt set to 0 (7.12.2)
  std::array<double, kMaxModes> cbar{};          // mu^-_j
  std::array<ModeEst, kMaxModes> xm{};           // mode predictions x^-_j, P^-_j
  Vec<6> xc{};                                   // combined prediction (EQ-07-027)
  Mat<6, 6> pc{};
};
[[nodiscard]] ImmPrediction imm_predict(const ImmModel& model, const ImmState& st, Time t);

// EQ-07-027 / EQ-07-031 combination over the modes with weights w.
void imm_combine(const ImmModel& model, const double* w, const ModeEst* est, Vec<6>& x, Mat<6, 6>& p) noexcept;

// EQ-07-030 (log-domain normalisation, floor kMuFloor).
void mode_probabilities(int n, const double* cbar, const double* ln_lambda, double* mu_out) noexcept;

struct ImmUpdateResult {
  num::Status status = num::Status::Ok;
  bool nonfinite = false;            // CHECK_FINITE of 7.4.6 failed (status OutOfDomain)
  std::array<double, kMaxModes> ln_lambda{};
  bool backward = false;
};
// IMM_UPDATE of 7.4.6: predict to t_meas, EKF update of every mode with one measurement (EQ-07-028, N2 order),
// mode likelihoods (EQ-07-029), mode probabilities (EQ-07-030), t_post = t_meas, finiteness check.
// A status other than Ok (the prediction's, the N1/N2 one, or OutOfDomain with nonfinite set) leaves st unchanged and
// is E-NUM for the caller.
[[nodiscard]] ImmUpdateResult imm_update(const ImmModel& model, ImmState& st, Time t_meas, const MeasEntry& z);

// Single-mode EKF update of a mode prediction (used by the PDA hypotheses as well): (x, P, ln Lambda).
struct ModeUpdate {
  num::Status status;
  ModeEst est;
  double ln_lambda;
  double nis;
};
[[nodiscard]] ModeUpdate mode_update(const ImmModel& model, ModeId mode, const ModeEst& pred, const MeasEntry& z);

// EQ-07-039: x_j = E_j [x_LS; 0; 0], P_j = E_j blkdiag(P_LS, a_M^2 I3, omega_M^2) E_j^T, mu = mu0, t_post = t_ref.
[[nodiscard]] ImmState imm_initial_state(const ImmModel& model, const Vec<6>& x_ls, const Mat<6, 6>& p_ls, double a_m,
                                         double omega_m, Time t_ref) noexcept;

// EQ-07-062 from a prediction: sum_j mu^-_j a_j, a_CV = 0, a_CT = (-w vN, w vE, 0), a_CA = a.
[[nodiscard]] Vec<3> accel_from_prediction(const ImmModel& model, const ImmPrediction& pr) noexcept;

// TrackView mode_x / mode_p placement: compact mode estimate into the union state (EQ-07-018), NaN elsewhere.
void to_union(ModeId mode, const ModeEst& est, Vec<10>& x, Mat<10, 10>& p) noexcept;

// CHECK_FINITE of 7.4.6 (CH02 2.4b.4): true if every mu, x and P element is finite.
[[nodiscard]] bool imm_finite(const ImmModel& model, const ImmState& st) noexcept;

}  // namespace sim::control
