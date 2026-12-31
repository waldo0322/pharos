// SPDX-License-Identifier: MIT
// MDL-TGT-BLAIR6-v1 (CH05 5.3) on MDL-TGT-AIRSEG-v1 and MDL-TGT-TRUTHGRID-v1: TV-TGT-003, TV-TGT-007, TV-TGT-008,
// TV-TGT-009, TV-TGT-035, the 5.3.7 acceptance criteria, REQ-TGT-002 (order independence), REQ-TGT-011 (no W-AIRLIM), CH10
// TV-SCN-006 (T1 a_h channel bits), the RECON-TEXT figures of 5.3.6 and the bits of the T1 - T6 truths.
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <string>
#include <vector>

#include "core/hash/sha256.hpp"
#include "targets_test_util.hpp"
#include "world/target/aircraft_seg.hpp"
#include "world/target/blair6.hpp"

using sim::Time;
using sim::Vec;
using sim::world::TargetId;
using namespace sim::world::target;
namespace geo = sim::geo;

namespace {

struct Built {
  BlairTarget target;
  AircraftTruth truth;
};

Built build(int n, BlairVariant v = BlairVariant::RECON_FIG, AirsegVariant air = AirsegVariant::LATERAL,
            std::size_t cache = TruthGrid::kDefaultCacheBlocks) {
  AircraftModelParams prm;
  prm.variant = air;
  const geo::GeoConfig cfg = tt::blair_geo();
  Findings f;
  BlairTarget bt = make_blair_target(n, v, prm, cfg.site, geo::EarthVariant::Flat, f, static_cast<TargetId>(n));
  REQUIRE_FALSE(has_error(f));
  AircraftBuildOptions opt;
  opt.cache_blocks = cache;
  AircraftTruth t(prm, cfg.site, geo::EarthVariant::Flat, bt.motion, 0, bt.life_us, opt);
  return Built{std::move(bt), std::move(t)};
}

struct Metrics {
  double amax, d5, d1, xy_rms, xy_max;
};

// EQ-05-023 on t_m = m * 0.05 s, m = 0 .. M - 1; XY RMS (model -> nearest digitized pixel, 0.05 s samples including
// the end, Blair figure coordinates of EQ-05-022 in km).
Metrics metrics(const Built& b, int n) {
  const Time len = b.target.life_us;
  const std::int64_t m_count = len / 50000;
  Metrics r{0.0, 0.0, 0.0, 0.0, 0.0};
  std::int64_t n5 = 0, n1 = 0;
  for (std::int64_t m = 0; m < m_count; ++m) {
    const double a = tt::norm3(b.truth.query_enu(m * 50000).a);
    r.amax = std::max(r.amax, a);
    if (a > 5.0) ++n5;
    if (a > 1.0) ++n1;
  }
  r.d5 = 100.0 * static_cast<double>(n5) / static_cast<double>(m_count);
  r.d1 = 100.0 * static_cast<double>(n1) / static_cast<double>(m_count);
  const auto pix = tt::read_xy_csv(tt::data_path("blair_XY_T" + std::to_string(n) + ".csv"));
  REQUIRE(pix.size() > 1000);
  double ss = 0.0;
  for (std::int64_t m = 0; m <= m_count; ++m) {
    const Vec<3> p = b.truth.query_enu(m * 50000).p;
    const double xb = p.v[1] / 1000.0, yb = -p.v[0] / 1000.0;  // x_B = y_E, y_B = -x_E
    double best = 1e300;
    for (const auto& q : pix) best = std::min(best, (q.first - xb) * (q.first - xb) + (q.second - yb) * (q.second - yb));
    ss += best;
    r.xy_max = std::max(r.xy_max, std::sqrt(best));
  }
  r.xy_rms = std::sqrt(ss / static_cast<double>(m_count + 1));
  return r;
}

}  // namespace

TEST_CASE("TV-TGT-035 Blair figure coordinates to ENU and angles", "[targets][blair][TV-TGT-035]") {
  const geo::Site site = tt::blair_geo().site;
  const double xb = 70000.0, yb = 20000.0, zb = 1260.0;
  // The figure angle is positive to the left of north (EQ-05-022).
  const double rho = std::hypot(xb, yb);
  const geo::Rbe polar{std::hypot(rho, zb), -std::atan2(yb, xb), std::atan2(zb, rho)};
  const Vec<3> enu = geo::rbe_to_enu(site, polar);
  CHECK(tt::dist3(enu, tt::vec(-20000.0, 70000.0, 1260.0)) <= 1e-10);
  const geo::Rbe angles = geo::enu_to_rbe(site, enu);
  CHECK(std::fabs(geo::rad_to_deg(angles.b_rad) - (-15.945396)) <= 5e-7);
  CHECK(std::fabs(geo::rad_to_deg(angles.e_rad) - 0.991544) <= 5e-7);
}

