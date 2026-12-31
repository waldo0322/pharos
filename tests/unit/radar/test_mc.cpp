// SPDX-License-Identifier: MIT
// Monte Carlo test vectors of CH06 at the CH14 sample sizes, judged by CH14 14.7.3 (EQ-14-008, EQ-14-011, EQ-14-012):
// TV-RAD-023 (S1 bundle #6), TV-RAD-025 (#7), TV-RAD-026 (#8), TV-RAD-027 (#4), TV-RAD-028 (#5), TV-RAD-035 (S3,
// TST-RAD-017 (c)). Keys: CH14 14.7.6 (engine-like runs: master 2^32 (6000 + n) + M_V, run i = 10^6 c + j, round 0).
// A single element is judged "not rejected" when its (Bonferroni-combined) p-value exceeds alpha_F = 0.01: Holm over
// the bundle cannot reject an element above that level whatever the other elements give.
// Hidden tests ([.]) run by the ctest entry pu_radar_tests_mc.
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/rng/key.hpp"
#include "pdcalc_oracle.hpp"
#include "radar_test_util.hpp"
#include "vvstat/vvstat.hpp"
#include "world/radar/detect.hpp"
#include "world/radar/false_alarm.hpp"
#include "world/radar/look_combine.hpp"
#include "world/radar/monopulse.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/radar_sensor.hpp"

namespace vv = sim::test::vvstat;
using namespace sim::world::radar;
using radartest::Band;
using radartest::band_test;
using radartest::deg;
using radartest::Harness;
using radartest::lin;
using radartest::LookSpec;
using radartest::master_for_tst;
using radartest::Moments;
using radartest::PointTarget;
using sim::Time;
using sim::core::Combine;
using sim::core::LookReturn;
using sim::world::TruthSidecar;
using sim::world::target::RcsFluctVariant;

namespace {

constexpr double kAlphaF = 0.01;
constexpr double kEta1 = 13.815510557964274;  // -ln 1e-6

std::uint64_t run_no(int c, int j) { return static_cast<std::uint64_t>(1000000) * static_cast<std::uint64_t>(c) + static_cast<std::uint64_t>(j); }

// Runs `looks` looks of one block (one run) and calls f(ret, side) after each.
template <class F>
void run_block(const RadarConfig& cfg, const PointTarget& t, RcsFluctVariant fl, std::uint64_t master, std::uint64_t run,
               int looks, const LookSpec& base, const AntennaPattern& pat, F&& f) {
  Harness h(cfg, {t}, master, run, fl, &pat);
  LookReturn ret;
  TruthSidecar side;
  for (int m = 0; m < looks; ++m) {
    LookSpec l = base;
    l.t_s = 1000000 + Time{100000} * m;
    radartest::run_look(*h.sensor, l, ret, side);
    f(ret, side);
  }
}

AntennaPattern make_pattern(const RadarConfig& c) {
  return AntennaPattern(c.pattern, c.angle_arg, c.norm, radartest::make_geo().site);
}

double bonferroni(const std::vector<double>& p) {
  double m = 1.0;
  for (double x : p) m = std::fmin(m, x);
  return std::fmin(1.0, m * static_cast<double>(p.size()));
}

}  // namespace

