// SPDX-License-Identifier: MIT
// CH06 6.13: the sensor procedure end to end over the point-target harness. TV-RAD-037, TV-RAD-036 (sensor path),
// REQ-RAD-004, -005, -006, -009, -010, -011, -013, -015, -021, -022, -030, -034 (d), the command checks of 6.13.1,
// W-SAMEBIN, FA ON paths, the reference values of 6.2 - 6.8 through the sensor. REQ-RAD-029 and the remaining sensor
// cases are in test_sensor_cases.cpp.
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/errors.hpp"
#include "radar_test_util.hpp"
#include "world/radar/config_check.hpp"
#include "world/radar/monopulse.hpp"
#include "world/radar/radar_sensor.hpp"
#include "world/radar/doppler.hpp"
#include "world/radar/scanloss.hpp"
#include "world/radar/waveform.hpp"

using namespace sim::world::radar;
using radartest::deg;
using radartest::Harness;
using radartest::LookSpec;
using radartest::PointTarget;
using radartest::rel;
using sim::Time;
using sim::core::Combine;
using sim::core::DwellKind;
using sim::core::LookReturn;
using sim::world::TruthSidecar;
using sim::world::target::RcsFluctVariant;

namespace {

RadarConfig cfg_or() {
  RadarConfig c{};
  c.combine = Combine::BLAIR_OR;
  return c;
}

std::string_view rule_of(const sim::core::RunAbort& e) { return e.error().rule; }

}  // namespace

TEST_CASE("TV-RAD-037 far target in the gate: GAUSS pointing loss, no E-NUM (experimental)", "[radar][sensor][TV-RAD-037]") {
  struct Arm { PatternVariant p; MonopulseVariant m; double q; double lp; };
  const Arm arms[1] = {{PatternVariant::GAUSS, MonopulseVariant::GAUSS_249, 1191.00694332, 14341.1525993}};
  for (const Arm& a : arms) {
    RadarConfig c = cfg_or();
    c.pattern = a.p;
    c.monopulse = a.m;
    PointTarget t{};
    t.id = 5;
    t.range_m = 100000.0;
    t.b_rad = deg(55.0);
    t.e_rad = deg(15.0);
    Harness h(c, {t}, 1, 0);
    // No SNR is injected. The threshold of 1e-300 lets noise pass.
    LookSpec l{};
    l.threshold = 1e-300;
    LookReturn ret;
    TruthSidecar side;
    REQUIRE_NOTHROW(radartest::run_look(*h.sensor, l, ret, side));
    REQUIRE(side.rows.size() == 1);
    const sim::world::TruthRow& row = side.rows[0];
    CHECK(rel(row.pointing_loss_db, a.lp) <= 1e-9);
    CHECK(row.sigma_lin == 0.0);
    CHECK(row.snr_inst_lin == 0.0);
    CHECK(row.scan_gain_db == 0.0);
    const AxisPoint xp = h.sensor->pattern().axis_args(0.0, deg(15.0));
    const AxisPoint xt = h.sensor->pattern().axis_args(deg(55.0), deg(15.0));
    CHECK(rel(h.sensor->pattern().eval(xt, xp).q, a.q) <= 1e-9);
    // The detection is measured by EQ-06-047 - EQ-06-052 (zero noise-free SNR rule, 6.8.4); provenance is the target.
    REQUIRE(ret.dwells[0].det.size() == 1);
    REQUIRE(side.det.size() == 1);
    CHECK(side.det[0].provenance == 5);
    CHECK_FALSE(side.det[0].false_alarm);
    const sim::core::Detection& d = ret.dwells[0].det[0];
    const BinNoise nz = draw_bin_noise(1, 0, l.t_s, 0, d.bin + 9, false, nullptr);
    const MonoMeas m = measure_dwell_signal(h.sensor->pattern(), xp, nz.ws, nz.we, nz.wb, d.snr_lin, SigmaModel::BLAIR_249,
                                            MonoParams{});
    CHECK(d.b_rad == m.angles.b_rad);
    CHECK(d.e_rad == m.angles.e_rad);
    CHECK(d.sigma_b_rad == m.angles.sigma_b_rad);
    CHECK(d.snr_lin == 0.5 * sim::world::radar::norm2(nz.ws));
  }
}

TEST_CASE("TV-RAD-036 through the sensor (UNIT-BORESIGHT, boresight target 3, BLAIR-OR, SNR-GAUSS)", "[radar][sensor][TV-RAD-036][TST-RAD-017]") {
  RadarConfig c = cfg_or();
  c.norm = PatternNorm::UNIT_BORESIGHT;
  c.range = RangeVariant::SNR_GAUSS;
  PointTarget t{};
  t.id = 3;
  t.range_m = 100000.0;
  t.b_rad = 0.0;
  t.e_rad = deg(15.0);
  Harness h(c, {t}, 0x0123456789ABCDEFull, 7);
  LookSpec l{};
  l.t_s = 12343000;  // dwell 2 starts at 12 345 000 us
  l.k = 3;
  LookReturn ret;
  TruthSidecar side;
  radartest::run_look(*h.sensor, l, ret, side);
  REQUIRE(ret.dwells[2].det.size() == 1);
  const sim::core::Detection& d = ret.dwells[2].det[0];
  CHECK(d.key.start_us == 12345000);
  CHECK(d.bin == 0);  // position b = 9 in the 19-bin gate
  CHECK(rel(side.rows[2].sigma_lin, 1.0) <= 1e-12);
  // The TV tolerance (relative 1e-12, REQ-RAD-032/033) holds through the sensor as well.
  CHECK(rel(d.snr_lin, 61.2215218439904) <= 1e-12);
  CHECK(rel(d.sigma_r_m, 8.200713666481246) <= 1e-12);
  CHECK(rel(d.range_m, 100003.68402129265) <= 1e-12);
  CHECK(h.rx_slot.draws == 3 * 14);  // REQ-RAD-034: computed bins x 7 normals
}

