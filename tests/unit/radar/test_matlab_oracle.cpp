// SPDX-License-Identifier: MIT
// The MATLAB oracle parts of the CH06 vectors, against the outputs of the oracle scripts tools/matlab/ch06/
// (tv_rad_matlab_data.hpp): TV-RAD-013 (phased.URA), TV-RAD-014 (ambgfun), TV-RAD-017, TV-RAD-018 (detectability),
// TV-RAD-019 (integral), TV-RAD-031 (ncx2cdf / marcumq / integral grid).
#include <cmath>

#include <catch2/catch_test_macros.hpp>

#include "pdcalc_oracle.hpp"
#include "radar_test_util.hpp"
#include "tv_rad_matlab_data.hpp"
#include "world/radar/doppler.hpp"
#include "world/radar/scanloss.hpp"
#include "world/radar/waveform.hpp"

using namespace sim::world::radar;
using radar_oracle::Case;
using radar_oracle::Comb;
using radartest::db;
using radartest::deg;
using radartest::lin;

namespace {
Case sw_case(int sw) {
  switch (sw) {
    case 0: return Case::SW0;
    case 1: return Case::SW1;
    case 2: return Case::SW2;
    case 3: return Case::SW3;
    default: return Case::SW4;
  }
}
}  // namespace

TEST_CASE("TV-RAD-031 EXACT against the MATLAB grid", "[radar][pdcalc][matlab][TV-RAD-031]") {
  double nci = 0.0;
  double or_quad = 0.0;
  double or_closed = 0.0;
  for (const auto& g : tvmat::kGrid) {
    const double pfa = g[0];
    const int k = static_cast<int>(g[1]);
    const double s = lin(g[2]);
    const Case nc[5] = {Case::SW0, Case::SW1, Case::SW2, Case::SW3, Case::SW4};
    for (int q = 0; q < 5; ++q)
      nci = std::fmax(nci, std::fabs(radar_oracle::pd_look(s, k, pfa, nc[q], Comb::NCI) - g[3 + static_cast<std::size_t>(q)]));
    or_quad = std::fmax(or_quad, std::fabs(radar_oracle::pd_look(s, k, pfa, Case::SW1, Comb::BLAIR_OR) - g[8]));
    or_quad = std::fmax(or_quad, std::fabs(radar_oracle::pd_look(s, k, pfa, Case::SW3, Comb::BLAIR_OR) - g[9]));
    or_closed = std::fmax(or_closed, std::fabs(radar_oracle::pd_look(s, k, pfa, Case::SW0, Comb::BLAIR_OR) - g[10]));
    or_closed = std::fmax(or_closed, std::fabs(radar_oracle::pd_look(s, k, pfa, Case::SW2, Comb::BLAIR_OR) - g[11]));
    or_closed = std::fmax(or_closed, std::fabs(radar_oracle::pd_look(s, k, pfa, Case::SW4, Comb::BLAIR_OR) - g[12]));
  }
  WARN("TV-RAD-031: max |dPd| NCI " << nci << ", BLAIR-OR SW1/SW3 " << or_quad << ", BLAIR-OR SW0/SW2/SW4 " << or_closed
                                    << " (spec: 1.2e-13, 4.5e-11, 1e-14)");
  CHECK(nci <= 1e-9);
  CHECK(or_quad <= 1e-9);
  CHECK(or_closed <= 1e-9);
  // The spec's recorded accuracies (6.10.2, 6.10.3), with the 15-digit printing of the MATLAB output.
  CHECK(nci <= 1.2e-13 + 1e-15);
  CHECK(or_quad <= 4.5e-11 + 1e-15);
  CHECK(or_closed <= 1e-14 + 1e-15);
}

TEST_CASE("TV-RAD-018 required SNR against MATLAB detectability", "[radar][pdcalc][matlab][TV-RAD-018]") {
  double mx[5] = {0, 0, 0, 0, 0};
  for (const tvmat::Req& r : tvmat::kDetectability) {
    const double ex = radar_oracle::req_snr_db(r.pd, r.n, 1e-6, sw_case(r.sw), Comb::NCI);
    mx[r.sw] = std::fmax(mx[r.sw], std::fabs(ex - r.db));
  }
  WARN("TV-RAD-018: max |EXACT - detectability| SW0 " << mx[0] << " SW1 " << mx[1] << " SW3 " << mx[3] << " SW4 " << mx[4]
                                                       << " dB (spec: at most 0.114, 0.019, 0.016, 0.085, k = 1 - 5)");
  CHECK(mx[1] <= 0.1);
  CHECK(mx[3] <= 0.1);
  CHECK(mx[4] <= 0.1);
  // 6.10.5: upper bounds over k = 1 - 5 (printed to three decimals).
  CHECK(mx[0] <= 0.114 + 5e-4);
  CHECK(mx[1] <= 0.019 + 5e-4);
  CHECK(mx[3] <= 0.016 + 5e-4);
  CHECK(mx[4] <= 0.085 + 5e-4);
}

