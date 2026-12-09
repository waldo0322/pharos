// SPDX-License-Identifier: MIT
// CH06 6.2, 6.3, 6.12: TV-RAD-001, TV-RAD-002, TV-RAD-003, TV-RAD-006 and REQ-RAD-002, -003, -028.
#include <bit>
#include <cmath>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "radar_test_util.hpp"
#include "world/radar/link.hpp"
#include "world/radar/timing.hpp"
#include "world/radar/waveform.hpp"

using namespace sim::world::radar;
using radartest::db;
using radartest::rel;
using sim::Time;

namespace {
std::uint64_t bits(double x) { return std::bit_cast<std::uint64_t>(x); }
}  // namespace

TEST_CASE("TV-RAD-001 link SNR of tab. 2.2 and the STC rows", "[radar][link][TV-RAD-001]") {
  const double expect[8] = {-1.0967, 1.1218, 3.6746, 5.2716, 8.2819, 11.2922, 14.3025, 17.3128};
  const double printed[8] = {-1, 1, 3.7, 5.3, 8.3, 11.3, 14.3, 17.3};
  const double om = omega0(LinkVariant::PUBLISHED);
  for (int w = 1; w <= 8; ++w) {
    INFO("waveform " << w);
    const double s = db(link_snr(om, waveform(w).tau_e_s, 1.0, 100000.0, RadarReference{}));
    CHECK(std::fabs(s - expect[w - 1]) <= 1e-4 + 5e-5);  // 1e-4 dB tolerance; table rounded to 4 decimals
    CHECK(std::fabs(s - printed[w - 1]) <= (w <= 2 ? 0.5 : 0.05));  // REQ-RAD-001
  }
  const double r_km[3] = {14.0303, 20.0, 30.0};
  const double stc[3] = {41.5285, 39.9888, 38.2279};
  for (int q = 0; q < 3; ++q) {
    INFO("R = " << r_km[q] << " km");
    const double s = db(link_snr(om, waveform(8).tau_e_s, 1.0, r_km[q] * 1000.0, RadarReference{}));
    CHECK(std::fabs(s - stc[q]) <= 1e-4 + 5e-5);
  }
  // 30 km is the STC boundary: G_stc = 1 at R = R_stc, (R/R_stc)^3 = q*q*q just below.
  const RadarReference ref{};
  CHECK(stc_gain(30000.0, ref) == 1.0);
  CHECK(stc_gain(29999.0, ref) < 1.0);
  const double q = 7000.0 / 30000.0;
  CHECK(stc_gain(7000.0, ref) == q * q * q);
}

TEST_CASE("TV-RAD-002 Omega_0 and K_0 values and bits", "[radar][link][TV-RAD-002]") {
  const double ex = omega0(LinkVariant::EXACT);
  CHECK(std::fabs(db(ex) - 257.4307) <= 1e-4 + 5e-5);
  CHECK(rel(ex, 5.534409e25) <= 1e-6);
  CHECK(std::fabs(db(amplitude_const_k0(LinkVariant::PUBLISHED)) - 130.3051) <= 1e-4 + 5e-5);
  CHECK(std::fabs(db(amplitude_const_k0(LinkVariant::EXACT)) - 130.2205) <= 1e-4 + 5e-5);
  CHECK(bits(omega0(LinkVariant::PUBLISHED)) == bits(0x1.7ccb513534a81p+85));
  CHECK(bits(ex) == bits(0x1.6e3c88bc28c07p+85));
  CHECK(bits(amplitude_const_k0(LinkVariant::PUBLISHED)) == bits(0x1.383922a60df51p+43));
  CHECK(bits(amplitude_const_k0(LinkVariant::EXACT)) == bits(0x1.3232673dc503ap+43));
  // Record ([D] of 6.2): pow(10, 25.76) is not the literal (relative 3.6e-15).
  CHECK_NOFAIL(bits(std::pow(10.0, 25.76)) == bits(0x1.7ccb513534a99p+85));
  // PUBLISHED minus EXACT = 0.1693 dB (6.2).
  CHECK(std::fabs((db(omega0(LinkVariant::PUBLISHED)) - db(ex)) - 0.1693) <= 1e-4);
}