TEST_CASE("REQ-RAD-005, -006, -021: truth times, time tags, BLAIR-OR returns every dwell", "[radar][sensor][REQ-RAD-021]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 50000.0;
  t.e_rad = deg(15.0);
  t.vr_mps = -300.0;
  t.rcs_mean_m2 = 10.0;
  // SEQUENTIAL truth times (EQ-06-013) and the consistent tag of a BLAIR-OR detection: its dwell's t^tr_i (EQ-06-014).
  Harness h(cfg_or(), {t}, 11, 2);
  LookSpec l{};
  l.t_s = 1234000;
  l.k = 3;
  l.r_hat = 50000.0;
  LookReturn ret;
  TruthSidecar side;
  radartest::run_look(*h.sensor, l, ret, side);
  REQUIRE(side.rows.size() == 3);
  for (int i = 0; i < 3; ++i) {
    const Time tt = l.t_s + 1000 * i;
    CHECK(side.rows[static_cast<std::size_t>(i)].t_truth_us == tt);
    CHECK(rel(side.rows[static_cast<std::size_t>(i)].range_m, 50000.0 - 300.0 * sim::to_seconds(tt)) <= 1e-12);
    REQUIRE(ret.dwells[static_cast<std::size_t>(i)].det.size() == 1);  // strong target: one detection per dwell
    const sim::core::Detection& d = ret.dwells[static_cast<std::size_t>(i)].det[0];
    CHECK(d.t_meas_us == tt);
    CHECK(d.key.idx == i);
    CHECK(d.k_int == 1);
  }
  CHECK(ret.look_det.empty());
  CHECK(ret.combine == Combine::BLAIR_OR);
  // DetectionIds in emission order, 1, 2, 3.
  CHECK(ret.dwells[0].det[0].id == 1);
  CHECK(ret.dwells[2].det[0].id == 3);
}

TEST_CASE("NCI look: one decision per bin, k_int, Z, mean time tag, REQ-RAD-010 draw counts", "[radar][sensor][REQ-RAD-022][REQ-RAD-010]") {
  PointTarget t{};
  t.id = 2;
  t.range_m = 80000.0;
  t.e_rad = deg(15.5);
  t.rcs_mean_m2 = 3.0;
  RadarConfig c{};
  Harness h(c, {t}, 3, 1, RcsFluctVariant::SW3);
  LookSpec l{};
  l.k = 4;
  l.r_hat = 80000.0;
  l.threshold = threshold_nci(4, 1e-6).eta;
  LookReturn ret;
  TruthSidecar side;
  radartest::run_look(*h.sensor, l, ret, side);
  CHECK(ret.combine == Combine::NCI);
  REQUIRE(ret.look_det.size() == 1);
  const sim::core::Detection& d = ret.look_det[0];
  CHECK(d.k_int == 4);
  CHECK(d.key.idx == 0);
  CHECK(d.t_meas_us == l.t_s + 1500);
  double z = 0.0;
  for (const sim::world::TruthRow& r : side.rows) {
    REQUIRE(r.has_obs());
    z = z + r.obs_snr_lin;
  }
  CHECK(d.snr_lin == z);
  for (int i = 0; i < 4; ++i) {
    CHECK(ret.dwells[static_cast<std::size_t>(i)].det.empty());
    CHECK(ret.dwells[static_cast<std::size_t>(i)].n_bins_gate == 19);
    CHECK(ret.dwells[static_cast<std::size_t>(i)].n_bins_computed == 1);
    CHECK(ret.dwells[static_cast<std::size_t>(i)].energy_j == 93.6e-6 * 1e6);
    CHECK(ret.dwells[static_cast<std::size_t>(i)].executed);
  }
  CHECK(h.rx_slot.draws == 4 * 12);    // 1 bin x 4 dwells x 6 normals
  CHECK(h.rx_slot.streams == 4);
  CHECK(h.phase_slot.draws == 4);      // one PHASE uniform per target and dwell
  CHECK(h.rcs_slot.streams == 1);      // one RCS stream per look and target (SW3 scan type)
  CHECK(side.det.size() == 1);
  CHECK(side.det[0].provenance == 2);
  CHECK(side.det[0].n_contrib == 1);
  CHECK_FALSE(side.det[0].merged);
  // The scan-type RCS sample is shared by the dwells of the look (6.5.3).
  CHECK(side.rows[0].rcs_m2 == side.rows[3].rcs_m2);
  CHECK(h.sensor->illum_count(2) == 1);
}