TEST_CASE("TV-TGT-007 Blair RECON-FIG states", "[targets][blair][TV-TGT-007]") {
  struct Row { int n; double t; Vec<3> p, v, a; };
  const Row rows[] = {
      {1, 0, tt::vec(-29460.000, 72940.000, 1260.0), tt::vec(130.0764, -259.1913, 0), tt::vec(0, 0, 0)},
      {1, 60, tt::vec(-21655.295, 57388.583, 1260.0), tt::vec(130.9286, -258.7619, 0), tt::vec(3.9607, 2.0040, 0)},
      {1, 120, tt::vec(-5729.247, 55732.782, 1260.0), tt::vec(174.7941, 231.4023, 0), tt::vec(-22.1327, 16.7184, 0)},
      {1, 165, tt::vec(-8659.284, 68047.476, 1260.0), tt::vec(-97.5337, 273.1065, 0), tt::vec(0, 0, 0)},
      {2, 0, tt::vec(43220.000, 44950.000, 4570.0), tt::vec(-14.7397, -304.6436, 0), tt::vec(0, 0, 0)},
      {2, 60, tt::vec(35857.028, 31933.957, 4508.390), tt::vec(-303.1385, 15.1878, -30.0228), tt::vec(0.5006, -0.0251, -5.0673)},
      {2, 120, tt::vec(21095.972, 28027.859, 3031.946), tt::vec(-0.4038, -304.9997, 0), tt::vec(0, 0, 0)},
      {2, 150, tt::vec(21083.859, 18877.867, 3031.946), tt::vec(-0.4038, -304.9997, 0), tt::vec(0, 0, 0)},
      {3, 0, tt::vec(-60970.000, 61050.000, 2290.0), tt::vec(322.9786, -323.3170, 0), tt::vec(0, 0, 0)},
      {3, 60, tt::vec(-38111.625, 49436.052, 2290.0), tt::vec(456.9993, -0.7870, 0), tt::vec(0, 0, 0)},
      {3, 120, tt::vec(-26346.335, 37773.733, 2290.0), tt::vec(12.4427, -273.7499, 0), tt::vec(0, 0, 0)},
      {3, 145, tt::vec(-26035.269, 30929.987, 2290.0), tt::vec(12.4427, -273.7499, 0), tt::vec(0, 0, 0)},
      {4, 0, tt::vec(-9010.000, 30510.000, 2290.0), tt::vec(272.8952, -1.6194, 0), tt::vec(0, 0, 0)},
      {4, 60, tt::vec(5340.433, 25310.861, 2290.0), tt::vec(194.1697, -191.7617, 0), tt::vec(0, 0, 0)},
      {4, 120, tt::vec(-5821.642, 21023.591, 3636.748), tt::vec(-368.7307, 0.8952, 51.4938), tt::vec(-1.4063, 0.0034, 0.1964)},
      {4, 185, tt::vec(-31300.101, 21085.445, 4561.347), tt::vec(-396.1888, 0.9618, 0), tt::vec(0, 0, 0)},
      {5, 0, tt::vec(-1210.000, 81190.000, 1500.0), tt::vec(-222.7795, -245.3472, 0), tt::vec(-2.3394, -2.5764, 0)},
      {5, 60, tt::vec(-9218.065, 61064.126, 1500.0), tt::vec(15.8805, -423.1989, 0), tt::vec(-8.9940, -1.1951, 0)},
      {5, 120, tt::vec(-32991.970, 58240.470, 1500.0), tt::vec(-405.5162, 140.1982, 0), tt::vec(18.9661, 54.8583, 0)},
      {5, 182, tt::vec(-35505.718, 83545.894, 4480.988), tt::vec(-7.0017, 449.5005, 0), tt::vec(0, 0, 0)},
      {6, 0, tt::vec(-29790.000, 65840.000, 1550.0), tt::vec(14.8155, -426.3927, 0), tt::vec(0, 0, 0)},
      {6, 60, tt::vec(-18390.565, 50507.157, 1550.0), tt::vec(426.0583, 8.8385, 0), tt::vec(0, 0, 0)},
      {6, 120, tt::vec(-10186.281, 37989.525, 798.177), tt::vec(207.9151, -104.5226, 0), tt::vec(22.3349, 53.7074, 0)},
      {6, 188, tt::vec(8161.738, 45036.731, 798.177), tt::vec(364.0720, 5.9104, 0), tt::vec(0, 0, 0)},
  };
  int failures = 0;
  double worst_p = 0.0, worst_v = 0.0, worst_a = 0.0;
  for (int n = 1; n <= 6; ++n) {
    const Built b = build(n);
    for (const Row& r : rows) {
      if (r.n != n) continue;
      const Kin k = b.truth.query_enu(static_cast<Time>(r.t * 1e6));
      for (int i = 0; i < 3; ++i) {
        const double dp = std::fabs(k.p.v[i] - r.p.v[i]), dv = std::fabs(k.v.v[i] - r.v.v[i]),
                     da = std::fabs(k.a.v[i] - r.a.v[i]);
        worst_p = std::max(worst_p, dp);
        worst_v = std::max(worst_v, dv);
        worst_a = std::max(worst_a, da);
        if (dp > 0.01 || dv > 1e-3 || da > 1e-3) {
          ++failures;
          UNSCOPED_INFO("T" << n << " t=" << r.t << " axis " << i << ": p " << k.p.v[i] << " v " << k.v.v[i] << " a "
                            << k.a.v[i]);
        }
      }
    }
  }
  std::printf("TV-TGT-007: largest differences p %.3e m, v %.3e m/s, a %.3e m/s^2\n", worst_p, worst_v, worst_a);
  CHECK(failures == 0);
}

