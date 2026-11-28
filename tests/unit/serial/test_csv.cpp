// SPDX-License-Identifier: MIT
// tests/unit/serial/test_csv.cpp: CSV value formatting of CH12 12.2.1. TV-LOG-004 (CH12 12.12.2).
//
// The typed cell values of TV-LOG-004 are data of the reference generator (CH12 12.12.1: "the sample values are
// data of tv_log.py"); tests/unit/serial/data/tv_log_004_cells.txt is that data dumped cell by cell
// (N absent, B0/B1 boolean, I<decimal> int64, F<16 hex digits> binary64 bits, S<text> token). The expected bytes are
// the 13 blocks printed in CH12 12.12.2 (data/tv_log_004/*.csv) and the SHA-256 table under them.
#include <catch2/catch_test_macros.hpp>

#include <charconv>
#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "core/serial/csv.hpp"
#include "serial_test_util.hpp"

using sim::serial::CsvRow;
using serial_test::read_data;
using serial_test::sha_hex;

namespace {

std::vector<std::string_view> split_tabs(std::string_view line) {
  std::vector<std::string_view> out;
  std::size_t start = 0;
  while (true) {
    const auto t = line.find('\t', start);
    out.push_back(line.substr(start, t == std::string_view::npos ? std::string_view::npos : t - start));
    if (t == std::string_view::npos) break;
    start = t + 1;
  }
  return out;
}

// Formats one typed cell; false when the formatter refuses it.
bool add_cell(CsvRow& row, std::string_view cell) {
  const char tag = cell.front();
  const std::string_view body = cell.substr(1);
  switch (tag) {
    case 'N':
      row.add_absent();
      return true;
    case 'B':
      row.add_bool(body == "1");
      return true;
    case 'I': {
      std::int64_t v = 0;
      std::from_chars(body.data(), body.data() + body.size(), v);
      row.add_int(v);
      return true;
    }
    case 'F': {
      std::uint64_t bits = 0;
      std::from_chars(body.data(), body.data() + body.size(), bits, 16);
      return row.add_float(serial_test::from_bits(bits));
    }
    case 'S':
      return row.add_token(body);
    default:
      return false;
  }
}

struct CsvFile {
  std::vector<std::string_view> header;
  std::string rows;
  std::size_t n_rows = 0;
};

}  // namespace