TEST_CASE("REQ-RAD-022 NCI with GAUSS-249, noise 0: mean truth angle, EQ-06-086 sigma", "[radar][sensor][REQ-RAD-022]") {
  for (const MonopulseVariant mv : {MonopulseVariant::GAUSS_249}) {
    RadarConfig c{};
    c.monopulse = mv;
    PointTarget t{};
    t.id = 0;
    t.range_m = 60000.0;
    t.b_rad = deg(0.3);
    t.e_rad = deg(15.2);
    t.vr_mps = 200.0;
    Harness h(c, {t}, 5, 9, RcsFluctVariant::SW0, nullptr, true);  // zero noise
    RadarSensor& sensor = *h.sensor;
    LookSpec l{};
    l.k = 3;
    l.r_hat = 60000.0;
    l.threshold = threshold_nci(3, 1e-6).eta;
    LookReturn ret;
    TruthSidecar side;
    radartest::run_look(sensor, l, ret, side);
    REQUIRE(ret.look_det.size() == 1);
    const sim::core::Detection& d = ret.look_det[0];
    double sb = 0.0;
    double se = 0.0;
    for (const sim::world::TruthRow& r : side.rows) {
      sb = sb + r.b_rad;
      se = se + (r.e_rad - deg(15.0));
    }
    // The sensor averages elevation offsets and adds the pointing elevation.
    CHECK(d.b_rad == sb / 3.0);
    CHECK(d.e_rad == se / 3.0 + deg(15.0));
    // EQ-06-086 reported sigma (bearing axis).
    const AntennaPattern& p = sensor.pattern();
    const AxisPoint xp = p.axis_args(0.0, deg(15.0));
    const PatternValue pv = p.eval(p.axis_args(t.b_rad, t.e_rad), xp);
    double z = 0.0;
    for (const sim::world::TruthRow& r : side.rows) z = z + r.snr_inst_lin;
    CHECK(rel(d.snr_lin, z) <= 1e-12);  // noise 0: Z = X
    const double expect =
        sigma_estimate(mono_slope(xp.b, kKm0PerRad), d.snr_lin, pv.delta_b / pv.sigma, 3.0, SigmaModel::BLAIR_249,
                       kRatioMax);
    INFO("variant " << static_cast<int>(mv));
    CHECK(rel(d.sigma_b_rad, expect) <= 1e-12);
    CHECK(sensor.next_detection_id() == 2);
  }
}

TEST_CASE("REQ-RAD-034 (d) GATE-RELATIVE and SNR-GAUSS give the same detections except range", "[radar][sensor][REQ-RAD-034][TST-RAD-017]") {
  PointTarget t{};
  t.id = 4;
  t.range_m = 100030.0;
  t.e_rad = deg(15.0);
  t.rcs_mean_m2 = radartest::lin(12.0 - radartest::db(radartest::s100()));
  RadarConfig a = cfg_or();
  a.norm = PatternNorm::UNIT_BORESIGHT;
  RadarConfig b = a;
  b.range = RangeVariant::SNR_GAUSS;
  Harness ha(a, {t}, 77, 3, RcsFluctVariant::SW3);
  Harness hb(b, {t}, 77, 3, RcsFluctVariant::SW3);
  std::int64_t bins = 0;
  int dets = 0;
  for (int m = 0; m < 1000; ++m) {
    LookSpec l{};
    l.t_s = 1000000 + 100000 * m;
    l.r_hat = 100000.0;
    LookReturn ra;
    LookReturn rb;
    TruthSidecar sa;
    TruthSidecar sb;
    radartest::run_look(*ha.sensor, l, ra, sa);
    radartest::run_look(*hb.sensor, l, rb, sb);
    bins += rb.dwells[0].n_bins_computed;
    REQUIRE(ra.dwells[0].det.size() == rb.dwells[0].det.size());
    for (std::size_t q = 0; q < ra.dwells[0].det.size(); ++q) {
      const sim::core::Detection& x = ra.dwells[0].det[q];
      const sim::core::Detection& y = rb.dwells[0].det[q];
      ++dets;
      // CH14 TST-RAD-017 (d): every Detection field except range_m and sigma_r_m.
      CHECK(x.id == y.id);
      CHECK(x.key.start_us == y.key.start_us);
      CHECK(x.key.idx == y.key.idx);
      CHECK(x.k_int == y.k_int);
      CHECK(x.bin == y.bin);
      CHECK(x.snr_lin == y.snr_lin);
      CHECK(x.r_e_lin == y.r_e_lin);
      CHECK(x.r_b_lin == y.r_b_lin);
      CHECK(x.b_rad == y.b_rad);
      CHECK(x.e_rad == y.e_rad);
      CHECK(x.sigma_b_rad == y.sigma_b_rad);
      CHECK(x.sigma_e_rad == y.sigma_e_rad);
      CHECK(x.rho_be == y.rho_be);
      CHECK(x.t_meas_us == y.t_meas_us);
      CHECK(x.angle_src == y.angle_src);
      CHECK(x.domain_warn == y.domain_warn);
    }
  }
  CHECK(dets > 300);
  CHECK(hb.rx_slot.draws == static_cast<std::uint64_t>(bins) * 14);
  CHECK(ha.rx_slot.draws == static_cast<std::uint64_t>(bins) * 12);
}

