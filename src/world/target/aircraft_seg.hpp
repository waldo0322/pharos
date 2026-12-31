// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/aircraft_seg.hpp (sim_world). MDL-TGT-AIRSEG-v1 (CH05 5.2): aircraft control channels (EQ-05-011),
// the motion law in site ENU (EQ-05-009, EQ-05-010), the initial state (EQ-05-012), closed-form level segments
// (EQ-05-013, EQ-05-014), the 'n-g turn' interpretation (EQ-05-016), the manoeuvre macros (EQ-05-017, EQ-05-019) with
// the channel composition of CH10 EQ-10-007, and the scenario checks of 5.2.3, 5.2.8 and 5.10.
// The truth of one aircraft is an AircraftTruth: its segment right-hand sides on a TruthGrid (MDL-TGT-TRUTHGRID-v1).

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "core/constants.hpp"
#include "world/ids.hpp"
#include "world/target/findings.hpp"
#include "world/target/truth_grid.hpp"

namespace sim::world::target {

enum class AirsegVariant : std::uint8_t { LATERAL = 0, LOADFACTOR = 1 };  // MDL-TGT-AIRSEG-v1 variants

// Internal constants of the aircraft truth: documented values, not configuration keys (CH05 5.1a.8, 5.2.9).
inline constexpr Time kAircraftTruthStepUs = 50000;        // h_ac, target_model.aircraft.truth_step_us (CH05 5.1a.8)
// v_min, target_model.aircraft.min_speed_mps (CH05 5.2.9), defined once in core/constants.hpp
inline constexpr double kAircraftMinSpeedMps = sim::constants::AIRCRAFT_MIN_SPEED_MPS;
inline constexpr double kAircraftLevelVzTolMps = 1.0e-6;   // epsilon_vz, target_model.aircraft.level_vz_tol_mps (5.2.9)

// target_model.aircraft.* keys of CH05 5.2.9; defaults are the spec defaults. Range checks of single keys belong to
// configuration validation (stage S2) and are not repeated here. The transition times are fixed times (EQ-05-017).
struct AircraftModelParams {
  AirsegVariant variant = AirsegVariant::LATERAL;
  Time rise_us = 1900000;               // tau_r
  Time overshoot_us = 1500000;          // tau_o
  Time fall_us = 3500000;               // tau_f
  double lat_limit_mps2 = 68.64655;     // a_lat,max = 7 g0
  double lon_limit_mps2 = 19.6133;      // a_lon,max = 2 g0
};

// EQ-05-016: lateral acceleration of an 'n-g turn' under the run's MDL-TGT-AIRSEG-v1 variant.
double ng_accel(AirsegVariant variant, double n);
// The rule on the load factor of a scenario turn (5.2.6): a(n) must be positive, so n > 0 (LATERAL) or n > 1
// (LOADFACTOR). nullptr if n meets it, else the end of the message "n_g = <n> is ...".
const char* ng_fault(AirsegVariant variant, double n);

// ---------------------------------------------------------------------------------------------------------------
// Control channels (EQ-05-011) and their composition (CH10 EQ-10-007)
// ---------------------------------------------------------------------------------------------------------------

struct Breakpoint {
  Time t_us;     // microseconds relative to t_spawn (CH10 EQ-10-005)
  double value;  // a_t, a_h in m/s^2, q in rad/s
};
using Channel = std::vector<Breakpoint>;  // times strictly increasing

// EQ-05-011: c_0 before the first breakpoint, linear between breakpoints, c_{N-1} after the last; 0 if empty.
// Operation order of 5.2.2: c_i at t = t_i, else c_i + (c_{i+1} - c_i) * w with w = double(t - t_i) / double(t_{i+1} - t_i).
double channel_value(const Channel& c, Time t_rel_us);

// Exact integral of EQ-05-011 over [t0, t1] (unit * s): trapezoids between the breakpoints and the constant ends,
// summed in ascending time order. Used by LEVEL (EQ-05-019).
double channel_integral(const Channel& c, Time t0_rel_us, Time t1_rel_us);

// Value of one expanded macro: linear between its breakpoints, 0 before the first and after the last (EQ-10-007).
double macro_value(const Channel& m, Time t_rel_us);

// CH10 EQ-10-007: c = ((c_exp + c_1) + c_2) + ... evaluated on the union of all breakpoint times, macros in list order.
Channel compose_channel(const Channel& explicit_bp, const std::vector<Channel>& macros);

// ---------------------------------------------------------------------------------------------------------------
// Macros (EQ-05-017, EQ-05-019); times relative to t_spawn
// ---------------------------------------------------------------------------------------------------------------

enum class MacroKind : std::uint8_t { TURN = 0, PITCH_TRI = 2, PITCH_TRAP = 3 };

struct Macro {
  MacroKind kind = MacroKind::TURN;
  Time t[4] = {0, 0, 0, 0};  // TURN: t_on, t_off. PITCH-TRI: t0, tp, t1. PITCH-TRAP: t0..t3
  int dir = +1;               // TURN: +1 right, -1 left
  double a_pl_mps2 = 0.0;     // TURN: plateau (a(n) of EQ-05-016 when the scenario gave n_g)
  bool peak = false;          // TURN: peak form
  double a_pk_mps2 = 0.0;     // TURN with peak
  double angle_rad = 0.0;     // PITCH: dgamma (when level is false)
  bool level = false;         // PITCH: LEVEL
};

Macro make_turn(Time t_on_us, Time t_off_us, int dir, double a_pl_mps2);                       // no peak
Macro make_turn_peak(Time t_on_us, Time t_off_us, int dir, double a_pl_mps2, double a_pk_mps2);
Macro make_pitch_tri(Time t0_us, Time tp_us, Time t1_us, double dgamma_rad);
Macro make_pitch_trap(Time t0_us, Time t1_us, Time t2_us, Time t3_us, double dgamma_rad);
Macro make_level(Macro pitch);  // the same PITCH macro with dgamma = LEVEL

// EQ-05-017 breakpoints of one TURN (relative times) with the transition times tau_r, tau_o, tau_f of prm.
Channel expand_turn(const Macro& turn, const AircraftModelParams& prm);

// EQ-05-019 breakpoints of one PITCH macro with a known dgamma.
Channel expand_pitch(const Macro& pitch, double dgamma_rad);

struct ExpandedChannels {
  Channel a_t, a_h, q;
};

// The time rules of the breakpoint lists and macros of one aircraft (CH05 5.2.2, CH10 10.3.3). The times of a list are
// nonnegative and strictly increasing, the times of a macro nonnegative (expand_macros checks their order). Each time
// stays in the time range (CH03 3.1.1) when t_spawn_us is added, a turn's t_on also with its rise and overshoot times
// and its t_off with its fall time. Each list and each macro that breaks a rule gives one E-CFG SCN_MACRO finding, for
// its first bad time; the return value is false if there was any.
bool check_maneuver_times(const AircraftModelParams& prm, Time t_spawn_us, const Channel& a_t, const Channel& a_h,
                          const Channel& q, const std::vector<Macro>& macros, Findings& findings, TargetId tid);

// Scenario interpretation of the segments of one aircraft (CH05 5.2.2, 5.2.7; CH10 10.3.3): checks the times
// (check_maneuver_times relative to spawn; after a fault nothing is expanded), resolves LEVEL (EQ-05-019, t0
// ascending), expands every macro, checks the macro conditions and composes each channel by EQ-10-007. Violations are
// E-CFG SCN_MACRO findings; the return value is false if any was found. gamma0_rad is the declared initial path angle.
bool expand_macros(const AircraftModelParams& prm, double gamma0_rad, const Channel& a_t,
                   const Channel& a_h, const Channel& q, const std::vector<Macro>& macros, ExpandedChannels& out,
                   Findings& findings, TargetId tid);

// ---------------------------------------------------------------------------------------------------------------
// Resolved aircraft motion and its truth
// ---------------------------------------------------------------------------------------------------------------

struct AircraftInit {          // CH05 5.2.4 (target.segments.*), angles already in rad (EQ-04-012)
  double x0_m = 0.0;
  double y0_m = 0.0;
  double alt_m = 0.0;          // h_0
  double speed_mps = 0.0;      // v_0
  double course_rad = 0.0;     // chi_0
  double path_angle_rad = 0.0; // gamma_0
};

struct WeaveSpec {             // MDL-TGT-AIRRAND-v1:WEAVE (5.4.4); times relative to t_spawn
  double amp_radps = 0.0;      // A_w
  double freq_radps = 0.0;     // omega_w
  double phase_rad = 0.0;      // theta_0
  Time start_us = 0;           // t_w
  Time end_us = 0;             // t_w^end
};

struct AircraftMotion {        // the resolved scenario's AIRCRAFT-SEGMENTS target: channels only (no macros)
  AircraftInit init;
  Channel a_t, a_h, q;         // relative breakpoints
  std::optional<WeaveSpec> weave;  // a_h = channel + EQ-05-027 term inside [t_w, t_w^end)
};

struct AircraftBuildOptions {
  bool closed_form = true;     // false: every segment on the RK4 grid (test harness of TV-TGT-005/006; no config key)
  std::size_t cache_blocks = TruthGrid::kDefaultCacheBlocks;
};

struct Controls {
  double a_t;
  double a_h;
  double q;
};

// Scenario checks over every grid node, the start of closed segments and the end of FLAT straight lines (5.2.3, 5.2.8,
// 5.10).
struct AircraftChecks {
  double min_alt_m;
  double min_speed_mps;
  double max_abs_gamma_rad;
  double max_an_mps2;           // a_n = sqrt(a_h^2 + (v q)^2) (EQ-05-021)
  double max_abs_at_mps2;
  // The first checked time (a grid node, the start of a closed segment or the end of a FLAT straight line) with an
  // altitude below 0 by more than its margin (SCN_ALT_NEG). On a FLAT straight line it can be later than the ground
  // crossing.
  Time first_alt_neg_us = -1;
  Time first_domain_us = -1;    // first time with v < v_min, |gamma| > 80 deg or a non-finite state (SCN_AIRCRAFT_DOMAIN)
  Time first_limit_us = -1;     // first time with v < v_min or |gamma| > 80 deg (part of SCN_AIRCRAFT_DOMAIN)
  Time first_airlim_us = -1;    // first time with a class-limit violation (W-AIRLIM)
  Time first_nonfinite_us = -1; // first checked time with a position, velocity or acceleration that is not finite (same)
};

enum class SegmentForm : std::uint8_t { RK4 = 0, FLAT_LINE = 1, FLAT_TURN = 2, SPHERE_ROTATION = 3 };

class AircraftTruth final : public ISegmentModel {
 public:
  // Builds the truth of one aircraft on [t_spawn, t_end] (t_end = t_end^decl, 5.1a.1): breakpoint segments
  // (EQ-05-002), the closed-form decision (5.2.5) and one pass over every node, which also makes the checks.
  AircraftTruth(const AircraftModelParams& prm, const geo::Site& site, geo::EarthVariant earth, const AircraftMotion& motion,
                Time t_spawn_us, Time t_end_us, const AircraftBuildOptions& opts = {});

