// SPDX-License-Identifier: MIT
// CH06 6.6, 6.6b, 6.7: TV-RAD-004, TV-RAD-005, TV-RAD-014, TV-RAD-029, TV-RAD-032 - TV-RAD-034, TV-RAD-036.
#include <cmath>
#include <cstdint>
#include <set>

#include <catch2/catch_test_macros.hpp>

#include "core/rng/key.hpp"
#include "radar_test_util.hpp"
#include "world/radar/link.hpp"
#include "world/radar/range_gate.hpp"
#include "world/radar/radar_sensor.hpp"
#include "world/radar/doppler.hpp"
#include "world/radar/scanloss.hpp"
#include "world/radar/waveform.hpp"

using namespace sim::world::radar;
using radartest::db;
using radartest::lin;
using radartest::rel;

TEST_CASE("TV-RAD-004 gate bin counts", "[radar][range][TV-RAD-004]") {
  CHECK(gate_bins(RangeVariant::GATE_RELATIVE, 1e5, 775.0, 22.5).bins.count() == 69);
  CHECK(gate_bins(RangeVariant::GATE_RELATIVE, 1e5, 775.0, 90.0).bins.count() == 19);
  CHECK(gate_bins(RangeVariant::SNR_GAUSS, 1e5, 775.0, 90.0).bins.count() == 19);
  for (const double dr : {22.5, 90.0}) {
    std::set<std::int32_t> counts;
    for (int m = 0; m <= 2000; ++m) {
      const double rh = 100000.0 + dr * (m / 2000.0);
      counts.insert(gate_bins(RangeVariant::ABS_GRID, rh, 775.0, dr).bins.count());
    }
    if (dr == 22.5) CHECK(counts == std::set<std::int32_t>{68, 69});
    else CHECK(counts == std::set<std::int32_t>{17, 18});
  }
}

TEST_CASE("TV-RAD-005 range measurement GATE-RELATIVE and ABS-GRID", "[radar][range][TV-RAD-005]") {
  const double rh = 100000.0;
  const double dr = 90.0;
  const double h = 775.0;
  const GateBins jr = gate_bins(RangeVariant::GATE_RELATIVE, rh, h, dr).bins;
  const GateBins ja = gate_bins(RangeVariant::ABS_GRID, rh, h, dr).bins;
  CHECK(ja.j_min == 1103);
  CHECK(ja.j_max == 1119);
  struct Row { double r; bool in; std::int32_t j; double rm; std::int32_t ja; };
  const Row rows[7] = {
      {100030.0, true, 0, 100000.0, 1111},   {100045.0, true, 1, 100090.0, 1112}, {99955.0, true, -1, 99910.0, 1111},
      {100050.0, true, 1, 100090.0, 1112},   {100775.0, true, 9, 100810.0, 1120},
      {100775.001, false, 0, 0.0, 1120},     {99225.0, true, -9, 99190.0, 1103},
  };
  for (const Row& r : rows) {
    INFO("R = " << r.r);
    const BinAssign a = assign_bin(RangeVariant::GATE_RELATIVE, r.r, rh, h, dr, jr);
    REQUIRE(a.ok);
    CHECK(a.in_gate == r.in);
    if (r.in) {
      CHECK(a.j == r.j);
      CHECK(bin_range_m(RangeVariant::GATE_RELATIVE, a.j, rh, dr) == r.rm);
      CHECK(jr.contains(a.j));
    }
    const BinAssign b = assign_bin(RangeVariant::ABS_GRID, r.r, rh, h, dr, ja);
    CHECK(b.j == r.ja);
    CHECK(b.in_gate == ja.contains(r.ja));
    CHECK(bin_range_m(RangeVariant::ABS_GRID, b.j, rh, dr) == r.ja * 90.0);
  }
  CHECK_FALSE(assign_bin(RangeVariant::ABS_GRID, 100775.0, rh, h, dr, ja).in_gate);  // 1120 outside J
  CHECK(rd(0.5) == 1);
  CHECK(rd(-0.5) == -1);   // EQ-06-036: ties away from zero
  CHECK(rd(1102.5) == 1103);
  CHECK(bin_range_m(RangeVariant::GATE_RELATIVE, 0, 1e5, 90.0) == 1e5);
  // Domain: |rtilde / dr| >= 2^31 is E-NUM.
  const GateBins big = gate_bins(RangeVariant::GATE_RELATIVE, 0.0, 3e11, 90.0).bins;
  CHECK_FALSE(assign_bin(RangeVariant::GATE_RELATIVE, 2.5e11, 0.0, 3e11, 90.0, big).ok);
  // The bound is 2^31 - 1/2, so that rd[x] fits int32_t (6.6.2 domain, rule RAD_RANGE_BIN). dr = 1 m gives x = R.
  const GateBins any{INT32_MIN, INT32_MAX};
  const BinAssign hi_in = assign_bin(RangeVariant::ABS_GRID, 2147483647.25, 0.0, 0.0, 1.0, any);
  REQUIRE(hi_in.ok);
  CHECK(hi_in.j == INT32_MAX);
  CHECK_FALSE(assign_bin(RangeVariant::ABS_GRID, 2147483647.5, 0.0, 0.0, 1.0, any).ok);
  CHECK_FALSE(assign_bin(RangeVariant::ABS_GRID, 2147483647.75, 0.0, 0.0, 1.0, any).ok);
  const BinAssign lo_in = assign_bin(RangeVariant::ABS_GRID, -2147483647.25, 0.0, 0.0, 1.0, any);
  REQUIRE(lo_in.ok);
  CHECK(lo_in.j == -INT32_MAX);
  CHECK_FALSE(assign_bin(RangeVariant::ABS_GRID, -2147483647.5, 0.0, 0.0, 1.0, any).ok);
  CHECK(gate_bins(RangeVariant::GATE_RELATIVE, 0.0, 2147483647.25, 1.0).ok);
  CHECK_FALSE(gate_bins(RangeVariant::GATE_RELATIVE, 0.0, 2147483647.5, 1.0).ok);
}

