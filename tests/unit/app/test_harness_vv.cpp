// SPDX-License-Identifier: MIT
// The test vectors of CH14 14.5 (L2 single-target closed loop) and the 14.5 harness tests that run on the sensor path
// alone (MDL-VV-HARNESS-v1 TRUTH-POINT / TRUTH-OFFSET, no tracker, no scheduler):
//   TV-VV-005  harness P_d table (14.5.2): the expected values from MDL-RAD-PDCALC-v1:EXACT (INF-NUM-v1 N5) at
//              EQ-14-007's S_h, and TST-VV-012 itself, MDL-VV-HARNESS-v1 TRUTH-POINT / FIXED-BE through the unchanged
//              CH06 sensor path, judged by EQ-14-008 (default: a reduced sample; "[mc]": the 14.5.2 sample sizes)
//   TST-VV-015 range gate and range measurement through the sensor path (14.5.6, REQ-VV-012), DET
//   TV-VV-013  deletion statistics (14.5.7): K and P_FD by EQ-14-023 from the tracker's existence rule; the harness
//              runs (TST-VV-016) need parts that do not exist (see the test)
//   TV-VV-014  thresholds and power of the claim test (14.5.8, EQ-14-024)
// The harness here is the 14.5.1 Algorithm 14.7 steps 1 - 7 written in the test; it drives world::radar::RadarSensor
// directly. The closed-loop checks of 14.5 that go through run_one are in test_l2_checks.cpp.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/geo.hpp>

#include "control/rrm/threshold.hpp"
#include "control/trackmgmt/existence.hpp"
#include "core/services.hpp"
#include "core/geo/geo_internal.hpp"
#include "core/num/pd_series.hpp"
#include "core/num/stat_bounds.hpp"
#include "unit/radar/radar_test_util.hpp"   // EQ-14-008 multicell_p of the radar unit's tests
#include "unit/tracker/exist_calc.hpp"      // misses_to_delete (EQ-07-041, EQ-07-042, EQ-07-045)
#include "world/radar/link.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/radar_sensor.hpp"
#include "world/radar/waveform.hpp"
#include "world/target/rcs_fluct.hpp"

using sim::Time;
namespace wr = sim::world::radar;
namespace wt = sim::world::target;

namespace {

constexpr double kPfa = 1.0e-6;
constexpr std::uint64_t kMv = 20261023;   // vv.seed.master (CH14 14.7.6)
// CH14 14.7.6 engine/harness-run master seed of TST-VV-<n>: M_t = 2^32 (1000 a + n) + M_V, a = 14 (VV).
constexpr std::uint64_t master_vv(std::uint64_t n) { return (std::uint64_t{14000} + n) * 4294967296ull + kMv; }

// The site of the harness: the registry default face (azimuth 0, tilt e_b = 15 deg) at (0, 0, 0 m), FLAT, LOS NONE.
// SPEC-GAP: 14.5.1 reads the geometry from "the scenario file of the test", which the spec does not print for
// TST-VV-012 / -015; the benchmark geometry (presets/blair96_geometry.toml) is used.
sim::geo::GeoConfig harness_geo() {
  const sim::geo::Site s = sim::geo::make_site(sim::geo::Lla{0.0, 0.0, 0.0}, 0.0, sim::geo::deg_to_rad(15.0));
  return sim::geo::make_geo_config(s, sim::geo::EarthVariant::Flat, sim::geo::LosVariant::None, -3.9e-8, 1e-3);
}

// FIXED-BE truth (14.5.1): a point at rest at (R_h, B_h, E_h), ENU by EQ-04-010; mean RCS of the declared target.
class FixedBe final : public sim::world::ITargetSim {
 public:
  FixedBe(const sim::geo::Site& site, double r, double b, double e, double rcs)
      : p_(sim::geo::rbe_to_enu(site, sim::geo::Rbe{r, b, e})), rcs_(rcs) {}
  std::uint32_t target_count() const override { return 1; }
  std::span<const sim::world::TargetId> target_ids() const override { return ids_; }
  sim::world::TruthState query(sim::world::TargetId id, Time t) const override {
    sim::world::TruthState s{};
    s.t_us = t;
    s.target_id = id;
    s.cls = sim::world::TargetClass::AIRCRAFT;
    s.alive = true;
    s.rcs_mean_m2 = rcs_;
    return s;   // ECEF view is not read by the sensor in this harness
  }
  sim::world::TruthStateEnu query_enu(sim::world::TargetId id, Time t) const override {
    sim::world::TruthStateEnu s{};
    s.t_us = t;
    s.target_id = id;
    s.cls = sim::world::TargetClass::AIRCRAFT;
    s.alive = true;
    s.p_enu_m = p_;
    s.rcs_mean_m2 = rcs_;
    return s;
  }
  sim::world::Lifetime lifetime(sim::world::TargetId) const override { return {0, sim::kTimeEnd - 1}; }
  std::optional<sim::world::CueEvent> cue(sim::world::TargetId) const override { return std::nullopt; }

