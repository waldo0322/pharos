// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/messages.hpp (sim_core). Boundary messages without truth that the radar sensor and the control software
// share (CH02 2.1.3, 2.2.3, ADR-0201): DwellCommand, Detection, DwellReturn, LookReturn (fields of CH06 6.13.1) and
// Cue (CH05 5.9.2). Field names follow EQ-02-008 (CH02 2.2a.1); all times are Time (us), all angles rad (BE).
// This header has no truth firewall guard (CH02 2.3.1). Instead the identifier check of CH02 Algorithm 2.2 searches
// it, so the code here names no truth type and no truth field.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <pharos/plugin_api.hpp>   // plugin::JobKind (CH08 8.6.4)
#include <pharos/track_view.hpp>   // sim::LookCombine (CH07 7.13.5)
#include <pharos/types.hpp>

namespace sim::core {

// The largest k_max (CH06 radar.max_dwells_per_look, allowed range 1-5): LookReturn.dwells has this many cells
// (CH06 6.13.1) and the look slot holds this many dwell commands (CH02 Algorithm 2.1).
inline constexpr std::size_t kMaxLookDwells = 5;

// DwellCommand.kind is plugin::JobKind (CH06 6.13.1, CH08 8.6.4; codes = CH12 task_kind: TRACK 1, INIT 2, CONFIRM 3,
// SEARCH 4). DwellKind is that type under the name the units built before the interface package use.
using DwellKind = plugin::JobKind;

// Detection.angle_src (CH06 6.13.1); codes of CH12 12.8.2 angle_src, 0 = none. The sensor's detections are always
// MONOPULSE; code 2 is reserved and not reused (CH12 12.8.2).
enum class AngleSource : std::uint8_t { MONOPULSE = 1 };

// LookReturn.combine is sim::LookCombine of CH07 7.13.5 (BLAIR_OR = 0, NCI = 1 = RadarView::look_combine());
// LookExec.combine holds the CH12 code, which is this value + 1.
using Combine = LookCombine;

// Control software -> sensor, one dwell (CH06 6.13.1). The commands of one look are equal except `key` (LOOK-START).
struct DwellCommand {
  DwellKey key{};                 // dwell start us and index i in the look
  Time look_start_us = 0;         // first dwell start t_s = s_J + t_sw (CH08 EQ-08-003)
  std::uint8_t look_k = 0;        // number of dwells k of the look
  Time dwell_us = 0;              // length of each dwell of the look (EQ-06-092)
  DwellKind kind{};               // TRACK, INIT or CONFIRM: a search dwell never reaches the sensor (CH08)
  double b_hat_rad = 0.0;         // beam pointing, bearing (BE)
  double e_hat_rad = 0.0;         // beam pointing, elevation (BE)
  double r_hat_m = 0.0;           // gate centre (BE)
  double gate_half_m = 0.0;       // gate half length h_g
  std::int8_t waveform = 0;       // waveform number 1-8 (same type as plugin JobView.waveform)
  double threshold_lin = 0.0;     // detection threshold: eta (BLAIR-OR) or eta_k (NCI)
  double rdot_hat_mps = 0.0;      // predicted radial velocity (BE); DOPPLER:RESIDUAL and NCI command agreement
  JobId job_id = 0;              // for records
  TrackId track_id = 0;           // for records (0 = none); the sensor never uses it to choose targets
};

// Sensor -> control software, one detection (CH06 6.13.1).
struct Detection {
  DetectionId id = 0;             // detection number in the run
  DwellKey key{};                 // dwell of the detection; NCI: the first dwell of the look
  std::uint8_t k_int = 0;         // integrated dwells; 1 for BLAIR-OR
  std::int32_t bin = 0;           // bin number j (gate-relative or absolute, per variant)
  double range_m = 0.0;           // measured range r (BE)
  double snr_lin = 0.0;           // observed SNR, or the integrated value Z (NCI)
  double r_e_lin = 0.0;           // monopulse ratio, elevation (NCI: mean)
  double r_b_lin = 0.0;           // monopulse ratio, bearing (NCI: mean)
  double e_rad = 0.0;             // measured elevation (BE)
  double b_rad = 0.0;             // measured bearing (BE)
  double sigma_e_rad = 0.0;       // estimated standard deviation of e_rad (BE)
  double sigma_b_rad = 0.0;       // estimated standard deviation of b_rad (BE)
  double rho_be = 0.0;            // correlation of the two measured angles (BE)
  double sigma_r_m = 0.0;         // estimated standard deviation of range_m
  Time t_meas_us = 0;             // measurement time tag (EQ-06-014)
  AngleSource angle_src{};        // source of the angles
  bool domain_warn = false;       // W-MONODOMAIN mark
};

// One computed dwell (CH06 6.13.1). BLAIR-OR detections are listed here.
struct DwellReturn {
  DwellKey key{};
  bool executed = false;              // always true for a dwell of a started look in this version
  std::uint16_t n_bins_gate = 0;      // |J| (EQ-06-038)
  std::uint16_t n_bins_computed = 0;  // bins sampled by EQ-06-030 - EQ-06-031 in this dwell
  double energy_j = 0.0;              // E_d (EQ-06-076)
  std::vector<Detection> det;         // bin ascending

  // Empties the dwell and keeps the capacity of `det` (look slot reuse, CH02 2.2.2, REQ-ARC-005).
  void clear() noexcept {
    key = DwellKey{};
    executed = false;
    n_bins_gate = 0;
    n_bins_computed = 0;
    energy_j = 0.0;
    det.clear();
  }
};

// The returns of one look, delivered to the control software at LOOK_END (CH06 6.13.1, CH03 3.3.5). dwells[0 .. k-1]
// are the look's dwells; the look slot keeps every buffer's capacity across looks (CH02 2.2.2).
struct LookReturn {
  Time look_start_us = 0;                             // first dwell start t_s
  std::uint8_t k = 0;                                 // dwells in the look
  Combine combine{};
  std::array<DwellReturn, kMaxLookDwells> dwells{};   // dwells[0 .. k-1], index ascending
  std::vector<Detection> look_det;                    // NCI detections, bin ascending; empty for BLAIR-OR

  std::span<const DwellReturn> used_dwells() const noexcept {
    return {dwells.data(), std::min<std::size_t>(k, kMaxLookDwells)};
  }
  // Sizes to zero, capacities kept (CH02 Algorithm 2.1 slot.clear()).
  void clear() noexcept {
    look_start_us = 0;
    k = 0;
    combine = Combine::BLAIR_OR;
    for (DwellReturn& d : dwells) d.clear();
    look_det.clear();
  }
};

// CONTROL side of a cue (CH05 5.9.2). It carries no target identity (truth firewall); cue_id links it to the
// evaluator's record of the cue event.
struct Cue {
  std::uint32_t cue_id = 0;           // 0, 1, 2, ... in the order the CUE queue items are processed in the run
  Time t_us = 0;                      // t_cue
  double range_m = 0.0;               // r_cue (EQ-05-061)
  double bearing_rad = 0.0;           // B_cue (EQ-05-062)
  double elevation_rad = 0.0;         // E_cue (EQ-05-062)
  std::uint8_t search_waveform = 0;   // waveform number of the abstracted search (CH06)
  ClassId class_id{};                 // declared track class of the target (scenario metadata; CH07 7.7.2)
};

}  // namespace sim::core
