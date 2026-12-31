// SPDX-License-Identifier: MIT
// src/world/target/aircraft_rand.cpp (sim_world). MDL-TGT-AIRRAND-v1 (CH05 5.4).
#include "world/target/aircraft_rand.hpp"

#include <algorithm>
#include <cmath>

#include "core/constants.hpp"
#include "core/errors.hpp"
#include "core/rng/key.hpp"
#include "core/time.hpp"

namespace sim::world::target {

namespace {

rng::Stream trajectory_stream(std::uint64_t master, std::uint64_t run, TargetId tid, rng::DrawSlot* slot) {
  return rng::Stream(rng::derive_key(master, run, rng::Purpose::Trajectory, tid, 0), slot);  // 5.4.1
}

// llround(x_s * 1e6) as a non-negative time (EQ-03-004).
Time us_of(double x_s, Time now) {
  const TimeConv c = sim::to_us(x_s);
  if (!c.ok) core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, now, "TIME_OVERFLOW",
                                  "generator duration {} s", x_s);
  return c.t_us;
}

}  // namespace

// CH05 5.4.6 and 5.10: declared parameter combinations use CFG_CROSS_KEY. The WEAVE speed and
// window checks depend on the resolved spawn state and use SCN_GEN_PARAM.
bool check_markov(const AircraftModelParams& prm, const MarkovCtParams& mk, Findings& findings, TargetId tid) {
  bool ok = true;
  auto bad = [&](const Msg& m) {
    add_finding(findings, kRuleCfgCrossKey, Severity::Error, tid, -1, m);
    ok = false;
  };
  if (!(mk.accel_min_mps2 > 0.0 && mk.accel_min_mps2 <= mk.accel_max_mps2))
    bad(Msg() << "aircraft.markov: 0 < accel_min_mps2 <= accel_max_mps2 does not hold (CH05 5.4.2)");
  if (!(mk.accel_max_mps2 <= prm.lat_limit_mps2))
    bad(Msg() << "aircraft.markov.accel_max_mps2 = " << mk.accel_max_mps2 << " exceeds the lateral limit "
              << prm.lat_limit_mps2 << " (CH05 5.4.2, CH10 X13)");
  if (!(mk.turn_min_s <= mk.turn_max_s)) bad(Msg() << "aircraft.markov: turn_min_s > turn_max_s (CH10 X6)");
  const double tau_r = sim::to_seconds(prm.rise_us);
  if (!(mk.turn_min_s >= tau_r))
    bad(Msg() << "aircraft.markov.turn_min_s = " << mk.turn_min_s << " s is shorter than tau_r = " << tau_r
              << " s (CH05 5.4.2, CH10 X14)");
  return ok;
}

bool check_singer(const AircraftModelParams& prm, const SingerParams& sg, Findings& findings, TargetId tid) {
  if (sg.sigma_mps2 >= 0.0 && sg.sigma_mps2 <= prm.lat_limit_mps2 && sg.tau_s > 0.0) return true;
  add_finding(findings, kRuleCfgCrossKey, Severity::Error, tid, -1,
              Msg() << "aircraft.singer: sigma_mps2 = " << sg.sigma_mps2 << " must be in [0, " << prm.lat_limit_mps2
                    << "] and tau_s = " << sg.tau_s << " positive (CH05 5.4.3, CH10 X13)");
  return false;
}

