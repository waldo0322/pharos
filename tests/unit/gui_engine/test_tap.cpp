// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/test_tap.cpp: the GUI tap of CH13 13.1.4 on hand-made rows -- the ring of each file and its
// row selection, the 8-byte cell encoding with the two empty markers, the EVENT ring's level filter with the warning
// classes, the four side tables, the occupancy protocol of 13.2.9 (TV-GUI-002 through the tap) and the increments.
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <bit>
#include <cmath>
#include <limits>
#include <string>

#include "app/gui_tap.hpp"
#include "core/records/log_columns.hpp"
#include "unit/gui_engine/engine_test_util.hpp"

namespace {

namespace gui = sim::gui;
namespace fid = sim::core::file_id;
namespace cols = sim::core::records::cols;
using gtest::Row;
using sim::Time;

gui::GuiParams small(gui::ConsoleLevel level = gui::ConsoleLevel::L2) {
  gui::GuiParams p;
  p.dwell_ring_size = p.dwell_truth_ring_size = p.look_ring_size = p.det_ring_size = 64;
  p.event_ring_size = p.eval_ring_size = p.truth_ring_size = 64;
  p.console_level = level;
  return p;
}

// The cells of the newest row of ring r.
const gui::Cell* newest(const sim::app::GuiTap& tap, gui::Ring r, gui::RingIncrement& scratch) {
  tap.ring(r).copy_increment(tap.ring(r).head() - 1, scratch);
  REQUIRE(scratch.n_rows == 1);
  return scratch.cells.data();
}

std::string text(const sim::app::GuiTap& tap, gui::Cell c) { return std::string(tap.strings().at(c)); }

Row event(std::string_view name, Time t) {
  Row r(fid::kEvents);
  r.set(cols::events::run, std::int64_t{0}).set(cols::events::t_us, t).set(cols::events::event, name);
  r.set(cols::events::source, std::string_view("ENGINE"));
  return r;
}

Row look(sim::JobId job, std::string_view kind, Time start, Time end) {
  Row r(fid::kLooks);
  r.set(cols::looks::run, std::int64_t{0}).set(cols::looks::job_id, std::uint64_t{job}).set(cols::looks::task_kind, kind);
  r.set(cols::looks::job_state, std::string_view("DONE")).set(cols::looks::t_term_us, end);
  r.set(cols::looks::start_us, start).set(cols::looks::end_us, end).set(cols::looks::clamped, false);
  return r;
}

}  // namespace