TEST_CASE("TV-RAD-023 monopulse calibration (MC, S1 bundle #6)", "[.][mc][radar][TV-RAD-023][TST-RAD-011]") {
  RadarConfig cfg{};
  cfg.monopulse = MonopulseVariant::BLAIR_SIGNAL;
  cfg.combine = Combine::BLAIR_OR;  // single dwells, k = 1
  const AntennaPattern pat = make_pattern(cfg);
  const AxisPoint xp = pat.axis_args(0.0, deg(15.0));
  struct Row { double x_db; double off_deg; double theta; double b0; };
  const Row rows[4] = {{13.0, 0.0, 0.9996, 0.005}, {15.0, 0.0, 1.0002, 0.005}, {20.0, 0.0, 0.9993, 0.005},
                       {20.0, 0.3, 1.031, 0.01}};
  std::vector<double> pvals;
  for (int c = 0; c < 4; ++c) {
    const Row& r = rows[c];
    PointTarget t{};
    t.id = 0;
    t.range_m = 100000.0;
    t.b_rad = deg(r.off_deg);
    t.e_rad = deg(15.0);
    const PatternValue pv = pat.eval(pat.axis_args(t.b_rad, t.e_rad), xp);
    const double s4 = pv.sigma * pv.sigma * pv.sigma * pv.sigma;
    t.rcs_mean_m2 = lin(r.x_db) / (radartest::s100() * s4);  // target-direction instantaneous SNR x (SW0)
    std::vector<double> sd_blocks;
    std::vector<double> mean_blocks;
    for (int j = 0; j < 100; ++j) {
      Moments norm;
      Moments err;
      LookSpec l{};
      l.threshold = kEta1;
      run_block(cfg, t, RcsFluctVariant::SW0, master_for_tst(11), run_no(c, j), 4000, l, pat,
                [&](const LookReturn& ret, const TruthSidecar&) {
                  for (const sim::core::Detection& d : ret.dwells[0].det) {
                    norm.add((d.b_rad - t.b_rad) / d.sigma_b_rad);
                    err.add((d.b_rad - t.b_rad) * 1e3);
                  }
                });
      sd_blocks.push_back(norm.sd());
      mean_blocks.push_back(err.mean());
    }
    const Band b = band_test(sd_blocks, r.theta, r.b0);
    WARN("TV-RAD-023 row " << c << ": std " << b.theta_hat << " (ref " << r.theta << ", SE " << b.se << ") p " << b.p);
    pvals.push_back(b.p);
    if (c == 3) {
      const Band m = band_test(mean_blocks, -0.292, 0.01);
      WARN("TV-RAD-023 0.3 deg mean error " << m.theta_hat << " mrad (ref -0.292, SE " << m.se << ") p " << m.p);
      pvals.push_back(m.p);
    }
  }
  const double p = bonferroni(pvals);
  WARN("TV-RAD-023 bundle element p = " << p);
  CHECK(p > kAlphaF);
}

