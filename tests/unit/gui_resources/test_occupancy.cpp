// SPDX-License-Identifier: MIT
// TV-GUI-002 (CH13 13.8) and the 13.2.9 bin protocol of src/app/occupancy.hpp: insert at rows, close at
// instant-boundary publications only, open bins with the running look in the copies, close_all at the run end.
#include <array>
#include <numeric>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "app/occupancy.hpp"
#include "unit/gui_resources/scene.hpp"

namespace {

using sim::Time;
using sim::app::kOccIdle;
using sim::app::occ_index;
using sim::app::OccBinValues;
using sim::app::OccKind;
using sim::app::OccRunningLook;
using sim::app::OccupancyBins;

Time v(const OccBinValues& b, OccKind k) { return b.o[occ_index(k)]; }

// The bars of TV-GUI-001/002: TRACK [0, 2000), SEARCH [2000, 3000), TRACK [5000, 8000), stop DECISION [8000, 23000),
// INIT [23000, 24000) us, t_sw = 0.
void insert_tv_bars(OccupancyBins& b) {
  b.insert_look(OccKind::TRACK, 0, 2000);
  b.insert_look(OccKind::SEARCH, 2000, 3000);
  b.insert_look(OccKind::TRACK, 5000, 8000);
  b.insert_stop(8000, 23000);
  b.insert_look(OccKind::INIT, 23000, 24000);
}

void check_bin(const OccBinValues& b, std::int64_t j, Time track, Time init, Time search, Time stop, Time idle) {
  INFO("bin " << j);
  CHECK(b.j == j);
  CHECK(v(b, OccKind::TRACK) == track);
  CHECK(v(b, OccKind::INIT) == init);
  CHECK(v(b, OccKind::CONFIRM) == 0);
  CHECK(v(b, OccKind::SEARCH) == search);
  CHECK(v(b, OccKind::SW) == 0);
  CHECK(v(b, OccKind::STOP_DECISION) == stop);
  CHECK(v(b, OccKind::RESERVED) == 0);
  CHECK(b.o[kOccIdle] == idle);
}

std::array<Time, sim::app::kOccValueCount> totals(const std::vector<OccBinValues>& bins) {
  std::array<Time, sim::app::kOccValueCount> t{};
  for (const OccBinValues& b : bins) {
    for (std::size_t k = 0; k < sim::app::kOccValueCount; ++k) t[k] += b.o[k];
  }
  return t;
}

}  // namespace

