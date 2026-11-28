// SPDX-License-Identifier: MIT
// The occupancy area of 13.2.9 on the render side: closed bins from the OCC store, open bins from the snapshot, missed
// bins, pixel columns on an absolute grid, the read-out copy; and the 13.5.2 series decimation.
#include <catch2/catch_test_macros.hpp>

#include "gui/panels/resources/occ_series.hpp"
#include "gui/panels/resources/resources_model.hpp"
#include "unit/gui_resources/scene.hpp"

namespace {

using namespace sim::gui::resources;
using sim::Time;
using sim::app::OccBinValues;

OccBinValues bin(std::int64_t j, Time track, Time search, Time idle) {
  OccBinValues b;
  b.j = j;
  b.o[0] = track;
  b.o[3] = search;
  b.o[sim::app::kOccIdle] = idle;
  return b;
}

sim::gui::OccBin open_bin(std::int64_t j, Time track, Time idle) {
  sim::gui::OccBin b;
  b.j = j;
  b.o.track_us = track;
  b.o.idle_us = idle;
  return b;
}

}  // namespace

TEST_CASE("Closed bins from the OCC store; a gap in bin numbers is a missed bin", "[occ_series]") {
  res_test::Scene s(10'000'000, 1'000'000);
  s.occ_row(bin(0, 600'000, 100'000, 300'000));
  s.occ_row(bin(1, 500'000, 0, 500'000));
  s.occ_row(bin(3, 250'000, 250'000, 500'000));   // bin 2 never arrived (ring overflow, 13.3b.6)
  OccHistory h;
  REQUIRE(h.ingest(s.stores[sim::gui::Ring::OCC]));
  CHECK_FALSE(h.ingest(s.stores[sim::gui::Ring::OCC]));   // nothing new
  REQUIRE(h.closed().size() == 3);
  const std::vector<sim::gui::OccBin> open{open_bin(4, 200'000, 300'000)};
  const OccFrame f = occ_frame(h.closed(), open, 1'000'000, 10'000'000, std::numeric_limits<Time>::max(), 0,
                               10'000'000, 1000.0);
  CHECK(f.n_bins == 4);
  CHECK(f.n_missed == 1);
  REQUIRE(f.columns.size() == 5);   // bins 0 .. 4, one column each at 100 px per bin
  CHECK(f.columns[2].n_missed == 1);
  CHECK(f.columns[2].width_us == 0);
  CHECK(f.columns[0].fraction(0) == 0.6);
  CHECK(f.columns[0].fraction(3) == 0.1);
  CHECK(f.columns[4].open);
  CHECK(f.columns[4].width_us == 500'000);   // an open bin is cut at t_c
  CHECK(f.columns[4].t1 == 4'500'000);   // drawn up to t_c, not to the bin's end
  CHECK_FALSE(f.columns[3].open);
  // the read-out copy: one header line and one line per bin of exact integers
  const std::string copy = occ_copy_text(h.closed(), open, f.columns[0]);
  CHECK(copy ==
        "j\tocc_track_us\tocc_init_us\tocc_confirm_us\tocc_search_us\tocc_sw_us\tocc_stop_decision_us\t"
        "occ_reserved_us\tocc_idle_us\n0\t600000\t0\t0\t100000\t0\t0\t0\t300000");
  CHECK(occ_copy_text(h.closed(), open, f.columns[4]).ends_with("\n4\t200000\t0\t0\t0\t0\t0\t0\t300000"));
}

TEST_CASE("Bins narrower than a pixel merge on an absolute grid; replay shows the bins before t_disp",
          "[occ_series]") {
  std::vector<OccBinValues> closed;
  for (std::int64_t j = 0; j < 100; ++j) closed.push_back(bin(j, 50'000, 0, 50'000));
  const OccFrame f = occ_frame(closed, {}, 100'000, 10'000'000, std::numeric_limits<Time>::max(), 0, 10'000'000, 10.0);
  REQUIRE(f.columns.size() == 10);
  CHECK(f.columns[0].j0 == 0);
  CHECK(f.columns[0].j1 == 9);
  CHECK(f.columns[0].o[0] == 500'000);
  CHECK(f.columns[0].width_us == 1'000'000);
  CHECK(f.columns[0].fraction(0) == 0.5);
  // the view moved by 0.35 s: the groups stay at multiples of 10 bins
  const OccFrame g = occ_frame(closed, {}, 100'000, 10'000'000, std::numeric_limits<Time>::max(), 350'000,
                               10'350'000, 10.0);
  REQUIRE_FALSE(g.columns.empty());
  CHECK(g.columns[0].j0 == 0);
  CHECK(g.columns[1].j0 == 10);
  // replay at t_disp = 2.5 s: bins starting before it
  const OccFrame r = occ_frame(closed, {}, 100'000, 10'000'000, 2'500'000, 0, 10'000'000, 1000.0);
  CHECK(r.n_bins == 25);
  CHECK(r.columns.size() == 25);
  CHECK(r.n_missed == 0);
}

TEST_CASE("Live run: the bins the render side draws are the tap's bins; open bins follow t_last", "[occ_series]") {
  res_test::DemoRun run(res_test::DemoRun::Options{});
  run.advance(3'456'789);
  OccHistory h;
  h.ingest(run.scene.stores[sim::gui::Ring::OCC]);
  REQUIRE(h.closed().size() == 3);   // bins 0, 1, 2 closed at t_last = 3.456789 s
  REQUIRE(run.scene.occ_open.size() == 1);
  CHECK(run.scene.occ_open[0].j == 3);
  const OccFrame f = occ_frame(h.closed(), run.scene.occ_open, 1'000'000, 10'000'000,
                               std::numeric_limits<Time>::max(), 0, 10'000'000, 800.0);
  REQUIRE(f.columns.size() == 4);
  CHECK(f.columns[3].open);
  CHECK(f.columns[3].width_us == 456'789);
  CHECK(f.columns[3].t1 == 3'456'789);
  for (std::size_t c = 0; c < 3; ++c) CHECK(f.columns[c].width_us == 1'000'000);
  CHECK(f.n_missed == 0);
}

TEST_CASE("13.5.2 decimation: first, min, max, last per pixel column, or min and max", "[occ_series]") {
  std::vector<std::pair<Time, double>> pts;
  for (Time t = 0; t < 1000; ++t) pts.emplace_back(t, static_cast<double>((t * 37) % 101));
  const auto d2 = decimate_series(pts, 0, 1000, 10.0, 2);
  CHECK(d2.size() <= 40);
  CHECK(d2.front() == pts.front());
  CHECK(d2.back() == pts.back());
  for (std::size_t i = 1; i < d2.size(); ++i) CHECK(d2[i - 1].first < d2[i].first);
  const auto d1 = decimate_series(pts, 0, 1000, 10.0, 1);
  CHECK(d1.size() <= 20);
  double mx = 0.0;
  for (const auto& p : d1) mx = std::max(mx, p.second);
  CHECK(mx == 100.0);   // extremes kept
  const auto few = decimate_series(std::span(pts).first(5), 0, 1000, 1000.0, 2);
  CHECK(few.size() == 5);   // fewer points than pixels: all kept
  CHECK(decimate_series({}, 0, 10, 10.0, 2).empty());
}
