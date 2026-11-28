// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/range_gate.hpp (sim_world). MDL-RAD-RANGE-v1 (CH06 6.6): gate test (EQ-06-034), bin number and
// range (EQ-06-035 - EQ-06-037), gate bin set and bin position (EQ-06-038), and the SNR-GAUSS standard deviations
// (EQ-06-079, EQ-06-080, 6.6.1).

#include <cstdint>

#include "world/radar/radar_params.hpp"

namespace sim::world::radar {

// rd[x] = sign(x) floor(|x| + 1/2) = std::llround (EQ-06-036). |x| must be < 2^31 - 1/2.
[[nodiscard]] std::int32_t rd(double x) noexcept;

struct GateBins {  // the bin set J = {j_min, ..., j_max} of EQ-06-038
  std::int32_t j_min;
  std::int32_t j_max;
  [[nodiscard]] std::int32_t count() const noexcept { return j_max - j_min + 1; }
  [[nodiscard]] std::int32_t pos(std::int32_t j) const noexcept { return j - j_min; }  // b of EQ-06-038
  [[nodiscard]] bool contains(std::int32_t j) const noexcept { return j >= j_min && j <= j_max; }
};

// Status of a bin computation: |argument / Delta r| >= 2^31 - 1/2 is E-NUM (6.6.2 domain, see range_gate.cpp).
struct GateBinsResult {
  bool ok;
  GateBins bins;
};
[[nodiscard]] GateBinsResult gate_bins(RangeVariant v, double r_hat_m, double h_g_m, double dr_m) noexcept;

struct BinAssign {
  bool ok;       // false: E-NUM (|rtilde / dr| or |R / dr| >= 2^31 - 1/2)
  bool in_gate;  // GATE-RELATIVE, SNR-GAUSS: |R - r_hat| <= h_g (EQ-06-034); ABS-GRID: rd[R/dr] in J (EQ-06-038)
  std::int32_t j;  // bin number (EQ-06-035 or EQ-06-037), valid when in_gate
};
[[nodiscard]] BinAssign assign_bin(RangeVariant v, double range_m, double r_hat_m, double h_g_m, double dr_m,
                                   const GateBins& bins) noexcept;

// r of bin j: r_hat + j dr (GATE-RELATIVE, SNR-GAUSS bin centre, EQ-06-035) or j dr (ABS-GRID, EQ-06-037).
[[nodiscard]] double bin_range_m(RangeVariant v, std::int32_t j, double r_hat_m, double dr_m) noexcept;

// EQ-06-079: sigma_RN(x) = dr min(k_R / sqrt(2x), 1/sqrt(12)) for x > 0, dr / sqrt(12) otherwise.
[[nodiscard]] double sigma_rn_m(double x, double dr_m, double k_r) noexcept;
// EQ-06-080: sigma_r(x) = sqrt(sigma_RN(x)^2 + (f_F dr)^2).
[[nodiscard]] double sigma_r_m(double x, double dr_m, double k_r, double f_f) noexcept;

}  // namespace sim::world::radar