TEST_CASE("TV-RAD-025 NCI combined angle (MC, S1 bundle #7)", "[.][mc][radar][TV-RAD-025]") {
  std::vector<double> pvals;
  // (a) k = 3, SW3, boresight, mean SNR 8 / 12 dB per dwell, unit pattern gain, detected looks.
  const double ref[2] = {0.9990, 1.0000};  // [row]
  int c = 0;
  {
    RadarConfig cfg{};
    cfg.monopulse = MonopulseVariant::BLAIR_SIGNAL;
    cfg.norm = PatternNorm::UNIT_BORESIGHT;
    const AntennaPattern pat = make_pattern(cfg);
    for (int row = 0; row < 2; ++row, ++c) {
      PointTarget t{};
      t.range_m = 100000.0;
      t.e_rad = deg(15.0);
      t.rcs_mean_m2 = lin(row == 0 ? 8.0 : 12.0) / radartest::s100();
      std::vector<double> sd_blocks;
      for (int j = 0; j < 100; ++j) {
        Moments norm;
        LookSpec l{};
        l.k = 3;
        l.threshold = threshold_nci(3, 1e-6).eta;
        run_block(cfg, t, RcsFluctVariant::SW3, master_for_tst(12), run_no(c, j), 15000, l, pat,
                  [&](const LookReturn& ret, const TruthSidecar&) {
                    for (const sim::core::Detection& d : ret.look_det) norm.add((d.b_rad - t.b_rad) / d.sigma_b_rad);
                  });
        sd_blocks.push_back(norm.sd());
      }
      const Band b = band_test(sd_blocks, ref[row], 0.01);
      WARN("TV-RAD-025 (a) row " << row << ": std " << b.theta_hat << " (ref " << ref[row]
                                      << ", SE " << b.se << ") p " << b.p);
      pvals.push_back(b.p);
    }
  }
  // (b) BLAIR-PI, PUBLISHED, broadside, bearing offset 0.6 deg, SW0, k = 3, 8 dB per dwell in the target direction.
  {
    RadarConfig cfg{};
    cfg.monopulse = MonopulseVariant::BLAIR_SIGNAL;
    const AntennaPattern pat = make_pattern(cfg);
    const AxisPoint xp = pat.axis_args(0.0, deg(15.0));
    PointTarget t{};
    t.range_m = 100000.0;
    t.b_rad = deg(0.6);
    t.e_rad = deg(15.0);
    const PatternValue pv = pat.eval(pat.axis_args(t.b_rad, t.e_rad), xp);
    const AxisSumDiff sb = axis_sum_diff(t.b_rad, 0.0, pattern_kappa(PatternVariant::BLAIR_PI));
    const double eta_t = sb.d / sb.s;
    CHECK(std::fabs(eta_t - 0.478480) <= 5e-7);
    t.rcs_mean_m2 = lin(8.0) / (radartest::s100() * pv.sigma * pv.sigma * pv.sigma * pv.sigma);
    std::vector<double> blocks;
    for (int j = 0; j < 100; ++j) {
      Moments e;
      LookSpec l{};
      l.k = 3;
      l.threshold = threshold_nci(3, 1e-6).eta;
      run_block(cfg, t, RcsFluctVariant::SW0, master_for_tst(12), run_no(4, j), 10000, l, pat,
                [&](const LookReturn& ret, const TruthSidecar&) {
                  for (const sim::core::Detection& d : ret.look_det) e.add((1.0 + 3.0 / (2.0 * d.snr_lin)) * d.r_b_lin);
                });
      blocks.push_back(e.mean() / eta_t);
    }
    const Band b = band_test(blocks, 0.874, 0.003);
    WARN("TV-RAD-025 (b) E[eta_hat]/eta_t " << b.theta_hat << " (ref 0.874, SE " << b.se << ") p " << b.p);
    pvals.push_back(b.p);
  }
  const double p = bonferroni(pvals);
  WARN("TV-RAD-025 bundle element p = " << p);
  CHECK(p > kAlphaF);
}

TEST_CASE("TV-RAD-025 (a) first item: the two forms of EQ-06-059 per sample", "[.][mc][radar][TV-RAD-025]") {
  // Bin samples of detected k = 3 looks built as the sensor builds them (boresight: Delta_b = 0, so d_b is noise;
  // SW3 amplitude per look; RX-NOISE normals of draw_bin_noise), 2 x 10^5 looks at 8 and 12 dB.
  const double eta3 = threshold_nci(3, 1e-6).eta;
  double worst = 0.0;
  std::int64_t used = 0;
  for (int row = 0; row < 2; ++row) {
    const double xbar = lin(row == 0 ? 8.0 : 12.0);
    sim::rng::Stream amp(sim::rng::derive_key(radartest::kMv, 0, sim::rng::Purpose::Test, 6012, static_cast<std::uint64_t>(row)));
    for (int m = 0; m < 200000; ++m) {
      const double g = amp.gamma(2.0);
      const double a = std::sqrt(2.0 * xbar * g / 2.0);
      std::array<NciDwell, 3> d{};
      double z = 0.0;
      for (int i = 0; i < 3; ++i) {
        const BinNoise nz = draw_bin_noise(master_for_tst(12), run_no(9, row), 3000 * m + 1000 * i, i, 9, false, nullptr);
        const double phi = amp.phase();
        d[static_cast<std::size_t>(i)] = NciDwell{Cplx{a * std::cos(phi), a * std::sin(phi)} + nz.ws, nz.we, nz.wb, 0.0};
        d[static_cast<std::size_t>(i)].r = 0.5 * norm2(d[static_cast<std::size_t>(i)].s);
        z = z + d[static_cast<std::size_t>(i)].r;
      }
      if (!(z > eta3)) continue;
      ++used;
      double num = 0.0;
      for (const NciDwell& x : d) num = num + x.r * mono_ratio(x.s, x.db);
      worst = std::fmax(worst, std::fabs(nci_mean_ratio_b(d) - num / z));
    }
  }
  WARN("TV-RAD-025 (a): max |EQ-06-059 form 1 - form 2| = " << worst << " over " << used << " detected looks");
  CHECK(worst <= 4.5e-16);
}

