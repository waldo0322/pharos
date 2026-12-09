// SPDX-License-Identifier: MIT
// CH06 6.13 through the sensor: REQ-RAD-029 over the CH05 TargetSim, the observed SNR of every row, the sensor
// coverage entry point (6.13.2), the test-build hooks (CH14 14.1.2, 14.5.1), the EQ-06-040 tie, the TargetId order,
// the prebuilt pattern, the record bus rows of W-SAMEBIN and W-MONODOMAIN, and the branches the other tests do not
// reach. Reference values are closed forms or the values the cases state.
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string_view>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/geo.hpp>

#include "core/errors.hpp"
#include "radar_test_util.hpp"
#include "world/radar/detect.hpp"
#include "world/radar/monopulse.hpp"
#include "world/radar/multitarget.hpp"
#include "world/radar/radar_sensor.hpp"
#include "world/radar/scanloss.hpp"
#include "world/radar/waveform.hpp"
#include "world/target/blair6.hpp"
#include "world/target/target_sim.hpp"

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
using sim::world::TargetId;
using sim::world::TruthSidecar;
using sim::world::target::RcsFluctVariant;

namespace {

RadarConfig cfg_or() {
  RadarConfig c{};
  c.combine = Combine::BLAIR_OR;
  return c;
}

std::uint64_t bits(double x) { return std::bit_cast<std::uint64_t>(x); }

// Runs f and returns the RunAbort it raises; fails the test case when it returns normally.
template <class F>
sim::core::RunError abort_of(F&& f) {
  try {
    f();
  } catch (const sim::core::RunAbort& e) {
    return e.error();
  }
  FAIL("no RunAbort");
  return {};
}

void check_same_detection(const sim::core::Detection& x, const sim::core::Detection& y) {
  CHECK(x.id == y.id);
  CHECK(x.key.start_us == y.key.start_us);
  CHECK(x.key.idx == y.key.idx);
  CHECK(x.k_int == y.k_int);
  CHECK(x.bin == y.bin);
  CHECK(bits(x.range_m) == bits(y.range_m));
  CHECK(bits(x.snr_lin) == bits(y.snr_lin));
  CHECK(bits(x.r_e_lin) == bits(y.r_e_lin));
  CHECK(bits(x.r_b_lin) == bits(y.r_b_lin));
  CHECK(bits(x.e_rad) == bits(y.e_rad));
  CHECK(bits(x.b_rad) == bits(y.b_rad));
  CHECK(bits(x.sigma_e_rad) == bits(y.sigma_e_rad));
  CHECK(bits(x.sigma_b_rad) == bits(y.sigma_b_rad));
  CHECK(bits(x.rho_be) == bits(y.rho_be));
  CHECK(bits(x.sigma_r_m) == bits(y.sigma_r_m));
  CHECK(x.t_meas_us == y.t_meas_us);
  CHECK(x.angle_src == y.angle_src);
  CHECK(x.domain_warn == y.domain_warn);
}

void check_same_row(const sim::world::TruthRow& x, const sim::world::TruthRow& y) {
  CHECK(x.key.start_us == y.key.start_us);
  CHECK(x.key.idx == y.key.idx);
  CHECK(x.target == y.target);
  CHECK(x.t_truth_us == y.t_truth_us);
  CHECK(bits(x.range_m) == bits(y.range_m));
  CHECK(bits(x.b_rad) == bits(y.b_rad));
  CHECK(bits(x.e_rad) == bits(y.e_rad));
  CHECK(bits(x.vr_mps) == bits(y.vr_mps));
  CHECK(x.bin == y.bin);
  CHECK(bits(x.rcs_m2) == bits(y.rcs_m2));
  CHECK(bits(x.snr_mean_lin) == bits(y.snr_mean_lin));
  CHECK(bits(x.snr_inst_lin) == bits(y.snr_inst_lin));
  CHECK(bits(x.obs_snr_lin) == bits(y.obs_snr_lin));
  CHECK(bits(x.sigma_lin) == bits(y.sigma_lin));
  CHECK(bits(x.pointing_loss_db) == bits(y.pointing_loss_db));
  CHECK(bits(x.scan_gain_db) == bits(y.scan_gain_db));
  CHECK(bits(x.doppler_loss_db) == bits(y.doppler_loss_db));
  CHECK(x.illum_count == y.illum_count);
}

void check_same_look(const LookReturn& ra, const TruthSidecar& sa, const LookReturn& rb, const TruthSidecar& sb) {
  REQUIRE(ra.k == rb.k);
  CHECK(ra.look_start_us == rb.look_start_us);
  CHECK(ra.combine == rb.combine);
  for (std::size_t i = 0; i < ra.k; ++i) {
    const sim::core::DwellReturn& a = ra.dwells[i];
    const sim::core::DwellReturn& b = rb.dwells[i];
    CHECK(a.n_bins_gate == b.n_bins_gate);
    CHECK(a.n_bins_computed == b.n_bins_computed);
    CHECK(bits(a.energy_j) == bits(b.energy_j));
    REQUIRE(a.det.size() == b.det.size());
    for (std::size_t q = 0; q < a.det.size(); ++q) check_same_detection(a.det[q], b.det[q]);
  }
  REQUIRE(ra.look_det.size() == rb.look_det.size());
  for (std::size_t q = 0; q < ra.look_det.size(); ++q) check_same_detection(ra.look_det[q], rb.look_det[q]);
  REQUIRE(sa.rows.size() == sb.rows.size());
  for (std::size_t q = 0; q < sa.rows.size(); ++q) check_same_row(sa.rows[q], sb.rows[q]);
  REQUIRE(sa.det.size() == sb.det.size());
  for (std::size_t q = 0; q < sa.det.size(); ++q) {
    CHECK(sa.det[q].id == sb.det[q].id);
    CHECK(sa.det[q].provenance == sb.det[q].provenance);
    CHECK(sa.det[q].merged == sb.det[q].merged);
    CHECK(sa.det[q].false_alarm == sb.det[q].false_alarm);
    CHECK(sa.det[q].n_contrib == sb.det[q].n_contrib);
  }
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE("REQ-RAD-029 results do not depend on when the sensor and the truth are called (CH05 TargetSim)",
          "[radar][sensor][REQ-RAD-029]") {
  namespace tg = sim::world::target;
  // Blair T1 (RECON-FIG) over the CH05 TargetSim with a one-block truth cache, and OU-GRID RCS: both run-local
  // caches of CH02 2.4.2 are in play. Run A calls the sensor in event order and nothing else; run B queries the truth
  // and the OU grid at other times, backwards and out of order, before and between every call, so that the truth
  // blocks and OU cells are evicted and recomputed. Every output field must agree bit for bit.
  const sim::geo::GeoConfig geo = radartest::make_geo();
  tg::TargetSimConfig tcfg;
  tcfg.geo = geo;
  tcfg.build.cache_blocks = 1;
  tcfg.cue.tau_e_s = waveform(8).tau_e_s;
  tcfg.cue.dr_m = waveform(8).dr_m;
  tcfg.cue.mode = tg::BeamSpacingMode::DECLARED;
  tcfg.cue.spacing_rad = 0.0387;
  tcfg.t_scn_end_us = 200000000;
  tcfg.master = 29;
  tcfg.run = 3;
  tg::Findings f;
  const tg::BlairTarget bt = tg::make_blair_target(1, tg::BlairVariant::RECON_FIG, tcfg.aircraft, geo.site, geo.earth, f, 4);
  tg::AircraftTargetSpec spec;
  spec.id = 4;
  spec.t_spawn_us = 0;
  spec.life_us = bt.life_us;
  spec.motion = bt.motion;
  spec.rcs = tg::RcsMeanSpec{bt.rcs_mean_m2};
  spec.cue_range_m = 0.0;  // no cue needed here
  const tg::TargetSim sa_truth(tcfg, {spec}, f);
  const tg::TargetSim sb_truth(tcfg, {spec}, f);
  const tg::TargetSim pointing(tcfg, {spec}, f);  // the commands, computed before either run

  tg::RcsFluctParams rp{};
  rp.fluct = RcsFluctVariant::SW1;
  rp.corr = tg::RcsCorrVariant::OU_GRID;
  rp.tau_c_s = 0.5;
  REQUIRE(tg::check_rcs_params(rp, f));
  tg::RcsSampler rcs_a(rp, 29, 3);
  tg::RcsSampler rcs_b(rp, 29, 3);
  RadarConfig c{};  // NCI default
  c.false_alarm = FalseAlarmVariant::ON;
  RadarSensorSetup s{};
  s.radar = c;
  s.geo = geo;
  s.master = 29;
  s.run = 3;
  radartest::RecordLog bus_a;
  radartest::RecordLog bus_b;
  RadarSensor a(s, sa_truth, rcs_a, bus_a);
  RadarSensor b(s, sb_truth, rcs_b, bus_b);

  const Time life = sa_truth.lifetime(4).t_stop_us;
  int looks = 0;
  std::size_t dets = 0;
  std::uint64_t perturb = 0;
  auto disturb = [&](Time t) {  // truth and OU queries at other times, reversed and scattered
    perturb = perturb * 6364136223846793005ull + 1442695040888963407ull;
    const Time u = static_cast<Time>((perturb >> 11) % static_cast<std::uint64_t>(life));
    (void)sb_truth.query_enu(4, life - 1 - (t % life));
    (void)sb_truth.query(4, u);
    (void)rcs_b.ou_sigma(4, static_cast<std::int64_t>(u / 10000), 1.0);
  };
  for (Time t_s = 2000000; t_s + 5000 < life; t_s += 700000) {
    const sim::geo::Rbe rbe = sim::geo::enu_to_rbe(geo.site, pointing.query_enu(4, t_s).p_enu_m);
    if (!sim::geo::fov_angle_inside(geo, rbe.b_rad, rbe.e_rad)) continue;
    LookSpec l{};
    l.t_s = t_s;
    l.k = 3;
    l.b_hat = rbe.b_rad;
    l.e_hat = rbe.e_rad;
    l.r_hat = rbe.range_m;
    l.threshold = threshold_nci(3, 1e-2).eta;  // false alarms in many looks
    LookReturn ra, rb;
    TruthSidecar sa, sb;
    radartest::run_look(a, l, ra, sa);
    disturb(t_s);
    b.begin_look(l.t_s, 3);
    for (int i = 0; i < 3; ++i) {
      disturb(t_s + 1000 * i);
      b.execute_dwell(radartest::make_cmd(l, i));
    }
    disturb(t_s + 7);
    b.finish_look(rb, sb);
    check_same_look(ra, sa, rb, sb);
    ++looks;
    dets += ra.look_det.size();
  }
  CHECK(looks > 100);
  CHECK(dets > static_cast<std::size_t>(looks));  // target detections and false alarms
  CHECK(a.next_detection_id() == b.next_detection_id());
  CHECK(a.illum_count(4) == b.illum_count(4));
  CHECK(bus_a.n_warnings == bus_b.n_warnings);
  // Run B really recomputed truth blocks that run A kept.
  CHECK(sb_truth.aircraft(4).grid().block_computations() > sa_truth.aircraft(4).grid().block_computations());
}

// ---------------------------------------------------------------------------------------------------------------------
TEST_CASE("A three-dwell SW0 look uses the target's declared mean RCS", "[radar][sensor][TST-TGT-020]") {
  namespace tg = sim::world::target;
  tg::TargetSimConfig cfg{};
  cfg.geo = radartest::make_geo();
  cfg.t_scn_end_us = 3'000'000;
  cfg.cue.tau_e_s = waveform(8).tau_e_s;
  cfg.cue.dr_m = waveform(8).dr_m;
  cfg.cue.mode = tg::BeamSpacingMode::DECLARED;
  cfg.cue.spacing_rad = 0.0387;
  tg::AircraftTargetSpec spec{};
  spec.id = 4;
  spec.motion.init = {.y0_m = 80'000.0, .alt_m = 5'000.0, .speed_mps = 200.0};
  spec.rcs.declared_m2 = 2.75;
  spec.cue_range_m = 100'000.0;
  tg::Findings findings;
  const tg::TargetSim targets(cfg, {spec}, findings);
  REQUIRE_FALSE(tg::has_error(findings));

  RadarSensorSetup setup{};
  setup.geo = cfg.geo;
  tg::RcsFluctParams params{};
  params.fluct = RcsFluctVariant::SW0;
  tg::RcsSampler rcs(params, setup.master, setup.run);
  radartest::RecordLog bus;
  RadarSensor sensor(setup, targets, rcs, bus);
  LookSpec look{};
  look.k = 3;
  const auto aim = sim::geo::enu_to_rbe(cfg.geo.site, targets.query_enu(spec.id, look.t_s).p_enu_m);
  look.r_hat = aim.range_m;
  look.b_hat = aim.b_rad;
  look.e_hat = aim.e_rad;
  const auto expected = std::bit_cast<std::uint64_t>(spec.rcs.declared_m2);
  CHECK(std::bit_cast<std::uint64_t>(targets.query(spec.id, look.t_s).rcs_mean_m2) == expected);
  LookReturn ret;
  TruthSidecar side;
  radartest::run_look(sensor, look, ret, side);
  REQUIRE(side.rows.size() == 3);
  for (int i = 0; i < look.k; ++i) {
    const auto& row = side.rows[static_cast<std::size_t>(i)];
    CHECK(row.target == spec.id);
    CHECK(row.key.idx == i);
    CHECK(row.t_truth_us == look.t_s + i * look.t_d);
    CHECK(std::bit_cast<std::uint64_t>(row.rcs_m2) == expected);
  }
}

TEST_CASE("6.13.1 obs_snr_lin: the bin of every row is computed, so every row has its observed SNR",
          "[radar][sensor]") {
  // A far-sidelobe target alone in its bin is computed like any other (SUPERPOSE-ALL); BLAIR-OR and NCI.
  PointTarget main{};
  main.id = 1;
  main.range_m = 70000.0;
  main.e_rad = deg(15.0);
  PointTarget far = main;
  far.id = 2;
  far.range_m = 70300.0;
  far.b_rad = deg(9.0);
  far.rcs_mean_m2 = 0.01;
  for (const Combine comb : {Combine::BLAIR_OR, Combine::NCI}) {
    RadarConfig c{};
    c.combine = comb;
    Harness h(c, {main, far}, 21, 0);
    LookSpec l{};
    l.k = comb == Combine::NCI ? 3 : 1;
    l.r_hat = 70000.0;
    l.threshold = threshold_nci(l.k, 1e-6).eta;
    LookReturn ret;
    TruthSidecar side;
    REQUIRE_NOTHROW(radartest::run_look(*h.sensor, l, ret, side));
    REQUIRE(side.rows.size() == static_cast<std::size_t>(2 * l.k));
    for (const sim::world::TruthRow& r : side.rows) {
      CHECK(r.has_obs());
      CHECK(std::isfinite(r.obs_snr_lin));
    }
  }
  CHECK_FALSE(sim::world::TruthRow{}.has_obs());  // no value until FINISH_LOOK sets it
}

TEST_CASE("sensor_target_coverage is geo::coverage with the waveform's tau_e and margin 0",
          "[radar][sensor]") {
  {
    const sim::geo::GeoConfig g = radartest::make_geo();
    struct P { double r, b, e; };
    const P pts[5] = {{100000.0, 0.0, 15.0},   // inside
                      {100000.0, 70.0, 15.0},  // outside the angle FOV
                      {200000.0, 0.0, 15.0},   // beyond the receive window
                      {500.0, 0.0, 15.0},      // inside the blind range
                      {60000.0, -30.0, 5.0}};
    for (const int w : {1, 8}) {
      for (const P& p : pts) {
        const sim::Vec<3> x = sim::geo::rbe_to_enu(g.site, sim::geo::Rbe{p.r, deg(p.b), deg(p.e)});
        const sim::geo::Coverage a = sensor_target_coverage(g, x, w);
        const sim::geo::Coverage b = sim::geo::coverage(g, x, waveform(w).tau_e_s, 0.0);
        INFO("w " << w << " r " << p.r << " b " << p.b);
        CHECK(a.inside == b.inside);
        CHECK(a.reason == b.reason);
      }
    }
    // The points exercise every outcome.
    const sim::Vec<3> in = sim::geo::rbe_to_enu(g.site, sim::geo::Rbe{100000.0, 0.0, deg(15.0)});
    const sim::Vec<3> fov = sim::geo::rbe_to_enu(g.site, sim::geo::Rbe{100000.0, deg(70.0), deg(15.0)});
    const sim::Vec<3> rxw = sim::geo::rbe_to_enu(g.site, sim::geo::Rbe{200000.0, 0.0, deg(15.0)});
    CHECK(sensor_target_coverage(g, in, 8).inside);
    CHECK(sensor_target_coverage(g, fov, 8).reason == sim::geo::CoverageReason::FovAngle);
    CHECK(sensor_target_coverage(g, rxw, 8).reason == sim::geo::CoverageReason::RangeWindow);
  }
}

#if defined(PHAROS_TEST_HOOKS)
TEST_CASE("amplitude cut hook (CH14 14.5.1): alpha_n = 0, draws and target set unchanged", "[radar][sensor]") {
  struct CutFrom final : IAmplitudeCut {
    TargetId n;
    Time t_loss;
    CutFrom(TargetId id, Time t) : n(id), t_loss(t) {}
    bool zero(TargetId id, Time dwell_start_us) const override { return id == n && dwell_start_us >= t_loss; }
  };
  PointTarget t{};
  t.id = 3;
  t.range_m = 60000.0;
  t.e_rad = deg(15.0);
  t.rcs_mean_m2 = 5.0;
  const RadarConfig c = cfg_or();
  Harness ha(c, {t}, 17, 2, RcsFluctVariant::SW1);
  Harness hb(c, {t}, 17, 2, RcsFluctVariant::SW1);
  const Time t_loss = 1000000 + 100000 * 5;
  const CutFrom cut(3, t_loss);
  RadarSensorSetup s = hb.setup(c, 17, 2);
  s.hooks.amplitude = &cut;
  hb.rebuild(s);
  for (int m = 0; m < 10; ++m) {
    LookSpec l{};
    l.t_s = 1000000 + 100000 * m;
    l.r_hat = 60000.0;
    LookReturn ra, rb;
    TruthSidecar sa, sb;
    radartest::run_look(*ha.sensor, l, ra, sa);
    radartest::run_look(*hb.sensor, l, rb, sb);
    REQUIRE(sa.rows.size() == 1);
    REQUIRE(sb.rows.size() == 1);
    const sim::world::TruthRow& x = sa.rows[0];
    const sim::world::TruthRow& y = sb.rows[0];
    CHECK(x.bin == y.bin);
    CHECK(bits(x.rcs_m2) == bits(y.rcs_m2));
    CHECK(bits(x.snr_mean_lin) == bits(y.snr_mean_lin));
    CHECK(x.illum_count == y.illum_count);
    if (l.t_s < t_loss) {
      check_same_look(ra, sa, rb, sb);
    } else {
      CHECK(y.snr_inst_lin == 0.0);
      CHECK(x.snr_inst_lin > 0.0);
      // The bin is still computed; its value is the noise alone (bin position 9 of the 19-bin gate).
      const BinNoise nz = draw_bin_noise(17, 2, l.t_s, 0, y.bin + 9, false, nullptr);
      CHECK(bits(y.obs_snr_lin) == bits(0.5 * norm2(nz.ws)));
      CHECK(rb.dwells[0].n_bins_computed == 1);
      CHECK(rb.dwells[0].det.empty());  // noise alone stays below -ln(1e-6) here
    }
  }
  CHECK(ha.phase_slot.draws == hb.phase_slot.draws);
  CHECK(ha.rx_slot.draws == hb.rx_slot.draws);
  CHECK(ha.rcs_slot.draws == hb.rcs_slot.draws);
  CHECK(ha.sensor->illum_count(3) == hb.sensor->illum_count(3));
}

TEST_CASE("zero-noise hook: no RX-NOISE draws, noise-free bin values", "[radar][sensor]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 50000.0;
  t.e_rad = deg(15.0);
  Harness h(cfg_or(), {t}, 3, 3, RcsFluctVariant::SW0, nullptr, true);
  LookSpec l{};
  l.r_hat = 50000.0;
  LookReturn ret;
  TruthSidecar side;
  radartest::run_look(*h.sensor, l, ret, side);
  CHECK(h.rx_slot.draws == 0);
  REQUIRE(side.rows.size() == 1);
  CHECK(rel(side.rows[0].obs_snr_lin, side.rows[0].snr_inst_lin) <= 1e-12);
}
#endif

TEST_CASE("EQ-06-040 tie: equal |alpha Sigma^2| goes to the smaller TargetId whatever the phases",
          "[radar][sensor]") {
  // Two co-located SW0 targets: every tie goes to the smaller TargetId (EQ-06-040).
  PointTarget a{};
  a.id = 1;
  a.range_m = 100000.0;
  a.e_rad = deg(15.0);
  a.rcs_mean_m2 = 10.0;
  PointTarget b = a;
  b.id = 2;
  Harness h(cfg_or(), {a, b}, 41, 0);
  int dets = 0;
  for (int m = 0; m < 400; ++m) {
    LookSpec l{};
    l.t_s = 1000000 + 100000 * m;
    LookReturn ret;
    TruthSidecar side;
    radartest::run_look(*h.sensor, l, ret, side);
    REQUIRE(side.rows.size() == 2);
    REQUIRE(side.rows[0].snr_inst_lin == side.rows[1].snr_inst_lin);  // a mathematical tie
    for (const sim::world::TruthDet& d : side.det) {
      ++dets;
      CHECK(d.provenance == 1);
      CHECK(d.n_contrib == 2);
    }
  }
  CHECK(dets == 385);
  // NCI: the score is the sum over the dwells of the same phase-free magnitude.
  Harness hn(RadarConfig{}, {a, b}, 41, 0);
  int nci_dets = 0;
  for (int m = 0; m < 100; ++m) {
    LookSpec l{};
    l.t_s = 1000000 + 100000 * m;
    l.k = 3;
    l.threshold = threshold_nci(3, 1e-6).eta;
    LookReturn ret;
    TruthSidecar side;
    radartest::run_look(*hn.sensor, l, ret, side);
    for (const sim::world::TruthDet& d : side.det) {
      ++nci_dets;
      CHECK(d.provenance == 1);
    }
  }
  CHECK(nci_dets > 50);
}

TEST_CASE("target_ids() not strictly ascending is E-RES INTERNAL at construction", "[radar][sensor]") {
  PointTarget a{};
  a.id = 7;
  a.range_m = 100010.0;
  a.e_rad = deg(15.0);
  PointTarget b = a;
  b.id = 3;
  const sim::core::RunError e = abort_of([&] { (void)Harness(cfg_or(), {a, b}, 8, 8); });
  CHECK(e.rule == "INTERNAL");
  CHECK(e.cls == sim::core::ErrorClass::RES);
  CHECK(e.src == sim::core::Source::SENSOR);
  PointTarget c = a;
  c.id = 7;  // a duplicate is not strictly ascending either
  CHECK(abort_of([&] { (void)Harness(cfg_or(), {b, a, c}, 8, 8); }).rule == "INTERNAL");
}

TEST_CASE("prebuilt pattern: only the beamwidth tables are taken; the run's own site, norm and variant stay",
          "[radar][sensor]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 50000.0;
  t.b_rad = deg(0.3);
  t.e_rad = deg(15.0);
  const sim::geo::Site tilt0 = sim::geo::make_site(sim::geo::Lla{deg(37.0), deg(127.0), 0.0}, 0.0, 0.0);
  const AntennaPattern other_site(PatternVariant::BLAIR_PI, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, tilt0);
  const AntennaPattern other_norm(PatternVariant::BLAIR_PI, AngleArg::UV_EXACT, PatternNorm::UNIT_BORESIGHT, tilt0);
  const AntennaPattern gauss(PatternVariant::GAUSS, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, tilt0);
  const AntennaPattern other_n(PatternVariant::BLAIR_PI, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, tilt0, 0,
                               PatternParams{54, kPatternNormConst, kSquint0Deg});
  const AntennaPattern other_cn(PatternVariant::BLAIR_PI, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, tilt0, 0,
                                PatternParams{kElemPerSide, 1.5, kSquint0Deg});
  const AntennaPattern other_sq(PatternVariant::BLAIR_PI, AngleArg::BE_SEPARABLE, PatternNorm::PUBLISHED, tilt0, 0,
                                PatternParams{kElemPerSide, kPatternNormConst, 1.0});
  Harness own(cfg_or(), {t}, 5, 5);
  LookSpec l{};
  l.r_hat = 50000.0;
  LookReturn r0;
  TruthSidecar s0;
  radartest::run_look(*own.sensor, l, r0, s0);
  for (const AntennaPattern* pre : {&other_site, &other_norm, &gauss}) {  // tables of the same kappa, N, c_N, squint
    Harness h(cfg_or(), {t}, 5, 5, RcsFluctVariant::SW0, pre);
    LookReturn r1;
    TruthSidecar s1;
    radartest::run_look(*h.sensor, l, r1, s1);
    check_same_look(r0, s0, r1, s1);  // a tilt-0 pattern would give sigma_lin 0.986673 instead of 0.990543
    CHECK(h.sensor->pattern().tilt_rad() == own.sensor->pattern().tilt_rad());
    CHECK(h.sensor->pattern().variant() == PatternVariant::BLAIR_PI);
  }
  // Tables of another N, c_N or squint angle (reference keys radar.n_elem, radar.pattern.norm_const_lin,
  // radar.pattern.squint0_deg) are refused.
  for (const AntennaPattern* pre : {&other_n, &other_cn, &other_sq}) {
    const sim::core::RunError e = abort_of([&] { (void)Harness(cfg_or(), {t}, 5, 5, RcsFluctVariant::SW0, pre); });
    CHECK(e.rule == "INTERNAL");
    CHECK(e.src == sim::core::Source::SENSOR);
  }
}

TEST_CASE("FA_SAMPLE receive-window filter: FALSE-ALARM draws = n_e (6.7)", "[radar][sensor][fa]") {
  // Track gate (19 bins of 90 m, waveform 8) next to either end of the receive window, no target term, threshold 700
  // so that N = 0 and the binomial draws n_e uniforms: bins whose centre r_hat + j dr is outside [R_min, R_max]
  // (CH04 EQ-04-037, ends included) are left out of E, while n_bins_gate stays |J| (6.7, 6.13.1).
  RadarConfig c = cfg_or();
  c.false_alarm = FalseAlarmVariant::ON;
  PointTarget t{};
  t.id = 1;
  t.range_m = 10.0;  // outside the receive window: no target term
  t.e_rad = deg(15.0);
  struct Case { bool upper; double offset_m; std::uint64_t n_e; };
  // upper: r_hat = R_max - 400 m keeps j = -9 ... 4 (14 bins); lower: r_hat = R_min + 200 m keeps j = -2 ... 9 (12);
  // inside: the whole gate (19).
  for (const Case& cs : {Case{true, -400.0, 14u}, Case{false, 200.0, 12u}, Case{false, 50000.0, 19u}}) {
    Harness h(c, {t}, 12, 12);
    const auto [rmin, rmax] = sim::geo::range_window_m(h.geo, waveform(8).tau_e_s);
    LookSpec l{};
    l.r_hat = (cs.upper ? rmax : rmin) + cs.offset_m;
    l.threshold = 700.0;
    LookReturn ret;
    TruthSidecar side;
    radartest::run_look(*h.sensor, l, ret, side);
    INFO("r_hat " << l.r_hat);
    CHECK(h.fa_slot.draws == cs.n_e);
    CHECK(ret.dwells[0].n_bins_gate == 19);
    CHECK(ret.dwells[0].n_bins_computed == 0);
    CHECK(ret.dwells[0].det.empty());
    CHECK(side.rows.empty());
  }
}

#if defined(PHAROS_TEST_HOOKS)
TEST_CASE("W-MONODOMAIN row through the sensor (REQ-RAD-020), after the look's W-SAMEBIN rows",
          "[radar][sensor]") {
  // Zero noise, 2.5 deg bearing offset, 30 km, 1000 m^2: r_b = 4.66218, one W-MONODOMAIN.
  PointTarget t{};
  t.id = 4;
  t.range_m = 30000.0;
  t.b_rad = deg(2.5);
  t.e_rad = deg(15.0);
  t.rcs_mean_m2 = 1000.0;
  Harness h(cfg_or(), {t}, 6, 6, RcsFluctVariant::SW0, nullptr, true);
  LookSpec l{};
  l.r_hat = 30000.0;
  l.job = 77;
  LookReturn ret;
  TruthSidecar side;
  radartest::run_look(*h.sensor, l, ret, side);
  REQUIRE(ret.dwells[0].det.size() == 1);
  const sim::core::Detection& d = ret.dwells[0].det[0];
  CHECK(std::fabs(d.r_b_lin - 4.66218) <= 5e-6);
  CHECK(d.domain_warn);
  REQUIRE(h.bus.w.size() == 1);
  const radartest::RecordedWarning& w = h.bus.w[0];
  CHECK(w.code == "W-MONODOMAIN");
  CHECK(w.t_us == l.t_s + 1000);  // LOOK_END
  CHECK(w.n_cells == 17);
  CHECK(std::get<std::string_view>(w.cells[radartest::kColSource]) == "SENSOR");
  CHECK(std::get<std::uint64_t>(w.cells[radartest::kColJob]) == 77);
  CHECK(std::get<std::uint64_t>(w.cells[radartest::kColDet]) == d.id);
  CHECK(std::get<std::string_view>(w.cells[radartest::kColTag]) == "MDL-RAD-MONOPULSE-v1");
  CHECK(radartest::missing(w.cells[radartest::kColTarget]));
  CHECK(radartest::missing(w.cells[radartest::kColI1]));
  CHECK(radartest::missing(w.cells[radartest::kColI2]));
  CHECK(h.bus.other_calls == 0);  // the sensor writes warnings only (CH06 6.13)

  // A second strong target in the same bin: the W-SAMEBIN row comes first, then W-MONODOMAIN.
  PointTarget u = t;
  u.id = 5;
  u.range_m = 30010.0;
  Harness h2(cfg_or(), {t, u}, 6, 6, RcsFluctVariant::SW0, nullptr, true);
  radartest::run_look(*h2.sensor, l, ret, side);
  REQUIRE(ret.dwells[0].det.size() == 1);
  REQUIRE(h2.bus.w.size() == 2);
  CHECK(h2.bus.w[0].code == "W-SAMEBIN");
  CHECK(h2.bus.w[1].code == "W-MONODOMAIN");
  CHECK(std::get<std::uint64_t>(h2.bus.w[1].cells[radartest::kColDet]) == ret.dwells[0].det[0].id);
}
#endif

TEST_CASE("command checks: kind, track gate, begin_look agreement, dwell twice (6.13.1)",
          "[radar][sensor][cmd]") {
  PointTarget t{};
  t.id = 1;
  t.e_rad = deg(15.0);
  const RadarConfig c{};
  Harness h(c, {t}, 1, 1);
  auto expect_cmd = [](const sim::core::RunError& e) {
    CHECK(e.rule == "SENSOR_CMD");
    CHECK(e.cls == sim::core::ErrorClass::RES);
    CHECK(e.src == sim::core::Source::SENSOR);
  };
  LookReturn ret;
  TruthSidecar side;
  // TRACK, INIT and CONFIRM dwells are accepted; a search dwell never reaches the sensor (6.13.1).
  Time t_s = 1000000;
  for (const DwellKind kind : {DwellKind::TRACK, DwellKind::INIT, DwellKind::CONFIRM}) {
    LookSpec l{};
    l.t_s = t_s;
    l.kind = kind;
    REQUIRE_NOTHROW(radartest::run_look(*h.sensor, l, ret, side));
    t_s = t_s + 100000;
  }
  LookSpec search{};
  search.t_s = t_s;
  search.kind = DwellKind::SEARCH;
  expect_cmd(abort_of([&] { radartest::run_look(*h.sensor, search, ret, side); }));
  // gate_half_m is radar.range.track_gate_half_m exactly (== comparison).
  LookSpec bad{};
  bad.t_s = t_s + 100000;
  bad.gate_half = std::nextafter(775.0, 1e9);
  expect_cmd(abort_of([&] { radartest::run_look(*h.sensor, bad, ret, side); }));
  // execute_dwell before begin_look (a fresh sensor has no open look).
  Harness fresh(c, {t}, 1, 1);
  LookSpec l{};
  expect_cmd(abort_of([&] { fresh.sensor->execute_dwell(radartest::make_cmd(l, 0)); }));
  // look start and k differ from begin_look.
  h.sensor->begin_look(l.t_s, 1);
  sim::core::DwellCommand other = radartest::make_cmd(l, 0);
  other.look_start_us = l.t_s + 1000;
  other.key.start_us = l.t_s + 1000;
  expect_cmd(abort_of([&] { h.sensor->execute_dwell(other); }));
  LookSpec l2{};
  l2.k = 2;
  l2.threshold = threshold_nci(2, 1e-6).eta;
  h.sensor->begin_look(l2.t_s, 1);
  expect_cmd(abort_of([&] { h.sensor->execute_dwell(radartest::make_cmd(l2, 0)); }));  // look_k 2 against k 1
  // The same dwell twice.
  h.sensor->begin_look(l2.t_s, 2);
  h.sensor->execute_dwell(radartest::make_cmd(l2, 0));
  expect_cmd(abort_of([&] { h.sensor->execute_dwell(radartest::make_cmd(l2, 0)); }));
}

TEST_CASE("ABS-GRID range through the sensor (TV-RAD-005 row R = 100 030 m)", "[radar][sensor]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 100030.0;
  t.e_rad = deg(15.0);
  t.rcs_mean_m2 = 10.0;
  RadarConfig c = cfg_or();
  c.range = RangeVariant::ABS_GRID;
  Harness h(c, {t}, 2, 2);
  LookSpec l{};
  LookReturn ret;
  TruthSidecar side;
  radartest::run_look(*h.sensor, l, ret, side);
  REQUIRE(side.rows.size() == 1);
  CHECK(side.rows[0].bin == 1111);
  CHECK(ret.dwells[0].n_bins_gate == 17);  // J = {1103, ..., 1119}
  REQUIRE(ret.dwells[0].det.size() == 1);
  CHECK(ret.dwells[0].det[0].bin == 1111);
  CHECK(ret.dwells[0].det[0].range_m == 99990.0);  // 1111 x 90
}

#if defined(PHAROS_TEST_HOOKS)
TEST_CASE("PROJECTED scan loss through the sensor: SNR x (cos theta_0)^2, noise 0", "[radar][sensor]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 50000.0;
  t.b_rad = deg(60.0);
  t.e_rad = deg(15.0);
  t.rcs_mean_m2 = 10.0;
  RadarConfig a = cfg_or();
  RadarConfig b = a;
  b.scan_loss = ScanLossVariant::PROJECTED;
  Harness ha(a, {t}, 9, 1, RcsFluctVariant::SW0, nullptr, true);
  Harness hb(b, {t}, 9, 1, RcsFluctVariant::SW0, nullptr, true);
  LookSpec l{};
  l.b_hat = deg(60.0);
  l.r_hat = 50000.0;
  LookReturn ra, rb;
  TruthSidecar sa, sb;
  radartest::run_look(*ha.sensor, l, ra, sa);
  radartest::run_look(*hb.sensor, l, rb, sb);
  REQUIRE(ra.dwells[0].det.size() == 1);
  REQUIRE(rb.dwells[0].det.size() == 1);
  const double c0 = cos_off_normal(deg(60.0), deg(15.0), deg(15.0));
  CHECK(std::fabs(c0 - 0.533494) <= 1e-6);
  CHECK(rel(rb.dwells[0].det[0].snr_lin, ra.dwells[0].det[0].snr_lin * (c0 * c0)) <= 1e-12);
  // c_s is a common factor of all channels: the ratios do not change (they are near 0 on the beam axis).
  CHECK(std::fabs(rb.dwells[0].det[0].r_b_lin - ra.dwells[0].det[0].r_b_lin) <= 1e-12);
  CHECK(std::fabs(rb.dwells[0].det[0].r_e_lin - ra.dwells[0].det[0].r_e_lin) <= 1e-12);
}

TEST_CASE("UV-EXACT through the sensor: zero-noise detection measured by EQ-06-053", "[radar][sensor]") {
  PointTarget t{};
  t.id = 1;
  t.range_m = 60000.0;
  t.b_rad = deg(20.3);
  t.e_rad = deg(25.2);
  t.rcs_mean_m2 = 10.0;
  RadarConfig c = cfg_or();
  c.monopulse = MonopulseVariant::BLAIR_SIGNAL;
  c.angle_arg = AngleArg::UV_EXACT;
  Harness h(c, {t}, 4, 1, RcsFluctVariant::SW0, nullptr, true);
  LookSpec l{};
  l.b_hat = deg(20.0);
  l.e_hat = deg(25.0);
  l.r_hat = 60000.0;
  LookReturn ret;
  TruthSidecar side;
  radartest::run_look(*h.sensor, l, ret, side);
  REQUIRE(side.rows.size() == 1);
  REQUIRE(ret.dwells[0].det.size() == 1);
  const sim::core::Detection& d = ret.dwells[0].det[0];
  // Without noise the monopulse ratios are Delta / Sigma whatever the phase, so the same measurement follows from
  // real channel values with the detection's SNR.
  const AntennaPattern& p = h.sensor->pattern();
  const AxisPoint xp = p.axis_args(l.b_hat, l.e_hat);
  const PatternValue pv = p.eval(p.axis_args(side.rows[0].b_rad, side.rows[0].e_rad), xp);
  const double g = std::sqrt(2.0 * d.snr_lin) / (pv.sigma * pv.sigma);
  const Cplx s{g * pv.sigma * pv.sigma, 0.0};
  const Cplx de{g * pv.sigma * pv.delta_e, 0.0};
  const Cplx db{g * pv.sigma * pv.delta_b, 0.0};
  const MonoMeas m = measure_dwell_signal(p, xp, s, de, db, d.snr_lin, SigmaModel::BLAIR_249, MonoParams{});
  CHECK(std::isfinite(d.b_rad));
  CHECK(std::isfinite(d.e_rad));
  CHECK(rel(d.b_rad, m.angles.b_rad) <= 1e-9);
  CHECK(rel(d.e_rad, m.angles.e_rad) <= 1e-9);
  CHECK(rel(d.sigma_b_rad, m.angles.sigma_b_rad) <= 1e-9);
  CHECK(rel(d.sigma_e_rad, m.angles.sigma_e_rad) <= 1e-9);
  CHECK(std::fabs(d.rho_be - m.angles.rho_be) <= 1e-9);
  CHECK(std::fabs(d.rho_be) > 1e-3);  // off the principal planes the BE errors are correlated
  CHECK(std::fabs(d.b_rad - side.rows[0].b_rad) <= 1e-3);  // the measurement is near the truth
  CHECK(std::fabs(d.e_rad - side.rows[0].e_rad) <= 1e-3);
}
#endif

TEST_CASE("Sensor errors name the SENSOR source; the sensor writes nothing but warnings to the bus",
          "[radar][sensor]") {
  PointTarget t{};
  t.id = 1;
  t.e_rad = deg(15.0);
  Harness h(RadarConfig{}, {t}, 1, 1);
  LookSpec l{};
  sim::core::DwellCommand cmd = radartest::make_cmd(l, 0);
  cmd.waveform = 9;
  h.sensor->begin_look(l.t_s, 1);
  const sim::core::RunError e = abort_of([&] { h.sensor->execute_dwell(cmd); });
  CHECK(e.src == sim::core::Source::SENSOR);
  CHECK(e.t_us == l.t_s);
  for (int m = 0; m < 20; ++m) {
    LookSpec x{};
    x.t_s = 3000000 + 100000 * m;
    x.k = 3;
    x.threshold = threshold_nci(3, 1e-6).eta;
    LookReturn ret;
    TruthSidecar side;
    radartest::run_look(*h.sensor, x, ret, side);
  }
  CHECK(h.bus.other_calls == 0);
}
