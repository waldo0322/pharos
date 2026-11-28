// SPDX-License-Identifier: MIT
// The model card on the MODEL-CARD screen (CH13 13.2.14, CH12 12.9.1): the Markdown of Algorithm 12.4 read back into
// the title, the header lines and the two tables (TV-LOG-008 card), the cell escapes, and "make model card" writing
// only missing files (13.2.12).
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

#include "core/registry/embedded.hpp"
#include "gui/panels/results/model_card_doc.hpp"
#include "unit/gui_results/results_fixture.hpp"

using namespace sim::gui::results;
namespace fs = std::filesystem;

TEST_CASE("Table lines: cells, escapes, trimming", "[gui_results][model_card]") {
  CHECK(split_table_line("| a | b |") == std::vector<std::string>{"a", "b"});
  CHECK(split_table_line("|a|b|") == std::vector<std::string>{"a", "b"});
  CHECK(split_table_line("| x \\| y | z \\\\ w |") == std::vector<std::string>{"x | y", "z \\ w"});
  CHECK(split_table_line("|  | - |") == std::vector<std::string>{"", "-"});
  CHECK(split_table_line("| a | b") == std::vector<std::string>{"a", "b"});
}

TEST_CASE("The TV-LOG-008 model card reads back as heading, header lines and two tables", "[gui_results][model_card]") {
  const std::string md = grt::read_file(grt::data_dir() / "tv_log_008_model_card.md");
  const std::vector<CardBlock> b = parse_model_card(md);
  REQUIRE(b.size() == 13);   // title, 10 header lines, model table, plug-in table
  CHECK(b[0].kind == CardBlock::Kind::HEADING);
  CHECK(b[0].level == 1);
  CHECK(b[0].text == "Model card: SCN-BLAIR-T1 s20261023-r00007");
  CHECK(b[1].kind == CardBlock::Kind::BULLET);
  CHECK(b[1].text.rfind("Tool: PHAROS, specification 1.0.0", 0) == 0);
  CHECK(b[5].text == "Standard options only: no (VALIDATION_VARIANT)");
  CHECK(b[10].text == "Class metadata read by: EDF");
  const CardBlock& models = b[11];
  REQUIRE(models.kind == CardBlock::Kind::TABLE);
  CHECK(models.header.size() == 11);
  CHECK(models.header[0] == "ID");
  CHECK(models.header[10] == "Approximation bound");
  REQUIRE(models.rows.size() == 4);
  CHECK(models.rows[0][0] == "MDL-RAD-LINK-v1");
  CHECK(models.rows[0][4] == "radar.omega0_db=257.6");
  CHECK(models.rows[3][0] == "ALG-EDF-v1");
  CHECK(models.rows[3][9] == "TV-ALG-001, TST-ALG-006");
  const CardBlock& plugins = b[12];
  REQUIRE(plugins.kind == CardBlock::Kind::TABLE);
  CHECK(plugins.header.size() == 9);
  REQUIRE(plugins.rows.size() == 1);
  CHECK(plugins.rows[0] == std::vector<std::string>{"0", "ALG-EDF-v1", "STATIC", "L1", "-", "-", "-", "yes", "no"});
  for (const CardBlock& x : b) {
    for (const std::vector<std::string>& row : x.rows) CHECK(row.size() == x.header.size());
  }
}

TEST_CASE("A run's own card reads back with every model row", "[gui_results][model_card]") {
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("card_parse"));
  const std::vector<CardBlock> b = parse_model_card(grt::read_file(run.dir / "model_card.md"));
  std::size_t tables = 0;
  for (const CardBlock& x : b) tables += x.kind == CardBlock::Kind::TABLE ? 1u : 0u;
  CHECK(tables == 2);
  CHECK(parse_model_card("").empty());
  const std::vector<CardBlock> loose = parse_model_card("text line\n\n| h |\n|---|\n| v |\nafter\n");
  REQUIRE(loose.size() == 3);
  CHECK(loose[0].kind == CardBlock::Kind::TEXT);
  CHECK(loose[1].rows == std::vector<std::vector<std::string>>{{"v"}});
  CHECK(loose[2].text == "after");
}

TEST_CASE("make_missing_model_card: missing files only, never a replacement", "[gui_results][model_card]") {
  const std::string h_reg(sim::core::registry::embedded::registry_hash_hex());
  grt::SampleOptions o;
  o.card_md = false;
  const grt::SampleRun run = grt::write_sample_run(grt::fresh_dir("card_make"), o);
  CardWrite w = make_missing_model_card(run.dir, run.manifest, h_reg);
  REQUIRE(w.result == CardWrite::Result::WRITTEN);
  CHECK(w.written == std::vector<std::string>{"model_card.md", "model_card.tex"});
  CHECK(w.w_registry);   // the sample's registry hash is not this executable's
  const std::string md = grt::read_file(run.dir / "model_card.md");
  CHECK(md.find("- Warning: W-REGISTRY (registry of this executable differs from the manifest)\n") != std::string::npos);
  // The same manifest with its own registry hash gives the run-end card (no W-REGISTRY line).
  const fs::path dir2 = grt::fresh_dir("card_make_same");
  const std::string own = "a80da5553cdda19696a96cb5d30f0f6aa946626f5b0e53d5ee28c90e932dde03";
  w = make_missing_model_card(dir2, run.manifest, own);
  REQUIRE(w.result == CardWrite::Result::WRITTEN);
  CHECK_FALSE(w.w_registry);
  CHECK(grt::read_file(dir2 / "model_card.md").find("W-REGISTRY") == std::string::npos);
  // Both present: nothing is written; one present: only the other.
  w = make_missing_model_card(run.dir, run.manifest, h_reg);
  CHECK(w.result == CardWrite::Result::NOTHING_TO_DO);
  CHECK(grt::read_file(run.dir / "model_card.md") == md);
  fs::remove(run.dir / "model_card.tex");
  grt::write_file(run.dir / "model_card.md", "an older card\n");
  w = make_missing_model_card(run.dir, run.manifest, h_reg);
  CHECK(w.written == std::vector<std::string>{"model_card.tex"});
  CHECK(grt::read_file(run.dir / "model_card.md") == "an older card\n");
  // A manifest the card function refuses.
  const fs::path dir3 = grt::fresh_dir("card_make_bad");
  w = make_missing_model_card(dir3, "{\"not\": \"a manifest\"}", h_reg);
  CHECK(w.result == CardWrite::Result::FAILED);
  CHECK_FALSE(w.error.empty());
  CHECK_FALSE(fs::exists(dir3 / "model_card.md"));
}