TEST_CASE("TV-RAD-026 I/Q look detection rate against EXACT (MC, S1 bundle #8)", "[.][mc][radar][TV-RAD-026][REQ-RAD-026]") {
  struct Case6 { Combine comb; RcsFluctVariant fl; radar_oracle::Case oc; int k; double sdb; double printed; };
  const Case6 cases[5] = {
      {Combine::BLAIR_OR, RcsFluctVariant::SW3, radar_oracle::Case::SW3, 3, 12.0, 0.66511},
      {Combine::NCI, RcsFluctVariant::SW3, radar_oracle::Case::SW3, 3, 12.0, 0.83295},
      {Combine::NCI, RcsFluctVariant::SW4, radar_oracle::Case::SW4, 3, 12.0, 0.96056},
      {Combine::BLAIR_OR, RcsFluctVariant::SW1, radar_oracle::Case::SW1, 2, 15.0, 0.71405},
      {Combine::NCI, RcsFluctVariant::SW0, radar_oracle::Case::SW0, 5, 6.0, 0.55983},
  };
  std::vector<vv::BinCell> cells;
  for (int c = 0; c < 5; ++c) {
    const Case6& cs = cases[c];
    const radar_oracle::Comb oc = cs.comb == Combine::NCI ? radar_oracle::Comb::NCI : radar_oracle::Comb::BLAIR_OR;
    const double p_exact = radar_oracle::pd_look(lin(cs.sdb), cs.k, 1e-6, cs.oc, oc);
    CHECK(std::fabs(p_exact - cs.printed) <= 5e-6);
    RadarConfig cfg{};
    cfg.combine = cs.comb;
    cfg.norm = PatternNorm::UNIT_BORESIGHT;
    const AntennaPattern pat = make_pattern(cfg);
    PointTarget t{};
    t.range_m = 100000.0;
    t.e_rad = deg(15.0);
    t.rcs_mean_m2 = lin(cs.sdb) / radartest::s100();
    LookSpec l{};
    l.k = cs.k;
    l.threshold = cs.comb == Combine::NCI ? threshold_nci(cs.k, 1e-6).eta : kEta1;
    std::int64_t det = 0;
    const int n = 400000;
    run_block(cfg, t, cs.fl, master_for_tst(13), run_no(c, 0), n, l, pat,
              [&](const LookReturn& ret, const TruthSidecar&) {
                bool any = !ret.look_det.empty();
                for (int i = 0; i < cs.k; ++i) any = any || !ret.dwells[static_cast<std::size_t>(i)].det.empty();
                if (any) ++det;
              });
    WARN("TV-RAD-026 case " << c << ": rate " << static_cast<double>(det) / n << " (EXACT " << p_exact << ")");
    cells.push_back(vv::BinCell{det, n, p_exact});
  }
  const double p = vv::multicell(cells).p;
  WARN("TV-RAD-026 EQ-14-008 p = " << p);
  CHECK(p > kAlphaF);
}