TEST_CASE("6.2 changed reference values: the link constant and the STC power follow them", "[radar][link][REFERENCE]") {
  // Default link inputs: PUBLISHED keeps the literal, EXACT the EQ-06-006 bits.
  const RadarReference def{};
  CHECK(def.link_inputs_default());
  CHECK(bits(omega0(LinkVariant::PUBLISHED, def)) == bits(0x1.7ccb513534a81p+85));
  CHECK(bits(omega0(LinkVariant::EXACT, def)) == bits(0x1.6e3c88bc28c07p+85));
  // One link input key other than its default: Omega_0 of PUBLISHED is EQ-06-006 of the declared values (6.2).
  RadarReference p2 = def;
  p2.pt_w = 2.0e6;  // twice P_t: the EQ-06-006 product doubles exactly
  CHECK_FALSE(p2.link_inputs_default());
  CHECK(bits(omega0(LinkVariant::PUBLISHED, p2)) == bits(omega0(LinkVariant::EXACT, p2)));
  CHECK(bits(omega0(LinkVariant::EXACT, p2)) == bits(2.0 * 0x1.6e3c88bc28c07p+85));
  CHECK(amplitude_const_k0(LinkVariant::PUBLISHED, p2) == std::sqrt(2.0 * omega0(LinkVariant::EXACT, p2)));
  for (int q = 0; q < 6; ++q) {
    RadarReference r = def;
    if (q == 0) r.gain_lin = 4000.0;
    if (q == 1) r.wavelength_m = 0.1;
    if (q == 2) r.prop_factor_lin = 0.9;
    if (q == 3) r.loss_tot_lin = 100.0;
    if (q == 4) r.t0_k = 300.0;
    if (q == 5) r.noise_figure_lin = 3.0;
    CHECK_FALSE(r.link_inputs_default());
    CHECK(bits(omega0(LinkVariant::PUBLISHED, r)) == bits(omega0(LinkVariant::EXACT, r)));
  }
  // The keys outside the link inputs leave Omega_0 alone.
  RadarReference st = def;
  st.stc_range_m = 20000.0;
  st.stc_exponent = 4;
  CHECK(st.link_inputs_default());
  CHECK(bits(omega0(LinkVariant::PUBLISHED, st)) == bits(0x1.7ccb513534a81p+85));
  // STC with another R_stc and exponent: (R / R_stc)^e as left-to-right products; e = 0 gives 1.
  const double q = 7000.0 / 20000.0;
  CHECK(stc_gain(7000.0, st) == q * q * q * q);
  CHECK(stc_gain(25000.0, st) == 1.0);
  st.stc_exponent = 0;
  CHECK(stc_gain(7000.0, st) == 1.0);
  // Energy with another P_t (EQ-06-076).
  CHECK(dwell_energy_j(waveform(8), 2.0e6) == 2.0e6 * 93.6e-6);
}

TEST_CASE("REQ-RAD-002 0.5 Gamma^2 equals the link SNR of the RCS sample", "[radar][link][REQ-RAD-002]") {
  double worst = 0.0;
  for (const LinkVariant lv : {LinkVariant::PUBLISHED, LinkVariant::EXACT}) {
    const double om = omega0(lv);
    const double k0 = amplitude_const_k0(lv);
    for (int w = 1; w <= 8; ++w) {
      for (const double r : {1000.0, 7300.0, 14030.3, 29999.0, 30000.0, 55555.5, 100000.0, 150000.0}) {
        for (const double sg : {1e-3, 0.05, 1.0, 7.7, 100.0}) {
          const double g = amplitude_gamma(k0, waveform(w).tau_e_s, sg, r, RadarReference{});
          const double a = 0.5 * g * g;
          const double b = link_snr(om, waveform(w).tau_e_s, sg, r, RadarReference{});
          worst = std::fmax(worst, rel(a, b));
        }
      }
    }
  }
  CHECK(worst <= 1e-12);
  CHECK(amplitude_gamma(amplitude_const_k0(LinkVariant::PUBLISHED), 93.6e-6, 0.0, 1e5, RadarReference{}) == 0.0);
}

