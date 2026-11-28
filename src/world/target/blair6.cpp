// SPDX-License-Identifier: MIT
// src/world/target/blair6.cpp (sim_world). MDL-TGT-BLAIR6-v1 (CH05 5.3).
#include "world/target/blair6.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

#include <pharos/geo.hpp>

#include "core/errors.hpp"
#include "core/time.hpp"

namespace sim::world::target {

namespace {

// ---- CH05 5.3.5 RECON-FIG tables (times relative to t_spawn, in us; 10 ms multiples, so exact) ----

constexpr BlairTurn kT1Turns[] = {{59570000, 77280000, -1, 2.0, 0.0}, {109430000, 128600000, -1, 3.0, 0.0}};
constexpr BlairTurn kT2Turns[] = {{29400000, 49790000, +1, 2.5, 0.0}, {99320000, 111460000, -1, 4.0, 0.0}};
constexpr BlairTurn kT3Turns[] = {{29940000, 38520000, -1, 4.0, 0.0}, {74780000, 89170000, +1, 4.0, 0.0}};
constexpr BlairTurn kT4Turns[] = {{29590000, 34290000, +1, 4.0, 0.0}, {69950000, 80250000, +1, 6.0, 0.0}};
constexpr BlairTurn kT5Turns[] = {
    {29600000, 35160000, -1, 5.0, 0.0}, {59750000, 69090000, +1, 7.0, 0.0}, {116650000, 127290000, +1, 6.0, 0.0}};
constexpr BlairTurn kT6Turns[] = {{29590000, 38230000, -1, 7.0, 0.0},
                                  {69470000, 81170000, +1, 6.0, 45.51},  // plateau 45.51 m/s^2 [D], no peak
                                  {114480000, 123730000, -1, 6.0, 0.0},
                                  {149710000, 153860000, +1, 7.0, 0.0}};

constexpr Breakpoint kT3At[] = {{75000000, 0.0},    {76500000, -9.55},  {90000000, -9.55},
                                {92000000, -1.68},  {111500000, -1.88}, {112500000, 0.0}};
constexpr Breakpoint kT4At[] = {{82500000, 0.0},  {84000000, 3.94},  {86000000, 2.28},  {89500000, 1.89},
                                {93500000, 6.06}, {95000000, 4.25},  {99000000, 3.31},  {105000000, 2.36},
                                {110000000, 1.89}, {120000000, 1.42}, {135000000, 1.26}, {141000000, 0.0}};
constexpr Breakpoint kT5At[] = {{0, 3.48},         {2000000, 3.43},   {4000000, 3.28},   {6000000, 2.53},
                                {8000000, 2.29},   {10000000, 2.09},  {13000000, 1.89},  {16000000, 1.69},
                                {20000000, 1.39},  {29000000, 1.24},  {40000000, 1.19},  {45000000, 1.19},
                                {50000000, 0.99},  {59500000, 0.89},  {73000000, 0.0},   {152000000, 0.0},
                                {154000000, 1.39}, {167500000, 1.34}, {168500000, 0.0}};
constexpr Breakpoint kT6At[] = {{29500000, 0.0},    {31000000, -3.15},  {39500000, -1.86},  {41000000, 3.43},
                                {49500000, 1.48},   {51000000, 0.0},    {69500000, 0.0},    {71000000, -10.06},
                                {82500000, -7.35},  {84500000, -2.17},  {114500000, -1.48}, {116000000, -4.39},
                                {125000000, -3.89}, {127000000, 2.59},  {130000000, 6.42},  {141000000, 7.30},
                                {149500000, 3.89},  {151000000, 0.0},   {156500000, 3.83},  {158000000, 0.0}};

constexpr BlairPitch kT2Pitch[] = {{false, {54800000, 58300000, 61800000, 0}, false, -6.51},
                                   {false, {95270000, 102770000, 110270000, 0}, true, 0.0}};
constexpr BlairPitch kT4Pitch[] = {{false, {89600000, 91600000, 93600000, 0}, false, 7.95},
                                   {false, {134650000, 137400000, 140150000, 0}, true, 0.0}};
constexpr BlairPitch kT5Pitch[] = {{true, {131800000, 133000000, 138600000, 139800000}, false, 39.45},
                                   {false, {142500000, 143800000, 153000000, 0}, true, 0.0}};
constexpr BlairPitch kT6Pitch[] = {{false, {70300000, 71800000, 73300000, 0}, false, -10.73},
                                   {false, {81500000, 83000000, 84500000, 0}, true, 0.0}};

const BlairPreset kPresets[6] = {
    {"T1", -29460.0, 72940.0, 1260.0, 290.0, 153.35, 4.0, 165000000, kT1Turns, {}, {}},
    {"T2", 43220.0, 44950.0, 4570.0, 305.0, 182.77, 2.0, 150000000, kT2Turns, {}, kT2Pitch},
    {"T3", -60970.0, 61050.0, 2290.0, 457.0, 135.03, 1.5, 145000000, kT3Turns, kT3At, {}},
    {"T4", -9010.0, 30510.0, 2290.0, 272.9, 90.34, 1.7, 185000000, kT4Turns, kT4At, kT4Pitch},
    {"T5", -1210.0, 81190.0, 1500.0, 331.4, 222.24, 1.2, 182000000, kT5Turns, kT5At, kT5Pitch},
    {"T6", -29790.0, 65840.0, 1550.0, 426.65, 178.01, 1.9, 188000000, kT6Turns, kT6At, kT6Pitch},
};

constexpr Time kT5ShiftFrom = 116650000;  // 5.3.6 rule 3: items at or after 116.65 s move ...
constexpr Time kT5Shift = 14000000;       // ... 14 000 000 us earlier
constexpr double kT4TextSpeed = 251.0;    // 5.3.6 rule 2

Macro turn_macro(const BlairTurn& t) {
  if (t.plateau_mps2 > 0.0) return make_turn(t.t_on_us, t.t_off_us, t.dir, t.plateau_mps2);
  return make_turn_peak(t.t_on_us, t.t_off_us, t.dir, ng_accel(AirsegVariant::LOADFACTOR, t.n_g),
                        ng_accel(AirsegVariant::LATERAL, t.n_g));
}

Macro pitch_macro(const BlairPitch& p) {
  const double dg = p.level ? 0.0 : geo::deg_to_rad(p.dgamma_deg);  // EQ-04-012, once
  Macro m = p.trap ? make_pitch_trap(p.t_us[0], p.t_us[1], p.t_us[2], p.t_us[3], dg)
                   : make_pitch_tri(p.t_us[0], p.t_us[1], p.t_us[2], dg);
  return p.level ? make_level(m) : m;
}

}  // namespace

const BlairPreset& blair_preset(int n) {
  if (n < 1 || n > 6) core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, -1, "INTERNAL",
                                           "Blair preset T{} does not exist", n);
  return kPresets[n - 1];
}

