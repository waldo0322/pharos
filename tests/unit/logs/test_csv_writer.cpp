// SPDX-License-Identifier: MIT
// tests/unit/logs/test_csv_writer.cpp. CH12 12.2.1 cell rules and text, the CSV file writer and the log.files values
// (rows, bytes, both SHA-256).
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <string>

#include "core/errors.hpp"
#include "core/serial/number.hpp"
#include "file_lock.hpp"
#include "log/csv_writer.hpp"
#include "logs_test_util.hpp"

namespace rec = sim::core::records;
using sim::core::Cell;
using sim::log::CellFault;
using sim::log::check_cell;
using logs_test::read_file;
using logs_test::sha_hex;

namespace {

constexpr std::string_view kKinds[] = {"TRACK", "SEARCH"};
constexpr rec::ColumnSpec kCols[] = {
    {"run", rec::ColType::INT64, false, {}},     {"job_id", rec::ColType::UINT64, false, {}},
    {"x_m", rec::ColType::FLOAT64, true, {}},    {"ok", rec::ColType::BOOL, false, {}},
    {"tag", rec::ColType::STRING, true, {}},     {"kind", rec::ColType::ENUM, false, kKinds}};
constexpr rec::FileSchema kSchema{99, "sample.csv", "sample", "1.0", 0, kCols, "run,job_id,x_m,ok,tag,kind"};

std::string hex_of(const sim::hash::Sha256Digest& d) { return sim::hash::to_hex(d); }

}  // namespace

TEST_CASE("cell check: types, empty cells, finite reals, string rule, enum set", "[logs][csv]") {
  CHECK(check_cell(kCols[0], Cell{std::int64_t{-3}}) == CellFault::NONE);
  CHECK(check_cell(kCols[0], Cell{std::uint64_t{3}}) == CellFault::TYPE);
  CHECK(check_cell(kCols[0], Cell{}) == CellFault::MISSING);
  CHECK(check_cell(kCols[1], Cell{std::uint64_t{3}}) == CellFault::NONE);
  CHECK(check_cell(kCols[1], Cell{std::int64_t{3}}) == CellFault::TYPE);
  CHECK(check_cell(kCols[2], Cell{}) == CellFault::NONE);
  CHECK(check_cell(kCols[2], Cell{-0.0}) == CellFault::NONE);
  CHECK(check_cell(kCols[2], Cell{std::numeric_limits<double>::quiet_NaN()}) == CellFault::NONFINITE);
  CHECK(check_cell(kCols[2], Cell{std::numeric_limits<double>::infinity()}) == CellFault::NONFINITE);
  CHECK(check_cell(kCols[3], Cell{true}) == CellFault::NONE);
  CHECK(check_cell(kCols[3], Cell{std::int64_t{1}}) == CellFault::TYPE);
  CHECK(check_cell(kCols[4], Cell{std::string_view("MDL-RAD-LOOKCOMB-v1:NCI")}) == CellFault::NONE);
  CHECK(check_cell(kCols[4], Cell{std::string_view("a b")}) == CellFault::TOKEN);
  CHECK(check_cell(kCols[4], Cell{std::string_view("a,b")}) == CellFault::TOKEN);
  CHECK(check_cell(kCols[5], Cell{std::string_view("SEARCH")}) == CellFault::NONE);
  CHECK(check_cell(kCols[5], Cell{std::string_view("INIT")}) == CellFault::ENUM);
}

TEST_CASE("cell check: an empty string is an empty cell (CH12 12.2.1)", "[logs][csv]") {
  // A string column that is not nullable refuses "" as it refuses no value; a nullable one takes both.
  const rec::ColumnSpec class_id{"class_id", rec::ColType::STRING, false, {}};
  CHECK(check_cell(class_id, Cell{std::string_view("")}) == CellFault::MISSING);
  CHECK(check_cell(class_id, Cell{}) == CellFault::MISSING);
  CHECK(check_cell(class_id, Cell{std::string_view("aircraft")}) == CellFault::NONE);
  CHECK(check_cell(kCols[4], Cell{std::string_view("")}) == CellFault::NONE);
  // The real columns of CH12 12.6.1, 12.6.2 and 12.6.4 that may not be missing (nullable flag N).
  for (const auto& [file, col] : {std::pair{sim::core::file_id::kTargets, "class_id"},
                                  std::pair{sim::core::file_id::kTracks, "class_id"},
                                  std::pair{sim::core::file_id::kSummary, "metric"},
                                  std::pair{sim::core::file_id::kSummary, "group"}}) {
    const rec::FileSchema& s = *rec::log_schema(file);
    INFO(s.file << " " << col);
    const std::uint16_t no = rec::find_column(s, col);
    REQUIRE(no != 0);
    CHECK(check_cell(s.columns[no - 1u], Cell{std::string_view("")}) == CellFault::MISSING);
  }
}

TEST_CASE("cell check: the run stops with the CH12 / CH02 class and rule, message <file> <column>", "[logs][csv]") {
  auto stop = [](std::uint16_t col, Cell c) -> sim::core::RunError {
    try {
      sim::log::check_cells(kSchema, col, std::span<const Cell>(&c, 1), 1234);
    } catch (const sim::core::RunAbort& e) {
      return e.error();
    }
    FAIL("no RunAbort");
    return {};
  };
  const auto nan = stop(3, Cell{std::nan("")});
  CHECK(nan.cls == sim::core::ErrorClass::NUM);
  CHECK(nan.rule == "NONFINITE");
  CHECK(nan.message.view() == "sample.csv x_m");
  CHECK(nan.t_us == 1234);
  const auto tok = stop(5, Cell{std::string_view("bad token")});
  CHECK(tok.cls == sim::core::ErrorClass::IO);
  CHECK(tok.rule == "CSV_TOKEN");
  CHECK(tok.message.view() == "sample.csv tag");
  const auto typ = stop(1, Cell{1.5});
  CHECK(typ.cls == sim::core::ErrorClass::RES);
  CHECK(typ.rule == "INTERNAL");
}

