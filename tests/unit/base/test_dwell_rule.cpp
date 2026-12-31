// SPDX-License-Identifier: MIT
// MDL-RAD-DWELL-v1, CH06 EQ-06-092: the length of the dwells of one look (core/dwell_rule.hpp). The limits are the
// closed form c (t_d - tau_e) / 2 - margin, evaluated with 80 decimal digits; the two pairs of neighboring doubles
// around them come from a bisection of the ordered binary64 numbers in Python.
#include "core/dwell_rule.hpp"  // first: the header must be self-contained

#include <cmath>
#include <limits>

#include <catch2/catch_test_macros.hpp>

namespace {

using sim::Time;
using sim::core::DwellRule;
using sim::core::dwell_length_us;

constexpr double kNan = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

// The registry defaults of BY-RANGE.
DwellRule by_range() {
  DwellRule r;
  r.shortest_us = 1000;
  r.longest_us = 2000;
  r.step_us = 500;
  r.margin_m = 5000.0;
  r.tau_e_s = 93.6e-6;
  return r;
}

struct Row {
  double range_m;
  Time length_us;
};

}  // namespace

TEST_CASE("EQ-06-092 length of a dwell with the default settings", "[base][dwell_rule]") {
  const DwellRule rule = by_range();
  CHECK_FALSE(rule.one_length());
  const Row rows[] = {
      {0.0, 1000},        {14'000.0, 1000},   {100'000.0, 1000},  {130'864.9419656, 1000}, {130'865.0, 1000},
      {130'867.0, 1500},  {150'000.0, 1500},  {205'813.0, 1500},  {205'815.0, 2000},       {250'000.0, 2000},
      {280'000.0, 2000},  {285'000.0, 2000},  {400'000.0, 2000},  {1.0e300, 2000},
      {std::numeric_limits<double>::max(), 2000}, {kInf, 2000}, {-kInf, 2000}, {kNan, 2000},
  };
  for (const Row& r : rows) {
    INFO("range " << r.range_m << " m");
    CHECK(dwell_length_us(rule, r.range_m) == r.length_us);
  }
}

TEST_CASE("EQ-06-092 the last range of a length and the next double", "[base][dwell_rule]") {
  const DwellRule rule = by_range();
  // 130,865.9419656 m = c (1000 us - tau_e) / 2 - 5 km and 205,814.0564656 m = c (1500 us - tau_e) / 2 - 5 km
  constexpr double last_1000 = 0x1.ff31f124a8561p+16;   // 130865.94196560002
  constexpr double last_1500 = 0x1.91fb073a43c8cp+17;   // 205814.05646560004
  CHECK(std::fabs(last_1000 - 130'865.941'965'6) < 1.0e-9);
  CHECK(std::fabs(last_1500 - 205'814.056'465'6) < 1.0e-9);
  CHECK(dwell_length_us(rule, last_1000) == 1000);
  CHECK(dwell_length_us(rule, std::nextafter(last_1000, kInf)) == 1500);
  CHECK(dwell_length_us(rule, last_1500) == 1500);
  CHECK(dwell_length_us(rule, std::nextafter(last_1500, kInf)) == 2000);
}

TEST_CASE("EQ-06-092 the steps count from the shortest length and the longest is reachable", "[base][dwell_rule]") {
  DwellRule rule = by_range();
  // At 90 km the echo of a target with the 5 km margin needs 727.372 us: the shortest length is enough, although it
  // is no multiple of the step.
  rule.shortest_us = 900;
  CHECK(dwell_length_us(rule, 90'000.0) == 900);
  // 900 us reach 120,876.319 m, minus 5 km 115,876.319 m; 1400 us 195,824.434 - 5000 m; 1900 us 270,772.548 - 5000 m
  CHECK(dwell_length_us(rule, 115'876.0) == 900);
  CHECK(dwell_length_us(rule, 115'877.0) == 1400);
  CHECK(dwell_length_us(rule, 190'824.0) == 1400);
  CHECK(dwell_length_us(rule, 190'825.0) == 1900);
  CHECK(dwell_length_us(rule, 265'772.0) == 1900);
  CHECK(dwell_length_us(rule, 265'773.0) == 2000);   // 2400 us is above the longest length
  // A step longer than the whole interval leaves the two ends.
  rule = by_range();
  rule.step_us = 1'000'000;
  CHECK(dwell_length_us(rule, 130'865.0) == 1000);
  CHECK(dwell_length_us(rule, 130'867.0) == 2000);
  // Steps of 1 us: 150 km + 5 km need 1127.648 us, 250 km without a margin 1761.420 us.
  rule = by_range();
  rule.step_us = 1;
  CHECK(dwell_length_us(rule, 150'000.0) == 1128);
  rule.margin_m = 0.0;
  CHECK(dwell_length_us(rule, 250'000.0) == 1762);
}

TEST_CASE("EQ-06-092 one length for all ranges", "[base][dwell_rule]") {
  DwellRule rule;   // defaults of the structure: one dwell of 1 ms
  CHECK(rule.one_length());
  for (const double r : {0.0, 100'000.0, 150'000.0, 400'000.0, kInf, kNan}) {
    INFO("range " << r << " m");
    CHECK(dwell_length_us(rule, r) == 1000);
  }
  // BY-RANGE with equal ends is the same rule.
  rule = by_range();
  rule.longest_us = rule.shortest_us = 2500;
  CHECK(rule.one_length());
  CHECK(dwell_length_us(rule, 14'000.0) == 2500);
  CHECK(dwell_length_us(rule, kNan) == 2500);
}