TEST_CASE("TV-RAD-014 Doppler matching factor", "[radar][doppler][TV-RAD-014][REQ-RAD-015][TST-RAD-008]") {
  const double v[5] = {10, 50, 100, 300, 457};
  const double f[5] = {-0.0089, -0.2237, -0.9091, -10.4080, -18.4637};
  const double tau = waveform(8).tau_e_s;
  for (int q = 0; q < 5; ++q) {
    const double cd = doppler_factor(DopplerVariant::RESIDUAL, v[q], 0.0, tau, kWavelengthM);
    CHECK(std::fabs(20.0 * std::log10(cd) - f[q]) <= 1e-4);
    CHECK(std::fabs((0.0 - 20.0 * std::log10(cd)) + f[q]) <= 1e-4);  // doppler_loss_db
    // Only the residual counts.
    CHECK(doppler_factor(DopplerVariant::RESIDUAL, 250.0 + v[q], 250.0, tau, kWavelengthM) ==
          doppler_factor(DopplerVariant::RESIDUAL, 250.0 + v[q] - 250.0, 0.0, tau, kWavelengthM));
  }
  CHECK(doppler_factor(DopplerVariant::MATCHED, 457.0, 0.0, tau, kWavelengthM) == 1.0);
  CHECK(doppler_factor(DopplerVariant::RESIDUAL, 123.0, 123.0, tau, kWavelengthM) == 1.0);  // sinc(0) = 1
  // 6.14 #13: 1000 and 2000 m/s without matching.
  CHECK(std::fabs(20.0 * std::log10(doppler_factor(DopplerVariant::RESIDUAL, 1000.0, 0.0, tau, kWavelengthM)) - (-17.8886)) <= 1e-4);
  CHECK(std::fabs(20.0 * std::log10(doppler_factor(DopplerVariant::RESIDUAL, 2000.0, 0.0, tau, kWavelengthM)) - (-55.9046)) <= 1e-4);
  // lambda is radar.wavelength_m: another wavelength scales the Doppler offset (EQ-06-041).
  CHECK(doppler_factor(DopplerVariant::RESIDUAL, 50.0, 0.0, tau, 0.15) ==
        doppler_factor(DopplerVariant::RESIDUAL, 25.0, 0.0, tau, kWavelengthM));
}