bool check_weave(const AircraftModelParams& prm, const WeaveSpec& w, double v0_mps, Time t_spawn_us, Findings& findings,
                 TargetId tid) {
  bool ok = true;
  if (!(w.end_us > w.start_us && w.freq_radps > 0.0 && w.amp_radps > 0.0 &&
        w.amp_radps < w.freq_radps * (sim::constants::PI / 2.0))) {
    add_finding(findings, kRuleCfgCrossKey, Severity::Error, tid, -1,
                Msg() << "aircraft.weave: need end_us > start_us and 0 < amp_radps < freq_radps * pi / 2 (CH05 5.4.4, CH10 X15)");
    ok = false;
  }
  if (!(w.amp_radps * v0_mps <= prm.lat_limit_mps2)) {
    add_finding(findings, kRuleScnGenParam, Severity::Error, tid, -1,
                Msg() << "aircraft.weave: A_w v_0 = " << w.amp_radps * v0_mps << " m/s^2 exceeds the lateral limit "
                      << prm.lat_limit_mps2 << " (CH05 5.4.4)");
    ok = false;
  }
  // The end is the later bound, so it alone decides whether the window leaves the time range.
  if (core::time_add(t_spawn_us, w.end_us) == core::kTimeOverflow) {
    add_finding(findings, kRuleScnGenParam, Severity::Error, tid, -1,
                Msg() << "aircraft.weave.end_us = " << w.end_us << " plus spawn_us = " << t_spawn_us << kOutsideTimeRange);
    ok = false;
  }
  return ok;
}

std::vector<Macro> markov_ct_turns(const AircraftModelParams& prm, const MarkovCtParams& mk, double a_max_i,
                                   std::uint64_t master, std::uint64_t run, TargetId tid, Time t_spawn_us, Time t_stop_us,
                                   rng::DrawSlot* slot) {
  rng::Stream s = trajectory_stream(master, run, tid, slot);
  std::vector<Macro> turns;
  Time t = t_spawn_us;
  for (;;) {
    // four draws per cycle, one per statement (CH03 3.7.1 #8), in the order of the 5.4.2 pseudocode
    const double d_cv = s.exponential() * mk.mean_straight_s;
    const double u_ct = s.uniform01();
    const double d_ct = mk.turn_min_s + (mk.turn_max_s - mk.turn_min_s) * u_ct;
    const double u_a = s.uniform01();
    const double a = mk.accel_min_mps2 + (a_max_i - mk.accel_min_mps2) * u_a;
    const double u_dir = s.uniform01();
    const int dir = (u_dir < 0.5) ? +1 : -1;
    const Time t_on = core::time_add_or_abort(t, us_of(d_cv, t), t);
    if (t_on >= t_stop_us) break;  // the four draws of this cycle are consumed anyway
    const Time t_off = core::time_add_or_abort(t_on, us_of(d_ct, t), t);
    turns.push_back(make_turn(t_on - t_spawn_us, t_off - t_spawn_us, dir, a));  // relative times (CH10 10.3.1)
    t = core::time_add_or_abort(t_off, prm.fall_us, t);
  }
  return turns;
}

SingerSamples singer_lat(const AircraftModelParams& prm, const SingerParams& sg, std::uint64_t master, std::uint64_t run,
                         TargetId tid, Time life_us, rng::DrawSlot* slot) {
  rng::Stream s = trajectory_stream(master, run, tid, slot);
  const double h_s = sim::to_seconds(kAircraftTruthStepUs);
  const double phi = std::exp(-h_s / sg.tau_s);
  // EQ-05-025: compute the innovation scale once, then multiply by each draw.
  const double b = sg.sigma_mps2 * std::sqrt(1.0 - phi * phi);
  const std::int64_t m_s = core::ceil_div(life_us, kAircraftTruthStepUs);  // M_s = ceil((t_stop - t_spawn) / h_ac)
  SingerSamples out;
  out.raw.reserve(static_cast<std::size_t>(m_s) + 1);
  out.a_h.reserve(static_cast<std::size_t>(m_s) + 1);
  const double lim = prm.lat_limit_mps2;
  double a = 0.0;
  for (std::int64_t n = 0; n <= m_s; ++n) {
    const double zeta = s.normal();
    a = (n == 0) ? sg.sigma_mps2 * zeta : phi * a + b * zeta;
    out.raw.push_back(a);
    const Time t_rel = core::time_mul_or_abort(n, kAircraftTruthStepUs, -1);
    out.a_h.push_back(Breakpoint{t_rel, std::clamp(a, -lim, lim)});  // the clipped value goes to the channel only
  }
  return out;
}

}  // namespace sim::world::target
