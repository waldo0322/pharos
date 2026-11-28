// SPDX-License-Identifier: MIT
// src/control/rrm/rrm_config.hpp (sim_control, internal). Resolved parameters of the resource manager: the CH08
// parameter tables (8.2.5, 8.3.7, 8.6.6, 8.8.4, 8.10, 8.12) and the CH06 MDL-RAD-DWELL-v1 / waveform values the
// chapter reads. Defaults are the registry defaults; keys without a default are filled by the run assembly.
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <pharos/geo_types.hpp>
#include <pharos/track_view.hpp>
#include <pharos/types.hpp>

#include "control/rrm/rrm_types.hpp"

namespace sim::control::rrm {

struct SearchConfig {                                  // MDL-RRM-SEARCH-v1 (8.8.4); search is time occupation only
  SearchVariant variant = SearchVariant::NONE;
  double weight = 1.0;                                 // search.weight
  Time frame_us = 0;                                   // T_f (SCHEDULED)
  std::int64_t dwells_per_frame = 0;                   // n_s (SCHEDULED)
  Time phase_us = 0;                                   // phi_s
  Time block_us = 0;                                   // B_s (RESERVED)
  Time block_period_us = 0;                            // P_s (RESERVED)
};

struct RrmConfig {
  Time t_end_us = 0;                                   // T_end (run.end_us); never shown to plugins (8.6.3)
  // CH06 MDL-RAD-DWELL-v1, read only (8.2.5)
  Time dwell_us = 1000;                                // radar.dwell_time_us, t_d
  int max_dwells_per_look = 5;                         // radar.max_dwells_per_look, k_max (range [1, 5])
  Time min_revisit_us = 100000;                        // radar.min_set_interval_us, T_min
  Time beam_switch_us = 0;                             // radar.beam_switch_us, t_sw (8.3.7)
  std::int8_t waveform_id = 8;                         // radar.waveform.id (CH06 MDL-RAD-WAVEFORM-v1)
  double waveform_tau_e_s = 93.6e-6;                   // tau_e of radar.waveform.id (CH06, Blair tab. 2.2), for the
                                                       // waveform table of the RadarView
  // host jobs (8.12) and track classes (8.2.5)
  int init_dwells = 1;                                 // track_mgmt.init_dwells, k_init
  Time acq_deadline_us = 100000;                       // track_mgmt.acq_deadline_us, D_acq
  // variants
  TimelineVariant timeline = TimelineVariant::WORK_CONSERVING;
  OverloadVariant overload = OverloadVariant::DEFER_MINREV;
  PointingVariant pointing = PointingVariant::LOOK_START;
  DecisionOverheadVariant decision_overhead = DecisionOverheadVariant::ZERO;
  RelookVariant relook = RelookVariant::NOMINAL;
  // threshold management (8.10)
  double pfa = 1.0e-6;                                 // radar_control.pfa_lin
  LookCombine look_combine = LookCombine::BLAIR_OR;    // MDL-RAD-LOOKCOMB-v1 (CH06)
  // dwell commands (8.3a.3)
  double track_gate_half_m = 775.0;                    // radar.range.track_gate_half_m
  SearchConfig search;
  geo::GeoConfig geo{};                                // CH04 make_geo_config; site and FOV for EQ-08-008 - EQ-08-011
};

// The E-CFG combinations of CH08 8.16.3 that only depend on this configuration (and the domains of the keys this unit
// reads), plus the PLANNED + HOLD-DECLARED row kept with PLANNED (planned work). Returns the reason text of
// the first rule that fails, or nullopt. SPEC-GAP: CH10 owns the configuration checks and their message templates;
// the texts here are pilot choices.
std::optional<std::string> check_config(const RrmConfig& c);

// Search occupancy rho_s of EQ-08-025 (SCHEDULED: n_s C_s / T_f, RESERVED: B_s / P_s, NONE: 0).
[[nodiscard]] double rho_search(const RrmConfig& c) noexcept;

}  // namespace sim::control::rrm
