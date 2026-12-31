// SPDX-License-Identifier: MIT
// CH06 6.7, 6.9.3, 6.9.4, 6.10: TV-RAD-015 - TV-RAD-020, TV-RAD-031, REQ-RAD-016, -017, -024, -025.
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/num/gammainv.hpp"
#include "core/num/pd_series.hpp"
#include "pdcalc_oracle.hpp"
#include "radar_test_util.hpp"
#include "tv_rad_detection_data.hpp"
#include "world/radar/detect.hpp"
#include "world/radar/link.hpp"
#include "world/radar/waveform.hpp"

using namespace sim::world::radar;
using radar_oracle::Case;
using radar_oracle::Comb;
using radartest::db;
using radartest::lin;
using radartest::rel;

TEST_CASE("TV-RAD-015 thresholds eta_k (REQ-RAD-017)", "[radar][detect][TV-RAD-015]") {
  const double pfa[5] = {1e-4, 1e-5, 1e-6, 1e-8, 1e-12};
  const double tab[5][5] = {
      {9.210340, 11.756371, 13.928171, 15.913814, 17.782007},
      {11.512925, 14.236628, 16.553528, 18.665797, 20.648079},
      {13.815511, 16.688421, 19.129168, 21.350457, 23.431523},
      {18.420681, 21.535785, 24.181314, 26.584739, 28.831981},
      {27.631021, 31.099873, 34.052374, 36.733010, 39.235823},
  };
  // Full-precision values of CH03 TV-EXE-008 ("the table values are the same as CH03 TV-EXE-008", 6.7).
  const double ex[5][5] = {
      {9.210340371976182, 11.756371222495419, 13.928170618006957, 15.913814000631158, 17.782006970976052},
      {11.512925464970229, 14.236627712003017, 16.5535284084145, 18.665796822211107, 20.64807898438011},
      {13.815510557964274, 16.68842079085992, 19.129168188604844, 21.350456963272137, 23.431523423392193},
      {18.420680743952367, 21.53578524506429, 24.181313767666378, 26.584739102269623, 28.831980813099847},
      {27.631021115928547, 31.09987319576915, 34.05237419007569, 36.73300953308175, 39.235823281419236},
  };
  for (int p = 0; p < 5; ++p) {
    for (int k = 1; k <= 5; ++k) {
      INFO("Pfa " << pfa[p] << " k " << k);
      const auto e = threshold_nci(k, pfa[p]);
      REQUIRE(e.status == sim::num::Status::Ok);
      CHECK(rel(e.eta, ex[p][k - 1]) <= 1e-12);
      CHECK(std::fabs(e.eta - tab[p][k - 1]) <= 5e-7);
      CHECK(rel(q_closed(k, e.eta), pfa[p]) <= 1e-12);  // EQ-06-044
    }
    CHECK(threshold_nci(1, pfa[p]).eta == -std::log(pfa[p]));  // EQ-06-043
  }
  // dB column of the table: eta_1(1e-6) = 11.4037 dB.
  CHECK(std::fabs(db(threshold_nci(1, 1e-6).eta) - 11.4037) <= 5e-5);
}

TEST_CASE("REQ-RAD-016 strict decision; REQ-RAD-024 the design Pfa per decision", "[radar][detect][REQ-RAD-016][REQ-RAD-024]") {
  CHECK_FALSE(detected(13.815510557964274, 13.815510557964274));
  CHECK(detected(std::nextafter(13.815510557964274, 99.0), 13.815510557964274));
  // EQ-06-061: P_fa,d = P_fa, so a BLAIR-OR dwell threshold is -log(Pfa) for every k; an NCI look threshold is eta_k
  // of the same Pfa (TV-RAD-015).
  REQUIRE(threshold_dwell(1e-6).ok());
  CHECK(threshold_dwell(1e-6).value == -std::log(1e-6));
  CHECK(threshold_dwell(1e-6).value == threshold_nci(1, 1e-6).eta);
  // Outside 0 < Pfa < 1 the status is OutOfDomain (E-NUM NUM_DOMAIN at the caller).
  CHECK(threshold_dwell(0.0).status == sim::num::Status::OutOfDomain);
  CHECK(threshold_dwell(1.0).status == sim::num::Status::OutOfDomain);
  CHECK(threshold_dwell(-1e-6).status == sim::num::Status::OutOfDomain);
}

TEST_CASE("TV-RAD-016 single-dwell closed forms", "[radar][pdcalc][TV-RAD-016]") {
  const double s = lin(18.0);
  const double eta = lin(10.0);
  CHECK(std::fabs(radar_oracle::p3_sw3(s, eta) - 0.95449856) <= 1e-8);
  CHECK(std::fabs(radar_oracle::p1_sw1(s, eta) - 0.85554497) <= 1e-8);
  // Both equal the EQ-06-064 series with k = 1.
  CHECK(std::fabs(radar_oracle::pd_nci_series(s, 1, eta, 2.0) - 0.95449856) <= 1e-8);
  CHECK(std::fabs(radar_oracle::pd_nci_series(s, 1, eta, 1.0) - 0.85554497) <= 1e-8);
}