TEST_CASE("REQ-RAD-011 gate edge and REQ-RAD-013 two targets in one bin through the sensor", "[radar][sensor][REQ-RAD-011]") {
  PointTarget in{};
  in.id = 1;
  // The exact edge 775.000 m is TV-RAD-005 (unit level); through the ENU round trip of the harness the truth range
  // carries rounding, so the sensor case uses 1 mm inside and 1 mm outside.
  in.range_m = 100774.999;
  in.e_rad = deg(15.0);
  PointTarget out = in;
  out.id = 2;
  out.range_m = 100775.001;
  Harness h(cfg_or(), {in, out}, 1, 1);
  LookSpec l{};
  LookReturn ret;
  TruthSidecar side;
  radartest::run_look(*h.sensor, l, ret, side);
  REQUIRE(side.rows.size() == 1);  // only the target with |rtilde| <= 775 m is in the signal (and the sidecar)
  CHECK(side.rows[0].target == 1);
  CHECK(side.rows[0].bin == 9);

  // Two strong targets in one bin: W-SAMEBIN once (i1 = dwell start, i2 = bin), MERGED, provenance = the stronger.
  PointTarget a{};
  a.id = 7;
  a.range_m = 100010.0;
  a.e_rad = deg(15.0);
  a.rcs_mean_m2 = 5.0;
  PointTarget b = a;
  b.id = 3;
  b.range_m = 100020.0;
  b.b_rad = deg(0.6);
  b.rcs_mean_m2 = 0.5;
  Harness h2(cfg_or(), {b, a}, 8, 8);
  LookSpec l2{};
  l2.job = 42;
  radartest::run_look(*h2.sensor, l2, ret, side);
  REQUIRE(h2.bus.w.size() >= 1);
  const radartest::RecordedWarning& w = h2.bus.w[0];
  CHECK(w.code == "W-SAMEBIN");
  CHECK(w.file == "events.csv");
  CHECK(w.n_cells == 17);
  CHECK(w.t_us == l2.t_s + 1000);  // the LOOK_END time of the one-dwell look
  CHECK(std::get<std::string_view>(w.cells[radartest::kColSource]) == "SENSOR");
  CHECK(std::get<std::int64_t>(w.cells[radartest::kColI1]) == l2.t_s);
  CHECK(std::get<std::int64_t>(w.cells[radartest::kColI2]) == 0);
  CHECK(std::get<std::uint64_t>(w.cells[radartest::kColJob]) == 42);
  CHECK(std::get<std::string_view>(w.cells[radartest::kColTag]) == "MDL-RAD-MULTITGT-v1");
  CHECK(radartest::missing(w.cells[radartest::kColTarget]));  // CH12 12.3.2: no target_id for the sensor warnings
  CHECK(radartest::missing(w.cells[radartest::kColDet]));
  CHECK(radartest::missing(w.cells[radartest::kColCode]));     // the bus sets code, run, t_us and event
  REQUIRE(side.det.size() == 1);
  CHECK(side.det[0].merged);
  CHECK(side.det[0].n_contrib == 2);
  CHECK(side.det[0].provenance == 7);
  CHECK(side.rows.size() == 2);
  CHECK(side.rows[0].target == 3);  // TargetId ascending
}

TEST_CASE("REQ-RAD-030 illumination count: +1 per look for every target of the look's target sets", "[radar][sensor][REQ-RAD-030]") {
  // A main-beam target and a far-sidelobe target (both in the gate) are illuminated in each of the three dwells; the
  // count goes up once per look, also in the looks of another track (job) that see them (CH03 3.6).
  PointTarget main{};
  main.id = 1;
  main.range_m = 70000.0;
  main.e_rad = deg(15.0);
  PointTarget side_t = main;
  side_t.id = 2;
  side_t.range_m = 70300.0;
  side_t.b_rad = deg(9.0);
  side_t.rcs_mean_m2 = 0.01;
  Harness h(cfg_or(), {main, side_t}, 21, 0, RcsFluctVariant::SW1);
  for (int m = 0; m < 50; ++m) {
    LookSpec l{};
    l.t_s = 2000000 + 200000 * m;
    l.k = 3;
    l.r_hat = 70000.0;
    l.job = m % 2 == 0 ? 1 : 2;  // two tracks' looks alternate
    LookReturn ret;
    TruthSidecar side;
    radartest::run_look(*h.sensor, l, ret, side);
    REQUIRE(side.rows.size() == 6);
    for (const sim::world::TruthRow& r : side.rows) CHECK(r.illum_count == static_cast<std::uint32_t>(m));
    CHECK(side.rows[0].rcs_m2 == side.rows[2].rcs_m2);  // SW1 (scan type): one sample per look and target
  }
  CHECK(h.sensor->illum_count(1) == 50);  // once per look although the target is in three dwells
  CHECK(h.sensor->illum_count(2) == 50);
  CHECK(h.phase_slot.draws == 300);       // one PHASE uniform per target and dwell
  CHECK(h.rcs_slot.streams == 100);       // one RCS stream per look and target
}