TEST_CASE("TV-TGT-008 / TV-TGT-009 Blair metrics and XY match; 5.3.7 acceptance criteria 1-4", "[targets][blair][TV-TGT-008][TV-TGT-009]") {
  struct Row { double amax, d5, d1, xy; double len_s, fig_peak, tab_amax; };
  const Row rows[6] = {{29.398, 25.06, 26.30, 0.024, 165, 29.6, 31}, {39.374, 27.43, 31.93, 0.119, 150, 38.0, 39},
                       {40.356, 19.72, 33.86, 0.074, 145, 40.5, 42}, {58.840, 15.86, 42.22, 0.028, 185, 57.7, 58},
                       {68.651, 28.54, 60.00, 0.135, 182, 67.3, 68}, {69.260, 34.04, 57.69, 0.076, 188, 68.3, 70}};
  for (int n = 1; n <= 6; ++n) {
    const Row& r = rows[n - 1];
    const Built b = build(n);
    const Metrics m = metrics(b, n);
    std::printf("T%d: Amax %.4f D5 %.3f D1 %.3f XY RMS %.4f km (max %.3f km)\n", n, m.amax, m.d5, m.d1, m.xy_rms, m.xy_max);
    INFO("T" << n);
    // TV-TGT-008
    CHECK(std::fabs(m.amax - r.amax) <= 0.01);
    CHECK(std::fabs(m.d5 - r.d5) <= 0.05);
    CHECK(std::fabs(m.d1 - r.d1) <= 0.05);
    // TV-TGT-009 (and the computed values to the printed digits)
    CHECK(m.xy_rms <= 0.5);
    CHECK(std::fabs(m.xy_rms - r.xy) <= 0.0006);
    // 5.3.7 criteria: 1 length equal to Table 6.1 in integer us; 2 Amax within +-5 % of the figure peak; 3 within
    // +-5 % of Table 6.1 (T1 down to -6 %); 4 XY RMS <= 0.5 km
    CHECK(b.target.life_us == static_cast<Time>(r.len_s) * 1000000);
    CHECK(std::fabs(m.amax / r.fig_peak - 1.0) <= 0.05);
    const double dev = m.amax / r.tab_amax - 1.0;
    CHECK(dev <= 0.05);
    CHECK(dev >= (n == 1 ? -0.06 : -0.05));
  }
}