TEST_CASE("TV-RAD-017 and TV-RAD-019 against the MATLAB integral oracle", "[radar][pdcalc][matlab][TV-RAD-019]") {
  const double s = radartest::s100();
  double m17 = 0.0;
  for (const auto& r : tvmat::kP100) {
    const int k = static_cast<int>(r[0]);
    const double v[8] = {radar_oracle::pd_look(s, k, 1e-6, Case::SW3, Comb::BLAIR_OR),
                         radar_oracle::pd_look(s, k, 1e-6, Case::SW3, Comb::NCI),
                         radar_oracle::pd_look(s, k, 1e-6, Case::SW4, Comb::NCI),
                         radar_oracle::pd_look(s, k, 1e-6, Case::SW4, Comb::BLAIR_OR),
                         radar_oracle::pd_look(s, k, 1e-6, Case::SW1, Comb::NCI),
                         radar_oracle::pd_look(s, k, 1e-6, Case::SW1, Comb::BLAIR_OR),
                         radar_oracle::pd_look(s, k, 1e-6, Case::SW0, Comb::NCI),
                         radar_oracle::pd_look(s, k, 1e-6, Case::SW0, Comb::BLAIR_OR)};
    for (int q = 0; q < 8; ++q) m17 = std::fmax(m17, std::fabs(v[q] - r[1 + static_cast<std::size_t>(q)]));
  }
  // The MATLAB script uses Omega0 = 10^(257.6/10) and min(1, (R/30e3)^3) for its SNR; the same as EQ-06-007 up to
  // the 6.2 bit rule, so the comparison is made at the MATLAB SNR of each row.
  double m19_or = 0.0;
  double m19_nci = 0.0;
  for (const auto& r : tvmat::kPdRange) {
    const double rr = r[1] * 1e3;
    const double g = std::fmin(1.0, (rr / 30e3) * (rr / 30e3) * (rr / 30e3));
    const double sb = std::pow(10.0, 25.76) * 93.6e-6 * r[0] * g / (rr * rr * rr * rr);
    const int k = static_cast<int>(r[2]);
    m19_or = std::fmax(m19_or, std::fabs(radar_oracle::pd_look(sb, k, 1e-6, Case::SW3, Comb::BLAIR_OR) - r[3]));
    m19_nci = std::fmax(m19_nci, std::fabs(radar_oracle::pd_look(sb, k, 1e-6, Case::SW3, Comb::NCI) - r[4]));
    m19_nci = std::fmax(m19_nci, std::fabs(radar_oracle::pd_look(sb, k, 1e-6, Case::SW4, Comb::NCI) - r[5]));
  }
  WARN("TV-RAD-017 vs MATLAB: " << m17 << "; TV-RAD-019 vs MATLAB: BLAIR-OR " << m19_or << ", NCI " << m19_nci
                                << " (spec 7.2e-12, 5.1e-13)");
  CHECK(m17 <= 1e-9);
  CHECK(m19_or <= 1e-9);
  CHECK(m19_nci <= 1e-9);
}

TEST_CASE("TV-RAD-013 PROJECTED against phased.URA directivity", "[radar][scanloss][matlab][TV-RAD-013]") {
  const double d0 = tvmat::kUra[0][1];
  const double expect[3] = {-0.6223, -1.5038, -3.0692};
  for (int q = 1; q <= 3; ++q) {
    const double az = tvmat::kUra[static_cast<std::size_t>(q)][0];
    const double change = tvmat::kUra[static_cast<std::size_t>(q)][1] - d0;
    CHECK(std::fabs(change - expect[q - 1]) <= 1e-4);
    CHECK(std::fabs(db(std::cos(deg(az))) - change) <= 0.1);  // oracle tolerance 0.1 dB
  }
}

TEST_CASE("TV-RAD-014 Doppler factor against the ambgfun zero-delay cut", "[radar][doppler][matlab][TV-RAD-014]") {
  const double tau = waveform(8).tau_e_s;
  for (const auto& a : tvmat::kAmb) {
    const double fd = a[0];
    const double vr = fd * kWavelengthM / 2.0;  // Delta f_d = 2 (v_r - v_hat) / lambda
    const double cd = doppler_factor(DopplerVariant::RESIDUAL, vr, 0.0, tau, kWavelengthM);
    CHECK(std::fabs(cd - a[2]) <= 1e-6);         // the script's |sinc| (printed to 6 decimals)
    CHECK(std::fabs(cd - a[1]) <= 3.3e-4 + 1e-6);  // ambgfun grid value
  }
}
