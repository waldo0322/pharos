// SPDX-License-Identifier: MIT
// src/control/plugin_host/radar_view.hpp (sim_control, internal). The host's RadarView (CH08 8.6.4): radar and
// world-rule constants of the run. It is built before the tracker and the resource manager (CH02 2.4.6 member 2),
// from the resource manager's configuration and a threshold table of its own.
#pragma once

#include <span>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "control/rrm/rrm_config.hpp"
#include "control/rrm/threshold.hpp"

namespace sim::control::plugin_host {

// CH06 functions behind RadarView. SPEC-GAP: they belong to the sensor model (CH06 6.4, 6.2; sim_world is out of
// reach of sim_control), so the run assembly supplies an implementation built from the same pure functions. With
// none, the getters return NaN.
class IRadarModelQueries {
 public:
  virtual ~IRadarModelQueries() = default;
  virtual double beamwidth_rad(int axis, bool two_way, double off_broadside_rad) const = 0;   // CH06 EQ-06-027
  virtual double scan_gain_db(double b_rad, double e_rad) const = 0;                         // CH06 EQ-06-023
  virtual double scan_loss_amp_lin(double b_rad, double e_rad) const = 0;                    // CH06 EQ-06-028
  virtual double stc_gain_lin(double r_m) const = 0;                                         // CH06 EQ-06-002
};

struct RadarConstants {                       // values of the run not held by RrmConfig
  std::vector<plugin::WaveformInfo> waveforms;  // Blair tab. 2.2, 8 entries (CH06 MDL-RAD-WAVEFORM-v1)
  double monopulse_slope0_lin = 48.0;         // k_m0 (CH06 EQ-06-050)
  double wavelength_m = 0.0;                  // radar.wavelength_m (CH06 6.2)
  double k0_jpk = 0.0;                        // Boltzmann constant as published (CH06 6.2)
  double t0_k = 0.0;                          // reference noise temperature (CH06 6.2)
  plugin::MayChangeMask may_change = 0;       // radar_control.policy_may_change
};

class HostRadarView final : public plugin::RadarView {
 public:
  HostRadarView(const rrm::RrmConfig& cfg, const rrm::ThresholdTable& thresholds, RadarConstants constants,
                const IRadarModelQueries* model);

  Time dwell_us() const override { return cfg().dwell_us; }
  int max_dwells_per_look() const override { return cfg().max_dwells_per_look; }
  Time min_revisit_us() const override { return cfg().min_revisit_us; }
  Time beam_switch_us() const override { return cfg().beam_switch_us; }
  std::span<const plugin::WaveformInfo> waveforms() const override { return c_.waveforms; }
  std::int8_t waveform_id() const override { return cfg().waveform_id; }
  double pfa() const override { return cfg().pfa; }
  std::uint8_t look_combine() const override { return static_cast<std::uint8_t>(cfg().look_combine); }
  double threshold_lin(int k) const override { return thresholds_.track_threshold(k); }
  double beamwidth_rad(int axis, bool two_way, double off_broadside_rad) const override;
  double scan_gain_db(double b_rad, double e_rad) const override;
  double scan_loss_amp_lin(double b_rad, double e_rad) const override;
  double stc_gain_lin(double r_m) const override;
  double monopulse_slope0_lin() const override { return c_.monopulse_slope0_lin; }
  double wavelength_m() const override { return c_.wavelength_m; }
  double k0_jpk() const override { return c_.k0_jpk; }
  double t0_k() const override { return c_.t0_k; }
  Time host_look_us() const override;
  double face_tilt_rad() const override { return cfg().geo.site.tilt_rad; }
  double fov_b_max_rad() const override { return cfg().geo.b_max_rad; }
  double fov_eb_max_rad() const override { return cfg().geo.eb_max_rad; }
  const sim::geo::GeoConfig& geo() const override { return cfg().geo; }
  double track_gate_half_m() const override { return cfg().track_gate_half_m; }
  plugin::SearchInfo search() const override;
  std::uint8_t timeline_variant() const override { return static_cast<std::uint8_t>(cfg().timeline); }
  std::uint8_t overload_variant() const override { return static_cast<std::uint8_t>(cfg().overload); }
  std::uint8_t decision_overhead_variant() const override {
    return static_cast<std::uint8_t>(cfg().decision_overhead);
  }
  std::uint8_t relook_variant() const override { return static_cast<std::uint8_t>(cfg().relook); }
  plugin::MayChangeMask may_change() const override { return c_.may_change; }

 private:
  const rrm::RrmConfig& cfg() const noexcept { return cfg_; }
  rrm::RrmConfig cfg_;
  rrm::ThresholdTable thresholds_;
  RadarConstants c_;
  const IRadarModelQueries* model_;
};

}  // namespace sim::control::plugin_host