TEST_CASE("TV-RAD-029 expected false alarms of a full gate, which the OFF variant omits", "[radar][fa][TV-RAD-029]") {
  const double pfa = 1e-6;
  CHECK(rel(gate_bins(RangeVariant::GATE_RELATIVE, 1e5, 775.0, 22.5).bins.count() * pfa, 6.9e-5) <= 1e-12);
  CHECK(rel(gate_bins(RangeVariant::GATE_RELATIVE, 1e5, 775.0, 90.0).bins.count() * pfa, 1.9e-5) <= 1e-12);
}

TEST_CASE("TV-RAD-032 SNR-GAUSS standard deviations", "[radar][range][TV-RAD-032][REQ-RAD-032][REQ-RAD-033][TST-RAD-017]") {
  const double xs[8] = {lin(2.0), 6.0, 13.815510557964274, lin(13.0), 53.86169297649393, lin(20.0), lin(30.0), lin(40.0)};
  struct Arm { double dr, k, f; double v[8]; };
  const Arm arms[4] = {
      {90.0, 1.0, 0.0, {25.980762, 25.980762, 17.121588, 14.247134, 8.671366, 6.363961, 2.012461, 0.636396}},
      {90.0, std::sqrt(3.0) / 3.141592653589793, 0.0, {25.980762, 14.323945, 9.439626, 7.854857, 4.780775, 3.508636, 1.109528, 0.350864}},
      {90.0, 1.0, 1.0 / 30.0, {26.153394, 26.153394, 17.382427, 14.559561, 9.175652, 7.035624, 3.612478, 3.066757}},
      {22.5, 1.0, 0.0, {6.495191, 6.495191, 4.280397, 3.561784, 2.167841, 1.590990, 0.503115, 0.159099}},
  };
  // The printed 6-decimal values, to half a unit of their last digit.
  for (const Arm& a : arms) {
    for (int q = 0; q < 8; ++q) {
      INFO("dr " << a.dr << " k " << a.k << " f " << a.f << " x " << xs[q]);
      CHECK(std::fabs(sigma_r_m(xs[q], a.dr, a.k, a.f) - a.v[q]) <= 5e-7);
    }
  }
  // The 17-digit values of 6.15.1: EQ-06-079, EQ-06-080 (reported: EQ-06-083) computed exactly at the binary64
  // inputs, tolerance relative 1e-12.
  const double exact[4][8] = {
      {25.980762113533159, 25.980762113533159, 17.121587989573134, 14.247134084406073, 8.6713658871188256,
       6.3639610306789277, 2.0124611797498107, 0.63639610306789277},
      {25.980762113533159, 14.323944878270581, 9.4396261941583778, 7.8548566976817652, 4.7807745763434304,
       3.5086356055515427, 1.1095279993106997, 0.35086356055515427},
      {26.153393661244041, 26.153393661244041, 17.382427197738957, 14.559561450093381, 9.1756518214396113,
       7.0356236397351443, 3.6124783736376886, 3.0667572450391309},
      {6.4951905283832899, 6.4951905283832899, 4.2803969973932835, 3.5617835211015182, 2.1678414717797064,
       1.5909902576697319, 0.50311529493745268, 0.15909902576697319},
  };
  for (int p = 0; p < 4; ++p) {
    for (int q = 0; q < 8; ++q) {
      const Arm& a = arms[p];
      INFO("exact: dr " << a.dr << " k " << a.k << " f " << a.f << " x " << xs[q]);
      CHECK(rel(sigma_r_m(xs[q], a.dr, a.k, a.f), exact[p][q]) <= 1e-12);
    }
  }
  const double rep_r[4] = {13.9, 20.0, 54.6, 1000.0};
  const double rep_v[4] = {17.718733, 14.599928, 8.692508, 2.013468};
  const double rep_exact[4] = {17.71873269655855, 14.599927901768628, 8.6925083544703776, 2.0134681656420729};
  for (int q = 0; q < 4; ++q) {
    CHECK(std::fabs(sigma_r_m(rep_r[q] - 1.0, 90.0, 1.0, 0.0) - rep_v[q]) <= 5e-7);
    CHECK(rel(sigma_r_m(rep_r[q] - 1.0, 90.0, 1.0, 0.0), rep_exact[q]) <= 1e-12);
  }
  const double nz[3] = {60.0, 25.0, 200.0};
  const double nk[3] = {3.0, 5.0, 5.0};
  const double nv[3] = {8.429272, 14.230249, 4.557327};
  const double nv_exact[3] = {8.4292723042352457, 14.230249470757707, 4.5573271518764998};
  for (int q = 0; q < 3; ++q) {
    CHECK(std::fabs(sigma_r_m(nz[q] - nk[q], 90.0, 1.0, 0.0) - nv[q]) <= 5e-7);
    CHECK(rel(sigma_r_m(nz[q] - nk[q], 90.0, 1.0, 0.0), nv_exact[q]) <= 1e-12);
  }
  // The cap applies for x < 6 k_R^2 (7.7815 dB) only; x <= 0 gives dr / sqrt(12).
  CHECK(sigma_rn_m(0.0, 90.0, 1.0) == 90.0 / std::sqrt(12.0));
  CHECK(sigma_rn_m(-3.0, 90.0, 1.0) == 90.0 / std::sqrt(12.0));
  // At x = 6 k_R^2 the capped branch gives dr * (1/sqrt(12)), one ulp above dr / sqrt(12) of the x <= 0 branch
  // (EQ-06-079 writes the two branches with different operations).
  CHECK(sigma_rn_m(6.0, 90.0, 1.0) == 90.0 * (1.0 / std::sqrt(12.0)));
  CHECK(sigma_rn_m(6.0, 90.0, 1.0) == std::nextafter(90.0 / std::sqrt(12.0), 100.0));
  CHECK(sigma_rn_m(7.0, 90.0, 1.0) < 90.0 / std::sqrt(12.0));
}

