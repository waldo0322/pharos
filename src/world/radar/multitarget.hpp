// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/multitarget.hpp (sim_world). MDL-RAD-MULTITGT-v1 (CH06 6.6a): the sensor's target coverage test
// (EQ-06-034 precondition), the per-target contribution of a bin (EQ-06-029 - EQ-06-031 terms), the
// bin sums in TargetId order, the provenance mark (EQ-06-040) and the expected contribution power (EQ-06-077).

#include <cstdint>
#include <span>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "world/ids.hpp"
#include "world/radar/iq.hpp"
#include "world/radar/pattern.hpp"

namespace sim::world::radar {

// The coverage test of EXECUTE_DWELL (6.13.2, 6.13.3): angle FOV, receive window and line of sight of the target
// position for the commanded waveform, coverage(cfg, p, tau_e, 0) of CH04 EQ-04-038. The only coverage() call of the
// sensor; the waveform table is fixed (6.3), so the waveform number is enough.
[[nodiscard]] geo::Coverage sensor_target_coverage(const geo::GeoConfig& cfg, const Vec<3>& p_enu_m, int waveform_id);

struct Contribution {   // one target in one bin of one dwell
  TargetId n = 0;
  std::int32_t j = 0;   // bin number
  Cplx ass;             // alpha Sigma^2
  Cplx asde;            // alpha Sigma Delta_e
  Cplx asdb;            // alpha Sigma Delta_b
  AxisPoint xt{};       // truth axis factors (GAUSS-249)
  double range_m = 0.0; // truth range (SNR-GAUSS reference range)
  double mag = 0.0;     // |alpha Sigma^2| = std::fabs(G * cs * cd * S * S), the EQ-06-040 magnitude (phase-free)
};

struct BinSums {
  Cplx s;   // sum alpha Sigma^2 (TargetId ascending)
  Cplx de;  // sum alpha Sigma Delta_e
  Cplx db;  // sum alpha Sigma Delta_b
};
// Noise-free channel sums of the contributions of one bin (EQ-06-030, EQ-06-031 without noise), in the given order.
[[nodiscard]] BinSums bin_sums(std::span<const Contribution> c) noexcept;

// EQ-06-040 over one dwell's contributions of a bin: argmax of Contribution::mag, ties to the smaller TargetId. The
// magnitude is std::fabs(v) of v = G * cs * cd * S * S of 6.13.3 (phase-free, 6.6a).
// Precondition: c is not empty.
[[nodiscard]] TargetId provenance_dwell(std::span<const Contribution> c) noexcept;

// EQ-06-077: p_n = R-bar_n Sigma^4 c_s^2 c_d^2.
[[nodiscard]] double contrib_power(double rbar, double sigma, double cs, double cd) noexcept;

}  // namespace sim::world::radar
