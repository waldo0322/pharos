// SPDX-License-Identifier: MIT
// Helpers shared by the geo unit tests.
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>
#include <string_view>

#include <pharos/geo.hpp>

#include "core/geo/errors.hpp"
#include "core/geo/geo_internal.hpp"

namespace geotest {

inline std::uint64_t bits(double x) { return std::bit_cast<std::uint64_t>(x); }

inline double d2r(double deg) { return sim::geo::deg_to_rad(deg); }  // EQ-04-012, as the TV inputs (4.7.2)
inline double r2d(double rad) { return sim::geo::rad_to_deg(rad); }

inline sim::Vec<3> vec(double x, double y, double z) { return sim::Vec<3>{{x, y, z}}; }

// Site from deg inputs, as the run assembler does (EQ-04-012 once, then make_site).
inline sim::geo::Site site_deg(double lat_deg, double lon_deg, double h_m, double face_az_deg = 0.0,
                               double tilt_deg = 15.0) {
  return sim::geo::make_site(sim::geo::Lla{d2r(lat_deg), d2r(lon_deg), h_m}, d2r(face_az_deg), d2r(tilt_deg));
}

// |a - b| <= tol * |b| (element-wise relative difference to a table value); b = 0 needs a == 0.
inline bool rel_close(double a, double b, double tol) {
  if (b == 0.0) return a == 0.0;
  return std::fabs(a - b) <= tol * std::fabs(b);
}

inline bool abs_close(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

// Runs f and returns the rule of the DomainError it throws, or "" when it throws nothing.
template <class F>
std::string_view domain_rule(F&& f) {
  try {
    f();
  } catch (const sim::geo::DomainError& e) {
    return e.rule;
  }
  return "";
}

}  // namespace geotest
