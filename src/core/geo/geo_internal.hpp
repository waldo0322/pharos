// SPDX-License-Identifier: MIT
// src/core/geo/geo_internal.hpp (sim_base): includes pharos/geo.hpp; functions for the world model,
// scenario checks, run assembly and tests (CH04 4.4.6). Not part of the plugin API. The rule token of
// DomainError is in the comment.
#pragma once

#include <utility>

#include <pharos/geo.hpp>  // the types of pharos/geo_types.hpp and the functions a plugin may call

namespace sim::geo {

std::pair<double, double> curvature_radii(double lat_rad);                 // EQ-04-002 (M, N)
Site make_site(const Lla& lla, double face_az_rad, double tilt_rad);       // EQ-04-003, 005, 013, 021; rad inputs (EQ-04-012); GEO_LLA_HEIGHT
Vec<3> lla_to_ecef(const Lla&);                                            // EQ-04-003, GEO_LLA_HEIGHT
Lla ecef_to_lla(const Vec<3>& p_ecef_m);                                   // EQ-04-004 (INF-NUM-v1 N8), GEO_ECEF_CORE
Vec<3> ecef_to_enu(const Site&, const Vec<3>& p_ecef_m);                   // EQ-04-006
Vec<3> enu_to_ecef(const Site&, const Vec<3>& p_enu_m);                    // EQ-04-007
Vec<3> rot_ecef_to_enu(const Site&, const Vec<3>& v);                      // EQ-04-006 (velocity, acceleration)
Vec<3> rot_enu_to_ecef(const Site&, const Vec<3>& v);                      // EQ-04-007 (velocity, acceleration)
Vec<3> sphere_center_ecef(const Site&);                                    // EQ-04-022 c_G^ECEF = P0 - R_G * n_s
Vec<3> sphere_to_enu(const Site&, double s_m, double az_rad, double h_m);  // EQ-04-024
Mat<3, 3> local_basis(const Site&, const Vec<3>& u_hat);                   // EQ-04-025, rows e,n,u in ENU, GEO_BASIS_POLE
GeoConfig make_geo_config(const Site&, EarthVariant, LosVariant, double dndh_perm,
                          double td_s);  // EQ-04-028 k_eff, EQ-04-036 limits; td_s = dwell length of the window
const char* coverage_reason_token(CoverageReason) noexcept;  // record token of 4.5.3: NONE, FOV_ANGLE,
                                                             // RANGE_WINDOW, EARTH_BLOCK; "" outside the enumeration

}  // namespace sim::geo
