// SPDX-License-Identifier: MIT
// include/pharos/geo_types.hpp (sim_api, public, declarations only). Data types of the coordinate,
// earth and geometry functions of CH04 4.4.6. Angles are rad, lengths m, times s.
#pragma once

#include <cstdint>

#include <pharos/types.hpp>  // Vec<N>, Mat<R,C> (CH02 2.4a)

namespace sim::geo {

struct Lla {  // geodetic latitude, longitude (rad), ellipsoid height (m) (EQ-04-003)
  double lat_rad;
  double lon_rad;
  double h_m;
};

struct Rbe {  // slant range (m), bearing from the face-normal azimuth, elevation (rad) (EQ-04-009)
  double range_m;
  double b_rad;
  double e_rad;
};

struct Uvw {  // direction cosines on the FACE axes: right, up, normal (EQ-04-014; experimental UV group)
  double u;
  double v;
  double w;
};

struct Site {  // built once at run start by make_site from the MDL-GEO-FRAMES-v1 keys
  Lla lla;             // phase-center geodetic coordinates (phi_s, lambda_s, h_s)
  Vec<3> p_ecef_m;     // P_s (EQ-04-003 at height h_s)
  Mat<3, 3> r_en;      // R_EN, ECEF -> ENU (EQ-04-005); rows east, north, up in ECEF
  Mat<3, 3> r_fe;      // R_FE, ENU -> FACE (EQ-04-013); rows x_f, y_f, z_f in ENU
  double face_az_rad;  // alpha_f
  double tilt_rad;     // e_b
  double rg_m;         // R_G (EQ-04-021); computed for FLAT too but not used there
};

enum class EarthVariant : std::uint8_t { CurvedSphere = 0, Flat = 1 };                // CURVED-SPHERE, FLAT
enum class LosVariant : std::uint8_t { Spherical = 0, EffectiveEarth = 1, None = 2 };  // SPHERICAL, EFFECTIVE-EARTH, NONE
enum class CoverageReason : std::uint8_t { None = 0, FovAngle = 1, RangeWindow = 2, EarthBlock = 3 };
// tokens NONE, FOV_ANGLE, RANGE_WINDOW, EARTH_BLOCK; codes = CH12 cov_reason, out_reason;
// CH12 gate_reason codes differ: map by token name, never by integer value

struct OffAxis {  // EQ-04-018 delta terms
  double d_b_rad;
  double d_e_rad;
};

struct GeoConfig {  // built once at run start by make_geo_config; checked against REQ-GEO-010, REQ-GEO-011
  Site site;
  EarthVariant earth;
  LosVariant los;
  double k_eff;       // EQ-04-028 (1.0 when los != EffectiveEarth); the only source of k_e
  double b_max_rad;   // EQ-04-036 (60 deg fixed)
  double eb_max_rad;  // EQ-04-036 (60 deg fixed)
  double eps_rad;     // EQ-04-036 (1e-9 rad)
  double td_s;        // dwell length of the receive window (EQ-04-037), s: the longest one of the run (EQ-06-092)
};

struct SphereCoords {  // EQ-04-023
  double h_g_m;
  double psi_rad;
  Vec<3> u_hat;
};

struct Coverage {  // EQ-04-038, 4.5.3
  bool inside;
  CoverageReason reason;
};

}  // namespace sim::geo