TEST_CASE("TV-TGT-003 aircraft truth step error against an independent Dormand-Prince reference", "[targets][blair][TV-TGT-003]") {
  // Blair T1, T4, T5, T6 RECON-FIG, h_ac = 50 000 us, 3 000 random us times in the life from the INF-RNG-v1 TEST
  // stream of TST-TGT-004 (CH14 14.7.6 entity 5004).
  // Each target has its own stream of uniform sample times. The Dormand-Prince solver supplies the reference.
  double ep = 0.0, ev = 0.0, ea = 0.0;
  for (int n : {1, 4, 5, 6}) {
    const Built b = build(n);
    sim::rng::Stream s = tt::test_stream(4, static_cast<std::uint64_t>(n));
    std::vector<Time> ts(3000);
    for (Time& t : ts) t = s.uniform_int(0, b.target.life_us - 1);
    std::sort(ts.begin(), ts.end());
    std::vector<double> ts_s;
    for (Time t : ts) ts_s.push_back(sim::to_seconds(t));
    const tt::FlatOracle oracle(b.target.motion, 1e-13, 1e-10);
    const std::vector<tt::FlatRef> ref = oracle.run(ts_s, sim::to_seconds(b.target.life_us));
    REQUIRE(ref.size() == ts.size());
    double tp = 0.0, tv = 0.0, ta = 0.0;
    for (std::size_t i = 0; i < ts.size(); ++i) {
      const Kin k = b.truth.query_enu(ts[i]);
      tp = std::max(tp, tt::dist3(k.p, ref[i].p));
      tv = std::max(tv, tt::dist3(k.v, ref[i].v));
      ta = std::max(ta, tt::dist3(k.a, ref[i].a));
    }
    std::printf("TV-TGT-003 T%d: max |dp| %.3e m, |dv| %.3e m/s, |da| %.3e m/s^2\n", n, tp, tv, ta);
    ep = std::max(ep, tp);
    ev = std::max(ev, tv);
    ea = std::max(ea, ta);
  }
  CHECK(ep <= 1e-4);  // computed 1.199e-5 m
  CHECK(ev <= 1e-5);  // computed 3.473e-7 m/s
  CHECK(ea <= 1e-4);  // computed 1.392e-5 m/s^2
}

TEST_CASE("REQ-TGT-011 / 5.2.8: no W-AIRLIM for Blair RECON-FIG; maxima of a_n", "[targets][blair]") {
  for (int n = 1; n <= 6; ++n) {
    const Built b = build(n);
    Findings f;
    b.truth.report(f, static_cast<TargetId>(n));
    INFO("T" << n << " max a_n " << b.truth.checks().max_an_mps2 << " max |a_t| " << b.truth.checks().max_abs_at_mps2);
    CHECK(f.empty());
    if (n == 5 || n == 6) CHECK(std::fabs(b.truth.checks().max_an_mps2 - 7.0 * sim::constants::g0_mps2) <= 1e-9);
  }
}

TEST_CASE("REQ-TGT-002: truth bits do not depend on query order, count or cache size", "[targets][blair][REQ-TGT-002]") {
  // TST-TGT-002 style: 10 000 times of T6 (key entity 5002), ascending versus random orders, with a one-block cache
  const Built ref = build(6, BlairVariant::RECON_FIG, AirsegVariant::LATERAL, 8);
  sim::rng::Stream s = tt::test_stream(2, 0);
  std::vector<Time> ts(10000);
  for (Time& t : ts) t = s.uniform_int(0, ref.target.life_us);
  std::vector<Kin> base;
  for (Time t : ts) base.push_back(ref.truth.query_enu(t));  // draw order
  for (int order = 0; order < 3; ++order) {
    const Built b = build(6, BlairVariant::RECON_FIG, AirsegVariant::LATERAL, 1);
    std::vector<std::size_t> perm(ts.size());
    std::iota(perm.begin(), perm.end(), 0);
    std::sort(perm.begin(), perm.end(), [&](std::size_t a, std::size_t c) { return ts[a] < ts[c] || (ts[a] == ts[c] && a < c); });
    if (order == 1) std::reverse(perm.begin(), perm.end());
    if (order == 2)
      for (std::size_t i = perm.size() - 1; i > 0; --i)
        std::swap(perm[i], perm[static_cast<std::size_t>(s.uniform_int(0, static_cast<std::int64_t>(i)))]);
    std::size_t diff = 0;
    for (std::size_t i : perm) {
      const Kin k = b.truth.query_enu(ts[i]);
      for (int c = 0; c < 3; ++c)
        if (tt::bits(k.p.v[c]) != tt::bits(base[i].p.v[c]) || tt::bits(k.v.v[c]) != tt::bits(base[i].v.v[c]) ||
            tt::bits(k.a.v[c]) != tt::bits(base[i].a.v[c]))
          ++diff;
    }
    CHECK(diff == 0);
  }
}

