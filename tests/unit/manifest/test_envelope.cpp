// SPDX-License-Identifier: MIT
// tests/unit/manifest/test_envelope.cpp: the truth envelope (CH12 12.7.1, CH01 REQ-SYS-090): per-axis binary64
// minimum and maximum, the outside tokens on the closed source bounds with K_d2r, the TV-LOG-006 values from the
// TV-LOG-004 truth rows, and the bus tap that feeds it and passes everything on.
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/constants.hpp"
#include "core/records/log_columns.hpp"
#include "log/envelope.hpp"
#include "manifest_test_util.hpp"

namespace {

namespace lg = sim::log;
using sim::core::Cell;

std::array<Cell, 17> truth_row(std::int64_t t, double r, double b, double e) {
  std::array<Cell, 17> c{};
  c[1] = Cell{t};
  c[2] = Cell{std::int64_t{0}};
  for (std::size_t i = 3; i < 12; ++i) c[i] = Cell{0.0};
  c[12] = Cell{r};
  c[13] = Cell{b};
  c[14] = Cell{e};
  c[15] = Cell{true};
  c[16] = Cell{1.0};
  return c;
}

class CountingSink final : public sim::core::IRecordSink {
 public:
  void hash_record(sim::core::StreamId, std::span<const std::byte>) override { ++hashes; }
  void row(sim::core::FileId, const sim::core::RowView&) override { ++rows; }
  void row_part(sim::core::FileId, const sim::core::RowKey&, const sim::core::RowPart&) override { ++parts; }
  void row_close(sim::core::FileId, const sim::core::RowKey&) override { ++closes; }
  void warn(std::string_view, sim::Time, const sim::core::RowView&) override { ++warns; }
  int hashes = 0, rows = 0, parts = 0, closes = 0, warns = 0;
};

}  // namespace

TEST_CASE("Truth envelope: empty is null; min and max per axis", "[manifest][envelope]") {
  lg::TruthEnvelope env;
  CHECK_FALSE(env.value().has_value());
  env.add(60000.0, 0.1, 0.05);
  env.add(59000.0, -0.2, 0.07);
  env.add(61000.0, 0.3, 0.06);
  const auto v = env.value();
  REQUIRE(v.has_value());
  CHECK(env.samples() == 3);
  CHECK(v->range_min_m == 59000.0);
  CHECK(v->range_max_m == 61000.0);
  CHECK(v->bearing_min_rad == -0.2);
  CHECK(v->bearing_max_rad == 0.3);
  CHECK(v->elev_min_rad == 0.05);
  CHECK(v->elev_max_rad == 0.07);
  CHECK(v->outside.empty());
}

TEST_CASE("Truth envelope: outside tokens on closed bounds, degrees through K_d2r, no tolerance", "[manifest][envelope]") {
  constexpr double k = sim::constants::K_D2R;
  const auto outside = [](double r, double b, double e) {
    lg::TruthEnvelope env;
    env.add(60000.0, 0.0, 10.0 * sim::constants::K_D2R);
    env.add(r, b, e);
    return env.value()->outside;
  };
  // The bounds themselves are inside.
  CHECK(outside(20000.0, -60.0 * k, 2.0 * k).empty());
  CHECK(outside(120000.0, 60.0 * k, 80.0 * k).empty());
  // One ulp beyond is outside.
  CHECK(outside(std::nextafter(20000.0, 0.0), 0.0, 0.1) == std::vector<std::string_view>{"RANGE"});
  CHECK(outside(std::nextafter(120000.0, 1e9), 0.0, 0.1) == std::vector<std::string_view>{"RANGE"});
  CHECK(outside(60000.0, 0.0, std::nextafter(2.0 * k, 0.0)) == std::vector<std::string_view>{"ELEV"});
  CHECK(outside(60000.0, std::nextafter(60.0 * k, 9.0), 0.1) == std::vector<std::string_view>{"BEARING"});
  CHECK(outside(60000.0, std::nextafter(-60.0 * k, -9.0), 0.1) == std::vector<std::string_view>{"BEARING"});
  // All three axes: the order is RANGE, ELEV, BEARING.
  CHECK(outside(125000.0, 1.2, 1.5) == std::vector<std::string_view>{"RANGE", "ELEV", "BEARING"});
}

TEST_CASE("Truth envelope: the TV-LOG-006 values from the two TV-LOG-004 truth rows", "[manifest][envelope][TV-LOG-006]") {
  const auto in = mt::tv006_inputs();
  const auto v = in->envelope.value();
  REQUIRE(v.has_value());
  CHECK(v->range_min_m == 60900.32886815965);
  CHECK(v->range_max_m == 60901.559914340454);
  CHECK(v->elev_min_rad == 0.04927976550977994);
  CHECK(v->elev_max_rad == 0.04928076246375795);
  CHECK(v->bearing_min_rad == 0.1650270533282518);
  CHECK(v->bearing_max_rad == 0.16514867741462683);
  CHECK(v->outside.empty());
}

TEST_CASE("EnvelopeTap: truth.csv rows feed the envelope; every call reaches the next sink", "[manifest][envelope]") {
  lg::TruthEnvelope env;
  CountingSink gui;
  lg::EnvelopeTap tap(env, &gui);
  const auto a = truth_row(0, 50000.0, 0.1, 0.2);
  const auto b = truth_row(50000, 40000.0, 0.3, 0.1);
  tap.row(sim::core::file_id::kTruth, sim::core::RowView{"truth.csv", a});
  tap.row(sim::core::file_id::kTruth, sim::core::RowView{"truth.csv", b});
  const std::array<Cell, 17> other{};
  tap.row(sim::core::file_id::kEvents, sim::core::RowView{"events.csv", other});
  tap.warn("W-SAMEBIN", 7, sim::core::RowView{"events.csv", other});
  tap.row_close(sim::core::file_id::kLooks, sim::core::RowKey{});
  CHECK(env.samples() == 2);
  CHECK(env.value()->range_min_m == 40000.0);
  CHECK(env.value()->bearing_max_rad == 0.3);
  CHECK(gui.rows == 3);
  CHECK(gui.warns == 1);
  CHECK(gui.closes == 1);
  // Without a next sink the tap only collects.
  lg::TruthEnvelope alone;
  lg::EnvelopeTap solo(alone);
  solo.row(sim::core::file_id::kTruth, sim::core::RowView{"truth.csv", a});
  CHECK(alone.samples() == 1);
}