TEST_CASE("FA ON: false alarms outside the computed bins, provenance NONE, deterministic (REQ-RAD-018)", "[radar][sensor][fa]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 100000.0;
  t.e_rad = deg(15.0);
  for (const Combine comb : {Combine::BLAIR_OR, Combine::NCI}) {
    RadarConfig c{};
    c.combine = comb;
    c.false_alarm = FalseAlarmVariant::ON;
    Harness h1(c, {t}, 9, 9);
    Harness h2(c, {t}, 9, 9);
    int fa = 0;
    for (int m = 0; m < 100; ++m) {
      LookSpec l{};
      l.t_s = 5000000 + 100000 * m;
      l.k = 3;
      // NCI at Pfa 1e-2, the upper end of the P_fa domain (CH06 6.7, CH03 3.10.4); BLAIR-OR at eta = 3 (e^-3 per dwell).
      l.threshold = comb == Combine::NCI ? threshold_nci(3, 1e-2).eta : 3.0;
      LookReturn r1, r2;
      TruthSidecar s1, s2;
      radartest::run_look(*h1.sensor, l, r1, s1);
      radartest::run_look(*h2.sensor, l, r2, s2);
      REQUIRE(s1.det.size() == s2.det.size());
      std::size_t q = 0;
      auto check_list = [&](const std::vector<sim::core::Detection>& a, const std::vector<sim::core::Detection>& b) {
        REQUIRE(a.size() == b.size());
        for (std::size_t x = 0; x < a.size(); ++x) {
          CHECK(a[x].bin == b[x].bin);
          CHECK(a[x].snr_lin == b[x].snr_lin);
          CHECK(a[x].e_rad == b[x].e_rad);
          if (x > 0) CHECK(a[x - 1].bin < a[x].bin);
          const sim::world::TruthDet& td = s1.det[q++];
          if (td.false_alarm) {
            ++fa;
            CHECK(td.provenance == sim::world::kNoTarget);
            CHECK(a[x].bin != 0);
            CHECK(a[x].snr_lin > l.threshold);
          }
        }
      };
      if (comb == Combine::NCI) {
        check_list(r1.look_det, r2.look_det);
      } else {
        for (int i = 0; i < 3; ++i) check_list(r1.dwells[static_cast<std::size_t>(i)].det, r2.dwells[static_cast<std::size_t>(i)].det);
      }
    }
    CHECK(fa > 10);
    CHECK(h1.fa_slot.draws == h2.fa_slot.draws);
    CHECK(h1.fa_slot.draws >= 100u * (comb == Combine::NCI ? 18u : 54u));  // at least n_e uniforms per decision unit
  }
}

TEST_CASE("6.13.1 runtime command checks raise E-RES SENSOR_CMD", "[radar][sensor][cmd]") {
  PointTarget t{};
  Harness h(RadarConfig{}, {t}, 1, 1);
  auto expect_cmd_error = [&](auto mutate, int k = 1) {
    LookSpec l{};
    l.k = k;
    sim::core::DwellCommand c = radartest::make_cmd(l, 0);
    mutate(c);
    h.sensor->begin_look(l.t_s, static_cast<std::uint8_t>(k), l.t_d, sim::world::kNoTarget);
    try {
      h.sensor->execute_dwell(c);
      FAIL("no error");
    } catch (const sim::core::RunAbort& e) {
      CHECK(rule_of(e) == "SENSOR_CMD");
      CHECK(e.error().cls == sim::core::ErrorClass::RES);
    }
  };
  expect_cmd_error([](sim::core::DwellCommand& c) { c.waveform = 9; });
  expect_cmd_error([](sim::core::DwellCommand& c) { c.key.start_us += 1; });
  expect_cmd_error([](sim::core::DwellCommand& c) { c.threshold_lin = 0.0; });
  expect_cmd_error([](sim::core::DwellCommand& c) { c.threshold_lin = std::nan(""); });
  expect_cmd_error([](sim::core::DwellCommand& c) { c.b_hat_rad = deg(61.0); });
  expect_cmd_error([](sim::core::DwellCommand& c) { c.gate_half_m = 775.0001; });
  expect_cmd_error([](sim::core::DwellCommand& c) { c.key.idx = 1; });
  expect_cmd_error([](sim::core::DwellCommand& c) { c.look_k = 6; });
  expect_cmd_error([](sim::core::DwellCommand& c) { c.dwell_us = 1500; });
  // The FOV tolerance of CH04 EQ-04-036 (1e-9 rad) is accepted.
  LookSpec ok{};
  ok.b_hat = deg(60.0) + 5e-10;
  LookReturn ret;
  TruthSidecar side;
  REQUIRE_NOTHROW(radartest::run_look(*h.sensor, ok, ret, side));
  // NCI: commands of one look must agree outside the key.
  LookSpec l{};
  l.k = 2;
  h.sensor->begin_look(l.t_s, 2, l.t_d, sim::world::kNoTarget);
  h.sensor->execute_dwell(radartest::make_cmd(l, 0));
  sim::core::DwellCommand c1 = radartest::make_cmd(l, 1);
  c1.b_hat_rad = 1e-3;
  CHECK_THROWS_AS(h.sensor->execute_dwell(c1), sim::core::RunAbort);
  // finish_look before every dwell ran.
  h.sensor->begin_look(l.t_s, 2, l.t_d, sim::world::kNoTarget);
  h.sensor->execute_dwell(radartest::make_cmd(l, 0));
  CHECK_THROWS_AS(h.sensor->finish_look(ret, side), sim::core::RunAbort);
}

