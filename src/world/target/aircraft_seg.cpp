// SPDX-License-Identifier: MIT
// src/world/target/aircraft_seg.cpp (sim_world). MDL-TGT-AIRSEG-v1 (CH05 5.2).
#include "world/target/aircraft_seg.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>
#include <string_view>

#include "core/constants.hpp"
#include "core/errors.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/time.hpp"
#include "world/target/vec3.hpp"

namespace sim::world::target {

namespace {

using core::time_add_or_abort;

constexpr double kGammaMaxRad = 80.0 * sim::constants::K_D2R;  // |gamma| <= 80 deg (5.2.3), K_d2r of EQ-04-012
constexpr double kLimitMargin = 1.0e-9;  // relative margin of the class limits (5.2.8)
constexpr double kSpeedMargin = 1.0e-5;  // relative margin of the minimum speed for the error of the integration (5.2.3)
constexpr double kAltitudeMarginM = 1.0e-6;  // margin of the altitude check (5.1a.4)

// Relative (scenario) time -> absolute run time (CH10 EQ-10-005).
Time abs_time(Time t_spawn_us, Time t_rel_us) { return time_add_or_abort(t_spawn_us, t_rel_us, -1); }

// Appends (t, v) to a macro's breakpoint list, merging a point equal in time and value with the previous one
// (5.2.2). Returns false for two points at the same time with different values (a step).
bool push_point(Channel& c, Time t_us, double v) {
  if (!c.empty() && c.back().t_us == t_us) return c.back().value == v;
  c.push_back(Breakpoint{t_us, v});
  return true;
}

// The checks and the run form these magnitudes, and one can overflow although its components are finite.
bool finite_magnitude(const Vec<3>& x) { return std::isfinite(v3::norm(x)); }

// Interpolation of one channel piece: index i with t_i <= t < t_{i+1}.
double piece_value(const Breakpoint& a, const Breakpoint& b, Time t_us) {
  if (t_us == a.t_us) return a.value;
  const double w = static_cast<double>(t_us - a.t_us) / static_cast<double>(b.t_us - a.t_us);
  return a.value + (b.value - a.value) * w;
}

const char* macro_name(MacroKind k) {
  switch (k) {
    case MacroKind::TURN: return "TURN";
    case MacroKind::PITCH_TRI: return "PITCH-TRI";
    case MacroKind::PITCH_TRAP: return "PITCH-TRAP";
  }
  return "?";
}

}  // namespace

double ng_accel(AirsegVariant variant, double n) {
  const double g0 = sim::constants::g0_mps2;
  if (variant == AirsegVariant::LATERAL) return n * g0;  // a(n) = n g0
  return g0 * std::sqrt(n * n - 1.0);                    // a(n) = g0 sqrt(n^2 - 1) (CH10 10.3.2 spelling)
}

const char* ng_fault(AirsegVariant variant, double n) {
  if (variant == AirsegVariant::LATERAL) return n > 0.0 ? nullptr : "not positive";
  return n > 1.0 ? nullptr : "not above 1 (LOADFACTOR)";
}

// ---------------------------------------------------------------------------------------------------------------
// Channels
// ---------------------------------------------------------------------------------------------------------------

double channel_value(const Channel& c, Time t_rel_us) {
  if (c.empty()) return 0.0;
  if (t_rel_us <= c.front().t_us) return c.front().value;
  if (t_rel_us >= c.back().t_us) return c.back().value;
  const auto it = std::upper_bound(c.begin(), c.end(), t_rel_us, [](Time t, const Breakpoint& b) { return t < b.t_us; });
  const std::size_t i = static_cast<std::size_t>(it - c.begin()) - 1;
  return piece_value(c[i], c[i + 1], t_rel_us);
}

double macro_value(const Channel& m, Time t_rel_us) {
  if (m.empty() || t_rel_us < m.front().t_us || t_rel_us > m.back().t_us) return 0.0;
  if (t_rel_us == m.back().t_us) return m.back().value;
  const auto it = std::upper_bound(m.begin(), m.end(), t_rel_us, [](Time t, const Breakpoint& b) { return t < b.t_us; });
  const std::size_t i = static_cast<std::size_t>(it - m.begin()) - 1;
  return piece_value(m[i], m[i + 1], t_rel_us);
}

// The LEVEL integral of 5.2.7: the interval cut at the breakpoints inside it, pieces in ascending time,
// sum = sum + (0.5 * (c_a + c_b)) * sec(t_b - t_a) from sum = 0.
double channel_integral(const Channel& c, Time t0_rel_us, Time t1_rel_us) {
  if (!(t0_rel_us < t1_rel_us)) return 0.0;
  std::vector<Time> knots{t0_rel_us};
  for (const Breakpoint& b : c)
    if (b.t_us > t0_rel_us && b.t_us < t1_rel_us) knots.push_back(b.t_us);
  knots.push_back(t1_rel_us);
  double sum = 0.0;
  for (std::size_t i = 1; i < knots.size(); ++i) {
    const double ca = channel_value(c, knots[i - 1]);
    const double cb = channel_value(c, knots[i]);
    sum = sum + (0.5 * (ca + cb)) * sim::to_seconds(knots[i] - knots[i - 1]);
  }
  return sum;
}

Channel compose_channel(const Channel& explicit_bp, const std::vector<Channel>& macros) {
  std::vector<Time> times;
  for (const Breakpoint& b : explicit_bp) times.push_back(b.t_us);
  for (const Channel& m : macros)
    for (const Breakpoint& b : m) times.push_back(b.t_us);
  std::sort(times.begin(), times.end());
  times.erase(std::unique(times.begin(), times.end()), times.end());
  Channel out;
  out.reserve(times.size());
  for (Time t : times) {
    double v = channel_value(explicit_bp, t);  // 0 when there are no explicit breakpoints
    for (const Channel& m : macros) v = v + macro_value(m, t);
    out.push_back(Breakpoint{t, v});
  }
  return out;
}

// ---------------------------------------------------------------------------------------------------------------
// Macros
// ---------------------------------------------------------------------------------------------------------------

Macro make_turn(Time t_on_us, Time t_off_us, int dir, double a_pl_mps2) {
  Macro m;
  m.kind = MacroKind::TURN;
  m.t[0] = t_on_us;
  m.t[1] = t_off_us;
  m.dir = dir;
  m.a_pl_mps2 = a_pl_mps2;
  return m;
}

Macro make_turn_peak(Time t_on_us, Time t_off_us, int dir, double a_pl_mps2, double a_pk_mps2) {
  Macro m = make_turn(t_on_us, t_off_us, dir, a_pl_mps2);
  m.peak = true;
  m.a_pk_mps2 = a_pk_mps2;
  return m;
}

Macro make_pitch_tri(Time t0_us, Time tp_us, Time t1_us, double dgamma_rad) {
  Macro m;
  m.kind = MacroKind::PITCH_TRI;
  m.t[0] = t0_us;
  m.t[1] = tp_us;
  m.t[2] = t1_us;
  m.angle_rad = dgamma_rad;
  return m;
}

Macro make_pitch_trap(Time t0_us, Time t1_us, Time t2_us, Time t3_us, double dgamma_rad) {
  Macro m;
  m.kind = MacroKind::PITCH_TRAP;
  m.t[0] = t0_us;
  m.t[1] = t1_us;
  m.t[2] = t2_us;
  m.t[3] = t3_us;
  m.angle_rad = dgamma_rad;
  return m;
}

Macro make_level(Macro pitch) {
  pitch.level = true;
  pitch.angle_rad = 0.0;
  return pitch;
}

Channel expand_turn(const Macro& turn, const AircraftModelParams& prm) {
  const double s = static_cast<double>(turn.dir);
  const Time t_on = turn.t[0];
  const Time t_off = turn.t[1];
  Channel c;
  push_point(c, t_on, 0.0);
  const Time t_r = time_add_or_abort(t_on, prm.rise_us, -1);
  if (turn.peak) {
    push_point(c, t_r, s * turn.a_pk_mps2);
    push_point(c, time_add_or_abort(t_r, prm.overshoot_us, -1), s * turn.a_pl_mps2);
  } else {
    push_point(c, t_r, s * turn.a_pl_mps2);
  }
  push_point(c, t_off, s * turn.a_pl_mps2);
  push_point(c, time_add_or_abort(t_off, prm.fall_us, -1), 0.0);
  return c;
}

Channel expand_pitch(const Macro& pitch, double dgamma_rad) {
  Channel c;
  if (pitch.kind == MacroKind::PITCH_TRI) {
    const double q = (2.0 * dgamma_rad) / sim::to_seconds(pitch.t[2] - pitch.t[0]);
    push_point(c, pitch.t[0], 0.0);
    push_point(c, pitch.t[1], q);
    push_point(c, pitch.t[2], 0.0);
  } else {
    // (t3 - t0) + (t2 - t1) is formed on the integer microseconds and converted once (5.2.7, EQ-03-003).
    const double q = (2.0 * dgamma_rad) / sim::to_seconds((pitch.t[3] - pitch.t[0]) + (pitch.t[2] - pitch.t[1]));
    push_point(c, pitch.t[0], 0.0);
    push_point(c, pitch.t[1], q);
    push_point(c, pitch.t[2], q);
    push_point(c, pitch.t[3], 0.0);
  }
  return c;
}

bool check_maneuver_times(const AircraftModelParams& prm, Time t_spawn_us, const Channel& a_t, const Channel& a_h,
                          const Channel& q, const std::vector<Macro>& macros, Findings& findings, TargetId tid) {
  bool ok = true;
  const auto bad = [&](const Msg& m) {
    add_finding(findings, kRuleScnMacro, Severity::Error, tid, -1, m);
    ok = false;
  };
  // time_add gives kTimeOverflow for a sum of 2^62 or more and for an argument outside [0, 2^62).
  const auto after_spawn = [t_spawn_us](Time t_rel_us) { return core::time_add(t_spawn_us, t_rel_us); };

  const char* names[3] = {"a_t", "a_h", "q"};
  const Channel* lists[3] = {&a_t, &a_h, &q};
  for (int i = 0; i < 3; ++i) {
    const Channel& c = *lists[i];
    for (std::size_t k = 0; k < c.size(); ++k) {
      const Time t = c[k].t_us;
      if (t < 0 || (k > 0 && t <= c[k - 1].t_us)) {
        Msg m;
        m << "segments." << names[i] << ": breakpoint times must be nonnegative and strictly increasing (CH10 10.3.3); "
          << "breakpoint " << k << " is at " << t << " us";
        if (k > 0) m << ", breakpoint " << k - 1 << " at " << c[k - 1].t_us << " us";
        bad(m);
        break;
      }
      if (after_spawn(t) == core::kTimeOverflow) {
        bad(Msg() << "segments." << names[i] << ": breakpoint " << k << " at " << t << " us plus spawn_us = "
                  << t_spawn_us << kOutsideTimeRange);
        break;
      }
    }
  }

  // The time fields of each macro type (CH10 10.3.3) in the order of Macro::t.
  static constexpr const char* kTurn[] = {"t_on_us", "t_off_us"};
  static constexpr const char* kPitchTri[] = {"t0_us", "tp_us", "t1_us"};
  static constexpr const char* kPitchTrap[] = {"t0_us", "t1_us", "t2_us", "t3_us"};
  for (const Macro& m : macros) {
    std::span<const char* const> fields = kTurn;
    if (m.kind == MacroKind::PITCH_TRI) fields = kPitchTri;
    if (m.kind == MacroKind::PITCH_TRAP) fields = kPitchTrap;
    for (std::size_t i = 0; i < fields.size(); ++i) {
      Msg field;
      field << "segments.macros: " << macro_name(m.kind) << " " << fields[i] << " = " << m.t[i];
      if (m.t[i] < 0) {
        bad(field << " is negative (CH10 10.3.3)");
        break;
      }
      // The ramps of a turn (EQ-05-017) come after its times: the rise and a peak's overshoot after t_on, the fall
      // after t_off.
      Time end = m.t[i];
      std::string_view ramps = "";
      if (m.kind == MacroKind::TURN && i == 0) {
        end = core::time_add(end, prm.rise_us);
        ramps = " plus the rise time";
        if (m.peak) {
          end = core::time_add(end, prm.overshoot_us);
          ramps = " plus the rise and overshoot times";
        }
      } else if (m.kind == MacroKind::TURN) {
        end = core::time_add(end, prm.fall_us);
        ramps = " plus the fall time";
      }
      if (after_spawn(end) == core::kTimeOverflow) {
        bad(field << ramps << " plus spawn_us = " << t_spawn_us << kOutsideTimeRange);
        break;
      }
    }
  }
  return ok;
}

bool expand_macros(const AircraftModelParams& prm, double gamma0_rad, const Channel& a_t,
                   const Channel& a_h, const Channel& q, const std::vector<Macro>& macros, ExpandedChannels& out,
                   Findings& findings, TargetId tid) {
  if (!check_maneuver_times(prm, 0, a_t, a_h, q, macros, findings, tid)) return false;
  bool ok = true;
  auto bad = [&](Time t_rel_us, const Msg& m) {
    add_finding(findings, kRuleScnMacro, Severity::Error, tid, t_rel_us, m);
    ok = false;
  };

  out.a_t = a_t;  // no macro writes the a_t channel

  // --- q: PITCH macros, LEVEL resolved in t0 ascending order (5.2.7) ---
  std::vector<std::size_t> pitch_idx;
  for (std::size_t i = 0; i < macros.size(); ++i)
    if (macros[i].kind == MacroKind::PITCH_TRI || macros[i].kind == MacroKind::PITCH_TRAP) pitch_idx.push_back(i);
  std::vector<Channel> pitch_fn(pitch_idx.size());
  std::vector<bool> known(pitch_idx.size(), false);
  for (std::size_t k = 0; k < pitch_idx.size(); ++k) {
    const Macro& m = macros[pitch_idx[k]];
    const bool order = (m.kind == MacroKind::PITCH_TRI) ? (m.t[0] < m.t[1] && m.t[1] < m.t[2])
                                                        : (m.t[0] < m.t[1] && m.t[1] < m.t[2] && m.t[2] < m.t[3]);
    if (!order) {
      bad(m.t[0], Msg() << macro_name(m.kind) << " at " << m.t[0] << " us: the times must be strictly increasing");
      known[k] = true;  // leave it out of the channel
      continue;
    }
    if (!m.level) {
      pitch_fn[k] = expand_pitch(m, m.angle_rad);
      known[k] = true;
    }
  }
  std::vector<std::size_t> level_order;
  for (std::size_t k = 0; k < pitch_idx.size(); ++k)
    if (!known[k]) level_order.push_back(k);
  std::stable_sort(level_order.begin(), level_order.end(),
                   [&](std::size_t a, std::size_t b) { return macros[pitch_idx[a]].t[0] < macros[pitch_idx[b]].t[0]; });
  for (std::size_t k : level_order) {
    const Macro& m = macros[pitch_idx[k]];
    std::vector<Channel> others;
    for (std::size_t o = 0; o < pitch_idx.size(); ++o)
      if (o != k && known[o]) others.push_back(pitch_fn[o]);
    const Channel q_others = compose_channel(q, others);
    const double dgamma = -(gamma0_rad + channel_integral(q_others, 0, m.t[0]));  // EQ-05-019 LEVEL
    pitch_fn[k] = expand_pitch(m, dgamma);
    known[k] = true;
  }
  out.q = compose_channel(q, pitch_fn);

  // --- a_h: TURN ---
  struct Span {
    Time on, end;
    std::size_t index;
  };
  std::vector<Span> spans;
  std::vector<Channel> turn_fn;
  for (std::size_t i = 0; i < macros.size(); ++i) {
    const Macro& m = macros[i];
    if (m.kind != MacroKind::TURN) continue;
    if (m.peak && !(prm.overshoot_us > 0)) {
      bad(m.t[0], Msg() << "TURN at " << m.t[0] << " us: a TURN with a peak needs tau_o > 0 (5.2.7)");
      continue;
    }
    const Time overshoot_us = m.peak ? prm.overshoot_us : 0;
    const Time plateau_start = time_add_or_abort(time_add_or_abort(m.t[0], prm.rise_us, -1), overshoot_us, -1);
    if (!(plateau_start <= m.t[1])) {
      bad(m.t[0], Msg() << "TURN at " << m.t[0] << " us: t_on + tau_r (+ tau_o) = " << plateau_start
                        << " us is after t_off = " << m.t[1] << " us (5.2.7)");
      continue;
    }
    spans.push_back(Span{m.t[0], time_add_or_abort(m.t[1], prm.fall_us, -1), i});
    turn_fn.push_back(expand_turn(m, prm));
  }
  std::vector<Span> sorted = spans;
  std::stable_sort(sorted.begin(), sorted.end(), [](const Span& a, const Span& b) { return a.on < b.on; });
  for (std::size_t k = 1; k < sorted.size(); ++k)
    if (sorted[k].on < sorted[k - 1].end)
      bad(sorted[k].on, Msg() << "TURN at " << sorted[k].on << " us starts before the previous turn ends at "
                              << sorted[k - 1].end << " us (t_off + tau_f, 5.2.7)");
  out.a_h = compose_channel(a_h, turn_fn);
  if (!ok) return false;
  // The magnitude of a macro can overflow although the fields that give it are finite.
  const auto finite = [&](const Channel& c, const char* what) {
    const auto it = std::find_if(c.begin(), c.end(), [](const Breakpoint& b) { return !std::isfinite(b.value); });
    if (it != c.end()) bad(it->t_us, Msg() << "the " << what << " of the macros is not finite at " << it->t_us << " us");
  };
  finite(out.q, "pitch rate");
  finite(out.a_h, "turn acceleration");
  return ok;
}

// ---------------------------------------------------------------------------------------------------------------
// Initial state (EQ-05-012)
// ---------------------------------------------------------------------------------------------------------------

State6 aircraft_initial_state(const AircraftInit& init, const geo::Site& site, geo::EarthVariant earth) {
  Vec<3> p0{}, e0{}, n0{}, u0{};
  if (earth == geo::EarthVariant::Flat) {
    p0 = v3::make(init.x0_m, init.y0_m, init.alt_m - site.lla.h_m);
    e0 = v3::make(1.0, 0.0, 0.0);
    n0 = v3::make(0.0, 1.0, 0.0);
    u0 = v3::make(0.0, 0.0, 1.0);
  } else {
    const double s = std::sqrt(init.x0_m * init.x0_m + init.y0_m * init.y0_m);
    const double alpha = std::atan2(init.x0_m, init.y0_m);
    p0 = geo::sphere_to_enu(site, s, alpha, init.alt_m);
    const Vec<3> c_g = v3::make(0.0, 0.0, -(site.rg_m + site.lla.h_m));
    const Vec<3> d = v3::sub(p0, c_g);
    u0 = v3::div(d, v3::norm(d));
    const Mat<3, 3> b = geo::local_basis(site, u0);  // EQ-04-025; GEO_BASIS_POLE outside its domain (E-NUM)
    e0 = v3::make(b.m[0][0], b.m[0][1], b.m[0][2]);
    n0 = v3::make(b.m[1][0], b.m[1][1], b.m[1][2]);
  }
  // Operation order of 5.2.4: v0 * (cos_g0 * (sin_c0 * e0 + cos_c0 * n0) + sin_g0 * u0) per component.
  const double cg = std::cos(init.path_angle_rad);
  const double sg = std::sin(init.path_angle_rad);
  const double sc = std::sin(init.course_rad);
  const double cc = std::cos(init.course_rad);
  Vec<3> v{};
  for (int i = 0; i < 3; ++i) v.v[i] = init.speed_mps * (cg * (sc * e0.v[i] + cc * n0.v[i]) + sg * u0.v[i]);
  return v3::pack(p0, v);
}

// ---------------------------------------------------------------------------------------------------------------
// AircraftTruth
// ---------------------------------------------------------------------------------------------------------------

struct AircraftTruth::Frame {  // EQ-05-010
  Vec<3> u, eh, nr, ng, uv;
  double speed, sg, cg, kappa, vh_norm;
};

AircraftTruth::Frame AircraftTruth::frame(const State6& y) const {
  Frame f{};
  const Vec<3> p = v3::pos(y);
  const Vec<3> v = v3::vel(y);
  if (earth_ == geo::EarthVariant::Flat) {
    f.u = v3::make(0.0, 0.0, 1.0);
    f.kappa = 0.0;
  } else {
    const Vec<3> d = v3::sub(p, c_g_);
    const double r = v3::norm(d);
    f.u = v3::div(d, r);
    f.kappa = 1.0 / r;
  }
  f.speed = v3::norm(v);
  const double vu = v3::dot(v, f.u);
  const Vec<3> vh = v3::sub(v, v3::scale(vu, f.u));
  f.vh_norm = v3::norm(vh);
  f.eh = v3::div(vh, f.vh_norm);
  f.nr = v3::cross(f.eh, f.u);
  f.sg = vu / f.speed;
  f.cg = f.vh_norm / f.speed;
  f.ng = v3::lin2(-f.sg, f.eh, f.cg, f.u);
  f.uv = v3::div(v, f.speed);
  return f;
}

// In-segment ramp of 5.1a.2: c0 + ((c1 - c0) * tau) / T, the multiplication before the division.
double AircraftTruth::interp(double c0, double c1, double tau_s, double len_s) const {
  return c0 + ((c1 - c0) * tau_s) / len_s;
}

Controls AircraftTruth::controls(std::size_t seg, double tau_s, const State6& y) const {
  const Seg& s = segs_[seg];
  Controls c{interp(s.at0, s.at1, tau_s, s.len_s), interp(s.ah0, s.ah1, tau_s, s.len_s), interp(s.q0, s.q1, tau_s, s.len_s)};
  if (s.weave) {
    // EQ-05-027 with v the speed of the state the right-hand side is evaluated at; phase omega (sec(b_j - t_w) + tau)
    // + theta_0 (5.1a.2).
    // A WEAVE target has no lateral breakpoints (CH10 10.3), so only the weave term contributes
    // to a_h inside the window (CH05 5.4.4).
    const WeaveSpec& w = *motion_.weave;
    const double speed = v3::norm(v3::vel(y));
    c.a_h = c.a_h + (speed * w.amp_radps) * std::cos(w.freq_radps * (s.weave_off_s + tau_s) + w.phase_rad);
  }
  return c;
}

Vec<3> AircraftTruth::accel(std::size_t seg, double tau_s, const State6& y) const {
  const Controls c = controls(seg, tau_s, y);
  const Frame f = frame(y);
  // EQ-05-009 in the order of 5.2.3: coef = v * q - (kappa * (v * v)) * cos_gamma, a = (a_t u_v + a_h n_r) + coef n_gamma
  // per component; for FLAT kappa = 0.
  const double coef = f.speed * c.q - (f.kappa * (f.speed * f.speed)) * f.cg;
  return v3::lin3(c.a_t, f.uv, c.a_h, f.nr, coef, f.ng);
}

void AircraftTruth::make_closed(Seg& s, const State6& y) const {
  const Vec<3> p = v3::pos(y);
  const Vec<3> v = v3::vel(y);
  s.p_s = p;
  s.speed = v3::norm(v);
  s.a_h = s.ah0;
  if (s.form == SegmentForm::FLAT_LINE) {
    s.v_s = v;  // no levelling (5.2.5 condition 2 does not apply)
    return;
  }
  // levelled start velocity v_s <- v_s e_h,s (5.2.5)
  const Frame f = frame(y);
  s.v_s = v3::scale(s.speed, f.eh);
  if (s.form == SegmentForm::FLAT_TURN) {
    // chi_s = atan2(e_h,x, e_h,y), omega = a_h / v_s (5.2.5)
    s.chi_s = std::atan2(f.eh.v[0], f.eh.v[1]);
    s.omega_s = s.a_h / s.speed;
    return;
  }
  // SPHERE_ROTATION (EQ-05-014): omega = (v_s / r_s)(u_s x e_h,s) - (a_h / v_s) u_s.
  s.w0 = v3::sub(p, c_g_);
  const double r = v3::norm(s.w0);
  s.omega = v3::lin2(s.speed / r, v3::cross(f.u, f.eh), -(s.a_h / s.speed), f.u);
  s.omega_norm = v3::norm(s.omega);
  const Vec<3> k = v3::div(s.omega, s.omega_norm);
  s.k_cross_w0 = v3::cross(k, s.w0);
  s.k_dot_w0_k = v3::scale(v3::dot(k, s.w0), k);
}

Kin AircraftTruth::closed_state(std::size_t seg, Time t_rel_us) const {
  const Seg& s = segs_[seg];
  const double dt = sim::to_seconds(t_rel_us);
  Kin k{};
  switch (s.form) {
    case SegmentForm::FLAT_LINE:
      k.p = v3::make(s.p_s.v[0] + s.v_s.v[0] * dt, s.p_s.v[1] + s.v_s.v[1] * dt, s.p_s.v[2] + s.v_s.v[2] * dt);
      k.v = s.v_s;
      k.a = v3::make(0.0, 0.0, 0.0);
      return k;
    case SegmentForm::FLAT_TURN: {
      // EQ-05-013 in the order of 5.2.5: chi = chi_s + omega dt, R = v_s / omega,
      // p = (p_s.x + R (cos chi_s - cos chi), p_s.y + R (sin chi - sin chi_s), p_s.z).
      const double chi = s.chi_s + s.omega_s * dt;
      const double rad = s.speed / s.omega_s;
      const double c = std::cos(chi), sn = std::sin(chi);
      k.p = v3::make(s.p_s.v[0] + rad * (std::cos(s.chi_s) - c), s.p_s.v[1] + rad * (sn - std::sin(s.chi_s)), s.p_s.v[2]);
      k.v = v3::make(s.speed * sn, s.speed * c, 0.0);
      k.a = v3::make(s.a_h * c, s.a_h * -sn, 0.0);
      return k;
    }
    case SegmentForm::SPHERE_ROTATION: {
      // EQ-05-014 with the Rodrigues rotation of 5.2.4, its terms in order; v = omega x w and a = omega x v use the
      // rotated w directly, p - c_G is not formed again (5.2.5).
      const double th = s.omega_norm * dt;
      const double c = std::cos(th), sn = std::sin(th);
      const double one_c = 1.0 - c;
      const Vec<3> w = v3::lin3(c, s.w0, sn, s.k_cross_w0, one_c, s.k_dot_w0_k);
      k.p = v3::add(c_g_, w);
      k.v = v3::cross(s.omega, w);
      k.a = v3::cross(s.omega, k.v);
      return k;
    }
    case SegmentForm::RK4: break;
  }
  core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, t_rel_us, "INTERNAL",
                       "closed_state on RK4 segment {}", seg);
}

