// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/core/records/meas_records.hpp (internal, truth side). Records of the stream meas/1 (CH12 12.8.3) and
// their encoders. Fields in table order with the CH12 field names. Angles are BE rad.
// SPEC-GAP: these encoders are sim_world code (CH02 2.2.2, 2.2.5); see truth_records.hpp for where the tree keeps
// them and why the guard above is enough until they move.

#include <cstdint>
#include <span>

#include <pharos/types.hpp>

#include "core/records/codes.hpp"
#include "core/records/record_writer.hpp"

namespace sim::core::records {

struct MeasDetRec {  // rec 1 DET, 122 bytes: one Detection of the LookReturn, before association
  static constexpr StreamId kStream = StreamId::MEAS;
  static constexpr std::uint16_t kRec = 1;
  static constexpr const char* kName = "meas/DET";
  DetectionId det_id;
  Time start_us;
  std::uint8_t idx;
  std::uint8_t k_int;
  std::int32_t bin;
  double snr_lin;
  double range_m;
  double b_rad;
  double e_rad;
  double r_b_lin;
  double r_e_lin;
  double sigma_r_m;
  double sigma_b_rad;
  double sigma_e_rad;
  double rho_be;
  Time t_meas_us;
  AngleSrc angle_src;
  bool domain_warn;
  std::uint32_t provenance;  // TargetId of the source target, kNoTarget for a false alarm (EQ-06-040)
  bool merged;
  bool false_alarm;
  std::uint8_t n_contrib;
};

struct MeasTruthRowRec {  // rec 2 TRUTH_ROW, 128 bytes: one TruthSidecar.rows[] element (CH06 6.13.1)
  static constexpr StreamId kStream = StreamId::MEAS;
  static constexpr std::uint16_t kRec = 2;
  static constexpr const char* kName = "meas/TRUTH_ROW";
  Time start_us;
  std::uint8_t idx;
  std::uint32_t target_id;
  Time t_truth_us;
  double range_m;
  double b_rad;
  double e_rad;
  double vr_mps;
  std::int32_t bin;
  double rcs_m2;
  double snr_mean_lin;
  double snr_inst_lin;
  double sigma_lin;
  double pointing_loss_db;
  double scan_gain_db;
  double doppler_loss_db;
  std::uint32_t illum;
  bool has_obs;          // false: the bin was not computed, obs_snr_lin is encoded as 0.0
  double obs_snr_lin;
};

std::span<const std::byte> encode(const MeasDetRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const MeasTruthRowRec& r, RecordBuffer& buf);

}  // namespace sim::core::records