TEST_CASE("TV-LOG-004: the 13 sample CSV files are byte-identical to CH12 12.12.2", "[serial][TV-LOG-004]") {
  // CH12 12.12.2, table "file | SHA-256 of the content above".
  const std::map<std::string, std::string> expected_sha = {
      {"events.csv", "2b5f8929990c9929313b0fc1e5ad099828cd8ba892c2718eb42b44e42955df2f"},
      {"dwells.csv", "15c1b6471b4dd70e8a2e495bf2368849f4974eea2544d6a30707089c45d51570"},
      {"detections.csv", "01042dfb154021177581a2fbaecabe0f8ba502135499f1f89a52eed04ee0e35d"},
      {"looks.csv", "aa7979af36c11a03f72b011a1ae4186690cb723649fed9ef0d934a7d1a58d40e"},
      {"updates.csv", "6d3c6f34ac24bfa124040a37e8ac2529d9f24b0a4527e5e5025e7aaa0c0db0ef"},
      {"tracks.csv", "b50fc77ce6d41ffc17099b626ba3a7f1b88f8617865a6c9b442cb0e427ce4b6c"},
      {"targets.csv", "3f222d71e642323c01030135274cceba848bcc018bd323a50b52b10e24c3e386"},
      {"truth.csv", "25299e10fb18decc2e5c3b828225c4cf9747a770f6729551c415ae233f723791"},
      {"grid_err.csv", "cacb106468bd6fdfe56ccd36be20429594586f05136a7889031cdd0b67f2edd5"},
      {"gospa.csv", "0dc1d71c4e235eb84495b76eecea2b2dab2cdc810582af5a932ba46430ff1eca"},
      {"summary.csv", "ce887c6e9e9069e2c943f1d4f1a86c9ca8219c0ac953565f3186c02e5449be6a"},
      {"eval_events.csv", "ad89003671abe2754566bf37e3b45d577fcf782a7f226921096659b0a768dcb7"},
      {"quant.csv", "dad379114cb82af55da49512a7a6a68aaa27b5f5f7e035b10127b4e92f56481d"},
  };

  const std::string cells = read_data("tv_log_004_cells.txt");
  std::map<std::string, CsvFile> files;
  std::size_t pos = 0;
  while (pos < cells.size()) {
    const auto nl = cells.find('\n', pos);
    const std::string_view line(cells.data() + pos, (nl == std::string::npos ? cells.size() : nl) - pos);
    pos = nl == std::string::npos ? cells.size() : nl + 1;
    if (line.empty()) continue;
    if (line.substr(0, 3) == "#H ") {
      auto parts = split_tabs(line.substr(3));
      CsvFile& f = files[std::string(parts[0])];
      f.header.assign(parts.begin() + 1, parts.end());
      continue;
    }
    auto parts = split_tabs(line);
    CsvFile& f = files[std::string(parts[0])];
    CsvRow row;
    for (std::size_t i = 1; i < parts.size(); ++i) {
      INFO(parts[0] << " column " << f.header[i - 1] << " cell " << parts[i]);
      REQUIRE(add_cell(row, parts[i]));
    }
    REQUIRE(row.cells() == f.header.size());  // REQ-LOG-006: as many cells as header columns
    f.rows += row.finish();
    ++f.n_rows;
  }

  REQUIRE(files.size() == expected_sha.size());
  for (const auto& [name, sha] : expected_sha) {
    INFO("file " << name);
    REQUIRE(files.count(name) == 1);
    const CsvFile& f = files[name];
    const std::string text = sim::serial::csv_header(f.header) + f.rows;
    CHECK(text == read_data("tv_log_004/" + name));
    CHECK(sha_hex(text) == sha);
    CHECK(text.find('\r') == std::string::npos);
    CHECK(text.find('"') == std::string::npos);
  }
}

TEST_CASE("CSV cells of CH12 12.2.1: tokens, booleans, integers, absent values, refused values", "[serial][csv]") {
  CHECK(sim::serial::is_csv_token("MDL-RAD-LOOKCOMB-v1:NCI"));
  CHECK(sim::serial::is_csv_token("a2a4bff2b8153c6d"));
  CHECK(sim::serial::is_csv_token("radar.dwell_time_us"));
  CHECK(sim::serial::is_csv_token("+1.5e-3"));
  CHECK(sim::serial::is_csv_token(""));
  for (const char* bad : {"a,b", "a b", "\"q\"", "a\r", "a\n", "a/b", "\xc3\xa9", "a;b"}) {
    INFO(bad);
    CHECK_FALSE(sim::serial::is_csv_token(bad));
  }
  CsvRow row;
  row.add_int(-7);
  row.add_uint(18446744073709551615ull);
  row.add_bool(true);
  row.add_bool(false);
  row.add_absent();
  CHECK(row.add_float(-0.0));
  CHECK(row.add_float_or_absent(std::numeric_limits<double>::quiet_NaN()));
  CHECK(row.add_float_or_absent(1e-4));
  CHECK_FALSE(row.add_float(std::numeric_limits<double>::quiet_NaN()));
  CHECK_FALSE(row.add_float_or_absent(std::numeric_limits<double>::infinity()));
  CHECK_FALSE(row.add_token("not a token"));
  CHECK(row.cells() == 8);
  CHECK(row.finish() == "-7,18446744073709551615,1,0,,0,,1e-04\n");
}

TEST_CASE("CSV: a refused value adds no cell; header of one and of no column", "[serial][csv]") {
  CsvRow row;
  CHECK_FALSE(row.add_float_or_absent(-std::numeric_limits<double>::infinity()));
  CHECK(row.cells() == 0);
  const std::string_view names[] = {"a"};
  CHECK(sim::serial::csv_header(names) == "a\n");
  CHECK(sim::serial::csv_header({}) == "\n");
}