  // Site ENU state at t_us, clamped to [t_spawn, t_end] (5.1.3).
  Kin query_enu(Time t_us) const;

  // ISegmentModel
  Vec<3> accel(std::size_t seg, double tau_s, const State6& y) const override;
  Kin closed_state(std::size_t seg, Time t_rel_us) const override;

  Controls controls(std::size_t seg, double tau_s, const State6& y) const;
  double altitude_m(const Vec<3>& p_enu) const;       // FLAT: z + h_site, CURVED-SPHERE: r - R_G (5.2.1)
  double course_rad(const Vec<3>& p_enu, const Vec<3>& v_enu) const;  // 5.2.1 course of e_h, from local north
  double path_angle_rad(const Vec<3>& p_enu, const Vec<3>& v_enu) const;

  const AircraftChecks& checks() const { return checks_; }
  // Adds the findings of the checks: SCN_ALT_NEG, SCN_AIRCRAFT_DOMAIN (E-CFG), SCN_AIRLIM (W-AIRLIM, once).
  void report(Findings& out, TargetId tid) const;

  const TruthGrid& grid() const { return grid_; }
  SegmentForm segment_form(std::size_t seg) const { return segs_[seg].form; }
  Time t_spawn_us() const { return t_spawn_us_; }
  Time t_end_us() const { return t_end_us_; }
  const State6& initial_state() const { return y0_; }