TEST_CASE("CSV writer: header, cells, LF rows, log.files values", "[logs][csv]") {
  const auto dir = logs_test::fresh_dir("csv_plain_\ud3c9\ubb38");
  sim::log::CsvFileWriter w(dir, kSchema);
  REQUIRE(w.ok());
  const Cell r1[] = {Cell{std::int64_t{7}}, Cell{std::uint64_t{18446744073709551615ull}}, Cell{-0.0}, Cell{true},
                     Cell{std::string_view("ALG-EDF-v1")}, Cell{std::string_view("TRACK")}};
  const Cell r2[] = {Cell{std::int64_t{7}}, Cell{std::uint64_t{0}}, Cell{}, Cell{false}, Cell{},
                     Cell{std::string_view("SEARCH")}};
  const Cell r3[] = {Cell{std::int64_t{-1}}, Cell{std::uint64_t{1}}, Cell{1e-07}, Cell{false},
                     Cell{std::string_view("")}, Cell{std::string_view("SEARCH")}};
  REQUIRE(w.append(r1));
  REQUIRE(w.append(r2));
  REQUIRE(w.append(r3));
  CHECK(w.rows() == 3);
  sim::log::FileStats st;
  REQUIRE(w.close(st));
  const std::string want = "run,job_id,x_m,ok,tag,kind\n"
                           "7,18446744073709551615,0,1,ALG-EDF-v1,TRACK\n"
                           "7,0,,0,,SEARCH\n"
                           "-1,1,1e-07,0,,SEARCH\n";
  const std::string got = read_file(dir / "sample.csv");
  CHECK(got == want);
  CHECK(st.path == "sample.csv");
  CHECK(st.rows == 3);
  CHECK(st.bytes == want.size());
  CHECK(hex_of(st.sha256) == sha_hex(want));
  CHECK(hex_of(st.sha256_content) == sha_hex(want));
}

TEST_CASE("CSV writer: log.files values for 0, 1 and 60000 rows", "[logs][csv]") {
  for (int rows : {0, 1, 60000}) {
    {
      INFO("rows " << rows);
      const auto dir = logs_test::fresh_dir(std::string("csv_files_plain_") + std::to_string(rows));
      std::string plain = std::string(kSchema.header) + "\n";
      sim::log::CsvFileWriter w(dir, kSchema);
      REQUIRE(w.ok());
      for (std::int64_t i = 0; i < rows; ++i) {
        const double x = std::ldexp(static_cast<double>(i * 2654435761 % 1000003), static_cast<int>(i % 80) - 40);
        const bool has_x = i % 7 != 0;
        const std::string_view tag = i % 5 ? "ALG-EDF-v1:STD" : "";
        const std::string_view kind = i % 2 ? "TRACK" : "SEARCH";
        const Cell r[] = {Cell{i}, Cell{static_cast<std::uint64_t>(i) * 1000003u}, has_x ? Cell{x} : Cell{},
                          Cell{(i % 3) == 0}, Cell{tag}, Cell{kind}};
        REQUIRE(w.append(r));
        std::string xs;
        if (has_x) REQUIRE(sim::serial::append_txt(xs, x));
        plain += std::to_string(i) + "," + std::to_string(static_cast<std::uint64_t>(i) * 1000003u) + "," + xs + "," +
                 ((i % 3) == 0 ? "1" : "0") + "," + std::string(tag) + "," + std::string(kind) + "\n";
      }
      sim::log::FileStats st;
      REQUIRE(w.close(st));
      const std::string disk = read_file(dir / st.path);
      CHECK(st.path == "sample.csv");
      CHECK(st.rows == static_cast<std::uint64_t>(rows));
      CHECK(st.bytes == disk.size());
      CHECK(hex_of(st.sha256) == sha_hex(disk));
      CHECK(hex_of(st.sha256_content) == sha_hex(plain));
      CHECK(disk == plain);
    }
  }
}

TEST_CASE("CSV writer: after a failed write, log.files bytes and sha256 describe the file on disk", "[logs][csv]") {
  // The bytes of a failed write are not counted as bytes on disk.
  const auto dir = logs_test::fresh_dir("csv_write_fail");
  sim::log::CsvFileWriter w(dir, kSchema);
  REQUIRE(w.ok());
  const Cell r[] = {Cell{std::int64_t{7}}, Cell{std::uint64_t{1}}, Cell{1.5}, Cell{true},
                    Cell{std::string_view("ALG-EDF-v1:STD")}, Cell{std::string_view("TRACK")}};
  bool failed = false;
  std::uint64_t appended = 0;
  {
    logs_test::FileLock lock(dir / "sample.csv");
    REQUIRE(lock.held());
    for (int i = 0; i < 100000 && !failed; ++i) {
      failed = !w.append(r);
      if (!failed) ++appended;
    }
  }
  CHECK(failed);                  // the first 64 KiB write met the lock
  sim::log::FileStats st;
  CHECK_FALSE(w.close(st));       // a writer that failed once stays failed
  const std::string disk = read_file(dir / "sample.csv");
  CHECK(st.bytes == disk.size());
  CHECK(hex_of(st.sha256) == sha_hex(disk));
  CHECK(st.rows == appended + 1);   // rows the writer was given, the one whose write failed included
}
