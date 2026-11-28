// SPDX-License-Identifier: MIT
// src/control/plan/plan_pd.hpp (sim_control, internal). MDL-PLN-PD-v1 EXACT (CH07 7.13.3): look detection
// probability from a per-dwell mean SNR, computed by INF-NUM-v1 N5 (EQ-03-035 - EQ-03-039) as the table of 7.13.3
// prescribes (k = 1 and NCI: EQ-03-036; BLAIR-OR k >= 2: EQ-03-038 with a D table per (k, eta)). EXACT is the item's
// only variant.
#pragma once

#include <cstdint>
#include <vector>

#include <pharos/track_view.hpp>

#include "control/tracker/tracker_config.hpp"
#include "core/num/pd_series.hpp"

namespace sim::control {

class PlanPd {
 public:
  explicit PlanPd(PdFluct fluct) : fluct_(fluct) {}

  // rbar: mean single-dwell SNR (linear), clamped to [kPdestSnrClampLo, kPdestSnrClampHi] (EQ-07-061 domain,
  // EQ-07-048); k dwells; eta: the look's threshold (eta for BLAIR-OR, eta_k for NCI). Pure: the D tables are a cache
  // of run constants.
  [[nodiscard]] num::PdResult pd(double rbar, int k, double eta, LookCombine comb) const;

  [[nodiscard]] PdFluct fluct() const noexcept { return fluct_; }

 private:
  const num::DTable* table(int k, double eta) const;
  PdFluct fluct_;
  mutable std::vector<num::DTable> tables_;
};

}  // namespace sim::control
