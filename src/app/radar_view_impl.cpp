// SPDX-License-Identifier: MIT
// src/app/radar_view_impl.cpp (sim_app). See radar_view_impl.hpp.
#include "app/radar_view_impl.hpp"

#include <utility>

#include "control/rrm/threshold.hpp"
#include "core/num/bw_table.hpp"
#include "world/radar/energy.hpp"
#include "world/radar/link.hpp"
#include "world/radar/scanloss.hpp"
#include "world/radar/waveform.hpp"

namespace sim::app {

namespace wr = world::radar;
namespace ph = control::plugin_host;

namespace {

// The radar constants of the run: the waveform table of Blair tab. 2.2 with the dwell energy at the run's P_t, and the
// reference keys of CH06 6.2 as resolved (RadarConfig::ref).
ph::RadarConstants radar_constants(const wr::RadarReference& ref, plugin::MayChangeMask may_change) {
  ph::RadarConstants c;
  for (int w = 1; w <= 8; ++w) {   // Blair tab. 2.2 (CH06 MDL-RAD-WAVEFORM-v1)
    const wr::Waveform& x = wr::waveform(w);
    c.waveforms.push_back(plugin::WaveformInfo{static_cast<std::int8_t>(x.id), x.tau_e_s, x.n_sub, x.dr_m,
                                               wr::dwell_energy_j(x, ref.pt_w)});
  }
  c.monopulse_slope0_lin = ref.monopulse_km0_prad;
  c.wavelength_m = ref.wavelength_m;
  c.k0_jpk = wr::kBoltzmannJpk;
  c.t0_k = ref.t0_k;
  c.may_change = may_change;
  return c;
}

}  // namespace

RadarViewImpl::RadarViewImpl(const control::rrm::RrmConfig& rrm_cfg, const wr::RadarConfig& radar_cfg,
                             std::shared_ptr<const wr::AntennaPattern> pattern, plugin::MayChangeMask may_change)
    : pattern_(std::move(pattern)),
      model_(*pattern_, radar_cfg),
      view_(rrm_cfg,
            control::rrm::ThresholdTable(rrm_cfg.pfa, rrm_cfg.look_combine, rrm_cfg.max_dwells_per_look),
            radar_constants(radar_cfg.ref, may_change), &model_) {}

// SPEC-GAP: RadarView::beamwidth_rad has an axis argument, while CH06 6.4.5 gives one table per pattern variant: the
// BE-SEPARABLE axis factor is the same function on both axes, so both axes read the same table.
double RadarViewImpl::Model::beamwidth_rad(int /*axis*/, bool two_way, double off_broadside_rad) const {
  return num::bw_table_read(two_way ? pattern_.two_way() : pattern_.one_way(), off_broadside_rad);
}

double RadarViewImpl::Model::scan_gain_db(double b_rad, double e_rad) const {   // G_sc at a pointing (EQ-06-023)
  const wr::AxisPoint x = pattern_.axis_args(b_rad, e_rad);
  return pattern_.scan_gain_db(pattern_.eval(x, x));
}

double RadarViewImpl::Model::scan_loss_amp_lin(double b_rad, double e_rad) const {   // c_s (EQ-06-028)
  return wr::scan_factor(scan_loss_, b_rad, e_rad, pattern_.tilt_rad());
}

double RadarViewImpl::Model::stc_gain_lin(double r_m) const { return wr::stc_gain(r_m, ref_); }

}  // namespace sim::app
