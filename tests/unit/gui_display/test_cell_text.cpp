// SPDX-License-Identifier: MIT
// Record-store cell decoder (13.1.4, 13.4.4, REQ-GUI-045): the exact copy of every cell format equals the CSV text
// (CH12 12.2.1: integers in decimal, booleans 0 and 1, reals by EQ-12-001, tokens as written, empty cells empty),
// the screen text follows the column's quantity kind, and the column tables agree with the ring formats.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "gui/display/cell_text.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/model/truth_filter.hpp"

using namespace sim::gui;
using namespace sim::gui::display;

namespace {

StringTable table_of(std::initializer_list<std::string_view> items) {
  StringIncrement inc;
  std::uint64_t index = 1;
  for (std::string_view s : items) {
    inc.entries.push_back(StringEntry{index++, static_cast<std::uint32_t>(inc.bytes.size()),
                                      static_cast<std::uint32_t>(s.size())});
    inc.bytes += s;
  }
  StringTable t;
  REQUIRE(t.merge(inc));
  return t;
}

const ColumnInfo& col(Ring r, std::string_view name) {
  const int i = column_index(r, name);
  REQUIRE(i >= 0);
  return ring_columns(r)[static_cast<std::size_t>(i)];
}

}  // namespace

TEST_CASE("Exact copy text of each cell format equals the CSV text", "[gui_display]") {
  const StringTable s = table_of({"TRACK", "DONE"});
  CHECK(cell_exact_text(cell_int(0), 'I', s).text == "0");
  CHECK(cell_exact_text(cell_int(-1), 'I', s).text == "-1");
  CHECK(cell_exact_text(cell_int(4611686018427387903), 'I', s).text == "4611686018427387903");
  CHECK(cell_exact_text(cell_uint(18446744073709551615ull), 'U', s).text == "18446744073709551615");
  CHECK(cell_exact_text(cell_bool(true), 'B', s).text == "1");
  CHECK(cell_exact_text(cell_bool(false), 'B', s).text == "0");
  CHECK(cell_exact_text(cell_string(1), 'S', s).text == "TRACK");
  CHECK(cell_exact_text(cell_string(2), 'S', s).text == "DONE");
  // Empty markers: empty in both forms, never 0 (13.4.4).
  CHECK(cell_exact_text(kEmptyCell, 'I', s).text.empty());
  CHECK(cell_exact_text(kEmptyCell, 'U', s).text.empty());
  CHECK(cell_exact_text(kEmptyCell, 'B', s).text.empty());
  CHECK(cell_exact_text(kEmptyCell, 'S', s).text.empty());
  CHECK(cell_exact_text(kEmptyFloatCell, 'F', s).text.empty());
  CHECK(cell_exact_text(cell_float(std::nan("")), 'F', s).text.empty());
  CHECK(cell_exact_text(kEmptyCell, 'S', s).copyable);
  // A string index that has not arrived: "?" and not copyable (13.3b.6).
  const CellText late = cell_exact_text(cell_string(3), 'S', s);
  CHECK(late.text == "?");
  CHECK(!late.copyable);
}

TEST_CASE("Float cells copy as CH12 EQ-12-001 (TV-LOG-001 rows)", "[gui_display]") {
  const StringTable s;
  struct R {
    std::uint64_t bits;
    const char* csv;
  };
  // A subset of the TV-LOG-001 table (CH12 12.2.2), CSV column.
  constexpr std::array<R, 12> rows{{{0x0000000000000000ull, "0"},
                                    {0x8000000000000000ull, "0"},
                                    {0x3fb999999999999aull, "0.1"},
                                    {0x4059000000000000ull, "100"},
                                    {0x3e7ad7f29abcaf48ull, "1e-07"},
                                    {0x40f86a0000000000ull, "1e+05"},
                                    {0x0000000000000001ull, "5e-324"},
                                    {0x7fefffffffffffffull, "1.7976931348623157e+308"},
                                    {0x3f1a36e2eb1c432dull, "1e-04"},
                                    {0x441ac53a7e04bcdaull, "123456789012345683968"},
                                    {0xbf201f31f46ed246ull, "-0.000123"},
                                    {0x410095cee147ae14ull, "135865.86"}}};
  for (const R& r : rows) {
    INFO(r.csv);
    CHECK(cell_exact_text(Cell{r.bits}, 'F', s).text == r.csv);
  }
}