 private:
  sim::Vec<3> p_;
  double rcs_;
  std::array<sim::world::TargetId, 1> ids_{0};
};

// The record sink of the harness sensor: the harness reads the returns, not the records.
class NullSink final : public sim::core::IRecordSink {
 public:
  void hash_record(sim::core::StreamId, std::span<const std::byte>) override {}
  void row(sim::core::FileId, const sim::core::RowView&) override {}
  void row_part(sim::core::FileId, const sim::core::RowKey&, const sim::core::RowPart&) override {}
  void row_close(sim::core::FileId, const sim::core::RowKey&) override {}
  void warn(std::string_view, Time, const sim::core::RowView&) override {}
};

enum class Arm : int { OR_SW3 = 0, OR_SW4 = 1, NCI_SW3 = 2, NCI_SW4 = 3 };
constexpr const char* kArmName[4] = {"OR-SW3", "OR-SW4", "NCI-SW3", "NCI-SW4"};

sim::LookCombine combine_of(Arm a) { return (a == Arm::OR_SW3 || a == Arm::OR_SW4) ? sim::LookCombine::BLAIR_OR : sim::LookCombine::NCI; }
wt::RcsFluctVariant fluct_of(Arm a) { return (a == Arm::OR_SW3 || a == Arm::NCI_SW3) ? wt::RcsFluctVariant::SW3 : wt::RcsFluctVariant::SW4; }

struct HarnessCase {
  Arm arm = Arm::OR_SW3;
  double range_m = 50000.0;              // R_h
  double b_rad = 0.0;                    // B_h
  double e_rad = sim::geo::deg_to_rad(15.0);   // E_h = e_b (default)
  double off_b = 0.0, off_e = 0.0, off_r = 0.0;   // TRUTH-OFFSET (delta_b, delta_e, delta_r)
  int k = 1;
  std::int64_t looks = 1000;             // vv.harness.looks
  Time revisit_us = 100000;              // T_h
  std::uint64_t master = 0;
  std::uint64_t run = 0;
};

struct LookOut {
  bool detected = false;
  int n_det = 0;
  std::int32_t bin = 0;
  double range_m = 0.0;
  double r_hat_m = 0.0;
  double pointing_loss_db = 0.0;
};

// Algorithm 14.7 steps 1 - 7 (TRUTH-POINT / TRUTH-OFFSET, no tracker).
std::vector<LookOut> harness_run(const HarnessCase& c) {
  const sim::geo::GeoConfig g = harness_geo();
  FixedBe truth(g.site, c.range_m, c.b_rad, c.e_rad, 1.0);
  wr::RadarConfig rc{};
  rc.combine = combine_of(c.arm) == sim::LookCombine::NCI ? sim::core::Combine::NCI : sim::core::Combine::BLAIR_OR;
  wt::RcsFluctParams fp{};
  fp.fluct = fluct_of(c.arm);
  fp.corr = wt::RcsCorrVariant::INDEPENDENT;
  sim::rng::DrawSlot rcs_slot{0, 0}, rx{0, 0}, ph{0, 0}, fa{0, 0};
  wt::RcsSampler rcs(fp, c.master, c.run, &rcs_slot);
  wr::RadarSensorSetup ss{};
  ss.radar = rc;
  ss.geo = g;
  ss.master = c.master;
  ss.run = c.run;
  ss.rx_noise_slot = &rx;
  ss.phase_slot = &ph;
  ss.fa_slot = &fa;
  NullSink sink;
  wr::RadarSensor sensor(ss, truth, rcs, sink);
  // Step 5: the threshold by MDL-RRM-PFA-v1 (CH08 8.10) with N4: eta for BLAIR-OR, eta_k for NCI.
  const sim::control::rrm::ThresholdTable thr(kPfa, combine_of(c.arm), 5);
  const double eta = thr.threshold(sim::plugin::JobKind::TRACK, c.k);
  sim::core::LookReturn ret;
  sim::world::TruthSidecar side;
  std::vector<LookOut> out;
  out.reserve(static_cast<std::size_t>(c.looks));
  for (std::int64_t j = 1; j <= c.looks; ++j) {
    const Time s_j = j * c.revisit_us;
    // Step 4: (R, B, E) from query_enu and the CH04 BE conversion at dwell 0's truth time (SEQUENTIAL: its start).
    const sim::geo::Rbe z = sim::geo::enu_to_rbe(g.site, truth.query_enu(0, s_j).p_enu_m);
    sensor.begin_look(s_j, static_cast<std::uint8_t>(c.k));
    for (int i = 0; i < c.k; ++i) {
      sim::core::DwellCommand d{};
      d.key = sim::DwellKey{s_j + i * wr::kDwellTimeUs, static_cast<std::uint8_t>(i)};
      d.look_start_us = s_j;
      d.look_k = static_cast<std::uint8_t>(c.k);
      d.kind = sim::core::DwellKind::TRACK;
      d.b_hat_rad = z.b_rad + c.off_b;
      d.e_hat_rad = z.e_rad + c.off_e;
      d.r_hat_m = z.range_m + c.off_r;
      d.gate_half_m = wr::kTrackGateHalfM;
      d.waveform = static_cast<std::int8_t>(wr::kWaveformId);
      d.threshold_lin = eta;
      d.job_id = static_cast<sim::JobId>(j);
      d.track_id = 1;
      sensor.execute_dwell(d);
    }
    sensor.finish_look(ret, side);
    LookOut o;
    o.r_hat_m = z.range_m + c.off_r;
    const sim::core::Detection* first = nullptr;
    if (ret.combine == sim::core::Combine::NCI) {
      o.n_det = static_cast<int>(ret.look_det.size());
      if (!ret.look_det.empty()) first = &ret.look_det.front();
    } else {
      for (const sim::core::DwellReturn& d : ret.used_dwells()) {
        o.n_det += static_cast<int>(d.det.size());
        if (first == nullptr && !d.det.empty()) first = &d.det.front();
      }
    }
    o.detected = first != nullptr;
    if (first != nullptr) {
      o.bin = first->bin;
      o.range_m = first->range_m;
    }
    if (!side.rows.empty()) o.pointing_loss_db = side.rows.front().pointing_loss_db;
    out.push_back(o);
  }
  return out;
}

// EQ-14-007 S_h(R) = R-bar(R) Sigma_0^4 (TRUTH-POINT, B_h = 0, E_h = e_b: G_sc = 0, L_p = 0), PUBLISHED.
double s_h(double range_m, const wr::AntennaPattern& pat) {
  const double r = wr::link_snr(wr::omega0(wr::LinkVariant::PUBLISHED), wr::waveform(wr::kWaveformId).tau_e_s, 1.0,
                                range_m, wr::RadarReference{});
  const double s0 = pat.sigma0();
  return r * s0 * s0 * s0 * s0;
}

// MDL-RAD-PDCALC-v1:EXACT through INF-NUM-v1 N5 at mean SNR s per dwell.
double pd_exact(Arm a, int k, double s) {
  const sim::control::rrm::ThresholdTable thr(kPfa, combine_of(a), 5);
  const double eta = thr.threshold(sim::plugin::JobKind::TRACK, k);
  std::vector<double> rbar(static_cast<std::size_t>(k), s);
  switch (a) {
    case Arm::OR_SW3: {   // SW3 is scan-type: one chi^2_4 sample per look, the D table of EQ-03-039
      sim::num::DTable t;
      REQUIRE(sim::num::build_d_table(k, eta, t) == sim::num::Status::Ok);
      return sim::num::pd_blairor_scan(t, 2, s).pd;
    }
    case Arm::OR_SW4: return sim::num::pd_blairor_product(eta, sim::num::Fluct::Pulse, 2, rbar).pd;
    case Arm::NCI_SW3: return sim::num::pd_nci(k, eta, sim::num::Fluct::Scan, 2, k * s).pd;
    case Arm::NCI_SW4: return sim::num::pd_nci(k, eta, sim::num::Fluct::Pulse, 2, s).pd;
  }
  return std::nan("");
}

const double kRanges[5] = {50000.0, 70000.0, 90000.0, 110000.0, 130000.0};
// TV-VV-005 (14.5.2 table, six decimals): S_h in dB per range, P_d per range, arm, k = 1 .. 5.
const double kShDb[5] = {29.606177, 23.761055, 19.395277, 15.909269, 13.007243};
const double kPd[5][4][5] = {
    {{0.999489, 0.999688, 0.999761, 0.999800, 0.999826}, {0.999489, 1.000000, 1.000000, 1.000000, 1.000000},
     {0.999489, 0.999835, 0.999913, 0.999944, 0.999960}, {0.999489, 1.000000, 1.000000, 1.000000, 1.000000}},
    {{0.992990, 0.995637, 0.996632, 0.997179, 0.997533}, {0.992990, 0.999951, 1.000000, 1.000000, 1.000000},
     {0.992990, 0.997668, 0.998754, 0.999193, 0.999420}, {0.992990, 0.999979, 1.000000, 1.000000, 1.000000}},
    {{0.955598, 0.971291, 0.977470, 0.980936, 0.983211}, {0.955598, 0.998028, 0.999912, 0.999996, 1.000000},
     {0.955598, 0.984138, 0.991305, 0.994293, 0.995865}, {0.955598, 0.999095, 0.999987, 1.000000, 1.000000}},
    {{0.836373, 0.887046, 0.908699, 0.921344, 0.929860}, {0.836373, 0.973226, 0.995619, 0.999283, 0.999883},
     {0.836373, 0.933739, 0.961919, 0.974367, 0.981131}, {0.836373, 0.986215, 0.999169, 0.999959, 0.999998}},
    {{0.609683, 0.704942, 0.750983, 0.779618, 0.799706}, {0.609683, 0.847653, 0.940536, 0.976790, 0.990941},
     {0.609683, 0.810509, 0.882814, 0.917875, 0.937968}, {0.609683, 0.907786, 0.983613, 0.997580, 0.999687}}};

// The two TRUTH-OFFSET cells of OR-SW3 (14.5.2): delta = theta_1w(0)/2 and theta_1w(0); expected L_p and P_d.
const double kOffLpDb[2] = {6.0206, 30.8464};
const double kOffPd[2] = {0.992431, 1.62960e-4};

struct VvCell {
  Arm arm;
  int ri;          // range index; -1 for an offset cell
  int k;
  int off;         // 0, 1 (offset cells)
  double expected;
  std::int64_t c;  // cell number of 14.7.6 (run number i = 10^6 c)
};

// TST-VV-012 cells in the order of 14.7.6: OR-SW3 (25 + 2 offset cells), OR-SW4, NCI-SW3, NCI-SW4 (25 each).
// SPEC-GAP: 14.7.6 says "the 14.5.2 table order", but the table is printed range-major while the cell list is
// arm-major; within an arm the order range ascending, then k ascending is used, the offset cells last in OR-SW3.
std::vector<VvCell> vv_cells() {
  std::vector<VvCell> v;
  std::int64_t c = 0;
  for (int a = 0; a < 4; ++a) {
    for (int ri = 0; ri < 5; ++ri)
      for (int k = 1; k <= 5; ++k) v.push_back({static_cast<Arm>(a), ri, k, 0, kPd[ri][a][k - 1], c++});
    if (a == 0)
      for (int o = 0; o < 2; ++o) v.push_back({Arm::OR_SW3, -1, 1, o, kOffPd[o], c++});
  }
  return v;
}

HarnessCase case_of(const VvCell& cell, std::int64_t looks, const wr::AntennaPattern& pat) {
  HarnessCase h;
  h.arm = cell.arm;
  h.k = cell.k;
  h.looks = looks;
  h.master = master_vv(12);
  h.run = static_cast<std::uint64_t>(1000000 * cell.c);   // r = w 2^28 + 10^6 c + j, w = 0, j = 0
  if (cell.ri >= 0) {
    h.range_m = kRanges[cell.ri];
  } else {
    // Target at bearing delta, beam at delta_b = -delta (broadside), 50 km, k = 1.
    // SPEC-GAP: 14.5.2 gives theta_1w(0) = 2.224139 deg (printed); the binary64 node T[0] of the run's one-way table
    // (CH06 6.4.5, TV-RAD-008) is used for delta.
    const double th = pat.one_way()[0];
    const double delta = cell.off == 0 ? th / 2.0 : th;
    h.range_m = 50000.0;
    h.b_rad = delta;
    h.off_b = -delta;
  }
  return h;
}

// EQ-14-008 with EQ-14-009 (radar unit's multicell_p), plus its rule for expected probabilities of exactly 0 or 1:
// a cell that differs from them gives p = 0, one that agrees adds nothing (it is left out of the sum and the count).
double multicell(const std::vector<radartest::Cell>& cells) {
  std::vector<radartest::Cell> rest;
  for (const radartest::Cell& c : cells) {
    if (c.p <= 0.0 || c.p >= 1.0) {
      if (static_cast<double>(c.x) != static_cast<double>(c.n) * c.p) return 0.0;
      continue;
    }
    rest.push_back(c);
  }
  return rest.empty() ? 1.0 : radartest::multicell_p(rest);
}

// SPEC-GAP: the expected value of a cell is the binary64 value of MDL-RAD-PDCALC-v1:EXACT (the TV-VV-005 file is not public; the
// test "TV-VV-005" shows that these values give the printed table). The printed 1.000000 cannot serve: most of those
// cells are below 1 in binary64, and EQ-14-008 treats an expected value of exactly 1 as "no miss allowed".
double cell_expected(const VvCell& cell, const wr::AntennaPattern& pat) {
  if (cell.ri >= 0) return pd_exact(cell.arm, cell.k, s_h(kRanges[cell.ri], pat));
  const double th = pat.one_way()[0];
  const double delta = cell.off == 0 ? th / 2.0 : th;
  const wr::PatternValue pv = pat.eval(pat.axis_args(delta, pat.tilt_rad()), pat.axis_args(0.0, pat.tilt_rad()));
  return pd_exact(Arm::OR_SW3, 1, s_h(50000.0, pat) * std::pow(10.0, -pat.pointing_loss_db(pv) / 10.0));
}

// TST-VV-012 sub-tests 1 - 4: one EQ-14-008 multi-cell test per arm. Returns the four p values.
std::vector<double> run_vv012(std::int64_t looks_per_cell, bool print) {
  const wr::AntennaPattern pat(wr::PatternVariant::BLAIR_PI, wr::AngleArg::BE_SEPARABLE, wr::PatternNorm::PUBLISHED,
                               harness_geo().site);
  std::vector<std::vector<radartest::Cell>> arms(4);
  for (const VvCell& cell : vv_cells()) {
    const std::vector<LookOut> o = harness_run(case_of(cell, looks_per_cell, pat));
    std::int64_t x = 0;
    for (const LookOut& l : o) x += l.detected ? 1 : 0;
    const double expected = cell_expected(cell, pat);
    arms[static_cast<std::size_t>(cell.arm)].push_back({x, looks_per_cell, expected});
    if (print) {
      const double se = std::sqrt(expected * (1.0 - expected) / static_cast<double>(looks_per_cell));
      std::printf("  %-7s %s k=%d  %6lld / %lld = %.6f  expected %.9f  z = %+.2f\n",
                  kArmName[static_cast<int>(cell.arm)],
                  cell.ri >= 0 ? std::to_string(static_cast<int>(kRanges[cell.ri] / 1000)).append(" km").c_str()
                               : (cell.off == 0 ? "off/2" : "off/1"),
                  cell.k, static_cast<long long>(x), static_cast<long long>(looks_per_cell),
                  static_cast<double>(x) / static_cast<double>(looks_per_cell), expected,
                  se > 0.0 ? (static_cast<double>(x) / static_cast<double>(looks_per_cell) - expected) / se : 0.0);
    }
  }
  std::vector<double> p;
  for (const auto& cells : arms) p.push_back(multicell(cells));
  return p;
}

// 14.5.2 fifth sub-test: independence of consecutive looks, lags 1, 2, 10, chi^2_3 of three 2 x 2 tables.
double independence_p(const std::vector<LookOut>& o, std::int64_t pairs) {
  double x2 = 0.0;
  for (const std::int64_t lag : {std::int64_t{1}, std::int64_t{2}, std::int64_t{10}}) {
    double n[2][2] = {{0, 0}, {0, 0}};
    for (std::int64_t q = 0; q < pairs; ++q) {
      const std::int64_t a = 2 * lag * (q / lag) + (q % lag);
      const int u = o[static_cast<std::size_t>(a)].detected ? 1 : 0;
      const int w = o[static_cast<std::size_t>(a + lag)].detected ? 1 : 0;
      n[u][w] += 1.0;
    }
    const double tot = static_cast<double>(pairs);
    for (int u = 0; u < 2; ++u)
      for (int w = 0; w < 2; ++w) {
        const double e = (n[u][0] + n[u][1]) * (n[0][w] + n[1][w]) / tot;
        if (e > 0.0) x2 += (n[u][w] - e) * (n[u][w] - e) / e;
      }
  }
  return radartest::chi2_sf(x2, 3.0);
}

}  // namespace

