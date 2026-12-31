// SPDX-License-Identifier: MIT
// CH02 2.2.2: "the sensor fills the slot buffers it gets by reference, so steady-state look processing allocates no
// memory" [A]. Counts the global operator new calls of begin_look + execute_dwell + finish_look on the product copy of
// the library (pu_radar, no test hooks). An own executable because it replaces the global allocation functions.
// Steady state: the same look sequence is run twice on one sensor (the keys are the dwell start times, so the second
// pass draws the same numbers and needs no larger buffer); the second pass must not allocate.
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <new>

#include <catch2/catch_test_macros.hpp>

#include "radar_test_util.hpp"
#include "world/radar/detect.hpp"
#include "world/radar/radar_sensor.hpp"

namespace {
std::atomic<long long> g_allocs{0};
}  // namespace

void* operator new(std::size_t n) {
  g_allocs.fetch_add(1);
  if (void* p = std::malloc(n == 0 ? 1 : n)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using namespace sim::world::radar;
using radartest::deg;
using radartest::Harness;
using radartest::LookSpec;
using radartest::PointTarget;
using sim::core::Combine;
using sim::core::LookReturn;
using sim::world::TruthSidecar;

namespace {

struct Arm {
  const char* name;
  Combine combine;
  FalseAlarmVariant fa;
  double pfa;  // per decision unit
  MonopulseVariant mono = MonopulseVariant::BLAIR_SIGNAL;
};

struct Count {
  long long allocations = 0;  // in begin_look + execute_dwell + finish_look of the second pass
  long long fa_units = 0;     // decision units (BLAIR-OR dwells, NCI looks) of the second pass with false alarms
};

// The second pass over `looks` looks.
Count steady_allocations(const Arm& arm, int looks) {
  RadarConfig c{};
  c.combine = arm.combine;
  c.false_alarm = arm.fa;
  c.monopulse = arm.mono;
  PointTarget t{};
  t.id = 1;
  t.range_m = 60000.0;
  t.e_rad = deg(15.0);
  t.rcs_mean_m2 = 5.0;
  PointTarget u = t;  // a second target in another bin of the gate
  u.id = 2;
  u.range_m = 60400.0;
  u.b_rad = deg(0.4);
  Harness h(c, {t, u}, 3, 3, sim::world::target::RcsFluctVariant::SW0, nullptr, false,
            false);
  LookReturn ret;
  TruthSidecar side;
  Count n{};
  for (int pass = 0; pass < 2; ++pass) {
    for (int m = 0; m < looks; ++m) {
      LookSpec l{};
      l.t_s = 1000000 + 100000 * m;
      l.k = 3;
      l.r_hat = 60000.0;
      l.threshold = arm.combine == Combine::NCI ? threshold_nci(3, arm.pfa).eta
                                                : threshold_dwell(arm.pfa).value;
      const long long a0 = g_allocs.load();
      h.sensor->begin_look(l.t_s, 3, l.t_d, sim::world::kNoTarget);
      for (int i = 0; i < 3; ++i) h.sensor->execute_dwell(radartest::make_cmd(l, i));
      h.sensor->finish_look(ret, side);
      const long long a1 = g_allocs.load();
      if (pass == 0) continue;
      n.allocations += a1 - a0;
      // side.det follows the emission order: dwell 0's detections, dwell 1's, ... (BLAIR-OR) or the look's (NCI).
      std::size_t q = 0;
      if (arm.combine == Combine::NCI) {
        bool fa = false;
        for (std::size_t x = 0; x < ret.look_det.size(); ++x) fa = fa || side.det[q++].false_alarm;
        n.fa_units += fa ? 1 : 0;
      } else {
        for (const sim::core::DwellReturn& dr : ret.used_dwells()) {
          bool fa = false;
          for (std::size_t x = 0; x < dr.det.size(); ++x) fa = fa || side.det[q++].false_alarm;
          n.fa_units += fa ? 1 : 0;
        }
      }
    }
  }
  return n;
}

}  // namespace

TEST_CASE("CH02 2.2.2 no allocation in steady-state look processing (BLAIR-OR, NCI, FA ON)", "[radar][alloc]") {
  const Arm quiet[4] = {{"BLAIR-OR", Combine::BLAIR_OR, FalseAlarmVariant::OFF, 1e-6},
                        {"NCI", Combine::NCI, FalseAlarmVariant::OFF, 1e-6},
                        {"BLAIR-OR FA ON, Pfa 1e-6", Combine::BLAIR_OR, FalseAlarmVariant::ON, 1e-6},
                        {"NCI FA ON, Pfa 1e-6", Combine::NCI, FalseAlarmVariant::ON, 1e-6}};
  for (const Arm& a : quiet) {
    INFO(a.name);
    CHECK(steady_allocations(a, 30).allocations == 0);
  }
  // The calibrated monopulse conversion (BLAIR-CAL) allocates nothing either.
  const Arm cal[2] = {{"BLAIR-OR FA ON, BLAIR-CAL", Combine::BLAIR_OR, FalseAlarmVariant::ON, 1e-6,
                       MonopulseVariant::BLAIR_CAL},
                      {"NCI BLAIR-CAL", Combine::NCI, FalseAlarmVariant::OFF, 1e-6, MonopulseVariant::BLAIR_CAL}};
  for (const Arm& a : cal) {
    INFO(a.name);
    CHECK(steady_allocations(a, 30).allocations == 0);
  }
  // With false alarms the sensor itself still allocates nothing. The only allocation left is the index array that
  // rng::Stream::choose_sorted (CH03 3.5.3, unit base) makes on each call with N > 0: at most one per decision unit
  // with false alarms. Pfa 1e-2 is the upper end of the
  // P_fa domain (CH06 6.7, CH03 3.10.4).
  const Arm noisy[2] = {{"BLAIR-OR FA ON, Pfa 1e-2", Combine::BLAIR_OR, FalseAlarmVariant::ON, 1e-2},
                        {"NCI FA ON, Pfa 1e-2", Combine::NCI, FalseAlarmVariant::ON, 1e-2}};
  for (const Arm& a : noisy) {
    INFO(a.name);
    const Count n = steady_allocations(a, 150);
    CHECK(n.fa_units > 10);
    CHECK(n.allocations <= n.fa_units);
  }
}

TEST_CASE("The allocation counter sees allocations", "[radar][alloc]") {
  const long long a0 = g_allocs.load();
  std::vector<int>* v = new std::vector<int>(100);
  const long long a1 = g_allocs.load();
  delete v;
  CHECK(a1 - a0 >= 2);
}
