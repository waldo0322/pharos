// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/scenario/generator.hpp (sim_world). MDL-SCN-MIXGEN-v1:BLAIR-SPEC (CH10 10.4): Algorithm
// 10.2 GENERATE for the [[target_group]] elements of kind AIRCRAFT, with the per-parameter streams
// RNG(M, r, 1 SCENARIO, TargetId, j) (EQ-10-014, 10.4.1 index table), the ground point of CH05 EQ-05-063 in the
// 10.4.1 operation order, the spawn check S and the minimum-separation check M of EQ-10-015 with the redraw bundles
// S {1, 2, 3} and M {1, 2, 3, 5}, MARKOV-CT with the type-bound acceleration cap (5.11.2), SCN_REDRAW_LIMIT, the
// member fields (with the per-target defaults of fill) and origin of 10.4.4, and the group statistics of manifest
// scenario.groups. The group checks of 10.3.7: SCN_GEN_PARAM, SCN_TRACK_CLASS, and SCN_TARGET_NAME for a repeated
// group name or a member name another target has.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/serial/toml_tree.hpp"
#include "world/scenario/s3_checks.hpp"
#include "world/scenario/scenario.hpp"

namespace sim::world::scenario {

// Parameter indices j of the 10.4.1 table. Index 7 is reserved (no stream; the class of every member is the
// group's track_class).
enum ParamIndex : std::uint64_t {
  kParamSpawn = 0, kParamRange = 1, kParamBearing = 2, kParamAlt = 3, kParamSpeed = 4, kParamCourse = 5,
  kParamType = 6 };

// EQ-10-014: x = x_lo + (x_hi - x_lo) u; i = min(floor(u K), K - 1); t_spawn = llround(t_a + (t_b - t_a) u).
double draw_continuous(double lo, double hi, double u);
std::size_t draw_choice(double u, std::size_t k);
std::int64_t draw_spawn(std::int64_t t_a, std::int64_t t_b, double u);

// chi_0 = ((alpha_f + B0) + 180) + dchi folded once to [0, 360) (10.4.1).
double member_course_deg(double alpha_f_deg, double b0_deg, double dchi_deg);

struct GroundPoint {
  bool ok = false;  // false: the cosine of EQ-05-063 is outside [-1, 1]
  double x0_m = 0.0;
  double y0_m = 0.0;
};
// EQ-05-063 in the 10.4.1 operation order (CURVED-SPHERE: a = RG + h0, b = RG + hs, c = ((a a + b b) - R0 R0) /
// ((2 a) b), s0 = RG acos(c); FLAT: d = h0 - hs, s0 = sqrt(R0 R0 - d d); alpha0 = (alpha_f + B0) K_d2r).
GroundPoint ground_point(bool flat, double rg_m, double hs_m, double alpha_f_deg, double r0_m, double b0_deg, double h0_m);

// Algorithm 10.2 for every group of C in file order, after the explicit targets are in ctx. Appends the accepted
// members to ctx, and one GroupStats per group and one MemberRecord per member. Stops between members when
// ctx.stop_requested() (CH10 10.1.5).
void generate_groups(S3Context& ctx, const serial::TomlValue& c, std::vector<GroupStats>& stats,
                     std::vector<MemberRecord>& members);

}  // namespace sim::world::scenario
