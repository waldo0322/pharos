// SPDX-License-Identifier: MIT
// src/control/plan/plan_pd.cpp (sim_control). MDL-PLN-PD-v1 EXACT through INF-NUM-v1 N5.
#include "control/plan/plan_pd.hpp"

#include <array>
#include <bit>
#include <span>
#include <utility>

#include "control/plan/expected_snr.hpp"

namespace sim::control {

const num::DTable* PlanPd::table(int k, double eta) const {
  for (const num::DTable& t : tables_)
    if (t.k == k && std::bit_cast<std::uint64_t>(t.eta) == std::bit_cast<std::uint64_t>(eta)) return &t;
  num::DTable t;
  if (num::build_d_table(k, eta, t) != num::Status::Ok) return nullptr;
  tables_.push_back(std::move(t));
  return &tables_.back();
}

num::PdResult PlanPd::pd(double rbar, int k, double eta, LookCombine comb) const {
  const double s = clamp_snr(rbar);
  // SW3 is the chi^2_4 scan model (m = 2), SW1 the chi^2_2 scan model (m = 1) (MDL-TGT-RCSFLUCT-v1 / CH03 3.10.5).
  const std::int64_t m = (fluct_ == PdFluct::SW3) ? 2 : 1;
  // k_max = 5 (CH06 MDL-RAD-DWELL-v1, radar.max_dwells_per_look in [1, 5]; TV-TRK-014 k = 1 - 5)
  if (k < 1 || k > 5) return {num::Status::OutOfDomain, 0.0, 0.0, 0};
  if (k == 1) return num::pd_nci(1, eta, num::Fluct::Scan, m, s);
  if (comb == LookCombine::NCI) {
    // X-bar of N5: the sum of the dwells' R-bar from 0.0 in ascending dwell order (CH03 EQ-03-036).
    std::array<double, 5> r{};
    for (int i = 0; i < k; ++i) r[static_cast<std::size_t>(i)] = s;
    return num::pd_nci_dwells(eta, num::Fluct::Scan, m, std::span<const double>(r.data(), static_cast<std::size_t>(k)));
  }
  const num::DTable* t = table(k, eta);
  if (t == nullptr) return {num::Status::OutOfDomain, 0.0, 0.0, 0};
  return num::pd_blairor_scan(*t, m, s);
}

}  // namespace sim::control