TEST_CASE("TV-VV-005: harness P_d table from MDL-RAD-PDCALC-v1:EXACT at EQ-14-007's S_h (14.5.2)", "[app][vv][TV-VV-005][TST-VV-012]") {
  const wr::AntennaPattern pat(wr::PatternVariant::BLAIR_PI, wr::AngleArg::BE_SEPARABLE, wr::PatternNorm::PUBLISHED,
                               harness_geo().site);
  double max_db = 0.0, max_pd = 0.0;
  for (int ri = 0; ri < 5; ++ri) {
    const double s = s_h(kRanges[ri], pat);
    const double d = std::fabs(10.0 * std::log10(s) - kShDb[ri]);
    max_db = std::max(max_db, d);
    CHECK(d <= 5e-7);   // printed to 6 decimals; the binary64 file is not public
    for (int a = 0; a < 4; ++a)
      for (int k = 1; k <= 5; ++k) {
        const double pd = pd_exact(static_cast<Arm>(a), k, s);
        const double e = std::fabs(pd - kPd[ri][a][k - 1]);
        max_pd = std::max(max_pd, e);
        INFO(kArmName[a] << " " << kRanges[ri] << " m k=" << k << " pd " << pd);
        CHECK(e <= 5e-7 + 1e-12);
      }
  }
  // The offset cells: L_p by the pattern (beam at broadside, target at delta), P_d = SW3 single dwell at S_h 10^(-L_p/10).
  for (int o = 0; o < 2; ++o) {
    const double th = pat.one_way()[0];
    const double delta = o == 0 ? th / 2.0 : th;
    const wr::PatternValue pv = pat.eval(pat.axis_args(delta, pat.tilt_rad()), pat.axis_args(0.0, pat.tilt_rad()));
    const double lp = pat.pointing_loss_db(pv);
    CHECK(std::fabs(lp - kOffLpDb[o]) <= 5e-5);
    const double s = s_h(50000.0, pat) * std::pow(10.0, -lp / 10.0);
    const double pd = pd_exact(Arm::OR_SW3, 1, s);
    INFO("offset " << o << ": L_p " << lp << " dB, pd " << pd);
    CHECK(std::fabs(pd - kOffPd[o]) <= (o == 0 ? 5e-7 : 5e-10));   // half a unit of the printed digits
  }
  std::printf("TV-VV-005: max |dS_h| %.3g dB, max |dP_d| %.3g over 100 cells\n", max_db, max_pd);
}

