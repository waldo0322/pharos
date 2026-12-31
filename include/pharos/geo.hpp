// SPDX-License-Identifier: MIT
// include/pharos/geo.hpp (sim_api, public; plugin_api.hpp includes it): functions a plugin may call
// (CH04 4.4.6). Includes <utility>, pharos/types.hpp and pharos/geo_types.hpp only. Definitions are
// in src/core/geo/*.cpp (sim_base). Functions keep no state: the same inputs give the same bits.
// Checked domain violations throw sim::geo::DomainError with the indicated rule token. The plug-in host
// turns the exception into RunAbort{NUM}. run_one records the E-NUM stop directly.
// wrap_pi returns NaN for a nonfinite input.
#pragma once

#include <utility>

#include <pharos/geo_types.hpp>  // Site, GeoConfig, Rbe, Uvw, OffAxis, SphereCoords, Coverage
#include <pharos/types.hpp>      // Vec<N>, Mat<R,C> (CH02 2.4a)

namespace sim::geo {

double wrap_pi(double x);                                         // EQ-04-011 (INF-NUM-v1 N12)
double deg_to_rad(double x_deg);                                  // EQ-04-012
double rad_to_deg(double x_rad);                                  // EQ-04-012, display only
Vec<3> dir_enu(const Site&, double b_rad, double e_rad);          // EQ-04-008, alpha = b + alpha_f first
Rbe enu_to_rbe(const Site&, const Vec<3>& p_enu_m);               // EQ-04-009, GEO_R_MIN
Vec<3> rbe_to_enu(const Site&, const Rbe&);                       // EQ-04-010
Uvw enu_to_uvw(const Site&, const Vec<3>& p_enu_m);               // EQ-04-013, EQ-04-014, GEO_R_MIN
Uvw rbe_to_uvw(const Site&, double b_rad, double e_rad);          // EQ-04-015, experimental (4.1.6)
std::pair<double, double> uv_to_be(const Site&, double u, double v);  // EQ-04-016 (b, e), GEO_UV_EDGE; experimental
double off_normal_rad(const Uvw&);                                // EQ-04-017
double off_boresight_rad(const Vec<3>& d_t, const Vec<3>& d_b);   // EQ-04-018 gamma, d from dir_enu
OffAxis off_axis(const Site&, double b_t_rad, double e_t_rad,
                 double b_hat_rad, double e_hat_rad);             // EQ-04-018 delta_b, delta_e
Mat<3, 3> jac_rbe_wrt_enu(const Vec<3>& p_enu_m);                 // EQ-04-031, GEO_R_MIN, GEO_ZENITH
Mat<3, 3> jac_enu_wrt_rbe(const Site&, const Rbe&);               // EQ-04-032
double range_rate(const Vec<3>& p, const Vec<3>& v);              // EQ-04-033, GEO_R_MIN
Mat<2, 2> jac_be_wrt_uv(const Site&, double u, double v);         // EQ-04-035, GEO_UV_EDGE, GEO_ZENITH; experimental
SphereCoords enu_to_sphere(const Site&, const Vec<3>& p_enu_m);   // EQ-04-023
double horizon_angle_rad(double h_m, double radius_m);            // EQ-04-029, GEO_HORIZON_H if h_m < 0
bool los_visible(const GeoConfig&, const Vec<3>& p_enu_m);        // EQ-04-030, 4.3.3
bool fov_angle_inside(const GeoConfig&, double b_rad, double e_rad);       // EQ-04-036
std::pair<double, double> range_window_m(const GeoConfig&, double tau_e_s);  // EQ-04-037 (rmin, rmax), margin 0
Coverage coverage(const GeoConfig&, const Vec<3>& p_enu_m,
                  double tau_e_s, double margin_m);               // EQ-04-038, 4.5.3; r < 1 m -> (false, RangeWindow)

}  // namespace sim::geo
