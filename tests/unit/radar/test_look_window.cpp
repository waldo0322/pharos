// SPDX-License-Identifier: MIT
// The dwell length of a look in the sensor (CH06 6.3, 6.13): its receive window decides which targets give an echo and
// which empty bins can raise a false alarm, and it sets the spacing of the dwells and the time tags. The geometry of
// the setup has the window of the longest dwell, as in a run. Far limits: c (t_d - tau_e) / 2 with tau_e = 93.6 us.
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "radar_test_util.hpp"
#include "world/radar/detect.hpp"
#include "world/radar/pattern.hpp"
#include "world/radar/radar_sensor.hpp"
#include "world/radar/waveform.hpp"

using namespace sim::world::radar;
using radartest::deg;
using radartest::Harness;
using radartest::LookSpec;
using radartest::PointTarget;
using sim::Time;
using sim::core::Combine;
using sim::core::LookReturn;
using sim::world::TruthSidecar;
using sim::world::target::RcsFluctVariant;

namespace {

struct Limit { Time dwell_us; double far_m; };
constexpr std::array<Limit, 3> kLimits{{{1000, 135865.9419656}, {1500, 210814.0564656}, {2000, 285762.1709656}}};

RadarConfig config(Combine combine) {
  RadarConfig c{};
  c.combine = combine;
  return c;
}

// A sensor whose setup has the receive window of 2 ms.
struct FarHarness : Harness {
  FarHarness(const RadarConfig& c, const std::vector<PointTarget>& t, std::uint64_t run = 1,
             RcsFluctVariant fluct = RcsFluctVariant::SW0, const AntennaPattern* pattern = nullptr)
      : Harness(c, t, 20270101, run, fluct, pattern) {
    geo.td_s = sim::to_seconds(2000);
    RadarSensorSetup s = setup(c, 20270101, run);
    s.prebuilt_pattern = pattern;
    rebuild(s);
  }
};

PointTarget target_at(double range_m, double vr_mps = 0.0) {
  PointTarget t{};
  t.id = 1;
  t.range_m = range_m;
  t.e_rad = deg(15.0);
  t.vr_mps = vr_mps;
  t.t_ref_us = 1000000;
  t.rcs_mean_m2 = 10.0;
  return t;
}

LookSpec look(Time dwell_us, int k, double r_hat) {
  LookSpec l{};
  l.t_s = 1000000;
  l.k = k;
  l.r_hat = r_hat;
  l.t_d = dwell_us;
  return l;
}

}  // namespace

TEST_CASE("A target gives an echo when it is inside the receive window of its look", "[radar][sensor][look_window]") {
  for (const Combine combine : {Combine::BLAIR_OR, Combine::NCI}) {
    for (const Limit& w : kLimits) {
      CAPTURE(static_cast<int>(combine), w.dwell_us);
      LookReturn ret;
      TruthSidecar side;
      FarHarness in(config(combine), {target_at(w.far_m - 1.0)});
      radartest::run_look(*in.sensor, look(w.dwell_us, 2, w.far_m), ret, side);
      CHECK(side.rows.size() == 2);
      CHECK(ret.dwells[0].n_bins_computed == 1);
      CHECK(in.sensor->illum_count(1) == 1);
      FarHarness out(config(combine), {target_at(w.far_m + 1.0)});
      radartest::run_look(*out.sensor, look(w.dwell_us, 2, w.far_m), ret, side);
      CHECK(side.rows.empty());
      CHECK(ret.dwells[0].n_bins_computed == 0);
      CHECK(ret.dwells[0].n_bins_gate == 19);
      CHECK(out.sensor->illum_count(1) == 0);
    }
  }
}

TEST_CASE("Each look has its own window, whatever the look before it", "[radar][sensor][look_window]") {
  FarHarness h(config(Combine::BLAIR_OR), {target_at(150000.0)});
  Time t_s = 1000000;
  for (const Limit& w : {kLimits[2], kLimits[0], kLimits[1], kLimits[0], kLimits[2]}) {
    CAPTURE(w.dwell_us);
    LookSpec l = look(w.dwell_us, 1, 150000.0);
    l.t_s = t_s;
    LookReturn ret;
    TruthSidecar side;
    radartest::run_look(*h.sensor, l, ret, side);
    CHECK(side.rows.size() == (w.dwell_us == 1000 ? 0u : 1u));
    t_s += 100000;
  }
}

TEST_CASE("A target leaves the window between two dwells of a look", "[radar][sensor][look_window]") {
  // 1 m inside at the first dwell, moving out at 2 000 m/s: 3 m farther at the second dwell of 1.5 ms.
  for (const Combine combine : {Combine::BLAIR_OR, Combine::NCI}) {
    CAPTURE(static_cast<int>(combine));
    FarHarness h(config(combine), {target_at(kLimits[1].far_m - 1.0, 2000.0)});
    LookReturn ret;
    TruthSidecar side;
    radartest::run_look(*h.sensor, look(1500, 3, kLimits[1].far_m), ret, side);
    REQUIRE(side.rows.size() == 1);
    CHECK(side.rows[0].t_truth_us == 1000000);
  }
}

