// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/eval_config.hpp (sim_eval). The resolved evaluation settings the evaluator is built from: the evaluation.*
// keys of CH11 11.2 - 11.9 and the keys of other parts that CH11 reads (CH11 11.0.3 input table), and the internal
// constants of CH11 that are no configuration keys. The run assembler fills one EvaluatorConfig from the resolved
// configuration (CH02 2.4.6 member 6); the evaluator reads nothing else of it.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "core/time.hpp"
#include "world/ids.hpp"
#include "world/radar/pattern.hpp"        // PatternParams (MDL-RAD-PATTERN-v1)
#include "world/radar/radar_params.hpp"   // PatternVariant, AngleArg, PatternNorm (MDL-RAD-PATTERN-v1)

namespace sim::eval {

// Internal constants of CH11 (no configuration keys; a configuration file that names one is refused as unknown).
inline constexpr Time kEvalGridUs = 50000;        // evaluation.grid_us, Delta_E (CH11 11.3 internal constants)
inline constexpr double kBwText0Deg = 1.6;        // evaluation.lost.bw_text0_deg, theta_T of TEXT (CH11 11.4)

// Registry defaults of two REFERENCE keys (CH11 11.2 and 11.9 key tables).
inline constexpr std::int64_t kMisassocCountDefault = 3;   // evaluation.misassoc_count (M_sw), ADR-1112
inline constexpr double kGospaCutoffDefaultM = 2362.5;     // evaluation.gospa.c_m (c_G = rho_g G_r), ADR-1113

enum class SampleVariant : std::uint8_t { GRID_PREDWELL_EVENT, POST_UPDATE };      // MDL-EVL-SAMPLE-v1
enum class LostVariant : std::uint8_t { AXIS, ANGULAR };                           // MDL-EVL-LOST-v1
enum class BwSource : std::uint8_t { MODEL, TEXT };                                // evaluation.lost.bw_source
enum class CovexitRule : std::uint8_t { CENSOR, GRACE };                           // evaluation.fail.covexit_rule
enum class AccSampleSet : std::uint8_t { MAINTAINED, PRE_FAILURE };                // evaluation.acc.sample_set
enum class CostSampleSet : std::uint8_t { MAINTAINED, ALL };                       // evaluation.cost.sample_set
enum class PointingVariant : std::uint8_t { LOOK_START, REQUEST_TIME };            // MDL-RRM-POINTING-v1

// One scenario target as the evaluator needs it beyond ITargetSim (CH11 11.0.3, "scenario resolution" row; CH02
// 2.4.6: every scenario target, TargetId strictly ascending). The list is also the evaluator's target registry.
struct EvalTargetInfo {
  world::TargetId id;
  std::string class_id;     // track_class.<class> name (CH07 7.13.1 cls.id)
  double weight;            // track_class.<class>.weight (omega_i, EQ-11-024)
};

// T_cm of EQ-11-002: (n_init - 1 + m_c) T_min + k_h t_d + t_sw. T_min is the resolved radar.min_set_interval_us, the
// spacing the resource manager keeps between the host looks of a track (CH08 EQ-08-030; 100 000 us nominal), so that
// T_cm stays the earliest possible confirmation. m_c is 0 (IMMEDIATE), 1 (EXISTENCE) or track_mgmt.confirm.m
// (M-OF-N). core::kTimeOverflow (-1) when a term leaves the time_add / time_mul domain.
constexpr Time confirm_min_time_us(std::int64_t n_init, std::int64_t m_c, std::int64_t k_h, Time t_min_us, Time t_d_us,
                                   Time t_sw_us) noexcept {
  const Time slots = core::time_mul(n_init - 1 + m_c, t_min_us);
  return core::time_add(core::time_add(slots, core::time_mul(k_h, t_d_us)), t_sw_us);
}

struct EvaluatorConfig {
  // Run and radar timing (CH03, CH06).
  Time t_end_us = 0;                                // T_end
  Time t_d_us = 1000;                               // radar.dwell_time_us
  Time t_sw_us = 0;                                 // beam switch time
  Time t_cm_us = 0;                                 // EQ-11-002, see confirm_min_time_us
  double rho_s = 0.0;                               // declared search occupancy (CH08 8.8)
  double pt_w = 1.0e6;                              // P_t
  double tau_e_s = 93.6e-6;                         // tau_e(w) of radar.waveform.id
  std::uint8_t waveform_id = 8;                     // radar.waveform.id (w_i = w, EQ-11-001)
  geo::GeoConfig geo{};                             // coverage function inputs (CH04 EQ-04-038)
  // The run's antenna pattern for the pointing loss L_p of EQ-11-020: the variant, angle argument, norm and the
  // resolved parameters N, c_N and theta_sq0 of the pattern the sensor uses (CH06 6.4.6 pointing_loss_db).
  world::radar::PatternVariant pattern = world::radar::PatternVariant::BLAIR_PI;
  world::radar::AngleArg angle_arg = world::radar::AngleArg::BE_SEPARABLE;
  world::radar::PatternNorm pattern_norm = world::radar::PatternNorm::PUBLISHED;
  world::radar::PatternParams pattern_params{};
  PointingVariant pointing = PointingVariant::LOOK_START;

