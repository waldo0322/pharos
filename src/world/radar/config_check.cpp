// SPDX-License-Identifier: MIT
// E-CFG conditions of the CH06 radar keys and variants (stage S2 helper).
#include "world/radar/config_check.hpp"

#include <cmath>
#include <cstddef>

#include "world/radar/waveform.hpp"

namespace sim::world::radar {
namespace {

// An array key of the waveform table (6.3): eight elements, each equal to the column of tab. 2.2.
template <class T, class Column>
bool waveform_column_is_default(const std::vector<T>& have, Column column) {
  if (have.size() != 8) return false;
  for (std::size_t i = 0; i < have.size(); ++i)
    if (!(have[i] == column(waveform(static_cast<int>(i) + 1)))) return false;
  return true;
}

}  // namespace

std::vector<ConfigFinding> check_radar_config(const RadarConfig& c) {
  std::vector<ConfigFinding> out;
  constexpr const char* gauss_hint = ". Select models.MDL-RAD-MONOPULSE-v1 = \"GAUSS-249\" for the GAUSS pattern.";
  constexpr const char* shape_hint = ". With BLAIR-PI, select models.MDL-RAD-MONOPULSE-v1 = \"BLAIR-SIGNAL\" for a different array shape.";
  // radar.max_dwells_per_look: 1 - 5; k >= 6 is E-CFG (MDL-RAD-DWELL-v1, REQ-RAD-004).
  if (c.max_dwells_per_look < 1 || c.max_dwells_per_look > kMaxDwellsPerLook)
    out.push_back({"CFG_RANGE", "radar.max_dwells_per_look"});
  // radar.omega0_db is the record value of PUBLISHED and enters no computation: another value is E-CFG (6.2).
  if (!(c.ref.omega0_db == kOmega0Db)) out.push_back({"CFG_RANGE", "radar.omega0_db"});
  // MDL-RAD-WAVEFORM-v1 (6.3): every dwell uses waveform 8 and the table is fixed.
  if (c.waveform_keys.id != kWaveformId) out.push_back({"CFG_RANGE", "radar.waveform.id"});
  if (!waveform_column_is_default(c.waveform_keys.tau_e_s, [](const Waveform& w) { return w.tau_e_s; }))
    out.push_back({"CFG_RANGE", "radar.waveform.tau_e_s"});
  if (!waveform_column_is_default(c.waveform_keys.n_sub,
                                  [](const Waveform& w) { return static_cast<std::int64_t>(w.n_sub); }))
    out.push_back({"CFG_RANGE", "radar.waveform.n_sub"});
  if (!waveform_column_is_default(c.waveform_keys.dr_m, [](const Waveform& w) { return w.dr_m; }))
    out.push_back({"CFG_RANGE", "radar.waveform.dr_m"});
  // SPEC-GAP: 6.2 lets a reference key take another value (REFERENCE_CHANGED) but gives no domain for the changed
  // values the sensor cannot compute with. Refused here: a gate half-length that is not a positive number (6.6.2 domain
  // h_g > 0), a dwell time below 1 us, an STC exponent outside 0 - 8 (the power is formed as left-to-right products).
  const double hg = c.ref.track_gate_half_m;
  if (!(hg > 0.0 && std::isfinite(hg))) {
    out.push_back({"CFG_RANGE", "radar.range.track_gate_half_m"});
  } else {
    // 6.5.3, CH10 CFG_BIN_COUNT: 2^16 or more bins in one dwell of the track gate (waveform radar.waveform.id).
    // GATE-RELATIVE and SNR-GAUSS: 2 rd[h_g / dr] + 1 >= 2^16, i.e. h_g / dr >= 32767.5; ABS-GRID: the largest count
    // over the gate centre, floor(2 h_g / dr) + 1 >= 2^16, i.e. 2 h_g / dr >= 65535.
    const double dr = waveform(kWaveformId).dr_m;
    const bool too_many = c.range == RangeVariant::ABS_GRID ? 2.0 * hg / dr >= 65535.0 : hg / dr >= 32767.5;
    if (too_many) out.push_back({"CFG_BIN_COUNT", "radar.range.track_gate_half_m"});
  }
  if (c.ref.dwell_time_us < 1) out.push_back({"CFG_RANGE", "radar.dwell_time_us"});
  if (c.ref.stc_exponent < 0 || c.ref.stc_exponent > 8) out.push_back({"CFG_RANGE", "radar.stc.exponent"});
  // CH10 combination rule 6 (6.4.6): the experimental GAUSS pattern has no difference channel.
  if (c.pattern == PatternVariant::GAUSS && c.monopulse == MonopulseVariant::BLAIR_SIGNAL)
    out.push_back({"CFG_COMBINATION", "MDL-RAD-PATTERN-v1:GAUSS + MDL-RAD-MONOPULSE-v1:BLAIR-SIGNAL", gauss_hint});
  // The calibrated inverse requires the reference array shape (CH06 6.8.4).
  if (c.monopulse == MonopulseVariant::BLAIR_CAL) {
    if (c.pattern != PatternVariant::BLAIR_PI)
      out.push_back({"CFG_COMBINATION", "MDL-RAD-PATTERN-v1:GAUSS + MDL-RAD-MONOPULSE-v1:BLAIR-CAL", gauss_hint});
    if (c.ref.n_elem != kElemPerSide) out.push_back({"CFG_COMBINATION", "radar.n_elem", shape_hint});
    if (c.ref.pattern_squint0_deg != kSquint0Deg) out.push_back({"CFG_COMBINATION", "radar.pattern.squint0_deg", shape_hint});
  }
  // SNR-GAUSS keys (6.6.2).
  if (!(c.range_snr_k_lin > 0.0 && c.range_snr_k_lin <= 1.0)) out.push_back({"CFG_RANGE", "radar.range.snr_k_lin"});
  if (!(c.range_snr_fixed_frac_lin >= 0.0 && c.range_snr_fixed_frac_lin <= 0.1))
    out.push_back({"CFG_RANGE", "radar.range.snr_fixed_frac_lin"});
  return out;
}

}  // namespace sim::world::radar