TEST_CASE("TV-RAD-033 Curry eq. (8.5)-(8.6) examples", "[radar][range][TV-RAD-033][TST-RAD-017]") {
  auto rss = [](double a, double b, double c) { return std::sqrt(a * a + b * b + c * c); };
  const double s15 = sigma_rn_m(lin(15.0), 150.0, 1.0);
  CHECK(std::fabs(s15 - 18.8615) <= 5e-5);
  CHECK(std::fabs(rss(s15, 3.0, 10.0) - 21.5582) <= 5e-5);
  CHECK(std::fabs(rss(s15, 3.0, 0.0) - 19.0986) <= 5e-5);
  CHECK(std::fabs(s15 - 18.9) <= 0.1);  // printed values, last digit +-1
  CHECK(std::fabs(rss(s15, 3.0, 10.0) - 21.6) <= 0.1);
  const double s8 = sigma_rn_m(lin(8.0), 15.0, 1.0);
  const double s18 = sigma_rn_m(lin(18.0), 15.0, 1.0);
  const double s174 = sigma_rn_m(lin(17.4), 15.0, 1.0);
  CHECK(std::fabs(s8 - 4.2226) <= 5e-5);
  CHECK(std::fabs(rss(s8, 0.5, 1.0) - 4.3681) <= 5e-5);
  CHECK(std::fabs(rss(s8, 0.5, 0.0) - 4.2521) <= 5e-5);
  CHECK(std::fabs(s18 - 1.3353) <= 5e-5);
  CHECK(std::fabs(rss(s18, 0.5, 1.0) - 1.7416) <= 5e-5);
  CHECK(std::fabs(s174 - 1.4308) <= 5e-5);
  CHECK(std::fabs(rss(s174, 0.5, 1.0) - 1.8158) <= 5e-5);
  CHECK(std::fabs(s8 - 4.22) <= 0.01);
  CHECK(std::fabs(rss(s8, 0.5, 1.0) - 4.37) <= 0.01);
  CHECK(std::fabs(s18 - 1.34) <= 0.01);
  CHECK(std::fabs(rss(s18, 0.5, 1.0) - 1.75) <= 0.01);
  CHECK(std::fabs(s174 - 1.44) <= 0.01);
  CHECK(std::fabs(rss(s174, 0.5, 1.0) - 1.82) <= 0.01);
}

TEST_CASE("TV-RAD-034 radarDataGenerator range standard deviation (spec's MATLAB table)", "[radar][range][TV-RAD-034][TST-RAD-017]") {
  // EQ-06-080 with k_R = sqrt(3) / pi and f_F = RangeBiasFraction, fed the reported SNRs of the TV.
  const double kr = std::sqrt(3.0) / 3.141592653589793;
  const double snr[4] = {51.1546908230, 39.1134909964, 32.0698406342, 27.0722911699};
  const double sd[4] = {0.0971412584, 0.3885650336, 0.8742713255, 1.5542601342};
  for (int q = 0; q < 4; ++q) CHECK(rel(sigma_r_m(lin(snr[q]), 90.0, kr, 0.0), sd[q]) <= 1e-9);
  CHECK(rel(sigma_r_m(lin(snr[2]), 22.5, kr, 0.0), 0.2185678314) <= 1e-9);
  CHECK(rel(sigma_r_m(lin(snr[2]), 90.0, kr, 0.05), 4.5841411792) <= 1e-9);
}