TEST_CASE("Screen text of cells by column", "[gui_display]") {
  const StringTable s = table_of({"TRACK"});
  CHECK(cell_screen_text(cell_int(123456789), col(Ring::LOOK, "t_term_us"), s) == "123.456789");
  CHECK(cell_screen_text(cell_int(-1500), col(Ring::LOOK, "lateness_us"), s) == "-1.500");
  CHECK(cell_screen_text(cell_float(135865.942), col(Ring::DWELL, "r_hat_m"), s) == "135.866");
  CHECK(cell_screen_text(cell_float(0.5235987755982988), col(Ring::DWELL, "b_hat_rad"), s) == "30.000");
  CHECK(cell_screen_text(cell_float(0.95), col(Ring::LOOK, "p_exist"), s) == "0.9500");
  CHECK(cell_screen_text(cell_float(1000.0), col(Ring::LOOK, "snr_lin"), s) == "30.00");
  CHECK(cell_screen_text(cell_float(400.0), col(Ring::LOOK, "cov_00"), s) == "4.00e+02");
  CHECK(cell_screen_text(cell_string(1), col(Ring::LOOK, "task_kind"), s) == "TRACK");
  CHECK(cell_screen_text(cell_uint(42), col(Ring::LOOK, "job_id"), s) == "42");
  CHECK(cell_screen_text(kEmptyFloatCell, col(Ring::LOOK, "x_e_m"), s).empty());
  CHECK(cell_screen_text(kEmptyCell, col(Ring::LOOK, "t_post_us"), s).empty());
  CHECK(cell_screen_text(cell_bool(true), col(Ring::LOOK, "clamped"), s) == "1");
  // A screen may pick another kind for an event-dependent column.
  CHECK(cell_screen_text(cell_int(2500000), col(Ring::EVENT, "i1"), Quantity::TIME, s) == "2.500000");
  CHECK(cell_screen_text(cell_int(2500000), col(Ring::EVENT, "i1"), s) == "2500000");
}

TEST_CASE("Row read-out and CSV copy of a ring element", "[gui_display]") {
  const StringTable s = table_of({"TRACK_UPDATE", "TRACKER"});
  // events.csv: run t_us event qclass source target_id track_id job_id det_id reason code i1 i2 f1 f2 f3 tag
  std::array<Cell, 17> row{};
  row.fill(kEmptyCell);
  row[0] = cell_int(0);
  row[1] = cell_int(1500000);
  row[2] = cell_string(1);
  row[4] = cell_string(2);
  row[6] = cell_int(7);
  row[13] = cell_float(0.25);
  row[14] = kEmptyFloatCell;
  row[15] = kEmptyFloatCell;
  const std::vector<CellText> t = row_exact_texts(Ring::EVENT, row.data(), s);
  REQUIRE(t.size() == 17);
  CHECK(t[1].text == "1500000");
  CHECK(t[2].text == "TRACK_UPDATE");
  CHECK(t[3].text.empty());
  CHECK(t[13].text == "0.25");
  const CellText csv = row_csv_text(Ring::EVENT, row.data(), s);
  CHECK(csv.copyable);
  CHECK(csv.text == "0,1500000,TRACK_UPDATE,,TRACKER,,7,,,,,,,0.25,,,");
  row[16] = cell_string(9);  // not arrived yet
  CHECK(!row_csv_text(Ring::EVENT, row.data(), s).copyable);
}

