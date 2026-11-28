// SPDX-License-Identifier: MIT
// Column tables of the GUI tap rings (CH13 13.1.4): one entry per cell of a ring element, in element order, with
// the CH12 column name, the schema format letter (I int64, U uint64, F float64, B bool, S enum or string), the CH12
// unit and the 13.4.4 quantity kind the screens use by default. Names, formats and units are the CH12 schema tables
// (events.csv 12.3.3, dwells.csv 12.4.1, detections.csv 12.4.2, looks.csv 12.5.2, truth.csv 12.6.3, eval_events.csv
// 12.6.5); the format letters are checked at compile time against kRingColumnTypes (gui/model/ring.hpp).
// SPEC-GAP: the quantity kind of a column is not given by the spec where 13.4.4 has no row for it (see quantity.hpp);
// screens may show a column with another kind (EVENTS chooses by event for i1, i2, f1 - f3).
#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string_view>

#include "gui/display/quantity.hpp"
#include "gui/model/ring.hpp"

namespace sim::gui::display {

struct ColumnInfo {
  std::string_view name;  // CH12 column name (OCC: names of this table, see kOccColumns)
  char format;            // kRingColumnTypes letter
  std::string_view unit;  // CH12 unit, "" for none or event-dependent
  Quantity quantity;      // default screen kind (13.4.4)
};

namespace columns_detail {
// dwells.csv 1-45; the DWELL ring holds columns 1-22 of the row = 0 row, DWELL_TRUTH every column of a truth row.
inline constexpr std::array<ColumnInfo, 45> kDwellTruthColumns{{
    {"run", 'I', "", Quantity::COUNT},
    {"start_us", 'I', "µs", Quantity::TIME},
    {"end_us", 'I', "µs", Quantity::TIME},
    {"idx", 'I', "", Quantity::COUNT},
    {"k", 'I', "", Quantity::COUNT},
    {"look_start_us", 'I', "µs", Quantity::TIME},
    {"task_kind", 'S', "", Quantity::TOKEN},
    {"track_id", 'I', "", Quantity::COUNT},
    {"job_id", 'U', "", Quantity::COUNT},
    {"waveform", 'I', "", Quantity::COUNT},
    {"combine", 'S', "", Quantity::TOKEN},
    {"b_hat_rad", 'F', "rad", Quantity::ANGLE},
    {"e_hat_rad", 'F', "rad", Quantity::ANGLE},
    {"r_hat_m", 'F', "m", Quantity::RANGE},
    {"gate_half_m", 'F', "m", Quantity::POSITION},
    {"threshold_lin", 'F', "", Quantity::DETSTAT},
    {"energy_j", 'F', "J", Quantity::PLAIN},
    {"n_bins_gate", 'I', "", Quantity::COUNT},
    {"n_bins_computed", 'I', "", Quantity::COUNT},
    {"n_det", 'I', "", Quantity::COUNT},
    {"n_rows", 'I', "", Quantity::COUNT},
    {"row", 'I', "", Quantity::COUNT},
    {"truth_target_id", 'I', "", Quantity::COUNT},
    {"truth_bound", 'B', "", Quantity::FLAG},
    {"truth_in_gate", 'B', "", Quantity::FLAG},
    {"truth_gate_reason", 'S', "", Quantity::TOKEN},
    {"truth_t_us", 'I', "µs", Quantity::TIME},
    {"truth_range_m", 'F', "m", Quantity::RANGE},
    {"truth_b_rad", 'F', "rad", Quantity::ANGLE},
    {"truth_e_rad", 'F', "rad", Quantity::ANGLE},
    {"truth_vr_mps", 'F', "m/s", Quantity::SPEED},
    {"truth_bin", 'I', "", Quantity::COUNT},
    {"truth_rcs_m2", 'F', "m²", Quantity::PLAIN},
    {"truth_snr_mean_lin", 'F', "", Quantity::DETSTAT},
    {"truth_snr_inst_lin", 'F', "", Quantity::DETSTAT},
    {"truth_sigma_lin", 'F', "", Quantity::PLAIN},
    {"truth_pointing_loss_db", 'F', "dB", Quantity::DECIBEL},
    {"truth_scan_gain_db", 'F', "dB", Quantity::DECIBEL},
    {"truth_doppler_loss_db", 'F', "dB", Quantity::DECIBEL},
    {"truth_illum", 'I', "", Quantity::COUNT},
    {"truth_obs_snr_lin", 'F', "", Quantity::DETSTAT},
    {"truth_bin_det", 'B', "", Quantity::FLAG},
    {"truth_det_id", 'U', "", Quantity::COUNT},
    {"truth_n_contrib", 'I', "", Quantity::COUNT},
    {"truth_merged", 'B', "", Quantity::FLAG},
}};
// detections.csv
inline constexpr std::array<ColumnInfo, 29> kDetColumns{{
    {"run", 'I', "", Quantity::COUNT},
    {"det_id", 'U', "", Quantity::COUNT},
    {"start_us", 'I', "µs", Quantity::TIME},
    {"idx", 'I', "", Quantity::COUNT},
    {"look_start_us", 'I', "µs", Quantity::TIME},
    {"job_id", 'U', "", Quantity::COUNT},
    {"task_kind", 'S', "", Quantity::TOKEN},
    {"track_id", 'I', "", Quantity::COUNT},
    {"k_int", 'I', "", Quantity::COUNT},
    {"bin", 'I', "", Quantity::COUNT},
    {"range_m", 'F', "m", Quantity::RANGE},
    {"snr_lin", 'F', "", Quantity::DETSTAT},
    {"r_e_lin", 'F', "", Quantity::PLAIN},
    {"r_b_lin", 'F', "", Quantity::PLAIN},
    {"e_rad", 'F', "rad", Quantity::ANGLE},
    {"b_rad", 'F', "rad", Quantity::ANGLE},
    {"sigma_e_rad", 'F', "rad", Quantity::ANGLE},
    {"sigma_b_rad", 'F', "rad", Quantity::ANGLE},
    {"rho_be", 'F', "", Quantity::PLAIN},
    {"sigma_r_m", 'F', "m", Quantity::POSITION},
    {"t_meas_us", 'I', "µs", Quantity::TIME},
    {"angle_src", 'S', "", Quantity::TOKEN},
    {"domain_warn", 'B', "", Quantity::FLAG},
    {"assoc", 'S', "", Quantity::TOKEN},
    {"assoc_track_id", 'I', "", Quantity::COUNT},
    {"truth_provenance", 'I', "", Quantity::COUNT},
    {"truth_merged", 'B', "", Quantity::FLAG},
    {"truth_false_alarm", 'B', "", Quantity::FLAG},
    {"truth_n_contrib", 'I', "", Quantity::COUNT},
}};
// looks.csv (cov_ij: the EQ-12-005 upper triangle, units m^2, m^2/s, m^2/s^2 by block)
inline constexpr std::array<ColumnInfo, 125> kLookColumns{{
    {"run", 'I', "", Quantity::COUNT},
    {"job_id", 'U', "", Quantity::COUNT},
    {"task_kind", 'S', "", Quantity::TOKEN},
    {"track_id", 'I', "", Quantity::COUNT},
    {"look_no", 'I', "", Quantity::COUNT},
    {"job_state", 'S', "", Quantity::TOKEN},
    {"end_cause", 'S', "", Quantity::TOKEN},
    {"t_req_us", 'I', "µs", Quantity::TIME},
    {"release_req_us", 'I', "µs", Quantity::TIME},
    {"release_us", 'I', "µs", Quantity::TIME},
    {"deadline_us", 'I', "µs", Quantity::TIME},
    {"start_us", 'I', "µs", Quantity::TIME},
    {"end_us", 'I', "µs", Quantity::TIME},
    {"t_term_us", 'I', "µs", Quantity::TIME},
    {"lateness_us", 'I', "µs", Quantity::DURATION},
    {"start_delay_us", 'I', "µs", Quantity::DURATION},
    {"interval_us", 'I', "µs", Quantity::DURATION},
    {"rel_deadline_us", 'I', "µs", Quantity::DURATION},
    {"k", 'I', "", Quantity::COUNT},
    {"clamped", 'B', "", Quantity::FLAG},
    {"next_release_us", 'I', "µs", Quantity::TIME},
    {"next_deadline_us", 'I', "µs", Quantity::TIME},
    {"next_k", 'I', "", Quantity::COUNT},
    {"next_waveform", 'I', "", Quantity::COUNT},
    {"n_decisions", 'I', "", Quantity::COUNT},
    {"wf0", 'I', "", Quantity::COUNT},
    {"wf1", 'I', "", Quantity::COUNT},
    {"wf2", 'I', "", Quantity::COUNT},
    {"wf3", 'I', "", Quantity::COUNT},
    {"wf4", 'I', "", Quantity::COUNT},
    {"wf5", 'I', "", Quantity::COUNT},
    {"combine", 'S', "", Quantity::TOKEN},
    {"aim_t_us", 'I', "µs", Quantity::TIME},
    {"aim_r_m", 'F', "m", Quantity::RANGE},
    {"aim_b_rad", 'F', "rad", Quantity::ANGLE},
    {"aim_e_rad", 'F', "rad", Quantity::ANGLE},
    {"threshold_lin", 'F', "", Quantity::DETSTAT},
    {"detected", 'B', "", Quantity::FLAG},
    {"n_det_assigned", 'I', "", Quantity::COUNT},
    {"det_id", 'U', "", Quantity::COUNT},
    {"y0_lin", 'F', "", Quantity::DETSTAT},
    {"y1_lin", 'F', "", Quantity::DETSTAT},
    {"y2_lin", 'F', "", Quantity::DETSTAT},
    {"y3_lin", 'F', "", Quantity::DETSTAT},
    {"y4_lin", 'F', "", Quantity::DETSTAT},
    {"y5_lin", 'F', "", Quantity::DETSTAT},
    {"snr_lin", 'F', "", Quantity::DETSTAT},
    {"nis", 'F', "", Quantity::PLAIN},
    {"nis_dim", 'I', "", Quantity::COUNT},
    {"meas_t_us", 'I', "µs", Quantity::TIME},
    {"meas_r_m", 'F', "m", Quantity::RANGE},
    {"meas_b_rad", 'F', "rad", Quantity::ANGLE},
    {"meas_e_rad", 'F', "rad", Quantity::ANGLE},
    {"sigma_r_m", 'F', "m", Quantity::POSITION},
    {"sigma_b_rad", 'F', "rad", Quantity::ANGLE},
    {"sigma_e_rad", 'F', "rad", Quantity::ANGLE},
    {"rho_be", 'F', "", Quantity::PLAIN},
    {"innov_r_m", 'F', "m", Quantity::POSITION},
    {"innov_b_rad", 'F', "rad", Quantity::ANGLE},
    {"innov_e_rad", 'F', "rad", Quantity::ANGLE},
    {"t_post_us", 'I', "µs", Quantity::TIME},
    {"x_e_m", 'F', "m", Quantity::POSITION},
    {"x_n_m", 'F', "m", Quantity::POSITION},
    {"x_u_m", 'F', "m", Quantity::POSITION},
    {"v_e_mps", 'F', "m/s", Quantity::SPEED},
    {"v_n_mps", 'F', "m/s", Quantity::SPEED},
    {"v_u_mps", 'F', "m/s", Quantity::SPEED},
    {"cov_00", 'F', "m²", Quantity::COVARIANCE},
    {"cov_01", 'F', "m²", Quantity::COVARIANCE},
    {"cov_02", 'F', "m²", Quantity::COVARIANCE},
    {"cov_03", 'F', "m²/s", Quantity::COVARIANCE},
    {"cov_04", 'F', "m²/s", Quantity::COVARIANCE},
    {"cov_05", 'F', "m²/s", Quantity::COVARIANCE},
    {"cov_11", 'F', "m²", Quantity::COVARIANCE},
    {"cov_12", 'F', "m²", Quantity::COVARIANCE},
    {"cov_13", 'F', "m²/s", Quantity::COVARIANCE},
    {"cov_14", 'F', "m²/s", Quantity::COVARIANCE},
    {"cov_15", 'F', "m²/s", Quantity::COVARIANCE},
    {"cov_22", 'F', "m²", Quantity::COVARIANCE},
    {"cov_23", 'F', "m²/s", Quantity::COVARIANCE},
    {"cov_24", 'F', "m²/s", Quantity::COVARIANCE},
    {"cov_25", 'F', "m²/s", Quantity::COVARIANCE},
    {"cov_33", 'F', "m²/s²", Quantity::COVARIANCE},
    {"cov_34", 'F', "m²/s²", Quantity::COVARIANCE},
    {"cov_35", 'F', "m²/s²", Quantity::COVARIANCE},
    {"cov_44", 'F', "m²/s²", Quantity::COVARIANCE},
    {"cov_45", 'F', "m²/s²", Quantity::COVARIANCE},
    {"cov_55", 'F', "m²/s²", Quantity::COVARIANCE},
    {"mu_0", 'F', "", Quantity::PROBABILITY},
    {"mu_1", 'F', "", Quantity::PROBABILITY},
    {"mu_2", 'F', "", Quantity::PROBABILITY},
    {"p_exist", 'F', "", Quantity::PROBABILITY},
    {"pd_hat_used", 'F', "", Quantity::PROBABILITY},
    {"cons_miss", 'I', "", Quantity::COUNT},
    {"n_opp_updates", 'I', "", Quantity::COUNT},
    {"deleted", 'B', "", Quantity::FLAG},
    {"delete_reason", 'S', "", Quantity::TOKEN},
    {"truth_target_id", 'I', "", Quantity::COUNT},
    {"truth_aim_r_m", 'F', "m", Quantity::RANGE},
    {"truth_aim_b_rad", 'F', "rad", Quantity::ANGLE},
    {"truth_aim_e_rad", 'F', "rad", Quantity::ANGLE},
    {"aim_err_r_m", 'F', "m", Quantity::POSITION},
    {"aim_err_b_rad", 'F', "rad", Quantity::ANGLE},
    {"aim_err_e_rad", 'F', "rad", Quantity::ANGLE},
    {"aim_err_cross_m", 'F', "m", Quantity::POSITION},
    {"aim_err_b_bw", 'F', "", Quantity::BEAMWIDTHS},
    {"aim_err_e_bw", 'F', "", Quantity::BEAMWIDTHS},
    {"truth_t_us", 'I', "µs", Quantity::TIME},
    {"truth_p_e_m", 'F', "m", Quantity::POSITION},
    {"truth_p_n_m", 'F', "m", Quantity::POSITION},
    {"truth_p_u_m", 'F', "m", Quantity::POSITION},
    {"truth_v_e_mps", 'F', "m/s", Quantity::SPEED},
    {"truth_v_n_mps", 'F', "m/s", Quantity::SPEED},
    {"truth_v_u_mps", 'F', "m/s", Quantity::SPEED},
    {"truth_a_mps2", 'F', "m/s²", Quantity::ACCEL},
    {"est_err_pos_m", 'F', "m", Quantity::POSITION},
    {"est_err_vel_mps", 'F', "m/s", Quantity::SPEED},
    {"nees3", 'F', "", Quantity::PLAIN},
    {"nees6", 'F', "", Quantity::PLAIN},
    {"f1_pre_ok", 'B', "", Quantity::FLAG},
    {"f1_lost", 'B', "", Quantity::FLAG},
    {"man0", 'B', "", Quantity::FLAG},
    {"man1", 'B', "", Quantity::FLAG},
    {"man2", 'B', "", Quantity::FLAG},
    {"man3", 'B', "", Quantity::FLAG},
}};
// events.csv (i1, i2, f1 - f3 carry event-dependent units, 12.3.2)
inline constexpr std::array<ColumnInfo, 17> kEventColumns{{
    {"run", 'I', "", Quantity::COUNT},
    {"t_us", 'I', "µs", Quantity::TIME},
    {"event", 'S', "", Quantity::TOKEN},
    {"qclass", 'I', "", Quantity::COUNT},
    {"source", 'S', "", Quantity::TOKEN},
    {"target_id", 'I', "", Quantity::COUNT},
    {"track_id", 'I', "", Quantity::COUNT},
    {"job_id", 'U', "", Quantity::COUNT},
    {"det_id", 'U', "", Quantity::COUNT},
    {"reason", 'S', "", Quantity::TOKEN},
    {"code", 'S', "", Quantity::TOKEN},
    {"i1", 'I', "", Quantity::COUNT},
    {"i2", 'I', "", Quantity::COUNT},
    {"f1", 'F', "", Quantity::PLAIN},
    {"f2", 'F', "", Quantity::PLAIN},
    {"f3", 'F', "", Quantity::PLAIN},
    {"tag", 'S', "", Quantity::TOKEN},
}};
// eval_events.csv
inline constexpr std::array<ColumnInfo, 17> kEvalColumns{{
    {"run", 'I', "", Quantity::COUNT},
    {"t_us", 'I', "µs", Quantity::TIME},
    {"t_evt_us", 'I', "µs", Quantity::TIME},
    {"kind", 'S', "", Quantity::TOKEN},
    {"target_id", 'I', "", Quantity::COUNT},
    {"track_id", 'I', "", Quantity::COUNT},
    {"cause", 'S', "", Quantity::TOKEN},
    {"sub", 'S', "", Quantity::TOKEN},
    {"sub_cov", 'S', "", Quantity::TOKEN},
    {"axes", 'S', "", Quantity::TOKEN},
    {"dr_m", 'F', "m", Quantity::POSITION},
    {"db_rad", 'F', "rad", Quantity::ANGLE},
    {"de_rad", 'F', "rad", Quantity::ANGLE},
    {"thb_rad", 'F', "rad", Quantity::ANGLE},
    {"the_rad", 'F', "rad", Quantity::ANGLE},
    {"dn", 'F', "", Quantity::PLAIN},
    {"swap_to", 'I', "", Quantity::COUNT},
}};
// truth.csv
inline constexpr std::array<ColumnInfo, 17> kTruthColumns{{
    {"run", 'I', "", Quantity::COUNT},
    {"t_us", 'I', "µs", Quantity::TIME},
    {"target_id", 'I', "", Quantity::COUNT},
    {"p_e_m", 'F', "m", Quantity::POSITION},
    {"p_n_m", 'F', "m", Quantity::POSITION},
    {"p_u_m", 'F', "m", Quantity::POSITION},
    {"v_e_mps", 'F', "m/s", Quantity::SPEED},
    {"v_n_mps", 'F', "m/s", Quantity::SPEED},
    {"v_u_mps", 'F', "m/s", Quantity::SPEED},
    {"a_e_mps2", 'F', "m/s²", Quantity::ACCEL},
    {"a_n_mps2", 'F', "m/s²", Quantity::ACCEL},
    {"a_u_mps2", 'F', "m/s²", Quantity::ACCEL},
    {"range_m", 'F', "m", Quantity::RANGE},
    {"b_rad", 'F', "rad", Quantity::ANGLE},
    {"e_rad", 'F', "rad", Quantity::ANGLE},
    {"in_cov", 'B', "", Quantity::FLAG},
    {"rcs_mean_m2", 'F', "m²", Quantity::PLAIN},
}};
// OCC: bin number j and the eight EQ-13-005 occupancy values (int64 us) in the 13.1.4 order; the names are the
// read/copy columns of 13.1.4 (the OCC element is not a CSV row).
inline constexpr std::array<ColumnInfo, 9> kOccColumns{{
    {"j", 'I', "", Quantity::COUNT},
    {"occ_track_us", 'I', "µs", Quantity::DURATION},
    {"occ_init_us", 'I', "µs", Quantity::DURATION},
    {"occ_confirm_us", 'I', "µs", Quantity::DURATION},
    {"occ_search_us", 'I', "µs", Quantity::DURATION},
    {"occ_sw_us", 'I', "µs", Quantity::DURATION},
    {"occ_stop_decision_us", 'I', "µs", Quantity::DURATION},
    {"occ_reserved_us", 'I', "µs", Quantity::DURATION},
    {"occ_idle_us", 'I', "µs", Quantity::DURATION},
}};

constexpr bool formats_match(std::span<const ColumnInfo> cols, std::string_view letters) noexcept {
  if (cols.size() != letters.size()) return false;
  for (std::size_t i = 0; i < cols.size(); ++i) {
    if (cols[i].format != letters[i]) return false;
  }
  return true;
}

}  // namespace columns_detail

// The columns of one ring element, in cell order (size kRingColumns[ring]).
constexpr std::span<const ColumnInfo> ring_columns(Ring r) noexcept {
  using namespace columns_detail;
  switch (r) {
    case Ring::DWELL: return std::span<const ColumnInfo>(kDwellTruthColumns.data(), 22);
    case Ring::DWELL_TRUTH: return kDwellTruthColumns;
    case Ring::DET: return kDetColumns;
    case Ring::LOOK: return kLookColumns;
    case Ring::EVENT: return kEventColumns;
    case Ring::EVAL: return kEvalColumns;
    case Ring::TRUTH: return kTruthColumns;
    case Ring::OCC: return kOccColumns;
  }
  return {};
}

// Cell index of a column by name, or -1. constexpr, so screens can fix their indices at compile time:
//   constexpr int kTerm = column_index(Ring::LOOK, "t_term_us");
constexpr int column_index(Ring r, std::string_view name) noexcept {
  const std::span<const ColumnInfo> cols = ring_columns(r);
  for (std::size_t i = 0; i < cols.size(); ++i) {
    if (cols[i].name == name) return static_cast<int>(i);
  }
  return -1;
}

constexpr bool ring_columns_match_formats() noexcept {
  for (std::size_t i = 0; i < kRingCount; ++i) {
    const Ring r = static_cast<Ring>(i);
    if (static_cast<int>(ring_columns(r).size()) != kRingColumns[i]) return false;
    if (!columns_detail::formats_match(ring_columns(r), kRingColumnTypes[i])) return false;
  }
  return true;
}
static_assert(ring_columns_match_formats(), "ring column tables disagree with kRingColumnTypes (gui/model/ring.hpp)");
static_assert(column_index(Ring::LOOK, "t_term_us") == kRingTimeColumn[ring_index(Ring::LOOK)]);
static_assert(column_index(Ring::DWELL, "start_us") == kRingTimeColumn[ring_index(Ring::DWELL)]);

}  // namespace sim::gui::display