AircraftModelParams blair_transition_params(const AircraftModelParams& run_params) {
  AircraftModelParams p = run_params;
  const AircraftModelParams defaults{};
  p.rise_us = defaults.rise_us;
  p.overshoot_us = defaults.overshoot_us;
  p.fall_us = defaults.fall_us;
  return p;
}

double speed_integral(double v0_mps, const Channel& a_t, Time t_s_us, Time t_e_us) {
  std::vector<Time> knots{0, t_s_us, t_e_us};
  for (const Breakpoint& b : a_t)
    if (b.t_us > 0 && b.t_us < t_e_us) knots.push_back(b.t_us);
  std::sort(knots.begin(), knots.end());
  knots.erase(std::unique(knots.begin(), knots.end()), knots.end());
  double v = v0_mps;
  double sum = 0.0;
  for (std::size_t i = 1; i < knots.size() && knots[i] <= t_e_us; ++i) {
    const double h = sim::to_seconds(knots[i] - knots[i - 1]);
    const double ca = channel_value(a_t, knots[i - 1]);
    const double cb = channel_value(a_t, knots[i]);
    // v is a quadratic on the piece: integral = v_a h + c_a h^2 / 2 + (c_b - c_a) h^2 / 6
    if (knots[i - 1] >= t_s_us) sum = sum + ((v * h + ((ca * h) * h) / 2.0) + (((cb - ca) * h) * h) / 6.0);
    v = v + ((ca + cb) / 2.0) * h;
  }
  return sum;
}