TEST_CASE("REQ-RAD-015 Doppler RESIDUAL through the sensor: factor on both channels, ratio unchanged", "[radar][sensor][doppler][TST-RAD-008]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 50000.0;
  t.b_rad = deg(0.4);
  t.e_rad = deg(15.0);
  t.vr_mps = -100.0;
  RadarConfig a{};
  a.combine = Combine::BLAIR_OR;
  RadarConfig b = a;
  b.doppler = DopplerVariant::RESIDUAL;
  Harness ha(a, {t}, 4, 4, RcsFluctVariant::SW0, nullptr, true);  // zero noise
  Harness hb(b, {t}, 4, 4, RcsFluctVariant::SW0, nullptr, true);
  LookSpec l{};
  l.r_hat = 50000.0;
  l.rdot_hat = 0.0;
  LookReturn ra, rb;
  TruthSidecar sa, sb;
  radartest::run_look(*ha.sensor, l, ra, sa);
  radartest::run_look(*hb.sensor, l, rb, sb);
  REQUIRE(ra.dwells[0].det.size() == 1);
  REQUIRE(rb.dwells[0].det.size() == 1);
  CHECK(std::fabs(sb.rows[0].doppler_loss_db - 0.9091) <= 1e-4);
  CHECK(sa.rows[0].doppler_loss_db == 0.0);
  CHECK(rel(ra.dwells[0].det[0].r_b_lin, rb.dwells[0].det[0].r_b_lin) <= 1e-12);
  const double cd = doppler_factor(DopplerVariant::RESIDUAL, -100.0, 0.0, waveform(8).tau_e_s, kWavelengthM);
  CHECK(rel(rb.dwells[0].det[0].snr_lin, ra.dwells[0].det[0].snr_lin * cd * cd) <= 1e-12);
}

