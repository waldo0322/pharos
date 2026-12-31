// SPDX-License-Identifier: MIT
// 13.5.2 time-series decimation (GuiParams::series_max_points_per_px = 2: first, minimum, maximum, last per pixel column;
// = 1: minimum and maximum), the display-time cut and the nearest point of the hover read-out (13.4.4).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <vector>

#include "gui/panels/detail/decimate.hpp"

using namespace sim::gui::detail;

namespace {

std::deque<Point> series(std::vector<std::pair<sim::Time, double>> v) {
  std::deque<Point> p;
  std::uint64_t seq = 1;
  for (auto [t, y] : v) p.push_back(Point{t, y, seq++, 0, 0});
  return p;
}

// Reference decimation written from the 13.5.2 sentence directly: group the points in [lo, hi] by pixel column,
// keep per column the first, the (earliest) minimum, the (earliest) maximum and the last, plus the nearest point
// outside each edge.
std::vector<std::size_t> reference(const std::deque<Point>& p, double lo, double hi, int n_px, int mode) {
  std::map<int, std::vector<std::size_t>> cols;
  std::vector<std::size_t> out;
  std::size_t before = p.size(), after = p.size();
  for (std::size_t i = 0; i < p.size(); ++i) {
    const double t = static_cast<double>(p[i].t_us);
    if (t < lo) {
      before = i;
      continue;
    }
    if (t > hi) {
      if (after == p.size()) after = i;
      continue;
    }
    int c = static_cast<int>(std::floor((t - lo) * n_px / (hi - lo)));
    c = std::clamp(c, 0, n_px - 1);
    cols[c].push_back(i);
  }
  std::set<std::size_t> keep;
  if (before != p.size()) keep.insert(before);
  if (after != p.size()) keep.insert(after);
  for (auto& [c, idx] : cols) {
    std::size_t mn = idx.front(), mx = idx.front();
    for (std::size_t i : idx) {
      if (p[i].y < p[mn].y) mn = i;
      if (p[i].y > p[mx].y) mx = i;
    }
    keep.insert(mn);
    keep.insert(mx);
    if (mode >= 2) {
      keep.insert(idx.front());
      keep.insert(idx.back());
    }
  }
  out.assign(keep.begin(), keep.end());
  return out;
}

}  // namespace

TEST_CASE("13.5.2 mode 2: first, minimum, maximum, last of each pixel column, in time order", "[gui_detail]") {
  // 40 points over 4 columns of 10 us each; column 1 has its maximum before its minimum.
  std::vector<std::pair<sim::Time, double>> v;
  for (int i = 0; i < 40; ++i) v.emplace_back(i, std::sin(0.7 * i));
  const std::deque<Point> p = series(v);
  std::vector<std::size_t> out;
  decimate(p, p.size(), 0.0, 40.0, 4, 2, out);
  CHECK(out == reference(p, 0.0, 40.0, 4, 2));
  CHECK(std::is_sorted(out.begin(), out.end()));
  // at most 4 per column
  std::map<int, int> per_col;
  for (std::size_t i : out) ++per_col[static_cast<int>(p[i].t_us / 10)];
  for (auto [c, n] : per_col) CHECK(n <= 4);
  // the first and last point of each column survive, and so do the extremes
  for (int c = 0; c < 4; ++c) {
    CHECK(std::find(out.begin(), out.end(), static_cast<std::size_t>(10 * c)) != out.end());
    CHECK(std::find(out.begin(), out.end(), static_cast<std::size_t>(10 * c + 9)) != out.end());
  }
}

TEST_CASE("13.5.2 mode 1: minimum and maximum of each pixel column", "[gui_detail]") {
  std::vector<std::pair<sim::Time, double>> v;
  for (int i = 0; i < 40; ++i) v.emplace_back(i, std::cos(0.37 * i) + 0.01 * i);
  const std::deque<Point> p = series(v);
  std::vector<std::size_t> out;
  decimate(p, p.size(), 0.0, 40.0, 4, 1, out);
  CHECK(out == reference(p, 0.0, 40.0, 4, 1));
  CHECK(out.size() <= 8);
  // ties keep the earliest point: a flat column keeps one point
  const std::deque<Point> flat = series({{0, 1.0}, {1, 1.0}, {2, 1.0}, {3, 1.0}});
  decimate(flat, flat.size(), 0.0, 4.0, 1, 1, out);
  CHECK(out == std::vector<std::size_t>{0});
  decimate(flat, flat.size(), 0.0, 4.0, 1, 2, out);
  CHECK(out == std::vector<std::size_t>{0, 3});
}