TEST_CASE("TST-VV-012 harness look P_d vs TV-VV-005, reduced sample (EQ-14-008)", "[app][vv][TST-VV-012]") {
  // 4 000 looks per cell instead of 200 000 (the [mc] test runs the spec size). Each arm is one multi-cell test; in
  // the S1 bundle (m = 20, alpha_F = 0.01, Algorithm 14.6) an element alone is rejected at p <= alpha_F / m.
  const std::vector<double> p = run_vv012(4000, false);
  for (int a = 0; a < 4; ++a) {
    INFO(kArmName[a] << " p = " << p[static_cast<std::size_t>(a)]);
    CHECK(p[static_cast<std::size_t>(a)] > 0.01 / 20.0);
  }
}

TEST_CASE("TST-VV-012 harness look P_d vs TV-VV-005, 14.5.2 sample sizes", "[.mc][mc][app][vv][TST-VV-012]") {
  const std::vector<double> p = run_vv012(200000, true);
  for (int a = 0; a < 4; ++a) {
    std::printf("TST-VV-012 %s: EQ-14-008 p = %.4f\n", kArmName[a], p[static_cast<std::size_t>(a)]);
    CHECK(p[static_cast<std::size_t>(a)] > 0.01 / 20.0);
  }
  // Fifth sub-test: run c = 102, 130 km, OR-SW3, k = 1, 2e5 looks, 1e5 pairs per lag.
  HarnessCase h;
  h.arm = Arm::OR_SW3;
  h.range_m = 130000.0;
  h.looks = 200000;
  h.master = master_vv(12);
  h.run = 102000000ull;
  const double pi = independence_p(harness_run(h), 100000);
  std::printf("TST-VV-012 look independence: chi^2_3 p = %.4f\n", pi);
  CHECK(pi > 0.01 / 20.0);
}

