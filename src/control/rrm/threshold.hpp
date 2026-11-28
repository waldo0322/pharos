// SPDX-License-Identifier: MIT
// src/control/rrm/threshold.hpp (sim_control, internal). MDL-RRM-PFA-v1 (CH08 8.10): the detection thresholds of the
// dwell commands, EQ-08-028, built once at run start for k = 1 .. k_max.
#pragma once

#include <array>

#include <pharos/plugin_api.hpp>

#include "control/rrm/rrm_types.hpp"
#include "core/messages.hpp"

namespace sim::control::rrm {

class ThresholdTable {
 public:
  // Builds eta = -ln Pfa (BLAIR-OR, the same Pfa for every dwell decision and every k) and eta_k = Q^-1(k, Pfa) (NCI).
  // Pfa outside [1e-12, 1e-2] or k_max outside [1, 5] is E-CFG at validation; here it ends the run E-RES INTERNAL.
  ThresholdTable(double pfa, LookCombine combine, int k_max);

  // EQ-08-028: threshold of a look of kind `kind` with k dwells (1 <= k <= k_max). A SEARCH look makes no dwell
  // command and has no threshold (8.10): asking for one is E-RES INTERNAL.
  [[nodiscard]] double threshold(JobKind kind, int k) const;
  // eta or eta_k of a track look (RadarView::threshold_lin); NaN outside 1 .. k_max.
  [[nodiscard]] double track_threshold(int k) const noexcept;
  // The false-alarm probability per decision unit that track_threshold(k) was made from (CH12 12.7.1 tables.eta_k
  // `pfa`): Pfa itself, per dwell decision for BLAIR-OR and per look for NCI (CH06 MDL-RAD-FA-v1). NaN outside
  // 1 .. k_max.
  [[nodiscard]] double track_pfa(int k) const noexcept;

 private:
  std::array<double, core::kMaxLookDwells + 1> eta_{};   // index k (1 .. 5)
  double pfa_ = 0.0;
  int k_max_ = 0;
};

}  // namespace sim::control::rrm