TEST_CASE("13.5.2: the points next to the visible range are kept so lines reach the border", "[gui_detail]") {
  std::vector<std::pair<sim::Time, double>> v;
  for (int i = 0; i < 1000; ++i) v.emplace_back(i * 1000, std::sin(0.01 * i));
  const std::deque<Point> p = series(v);
  std::vector<std::size_t> out;
  decimate(p, p.size(), 250'500.0, 750'500.0, 50, 2, out);
  REQUIRE(!out.empty());
  CHECK(out.front() == 250);  // t = 250 000 < 250 500
  CHECK(out.back() == 751);   // t = 751 000 > 750 500
  CHECK(out == reference(p, 250'500.0, 750'500.0, 50, 2));
  CHECK(out.size() <= 50 * 4 + 2);
}

TEST_CASE("13.5.2: random series equal the reference in both modes; decimation never changes values", "[gui_detail]") {
  std::uint64_t s = 12345;
  const auto next = [&s]() {
    s = s * 6364136223846793005ull + 1442695040888963407ull;
    return static_cast<double>(s >> 11) * 0x1.0p-53;
  };
  for (int trial = 0; trial < 50; ++trial) {
    std::vector<std::pair<sim::Time, double>> v;
    sim::Time t = 0;
    const int n = 1 + static_cast<int>(next() * 3000);
    for (int i = 0; i < n; ++i) {
      t += static_cast<sim::Time>(next() * 5000);  // equal times happen (several values of one look)
      v.emplace_back(t, next() * 100.0 - 50.0);
    }
    const std::deque<Point> p = series(v);
    const double lo = next() * static_cast<double>(t) * 0.5;
    const double hi = lo + 1.0 + next() * static_cast<double>(t);
    const int n_px = 1 + static_cast<int>(next() * 800);
    for (int mode : {1, 2}) {
      std::vector<std::size_t> out;
      decimate(p, p.size(), lo, hi, n_px, mode, out);
      INFO("trial " << trial << " mode " << mode);
      CHECK(out == reference(p, lo, hi, n_px, mode));
    }
  }
}

TEST_CASE("decimation input is cut at the display time; empty input gives nothing", "[gui_detail]") {
  const std::deque<Point> p = series({{100, 1.0}, {200, 2.0}, {200, 3.0}, {300, 4.0}});
  CHECK(cut_index(p, 99) == 0);
  CHECK(cut_index(p, 100) == 1);
  CHECK(cut_index(p, 200) == 3);
  CHECK(cut_index(p, 1'000'000) == 4);
  std::vector<std::size_t> out{7};
  decimate(p, 0, 0.0, 1000.0, 10, 2, out);
  CHECK(out.empty());
  decimate(p, cut_index(p, 200), 0.0, 1000.0, 1000, 2, out);
  CHECK(out == std::vector<std::size_t>{0, 1, 2});
  CHECK(!extent(p, 0));
  CHECK(extent(p, 3)->t_first == 100);
  CHECK(extent(p, 3)->t_last == 200);
}

TEST_CASE("13.4.4 hover: the nearest point in pixels within the time window", "[gui_detail]") {
  // 1 s over 1000 px (1 px per ms), y 0 .. 10 over 100 px (10 px per unit)
  const PixelMap map{0.0, 1e6, 0.0, 10.0, 1000.0, 100.0};
  const std::deque<Point> p = series({{100'000, 5.0}, {104'000, 1.0}, {110'000, 5.2}, {400'000, 5.0}});
  // mouse at (103 ms, 5.0): (100 ms, 5) is 3 px away, (104 ms, 1) is ~40 px away
  auto n = nearest_point(p, p.size(), 103'000.0, 5.0, map, 12.0);
  REQUIRE(n);
  CHECK(n->index == 0);
  CHECK(std::abs(n->dist2_px - 9.0) < 1e-9);
  n = nearest_point(p, p.size(), 104'000.0, 1.5, map, 12.0);
  REQUIRE(n);
  CHECK(n->index == 1);
  // nothing within 12 px of the time axis
  CHECK(!nearest_point(p, p.size(), 250'000.0, 5.0, map, 12.0));
  // the cut hides later points
  CHECK(!nearest_point(p, 3, 400'000.0, 5.0, map, 12.0));
  CHECK(nearest_point(p, 4, 400'000.0, 5.0, map, 12.0)->index == 3);
}
