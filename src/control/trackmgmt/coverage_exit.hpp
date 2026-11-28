// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/control/trackmgmt/coverage_exit.hpp (sim_control, internal). MDL-TRK-COVEXIT-v1 (CH07 7.11, EQ-07-059):
// the CH04 coverage function applied to the predicted position.
#pragma once

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

namespace sim::control {

// EQ-07-059: C(p^-; tau_e(w), m_r) = sim::geo::coverage (CH04 EQ-04-038, 4.5.3). A position within 1 m of the
// origin gives (false, RANGE_WINDOW) instead of E-NUM (CH04 4.5.3).
[[nodiscard]] geo::Coverage predicted_coverage(const geo::GeoConfig& cfg, const Vec<3>& p_pred_enu_m, double tau_e_s,
                                               double margin_m);

}  // namespace sim::control
