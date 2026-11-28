// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/detect.hpp (sim_world). MDL-RAD-DETECT-v1 (CH06 6.7): the threshold relations EQ-06-043,
// EQ-06-044 (through INF-NUM-v1 N4, src/core/num/gammainv.cpp), the decision EQ-06-045 and the P_fa rule EQ-06-061
// (6.9.3: the design P_fa applies to each decision). The control software computes the commanded threshold with
// these (REQ-RAD-017); the sensor only compares.

#include "core/num/gammainv.hpp"

namespace sim::world::radar {

// eta_k = Q^-1(k, Pfa) (EQ-06-044) by N4; eta_1 = -ln Pfa exactly.
[[nodiscard]] num::EtaResult threshold_nci(int k, double pfa) noexcept;
// eta = -log(P_fa,d) with P_fa,d = Pfa (EQ-06-043, EQ-06-061): the threshold of one BLAIR-OR dwell decision.
// OutOfDomain unless 0 < Pfa < 1.
[[nodiscard]] num::Scalar threshold_dwell(double pfa) noexcept;
// Q(k, x) = e^-x sum_{m<k} x^m / m! (EQ-06-044 closed form), as used for p0 of FA_SAMPLE.
[[nodiscard]] double q_closed(int k, double x) noexcept;
// EQ-06-045: strict inequality.
[[nodiscard]] constexpr bool detected(double snr_lin, double threshold_lin) noexcept { return snr_lin > threshold_lin; }

}  // namespace sim::world::radar