double AircraftTruth::altitude_m(const Vec<3>& p) const {
  if (earth_ == geo::EarthVariant::Flat) return p.v[2] + site_.lla.h_m;
  return v3::norm(v3::sub(p, c_g_)) - site_.rg_m;
}

double AircraftTruth::path_angle_rad(const Vec<3>& p, const Vec<3>& v) const {
  const Frame f = frame(v3::pack(p, v));
  return std::atan2(v3::dot(v, f.u), f.vh_norm);
}

double AircraftTruth::course_rad(const Vec<3>& p, const Vec<3>& v) const {
  const Frame f = frame(v3::pack(p, v));
  if (earth_ == geo::EarthVariant::Flat) return std::atan2(f.eh.v[0], f.eh.v[1]);  // local north = +y (EQ-04-026)
  const Mat<3, 3> b = geo::local_basis(site_, f.u);                                  // EQ-04-025 east, north
  const Vec<3> e = v3::make(b.m[0][0], b.m[0][1], b.m[0][2]);
  const Vec<3> n = v3::make(b.m[1][0], b.m[1][1], b.m[1][2]);
  return std::atan2(v3::dot(f.eh, e), v3::dot(f.eh, n));
}

void AircraftTruth::check_state(Time t_us, const Kin& k, double a_t, double a_h, double q, bool check_gamma) {
  // A state that is not finite (an RK4 step that left the domain of EQ-05-010) is a domain violation,
  // SCN_AIRCRAFT_DOMAIN. The interpolation between nodes uses position, velocity and acceleration. Altitude, speed and
  // path angle are checked if position and velocity are finite, the class limits on finite states only (5.2.3, 5.10).
  // Every comparison below is written so that NaN fails it.
  const bool finite_pv = finite_magnitude(k.p) && finite_magnitude(k.v);
  const bool finite = finite_pv && finite_magnitude(k.a);
  if (!finite) {
    if (checks_.first_nonfinite_us < 0) checks_.first_nonfinite_us = t_us;
    if (checks_.first_domain_us < 0) checks_.first_domain_us = t_us;
  }
  if (!finite_pv) return;
  const double alt = altitude_m(k.p);
  const double speed = v3::norm(k.v);
  const double gamma = check_gamma ? std::fabs(path_angle_rad(k.p, k.v)) : 0.0;
  checks_.min_alt_m = std::min(checks_.min_alt_m, alt);
  checks_.min_speed_mps = std::min(checks_.min_speed_mps, speed);
  checks_.max_abs_gamma_rad = std::max(checks_.max_abs_gamma_rad, gamma);
  // The altitude is formed from the position, so a target at 0 m can come out a rounding error below it.
  if (!(alt >= -kAltitudeMarginM) && checks_.first_alt_neg_us < 0) checks_.first_alt_neg_us = t_us;
  // The speed is formed from the velocity components, and a turn keeps it only within the error of the integration.
  if (!(speed >= kAircraftMinSpeedMps * (1.0 - kSpeedMargin)) || !(gamma <= kGammaMaxRad)) {
    if (checks_.first_limit_us < 0) checks_.first_limit_us = t_us;
    if (checks_.first_domain_us < 0) checks_.first_domain_us = t_us;
  }
  if (!finite) return;
  const double vq = speed * q;
  const double an = std::sqrt(a_h * a_h + vq * vq);
  const double at = std::fabs(a_t);
  checks_.max_an_mps2 = std::max(checks_.max_an_mps2, an);
  checks_.max_abs_at_mps2 = std::max(checks_.max_abs_at_mps2, at);
  // the relative margin 1e-9 of 5.2.8 for a_n and |a_t|
  if ((!(an <= prm_.lat_limit_mps2 * (1.0 + kLimitMargin)) || !(at <= prm_.lon_limit_mps2 * (1.0 + kLimitMargin))) &&
      checks_.first_airlim_us < 0)
    checks_.first_airlim_us = t_us;
}

