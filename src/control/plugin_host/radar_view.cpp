// SPDX-License-Identifier: MIT
// src/control/plugin_host/radar_view.cpp (sim_control). RadarView of CH08 8.6.4.
#include "control/plugin_host/radar_view.hpp"

#include <limits>

#include "control/rrm/job.hpp"

namespace sim::control::plugin_host {

namespace {
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
}

HostRadarView::HostRadarView(const rrm::RrmConfig& cfg, const rrm::ThresholdTable& thresholds, RadarConstants constants,
                             const IRadarModelQueries* model)
    : cfg_(cfg), thresholds_(thresholds), c_(std::move(constants)), model_(model) {}

double HostRadarView::beamwidth_rad(int axis, bool two_way, double off_broadside_rad) const {
  return model_ ? model_->beamwidth_rad(axis, two_way, off_broadside_rad) : kNaN;
}
double HostRadarView::scan_gain_db(double b_rad, double e_rad) const {
  return model_ ? model_->scan_gain_db(b_rad, e_rad) : kNaN;
}
double HostRadarView::scan_loss_amp_lin(double b_rad, double e_rad) const {
  return model_ ? model_->scan_loss_amp_lin(b_rad, e_rad) : kNaN;
}
double HostRadarView::stc_gain_lin(double r_m) const { return model_ ? model_->stc_gain_lin(r_m) : kNaN; }

Time HostRadarView::host_look_us() const {   // k_init t_max + t_sw
  return rrm::exec_time(cfg().init_dwells, cfg().dwell.longest_us, cfg().beam_switch_us);
}

plugin::SearchInfo HostRadarView::search() const {
  const rrm::SearchConfig& s = cfg().search;
  plugin::SearchInfo i{};
  i.variant = static_cast<std::uint8_t>(s.variant);
  i.rho_search_lin = rrm::rho_search(cfg());
  i.frame_us = i.period_us = i.block_us = i.block_period_us = i.phase_us = plugin::kNoTime;
  i.dwells_per_frame = 0;
  if (s.variant == rrm::SearchVariant::SCHEDULED) {
    i.frame_us = s.frame_us;
    i.period_us = s.frame_us / s.dwells_per_frame;
    i.phase_us = s.phase_us;
    i.dwells_per_frame = static_cast<std::int32_t>(s.dwells_per_frame);
  } else if (s.variant == rrm::SearchVariant::RESERVED) {
    i.block_us = s.block_us;
    i.block_period_us = s.block_period_us;
    i.phase_us = s.phase_us;
  }
  return i;
}

}  // namespace sim::control::plugin_host