TEST_CASE("TST-VV-012 fifth sub-test (look independence), reduced sample", "[app][vv][TST-VV-012]") {
  HarnessCase h;
  h.arm = Arm::OR_SW3;
  h.range_m = 130000.0;
  h.looks = 40000;
  h.master = master_vv(12);
  h.run = 102000000ull;
  const double pi = independence_p(harness_run(h), 20000);
  INFO("chi^2_3 p = " << pi);
  CHECK(pi > 0.01 / 20.0);
}

TEST_CASE("TST-VV-015 range gate and range measurement through the sensor path (14.5.6, REQ-VV-012)", "[app][vv][TST-VV-015]") {
  struct Row {
    double off_r;
    bool in_gate;
    std::int32_t bin;
  };
  const Row rows[] = {{-44.999, true, 0},   {44.999, true, 0},   {-45.0, true, 1},     {45.0, true, -1},
                      {-774.999, true, 9},  {774.999, true, -9}, {-775.001, false, 0}, {775.001, false, 0},
                      {-776.0, false, 0},   {776.0, false, 0}};
  std::int64_t c = 0;
  for (const Row& w : rows) {
    HarnessCase h;
    h.arm = Arm::OR_SW3;
    h.range_m = 50000.0;
    h.off_r = w.off_r;
    h.looks = 200;
    h.master = master_vv(15);
    h.run = static_cast<std::uint64_t>(1000000 * c++);
    const std::vector<LookOut> o = harness_run(h);
    std::int64_t det = 0;
    bool bins_ok = true, range_ok = true;
    for (const LookOut& l : o) {
      if (!l.detected) continue;
      ++det;
      bins_ok = bins_ok && l.bin == w.bin;
      // measured range = gate centre + j * 90 m, bit for bit (GATE-RELATIVE, EQ-06-035)
      range_ok = range_ok && l.range_m == l.r_hat_m + static_cast<double>(w.bin) * 90.0;
    }
    INFO("delta_r " << w.off_r << ": detected looks " << det);
    if (w.in_gate) {
      CHECK(det >= 180);
      CHECK(bins_ok);
      CHECK(range_ok);
    } else {
      CHECK(det == 0);
    }
  }
}

