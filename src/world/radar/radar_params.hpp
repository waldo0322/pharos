// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/radar_params.hpp (sim_world). The radar values of CH06: the defaults of the reference keys (layer
// REFERENCE, 6.2 - 6.8), the internal constants, the hexadecimal constants CH06 asks for, the model variants and the
// per-run radar configuration that the sensor reads.

#include <cstdint>
#include <optional>
#include <vector>

#include "core/constants.hpp"
#include "core/messages.hpp"  // core::Combine

namespace sim::world::radar {

// ---------------------------------------------------------------------------------------------------------------------
// Defaults of the reference keys of CH06 (registry defaults). The keys are locked to these values; a configuration that
// declares another value runs with it and the resolver marks the run REFERENCE_CHANGED (CH06 6.2). The exceptions,
// E-CFG: radar.omega0_db other than its default, radar.waveform.id other than 8, a waveform-table array element other
// than its default and k >= 6 (6.2, 6.3; check_radar_config).
inline constexpr double kPtW = 1.0e6;                  // radar.pt_w (P_t)
inline constexpr double kGainLin = 4752.0;             // radar.gain_lin (G_t = G_r)
inline constexpr double kWavelengthM = 0.075;          // radar.wavelength_m (lambda)
inline constexpr double kPropFactorLin = 1.0;          // radar.prop_factor_lin (F_t = F_r)
inline constexpr double kLossTotLin = 144.5;           // radar.loss_tot_lin (L_tot)
inline constexpr double kT0K = 290.0;                  // radar.t0_k (T_0)
inline constexpr double kNoiseFigureLin = 2.0;         // radar.noise_figure_lin (F_n)
inline constexpr double kOmega0Db = 257.6;             // radar.omega0_db: record value of PUBLISHED (the code uses
                                                       // kOmega0Published); another value is E-CFG
inline constexpr double kStcRangeM = 30000.0;          // radar.stc.range_m (R_stc)
inline constexpr std::int64_t kStcExponent = 3;        // radar.stc.exponent
inline constexpr std::int64_t kDwellTimeUs = 1000;     // radar.dwell_time_us (t_min)
inline constexpr int kMaxDwellsPerLook = 5;            // radar.max_dwells_per_look (k_max): default and upper bound,
                                                       // 1 <= k <= 5 (6.3; k >= 6 is E-CFG)
inline constexpr std::int64_t kElemPerSide = 55;       // radar.n_elem (N in EQ-06-016)
inline constexpr double kPatternNormConst = 1.43;      // radar.pattern.norm_const_lin (c_N)
inline constexpr double kSquint0Deg = 0.9;             // radar.pattern.squint0_deg (theta_sq0), converted by EQ-04-012
inline constexpr double kKm0PerRad = 48.0;             // radar.monopulse.km0_prad (k_m0)
inline constexpr double kRatioMax = 2.0;               // radar.monopulse.r_max_lin (r_max)
inline constexpr double kTrackGateHalfM = 775.0;       // radar.range.track_gate_half_m (h_g)
inline constexpr int kWaveformId = 8;                  // radar.waveform.id (another value is E-CFG, ADR-0018)

// Internal constants (not configuration keys; the "Internal constants" tables of CH06 6.2 and 6.6a).
inline constexpr double kBoltzmannJpk = 1.38e-23;      // radar.k0_jpk (k_0, published value of tab. 2.1; CH06 6.2)
inline constexpr double kFourPiCubedLin = 1984.4;      // radar.four_pi_cubed_lin ((4 pi)^3, tab. 2.1; CH06 6.2)
inline constexpr double kApertureEffLin = 0.5;         // radar.aperture_eff_lin (epsilon_A; CH06 6.2): source data
                                                       // only, no computation reads it (the gain is radar.gain_lin)
inline constexpr double kSameBinWarnLin = 1.0;         // radar.multitgt.samebin_warn_lin (p_warn of W-SAMEBIN, 6.6a)
// |eta_hat| >= 2 records W-MONODOMAIN (EQ-06-052, the source's validity range |eta| < 2); r_max clips the ratio only.
inline constexpr double kMonoDomainLimit = 2.0;

// The literals of CH06 that need a transcendental function are in src/core/constants.hpp (CH06 6.2, CH03 REQ-EXE-023).
inline constexpr double kOmega0Published = sim::constants::OMEGA0_PUBLISHED;  // 10^25.76 correctly rounded (6.2)
inline constexpr double kGaussLossK = sim::constants::K_GAUSS;                // 40 ln2 / ln10 (EQ-06-087, K_GAUSS)
inline constexpr double kLn2 = sim::constants::LN_2;                          // ln 2 of EQ-06-024

// ---------------------------------------------------------------------------------------------------------------------
// Model variants (6.1.2). Default first, except MonopulseVariant, whose default BLAIR_CAL is listed third.
enum class LinkVariant : std::uint8_t { PUBLISHED, EXACT };                       // MDL-RAD-LINK-v1
enum class PatternVariant : std::uint8_t { BLAIR_PI, GAUSS };                     // MDL-RAD-PATTERN-v1
enum class AngleArg : std::uint8_t { BE_SEPARABLE, UV_EXACT };                    // radar.pattern.angle_arg
enum class PatternNorm : std::uint8_t { PUBLISHED, UNIT_BORESIGHT };              // radar.pattern.norm
enum class ScanLossVariant : std::uint8_t { BLAIR, PROJECTED };                   // MDL-RAD-SCANLOSS-v1
enum class MonopulseVariant : std::uint8_t { BLAIR_SIGNAL, GAUSS_249, BLAIR_CAL }; // MDL-RAD-MONOPULSE-v1
enum class SigmaModel : std::uint8_t { BLAIR_249, OFFAXIS };                      // radar.monopulse.sigma_model
enum class RangeVariant : std::uint8_t { GATE_RELATIVE, ABS_GRID, SNR_GAUSS };    // MDL-RAD-RANGE-v1
enum class DopplerVariant : std::uint8_t { MATCHED, RESIDUAL };                   // MDL-RAD-DOPPLER-v1
enum class FalseAlarmVariant : std::uint8_t { OFF, ON };                          // MDL-RAD-FA-v1
enum class MultiTargetVariant : std::uint8_t { SUPERPOSE_ALL, OWN_ECHO };         // MDL-RAD-MULTITGT-v1

// The reference keys of CH06 6.2 - 6.8 that the radar unit reads, at their registry defaults unless the configuration
// declares another value.
struct RadarReference {
  double pt_w = kPtW;                          // radar.pt_w
  double gain_lin = kGainLin;                  // radar.gain_lin
  double wavelength_m = kWavelengthM;          // radar.wavelength_m
  double prop_factor_lin = kPropFactorLin;     // radar.prop_factor_lin
  double loss_tot_lin = kLossTotLin;           // radar.loss_tot_lin
  double t0_k = kT0K;                          // radar.t0_k
  double noise_figure_lin = kNoiseFigureLin;   // radar.noise_figure_lin
  double omega0_db = kOmega0Db;                // radar.omega0_db (checked only)
  double stc_range_m = kStcRangeM;             // radar.stc.range_m
  std::int64_t stc_exponent = kStcExponent;    // radar.stc.exponent
  std::int64_t dwell_time_us = kDwellTimeUs;   // radar.dwell_time_us
  std::int64_t n_elem = kElemPerSide;          // radar.n_elem
  double pattern_norm_const_lin = kPatternNormConst;  // radar.pattern.norm_const_lin
  double pattern_squint0_deg = kSquint0Deg;    // radar.pattern.squint0_deg
  double monopulse_km0_prad = kKm0PerRad;      // radar.monopulse.km0_prad
  double monopulse_r_max_lin = kRatioMax;      // radar.monopulse.r_max_lin
  double track_gate_half_m = kTrackGateHalfM;  // radar.range.track_gate_half_m