TEST_CASE("TV-RAD-027 noise-only exceedance and noise mean (MC, S1 bundle #4)", "[.][mc][radar][TV-RAD-027][REQ-RAD-009]") {
  const std::uint64_t master = master_for_tst(9);
  const double eta3 = threshold_nci(3, 1e-3).eta;
  CHECK(std::fabs(eta3 - 11.228872) <= 5e-7);
  // Cells: (a) one dwell, eta = -ln 1e-3, 1e7 bins; (b) NCI k = 3, eta_3(1e-3), 1e7 looks; (c) one dwell, -ln 1e-4, 1e8.
  struct One { double eta; std::int64_t n; double p; };
  const One single[2] = {{-std::log(1e-3), 10000000, 1e-3}, {-std::log(1e-4), 100000000, 1e-4}};
  std::vector<vv::BinCell> cells;
  double sum = 0.0;
  std::int64_t nsum = 0;
  for (int c = 0; c < 2; ++c) {
    std::int64_t x = 0;
    for (std::int64_t m = 0; m < single[c].n; ++m) {
      const BinNoise nz = draw_bin_noise(master, run_no(c == 0 ? 0 : 2, 0), m, 0, 0, false, nullptr);
      const double r = 0.5 * norm2(nz.ws);
      sum = sum + r;
      if (detected(r, single[c].eta)) ++x;
    }
    nsum += single[c].n;
    WARN("TV-RAD-027 single-dwell cell " << c << ": rate " << static_cast<double>(x) / single[c].n);
    cells.push_back(vv::BinCell{x, single[c].n, single[c].p});
  }
  {
    std::int64_t x = 0;
    const std::int64_t n = 10000000;
    for (std::int64_t m = 0; m < n; ++m) {
      double z = 0.0;
      for (int i = 0; i < 3; ++i) {
        const BinNoise nz = draw_bin_noise(master, run_no(1, 0), 3000 * m + 1000 * i, i, 0, false, nullptr);
        z = z + 0.5 * norm2(nz.ws);
      }
      if (detected(z, eta3)) ++x;
    }
    WARN("TV-RAD-027 NCI k = 3 cell: rate " << static_cast<double>(x) / n);
    cells.push_back(vv::BinCell{x, n, 1e-3});
  }
  const double p1 = vv::multicell(cells).p;
  const double mean = sum / static_cast<double>(nsum);
  const double p2 = radartest::band_p_closed(mean, 1.0, 0.0, 1.0 / std::sqrt(static_cast<double>(nsum)));
  WARN("TV-RAD-027 EQ-14-008 p = " << p1 << "; noise mean " << mean << " p = " << p2);
  CHECK(bonferroni({p1, p2}) > kAlphaF);
}

TEST_CASE("TV-RAD-028 false-alarm magnitude law, k_t = 3 (MC, S1 bundle #5)", "[.][mc][radar][TV-RAD-028][REQ-RAD-018]") {
  const double eta3 = threshold_nci(3, 1e-6).eta;
  const double p0 = q_closed(3, eta3);
  const double exact = 3.0 * q_closed(4, eta3) / p0;  // E[Z | Z > eta_3] for Gamma(3, 1)
  CHECK(std::fabs(exact - 20.2332) <= 5e-5);
  std::vector<double> blocks;
  bool all_above = true;
  for (int j = 0; j < 100; ++j) {
    Moments z;
    for (int m = 0; m < 2000; ++m) {
      sim::rng::Stream st(sim::rng::derive_key(master_for_tst(10), run_no(0, j), sim::rng::Purpose::FalseAlarm,
                                               static_cast<std::uint64_t>(m), 0));
      FaCandidate c{};
      fa_draw_bin(st, 3, eta3, p0, c, 0);
      all_above = all_above && c.z > eta3;
      double sr = 0.0;
      for (int l = 0; l < 3; ++l) sr = sr + c.d[static_cast<std::size_t>(l)].r;
      CHECK(std::fabs(sr - c.z) <= 1e-12 * c.z);  // the split preserves Z
      z.add(c.z);
    }
    blocks.push_back(z.mean());
  }
  CHECK(all_above);
  const Band b = band_test(blocks, exact, 0.0);
  WARN("TV-RAD-028 mean Z " << b.theta_hat << " (exact " << exact << ", SE " << b.se << ") p " << b.p);
  CHECK(b.p > kAlphaF);
}