TEST_CASE("GuiTap: each CSV file goes to its ring, cell by cell in the 13.1.4 encoding", "[gui_engine][tap]") {
  sim::app::GuiTap tap;
  tap.configure(small(), 10'000'000, 0);
  gui::RingIncrement inc;

  SECTION("looks.csv -> LOOK: int64, uint64, enum, bool bits; missing cells keep the marker of the column format") {
    Row r = look(42, "TRACK", 1000, 3000);
    r.set(cols::looks::track_id, std::int64_t{7});
    tap.row(fid::kLooks, r.view());
    const gui::Cell* c = newest(tap, gui::Ring::LOOK, inc);
    CHECK(gui::cell_as_int(c[cols::looks::start_us.no - 1]) == 1000);
    CHECK(c[cols::looks::job_id.no - 1] == 42u);
    CHECK(text(tap, c[cols::looks::task_kind.no - 1]) == "TRACK");
    CHECK(c[cols::looks::clamped.no - 1] == 0u);
    CHECK(c[cols::looks::look_no.no - 1] == gui::kEmptyCell);   // missing int64 column
    const std::string_view types = gui::kRingColumnTypes[gui::ring_index(gui::Ring::LOOK)];
    for (std::size_t i = 0; i < types.size(); ++i) {
      if (i == 0 || i == 1 || i == 2 || i == 3 || i == 5 || i == 11 || i == 12 || i == 13 || i == 19) continue;
      INFO("looks.csv column " << i + 1);
      CHECK(c[i] == gui::empty_cell_for(types[i]));
    }
  }
  SECTION("binary64 bits are kept, NaN becomes the float empty marker") {
    Row r(fid::kTruth);
    r.set(cols::truth::run, std::int64_t{0}).set(cols::truth::t_us, Time{50'000}).set(cols::truth::target_id, std::int64_t{3});
    r.set(cols::truth::p_e_m, -0.0).set(cols::truth::p_n_m, 1.0e-300).set(cols::truth::in_cov, true);
    r.set(cols::truth::rcs_mean_m2, std::numeric_limits<double>::quiet_NaN());
    tap.row(fid::kTruth, r.view());
    const auto& last = tap.truth().at(3);
    CHECK(last[cols::truth::p_e_m.no - 1] == std::bit_cast<gui::Cell>(-0.0));
    CHECK(gui::cell_as_float(last[cols::truth::p_n_m.no - 1]) == 1.0e-300);
    CHECK(last[cols::truth::in_cov.no - 1] == 1u);
    CHECK(last[cols::truth::rcs_mean_m2.no - 1] == gui::kEmptyFloatCell);
    CHECK(last[cols::truth::range_m.no - 1] == gui::kEmptyFloatCell);   // missing float64 column
  }
  SECTION("dwells.csv: the row = 0 row into DWELL (22 columns), every truth row (n_rows >= 1) into DWELL_TRUTH") {
    auto dwell = [](std::int64_t n_rows, std::int64_t row) {
      Row r(fid::kDwells);
      r.set(cols::dwells::run, std::int64_t{0}).set(cols::dwells::start_us, Time{5000}).set(cols::dwells::n_rows, n_rows);
      r.set(cols::dwells::row, row).set(cols::dwells::job_id, std::uint64_t{9});
      if (n_rows > 0) r.set(cols::dwells::truth_target_id, std::int64_t{10 + row});
      return r;
    };
    tap.row(fid::kDwells, dwell(0, 0).view());   // a dwell without truth rows
    tap.row(fid::kDwells, dwell(2, 0).view());   // a dwell with two truth rows
    tap.row(fid::kDwells, dwell(2, 1).view());
    CHECK(tap.ring(gui::Ring::DWELL).head() == 2);
    CHECK(tap.ring(gui::Ring::DWELL_TRUTH).head() == 2);
    tap.ring(gui::Ring::DWELL_TRUTH).copy_increment(0, inc);
    REQUIRE(inc.n_rows == 2);
    CHECK(gui::cell_as_int(inc.cells[cols::dwells::truth_target_id.no - 1]) == 10);
    CHECK(gui::cell_as_int(inc.cells[45 + cols::dwells::truth_target_id.no - 1]) == 11);
  }
  SECTION("detections.csv -> DET, eval_events.csv -> EVAL; updates.csv, tracks.csv, summary.csv have no ring") {
    Row d(fid::kDetections);
    d.set(cols::detections::run, std::int64_t{0}).set(cols::detections::det_id, std::uint64_t{5});
    tap.row(fid::kDetections, d.view());
    Row e(fid::kEvalEvents);
    e.set(cols::eval_events::run, std::int64_t{0}).set(cols::eval_events::t_us, Time{1});
    tap.row(fid::kEvalEvents, e.view());
    tap.row(fid::kUpdates, Row(fid::kUpdates).view());
    tap.row(fid::kTracks, Row(fid::kTracks).view());
    tap.row(fid::kSummary, Row(fid::kSummary).view());
    CHECK(tap.ring(gui::Ring::DET).head() == 1);
    CHECK(tap.ring(gui::Ring::EVAL).head() == 1);
    std::uint64_t total = 0;
    for (std::size_t q = 0; q < gui::kRingCount; ++q) total += tap.ring(static_cast<gui::Ring>(q)).head();
    CHECK(total == 2);
  }
}

TEST_CASE("GuiTap: EVENT ring filter min level <= max(L2, gui.console.level); warnings counted per class",
          "[gui_engine][tap]") {
  for (const gui::ConsoleLevel level : {gui::ConsoleLevel::L1, gui::ConsoleLevel::L2, gui::ConsoleLevel::L3}) {
    INFO("console level " << static_cast<int>(level));
    sim::app::GuiTap tap;
    tap.configure(small(level), 10'000'000, 0);
    tap.row(fid::kEvents, event("TRACK_INIT", 1).view());    // L1
    tap.row(fid::kEvents, event("STOP_END", 2).view());      // L2: kept even at console level L1 (13.1.4)
    tap.row(fid::kEvents, event("JOB_REQUEST", 3).view());   // L3
    Row w = event("WARNING", 4);
    w.set(cols::events::code, std::string_view("W-SAMEBIN"));
    tap.warn("W-SAMEBIN", 4, w.view());                       // an L3 class
    tap.warn("W-SAMEBIN", 5, w.view());
    Row p = event("WARNING", 6);
    p.set(cols::events::code, std::string_view("W-PLG"));
    tap.warn("W-PLG", 6, p.view());                           // an L1 class
    const std::uint64_t want = level == gui::ConsoleLevel::L3 ? 6 : 3;
    CHECK(tap.ring(gui::Ring::EVENT).head() == want);
    CHECK(tap.warning_count("W-SAMEBIN") == 2);
    CHECK(tap.warning_count("W-PLG") == 1);
    std::vector<gui::CounterRow> rows;
    tap.warning_rows(rows);
    REQUIRE(rows.size() == 2);   // CH02 2.4b.2 table order: W-SAMEBIN before W-PLG
    CHECK(tap.strings().at(rows[0].name) == "W-SAMEBIN");
    CHECK(rows[0].value == 2);
    CHECK(tap.strings().at(rows[1].name) == "W-PLG");
  }
}

TEST_CASE("GuiTap: side tables -- last truth per target, ended tracks within the fade, string table",
          "[gui_engine][tap]") {
  gui::GuiParams p = small();
  p.truth_trail_every = 2;
  p.track_ended_fade_us = 5'000'000;
  sim::app::GuiTap tap;
  tap.configure(p, 100'000'000, 0);
  auto truth = [](Time t, std::int64_t id) {
    Row r(fid::kTruth);
    r.set(cols::truth::run, std::int64_t{0}).set(cols::truth::t_us, t).set(cols::truth::target_id, id);
    r.set(cols::truth::p_e_m, static_cast<double>(t)).set(cols::truth::in_cov, true);
    return r;
  };
  for (Time t = 0; t <= 150'000; t += 50'000) {   // grid indices m = 0 .. 3
    tap.row(fid::kTruth, truth(t, 5).view());
    tap.row(fid::kTruth, truth(t, 3).view());
  }
  CHECK(tap.ring(gui::Ring::TRUTH).head() == 4);   // m = 0 and m = 2, two targets
  REQUIRE(tap.truth().size() == 2);
  CHECK(tap.truth().begin()->first == 3);           // TargetId ascending
  CHECK(gui::cell_as_float(tap.truth().at(5)[cols::truth::p_e_m.no - 1]) == 150'000.0);   // every row, unfiltered
  Row end = event("TRUTH_END", 200'000);
  end.set(cols::events::target_id, std::int64_t{3});
  tap.row(fid::kEvents, end.view());
  CHECK(tap.truth().size() == 1);
  Row last = event("TRUTH_END", 200'000);
  last.set(cols::events::target_id, std::int64_t{5});
  tap.row(fid::kEvents, last.view());
  CHECK(tap.truth().empty());

  Row del = event("TRACK_DELETE", 1'000'000);
  del.set(cols::events::track_id, std::int64_t{4}).set(cols::events::reason, std::string_view("INIT_FAIL"));
  tap.row(fid::kEvents, del.view());
  Row exit = event("COVERAGE_EXIT", 2'000'000);
  exit.set(cols::events::track_id, std::int64_t{6}).set(cols::events::reason, std::string_view("FOV_ANGLE"));
  tap.row(fid::kEvents, exit.view());
  std::vector<gui::EndedTrackRow> ended;
  tap.ended_rows(6'000'000, ended);
  REQUIRE(ended.size() == 2);
  CHECK(ended[0].id == 4);
  CHECK(tap.strings().at(ended[0].event) == "TRACK_DELETE");
  CHECK(tap.strings().at(ended[0].reason) == "INIT_FAIL");
  CHECK(tap.strings().at(ended[1].event) == "COVERAGE_EXIT");
  tap.ended_rows(6'500'000, ended);   // 6.5 s - 1 s > 5 s: the first one has faded
  REQUIRE(ended.size() == 1);
  CHECK(ended[0].id == 6);
}

// The ended-track row carries the track's last posterior position (13.2.5 ended-track symbol):
// the newest of its looks.csv rows with posterior columns and its updates.csv rows; NaN without one.
TEST_CASE("GuiTap: ended rows carry the last posterior position of the track", "[gui_engine][tap]") {
  sim::app::GuiTap tap;
  tap.configure(small(), 100'000'000, 0);
  Row a = look(1, "TRACK", 0, 2000);
  a.set(cols::looks::track_id, std::int64_t{7}).set(cols::looks::x_e_m, 1000.0).set(cols::looks::x_n_m, 2000.0);
  a.set(cols::looks::x_u_m, 300.0);
  tap.row(fid::kLooks, a.view());
  Row miss = look(2, "TRACK", 5000, 7000);   // a miss: no posterior columns, the position stays
  miss.set(cols::looks::track_id, std::int64_t{7});
  tap.row(fid::kLooks, miss.view());
  Row upd(fid::kUpdates);                    // an opportunistic update moves it
  upd.set(cols::updates::track_id, std::int64_t{7}).set(cols::updates::x_e_m, 1100.0);
  upd.set(cols::updates::x_n_m, 2100.0).set(cols::updates::x_u_m, 310.0);
  tap.row(fid::kUpdates, upd.view());
  Row del = event("TRACK_DELETE", 1'000'000);
  del.set(cols::events::track_id, std::int64_t{7}).set(cols::events::reason, std::string_view("EXISTENCE"));
  tap.row(fid::kEvents, del.view());
  Row gone = event("TRACK_DELETE", 1'000'000);   // a track that never had a posterior (INIT_FAIL in ACQUIRE)
  gone.set(cols::events::track_id, std::int64_t{8}).set(cols::events::reason, std::string_view("INIT_FAIL"));
  tap.row(fid::kEvents, gone.view());
  std::vector<gui::EndedTrackRow> ended;
  tap.ended_rows(2'000'000, ended);
  REQUIRE(ended.size() == 2);
  CHECK(ended[0].id == 7);
  CHECK(ended[0].p_last == std::array<double, 3>{1100.0, 2100.0, 310.0});
  CHECK(ended[1].id == 8);
  CHECK(std::isnan(ended[1].p_last[0]));
}

// TV-GUI-002 (CH13 13.8) through the tap: the bars of TV-GUI-001 (TRACK [0, 2000), SEARCH [2000, 3000), TRACK [5000,
// 8000), stop DECISION [8000, 23000), INIT [23000, 24000), t_sw = 0) as looks.csv and STOP_START rows, bins closed at
// instant publications and at the END publication (Delta_u = 10 000 us).
TEST_CASE("TV-GUI-002 through the GUI tap: occupancy bins from the rows, closed at instants and at END",
          "[gui_engine][tap][TV-GUI-002]") {
  for (const Time t_end : {Time{30'000}, Time{25'000}}) {
    INFO("T_end " << t_end);
    gui::GuiParams p = small();
    p.util_bin_us = 10'000;
    sim::app::GuiTap tap;
    tap.configure(p, t_end, 0);
    std::vector<gui::OccBin> open;
    auto instant = [&](Time t) { tap.publish_bins(gui::Boundary::INSTANT, t, std::nullopt, false, open); };
    tap.publish_bins(gui::Boundary::START, -1, std::nullopt, false, open);
    CHECK(open.empty());
    tap.row(fid::kLooks, look(1, "TRACK", 0, 2000).view());
    instant(2000);
    tap.row(fid::kLooks, look(2, "SEARCH", 2000, 3000).view());
    instant(3000);
    tap.row(fid::kLooks, look(3, "TRACK", 5000, 8000).view());
    instant(8000);
    Row stop = event("STOP_START", 8000);
    stop.set(cols::events::reason, std::string_view("DECISION")).set(cols::events::i1, std::int64_t{23'000});
    tap.row(fid::kEvents, stop.view());
    instant(12'000);
    REQUIRE(open.size() == 1);   // bin 0 closed at t_last = 12 000; bin 1 open, cut at t_c = 12 000
    CHECK(open[0].j == 1);
    CHECK(open[0].o.stop_decision_us == 2000);
    CHECK(open[0].o.idle_us == 0);
    tap.row(fid::kLooks, look(4, "INIT", 23'000, 24'000).view());
    instant(24'000);
    tap.publish_bins(gui::Boundary::END, 24'000, std::nullopt, false, open);   // SCENARIO_END: close up to T_end
    CHECK(open.empty());
    gui::RingIncrement inc;
    tap.ring(gui::Ring::OCC).copy_increment(0, inc);
    REQUIRE(inc.n_rows == 3);
    const auto bin = [&](std::size_t j) { return gui::occ_from_cells(inc.cells.data() + 9 * j); };
    CHECK(bin(0).j == 0);
    CHECK(bin(0).o.track_us == 5000);
    CHECK(bin(0).o.search_us == 1000);
    CHECK(bin(0).o.stop_decision_us == 2000);
    CHECK(bin(0).o.idle_us == 2000);
    CHECK(bin(1).o.stop_decision_us == 10'000);
    CHECK(bin(1).o.idle_us == 0);
    CHECK(bin(2).o.init_us == 1000);
    CHECK(bin(2).o.stop_decision_us == 3000);
    CHECK(bin(2).o.idle_us == (t_end == 30'000 ? 6000 : 1000));
    Time total = 0;
    for (std::size_t j = 0; j < 3; ++j) {
      const gui::Occupancy o = bin(j).o;
      total += o.track_us + o.init_us + o.confirm_us + o.search_us + o.sw_us + o.stop_decision_us + o.reserved_us +
               o.idle_us;
    }
    CHECK(total == t_end);
  }
}

TEST_CASE("GuiTap: a STEP publication closes no bin; a stopped run closes at t_last",
          "[gui_engine][tap]") {
  gui::GuiParams p = small();
  p.util_bin_us = 10'000;
  sim::app::GuiTap tap;
  tap.configure(p, 100'000, 0);
  std::vector<gui::OccBin> open;
  tap.row(fid::kLooks, look(1, "TRACK", 0, 2000).view());
  tap.publish_bins(gui::Boundary::STEP, 15'000, std::nullopt, false, open);
  CHECK(tap.ring(gui::Ring::OCC).head() == 0);
  CHECK(open.size() == 2);
  // The running look [12 000, ...) enters the open bin copy only; Stop at t_last = 15 000 cuts it there.
  const std::optional<sim::app::OccRunningLook> running = sim::app::OccRunningLook{sim::app::OccKind::SEARCH, 12'000};
  tap.publish_bins(gui::Boundary::INSTANT, 15'000, running, false, open);
  CHECK(tap.ring(gui::Ring::OCC).head() == 1);
  REQUIRE(open.size() == 1);
  CHECK(open[0].o.search_us == 3000);
  tap.publish_bins(gui::Boundary::END, 15'000, running, true, open);
  gui::RingIncrement inc;
  tap.ring(gui::Ring::OCC).copy_increment(1, inc);
  REQUIRE(inc.n_rows == 1);
  const gui::OccBin b = gui::occ_from_cells(inc.cells.data());
  CHECK(b.j == 1);
  CHECK(b.o.search_us == 3000);
  CHECK(b.o.idle_us == 2000);   // B_1 = [10 000, 15 000)
}

TEST_CASE("GuiTap: increments after the acknowledgements; a string larger than the slot area fails the observer",
          "[gui_engine][tap]") {
  sim::app::GuiTap tap;
  tap.configure(small(), 10'000'000, 0);
  for (int i = 0; i < 3; ++i) tap.row(fid::kEvents, event("TRACK_INIT", i).view());
  gui::Snapshot s;
  std::array<std::atomic<std::uint64_t>, gui::kRingCount> ack{};
  std::atomic<std::uint64_t> ack_str{0};
  ack[gui::ring_index(gui::Ring::EVENT)].store(1);
  tap.copy_increments(s, ack, ack_str);
  CHECK(s.rings[gui::ring_index(gui::Ring::EVENT)].first_seq == 2);
  CHECK(s.rings[gui::ring_index(gui::Ring::EVENT)].n_rows == 2);
  CHECK(s.ring_head[gui::ring_index(gui::Ring::EVENT)] == 3);
  CHECK(s.strings.entries.size() == tap.strings().head());
  CHECK(gui::check_snapshot(s) == "header: seq 0");   // structure of the increments is fine; only the header is unset

  const std::string huge(gui::kStringAreaBytes, 'x');
  Row big = event("TRACK_INIT", 10);
  big.set(cols::events::tag, std::string_view(huge));
  tap.row(fid::kEvents, big.view());
  ack_str.store(tap.strings().head() - 1);
  CHECK_THROWS_AS(tap.copy_increments(s, ack, ack_str), std::length_error);

  tap.stop();
  const std::uint64_t head = tap.ring(gui::Ring::EVENT).head();
  tap.row(fid::kEvents, event("TRACK_INIT", 11).view());
  CHECK(tap.ring(gui::Ring::EVENT).head() == head);   // 13.1.3: the stopped tap copies nothing
}