TEST_CASE("TV-VV-013 numeric part: K and P_FD of EQ-14-023 from the existence rule (14.5.7)", "[app][vv][TV-VV-013]") {
  // P_d = TV-VV-005 OR-SW3 k = 1 (MDL-TRK-PDEST-v1:DESIGN), P_G = 0.99, lambda = 5e-4 /s, tau_del = 0.1, p0 = 1 - 1e-12.
  struct Row {
    double pd;
    double th_s;
    std::int64_t n_l, k;
    double p_fd;
  };
  const Row rows[] = {{0.955598, 0.5, 360, 4, 0.001325},  {0.955598, 1.0, 180, 4, 0.000657},
                      {0.955598, 1.5, 120, 4, 0.000435},  {0.836373, 0.5, 360, 6, 0.005686},
                      {0.836373, 1.0, 180, 6, 0.002809},  {0.836373, 1.5, 120, 6, 0.001848},
                      {0.609683, 0.5, 360, 11, 0.006826}, {0.609683, 1.0, 180, 11, 0.003328},
                      {0.609683, 1.5, 120, 10, 0.005573}};
  const sim::control::ExistParams ep{};
  for (const Row& w : rows) {
    const std::int64_t k = tt::misses_to_delete(w.pd * 0.99, w.th_s, ep);
    // EQ-14-023 by dynamic programming over the run length of consecutive misses (states 0 .. K-1, absorbing).
    const double q = 1.0 - w.pd;
    std::vector<double> s(static_cast<std::size_t>(k), 0.0);
    s[0] = 1.0;
    double absorbed = 0.0;
    for (std::int64_t i = 0; i < w.n_l; ++i) {
      std::vector<double> nx(static_cast<std::size_t>(k), 0.0);
      for (std::int64_t j = 0; j < k; ++j) {
        const double v = s[static_cast<std::size_t>(j)];
        nx[0] += v * w.pd;
        if (j + 1 == k) absorbed += v * q;
        else nx[static_cast<std::size_t>(j + 1)] += v * q;
      }
      s = nx;
    }
    INFO("pd " << w.pd << " T " << w.th_s << ": K " << k << " P_FD " << absorbed);
    CHECK(k == w.k);
    CHECK(std::fabs(absorbed - w.p_fd) <= 5e-7);
  }
}

