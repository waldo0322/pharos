// SPDX-License-Identifier: MIT
// src/control/trackmgmt/pd_estimator.hpp (sim_control, internal). MDL-TRK-PDEST-v1 (CH07 7.9): look samples
// (7.9.2), detection-statistic distributions (EQ-07-049, EQ-07-050), the censored likelihood and its profile lower
// bound (CMLE-LB, EQ-07-051 - EQ-07-053), the window and freeze rules, MEDIAN5 (EQ-07-054) and DESIGN.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "control/plan/plan_pd.hpp"
#include "control/tracker/tracker_config.hpp"
#include "core/num/status.hpp"

namespace sim::control {

// The 7.9.4 sample, plus g (EQ-07-048 at the sample's waveform, range and angles).
// SPEC-GAP: the 7.9.4 struct has no g field; g depends only on the sample fields and run constants, so it is
// computed once when the sample is made and kept with it.
struct PdEstSample {
  int waveform = 0;
  double r_hat_m = 0.0;
  double b_hat_rad = 0.0;
  double e_hat_rad = 0.0;
  int k_stat = 1;
  double eta_stat = 0.0;
  bool det = false;
  double y = 0.0;     // NaN for a miss sample
  Time t_start_us = 0;
  double g = 1.0;
  std::int64_t look_no = 0;  // bookkeeping only (own look number), not used by the estimator
};

// RingBuffer<PdEstSample> of 7.9.4: the newest `capacity` samples in time order; a push into a full buffer drops the
// oldest sample, which is the "drop the oldest down to N_w" rule of 7.9.4.
class SampleWindow {
 public:
  void reset(std::size_t capacity);   // empty, with room for `capacity` samples (allocates)
  [[nodiscard]] std::size_t capacity() const noexcept { return buf_.size(); }
  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
  [[nodiscard]] const PdEstSample& operator[](std::size_t i) const noexcept {   // 0 = oldest
    return buf_[(head_ + i) % buf_.size()];
  }
  [[nodiscard]] const PdEstSample& back() const noexcept { return (*this)[size_ - 1]; }
  void push_back(const PdEstSample& s) noexcept;   // capacity() > 0

 private:
  std::vector<PdEstSample> buf_;
  std::size_t head_ = 0;
  std::size_t size_ = 0;
};

struct PdEstState {
  SampleWindow window;                  // capacity track_mgmt.pdest.window; samples before the current miss run
  std::vector<PdEstSample> miss_run;    // current consecutive-miss run
  double u_hat_db = 0.0;
  double u_lb_db = 0.0;
  bool valid = false;
};

// ln f(z) and F(z) of the decision statistic with k_stat dwells (EQ-07-049 for k_stat = 1, EQ-07-050 otherwise).
// ok is false when the value is not finite or a series hit its 5000-term limit (W-PDEST rule of 7.9.4).
struct StatValue {
  bool ok;
  double value;
};
// work holds the log terms of the EQ-07-050 mixture series; its capacity is reused.
[[nodiscard]] StatValue stat_ln_pdf(double z, double rbar, int k_stat, PdFluct fluct, std::vector<double>& work) noexcept;
[[nodiscard]] StatValue stat_cdf(double z, double rbar, int k_stat, PdFluct fluct) noexcept;

struct PdEstFit {
  bool computed = false;   // false: the previous (u_hat, u_LB) were kept
  bool numbound = false;   // W-NUMBOUND (N6 limit or u_LB = u_lo end point)
  bool nonfinite = false;  // W-PDEST
  double u_hat_db = 0.0;
  double u_lb_db = 0.0;
  std::int64_t iterations = 0;  // f evaluations of fmin plus bisection midpoints
};

struct PdHat {
  num::Status status;  // OutOfDomain: no estimate (empty window); otherwise the status of MDL-PLN-PD-v1
  double pd;
};

class PdEstimator {
 public:
  PdEstimator(const TrackerConfig& cfg, const PlanPd& plan);

  // EQ-07-051 over the window (time order); NaN if any term is not finite.
  [[nodiscard]] double log_lik(const SampleWindow& w, double u_db) const;

  // EQ-07-052 by N6 (fmin, end-point comparison, real bisection) with the 7.9.4 rules; prev is the current state.
  [[nodiscard]] PdEstFit fit(const SampleWindow& w, const PdEstState& prev) const;

  // Window and freeze rules of 7.9.4. A hit look moves the miss run into the window, adds its sample, trims to N_w
  // and re-estimates; a miss look adds its sample to the miss run. Returns the fit when one was made.
  PdEstFit insert(PdEstState& st, const PdEstSample& s, bool hit) const;
  // Opportunistic detection (7.6.6): moves the miss run into the window, trims and re-estimates.
  PdEstFit end_miss_run(PdEstState& st) const;

  // True when pd_hat has a value: CMLE-LB an estimate and a non-empty window, MEDIAN5 a sample, DESIGN always.
  [[nodiscard]] bool has_estimate(const PdEstState& st) const noexcept;
  // EQ-07-053 with the variant's reference SNR (CMLE-LB: u_LB; MEDIAN5: EQ-07-054; DESIGN: pd_design), capped at
  // P_cap: the P_D of the existence update and of TrackView.pd_hat.
  [[nodiscard]] PdHat pd_hat(const PdEstState& st, double g_next, int k, double eta, LookCombine comb) const;
  // MDL-PLN-PD-v1 at 10^(u/10) g_next with u = u_hat (use_mle) or u_LB, not capped: plan_pd (7.13.3).
  [[nodiscard]] PdHat pd_plan(const PdEstState& st, double g_next, int k, double eta, LookCombine comb,
                              bool use_mle) const;

  // MEDIAN5 reference SNR (EQ-07-054) over the last N_m samples (window, then miss run); NaN if there is none.
  [[nodiscard]] double median5_ref(const PdEstState& st) const noexcept;

 private:
  void prepare(PdEstState& st) const;
  PdEstFit refit(PdEstState& st) const;
  const TrackerConfig& cfg_;
  const PlanPd& plan_;
  mutable std::vector<double> mix_terms_;   // stat_ln_pdf work storage
};

}  // namespace sim::control