TEST_CASE("Ring column tables match the ring formats and the CH12 names", "[gui_display]") {
  CHECK(ring_columns_match_formats());
  for (std::size_t i = 0; i < kRingCount; ++i) {
    const Ring r = static_cast<Ring>(i);
    CHECK(static_cast<int>(ring_columns(r).size()) == kRingColumns[i]);
    // Every name is unique within its ring.
    const auto cols = ring_columns(r);
    for (std::size_t a = 0; a < cols.size(); ++a) CHECK(column_index(r, cols[a].name) == static_cast<int>(a));
  }
  CHECK(column_index(Ring::LOOK, "man3") == 124);
  CHECK(column_index(Ring::LOOK, "cov_00") == 67);
  CHECK(column_index(Ring::LOOK, "cov_55") == 87);
  CHECK(column_index(Ring::LOOK, "mu_0") == 88);
  CHECK(column_index(Ring::DWELL, "row") == 21);
  CHECK(column_index(Ring::DWELL, "truth_target_id") == -1);  // DWELL holds columns 1-22 only
  CHECK(column_index(Ring::DWELL_TRUTH, "truth_merged") == 44);
  CHECK(column_index(Ring::EVENT, "tag") == 16);
  CHECK(column_index(Ring::TRUTH, "rcs_mean_m2") == 16);
  CHECK(column_index(Ring::EVAL, "swap_to") == 16);
  CHECK(column_index(Ring::DET, "truth_n_contrib") == 28);
  CHECK(column_index(Ring::OCC, "occ_idle_us") == 8);
  CHECK(col(Ring::LOOK, "cov_01").unit == "m\xC2\xB2");
  CHECK(col(Ring::LOOK, "cov_03").unit == "m\xC2\xB2/s");
  CHECK(col(Ring::LOOK, "cov_33").unit == "m\xC2\xB2/s\xC2\xB2");
  CHECK(col(Ring::LOOK, "lateness_us").quantity == Quantity::DURATION);
  CHECK(col(Ring::LOOK, "release_us").quantity == Quantity::TIME);
  CHECK(col(Ring::TRUTH, "p_e_m").quantity == Quantity::POSITION);
  CHECK(display_unit(col(Ring::LOOK, "aim_r_m").quantity, col(Ring::LOOK, "aim_r_m").unit) == "km");
}

TEST_CASE("truth_filter: every truth_* column of the CH12 ring tables is a truth column, and the evaluator block of "
          "looks.csv too (13.3.2)", "[gui_display][truth]") {
  for (std::size_t q = 0; q < kRingCount; ++q) {
    const auto r = static_cast<Ring>(q);
    const std::span<const ColumnInfo> cols = ring_columns(r);
    for (std::size_t i = 0; i < cols.size(); ++i) {
      INFO(to_token(r) << " column " << i << " " << cols[i].name);
      if (cols[i].name.starts_with("truth_")) CHECK(truth_column(r, static_cast<int>(i)));
    }
  }
  CHECK(truth_column(Ring::LOOK, column_index(Ring::LOOK, "truth_target_id")));
  CHECK(truth_column(Ring::LOOK, column_index(Ring::LOOK, "man3")));
  CHECK(truth_column(Ring::LOOK, column_index(Ring::LOOK, "nees6")));
  CHECK_FALSE(truth_column(Ring::LOOK, column_index(Ring::LOOK, "x_e_m")));
  CHECK_FALSE(truth_column(Ring::LOOK, column_index(Ring::LOOK, "delete_reason")));
  CHECK_FALSE(truth_column(Ring::DET, column_index(Ring::DET, "assoc")));
  CHECK_FALSE(truth_column(Ring::DWELL, column_index(Ring::DWELL, "start_us")));
  CHECK(truth_column(Ring::DWELL_TRUTH, column_index(Ring::DWELL_TRUTH, "start_us")));
  CHECK_FALSE(truth_column(Ring::LOOK, -1));
  CHECK_FALSE(truth_column(Ring::LOOK, column_index(Ring::LOOK, "dwell_us")));
  CHECK_FALSE(truth_column(Ring::LOOK, 126));
  CHECK(column_shown(Ring::LOOK, 120, true));
  CHECK_FALSE(column_shown(Ring::LOOK, 120, false));
}