TEST_CASE("TV-RAD-035 SNR-GAUSS range noise calibration (MC, S3 bundle, TST-RAD-017 (c))", "[.][mc][radar][TV-RAD-035][TST-RAD-017]") {
  struct Row { RcsFluctVariant fl; Combine comb; int k; double x; double sd_hat; };
  const Row rows[7] = {
      {RcsFluctVariant::SW0, Combine::BLAIR_OR, 1, lin(13.0), 1.033670},
      {RcsFluctVariant::SW0, Combine::BLAIR_OR, 1, lin(15.0), 1.000892},
      {RcsFluctVariant::SW0, Combine::BLAIR_OR, 1, lin(20.0), 1.000000},
      {RcsFluctVariant::SW0, Combine::NCI, 3, lin(8.0), 1.089811},
      {RcsFluctVariant::SW0, Combine::NCI, 3, lin(12.0), 1.000018},
      {RcsFluctVariant::SW3, Combine::BLAIR_OR, 1, lin(12.0), 1.073452},
      {RcsFluctVariant::SW3, Combine::BLAIR_OR, 1, 53.86169297649393, 1.012035},
  };
  std::vector<double> pvals;
  const double s100 = radartest::s100();
  for (int c = 0; c < 7; ++c) {
    const Row& r = rows[c];
    RadarConfig cfg{};
    cfg.combine = r.comb;
    cfg.norm = PatternNorm::UNIT_BORESIGHT;
    cfg.range = RangeVariant::SNR_GAUSS;
    const AntennaPattern pat = make_pattern(cfg);
    PointTarget t{};
    t.range_m = 100000.0;
    t.e_rad = deg(15.0);
    t.rcs_mean_m2 = std::pow(10.0, (radartest::db(r.x) - radartest::db(s100)) / 10.0);  // sigma_x of CH14 14.5.6
    std::vector<double> m1, s1, s2;
    for (int j = 0; j < 100; ++j) {
      Moments e1, e2;
      LookSpec l{};
      l.k = r.k;
      l.threshold = r.comb == Combine::NCI ? threshold_nci(r.k, 1e-6).eta : kEta1;
      run_block(cfg, t, r.fl, master_for_tst(17), run_no(c, j), 4000, l, pat,
                [&](const LookReturn& ret, const TruthSidecar& side) {
                  const std::vector<sim::core::Detection>& dets = r.comb == Combine::NCI ? ret.look_det : ret.dwells[0].det;
                  for (const sim::core::Detection& d : dets) {
                    double x = 0.0;
                    double rr = 0.0;
                    for (const sim::world::TruthRow& row : side.rows) {
                      x = x + row.snr_inst_lin;
                      rr = rr + row.range_m;
                    }
                    rr = rr / static_cast<double>(side.rows.size());
                    const double err = d.range_m - rr;
                    e1.add(err / sigma_r_m(x, 90.0, 1.0, 0.0));
                    e2.add(err / d.sigma_r_m);
                  }
                });
      m1.push_back(e1.mean());
      s1.push_back(e1.sd());
      s2.push_back(e2.sd());
    }
    const Band a = band_test(m1, 0.0, 0.0);
    const Band b = band_test(s1, 1.0, 0.0);
    const Band d = band_test(s2, r.sd_hat, 0.01);
    WARN("TV-RAD-035 row " << c + 1 << ": mean " << a.theta_hat << " p " << a.p << "; std(sigma_r(X)) " << b.theta_hat
                           << " p " << b.p << "; std(sigma_hat) " << d.theta_hat << " (ref " << r.sd_hat << ") p " << d.p);
    pvals.push_back(a.p);
    pvals.push_back(b.p);
    pvals.push_back(d.p);
  }
  const double p = bonferroni(pvals);
  WARN("TV-RAD-035 S3 element p = " << p);
  CHECK(p > kAlphaF);
}