  // MDL-EVL-SAMPLE-v1, MDL-EVL-LOST-v1, MDL-EVL-FAIL-v1.
  SampleVariant sample = SampleVariant::GRID_PREDWELL_EVENT;
  // test.eval.prepoint_off: the switch of the [test] section, outside the registry and the schema, present only in a
  // configuration of meta.purpose = TEST (CH10 10.2.1 row 23a, CH11 11.3 application order of the pre-pointing
  // judgement); it turns the PREPOINT instants off.
  bool prepoint_off = false;
  LostVariant lost = LostVariant::AXIS;
  BwSource bw_source = BwSource::MODEL;
  double range_gates = 1.5;                         // evaluation.lost.range_gates (rho_g)
  double gate_len_m = 1575.0;                       // evaluation.lost.gate_len_m (G_r)
  double vis_range_m = 775.0;                       // evaluation.fail.vis_range_m (h_V)
  double vis_bw_frac = 0.5;                         // evaluation.fail.vis_bw_frac (f_V)
  CovexitRule covexit_rule = CovexitRule::CENSOR;
  Time covexit_grace_us = 0;                        // evaluation.fail.covexit_grace_us (h_C), GRACE only

  // MDL-EVL-ASSIGN-v1 (variant PROVENANCE).
  std::int64_t misassoc_count = kMisassocCountDefault;   // evaluation.misassoc_count (M_sw), [1, 100]
  double assign_thr = 1.0;                          // A_th
  double diverge_thr = 1.0;                         // D_th

  // MDL-EVL-ACC-v1, MDL-EVL-COST-v1, MDL-EVL-RT-v1, MDL-EVL-GOSPA-v1.
  AccSampleSet acc_sample_set = AccSampleSet::MAINTAINED;
  std::vector<double> maneuver_thr_mps2{5.0, 1.0};  // a_th, 1 - 4 elements
  Time maneuver_hold_us = 0;                        // h_M
  CostSampleSet cost_sample_set = CostSampleSet::MAINTAINED;
  double c1_time_weight_w = 1000.0;
  double c2_time_weight_w = 100000.0;
  std::vector<double> rt_quantiles{0.5, 0.95, 0.99};  // evaluation.rt.quantiles
  bool gospa_enable = false;                        // evaluation.gospa.enable
  double gospa_c_m = kGospaCutoffDefaultM;          // evaluation.gospa.c_m (c_G)

  std::vector<EvalTargetInfo> targets;              // every scenario target, TargetId strictly ascending
};

}  // namespace sim::eval
