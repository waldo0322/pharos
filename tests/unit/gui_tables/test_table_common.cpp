// SPDX-License-Identifier: MIT
// Shared table pieces (CH13 13.3b.7 refresh clock, 13.3b.6 rows by sequence number, 13.4.4 column heads).
#include <catch2/catch_test_macros.hpp>

#include <vector>

#include "gui/panels/tables/table_common.hpp"

using namespace sim::gui;
using namespace sim::gui::tables;

TEST_CASE("refresh clock: strings change at most gui.text_refresh_hz (13.3b.7, REQ-GUI-017)", "[gui_tables]") {
  CHECK(refresh_period_us(4.0) == 250'000);
  CHECK(refresh_period_us(1.0) == 1'000'000);
  CHECK(refresh_period_us(60.0) == 16'667);  // ceil(10^6 / 60): never faster than the limit
  CHECK(refresh_period_us(3.0) == 333'334);
  CHECK(refresh_period_us(0.0) == 250'000);   // outside [1, 60]: the default 4 Hz
  CHECK(refresh_period_us(100.0) == 250'000);

  RefreshClock c;
  CHECK(c.due(0, 4.0));  // never refreshed
  c.mark(1'000'000);
  CHECK_FALSE(c.due(1'000'001, 4.0));
  CHECK_FALSE(c.due(1'249'999, 4.0));
  CHECK(c.due(1'250'000, 4.0));
  CHECK(c.due(999'999, 4.0));  // a clock that went back
  c.reset();
  CHECK(c.due(1'000'001, 4.0));
}

TEST_CASE("rows by sequence number survive gaps and cap drops (13.3b.6)", "[gui_tables]") {
  RecordStore s;
  s.reset(Ring::EVENT, 4);  // cap 4 rows
  std::vector<Cell> row(17, kEmptyCell);
  for (std::uint64_t seq : {1u, 2u, 5u, 6u, 7u, 9u}) {  // 3, 4 and 8 missed
    row[1] = cell_int(static_cast<std::int64_t>(seq) * 10);
    s.append(seq, row.data());
  }
  REQUIRE(s.size() == 4);  // 5, 6, 7, 9 kept
  CHECK_FALSE(find_row(s, 1).has_value());
  CHECK_FALSE(find_row(s, 2).has_value());
  CHECK_FALSE(find_row(s, 8).has_value());
  CHECK_FALSE(find_row(s, 0).has_value());
  REQUIRE(find_row(s, 7).has_value());
  CHECK(cell_as_int(s.row(*find_row(s, 7))[1]) == 70);
  CHECK(*find_row(s, 9) == 3);
  CHECK(first_row_after(s, 0) == 0);
  CHECK(first_row_after(s, 5) == 1);
  CHECK(first_row_after(s, 7) == 3);
  CHECK(first_row_after(s, 8) == 3);
  CHECK(first_row_after(s, 9) == 4);
}

TEST_CASE("ASCII case-insensitive search", "[gui_tables]") {
  CHECK(contains_ascii_nocase("DEADLINE_MISS", "line_m"));
  CHECK(contains_ascii_nocase("W-SAMEBIN", "w-same"));
  CHECK(contains_ascii_nocase("anything", ""));
  CHECK_FALSE(contains_ascii_nocase("CUE", "cues"));
  CHECK_FALSE(contains_ascii_nocase("", "a"));
  CHECK(contains_ascii_nocase("µs \uC2DC\uAC01", "\uC2DC\uAC01"));  // other bytes compare exactly
  CHECK_FALSE(contains_ascii_nocase("ÄB", "äb"));
}

TEST_CASE("column head: unit and display mark (13.4.4, 13.2.8)", "[gui_tables]") {
  CHECK(column_head("TrackId", "", "") == "TrackId");
  CHECK(column_head("Last look start", "s", "") == "Last look start [s]");
  CHECK(column_head("Range", "km", "display") == "Range [km] (display)");
  CHECK(column_head("p_exist", "", "display") == "p_exist (display)");
}