TEST_CASE("BLAIR-OR at low mean SNR agrees with the one-dwell probabilities of EQ-06-066", "[radar][pdcalc]") {
  constexpr double pfa = 1e-6;
  const double eta = -std::log(pfa);
  for (const auto c : {Case::SW1, Case::SW3}) {
    const auto one_dwell = [&](double s) {
      if (c == Case::SW1) return std::exp(-eta / (1.0 + s));
      const double h = 0.5 * s;
      return std::exp(-eta / (1.0 + h)) * (1.0 + eta * h / ((1.0 + h) * (1.0 + h)));
    };
    for (double s : {1e-301, 1e-300, 1e-7, 1e-4, 1e-3}) {
      INFO("SW" << static_cast<int>(c) << ", mean SNR " << s);
      CHECK(std::fabs(radar_oracle::pd_look(s, 1, pfa, c, Comb::BLAIR_OR) - one_dwell(s)) <= 1e-10);
    }
    // The lower endpoint (-30 dB) must bracket the requested probability.
    CHECK_THROWS_AS(radar_oracle::req_snr_db(pfa, 1, pfa, c, Comb::BLAIR_OR), std::runtime_error);
    const double db_req = radar_oracle::req_snr_db(one_dwell(0.01), 1, pfa, c, Comb::BLAIR_OR);
    CHECK(std::fabs(db_req + 20.0) < 1e-6);
  }
}

TEST_CASE("TV-RAD-017 100 km look Pd (wf 8, 1 m^2, Pfa 1e-6)", "[radar][pdcalc][TV-RAD-017][REQ-RAD-025]") {
  const double s = radartest::s100();
  CHECK(s == 53.86117813475789);
  struct Arm { Case c; Comb comb; double v[5]; };
  const Arm arms[6] = {
      {Case::SW3, Comb::BLAIR_OR, {0.900619, 0.933521, 0.947030, 0.954764, 0.959908}},
      {Case::SW4, Comb::BLAIR_OR, {0.900619, 0.990123, 0.999018, 0.999902, 0.999990}},
      {Case::SW3, Comb::NCI, {0.900619, 0.962127, 0.978733, 0.985862, 0.989674}},
      {Case::SW4, Comb::NCI, {0.900619, 0.995190, 0.999836, 0.999995, 1.000000}},
      {Case::SW1, Comb::NCI, {0.777379, 0.865667, 0.900038, 0.918743, 0.930661}},
      {Case::SW1, Comb::BLAIR_OR, {0.777379, 0.819173, 0.839068, 0.851556, 0.860438}},
  };
  for (const Arm& a : arms) {
    for (int k = 1; k <= 5; ++k) {
      INFO("arm " << static_cast<int>(a.c) << "/" << static_cast<int>(a.comb) << " k " << k);
      CHECK(std::fabs(radar_oracle::pd_look(s, k, 1e-6, a.c, a.comb) - a.v[k - 1]) <= 1e-6);
    }
  }
  // SW0: 1 - Pd = 1.06e-7 at k = 1 (6.9.4).
  CHECK(std::fabs((1.0 - radar_oracle::pd_look(s, 1, 1e-6, Case::SW0, Comb::NCI)) - 1.0569e-7) <= 5e-11);
  // 6.4.3 / 6.14 #9: with the 1.43 normalisation (Sigma_0^4) the SW3 k = 1 Pd is 0.9095.
  const double sig0 = 1.0146247693;
  CHECK(std::fabs(radar_oracle::p3_sw3(s * sig0 * sig0 * sig0 * sig0, -std::log(1e-6)) - 0.9095) <= 5e-5);
  // 6.2: PUBLISHED vs EXACT at 100 km, SW3, k = 1: 0.900619 vs 0.894231.
  const double sx = link_snr(omega0(LinkVariant::EXACT), waveform(8).tau_e_s, 1.0, 1e5, RadarReference{});
  CHECK(std::fabs(radar_oracle::p3_sw3(sx, -std::log(1e-6)) - 0.894231) <= 1e-6);
}