  // True when the seven link input keys (radar.pt_w, gain_lin, wavelength_m, prop_factor_lin, loss_tot_lin, t0_k,
  // noise_figure_lin) equal their registry defaults (6.2: then PUBLISHED keeps its Omega_0).
  [[nodiscard]] bool link_inputs_default() const noexcept {
    return pt_w == kPtW && gain_lin == kGainLin && wavelength_m == kWavelengthM && prop_factor_lin == kPropFactorLin &&
           loss_tot_lin == kLossTotLin && t0_k == kT0K && noise_figure_lin == kNoiseFigureLin;
  }
};

// The waveform keys of MDL-RAD-WAVEFORM-v1 (6.3) as resolved. The sensor computes with the fixed table of tab. 2.2
// (waveform.hpp); these values are checked against it (check_radar_config) and not read otherwise.
struct WaveformKeys {
  std::int64_t id = kWaveformId;                                                          // radar.waveform.id
  std::vector<double> tau_e_s{1.35e-6, 2.25e-6, 4.05e-6, 5.85e-6, 11.70e-6, 23.40e-6, 46.8e-6, 93.6e-6};
  std::vector<std::int64_t> n_sub{9, 15, 27, 39, 78, 156, 78, 156};                    // radar.waveform.n_sub
  std::vector<double> dr_m{22.5, 22.5, 22.5, 22.5, 22.5, 22.5, 90.0, 90.0};             // radar.waveform.dr_m
};

// The resolved radar part of a run configuration that the sensor reads (CH06 6.2 - 6.12). Defaults are the CH06 model
// defaults and the registry defaults.
// SPEC-GAP: the spec names the keys but no C++ aggregate for them (core::ResolvedConfig is internal, CH02 2.4.5).
struct RadarConfig {
  LinkVariant link = LinkVariant::PUBLISHED;
  PatternVariant pattern = PatternVariant::BLAIR_PI;
  AngleArg angle_arg = AngleArg::BE_SEPARABLE;
  PatternNorm norm = PatternNorm::PUBLISHED;
  ScanLossVariant scan_loss = ScanLossVariant::BLAIR;
  MonopulseVariant monopulse = MonopulseVariant::BLAIR_CAL;
  SigmaModel sigma_model = SigmaModel::BLAIR_249;
  RangeVariant range = RangeVariant::GATE_RELATIVE;
  DopplerVariant doppler = DopplerVariant::MATCHED;
  FalseAlarmVariant false_alarm = FalseAlarmVariant::OFF;
  MultiTargetVariant multi_target = MultiTargetVariant::SUPERPOSE_ALL;
  core::Combine combine = core::Combine::NCI;  // MDL-RAD-LOOKCOMB-v1 (BLAIR-OR: validation preset)

  int max_dwells_per_look = kMaxDwellsPerLook;  // radar.max_dwells_per_look, 1 - 5
  double range_snr_k_lin = 1.0;                 // radar.range.snr_k_lin (SNR-GAUSS)
  double range_snr_fixed_frac_lin = 0.0;        // radar.range.snr_fixed_frac_lin (SNR-GAUSS)
  RadarReference ref;                           // the other reference keys
  WaveformKeys waveform_keys;                   // checked only
};

}  // namespace sim::world::radar
