// SPDX-License-Identifier: MIT
// src/core/geo/detail.hpp (sim_base, internal to src/core/geo/). The internal constants of CH04 and the
// 3-vector operations in the operation order of CH04 4.1.1. The derived WGS-84 constants (EQ-04-001) and
// K_d2r (EQ-04-012) are in core/constants.hpp.
// Code outside src/core/geo/ does not include this header (REQ-GEO-006).
#pragma once

#include <cmath>

#include <pharos/types.hpp>

#include "core/constants.hpp"

namespace sim::geo::detail {

// Internal constants (not configuration keys): MDL-GEO-FRAMES-v1 and MDL-GEO-FOV-v1 internal constant tables.
inline constexpr double kRMinM = sim::constants::R_MIN_M;  // geo.num.r_min_m (4.4.5), defined in core/constants.hpp
inline constexpr double kCosEMinLin = 1.0e-6;  // geo.num.cos_e_min_lin (rho >= 1e-6 r; also the w and sqrt(h2) bounds)
inline constexpr double kFovEpsRad = 1.0e-9;   // geo.fov.eps_rad (EQ-04-036)
// Domain bounds of the 4.4.5 table.
inline constexpr double kUvArgMin = 1.0e-12;   // EQ-04-016 domain: arg >= 1e-12, i.e. w >= 1e-6
inline constexpr double kBasisPoleMin = 1.0e-3;  // EQ-04-025 domain
inline constexpr double kLlaHMin = -1.0e5;     // EQ-04-003 domain
inline constexpr double kLlaHMax = 1.0e8;
// REFERENCE keys geo.fov.b_max_deg = geo.fov.eb_max_deg, whose allowed range is the one value 60.0 (MDL-GEO-FOV-v1).
inline constexpr double kFovMaxDeg = 60.0;

// (M v)_i = (M_i0 v_0 + M_i1 v_1) + M_i2 v_2   (CH04 4.1.1).
// SPEC-GAP: CH03 EQ-03-026 (INF-NUM-v1 N1, num's linalg::mul) starts every sum from 0.0, CH04 4.1.1
// does not; the two differ only in the sign of a zero result. CH04's form is used for all geo products.
inline Vec<3> mul(const Mat<3, 3>& m, const Vec<3>& x) noexcept {
  Vec<3> r{};
  for (int i = 0; i < 3; ++i) r.v[i] = (m.m[i][0] * x.v[0] + m.m[i][1] * x.v[1]) + m.m[i][2] * x.v[2];
  return r;
}

// (M^T v)_j = (M_0j v_0 + M_1j v_1) + M_2j v_2   (CH04 EQ-04-007)
inline Vec<3> mul_t(const Mat<3, 3>& m, const Vec<3>& x) noexcept {
  Vec<3> r{};
  for (int j = 0; j < 3; ++j) r.v[j] = (m.m[0][j] * x.v[0] + m.m[1][j] * x.v[1]) + m.m[2][j] * x.v[2];
  return r;
}

// (a0 b0 + a1 b1) + a2 b2
inline double dot(const Vec<3>& a, const Vec<3>& b) noexcept {
  return (a.v[0] * b.v[0] + a.v[1] * b.v[1]) + a.v[2] * b.v[2];
}

inline double norm(const Vec<3>& a) noexcept { return std::sqrt(dot(a, a)); }

// a x b = (a1 b2 - a2 b1, a2 b0 - a0 b2, a0 b1 - a1 b0)
inline Vec<3> cross(const Vec<3>& a, const Vec<3>& b) noexcept {
  return Vec<3>{{a.v[1] * b.v[2] - a.v[2] * b.v[1], a.v[2] * b.v[0] - a.v[0] * b.v[2],
                 a.v[0] * b.v[1] - a.v[1] * b.v[0]}};
}

}  // namespace sim::geo::detail
