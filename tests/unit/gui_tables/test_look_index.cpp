// SPDX-License-Identifier: MIT
// Per-track index of the LOOK store: "the last own look" of 13.2.8 and "the last DONE row with end_us <= t" of the
// 13.2.15 replay table, one rule for both.
#include <catch2/catch_test_macros.hpp>

#include "gui/panels/tables/look_index.hpp"
#include "unit/gui_tables/table_fixtures.hpp"

using namespace sim::gui;
using namespace sim::gui::tables;

namespace {

double p_exist_of(const Cell* row) { return cell_as_float(row[look_col::kPExist]); }

}  // namespace

TEST_CASE("last DONE row of a track at time t", "[gui_tables][look_index]") {
  tt::Fixture f;
  f.add_look({.track = 1, .start_us = 1'000'000, .end_us = 1'002'000, .p_exist = 0.6});
  f.add_look({.track = 2, .start_us = 1'500'000, .end_us = 1'502'000, .p_exist = 0.7});
  f.add_look({.track = 1, .state = "DISCARDED", .p_exist = 0.1});              // not a look: no end_us
  f.add_look({.track = 1, .start_us = 2'000'000, .end_us = 2'002'000, .p_exist = 0.8});
  f.add_look({.track = 1, .state = "CANCELLED", .start_us = 2'500'000, .end_us = 2'502'000, .p_exist = 0.2});
  f.add_look({.track = 0, .kind = "SEARCH", .start_us = 3'000'000, .end_us = 3'001'000});  // search: no track
  LookIndex ix;
  const RecordStore& looks = f.stores[Ring::LOOK];
  ix.update(looks, f.stores.strings);
  CHECK(ix.indexed_rows() == 3);

  CHECK(ix.last_done(looks, 1, 1'001'999) == nullptr);  // before the first look ended
  REQUIRE(ix.last_done(looks, 1, 1'002'000) != nullptr);
  CHECK(p_exist_of(ix.last_done(looks, 1, 1'002'000)) == 0.6);
  CHECK(p_exist_of(ix.last_done(looks, 1, 2'001'999)) == 0.6);
  CHECK(p_exist_of(ix.last_done(looks, 1, 2'002'000)) == 0.8);
  CHECK(p_exist_of(ix.last_done(looks, 1, 9'000'000)) == 0.8);  // the CANCELLED row is not a look
  CHECK(p_exist_of(ix.last_done(looks, 2, 9'000'000)) == 0.7);
  CHECK(ix.last_done(looks, 3, 9'000'000) == nullptr);
  CHECK(ix.last_done(looks, 0, 9'000'000) == nullptr);

  // Rows that arrive later are added once, on the next update.
  f.add_look({.track = 2, .start_us = 4'000'000, .end_us = 4'002'000, .p_exist = 0.9});
  CHECK(p_exist_of(ix.last_done(looks, 2, 9'000'000)) == 0.7);
  ix.update(looks, f.stores.strings);
  ix.update(looks, f.stores.strings);
  CHECK(ix.indexed_rows() == 4);
  CHECK(p_exist_of(ix.last_done(looks, 2, 9'000'000)) == 0.9);
  CHECK(p_exist_of(ix.last_done(looks, 2, 4'001'999)) == 0.7);  // replay seek back
}

TEST_CASE("rows dropped by the store cap are not found; a new store restarts the index", "[gui_tables][look_index]") {
  StringTable strings;
  StringIncrement inc;
  inc.entries.push_back(StringEntry{1, 0, 4});
  inc.bytes = "DONE";
  REQUIRE(strings.merge(inc));
  RecordStore looks;
  looks.reset(Ring::LOOK, 2);
  std::vector<Cell> row(126, kEmptyCell);
  for (std::size_t i = 0; i < row.size(); ++i) row[i] = empty_cell_for(kRingColumnTypes[ring_index(Ring::LOOK)][i]);
  row[look_col::kJobState] = cell_string(1);
  row[look_col::kTrack] = cell_int(5);
  for (std::uint64_t s = 1; s <= 3; ++s) {
    row[look_col::kEnd] = cell_int(static_cast<std::int64_t>(s) * 1000);
    row[look_col::kPExist] = cell_float(0.1 * static_cast<double>(s));
    looks.append(s, row.data());
    if (s == 1) {
      LookIndex early;
      early.update(looks, strings);
      CHECK(early.indexed_rows() == 1);
    }
  }
  LookIndex ix;
  ix.update(looks, strings);  // rows 2 and 3 kept
  CHECK(ix.last_done(looks, 5, 1500) == nullptr);
  CHECK(p_exist_of(ix.last_done(looks, 5, 2000)) == 0.2);
  looks.append(4, row.data());  // drops row 2
  ix.update(looks, strings);
  CHECK(ix.last_done(looks, 5, 2500) == nullptr);  // row 2 left the store
  CHECK(ix.last_done(looks, 5, 3500) != nullptr);

  // A new run: the store is reset and refilled with fewer rows.
  looks.reset(Ring::LOOK, 2);
  row[look_col::kEnd] = cell_int(700);
  row[look_col::kPExist] = cell_float(0.55);
  looks.append(1, row.data());
  ix.update(looks, strings);
  CHECK(ix.indexed_rows() == 1);
  CHECK(p_exist_of(ix.last_done(looks, 5, 1'000'000)) == 0.55);

  // The next run already has more rows when the table shows it.
  looks.reset(Ring::LOOK, 0);
  for (std::uint64_t s = 1; s <= 3; ++s) {
    row[look_col::kTrack] = cell_int(static_cast<std::int64_t>(s) + 5);
    looks.append(s, row.data());
  }
  ix.update(looks, strings);
  CHECK(ix.indexed_rows() == 3);
  CHECK(ix.last_done(looks, 5, 1'000'000) == nullptr);
  REQUIRE(ix.last_done(looks, 6, 1'000'000) != nullptr);
  CHECK(cell_as_int(ix.last_done(looks, 6, 1'000'000)[look_col::kTrack]) == 6);
}

TEST_CASE("A look waits for its state name until it arrives or the run ends", "[gui_tables][look_index]") {
  tt::Fixture f;
  f.add_look({.track = 1, .state = "DONE", .end_us = 10});
  StringTable strings = f.stores.strings;  // DONE is the only state name so far
  f.add_look({.track = 1, .state = "DISCARDED", .end_us = 20});
  f.add_look({.track = 1, .state = "DONE", .end_us = 30});
  const RecordStore& looks = f.stores[Ring::LOOK];
  LookIndex ix;
  ix.update(looks, {});  // even DONE has yet to arrive
  CHECK(ix.indexed_rows() == 0);
  CHECK(ix.last_done(looks, 1, 30) == nullptr);
  for (int repeat = 0; repeat < 2; ++repeat) {
    ix.update(looks, strings);
    CHECK(ix.indexed_rows() == 1);
    CHECK(ix.last_done(looks, 1, 30) == looks.row(0));
  }
  SECTION("The state name arrives in the next publication") { strings = f.stores.strings; }
  SECTION("The last publication lacks the state name") { strings.close(); }
  for (int repeat = 0; repeat < 2; ++repeat) {
    ix.update(looks, strings);
    CHECK(ix.indexed_rows() == 2);
    CHECK(ix.last_done(looks, 1, 20) == looks.row(0));
    CHECK(ix.last_done(looks, 1, 30) == looks.row(2));
  }
}