TEST_CASE("TV-RAD-018 required SNR (NCI, Pfa 1e-6)", "[radar][pdcalc][TV-RAD-018]") {
  struct Row { Case c; double pd; double v[5]; };
  const Row rows[12] = {
      {Case::SW0, 0.5, {11.243, 8.803, 7.434, 6.492, 5.778}},
      {Case::SW0, 0.9, {13.183, 10.654, 9.229, 8.245, 7.498}},
      {Case::SW0, 0.99, {14.495, 11.911, 10.452, 9.442, 8.674}},
      {Case::SW1, 0.5, {12.772, 10.334, 8.967, 8.026, 7.312}},
      {Case::SW1, 0.9, {21.144, 18.689, 17.311, 16.362, 15.643}},
      {Case::SW1, 0.99, {31.379, 28.921, 27.542, 26.591, 25.871}},
      {Case::SW3, 0.5, {11.954, 9.515, 8.147, 7.205, 6.491}},
      {Case::SW3, 0.9, {17.296, 14.826, 13.439, 12.484, 11.759}},
      {Case::SW3, 0.99, {22.946, 20.466, 19.074, 18.114, 17.387}},
      {Case::SW4, 0.5, {11.954, 9.136, 7.648, 6.648, 5.899}},
      {Case::SW4, 0.9, {17.296, 12.865, 10.777, 9.449, 8.488}},
      {Case::SW4, 0.99, {22.946, 16.347, 13.533, 11.828, 10.634}},
  };
  for (const Row& r : rows) {
    for (int k = 1; k <= 5; ++k) {
      INFO("case " << static_cast<int>(r.c) << " Pd " << r.pd << " k " << k);
      CHECK(std::fabs(radar_oracle::req_snr_db(r.pd, k, 1e-6, r.c, Comb::NCI) - r.v[k - 1]) <= 1e-3);
    }
  }
  // 6.9.4 [INFO]: BLAIR-OR + SW3, Pd 0.9, k = 1..5.
  const double orv[5] = {17.296, 16.240, 15.666, 15.275, 14.978};
  for (int k = 1; k <= 5; ++k)
    CHECK(std::fabs(radar_oracle::req_snr_db(0.9, k, 1e-6, Case::SW3, Comb::BLAIR_OR) - orv[k - 1]) <= 1e-3);
}

TEST_CASE("TV-RAD-019 Pd versus range (generator values, 1e-9)", "[radar][pdcalc][TV-RAD-019]") {
  const double sig[3] = {1.0, 0.1, 0.01};
  const double om = omega0(LinkVariant::PUBLISHED);
  double worst = 0.0;
  for (int s = 0; s < 3; ++s) {
    for (int r = 0; r < 13; ++r) {
      const double sbar = link_snr(om, waveform(8).tau_e_s, sig[s], tvrad::kRangesKm[static_cast<std::size_t>(r)] * 1e3,
                                   RadarReference{});
      CHECK(sbar == tvrad::kSnr[static_cast<std::size_t>(s)][static_cast<std::size_t>(r)]);  // same input bits
      for (int k = 1; k <= 5; ++k) {
        const std::size_t ss = static_cast<std::size_t>(s);
        const std::size_t rr = static_cast<std::size_t>(r);
        const std::size_t kk = static_cast<std::size_t>(k - 1);
        const double a0 = radar_oracle::pd_look(sbar, k, 1e-6, Case::SW3, Comb::BLAIR_OR);
        const double a1 = radar_oracle::pd_look(sbar, k, 1e-6, Case::SW3, Comb::NCI);
        const double a2 = radar_oracle::pd_look(sbar, k, 1e-6, Case::SW4, Comb::NCI);
        worst = std::fmax(worst, std::fabs(a0 - tvrad::kPd[ss][0][rr][kk]));
        worst = std::fmax(worst, std::fabs(a1 - tvrad::kPd[ss][1][rr][kk]));
        worst = std::fmax(worst, std::fabs(a2 - tvrad::kPd[ss][2][rr][kk]));
      }
    }
  }
  INFO("max |dPd| = " << worst);
  CHECK(worst <= 1e-9);
  // Spot values of the printed tables (4 decimals).
  CHECK(std::fabs(radar_oracle::pd_look(tvrad::kSnr[0][12], 5, 1e-6, Case::SW3, Comb::BLAIR_OR) - 0.6784) <= 5e-5);
  CHECK(std::fabs(radar_oracle::pd_look(tvrad::kSnr[1][8], 3, 1e-6, Case::SW4, Comb::NCI) - 0.4443) <= 5e-5);
  CHECK(std::fabs(db(tvrad::kSnr[2][7]) - (-0.857)) <= 5e-4);
}