TEST_CASE("REQ-RAD-004 dwell count and the CH06 E-CFG conditions", "[radar][config][REQ-RAD-004][TST-RAD-004]") {
  auto rules = [](const RadarConfig& c) {
    std::vector<std::string> out;
    for (const ConfigFinding& f : check_radar_config(c)) out.push_back(std::string(f.rule) + " " + f.key);
    return out;
  };
  using V = std::vector<std::string>;
  CHECK(rules(RadarConfig{}).empty());
  // k_max: 1 - 5; k >= 6 is E-CFG (6.3, REQ-RAD-004).
  for (const int k : {0, 6, 7}) {
    RadarConfig c{};
    c.max_dwells_per_look = k;
    CHECK(rules(c) == V{"CFG_RANGE radar.max_dwells_per_look"});
  }
  for (const int k : {1, 5}) {
    RadarConfig c{};
    c.max_dwells_per_look = k;
    CHECK(rules(c).empty());
  }
  // The reference keys whose value CH06 fixes (6.2, 6.3).
  RadarConfig o{};
  o.ref.omega0_db = 257.7;
  CHECK(rules(o) == V{"CFG_RANGE radar.omega0_db"});
  RadarConfig w{};
  w.waveform_keys.id = 7;
  CHECK(rules(w) == V{"CFG_RANGE radar.waveform.id"});
  RadarConfig ta{};
  ta.waveform_keys.tau_e_s[7] = 90.0e-6;
  CHECK(rules(ta) == V{"CFG_RANGE radar.waveform.tau_e_s"});
  ta.waveform_keys.tau_e_s.pop_back();  // seven elements
  CHECK(rules(ta) == V{"CFG_RANGE radar.waveform.tau_e_s"});
  RadarConfig ns{};
  ns.waveform_keys.n_sub[0] = 10;
  CHECK(rules(ns) == V{"CFG_RANGE radar.waveform.n_sub"});
  RadarConfig dr{};
  dr.waveform_keys.dr_m[6] = 89.9377;
  CHECK(rules(dr) == V{"CFG_RANGE radar.waveform.dr_m"});
  // Every other reference key may take another value: not refused (the run is REFERENCE_CHANGED, 6.2).
  RadarConfig ch{};
  ch.monopulse = MonopulseVariant::BLAIR_SIGNAL;
  ch.ref.pt_w = 2.0e6;
  ch.ref.gain_lin = 4000.0;
  ch.ref.wavelength_m = 0.1;
  ch.ref.prop_factor_lin = 0.9;
  ch.ref.loss_tot_lin = 100.0;
  ch.ref.t0_k = 300.0;
  ch.ref.noise_figure_lin = 3.0;
  ch.ref.stc_range_m = 20000.0;
  ch.ref.stc_exponent = 4;
  ch.ref.dwell_time_us = 2000;
  ch.ref.n_elem = 40;
  ch.ref.pattern_norm_const_lin = 1.44;
  ch.ref.pattern_squint0_deg = 1.0;
  ch.ref.monopulse_km0_prad = 50.0;
  ch.ref.monopulse_r_max_lin = 3.0;
  ch.ref.track_gate_half_m = 1000.0;
  ch.range_snr_k_lin = 0.5;
  ch.range_snr_fixed_frac_lin = 0.04;
  CHECK(rules(ch).empty());
  // CFG_BIN_COUNT (6.5.3): 2^16 bins or more in the track gate of waveform 8 (90 m bins).
  RadarConfig bc{};
  bc.ref.track_gate_half_m = 32767.5 * 90.0;  // 2 rd[h_g / dr] + 1 = 65537
  CHECK(rules(bc) == V{"CFG_BIN_COUNT radar.range.track_gate_half_m"});
  bc.ref.track_gate_half_m = 32767.0 * 90.0;  // 65535 bins
  CHECK(rules(bc).empty());
  bc.range = RangeVariant::ABS_GRID;          // floor(2 h_g / dr) + 1 = 65535
  CHECK(rules(bc).empty());
  bc.ref.track_gate_half_m = 32767.5 * 90.0;  // floor(65535) + 1 = 65536
  CHECK(rules(bc) == V{"CFG_BIN_COUNT radar.range.track_gate_half_m"});
  // Sensor construction checks the reference limits for gate size, dwell time and STC (CH06 6.2, 6.3, 6.6.2).
  RadarConfig dm{};
  dm.ref.track_gate_half_m = 0.0;
  CHECK(rules(dm) == V{"CFG_RANGE radar.range.track_gate_half_m"});
  dm = RadarConfig{};
  dm.ref.dwell_time_us = 0;
  CHECK(rules(dm) == V{"CFG_RANGE radar.dwell_time_us"});
  for (const std::int64_t e : {std::int64_t{-1}, std::int64_t{9}}) {
    dm = RadarConfig{};
    dm.ref.stc_exponent = e;
    CHECK(rules(dm) == V{"CFG_RANGE radar.stc.exponent"});
  }
  // CH10 combination rule 6 and the SNR-GAUSS key ranges.
  RadarConfig g{};
  g.pattern = PatternVariant::GAUSS;
  g.monopulse = MonopulseVariant::BLAIR_SIGNAL;
  CHECK(rules(g) == V{"CFG_COMBINATION MDL-RAD-PATTERN-v1:GAUSS + MDL-RAD-MONOPULSE-v1:BLAIR-SIGNAL"});
  const auto invalid_gauss = check_radar_config(g);
  REQUIRE(invalid_gauss.size() == 1);
  CHECK(std::string(invalid_gauss.front().hint).find("GAUSS-249") != std::string::npos);
  g.monopulse = MonopulseVariant::GAUSS_249;
  CHECK(rules(g).empty());
  RadarConfig sg{};
  sg.range_snr_k_lin = 0.0;
  sg.range_snr_fixed_frac_lin = 0.2;
  CHECK(rules(sg) == V{"CFG_RANGE radar.range.snr_k_lin", "CFG_RANGE radar.range.snr_fixed_frac_lin"});
  // The sensor rejects a k = 6 look (6.13.1: k <= k_max = 5) and refuses at construction a configuration that
  // check_radar_config refuses (E-RES INTERNAL).
  PointTarget pt{};
  Harness h5(RadarConfig{}, {pt}, 1, 1);
  CHECK_THROWS_AS(h5.sensor->begin_look(1000000, 6, 1000, sim::world::kNoTarget), sim::core::RunAbort);
  CHECK_THROWS_AS(h5.sensor->begin_look(1000000, 1, 0, sim::world::kNoTarget), sim::core::RunAbort);
  RadarConfig c6{};
  c6.max_dwells_per_look = 6;
  try {
    Harness h6(c6, {pt}, 1, 1);
    FAIL("no error");
  } catch (const sim::core::RunAbort& e) {
    CHECK(rule_of(e) == "INTERNAL");
    CHECK(e.error().cls == sim::core::ErrorClass::RES);
    CHECK(e.error().src == sim::core::Source::SENSOR);
  }
}

