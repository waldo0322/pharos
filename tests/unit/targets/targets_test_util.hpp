// SPDX-License-Identifier: MIT
// Helpers shared by the tests of the pilot unit "targets".
#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <pharos/geo.hpp>
#include <pharos/rng.hpp>

#include "core/constants.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/rng/key.hpp"
#include "world/target/aircraft_seg.hpp"

namespace tt {

using sim::Time;
using sim::Vec;
namespace tg = sim::world::target;

inline constexpr std::uint64_t kMv = 20261023;  // vv.seed.master M_V (CH14 14.7.6)

inline std::uint64_t bits(double x) { return std::bit_cast<std::uint64_t>(x); }
inline Vec<3> vec(double x, double y, double z) { return Vec<3>{{x, y, z}}; }
inline double norm3(const Vec<3>& a) { return std::sqrt((a.v[0] * a.v[0] + a.v[1] * a.v[1]) + a.v[2] * a.v[2]); }
inline double dist3(const Vec<3>& a, const Vec<3>& b) {
  return norm3(vec(a.v[0] - b.v[0], a.v[1] - b.v[1], a.v[2] - b.v[2]));
}
inline bool rel_close(double a, double b, double rel) { return std::fabs(a - b) <= rel * std::fabs(b); }

inline sim::geo::Site site_deg(double lat_deg, double lon_deg, double h_m, double face_az_deg = 0.0, double tilt_deg = 15.0) {
  using sim::geo::deg_to_rad;
  return sim::geo::make_site(sim::geo::Lla{deg_to_rad(lat_deg), deg_to_rad(lon_deg), h_m}, deg_to_rad(face_az_deg),
                             deg_to_rad(tilt_deg));
}

// Blair reproduction geometry (presets/blair96_geometry.toml, CH05 5.3.2): FLAT, LOS NONE, site height 0. The site
// latitude and longitude only matter for the ECEF view; 37 N 127 E is used.
inline sim::geo::GeoConfig blair_geo(double td_s = 0.002) {
  const sim::geo::Site s = site_deg(37.0, 127.0, 0.0);
  return sim::geo::make_geo_config(s, sim::geo::EarthVariant::Flat, sim::geo::LosVariant::None, 0.0, td_s);
}

// CH14 14.7.6 key of a non-engine test: (M_V, w = 0, 99, 1000 a + n, index), a = 5 (TGT).
inline sim::rng::Stream test_stream(std::uint64_t tst_number, std::uint64_t index) {
  return sim::rng::Stream(sim::rng::derive_key(kMv, 0, sim::rng::Purpose::Test, 5000 + tst_number, index));
}

// The data folder is in the build tree, whose path may hold non-ASCII characters; the macro is UTF-8 (/utf-8), so
// it is turned into a path through char8_t (the narrow-string constructors would use the ANSI code page).
inline std::filesystem::path data_path(const std::string& name) {
  const std::string dir = std::string(PILOT_TARGETS_DATA_DIR) + "/" + name;
  return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(dir.data()), dir.size()));
}

inline std::vector<std::pair<double, double>> read_xy_csv(const std::filesystem::path& file) {
  std::vector<std::pair<double, double>> out;
  std::ifstream in(file);
  std::string line;
  std::getline(in, line);  // header "x,y"
  while (std::getline(in, line)) {
    const std::size_t c = line.find(',');
    if (c == std::string::npos) continue;
    out.emplace_back(std::stod(line.substr(0, c)), std::stod(line.substr(c + 1)));
  }
  return out;
}

// Asymptotic Kolmogorov distribution: P(sqrt(n) D_n > lambda).
inline double kolmogorov_q(double lambda) {
  if (lambda < 0.2) return 1.0;
  double s = 0.0;
  for (int k = 1; k <= 100; ++k) {
    const double term = std::exp(-2.0 * k * k * lambda * lambda);
    s += (k % 2 == 1 ? 2.0 : -2.0) * term;
    if (term < 1e-18) break;
  }
  return std::min(1.0, std::max(0.0, s));
}