TEST_CASE("TV-RAD-020 range of look Pd 0.9 / 0.5 (SW3)", "[radar][pdcalc][TV-RAD-020]") {
  const double sig[3] = {1.0, 0.1, 0.01};
  const double om = omega0(LinkVariant::PUBLISHED);
  double worst = 0.0;
  for (int s = 0; s < 3; ++s) {
    for (int c = 0; c < 2; ++c) {
      for (int q = 0; q < 2; ++q) {
        const double pd = q == 0 ? 0.9 : 0.5;
        for (int k = 1; k <= 5; ++k) {
          auto f = [&](double rk) {
            const double sb = link_snr(om, waveform(8).tau_e_s, sig[s], rk * 1e3, RadarReference{});
            return radar_oracle::pd_look(sb, k, 1e-6, Case::SW3, c == 0 ? Comb::BLAIR_OR : Comb::NCI) - pd;
          };
          double lo = 1.0;
          double hi = 400.0;
          while (hi - lo > 1e-8) {
            const double mid = lo + 0.5 * (hi - lo);
            if (f(mid) > 0.0) lo = mid; else hi = mid;
          }
          const double expect = tvrad::kRange[static_cast<std::size_t>(s)][static_cast<std::size_t>(c)]
                                             [static_cast<std::size_t>(q)][static_cast<std::size_t>(k - 1)];
          worst = std::fmax(worst, std::fabs(0.5 * (lo + hi) - expect));
        }
      }
    }
  }
  INFO("max |dR| = " << worst << " km");
  CHECK(worst <= 1e-3);
  // A printed row: 1 m^2 NCI, Pd 0.9: 100.10, 115.39, 124.98, 132.04, 137.67 km.
  CHECK(std::fabs(tvrad::kRange[0][1][0][4] - 137.67) <= 5e-3);
}

TEST_CASE("TV-RAD-031 EXACT oracle against INF-NUM-v1 N5 on the grid", "[radar][pdcalc][TV-RAD-031]") {
  // test_matlab_oracle.cpp compares the oracle with the MATLAB values in tv_rad_matlab_data.hpp.
  // Here N5 and the oracle must agree within 1e-12 for NCI and 1e-10 for BLAIR-OR on the same grid.
  const double pfas[3] = {1e-3, 1e-6, 1e-12};
  const int ks[4] = {1, 2, 3, 5};
  const double sdb[11] = {-10, 0, 5, 10, 13, 16, 20, 25, 30, 40, 50};
  double nci_worst = 0.0;
  double or_worst = 0.0;
  using sim::num::Fluct;
  for (const double pfa : pfas) {
    for (const int k : ks) {
      const double eta_k = threshold_nci(k, pfa).eta;
      const double eta = -std::log(pfa);
      sim::num::DTable dt{};
      REQUIRE(sim::num::build_d_table(k, eta, dt) == sim::num::Status::Ok);
      for (const double sd : sdb) {
        const double s = lin(sd);
        const double xbar = k * s;
        const std::vector<double> rb(static_cast<std::size_t>(k), s);
        struct N5 { Case c; Fluct f; int m; double x; };
        const N5 nci[5] = {{Case::SW0, Fluct::None, 1, xbar}, {Case::SW1, Fluct::Scan, 1, xbar},
                           {Case::SW2, Fluct::Pulse, 1, s},  {Case::SW3, Fluct::Scan, 2, xbar},
                           {Case::SW4, Fluct::Pulse, 2, s}};
        for (const N5& a : nci) {
          const sim::num::PdResult r = sim::num::pd_nci(k, eta_k, a.f, a.m, a.x);
          REQUIRE(r.status == sim::num::Status::Ok);
          nci_worst = std::fmax(nci_worst, std::fabs(r.pd - radar_oracle::pd_look(s, k, pfa, a.c, Comb::NCI)));
        }
        const double o0 = sim::num::pd_blairor_product(eta, Fluct::None, 1, rb).pd;
        const double o2 = sim::num::pd_blairor_product(eta, Fluct::Pulse, 1, rb).pd;
        const double o4 = sim::num::pd_blairor_product(eta, Fluct::Pulse, 2, rb).pd;
        const double o1 = sim::num::pd_blairor_scan(dt, 1, s).pd;
        const double o3 = sim::num::pd_blairor_scan(dt, 2, s).pd;
        or_worst = std::fmax(or_worst, std::fabs(o0 - radar_oracle::pd_look(s, k, pfa, Case::SW0, Comb::BLAIR_OR)));
        or_worst = std::fmax(or_worst, std::fabs(o1 - radar_oracle::pd_look(s, k, pfa, Case::SW1, Comb::BLAIR_OR)));
        or_worst = std::fmax(or_worst, std::fabs(o2 - radar_oracle::pd_look(s, k, pfa, Case::SW2, Comb::BLAIR_OR)));
        or_worst = std::fmax(or_worst, std::fabs(o3 - radar_oracle::pd_look(s, k, pfa, Case::SW3, Comb::BLAIR_OR)));
        or_worst = std::fmax(or_worst, std::fabs(o4 - radar_oracle::pd_look(s, k, pfa, Case::SW4, Comb::BLAIR_OR)));
      }
    }
  }
  INFO("NCI max |dPd| " << nci_worst << ", BLAIR-OR max |dPd| " << or_worst);
  CHECK(nci_worst <= 1e-12);
  CHECK(or_worst <= 1e-10);
}