TEST_CASE("TV-RAD-036 SNR-GAUSS worked example with the CH03 TV-EXE-002 keys", "[radar][range][TV-RAD-036][TST-RAD-017][REQ-RAD-010]") {
  const std::uint64_t m = 0x0123456789ABCDEFull;
  const std::uint64_t r = 7;
  CHECK(sim::rng::derive_key(m, r, sim::rng::Purpose::RxNoise, 12345000, (1u << 16) * 2 + 9) == 0xed0b4f02e9c788e4ull);
  CHECK(sim::rng::derive_key(m, r, sim::rng::Purpose::Phase, 3, 12345000) == 0xcc7179ce124a0dbbull);
  sim::rng::DrawSlot slot{0, 0};
  const BinNoise nz = draw_bin_noise(m, r, 12345000, 2, 9, true, &slot);
  const double w[7] = {nz.ws.re, nz.ws.im, nz.we.re, nz.we.im, nz.wb.re, nz.wb.im, nz.wr};
  const double ew[7] = {-0.558747306980157, -0.5901652596201551, -1.456619672540543, 1.4690953146525443,
                        -0.25469101550872864, -0.19907988760372455, 0.424846988760873};
  for (int q = 0; q < 7; ++q) CHECK(rel(w[q], ew[q]) <= 1e-14);
  CHECK(slot.draws == 14);  // REQ-RAD-034
  CHECK(slot.streams == 1);
  const double phi = draw_phase(m, r, 3, 12345000, nullptr);
  CHECK(rel(phi, 4.539823246008139) <= 1e-12);
  // Harness: Gamma = sqrt(2x), Sigma = 1, x = EQ-06-007 at 100 km, 1 m^2, waveform 8.
  const double x = link_snr(omega0(LinkVariant::PUBLISHED), waveform(8).tau_e_s, 1.0, 100000.0, RadarReference{});
  CHECK(x == 53.86117813475789);
  const double g = std::sqrt(2.0 * x);
  const double si = g * std::cos(phi) + w[0];
  const double sq = g * std::sin(phi) + w[1];
  CHECK(rel(si, -2.3409203550653883) <= 1e-12);
  CHECK(rel(sq, -10.814949633688608) <= 1e-12);
  const double re = 0.5 * (si * si + sq * sq);
  CHECK(rel(re, 61.2215218439904) <= 1e-12);
  CHECK(re > 13.815510557964274);
  const double sg = sigma_r_m(x, 90.0, 1.0, 0.0);
  const double sh = sigma_r_m(re - 1.0, 90.0, 1.0, 0.0);
  CHECK(rel(sg, 8.6714073304232) <= 1e-12);
  CHECK(rel(sh, 8.200713666481246) <= 1e-12);
  CHECK(rel(100000.0 + sg * w[6], 100003.68402129265) <= 1e-12);
  // The same input under GATE-RELATIVE with r_hat = 100 030 m.
  const GateBins jb = gate_bins(RangeVariant::GATE_RELATIVE, 100030.0, 775.0, 90.0).bins;
  const BinAssign a = assign_bin(RangeVariant::GATE_RELATIVE, 100000.0, 100030.0, 775.0, 90.0, jb);
  CHECK(a.j == 0);
  CHECK(bin_range_m(RangeVariant::GATE_RELATIVE, a.j, 100030.0, 90.0) == 100030.0);
  // Without SNR-GAUSS the first six normals are the same and 12 uniforms are drawn.
  sim::rng::DrawSlot s6{0, 0};
  const BinNoise n6 = draw_bin_noise(m, r, 12345000, 2, 9, false, &s6);
  CHECK(n6.ws.re == nz.ws.re);
  CHECK(n6.wb.im == nz.wb.im);
  CHECK(n6.wr == 0.0);
  CHECK(s6.draws == 12);
}
