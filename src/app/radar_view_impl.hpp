// SPDX-License-Identifier: MIT
// src/app/radar_view_impl.hpp (sim_app). Member 2 of RunContext (CH02 2.4.6): the run's RadarView (CH08 8.6.4),
// built from the resolved configuration before the tracker and the resource manager.
//
// The RadarView object is the plug-in host's HostRadarView (sim_control). This class builds what it needs and owns
// it: the detection thresholds (MDL-RRM-PFA-v1), the radar constants of CH06 and the CH06 functions behind the view
// (beamwidth, scan gain, scan loss, STC), which sim_control cannot reach and the run assembler supplies from the
// run's antenna pattern.
#pragma once

#include <memory>

#include <pharos/plugin_api.hpp>

#include "control/plugin_host/radar_view.hpp"
#include "control/rrm/rrm_config.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/radar_params.hpp"

namespace sim::app {

class RadarViewImpl {
 public:
  // pattern: the antenna pattern of the run (variant, angle argument, norm and site of the resolved configuration);
  // the sensor copies its beamwidth tables. may_change: radar_control.policy_may_change.
  RadarViewImpl(const control::rrm::RrmConfig& rrm_cfg, const world::radar::RadarConfig& radar_cfg,
                std::shared_ptr<const world::radar::AntennaPattern> pattern, plugin::MayChangeMask may_change);
  RadarViewImpl(const RadarViewImpl&) = delete;
  RadarViewImpl& operator=(const RadarViewImpl&) = delete;

  [[nodiscard]] const plugin::RadarView& view() const noexcept { return view_; }
  [[nodiscard]] const world::radar::AntennaPattern& pattern() const noexcept { return *pattern_; }

 private:
  // CH06 EQ-06-027, EQ-06-023, EQ-06-028 and EQ-06-002 from the run's pattern and variants.
  class Model final : public control::plugin_host::IRadarModelQueries {
   public:
    Model(const world::radar::AntennaPattern& pattern, const world::radar::RadarConfig& radar_cfg) noexcept
        : pattern_(pattern), scan_loss_(radar_cfg.scan_loss), ref_(radar_cfg.ref) {}
    double beamwidth_rad(int axis, bool two_way, double off_broadside_rad) const override;
    double scan_gain_db(double b_rad, double e_rad) const override;
    double scan_loss_amp_lin(double b_rad, double e_rad) const override;
    double stc_gain_lin(double r_m) const override;

   private:
    const world::radar::AntennaPattern& pattern_;
    world::radar::ScanLossVariant scan_loss_;
    world::radar::RadarReference ref_;   // radar.stc.range_m and radar.stc.exponent of EQ-06-002
  };

  std::shared_ptr<const world::radar::AntennaPattern> pattern_;
  Model model_;
  control::plugin_host::HostRadarView view_;
};

}  // namespace sim::app
