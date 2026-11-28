// SPDX-License-Identifier: MIT
// src/control/trackmgmt/coverage_exit.cpp (sim_control). MDL-TRK-COVEXIT-v1, CH07 7.11.
#include "control/trackmgmt/coverage_exit.hpp"

#include <pharos/geo.hpp>

namespace sim::control {

geo::Coverage predicted_coverage(const geo::GeoConfig& cfg, const Vec<3>& p_pred_enu_m, double tau_e_s, double margin_m) {
  return geo::coverage(cfg, p_pred_enu_m, tau_e_s, margin_m);
}

}  // namespace sim::control