TEST_CASE("CH10 TV-SCN-006: T1 a_h channel of the RECON-FIG expansion, bit for bit", "[targets][blair][TV-SCN-006]") {
  const Built b = build(1);
  struct Row { Time t; std::uint64_t bits; };
  const Row rows[] = {{59570000, 0x0000000000000000ull},  {61470000, 0xC0339D013A92A305ull}, {62970000, 0xC030FC515565F284ull},
                      {77280000, 0xC030FC515565F284ull},  {80780000, 0x0000000000000000ull}, {109430000, 0x0000000000000000ull},
                      {111330000, 0xC03D6B81D7DBF488ull}, {112830000, 0xC03BBCC5E8E45C4Bull}, {128600000, 0xC03BBCC5E8E45C4Bull},
                      {132100000, 0x0000000000000000ull}};
  const Channel& ah = b.target.motion.a_h;
  REQUIRE(ah.size() == 10);
  for (std::size_t i = 0; i < 10; ++i) {
    CHECK(ah[i].t_us == rows[i].t);
    CHECK(tt::bits(ah[i].value) == rows[i].bits);
  }
}

TEST_CASE("RECON-TEXT (5.3.6): maxima, XY RMS and the T4 course changes", "[targets][blair][recon-text]") {
  struct Row { double amax_lat, amax_lf, xy_lat; };
  const Row rows[6] = {{29.42, 27.74, 0.08}, {39.50, 38.26, 0.25}, {40.37, 39.16, 0.06},
                       {58.84, 58.02, 4.38}, {68.65, 67.95, 3.76}, {69.26, 69.26, 0.07}};
  for (int n = 1; n <= 6; ++n) {
    const Built lat = build(n, BlairVariant::RECON_TEXT, AirsegVariant::LATERAL);
    const Built lf = build(n, BlairVariant::RECON_TEXT, AirsegVariant::LOADFACTOR);
    const Metrics ml = metrics(lat, n), mf = metrics(lf, n);
    std::printf("RECON-TEXT T%d: Amax LATERAL %.3f LOADFACTOR %.3f, XY RMS LATERAL %.3f km\n", n, ml.amax, mf.amax, ml.xy_rms);
    INFO("T" << n);
    CHECK(std::fabs(ml.amax - rows[n - 1].amax_lat) <= 0.006);
    CHECK(std::fabs(mf.amax - rows[n - 1].amax_lf) <= 0.006);
    CHECK(std::fabs(ml.xy_rms - rows[n - 1].xy_lat) <= 0.006);
    Findings f;
    lat.truth.report(f, 1);
    CHECK_FALSE(has_error(f));
  }
  // T4: RECON-FIG course changes 44.30 and 135.50 deg; RECON-TEXT (251 m/s) 48.17 and 147.35 deg
  const Built fig = build(4);
  const Built txt = build(4, BlairVariant::RECON_TEXT, AirsegVariant::LATERAL);
  const double r2d = 180.0 / sim::constants::PI;
  const double fig_expect[2] = {44.30, 135.50}, txt_expect[2] = {48.17, 147.35};
  for (int i = 0; i < 2; ++i) {
    const Macro& mf = fig.target.macros[static_cast<std::size_t>(i)];
    const Macro& mt = txt.target.macros[static_cast<std::size_t>(i)];
    const Kin a = fig.truth.query_enu(mf.t[0]), b = fig.truth.query_enu(mf.t[1] + 3500000);
    const Kin c = txt.truth.query_enu(mt.t[0]), d = txt.truth.query_enu(mt.t[1] + 3500000);
    const double dfig = std::fabs(geo::wrap_pi(fig.truth.course_rad(b.p, b.v) - fig.truth.course_rad(a.p, a.v))) * r2d;
    const double dtxt = std::fabs(geo::wrap_pi(txt.truth.course_rad(d.p, d.v) - txt.truth.course_rad(c.p, c.v))) * r2d;
    std::printf("T4 turn %d: course change RECON-FIG %.3f deg, RECON-TEXT %.3f deg\n", i + 1, dfig, dtxt);
    CHECK(std::fabs(dfig - fig_expect[i]) <= 0.006);
    CHECK(std::fabs(dtxt - txt_expect[i]) <= 0.006);
  }
}