class AircraftTruth::Sink final : public INodeSink {
 public:
  explicit Sink(AircraftTruth& t) : t_(t) {}
  void on_node(std::size_t seg, const GridNode& nd) override {
    const Controls c = t_.controls(seg, sim::to_seconds(nd.t_us - t_.segs_[seg].b_us), nd.y);
    t_.check_state(nd.t_us, kin_of(nd), c.a_t, c.a_h, c.q, true);
  }

 private:
  AircraftTruth& t_;
};

AircraftTruth::AircraftTruth(const AircraftModelParams& prm, const geo::Site& site, geo::EarthVariant earth,
                             const AircraftMotion& motion, Time t_spawn_us, Time t_end_us, const AircraftBuildOptions& opts)
    : prm_(prm),
      site_(site),
      earth_(earth),
      motion_(motion),
      t_spawn_us_(t_spawn_us),
      t_end_us_(t_end_us),
      c_g_(v3::make(0.0, 0.0, -(site.rg_m + site.lla.h_m))),
      y0_(aircraft_initial_state(motion.init, site, earth)),
      grid_(kAircraftTruthStepUs, opts.cache_blocks) {
  if (!(t_spawn_us < t_end_us))
    core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, t_spawn_us, "INTERNAL",
                         "aircraft life [{}, {}] is empty", t_spawn_us, t_end_us);
  const double inf = std::numeric_limits<double>::infinity();
  checks_.min_alt_m = inf;
  checks_.min_speed_mps = inf;
  checks_.max_abs_gamma_rad = 0.0;
  checks_.max_an_mps2 = 0.0;
  checks_.max_abs_at_mps2 = 0.0;
  // The declared speed has no rounding error, so the margin of check_state does not apply to it.
  if (!(motion.init.speed_mps >= kAircraftMinSpeedMps)) {
    checks_.min_speed_mps = motion.init.speed_mps;
    checks_.first_limit_us = checks_.first_domain_us = t_spawn_us;
  }

  // EQ-05-002 breakpoints: t_spawn, t_end^decl, and the channel and WEAVE breakpoints strictly inside (5.2.2, 5.4.4).
  std::vector<Time> bps{t_spawn_us, t_end_us};
  auto add_inside = [&](Time t_rel_us) {
    const Time t = abs_time(t_spawn_us, t_rel_us);
    if (t > t_spawn_us && t < t_end_us) bps.push_back(t);
  };
  for (const Channel* c : {&motion.a_t, &motion.a_h, &motion.q})
    for (const Breakpoint& b : *c) add_inside(b.t_us);
  Time w_on = 0, w_end = 0;
  if (motion.weave) {
    w_on = abs_time(t_spawn_us, motion.weave->start_us);
    w_end = abs_time(t_spawn_us, motion.weave->end_us);
    add_inside(motion.weave->start_us);
    add_inside(motion.weave->end_us);
  }
  std::sort(bps.begin(), bps.end());
  bps.erase(std::unique(bps.begin(), bps.end()), bps.end());

  segs_.reserve(bps.size() - 1);
  State6 y = y0_;
  Sink sink(*this);
  for (std::size_t j = 0; j + 1 < bps.size(); ++j) {
    Seg s{};
    s.b_us = bps[j];
    s.e_us = bps[j + 1];
    s.len_s = sim::to_seconds(s.e_us - s.b_us);
    const Time rb = s.b_us - t_spawn_us, re = s.e_us - t_spawn_us;
    s.at0 = channel_value(motion.a_t, rb);
    s.at1 = channel_value(motion.a_t, re);
    s.ah0 = channel_value(motion.a_h, rb);
    s.ah1 = channel_value(motion.a_h, re);
    s.q0 = channel_value(motion.q, rb);
    s.q1 = channel_value(motion.q, re);
    s.weave = motion.weave.has_value() && w_on <= s.b_us && s.e_us <= w_end;
    s.weave_off_s = s.weave ? sim::to_seconds(s.b_us - w_on) : 0.0;
    s.form = SegmentForm::RK4;
    // Closed-form decision (5.2.5), judged on the breakpoint values and the segment's start state.
    if (opts.closed_form && !s.weave && s.at0 == 0.0 && s.at1 == 0.0 && s.q0 == 0.0 && s.q1 == 0.0 && s.ah0 == s.ah1) {
      if (earth == geo::EarthVariant::Flat && s.ah0 == 0.0) {
        s.form = SegmentForm::FLAT_LINE;
      } else {
        const Frame f = frame(y);
        if (std::fabs(v3::dot(v3::vel(y), f.u)) <= kAircraftLevelVzTolMps)
          s.form = (earth == geo::EarthVariant::Flat) ? SegmentForm::FLAT_TURN : SegmentForm::SPHERE_ROTATION;
      }
    }
    segs_.push_back(s);
    Seg& sj = segs_.back();
    if (sj.form == SegmentForm::RK4) {
      y = grid_.append_rk4(*this, sj.b_us, sj.e_us, y, &sink).y;
      continue;
    }
    make_closed(sj, y);
    grid_.append_closed(sj.b_us, sj.e_us);
    // Domain and class-limit checks on the start state (5.2.3, 5.2.8). The levelled start has gamma = 0.
    const Kin k0 = closed_state(j, 0);
    check_state(sj.b_us, k0, 0.0, sj.a_h, 0.0, sj.form == SegmentForm::FLAT_LINE);
    const Kin k1 = closed_state(j, sj.e_us - sj.b_us);
    // The FLAT straight line (entered without condition 2) changes its altitude linearly: the altitude of its end
    // state is checked too (5.2.3, 5.2.5). A level turn keeps altitude, speed and the magnitude of its acceleration.
    if (sj.form == SegmentForm::FLAT_LINE) check_state(sj.e_us, k1, 0.0, 0.0, 0.0, true);
    y = v3::pack(k1.p, k1.v);
  }
}