TEST_CASE("TV-VV-013 statistical part (TST-VV-016): harness with tracker, gate BYPASS, injected track", "[app][vv][TV-VV-013]") {
  // Needs MDL-VV-HARNESS-v1 with a tracker: ITrackInjector::inject_confirmed and set_gate_bypass of
  // tests/harness/harness_api.hpp (14.5.1). gate = BYPASS has its call site in the test-hooks build of the track
  // management (TrackerHooks::gate_bypass, tests/unit/tracker/test_gate_bypass.cpp); inject_confirmed has none (CH07
  // 7.7), so no track can be injected, and this program links the release build of the tracker.
  SKIP("NOT RUN: ITrackInjector::inject_confirmed (CH14 14.5.1) has no call site in the track management");
}

TEST_CASE("TV-VV-014: claim-test threshold and power (14.5.8, EQ-14-024)", "[app][vv][TV-VV-014]") {
  // n_c = 3000 runs, F_FD = 0.01: a cell passes when U_0.05(x, n_c) <= F_FD, i.e. x <= 20 (U = 0.009673).
  const sim::num::Scalar u20 = sim::num::cp_upper(20, 3000, 0.05);
  const sim::num::Scalar u21 = sim::num::cp_upper(21, 3000, 0.05);
  CHECK(std::fabs(u20.value - 0.009673) <= 5e-7);
  CHECK(u20.value <= 0.01);
  CHECK(u21.value > 0.01);
  const double rates[4] = {0.001, 0.003, 0.005, 0.007};
  const double pass[4] = {1.000000, 0.999571, 0.917553, 0.470670};
  for (int i = 0; i < 4; ++i) CHECK(std::fabs(sim::num::binom_cdf(20, 3000, rates[i]) - pass[i]) <= 5e-7);
  const double p3 = sim::num::binom_cdf(20, 3000, 0.003), p5 = sim::num::binom_cdf(20, 3000, 0.005);
  CHECK(std::fabs(std::pow(p3, 64) - 0.972902) <= 5e-7);
  CHECK(std::fabs(std::pow(p5, 64) - 0.004059) <= 5e-7);
  CHECK(std::fabs(std::pow(p3, 16) - 0.993156) <= 5e-7);
  CHECK(std::fabs(std::pow(p5, 16) - 0.252404) <= 5e-7);
}
