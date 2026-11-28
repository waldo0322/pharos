// SPDX-License-Identifier: MIT
// src/control/tracker/measurement.hpp (sim_control, internal). MDL-TRK-MEAS-v1 (CH07 7.2): measurement function
// and Jacobian (EQ-07-001), measurement covariance (EQ-07-002), angle innovation folding (EQ-07-003), cue covariance
// (EQ-07-004) and the converted measurement of the least-squares initialisation (EQ-07-005).
#pragma once

#include <cstdint>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "core/linalg/linalg_var.hpp"
#include "core/messages.hpp"

namespace sim::control {

// Components of the measurement of an update (7.2.2): (r,B,E), (B,E) or (r) (domain_warn, range only).
enum class MeasComps : std::uint8_t { RBE = 0, BE = 1, R = 2 };

[[nodiscard]] constexpr int meas_dim(MeasComps c) noexcept { return c == MeasComps::RBE ? 3 : (c == MeasComps::BE ? 2 : 1); }

// One 3-D measurement (z, R) of a detection or a cue.
struct Meas3 {
  Vec<3> z;     // (r m, B rad, E rad), BE
  Mat<3, 3> r;  // EQ-07-002 or EQ-07-004
};

// The measurement of one update (EQ-07-028, 7.6.5): the chosen components of a 3-D measurement. An update uses one
// detection: a group of APPLY_UPDATE is one dwell, and GNN gives a track at most one detection of a dwell.
struct MeasEntry {
  MeasComps comps = MeasComps::RBE;
  Meas3 m{};
};

// EQ-07-002 in the order of 7.2.1: R00 = sr*sr, R11 = sb*sb, R22 = se*se, R12 = R21 = (rho*sb)*se, rest 0.
[[nodiscard]] Mat<3, 3> meas_cov(double sigma_r_m, double sigma_b_rad, double sigma_e_rad, double rho_be) noexcept;
[[nodiscard]] Meas3 detection_meas(const core::Detection& det) noexcept;

// EQ-07-004: diag(dr^2/12, sB^2/12, sE^2/12).
[[nodiscard]] Mat<3, 3> cue_cov(double dr_s_m, double s_b_rad, double s_e_rad) noexcept;

// EQ-07-001: z = g_BE(p) (CH04 EQ-04-009) and dg_BE/dp (CH04 EQ-04-031). Throws sim::geo::DomainError
// (GEO_R_MIN, GEO_ZENITH) outside the CH04 4.4.5 domain.
[[nodiscard]] Vec<3> h_rbe(const geo::Site& site, const Vec<3>& p_enu_m);
[[nodiscard]] Mat<3, 3> h_jac(const Vec<3>& p_enu_m);

// EQ-07-003: nu_B = wrap(B_meas - B_hat), nu_E = E_meas - E_hat, nu_r = r_meas - r_hat.
[[nodiscard]] Vec<3> innovation3(const Vec<3>& z, const Vec<3>& zhat) noexcept;

// z - h(x), H and R of the measurement of an update (EQ-07-028) for a state of dimension n (the mode dimension, chosen
// at run time) whose first three components are the ENU position: one row per component of the measurement, in the
// order (r, B, E). zhat and hp are g_BE and its Jacobian at that position.
struct UpdateTerms {
  linalg::VarVec nu;
  linalg::VarMat h;
  linalg::VarMat r;
};
[[nodiscard]] UpdateTerms update_terms(const MeasEntry& entry, const Vec<3>& zhat, const Mat<3, 3>& hp,
                                       int n_state) noexcept;

// EQ-07-005: y = g_BE^-1(z) (CH04 EQ-04-010) and C = J R J^T (J = CH04 EQ-04-032), computed as (J R) J^T.
struct Converted {
  Vec<3> y;
  Mat<3, 3> c;
};
[[nodiscard]] Converted convert_meas(const geo::Site& site, const Meas3& m) noexcept;

}  // namespace sim::control