BlairTarget make_blair_target(int n, BlairVariant variant, const AircraftModelParams& run_params, const geo::Site& site,
                              geo::EarthVariant earth, Findings& findings, TargetId tid) {
  const BlairPreset& bp = blair_preset(n);
  const AircraftModelParams prm = blair_transition_params(run_params);
  AircraftInit init{bp.x0_m, bp.y0_m, bp.alt_m, bp.speed_mps, geo::deg_to_rad(bp.course_deg), 0.0};
  Channel a_t(bp.a_t.begin(), bp.a_t.end());
  std::vector<Macro> macros;
  for (const BlairTurn& t : bp.turns) macros.push_back(turn_macro(t));
  for (const BlairPitch& p : bp.pitch) macros.push_back(pitch_macro(p));

  if (variant == BlairVariant::RECON_TEXT) {
    // Rule 1 of 5.3.6: the resolution stage computes the RECON-FIG truth first.
    ExpandedChannels fig;
    expand_macros(prm, 0.0, a_t, {}, {}, macros, fig, findings, tid);
    const AircraftMotion fig_motion{init, fig.a_t, fig.a_h, fig.q, std::nullopt};
    const AircraftTruth fig_truth(prm, site, earth, fig_motion, 0, bp.life_us);
    for (std::size_t i = 0; i < bp.turns.size(); ++i) {
      const BlairTurn& t = bp.turns[i];
      if (t.plateau_mps2 > 0.0) continue;  // a declared plateau (T6 second turn) stays as it is
      const Time t_on = t.t_on_us;
      const Time t_e = core::time_add_or_abort(t.t_off_us, prm.fall_us, -1);  // t_off^FIG + tau_f
      const Kin k_on = fig_truth.query_enu(t_on);
      const Kin k_e = fig_truth.query_enu(t_e);
      const double dchi =
          std::fabs(geo::wrap_pi(fig_truth.course_rad(k_e.p, k_e.v) - fig_truth.course_rad(k_on.p, k_on.v)));
      const double vbar = speed_integral(init.speed_mps, a_t, t_on, t_e) / sim::to_seconds(t_e - t_on);
      const double a = ng_accel(run_params.variant, t.n_g);
      // EQ-05-018 with v_on -> vbar, in the operation order of 5.3.6:
      // x = (dchi * vbar) / a_pl - sec(fall_us - rise_us) / 2.0.
      const double x_s = (dchi * vbar) / a - sim::to_seconds(prm.fall_us - prm.rise_us) / 2.0;
      const TimeConv d = sim::to_us(x_s);
      if (!d.ok) core::abort_run_from(core::Source::TARGET_SIM, core::ErrorClass::RES, t_on, "INTERNAL",
                                      "RECON-TEXT turn length {} s", x_s);
      macros[i] = make_turn(t_on, core::time_add_or_abort(t_on, d.t_us, -1), t.dir, a);
    }
    if (n == 4) init.speed_mps = kT4TextSpeed;  // rule 2
    if (n == 5) {                               // rule 3, applied to the turns of rule 1
      for (Macro& m : macros) {
        if (m.t[0] < kT5ShiftFrom) continue;
        const int nt = (m.kind == MacroKind::PITCH_TRAP) ? 4 : (m.kind == MacroKind::PITCH_TRI ? 3 : 2);
        for (int k = 0; k < nt; ++k) m.t[k] = m.t[k] - kT5Shift;
      }
      for (Breakpoint& b : a_t)
        if (b.t_us >= kT5ShiftFrom) b.t_us = b.t_us - kT5Shift;
    }
  }

  ExpandedChannels ch;
  expand_macros(prm, 0.0, a_t, {}, {}, macros, ch, findings, tid);
  BlairTarget out;
  out.motion = AircraftMotion{init, ch.a_t, ch.a_h, ch.q, std::nullopt};
  out.macros = macros;
  out.rcs_mean_m2 = bp.rcs_mean_m2;
  out.life_us = bp.life_us;
  return out;
}

}  // namespace sim::world::target