// One-sample KS p-value of x against the CDF F (sorts x).
inline double ks_pvalue(std::vector<double> x, const std::function<double(double)>& cdf) {
  std::sort(x.begin(), x.end());
  const double n = static_cast<double>(x.size());
  double d = 0.0;
  for (std::size_t i = 0; i < x.size(); ++i) {
    const double f = cdf(x[i]);
    d = std::max(d, std::max(static_cast<double>(i + 1) / n - f, f - static_cast<double>(i) / n));
  }
  return kolmogorov_q(std::sqrt(n) * d);
}

// ---------------------------------------------------------------------------------------------------------------
// Independent reference solution for FLAT aircraft (the role of INF-NUM-v1 N11 DOPRI-ORACLE in TV-TGT-003):
// EQ-05-015 in (x, y, z, v, chi, gamma) form, Dormand-Prince 5(4) with step control, restarted at every channel
// breakpoint. Shares no code with the RK4 grid, the Hermite interpolation or the Cartesian law EQ-05-009.
// ---------------------------------------------------------------------------------------------------------------

struct FlatRef {
  Vec<3> p, v, a;
};

class FlatOracle {
 public:
  FlatOracle(const tg::AircraftMotion& m, double rtol, double atol) : m_(m), rtol_(rtol), atol_(atol) {}

  // States at the sorted times ts_s (seconds from spawn, within [0, T]).
  std::vector<FlatRef> run(const std::vector<double>& ts_s, double T) const {
    std::vector<double> bps{0.0, T};
    for (const tg::Channel* c : {&m_.a_t, &m_.a_h, &m_.q})
      for (const tg::Breakpoint& b : *c) {
        const double t = static_cast<double>(b.t_us) / 1e6;
        if (t > 0.0 && t < T) bps.push_back(t);
      }
    std::sort(bps.begin(), bps.end());
    bps.erase(std::unique(bps.begin(), bps.end()), bps.end());
    const tg::AircraftInit& in = m_.init;
    double y[6] = {in.x0_m, in.y0_m, in.alt_m, in.speed_mps, in.course_rad, in.path_angle_rad};
    std::vector<FlatRef> out;
    std::size_t qi = 0;
    for (std::size_t j = 0; j + 1 < bps.size(); ++j) {
      double t = bps[j];
      const double te = bps[j + 1];
      double h = 0.01;
      while (qi < ts_s.size() && ts_s[qi] == t) out.push_back(state(t, y)), ++qi;
      while (t < te) {
        double stop = te;
        if (qi < ts_s.size() && ts_s[qi] < te) stop = ts_s[qi];
        h = std::min(h, stop - t);
        double yn[6];
        double err = step(t, y, h, yn);
        if (err > 1.0) {
          h *= std::max(0.2, 0.9 * std::pow(err, -0.2));
          continue;
        }
        const bool hit = (t + h >= stop);
        t = hit ? stop : t + h;
        std::copy(yn, yn + 6, y);
        while (qi < ts_s.size() && ts_s[qi] <= t) out.push_back(state(t, y)), ++qi;
        const double fac = (err == 0.0) ? 5.0 : std::min(5.0, std::max(0.2, 0.9 * std::pow(err, -0.2)));
        h *= fac;
      }
    }
    while (qi < ts_s.size()) out.push_back(state(T, y)), ++qi;
    return out;
  }

