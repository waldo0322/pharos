// SPDX-License-Identifier: MIT
// src/control/tracker/tracker_config.hpp (sim_control, internal). The resolved CH07 parameters and variants
// (tables of 7.2.5, 7.3.7, 7.4.7, 7.6, 7.6.8, 7.7.4, 7.7.5, 7.8.4, 7.9.7, 7.10.4) with the spec defaults, the
// internal constants of CH07 (layer INTERNAL: no configuration keys), and the read-only radar constants the tracker
// needs (RadarInfo, read through plugin::RadarView in the product).
// SPEC-GAP: CH07 names no file for its parameter structure; the keys are grouped here as plain structs, one member
// per key, which the resolved-config -> unit-config step of the run assembler fills (CH02 2.4.5).
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>

#include <pharos/geo_types.hpp>
#include <pharos/plugin_api.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "core/constants.hpp"
#include "core/errors.hpp"

namespace sim::control {

// Internal constants of CH07: the values of its internal-constant tables, read by no configuration step. Delta_l of
// EQ-07-052 (track_mgmt.pdest.conf_one_sided = 0.90) is sim::constants::PDEST_DELTA_L of core/constants.hpp (CH03
// 3.7.2, CH07 7.9.7).
inline constexpr double kCwnaDtRefS = 1.0;          // tracker.motion.cwna_dt_ref_s: Delta_ref of EQ-07-017 (7.3.7)
inline constexpr double kMuFloor = 1.0e-9;          // tracker.imm.mu_floor: mode probability floor, EQ-07-030 (7.4.7)
// track_mgmt.exist.p_clamp: epsilon_p of EQ-07-045 (7.8.4), defined once in core/constants.hpp
inline constexpr double kExistPClamp = sim::constants::EXIST_P_CLAMP;
inline constexpr double kPdestRefRangeM = 100000.0;   // track_mgmt.pdest.ref_range_m: R_ref of EQ-07-048 (7.9.7)
inline constexpr int kPdestRefWaveform = 8;           // track_mgmt.pdest.ref_waveform (7.9.7)
inline constexpr double kPdestULoDb = -10.0;          // track_mgmt.pdest.u_lo_db: lower end of [u_lo, u_hi] (7.9.4)
inline constexpr double kPdestUHiDb = 50.0;           // track_mgmt.pdest.u_hi_db: upper end (7.9.4)
inline constexpr double kPdestTolDb = 1.0e-4;         // track_mgmt.pdest.tol_db: Brent and bisection tolerance (7.9.4)
inline constexpr double kPdestSnrClampLo = 0.01;      // track_mgmt.pdest.snr_clamp_lo_lin: lower end of R-bar (EQ-07-048)
inline constexpr double kPdestSnrClampHi = 1.0e6;     // track_mgmt.pdest.snr_clamp_hi_lin: upper end of R-bar (EQ-07-048)
inline constexpr Time kCheckPeriodUs = 50000;         // track_mgmt.check_period_us: TM_TICK period (7.10.3, 7.10.4)
inline constexpr double kCoverageRangeMarginM = 0.0;  // track_mgmt.coverage_range_margin_m: m_r of EQ-07-059 (7.11)

inline constexpr int kMaxModes = 3;                   // largest n_M of the mode sets of 7.4.1

enum class RangePerLook : std::uint8_t { FIRST_DWELL = 0, ALL_DWELLS = 1 };       // tracker.meas.range_per_look
enum class NoiseTime : std::uint8_t { DWNA = 0, CWNA = 1 };                       // MDL-TRK-MOTION-v1 variant
enum class CtSigmaBasis : std::uint8_t { TOTAL = 0, LON = 1 };                    // track_class.<c>.ct_sigma_basis
enum class ModeSet : std::uint8_t { CV_CT = 0, CV_CA = 1, CV_CT_CA = 2, CV = 3 }; // MDL-TRK-IMM-v1 variant
enum class MixingRule : std::uint8_t { AUGMENT_OWN = 0, ZERO_FILL = 1 };          // tracker.imm.mixing
// MDL-TRK-GATE-v1 variant (7.6, EQ-07-064): MODE-UNION (default), COMBINED (validation), COMMON-MAX (experimental).
enum class GateForm : std::uint8_t { MODE_UNION = 0, COMBINED = 1, COMMON_MAX = 2 };
enum class AssocVariant : std::uint8_t { GNN = 0, IPDA_PDA = 1 };                 // MDL-TRK-ASSOC-v1 variant
enum class AssocCost : std::uint8_t { MAHAL = 0, MAHAL_LOGDET = 1 };              // tracker.assoc.cost
enum class ConfirmVariant : std::uint8_t { IMMEDIATE = 0, M_OF_N = 1, EXISTENCE = 2 };  // MDL-TRK-CONFIRM-v1
enum class PdEstVariant : std::uint8_t { CMLE_LB = 0, MEDIAN5 = 1, DESIGN = 2 };  // MDL-TRK-PDEST-v1 variant
enum class PdFluct : std::uint8_t { SW3 = 0, SW1 = 1 };                           // track_mgmt.pdest.fluct
enum class DeleteRule : std::uint8_t { EXISTENCE = 0, COUNT_K = 1, SCORE = 2, NO_UPDATE = 3 };  // MDL-TRK-DELETE-v1
enum class BeamSpacing : std::uint8_t { BEAMWIDTH = 0, DECLARED = 1 };            // cue.beam_spacing_mode (CH05)

// track_class.<class>.* (7.3.7). Defaults are the aircraft class.
struct ClassParams {
  ClassId id{};
  double a_lat_max_mps2 = 68.64655;
  double a_lon_max_mps2 = 19.6133;
  double v_min_mps = 251.0;
  double v_max_mps = 457.0;
  double cv_sigma_frac = 0.02;     // kappa_CV
  double man_sigma_frac = 0.5;     // kappa_M
  double omega_tau_s = 2.0;        // T_omega
  double weight = 1.0;
  CtSigmaBasis ct_sigma_basis = CtSigmaBasis::TOTAL;
  std::int8_t dwells = 1;          // track_class.<class>.dwells (CH08/CH10); initial k_decl of the class's tracks
};

struct TrackerConfig {
  // 7.2.5
  RangePerLook range_per_look = RangePerLook::FIRST_DWELL;
  // 7.3.7
  NoiseTime noise = NoiseTime::DWNA;
  // 7.4.7
  ModeSet mode_set = ModeSet::CV_CT;
  double sojourn_cv_s = 30.0;
  double sojourn_ct_s = 10.0;
  double sojourn_ca_s = 10.0;
  MixingRule mixing = MixingRule::AUGMENT_OWN;
  double zero_fill_var_omega = 0.0304617419787;
  double zero_fill_var_acc = 100.0;
  double single_cv_sigma_mps2 = 0.0;   // required with ModeSet::CV
  // 7.6 (MDL-TRK-GATE-v1), 7.6.8
  GateForm gate_form = GateForm::MODE_UNION;
  double gate_gamma = 16.0;            // tracker.gate.gamma: gamma_3 of EQ-07-032, the key value as the threshold
  bool opportunistic = true;
  double nonassign_cost_frac = 0.5;
  AssocCost cost = AssocCost::MAHAL;
  AssocVariant assoc = AssocVariant::GNN;
  bool false_alarms_on = false;        // MDL-RAD-FA-v1 (CH06); decides EQ-07-043 or EQ-07-044
  // 7.7.4, 7.7.5
  ConfirmVariant confirm = ConfirmVariant::IMMEDIATE;
  std::int64_t init_dwells = 1;
  std::int64_t n_init = 8;
  std::int64_t init_max_looks = 12;
  double vel_prior_sigma_frac = 1.0;
  std::int64_t confirm_m = 2;
  std::int64_t confirm_n = 3;
  double p_confirm = 0.95;
  double p_init = 0.8;
  double p0 = 1.0 - kExistPClamp;      // track_mgmt.p0; default 1 - epsilon_p (7.7.5)
  BeamSpacing beam_spacing = BeamSpacing::BEAMWIDTH;
  double cue_beam_spacing_rad = 0.0;   // cue.beam_spacing_rad (DECLARED)
  // 7.8.4
  double lambda_per_s = 5.0e-4;
  double tau_del = 0.1;
  double exist_pg = 0.99;              // track_mgmt.exist.pg: P_G of EQ-07-035, -042, -044, -056
  // 7.9.7
  PdEstVariant pdest = PdEstVariant::CMLE_LB;
  std::int64_t pdest_window = 20;
  double pd_cap = 0.99;
  PdFluct fluct = PdFluct::SW3;
  double pd_design = 0.9;
  std::int64_t median_window = 5;
  double median_miss_offset_db = 3.0;
  // 7.10.4
  DeleteRule delete_rule = DeleteRule::EXISTENCE;
  std::int64_t count_k = 6;
  double score_dl = 5.0;
  double no_update_s = 100.0;
  bool covguard = true;
  double covguard_factor = 1.0;
  // The L3 plug-in of the run (CH08 8.6a): track management writes the ALG ID tag of a SHED / REJECT TRACK_DELETE row
  // and the TRACK_SHED / TRACK_REJECT row with the plug-in index itself.
  std::uint16_t l3_plugin_index = 0xFFFF;   // 0xFFFF: no L3 plug-in
  std::string l3_alg_id;
};

// Read-only radar constants of CH07 7.1.1: the subset of RadarView (CH08 8.6.4) that the tracker reads, with the
// RadarView member names; the waveform table is reduced to tau_e and the range bin size. The narrow seam lets the
// unit's tests use a small stand-in; the product reads RadarView through RadarInfoOverView.
class RadarInfo {
 public:
  virtual ~RadarInfo() = default;
  virtual std::int8_t waveform_id() const = 0;                         // radar.waveform.id
  virtual double tau_e_s(int waveform) const = 0;                      // waveform table (Blair tab. 2.2)
  virtual double range_bin_m(int waveform) const = 0;                  // Delta r of the waveform
  virtual int max_dwells_per_look() const = 0;
  virtual std::uint8_t look_combine() const = 0;                       // 0 BLAIR-OR, 1 NCI
  virtual double threshold_lin(int k) const = 0;                       // eta or eta_k (CH08 EQ-08-028)
  virtual double beamwidth_rad(int axis, bool two_way, double off_broadside_rad) const = 0;  // CH06 EQ-06-027
  virtual double scan_gain_db(double b_rad, double e_rad) const = 0;   // G_sc (CH06 EQ-06-023)
  virtual double scan_loss_amp_lin(double b_rad, double e_rad) const = 0;  // c_s (CH06 EQ-06-028)
  virtual double stc_gain_lin(double r_m) const = 0;                   // G_stc (CH06 EQ-06-002)
  virtual double monopulse_slope0_lin() const = 0;                     // k_m0 (CH06 EQ-06-050)
  virtual double face_tilt_rad() const = 0;                            // e_b
  virtual double track_gate_half_m() const = 0;                        // h_g (CH06 MDL-RAD-RANGE-v1); G_r = 2 h_g
  virtual const sim::geo::GeoConfig& geo() const = 0;                  // CH04 4.4.6
};

// RadarInfo over the run's RadarView (CH07 7.1.1: the tracker reads radar constants through RadarView).
class RadarInfoOverView final : public RadarInfo {
 public:
  explicit RadarInfoOverView(const plugin::RadarView& v) noexcept : v_(v) {}
  std::int8_t waveform_id() const override { return v_.waveform_id(); }
  double tau_e_s(int waveform) const override { return entry(waveform).tau_e_s; }
  double range_bin_m(int waveform) const override { return entry(waveform).dr_m; }
  int max_dwells_per_look() const override { return v_.max_dwells_per_look(); }
  std::uint8_t look_combine() const override { return v_.look_combine(); }
  double threshold_lin(int k) const override { return v_.threshold_lin(k); }
  double beamwidth_rad(int axis, bool two_way, double off_broadside_rad) const override {
    return v_.beamwidth_rad(axis, two_way, off_broadside_rad);
  }
  double scan_gain_db(double b_rad, double e_rad) const override { return v_.scan_gain_db(b_rad, e_rad); }
  double scan_loss_amp_lin(double b_rad, double e_rad) const override { return v_.scan_loss_amp_lin(b_rad, e_rad); }
  double stc_gain_lin(double r_m) const override { return v_.stc_gain_lin(r_m); }
  double monopulse_slope0_lin() const override { return v_.monopulse_slope0_lin(); }
  double face_tilt_rad() const override { return v_.face_tilt_rad(); }
  double track_gate_half_m() const override { return v_.track_gate_half_m(); }
  const sim::geo::GeoConfig& geo() const override { return v_.geo(); }

 private:
  // The waveform table entry with this id (Blair tab. 2.2, ids 1 - 8). A waveform the table does not hold comes from
  // a defect of the caller: E-RES INTERNAL.
  const plugin::WaveformInfo& entry(int waveform) const {
    const std::span<const plugin::WaveformInfo> t = v_.waveforms();
    for (const plugin::WaveformInfo& w : t)
      if (w.id == waveform) return w;
    core::abort_run_from(core::Source::TRACKER, core::ErrorClass::RES, -1, "INTERNAL", "waveform {} not in RadarView",
                         waveform);
  }
  const plugin::RadarView& v_;
};

}  // namespace sim::control
