// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/vec3.hpp (sim_world, internal to src/world/target/). 3-vector operations of the target models.
// Components are computed x, y, z in that order; a dot product is (a0 b0 + a1 b1) + a2 b2 (left to right), a norm is
// sqrt(dot(x, x)); scalar multiples and sums are per component (CH05 5.2.1, 5.1a.2). It differs from num's
// EQ-03-026 products (sums from 0.0) only in the sign of an exact zero. The geo unit's helpers
// (src/core/geo/detail.hpp) are private to src/core/geo/.

#include <cmath>

#include <pharos/types.hpp>

namespace sim::world::target::v3 {

inline Vec<3> make(double x, double y, double z) { return Vec<3>{{x, y, z}}; }
inline double dot(const Vec<3>& a, const Vec<3>& b) { return (a.v[0] * b.v[0] + a.v[1] * b.v[1]) + a.v[2] * b.v[2]; }
inline double norm(const Vec<3>& a) { return std::sqrt(dot(a, a)); }
inline Vec<3> cross(const Vec<3>& a, const Vec<3>& b) {
  return Vec<3>{{a.v[1] * b.v[2] - a.v[2] * b.v[1], a.v[2] * b.v[0] - a.v[0] * b.v[2], a.v[0] * b.v[1] - a.v[1] * b.v[0]}};
}
inline Vec<3> add(const Vec<3>& a, const Vec<3>& b) { return Vec<3>{{a.v[0] + b.v[0], a.v[1] + b.v[1], a.v[2] + b.v[2]}}; }
inline Vec<3> sub(const Vec<3>& a, const Vec<3>& b) { return Vec<3>{{a.v[0] - b.v[0], a.v[1] - b.v[1], a.v[2] - b.v[2]}}; }
inline Vec<3> scale(double s, const Vec<3>& a) { return Vec<3>{{s * a.v[0], s * a.v[1], s * a.v[2]}}; }
inline Vec<3> div(const Vec<3>& a, double s) { return Vec<3>{{a.v[0] / s, a.v[1] / s, a.v[2] / s}}; }
// (s1 a) + (s2 b)
inline Vec<3> lin2(double s1, const Vec<3>& a, double s2, const Vec<3>& b) {
  return Vec<3>{{s1 * a.v[0] + s2 * b.v[0], s1 * a.v[1] + s2 * b.v[1], s1 * a.v[2] + s2 * b.v[2]}};
}
// ((s1 a) + (s2 b)) + (s3 c)
inline Vec<3> lin3(double s1, const Vec<3>& a, double s2, const Vec<3>& b, double s3, const Vec<3>& c) {
  return Vec<3>{{(s1 * a.v[0] + s2 * b.v[0]) + s3 * c.v[0], (s1 * a.v[1] + s2 * b.v[1]) + s3 * c.v[1],
                 (s1 * a.v[2] + s2 * b.v[2]) + s3 * c.v[2]}};
}

// State y = (p, v) of the truth integration (CH05 5.1a.2).
inline Vec<6> pack(const Vec<3>& p, const Vec<3>& v) { return Vec<6>{{p.v[0], p.v[1], p.v[2], v.v[0], v.v[1], v.v[2]}}; }
inline Vec<3> pos(const Vec<6>& y) { return Vec<3>{{y.v[0], y.v[1], y.v[2]}}; }
inline Vec<3> vel(const Vec<6>& y) { return Vec<3>{{y.v[3], y.v[4], y.v[5]}}; }

}  // namespace sim::world::target::v3
