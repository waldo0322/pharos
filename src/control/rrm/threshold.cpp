// SPDX-License-Identifier: MIT
// src/control/rrm/threshold.cpp (sim_control). EQ-08-028 (CH06 EQ-06-043, EQ-06-044, EQ-06-061) through INF-NUM-v1 N4.
#include "control/rrm/threshold.hpp"

#include <cmath>
#include <limits>

#include "core/errors.hpp"
#include "core/failure.hpp"
#include "core/num/gammainv.hpp"

namespace sim::control::rrm {

ThresholdTable::ThresholdTable(double pfa, LookCombine combine, int k_max) : pfa_(pfa), k_max_(k_max) {
  if (!(pfa >= 1e-12 && pfa <= 1e-2) || k_max < 1 || k_max > static_cast<int>(core::kMaxLookDwells)) {
    core::abort_run_from(core::Source::DISPATCHER, core::ErrorClass::RES, kNoTime, "INTERNAL",
                         "threshold table: pfa {} or k_max {} not validated", pfa, k_max);
  }
  for (int k = 1; k <= k_max; ++k) {
    double eta = -std::log(pfa);   // BLAIR-OR: every dwell decision against Pfa (EQ-06-061)
    if (combine == LookCombine::NCI) {
      const num::EtaResult r = num::q_inverse(k, pfa);  // eta_k = Q^-1(k, Pfa), N4
      core::require_ok(r.status, "eta_k q_inverse", kNoTime, core::Source::DISPATCHER);
      eta = r.eta;
    }
    eta_[static_cast<std::size_t>(k)] = eta;
  }
}

double ThresholdTable::threshold(JobKind kind, int k) const {
  if (kind == JobKind::SEARCH) {
    core::abort_run_from(core::Source::DISPATCHER, core::ErrorClass::RES, kNoTime, "INTERNAL",
                         "threshold of a search look, which makes no dwell command");
  }
  if (k < 1 || k > k_max_) {
    core::abort_run_from(core::Source::DISPATCHER, core::ErrorClass::RES, kNoTime, "INTERNAL",
                         "threshold for k = {} outside 1 .. {}", k, k_max_);
  }
  return eta_[static_cast<std::size_t>(k)];
}

double ThresholdTable::track_threshold(int k) const noexcept {
  if (k < 1 || k > k_max_) return std::numeric_limits<double>::quiet_NaN();
  return eta_[static_cast<std::size_t>(k)];
}

double ThresholdTable::track_pfa(int k) const noexcept {
  if (k < 1 || k > k_max_) return std::numeric_limits<double>::quiet_NaN();
  return pfa_;
}

}  // namespace sim::control::rrm
