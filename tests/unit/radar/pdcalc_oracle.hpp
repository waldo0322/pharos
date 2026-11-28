// SPDX-License-Identifier: MIT
// tests/unit/radar/pdcalc_oracle.hpp. MDL-RAD-PDCALC-v1 (CH06 6.10), ORACLE only (ADR-9006), variant EXACT: the NCI
// series (EQ-06-064, EQ-06-065), the BLAIR-OR look Pd (EQ-06-066 - EQ-06-068) and the required SNR (EQ-06-072).
// SPEC-GAP: CH06 places this in tests/oracle/pdcalc.cpp, outside this unit's files; it lives under tests/unit/radar/.
#pragma once

#include <cstdint>

#include "world/radar/detect.hpp"

namespace radar_oracle {

enum class Case : std::uint8_t { SW0, SW1, SW2, SW3, SW4 };
enum class Comb : std::uint8_t { NCI, BLAIR_OR };

// K of EQ-06-063 (0 means infinity, SW0).
double gamma_k(Case c, int k);
// EQ-06-064 / EQ-06-065 with mean signal sum xbar = k S-bar; K = 0 means infinity.
double pd_nci_series(double xbar, int k, double eta, double K);
// p_0(x): steady single-dwell Pd (EQ-06-064 with k = 1, K = infinity).
double p0_steady(double x, double eta);
// EQ-06-066: single-dwell closed forms SW1 and SW3.
double p1_sw1(double s, double eta);
double p3_sw3(double s, double eta);
// EQ-06-067 / EQ-06-068 for one dwell threshold eta.
double pd_blair_or(double s, int k, double eta, Case c);
// look Pd for (S-bar, k, Pfa, case, combination); the design Pfa applies to each decision (EQ-06-061).
double pd_look(double s, int k, double pfa, Case c, Comb comb);
// EQ-06-072, EXACT: required per-dwell SNR (dB) on [-30, 80] dB, tolerance 1e-9 dB (bisection).
double req_snr_db(double pd, int k, double pfa, Case c, Comb comb);

}  // namespace radar_oracle