TEST_CASE("TV-GUI-002 T_end = 30 000 us, Delta_u = 10 000 us: three closed bins and the totals", "[TV-GUI-002]") {
  OccupancyBins b(10'000, 30'000, 0);
  insert_tv_bars(b);
  std::vector<OccBinValues> out;
  REQUIRE(b.close_all(30'000, std::nullopt, out) == 3);
  REQUIRE(out.size() == 3);
  check_bin(out[0], 0, 5000, 0, 1000, 2000, 2000);
  check_bin(out[1], 1, 0, 0, 0, 10000, 0);
  check_bin(out[2], 2, 0, 1000, 0, 3000, 6000);
  const std::array<Time, sim::app::kOccValueCount> t = totals(out);
  CHECK(t[occ_index(OccKind::TRACK)] == 5000);
  CHECK(t[occ_index(OccKind::INIT)] == 1000);
  CHECK(t[occ_index(OccKind::SEARCH)] == 1000);
  CHECK(t[occ_index(OccKind::STOP_DECISION)] == 15000);
  CHECK(t[kOccIdle] == 8000);
  CHECK(std::accumulate(t.begin(), t.end(), Time{0}) == 30'000);   // = T_end (CH08 EQ-08-038)
  for (const OccBinValues& x : out) CHECK(x.width_us() == 10'000);
}

TEST_CASE("TV-GUI-002 T_end = 25 000 us: the last bin is cut and idle uses |B_j|, not Delta_u", "[TV-GUI-002]") {
  OccupancyBins b(10'000, 25'000, 0);
  insert_tv_bars(b);
  std::vector<OccBinValues> out;
  REQUIRE(b.close_all(25'000, std::nullopt, out) == 3);
  check_bin(out[0], 0, 5000, 0, 1000, 2000, 2000);
  check_bin(out[1], 1, 0, 0, 0, 10000, 0);
  check_bin(out[2], 2, 0, 1000, 0, 3000, 1000);
  CHECK(out[2].width_us() == 5000);
  const std::array<Time, sim::app::kOccValueCount> t = totals(out);
  CHECK(t[kOccIdle] == 3000);
  CHECK(std::accumulate(t.begin(), t.end(), Time{0}) == 25'000);
  // The rule the TV rejects: idle = Delta_u - sum gives 6000 in the last bin and 8000 in total, so the sum is not T_end.
  const Time wrong_last = 10'000 - (v(out[2], OccKind::INIT) + v(out[2], OccKind::STOP_DECISION));
  CHECK(wrong_last == 6000);
  CHECK(t[kOccIdle] - out[2].o[kOccIdle] + wrong_last == 8000);
}

TEST_CASE("TV-GUI-002 through the tap protocol: rows, running looks, open bins and closes give the same bins",
          "[TV-GUI-002]") {
  OccupancyBins b(10'000, 30'000, 0);
  std::vector<OccBinValues> closed, open;
  auto publish = [&](Time t, std::optional<OccRunningLook> run) {
    b.close_ready(t, run, closed);
    b.open_bins(t, run, open);
  };
  publish(0, OccRunningLook{OccKind::TRACK, 0});            // TRACK look starts at 0
  REQUIRE(open.size() == 1);
  CHECK(open[0].width_us() == 0);
  publish(1500, OccRunningLook{OccKind::TRACK, 0});         // a periodic snapshot inside the look
  REQUIRE(open.size() == 1);
  CHECK(v(open[0], OccKind::TRACK) == 1500);                // the running part is in the copy only
  b.insert_look(OccKind::TRACK, 0, 2000);                   // its looks.csv row at LOOK_END
  publish(2000, OccRunningLook{OccKind::SEARCH, 2000});
  CHECK(v(open[0], OccKind::TRACK) == 2000);
  CHECK(open[0].width_us() == 2000);
  b.insert_look(OccKind::SEARCH, 2000, 3000);
  publish(3000, std::nullopt);
  CHECK(v(open[0], OccKind::SEARCH) == 1000);
  CHECK(open[0].o[kOccIdle] == 0);
  publish(5000, OccRunningLook{OccKind::TRACK, 5000});
  CHECK(open[0].o[kOccIdle] == 2000);
  publish(6500, OccRunningLook{OccKind::TRACK, 5000});
  CHECK(v(open[0], OccKind::TRACK) == 3500);
  b.insert_look(OccKind::TRACK, 5000, 8000);
  b.insert_stop(8000, 23000);                               // STOP_START at 8000 with i1 = 23000
  publish(8000, std::nullopt);
  REQUIRE(open.size() == 1);
  CHECK(v(open[0], OccKind::STOP_DECISION) == 0);           // B_0 ends at t_c = 8000: the stop's future is cut off
  CHECK(open[0].width_us() == 8000);
  publish(12'000, std::nullopt);                            // bin 0 closes: t_last >= 10 000, no running look
  REQUIRE(closed.size() == 1);
  check_bin(closed[0], 0, 5000, 0, 1000, 2000, 2000);
  REQUIRE(open.size() == 1);
  CHECK(open[0].j == 1);
  CHECK(v(open[0], OccKind::STOP_DECISION) == 2000);
  publish(23'000, OccRunningLook{OccKind::INIT, 23'000});   // bin 1 closes; the INIT look starts in bin 2
  REQUIRE(closed.size() == 2);
  check_bin(closed[1], 1, 0, 0, 0, 10000, 0);
  b.insert_look(OccKind::INIT, 23'000, 24'000);
  publish(24'000, std::nullopt);
  CHECK(v(open[0], OccKind::INIT) == 1000);
  CHECK(open[0].width_us() == 4000);
  REQUIRE(b.close_all(30'000, std::nullopt, closed) == 1);   // END after SCENARIO_END: t_c = T_end
  check_bin(closed[2], 2, 0, 1000, 0, 3000, 6000);
  CHECK(b.late_us() == 0);
  CHECK(b.finished());
}

TEST_CASE("13.2.9 close rule: a running look keeps its bins open; closed bins never change", "[occupancy]") {
  OccupancyBins b(10'000, 50'000, 0);
  std::vector<OccBinValues> closed, open;
  REQUIRE(b.close_ready(10'500, OccRunningLook{OccKind::TRACK, 9000}, closed) == 0);
  b.open_bins(10'500, OccRunningLook{OccKind::TRACK, 9000}, open);
  REQUIRE(open.size() == 2);
  CHECK(v(open[0], OccKind::TRACK) == 1000);
  CHECK(v(open[1], OccKind::TRACK) == 500);
  CHECK(open[1].width_us() == 500);
  b.insert_look(OccKind::TRACK, 9000, 11'000);
  REQUIRE(b.close_ready(11'000, std::nullopt, closed) == 1);
  CHECK(v(closed[0], OccKind::TRACK) == 1000);
  CHECK(closed[0].o[kOccIdle] == 9000);
  b.insert(OccKind::SEARCH, 9500, 10'500);   // reaches into the closed bin 0: only the open part counts
  CHECK(b.late_us() == 500);
  b.open_bins(11'000, std::nullopt, open);
  REQUIRE(open.size() == 1);
  CHECK(v(open[0], OccKind::SEARCH) == 500);
  CHECK(v(open[0], OccKind::TRACK) == 1000);
}

TEST_CASE("13.2.9: a STEP publication after LOOK_END must not close bins (the row comes later)", "[occupancy]") {
  // The look [9000, 11000) has ended at 11000; a STEP_EVENT stop publishes before its looks.csv row has arrived.
  OccupancyBins wrong(10'000, 50'000, 0);
  std::vector<OccBinValues> closed;
  wrong.close_ready(11'000, std::nullopt, closed);   // what closing at STEP would do
  wrong.insert_look(OccKind::TRACK, 9000, 11'000);
  REQUIRE(closed.size() == 1);
  CHECK(v(closed[0], OccKind::TRACK) == 0);          // bin 0 closed without the look's 1000 us
  CHECK(wrong.late_us() == 1000);
  // The protocol: at STEP only open_bins; the INSTANT publication after the row closes bin 0 complete.
  OccupancyBins right(10'000, 50'000, 0);
  std::vector<OccBinValues> open;
  closed.clear();
  right.open_bins(11'000, std::nullopt, open);
  right.insert_look(OccKind::TRACK, 9000, 11'000);
  right.close_ready(11'000, std::nullopt, closed);
  REQUIRE(closed.size() == 1);
  CHECK(v(closed[0], OccKind::TRACK) == 1000);
  CHECK(right.late_us() == 0);
}

TEST_CASE("13.2.9 t_sw: the first t_sw of a look goes to sw, also for the running look", "[occupancy]") {
  OccupancyBins b(1000, 10'000, 300);
  std::vector<OccBinValues> open, closed;
  b.open_bins(200, OccRunningLook{OccKind::SEARCH, 0}, open);
  REQUIRE(open.size() == 1);
  CHECK(v(open[0], OccKind::SW) == 200);
  CHECK(v(open[0], OccKind::SEARCH) == 0);
  b.open_bins(900, OccRunningLook{OccKind::SEARCH, 0}, open);
  CHECK(v(open[0], OccKind::SW) == 300);
  CHECK(v(open[0], OccKind::SEARCH) == 600);
  b.insert_look(OccKind::SEARCH, 0, 1300);
  b.close_ready(1300, std::nullopt, closed);
  REQUIRE(closed.size() == 1);
  CHECK(v(closed[0], OccKind::SW) == 300);
  CHECK(v(closed[0], OccKind::SEARCH) == 700);
  CHECK(closed[0].o[kOccIdle] == 0);
}

TEST_CASE("13.2.9 Stop: close_all cuts at t_last and inserts the running look up to t_c", "[occupancy]") {
  OccupancyBins b(10'000, 60'000, 0);
  b.insert_stop(8000, 10'500);
  b.insert_block(12'000, 30'000);   // a block that goes on past the stop time is cut at t_c
  std::vector<OccBinValues> out;
  REQUIRE(b.close_all(12'500, OccRunningLook{OccKind::CONFIRM, 11'000}, out) == 2);
  CHECK(v(out[0], OccKind::STOP_DECISION) == 2000);
  CHECK(out[0].o[kOccIdle] == 8000);
  CHECK(out[1].width_us() == 2500);
  CHECK(v(out[1], OccKind::STOP_DECISION) == 500);
  CHECK(v(out[1], OccKind::CONFIRM) == 1500);
  CHECK(v(out[1], OccKind::RESERVED) == 500);
  CHECK(out[1].o[kOccIdle] == 0);
  b.insert_look(OccKind::TRACK, 0, 10);   // after the end: nothing changes
  REQUIRE(b.close_all(60'000, std::nullopt, out) == 0);
  // Stop before the first instant (t_last = -1): no bin at all.
  OccupancyBins c(10'000, 60'000, 0);
  REQUIRE(c.close_all(-1, std::nullopt, out) == 0);
}

TEST_CASE("CSV tokens of the inserted rows", "[occupancy]") {
  CHECK(sim::app::occ_look_kind_of_token("TRACK") == OccKind::TRACK);
  CHECK(sim::app::occ_look_kind_of_token("INIT") == OccKind::INIT);
  CHECK(sim::app::occ_look_kind_of_token("CONFIRM") == OccKind::CONFIRM);
  CHECK(sim::app::occ_look_kind_of_token("SEARCH") == OccKind::SEARCH);
  CHECK_FALSE(sim::app::occ_look_kind_of_token("DONE"));
  CHECK(sim::app::occ_decision_stop_token("DECISION"));
  CHECK_FALSE(sim::app::occ_decision_stop_token("RESERVED"));
  CHECK(sim::app::occ_kind_of(sim::plugin::JobKind::CONFIRM) == OccKind::CONFIRM);
}

TEST_CASE("TV-GUI-002 property on a whole run: bin sums equal the EQ-08-038 totals in integer us", "[TV-GUI-002]") {
  for (const Time t_sw : {Time{0}, Time{500}}) {
    for (const Time bin : {Time{1'000'000}, Time{300'000}}) {
      INFO("t_sw " << t_sw << " bin " << bin);
      res_test::DemoRun::Options o;
      o.t_sw_us = t_sw;
      o.bin_us = bin;
      res_test::DemoRun run(o);
      for (Time t = 250'000; t < o.t_end_us; t += 333'333) run.advance(t);
      run.advance(o.t_end_us);
      const std::vector<OccBinValues>& bins = run.closed_bins;
      REQUIRE(bins.size() == static_cast<std::size_t>((o.t_end_us + bin - 1) / bin));
      for (std::size_t j = 0; j < bins.size(); ++j) CHECK(bins[j].j == static_cast<std::int64_t>(j));
      const std::array<Time, sim::app::kOccValueCount> t = totals(bins);
      Time busy = 0;
      for (std::size_t k = 0; k < sim::app::kOccKindCount; ++k) {
        CHECK(t[k] == run.interval_sums[k]);
        busy += run.interval_sums[k];
      }
      CHECK(t[kOccIdle] == o.t_end_us - busy);
      if (t_sw > 0) CHECK(t[occ_index(OccKind::SW)] > 0);
      // The same rows inserted at once and closed at the end (the replay) give the same bins.
      OccupancyBins replay(bin, o.t_end_us, t_sw);
      for (std::size_t i = 0; i < run.scene.stores[sim::gui::Ring::LOOK].size(); ++i) {
        const sim::gui::Cell* r = run.scene.stores[sim::gui::Ring::LOOK].row(i);
        if (sim::gui::cell_empty(r[11])) continue;   // not executed
        const std::string_view kind = run.scene.stores.strings.text(r[2]);
        replay.insert_look(*sim::app::occ_look_kind_of_token(kind), sim::gui::cell_as_int(r[11]),
                           sim::gui::cell_as_int(r[12]));
      }
      for (std::size_t i = 0; i < run.scene.stores[sim::gui::Ring::EVENT].size(); ++i) {
        const sim::gui::Cell* r = run.scene.stores[sim::gui::Ring::EVENT].row(i);
        const std::string_view ev = run.scene.stores.strings.text(r[2]);
        if (ev == "STOP_START") {
          REQUIRE(sim::app::occ_decision_stop_token(run.scene.stores.strings.text(r[9])));
          replay.insert_stop(sim::gui::cell_as_int(r[1]), sim::gui::cell_as_int(r[11]));
        } else if (ev == "BLOCK_START") {
          replay.insert_block(sim::gui::cell_as_int(r[1]), sim::gui::cell_as_int(r[12]));
        }
      }
      std::vector<OccBinValues> again;
      replay.close_all(o.t_end_us, std::nullopt, again);
      CHECK(again == bins);
    }
  }
}