TEST_CASE("RECON-FIG truth bits: SHA-256 digests of T1 - T6", "[targets][blair][bits]") {
  // The chapter fixes the operation order of the truth (5.1a.2, 5.1a.3, 5.2.1 - 5.2.5, 5.2.7); a reordering moves bits
  // that the tolerance tests above cannot see. Digests of an independent reference (value set B): FLAT, site height 0,
  // t_spawn 0, default parameters; SHA-256 over the little-endian binary64 bytes of p.x p.y p.z v.x v.y v.z a.x a.y
  // a.z of query_enu(t) for t = 0, 12 347, 24 694, ... <= life, then t = life once more.
  struct Row {
    int n;
    std::size_t samples;
    const char* sha256;
  };
  const Row rows[] = {{1, 13365, "e54103862517779f0178f0ac50752bc85c5b357720f2302d548ac8b9ffa82058"},
                      {2, 12150, "6cc17e0e47121fbc474a7e7c1ecc8e41cb7147abecbf336361fa8363b75cc15f"},
                      {3, 11745, "a14a1fc3398c6db68ed6610a2b6875634ec560712a5830d938d5d4a2e9d7a625"},
                      {4, 14985, "2c88d3eb918289585161dc8db87bc00162ad03133e4b08b4a3925ab39bf3808f"},
                      {5, 14742, "eb53fef5a39bdf253c7571d73494d73caa94a418de133ba101f0a4f37d23f13e"},
                      {6, 15228, "ce03da75e0f1f852583461f0c253b9c3451bc433a71d0dc2102d70094980976a"}};
  const geo::Site site = tt::blair_geo().site;
  const AircraftModelParams prm;
  auto put = [](sim::hash::Sha256& h, double x) {
    const std::uint64_t b = tt::bits(x);
    std::uint8_t le[8];
    for (int i = 0; i < 8; ++i) le[i] = static_cast<std::uint8_t>(b >> (8 * i));
    h.update(le, sizeof le);
  };
  for (const Row& r : rows) {
    Findings f;
    const BlairTarget bt = make_blair_target(r.n, BlairVariant::RECON_FIG, prm, site, geo::EarthVariant::Flat, f, 1);
    REQUIRE_FALSE(has_error(f));
    const AircraftTruth t(prm, site, geo::EarthVariant::Flat, bt.motion, 0, bt.life_us);
    sim::hash::Sha256 h;
    std::size_t count = 0;
    auto add = [&](Time tq) {
      const Kin k = t.query_enu(tq);
      for (int i = 0; i < 3; ++i) put(h, k.p.v[i]);
      for (int i = 0; i < 3; ++i) put(h, k.v.v[i]);
      for (int i = 0; i < 3; ++i) put(h, k.a.v[i]);
      ++count;
    };
    for (Time tq = 0; tq <= bt.life_us; tq += 12347) add(tq);
    add(bt.life_us);
    INFO("T" << r.n);
    CHECK(count == r.samples);
    CHECK(sim::hash::to_hex(h.finish()) == r.sha256);
  }
  // Two single values of the same truths, for locating a difference (value set B).
  {
    Findings f;
    const BlairTarget bt = make_blair_target(6, BlairVariant::RECON_FIG, prm, site, geo::EarthVariant::Flat, f, 1);
    const AircraftTruth t(prm, site, geo::EarthVariant::Flat, bt.motion, 0, bt.life_us);
    const Kin k = t.query_enu(71000000);
    const double p[3] = {-0x1.ac5d8df186979p+13, 0x1.8b3c2a6311334p+15, 0x1.83000b2d21408p+10};
    const double v[3] = {0x1.a215150e0aa06p+8, -0x1.3171764269682p+4, -0x1.1123c83dc48d6p+3};
    const double a[3] = {-0x1.86e85f957773dp+3, -0x1.2105f9d03afb3p+5, -0x1.82dd0f48d5a73p+4};
    for (int i = 0; i < 3; ++i) {
      CHECK(tt::bits(k.p.v[i]) == tt::bits(p[i]));
      CHECK(tt::bits(k.v.v[i]) == tt::bits(v[i]));
      CHECK(tt::bits(k.a.v[i]) == tt::bits(a[i]));
    }
  }
  {
    Findings f;
    const BlairTarget bt = make_blair_target(2, BlairVariant::RECON_FIG, prm, site, geo::EarthVariant::Flat, f, 1);
    const AircraftTruth t(prm, site, geo::EarthVariant::Flat, bt.motion, 0, bt.life_us);
    const Kin k = t.query_enu(58300001);
    const double p[3] = {0x1.1c2a5f7d04447p+15, 0x1.f29062f0e147fp+14, 0x1.1c5ca2235aff7p+12};
    for (int i = 0; i < 3; ++i) CHECK(tt::bits(k.p.v[i]) == tt::bits(p[i]));
  }
}
