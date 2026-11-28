// SPDX-License-Identifier: MIT
// CSV logs kept as text (CH12 12.2.1): header, cells by name, empty cells, line ends, malformed files, and the exact
// copy of a cell and of a row equal to the file's bytes (REQ-GUI-045 for the RESULTS tables).
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>

#include "gui/panels/results/csv_text.hpp"
#include "unit/gui_results/results_fixture.hpp"

using sim::gui::results::CsvText;
using sim::gui::results::cell_int;
using sim::gui::results::cell_real;

TEST_CASE("CsvText reads the header, the cells and empty cells", "[gui_results][csv]") {
  std::string err;
  const std::optional<CsvText> t = CsvText::parse("a,b,c\n1,,x\n-2,0.5,\n", &err);
  REQUIRE(t);
  CHECK(err.empty());
  CHECK(t->columns() == 3);
  CHECK(t->rows() == 2);
  CHECK(t->header(1) == "b");
  CHECK(t->column("c") == 2u);
  CHECK_FALSE(t->column("d"));
  CHECK(t->cell(0, 0) == "1");
  CHECK(t->cell(0, 1).empty());
  CHECK(t->at(1, "b") == "0.5");
  CHECK(t->at(1, "c").empty());
  CHECK(t->at(1, "missing").empty());
  CHECK(t->row_text(0) == "1,,x");
  CHECK(t->row_text(1) == "-2,0.5,");
}

TEST_CASE("CsvText accepts a missing last LF and drops a CR before LF", "[gui_results][csv]") {
  const std::optional<CsvText> t = CsvText::parse("a,b\r\n1,2\r\n3,4");
  REQUIRE(t);
  CHECK(t->rows() == 2);
  CHECK(t->header(1) == "b");
  CHECK(t->cell(0, 1) == "2");
  CHECK(t->cell(1, 1) == "4");
  const std::optional<CsvText> header_only = CsvText::parse("a,b\n");
  REQUIRE(header_only);
  CHECK(header_only->rows() == 0);
}

TEST_CASE("CsvText refuses an empty file and a row with another cell count", "[gui_results][csv]") {
  std::string err;
  CHECK_FALSE(CsvText::parse("", &err));
  CHECK_FALSE(err.empty());
  CHECK_FALSE(CsvText::parse("a,b\n1,2\n3\n", &err));
  CHECK(err.rfind("line 3:", 0) == 0);
  CHECK_FALSE(CsvText::parse("a,b\n1,2,3\n", &err));
  CHECK(err.rfind("line 2:", 0) == 0);
}

TEST_CASE("cell_int and cell_real read whole cells only", "[gui_results][csv]") {
  CHECK(cell_int("123") == 123);
  CHECK(cell_int("-9223372036854775808") == INT64_MIN);
  CHECK_FALSE(cell_int(""));
  CHECK_FALSE(cell_int("1e3"));
  CHECK_FALSE(cell_int("+1"));
  CHECK_FALSE(cell_int("12 "));
  CHECK(cell_real("1e+06") == 1e6);
  CHECK(cell_real("5e-324") == 5e-324);
  CHECK_FALSE(cell_real(""));
  CHECK_FALSE(cell_real("nan"));
  CHECK_FALSE(cell_real("0.1x"));
}

TEST_CASE("Every row and cell of the sample logs comes back as the file's bytes", "[gui_results][csv][req_gui_045]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("csv_rows"));
  for (const std::string* bytes : {&run.summary, &run.targets, &run.tracks}) {
    const std::optional<CsvText> t = CsvText::parse(*bytes);
    REQUIRE(t);
    std::size_t pos = bytes->find('\n') + 1;
    for (std::size_t r = 0; r < t->rows(); ++r) {
      const std::size_t end = bytes->find('\n', pos);
      const std::string line = bytes->substr(pos, end - pos);
      CHECK(t->row_text(r) == line);
      std::size_t a = 0;
      for (std::size_t c = 0; c < t->columns(); ++c) {
        const std::size_t b = c + 1 < t->columns() ? line.find(',', a) : line.size();
        CHECK(t->cell(r, c) == std::string_view(line).substr(a, b - a));
        a = b + 1;
      }
      pos = end + 1;
    }
  }
}
