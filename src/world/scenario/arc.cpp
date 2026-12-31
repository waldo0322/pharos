// SPDX-License-Identifier: MIT
// src/world/scenario/arc.cpp (sim_world). See arc.hpp. Every operation follows Algorithm 10.3 as written.
#include "world/scenario/arc.hpp"

#include <cmath>

#include "core/constants.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/time.hpp"
#include "world/target/findings.hpp"

namespace sim::world::scenario {
namespace {

constexpr double kD2r = constants::K_D2R;  // K_d2r (EQ-04-012)

using V3 = Vec<3>;

// Algorithm 10.3: cross(a, b) = (a2 b3 - a3 b2, a3 b1 - a1 b3, a1 b2 - a2 b1); dot = (a1 b1 + a2 b2) + a3 b3.
V3 cross(const V3& a, const V3& b) {
  return V3{{a.v[1] * b.v[2] - a.v[2] * b.v[1], a.v[2] * b.v[0] - a.v[0] * b.v[2], a.v[0] * b.v[1] - a.v[1] * b.v[0]}};
}
double dot(const V3& a, const V3& b) { return (a.v[0] * b.v[0] + a.v[1] * b.v[1]) + a.v[2] * b.v[2]; }
double norm(const V3& a) { return std::sqrt((a.v[0] * a.v[0] + a.v[1] * a.v[1]) + a.v[2] * a.v[2]); }
V3 div(const V3& a, double x) { return V3{{a.v[0] / x, a.v[1] / x, a.v[2] / x}}; }

bool angle_allowed(double deg) {
  return deg >= 360.0 && deg <= 3600.0 && std::fmod(deg, 360.0) == 0.0;  // {360, 720, ..., 3600}
}

}  // namespace

double fold_0_360(double x_deg) {
  if (x_deg >= 360.0) x_deg = x_deg - 360.0;
  if (x_deg < 0.0) x_deg = x_deg + 360.0;
  // A negative x within half an ulp of 360 below zero rounds to 360.0 when 360 is added; it is written 0.0 (10.4.1,
  // Algorithm 10.3).
  if (x_deg == 360.0) x_deg = 0.0;
  return x_deg;
}

ArcExpansion expand_arc(const ArcSpec& arc, const geo::Site& site, geo::EarthVariant earth, double alpha_f_deg,
                        const target::AircraftModelParams& prm, Time life_us) {
  ArcExpansion out;
  const auto fail = [&out](const target::Msg& m) { out.errors.push_back(m.str()); };
  const double d = arc.ccw ? -1.0 : 1.0;
  const double h_a = arc.alt_m;
  const double h_s = site.lla.h_m;
  const double rg = site.rg_m;
  const double r_a = arc.slant_range_m;
  const double v_a = arc.speed_mps;
  if (!(r_a > std::fabs(h_a - h_s))) {
    fail(target::Msg() << "arc.slant_range_m = " << r_a << " is not above |arc.alt_m - site.height_m| = "
                       << std::fabs(h_a - h_s));
    return out;
  }
  double rho_a = 0.0;
  const bool flat = earth == geo::EarthVariant::Flat;
  if (flat) {
    const double dh = h_a - h_s;
    out.s_a_m = std::sqrt(r_a * r_a - dh * dh);
    rho_a = out.s_a_m;
    out.a_arc_mps2 = d * ((v_a * v_a) / out.s_a_m);
  } else {
    const double a = rg + h_a;
    const double b = rg + h_s;
    const double c = ((a * a + b * b) - r_a * r_a) / ((2.0 * a) * b);
    if (!(c > -1.0 && c < 1.0)) {
      fail(target::Msg() << "cos psi_a = " << c << " of the arc is outside (-1, 1) (EQ-10-008)");
      return out;
    }
    out.psi_rad = std::acos(c);
    out.s_a_m = rg * out.psi_rad;
    rho_a = a * std::sin(out.psi_rad);
    out.a_arc_mps2 = d * (((v_a * v_a) * std::cos(out.psi_rad)) / rho_a);
  }
  const std::int64_t rise = prm.rise_us;  // tau_r^us, tau_f^us (int64 locals: CH14 14.2.4 rule S1 covers Time names)
  const std::int64_t fall = prm.fall_us;
  const double ramps = sim::to_seconds(rise + fall) / 2.0;  // integer sum, one division (EQ-03-003)

  std::int64_t sum_d = 0;
  std::int64_t prev_end = -1;  // t_off,j-1 + tau_f
  bool skipped = false;        // a turn has no usable values: its elements of the two lists are placeholders
  for (std::size_t j = 0; j < arc.turns.size(); ++j) {
    const ArcTurn& tn = arc.turns[j];
    const auto skip = [&] {
      out.t_off_us.push_back(tn.t_on_us);
      out.a_pl_mps2.push_back(0.0);
      skipped = true;
    };
    if (tn.has_n_g == tn.has_a_pl) {
      fail(target::Msg() << "turn " << j << " must give exactly one of n_g and a_pl_mps2");
      skip();
      continue;
    }
    // The fields of the turn, each checked before its value is used.
    const std::size_t errors_before = out.errors.size();
    double a_pl = tn.a_pl_mps2;
    if (const char* why = tn.has_n_g ? target::ng_fault(prm.variant, tn.n_g) : nullptr) {
      fail(target::Msg() << "turn " << j << ": n_g = " << tn.n_g << " is " << why);
    } else {
      if (tn.has_n_g) a_pl = target::ng_accel(prm.variant, tn.n_g);
      if (!(a_pl > 0.0)) fail(target::Msg() << "turn " << j << ": plateau acceleration " << a_pl << " is not positive");
      if (a_pl > prm.lat_limit_mps2)
        fail(target::Msg() << "turn " << j << ": plateau acceleration " << a_pl
                           << " m/s2 exceeds target_model.aircraft.lat_limit_mps2 = " << prm.lat_limit_mps2);
    }
    if (tn.t_on_us < 0) fail(target::Msg() << "turn " << j << ": t_on_us = " << tn.t_on_us << " is negative");
    if (!angle_allowed(tn.angle_deg))
      fail(target::Msg() << "turn " << j << ": angle_deg = " << tn.angle_deg << " is not one of 360, 720, ..., 3600");
    if (out.errors.size() > errors_before) {
      skip();
      continue;
    }
    const double sigma = tn.away ? -d : d;
    const double theta = tn.angle_deg * kD2r;
    const double p_s = (theta * v_a - (sigma * out.a_arc_mps2 + a_pl) * ramps) / a_pl;
    const double p_us = std::round(p_s * 1e6);
    if (!(p_us > 0.0)) {
      fail(target::Msg() << "turn " << j << ": plateau length P = " << p_us << " us is not positive");
      skip();
      continue;
    }
    const TimeConv p = sim::to_us(p_s);
    if (!p.ok) {
      fail(target::Msg() << "turn " << j << ": plateau length P = " << p_us << " us" << target::kOutsideTimeRange);
      skip();
      continue;
    }
    const std::int64_t t_on = tn.t_on_us;
    const std::int64_t t_off = core::time_add(core::time_add(t_on, rise), p.t_us);
    const std::int64_t end = core::time_add(t_off, fall);
    if (end == core::kTimeOverflow) {
      fail(target::Msg() << "turn " << j << ": t_on_us = " << t_on << " plus the turn duration"
                         << target::kOutsideTimeRange);
      skip();
      continue;
    }
    if (prev_end >= 0 && t_on < prev_end)
      fail(target::Msg() << "turn " << j << ": t_on_us = " << t_on << " is before the end " << prev_end
                         << " us of the previous turn");
    out.t_off_us.push_back(t_off);
    out.a_pl_mps2.push_back(a_pl);
    sum_d = core::time_add(sum_d, end - t_on);  // overflows only for turns that overlap, an error above
    prev_end = end;
  }
  if (prev_end >= 0 && prev_end > life_us)
    fail(target::Msg() << "the last turn ends at " << prev_end << " us, after the target life " << life_us << " us");
  if (skipped || sum_d == core::kTimeOverflow) return out;  // the arc below needs the total duration of the turns

  out.lambda_rad = (v_a * sim::to_seconds(life_us - sum_d)) / rho_a;
  if (!(std::fabs(arc.center_bearing_deg) + out.lambda_rad / (2.0 * kD2r) <= 60.0))
    fail(target::Msg() << "|arc.center_bearing_deg| + Lambda_a / 2 = "
                       << std::fabs(arc.center_bearing_deg) + out.lambda_rad / (2.0 * kD2r)
                       << " deg exceeds the bearing field of view 60 deg");
  out.a0_rad = (alpha_f_deg + arc.center_bearing_deg) * kD2r - d * (out.lambda_rad / 2.0);
  out.x0_m = out.s_a_m * std::sin(out.a0_rad);
  out.y0_m = out.s_a_m * std::cos(out.a0_rad);
  const double s = std::sqrt(out.x0_m * out.x0_m + out.y0_m * out.y0_m);
  const double az = std::atan2(out.x0_m, out.y0_m);
  double chi0 = 0.0;
  if (flat) {
    chi0 = out.a0_rad + d * (constants::PI / 2.0);
  } else {
    const double psi0 = s / rg;
    const V3 p0 = geo::sphere_to_enu(site, s, az, h_a);  // EQ-04-024, h = h_a
    const V3 q{{p0.v[0], p0.v[1], p0.v[2] + (rg + h_s)}};
    const V3 u0 = div(q, norm(q));  // EQ-04-023 order
    const V3 k{{0.0, std::cos(site.lla.lat_rad), std::sin(site.lla.lat_rad)}};
    const V3 ku = cross(k, u0);
    const V3 e0 = div(ku, norm(ku));  // EQ-04-025
    const V3 n0 = cross(u0, e0);
    const V3 eout{{std::cos(psi0) * std::sin(az), std::cos(psi0) * std::cos(az), -std::sin(psi0)}};
    const V3 c = cross(eout, u0);
    const V3 eh{{d * c.v[0], d * c.v[1], d * c.v[2]}};
    chi0 = std::atan2(dot(eh, e0), dot(eh, n0));
  }
  out.course_deg = fold_0_360(chi0 / kD2r);

  out.a_h.push_back(target::Breakpoint{0, out.a_arc_mps2});
  const auto push = [&out](std::int64_t t, double v) {
    if (!out.a_h.empty() && out.a_h.back().t_us == t) return;  // same-time breakpoints: both values are a_arc
    out.a_h.push_back(target::Breakpoint{t, v});
  };
  for (std::size_t j = 0; j < arc.turns.size(); ++j) {
    const ArcTurn& tn = arc.turns[j];
    const double sigma = tn.away ? -d : d;
    const double level = sigma * out.a_pl_mps2[j];
    const std::int64_t t_on = tn.t_on_us;
    const std::int64_t t_off = out.t_off_us[j];
    push(t_on, out.a_arc_mps2);
    push(t_on + rise, level);
    push(t_off, level);
    push(t_off + fall, out.a_arc_mps2);
  }
  out.ok = out.errors.empty();
  return out;
}

}  // namespace sim::world::scenario