TEST_CASE("6.2 - 6.8 reference values other than the defaults are used by the sensor", "[radar][sensor][REFERENCE]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 50000.0;
  t.b_rad = deg(0.4);
  t.e_rad = deg(15.0);
  t.rcs_mean_m2 = 10.0;
  RadarConfig a = cfg_or();
  a.monopulse = MonopulseVariant::BLAIR_SIGNAL;
  // radar.pt_w: Omega_0 of EQ-06-006 (6.2), twice the EXACT value; the zero-noise SNR scales by 2 Omega_EXACT / Omega_PUB.
  RadarConfig b = a;
  b.ref.pt_w = 2.0e6;
  Harness ha(a, {t}, 4, 4, RcsFluctVariant::SW0, nullptr, true);  // zero noise
  Harness hb(b, {t}, 4, 4, RcsFluctVariant::SW0, nullptr, true);
  LookSpec l{};
  l.r_hat = 50000.0;
  LookReturn ra, rb;
  TruthSidecar sa, sb;
  radartest::run_look(*ha.sensor, l, ra, sa);
  radartest::run_look(*hb.sensor, l, rb, sb);
  REQUIRE(ra.dwells[0].det.size() == 1);
  REQUIRE(rb.dwells[0].det.size() == 1);
  const double ratio = omega0(LinkVariant::EXACT, b.ref) / omega0(LinkVariant::PUBLISHED);
  CHECK(rel(rb.dwells[0].det[0].snr_lin, ra.dwells[0].det[0].snr_lin * ratio) <= 1e-12);
  CHECK(rel(sb.rows[0].snr_mean_lin, sa.rows[0].snr_mean_lin * ratio) <= 1e-12);
  CHECK(rb.dwells[0].energy_j == 2.0e6 * 93.6e-6);  // EQ-06-076 with P_t
  CHECK(rel(rb.dwells[0].det[0].r_b_lin, ra.dwells[0].det[0].r_b_lin) <= 1e-12);
  // radar.monopulse.km0_prad, radar.monopulse.r_max_lin: EQ-06-049, EQ-06-050, EQ-06-084 with the declared values.
  RadarConfig m = a;
  m.ref.monopulse_km0_prad = 60.0;
  m.ref.monopulse_r_max_lin = 0.001;
  Harness hm(m, {t}, 4, 4, RcsFluctVariant::SW0, nullptr, true);
  LookReturn rm;
  TruthSidecar sm;
  radartest::run_look(*hm.sensor, l, rm, sm);
  REQUIRE(rm.dwells[0].det.size() == 1);
  const sim::core::Detection& dm = rm.dwells[0].det[0];
  const AxisPoint xp = hm.sensor->pattern().axis_args(l.b_hat, l.e_hat);
  const double km_b = 60.0 * std::cos(xp.b);
  CHECK(dm.b_rad == xp.b + ((1.0 + 1.0 / (2.0 * dm.snr_lin)) * dm.r_b_lin) / km_b);
  CHECK(dm.sigma_b_rad == sigma_estimate(km_b, dm.snr_lin, dm.r_b_lin, 1.0, SigmaModel::BLAIR_249, 0.001));
  CHECK(dm.b_rad != ra.dwells[0].det[0].b_rad);
  // The length of the look, whatever radar.dwell_time_us is: dwell starts, truth times, NCI tag and look end follow it
  // (6.3).
  Harness ht(RadarConfig{}, {t}, 4, 4, RcsFluctVariant::SW0, nullptr, true);
  LookSpec ln{};
  ln.k = 3;
  ln.r_hat = 50000.0;
  ln.t_d = 2000;
  ln.threshold = threshold_nci(3, 1e-6).eta;
  LookReturn rt;
  TruthSidecar st;
  radartest::run_look(*ht.sensor, ln, rt, st);
  REQUIRE(st.rows.size() == 3);
  CHECK(st.rows[2].t_truth_us == ln.t_s + 4000);
  REQUIRE(rt.look_det.size() == 1);
  CHECK(rt.look_det[0].t_meas_us == ln.t_s + 2000);
  ht.sensor->begin_look(ln.t_s, 3, 2000, sim::world::kNoTarget);
  ln.t_d = 1000;  // the commands name another length than the open look
  CHECK_THROWS_AS(ht.sensor->execute_dwell(radartest::make_cmd(ln, 0)), sim::core::RunAbort);
  // radar.range.track_gate_half_m: the commanded gate must be the declared one, and the gate has its bins.
  RadarConfig gt = a;
  gt.ref.track_gate_half_m = 1000.0;
  Harness hg(gt, {t}, 4, 4);
  LookSpec lg{};
  lg.r_hat = 50000.0;
  lg.gate_half = 1000.0;
  LookReturn rg;
  TruthSidecar sg;
  REQUIRE_NOTHROW(radartest::run_look(*hg.sensor, lg, rg, sg));
  CHECK(rg.dwells[0].n_bins_gate == 23);  // 2 rd[1000 / 90] + 1
  lg.gate_half = 775.0;
  CHECK_THROWS_AS(radartest::run_look(*hg.sensor, lg, rg, sg), sim::core::RunAbort);
  // radar.stc.range_m / exponent: the target at 50 km is inside a 60 km STC range with exponent 2.
  RadarConfig st2 = a;
  st2.ref.stc_range_m = 60000.0;
  st2.ref.stc_exponent = 2;
  Harness hs(st2, {t}, 4, 4, RcsFluctVariant::SW0, nullptr, true);
  LookReturn rs;
  TruthSidecar ss;
  radartest::run_look(*hs.sensor, l, rs, ss);
  const double q = ss.rows[0].range_m / 60000.0;
  CHECK(rel(ss.rows[0].snr_mean_lin, sa.rows[0].snr_mean_lin * (q * q)) <= 1e-12);
}