TEST_CASE("TV-RAD-003 waveform derived columns", "[radar][waveform][TV-RAD-003][TST-RAD-004]") {
  // Table values of 6.3 as printed (rounded): tau_s ns, B MHz, sigma_R m, energy J, blind m, rx upper m.
  const double ts[8] = {150, 150, 150, 150, 150, 150, 600, 600};
  const double br[8] = {6.6667, 6.6667, 6.6667, 6.6667, 6.6667, 6.6667, 1.6667, 1.6667};
  const double sr[8] = {6.4952, 6.4952, 6.4952, 6.4952, 6.4952, 6.4952, 25.9808, 25.9808};
  const double en[8] = {1.35, 2.25, 4.05, 5.85, 11.70, 23.40, 46.80, 93.60};
  const double blind[8] = {202.36, 337.27, 607.08, 876.89, 1753.79, 3507.57, 7015.14, 14030.29};
  const double rxu[8] = {149693.87, 149558.96, 149289.15, 149019.34, 148142.44, 146388.66, 142881.09, 135865.94};
  const sim::geo::GeoConfig geo = radartest::make_geo();
  for (int w = 1; w <= 8; ++w) {
    INFO("waveform " << w);
    const Waveform& wf = waveform(w);
    const std::size_t q = static_cast<std::size_t>(w - 1);
    // Against exact decimal forms (relative 1e-9).
    CHECK(rel(sub_pulse_s(wf), ts[q] * 1e-9) <= 1e-9);
    CHECK(rel(noise_bandwidth_hz(wf), 1.0 / (ts[q] * 1e-9)) <= 1e-9);
    CHECK(rel(sigma_range_uniform_m(wf), wf.dr_m / 3.4641016151377544) <= 1e-9);
    CHECK(rel(dwell_energy_j(wf), en[q]) <= 1e-12);  // REQ-RAD-028
    const auto [rmin, rmax] = sim::geo::range_window_m(geo, wf.tau_e_s);
    CHECK(rel(rmin, 299792458.0 * wf.tau_e_s / 2.0) <= 1e-9);
    CHECK(rel(rmax, 299792458.0 * (1e-3 - wf.tau_e_s) / 2.0) <= 1e-9);
    // Against the printed table (half a unit of the last printed digit).
    CHECK(std::fabs(noise_bandwidth_hz(wf) / 1e6 - br[q]) <= 5e-5);
    CHECK(std::fabs(sigma_range_uniform_m(wf) - sr[q]) <= 5e-5);
    CHECK(std::fabs(rmin - blind[q]) <= 5e-3);
    CHECK(std::fabs(rmax - rxu[q]) <= 5e-3);
    // Delta r = 0.5 c tau_s with c = 3e8 (published, PRM-603).
    CHECK(rel(wf.dr_m, 0.5 * 3e8 * sub_pulse_s(wf)) <= 1e-12);
  }
}

TEST_CASE("TV-RAD-006 truth evaluation times and time tags", "[radar][timing][TV-RAD-006]") {
  // SEQUENTIAL t^tr_i = t_s + 1000 i (EQ-06-013; also the tag of a BLAIR-OR detection of dwell i, EQ-06-014) and the
  // NCI tags of k = 1, 2, 3, 5.
  const Time ts = 1234000;
  const Time nci_tag[4] = {1234000, 1234500, 1235000, 1236000};
  const int ks[4] = {1, 2, 3, 5};
  for (int q = 0; q < 4; ++q) {
    const int k = ks[q];
    for (int i = 0; i < k; ++i) CHECK(dwell_start_us(ts, i, kDwellTimeUs) == ts + 1000 * i);
    CHECK(meas_time_nci_us(ts, k, kDwellTimeUs) == nci_tag[q]);
  }
}

TEST_CASE("REQ-RAD-003 a look takes k x 1000 us whatever the waveform", "[radar][timing][REQ-RAD-003][TST-RAD-004]") {
  for (int w = 1; w <= 8; ++w) {
    (void)waveform(w);
    for (int k = 1; k <= 5; ++k) CHECK(look_end_us(5000000, k, kDwellTimeUs) - 5000000 == Time{1000} * k);
  }
}