TEST_CASE("The empty bins of a false-alarm draw lie in the window of the look (6.7)", "[radar][sensor][fa][look_window]") {
  // Aim 400 m below the far limit of the look: 14 of the 19 centers, j = -9 ... 4, are inside. At the same aim a look
  // of the next length keeps all 19. The threshold of 700 gives no false alarm, so a draw takes one uniform per bin.
  for (std::size_t i = 0; i < 2; ++i) {
    const double r_hat = kLimits[i].far_m - 400.0;
    for (const Combine combine : {Combine::BLAIR_OR, Combine::NCI}) {
      CAPTURE(i, static_cast<int>(combine));
      const std::uint64_t draws_per_look = combine == Combine::NCI ? 1 : 2;   // NCI draws once, BLAIR-OR per dwell
      RadarConfig c = config(combine);
      c.false_alarm = FalseAlarmVariant::ON;
      for (const std::size_t j : {i, i + 1}) {
        FarHarness h(c, {target_at(10.0)});   // no echo at any length
        LookSpec l = look(kLimits[j].dwell_us, 2, r_hat);
        l.threshold = 700.0;
        LookReturn ret;
        TruthSidecar side;
        radartest::run_look(*h.sensor, l, ret, side);
        CHECK(h.fa_slot.draws == draws_per_look * (j == i ? 14u : 19u));
        CHECK(ret.dwells[0].n_bins_gate == 19);
      }
    }
  }
}

TEST_CASE("Dwell starts, time tags and the look end follow the length (EQ-06-012, EQ-06-014)",
          "[radar][sensor][look_window]") {
  struct Case { Time dwell_us; int k; Time tag_us; };   // tag: half of the way to the last dwell, in whole us
  for (const Case& w : {Case{1500, 2, 750}, Case{1501, 2, 750}, Case{1500, 3, 1500}, Case{2000, 5, 4000}}) {
    CAPTURE(w.dwell_us, w.k);
    PointTarget t = target_at(30000.0, 250.0);
    t.b_rad = deg(2.5);   // off the monopulse domain: the warning has the time of the look end
    t.rcs_mean_m2 = 1000.0;
    for (const Combine combine : {Combine::BLAIR_OR, Combine::NCI}) {
      CAPTURE(static_cast<int>(combine));
      FarHarness h(config(combine), {t});
      LookReturn ret;
      TruthSidecar side;
      radartest::run_look(*h.sensor, look(w.dwell_us, w.k, 30000.0), ret, side);
      REQUIRE(side.rows.size() == static_cast<std::size_t>(w.k));
      for (int i = 0; i < w.k; ++i) {
        const Time start = 1000000 + i * w.dwell_us;
        CHECK(side.rows[static_cast<std::size_t>(i)].t_truth_us == start);
        CHECK(std::fabs(side.rows[static_cast<std::size_t>(i)].range_m -
                        (30000.0 + 250.0 * sim::to_seconds(start - 1000000))) < 1e-6);
        if (combine == Combine::BLAIR_OR) {
          REQUIRE(ret.dwells[static_cast<std::size_t>(i)].det.size() == 1);
          CHECK(ret.dwells[static_cast<std::size_t>(i)].det[0].t_meas_us == start);
        }
      }
      if (combine == Combine::NCI) {
        REQUIRE(ret.look_det.size() == 1);
        CHECK(ret.look_det[0].t_meas_us == 1000000 + w.tag_us);
      }
      REQUIRE_FALSE(h.bus.w.empty());
      CHECK(h.bus.w[0].code == "W-MONODOMAIN");
      CHECK(h.bus.w[0].t_us == 1000000 + w.k * w.dwell_us);
    }
  }
}

TEST_CASE("Detected shares of far looks agree with the link probabilities (EQ-06-064)", "[radar][sensor][look_window]") {
  // 10 m^2 on the axis of a unit pattern, SW3, NCI, Pfa 1e-6, no false alarms. The probabilities are an independent
  // evaluation (mean SNR 20.269 dB at 150 km and 11.395 dB at 250 km). The window of 1 ms ends before 150 km.
  struct Case { double range_m; Time dwell_us; int k; double p; };
  const std::array<Case, 8> cases{{{150000.0, 1500, 1, 0.9688915194255431},
                                   {150000.0, 1500, 3, 0.9940720849330378},
                                   {150000.0, 1500, 5, 0.9971988333068619},
                                   {250000.0, 2000, 1, 0.43933388378178134},
                                   {250000.0, 2000, 3, 0.7956628839302682},
                                   {250000.0, 2000, 5, 0.885631452268836},
                                   {150000.0, 1000, 5, 0.0},
                                   {250000.0, 1500, 5, 0.0}}};
  constexpr int kLooks = 20000;
  RadarConfig c = config(Combine::NCI);
  c.norm = PatternNorm::UNIT_BORESIGHT;
  const AntennaPattern pattern(c.pattern, c.angle_arg, c.norm, radartest::make_geo().site);
  for (std::size_t q = 0; q < cases.size(); ++q) {
    const Case& w = cases[q];
    CAPTURE(w.range_m, w.dwell_us, w.k);
    FarHarness h(c, {target_at(w.range_m)}, q, RcsFluctVariant::SW3, &pattern);
    LookSpec l = look(w.dwell_us, w.k, w.range_m);
    l.threshold = threshold_nci(w.k, 1e-6).eta;
    LookReturn ret;
    TruthSidecar side;
    int detected_looks = 0;
    for (int m = 0; m < kLooks; ++m) {
      l.t_s = 1000000 + Time{100000} * m;
      radartest::run_look(*h.sensor, l, ret, side);
      if (!ret.look_det.empty()) ++detected_looks;
    }
    const double share = static_cast<double>(detected_looks) / kLooks;
    const double se = std::sqrt(w.p * (1.0 - w.p) / kLooks);
    CAPTURE(share, se);
    CHECK(std::fabs(share - w.p) <= 4.0 * se);
  }
}