 private:
  struct Seg {
    Time b_us;
    Time e_us;
    double len_s;            // sec(b_{j+1} - b_j)
    double at0, at1, ah0, ah1, q0, q1;  // channel values at b_j and b_{j+1} (EQ-05-011 at the integer breakpoints)
    bool weave;
    double weave_off_s;      // sec(b_j - t_w) (5.1a.2)
    SegmentForm form;
    // closed-form data (5.2.5)
    Vec<3> p_s, v_s;         // start position and (levelled) velocity
    double speed;            // v_s
    double a_h;              // constant a_h of the segment
    double chi_s;            // FLAT_TURN: start course
    double omega_s;          // FLAT_TURN: a_h / v_s
    Vec<3> w0;               // SPHERE_ROTATION: p_s - c_G
    Vec<3> omega;            // SPHERE_ROTATION: rotation vector
    double omega_norm;
    Vec<3> k_cross_w0;       // k x w0
    Vec<3> k_dot_w0_k;       // k (k . w0)
  };

  struct Frame;
  Frame frame(const State6& y) const;
  double interp(double c0, double c1, double tau_s, double len_s) const;
  void make_closed(Seg& s, const State6& y_start) const;
  void check_state(Time t_us, const Kin& k, double a_t, double a_h, double q, bool check_gamma);

  class Sink;

  AircraftModelParams prm_;
  geo::Site site_;
  geo::EarthVariant earth_;
  AircraftMotion motion_;
  Time t_spawn_us_;
  Time t_end_us_;
  Vec<3> c_g_;              // sphere centre in site ENU (0, 0, -(R_G + h_site)) (EQ-04-022)
  State6 y0_;
  std::vector<Seg> segs_;
  TruthGrid grid_;
  AircraftChecks checks_{};
};

// Initial state of EQ-05-012 (site ENU).
State6 aircraft_initial_state(const AircraftInit& init, const geo::Site& site, geo::EarthVariant earth);

}  // namespace sim::world::target
