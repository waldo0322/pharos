// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/target/rcs_fluct.hpp (sim_world). MDL-TGT-RCSFLUCT-v1 (CH05 5.8.1: Swerling cases and the chi^2_2K
// extension, EQ-05-050 - EQ-05-052) and MDL-TGT-RCSCORR-v1 (5.8.2: look-to-look correlation and the RCS stream keys,
// EQ-05-053 - EQ-05-058). The sensor (CH06) calls sample_look once per look and target with the look's mean RCS
// sigma_bar = query(TargetId, t_ls).rcs_mean_m2 (5.7.1).

#include <cstdint>
#include <map>
#include <span>
#include <vector>

#include <pharos/rng.hpp>
#include <pharos/types.hpp>

#include "world/ids.hpp"
#include "world/target/findings.hpp"

namespace sim::world::target {

enum class RcsFluctVariant : std::uint8_t { SW0 = 0, SW1 = 1, SW2 = 2, SW3 = 3, SW4 = 4 };
enum class RcsCorrVariant : std::uint8_t { INDEPENDENT = 0, OU_GRID = 1 };

// Internal constant: h_c, the correlation grid step of the experimental OU-GRID, target_model.rcs.ou_step_us
// (CH05 5.8.3; not a configuration key).
inline constexpr Time kOuStepUs = 10000;

struct RcsFluctParams {
  RcsFluctVariant fluct = RcsFluctVariant::SW3;         // run variant (MDL-TGT-RCSFLUCT-v1)
  RcsCorrVariant corr = RcsCorrVariant::INDEPENDENT;    // run variant (MDL-TGT-RCSCORR-v1)
  double tau_c_s = 0.0;                                 // target.rcs.tau_c_s (OU-GRID)
};

// The per-target key of 5.8.3 (target.rcs.tau_c_s). The variants stay per run (CH05 5.1.1, 00 0.6.3).
struct RcsTargetParams {
  double tau_c_s = 0.0;
};
RcsFluctParams with_target(const RcsFluctParams& run, const RcsTargetParams& tgt);

double rcs_dof(const RcsFluctParams& p);       // K of EQ-05-051 (0 for SW0)
bool rcs_is_pulse(const RcsFluctParams& p);    // pulse-type look-internal correlation (SW2, SW4)

// Combination rules of 5.8.2 (CFG_COMBINATION) and required values (CFG_REQUIRED).
bool check_rcs_params(const RcsFluctParams& p, Findings& findings);

class RcsSampler {
 public:
  // p: the run's variants and the target.rcs.tau_c_s value used for targets without set_target.
  RcsSampler(const RcsFluctParams& p, std::uint64_t master, std::uint64_t run, rng::DrawSlot* slot = nullptr);

  // Declares target tid's own target.rcs.tau_c_s (5.8.3); call before the target's first look.
  void set_target(TargetId tid, const RcsTargetParams& tp);

  // RCS samples sigma_i (i = 0 .. k-1, out.size() = k) of one look of target tid.
  //   INDEPENDENT: ell = illumination count of the target before this look (CH06 MDL-RAD-MULTITGT-v1).
  //   OU-GRID:     the grid cell n(t_ls) = max(0, floor((t_ls - t_spawn) / h_c)) (EQ-05-057; cell 0 for a look that
  //                starts before the spawn); ell is not used.
  void sample_look(TargetId tid, std::uint64_t ell, Time t_spawn_us, Time t_ls_us, double sigma_bar, std::span<double> out);

  // OU-GRID: sigma_n of EQ-05-055 for mean sigma_bar at grid index n >= 0 (values cached per target, 5.8.2).
  double ou_sigma(TargetId tid, std::int64_t n, double sigma_bar);

 private:
  struct Derived {   // values made once per run (or per target with set_target)
    double k = 0.0;     // K
    bool pulse = false; // pulse-type look-internal correlation
    int k_int = 0;      // K for OU-GRID (a positive integer)
    double ou_a = 0.0;  // a = exp(-h_c / (2 tau_c)) (5.8.2)
    double ou_b = 0.0;  // b = sqrt(1 - a^2)
  };
  struct OuTarget {
    std::int64_t n = -1;                 // grid index of z (-1: nothing computed yet)
    std::vector<double> re, im;          // z_{j,n}, j = 1..K
    std::vector<std::vector<double>> cps;  // z at n = 0, 4096, 8192, ... (re then im)
  };
  Derived derive(const RcsFluctParams& p) const;
  const Derived& of(TargetId tid) const;
  void ou_advance(const Derived& d, TargetId tid, std::int64_t& n, std::vector<double>& re, std::vector<double>& im) const;
  double ou_sum(const std::vector<double>& re, const std::vector<double>& im) const;

  RcsFluctParams p_;
  std::uint64_t master_;
  std::uint64_t run_;
  rng::DrawSlot* slot_;
  Derived run_values_;
  std::map<TargetId, Derived> target_values_;
  std::map<TargetId, OuTarget> ou_;
};

}  // namespace sim::world::target
