// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/truth_sidecar.hpp (sim_world). TruthSidecar of CH06 6.13.1 (sensor -> evaluator and recorder only),
// declared in sim::world inside the truth firewall; src/world/world_api.hpp includes this header (CH02 2.4.2).

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include <pharos/types.hpp>

#include "world/ids.hpp"

namespace sim::world {

struct TruthRow {  // one target of the dwell's target set (EQ-06-039, in the gate)
  DwellKey key{};
  TargetId target = 0;
  Time t_truth_us = 0;          // t^tr_i
  double range_m = 0.0;         // truth R, B, E, v_r (BE)
  double b_rad = 0.0;
  double e_rad = 0.0;
  double vr_mps = 0.0;
  std::int32_t bin = 0;         // the target's bin number
  double rcs_m2 = 0.0;          // RCS sample sigma
  double snr_mean_lin = 0.0;    // R-bar (EQ-06-007, unit pattern; look-start mean RCS, R and STC at t^tr_i)
  double snr_inst_lin = 0.0;    // 0.5 |alpha Sigma^2|^2
  // Observed R of bin j_n in this dwell (noise included). The bin of every row is computed (6.13.1), so FINISH_LOOK
  // always sets it; the quiet NaN is the value before that.
  double obs_snr_lin = std::numeric_limits<double>::quiet_NaN();
  double sigma_lin = 0.0;       // Sigma
  double pointing_loss_db = 0.0;
  double scan_gain_db = 0.0;
  double doppler_loss_db = 0.0; // -20 log10 c_d
  std::uint32_t illum_count = 0;  // c_n used in this look

  // has_obs of the TRUTH_ROW record and the truth_obs_snr_lin cell (CH12 12.8.3, 12.4).
  [[nodiscard]] bool has_obs() const noexcept { return !std::isnan(obs_snr_lin); }
};

struct TruthDet {
  DetectionId id = 0;
  TargetId provenance = kNoTarget;  // EQ-06-040; kNoTarget for a false alarm (CH12 12.8.3)
  bool merged = false;              // n_contrib >= 2
  bool false_alarm = false;
  std::uint8_t n_contrib = 0;       // |T_j| (NCI: union over the look), saturating at 255
};

struct TruthSidecar {
  std::vector<TruthRow> rows;
  std::vector<TruthDet> det;
  void clear() noexcept {  // sizes to zero, capacities kept (look slot reuse, CH02 2.2.2)
    rows.clear();
    det.clear();
  }
};

}  // namespace sim::world