Kin AircraftTruth::query_enu(Time t_us) const {
  const Time t = std::clamp(t_us, t_spawn_us_, t_end_us_);
  return grid_.query(*this, t);
}

void AircraftTruth::report(Findings& out, TargetId tid) const {
  if (checks_.first_alt_neg_us >= 0)
    add_finding(out, kRuleScnAltNeg, Severity::Error, tid, checks_.first_alt_neg_us,
                Msg() << "aircraft altitude below 0 m (minimum " << checks_.min_alt_m << " m), first found at "
                      << checks_.first_alt_neg_us << " us (CH05 5.10)");
  if (checks_.first_domain_us >= 0) {
    Msg m;
    if (checks_.first_limit_us >= 0)
      m << "aircraft speed below v_min = " << kAircraftMinSpeedMps << " m/s or |path angle| above 80 deg"
        << " (minimum speed " << checks_.min_speed_mps << " m/s, maximum |gamma| " << checks_.max_abs_gamma_rad
        << " rad), first at " << checks_.first_limit_us << " us (CH05 5.2.3)";
    if (checks_.first_limit_us >= 0 && checks_.first_nonfinite_us >= 0) m << "; ";
    if (checks_.first_nonfinite_us >= 0)
      m << "the position, velocity or acceleration of the aircraft is not finite from " << checks_.first_nonfinite_us
        << " us on (CH05 5.2.3)";
    add_finding(out, kRuleScnAircraftDomain, Severity::Error, tid, checks_.first_domain_us, m);
  }
  if (checks_.first_airlim_us >= 0)
    add_finding(out, kRuleScnAirlim, Severity::Warning, tid, checks_.first_airlim_us,
                Msg() << "class limit exceeded first at " << checks_.first_airlim_us << " us; maximum a_n "
                      << checks_.max_an_mps2 << " m/s^2, maximum |a_t| " << checks_.max_abs_at_mps2
                      << " m/s^2 (CH05 EQ-05-021)");
}

}  // namespace sim::world::target