 private:
  double ch(const tg::Channel& c, double t) const {
    if (c.empty()) return 0.0;
    auto ts = [](const tg::Breakpoint& b) { return static_cast<double>(b.t_us) / 1e6; };
    if (t <= ts(c.front())) return c.front().value;
    if (t >= ts(c.back())) return c.back().value;
    std::size_t i = 0;
    while (ts(c[i + 1]) <= t) ++i;
    const double w = (t - ts(c[i])) / (ts(c[i + 1]) - ts(c[i]));
    return c[i].value + (c[i + 1].value - c[i].value) * w;
  }
  void rhs(double t, const double* s, double* d) const {
    const double at = ch(m_.a_t, t), ah = ch(m_.a_h, t), q = ch(m_.q, t);
    const double v = s[3], chi = s[4], g = s[5];
    d[0] = v * std::cos(g) * std::sin(chi);
    d[1] = v * std::cos(g) * std::cos(chi);
    d[2] = v * std::sin(g);
    d[3] = at;
    d[4] = ah / (v * std::cos(g));
    d[5] = q;
  }
  FlatRef state(double t, const double* s) const {
    const double at = ch(m_.a_t, t), ah = ch(m_.a_h, t), q = ch(m_.q, t);
    const double v = s[3], chi = s[4], g = s[5];
    const Vec<3> uv = vec(std::cos(g) * std::sin(chi), std::cos(g) * std::cos(chi), std::sin(g));
    const Vec<3> uh = vec(std::cos(chi), -std::sin(chi), 0.0);
    const Vec<3> un = vec(-std::sin(g) * std::sin(chi), -std::sin(g) * std::cos(chi), std::cos(g));
    FlatRef r;
    r.p = vec(s[0], s[1], s[2]);
    r.v = vec(v * uv.v[0], v * uv.v[1], v * uv.v[2]);
    for (int i = 0; i < 3; ++i) r.a.v[i] = at * uv.v[i] + ah * uh.v[i] + v * q * un.v[i];
    return r;
  }
  // One Dormand-Prince 5(4) step; returns the scaled error norm.
  double step(double t, const double* y, double h, double* yn) const {
    static constexpr double c2 = 1.0 / 5, c3 = 3.0 / 10, c4 = 4.0 / 5, c5 = 8.0 / 9;
    static constexpr double a21 = 1.0 / 5;
    static constexpr double a31 = 3.0 / 40, a32 = 9.0 / 40;
    static constexpr double a41 = 44.0 / 45, a42 = -56.0 / 15, a43 = 32.0 / 9;
    static constexpr double a51 = 19372.0 / 6561, a52 = -25360.0 / 2187, a53 = 64448.0 / 6561, a54 = -212.0 / 729;
    static constexpr double a61 = 9017.0 / 3168, a62 = -355.0 / 33, a63 = 46732.0 / 5247, a64 = 49.0 / 176,
                            a65 = -5103.0 / 18656;
    static constexpr double b1 = 35.0 / 384, b3 = 500.0 / 1113, b4 = 125.0 / 192, b5 = -2187.0 / 6784, b6 = 11.0 / 84;
    static constexpr double e1 = 71.0 / 57600, e3 = -71.0 / 16695, e4 = 71.0 / 1920, e5 = -17253.0 / 339200,
                            e6 = 22.0 / 525, e7 = -1.0 / 40;
    double k1[6], k2[6], k3[6], k4[6], k5[6], k6[6], k7[6], tmp[6];
    rhs(t, y, k1);
    for (int i = 0; i < 6; ++i) tmp[i] = y[i] + h * a21 * k1[i];
    rhs(t + c2 * h, tmp, k2);
    for (int i = 0; i < 6; ++i) tmp[i] = y[i] + h * (a31 * k1[i] + a32 * k2[i]);
    rhs(t + c3 * h, tmp, k3);
    for (int i = 0; i < 6; ++i) tmp[i] = y[i] + h * (a41 * k1[i] + a42 * k2[i] + a43 * k3[i]);
    rhs(t + c4 * h, tmp, k4);
    for (int i = 0; i < 6; ++i) tmp[i] = y[i] + h * (a51 * k1[i] + a52 * k2[i] + a53 * k3[i] + a54 * k4[i]);
    rhs(t + c5 * h, tmp, k5);
    for (int i = 0; i < 6; ++i) tmp[i] = y[i] + h * (a61 * k1[i] + a62 * k2[i] + a63 * k3[i] + a64 * k4[i] + a65 * k5[i]);
    rhs(t + h, tmp, k6);
    for (int i = 0; i < 6; ++i) yn[i] = y[i] + h * (b1 * k1[i] + b3 * k3[i] + b4 * k4[i] + b5 * k5[i] + b6 * k6[i]);
    rhs(t + h, yn, k7);
    double e = 0.0;
    for (int i = 0; i < 6; ++i) {
      const double ei = h * (e1 * k1[i] + e3 * k3[i] + e4 * k4[i] + e5 * k5[i] + e6 * k6[i] + e7 * k7[i]);
      const double sc = atol_ + rtol_ * std::max(std::fabs(y[i]), std::fabs(yn[i]));
      e += (ei / sc) * (ei / sc);
    }
    return std::sqrt(e / 6.0);
  }

  tg::AircraftMotion m_;
  double rtol_, atol_;
};

}  // namespace tt
