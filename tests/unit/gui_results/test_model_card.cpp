// SPDX-License-Identifier: MIT
// The model card on the MODEL-CARD screen (CH13 13.2.14, CH12 12.9.1): the Markdown of Algorithm 12.4 read back into
// the title, the header lines, the note and the two tables (TV-LOG-008 card), the cell escapes, and "make model card"
// writing only missing files (13.2.12) under the output lock (CH12 12.1.1).
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <vector>

#include "app/platform/platform.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/json.hpp"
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
  REQUIRE(b.size() == 14);   // title, 10 header lines, note, model table, plug-in table
  CHECK(b[0].kind == CardBlock::Kind::HEADING);
  CHECK(b[0].level == 1);
  CHECK(b[0].text == "Model card: SCN-BLAIR-T1 s20261023-r00007");
  CHECK(b[1].kind == CardBlock::Kind::BULLET);
  CHECK(b[1].text.rfind("Tool: PHAROS, specification 1.0.0", 0) == 0);
  CHECK(b[5].text == "Standard options only: no (VALIDATION_VARIANT)");
  CHECK(b[10].text == "Class metadata read by: EDF");
  CHECK(b[11].kind == CardBlock::Kind::TEXT);
  CHECK(b[11].text == "A `*` after a value marks a change from the default. Deviations lists every deviation "
                      "registered for the model, including those of variants that this run does not use.");
  const CardBlock& models = b[12];
  REQUIRE(models.kind == CardBlock::Kind::TABLE);
  CHECK(models.header.size() == 11);
  CHECK(models.header[0] == "ID");
  CHECK(models.header[10] == "Approximation bound");
  REQUIRE(models.rows.size() == 4);
  CHECK(models.rows[0][0] == "MDL-RAD-LINK-v1");
  CHECK(models.rows[0][4] == "radar.omega0_db=257.6");
  CHECK(models.header[8] == "Deviations");
  CHECK(models.rows[1][0] == "MDL-RAD-LOOKCOMB-v1");
  CHECK(models.rows[1][8] == "PRM-516, PRM-622");   // PRM-622 concerns the variant NCI, the run uses BLAIR-OR
  CHECK(models.rows[3][0] == "ALG-EDF-v1");
  CHECK(models.rows[3][9] == "TV-ALG-001, TST-ALG-006");
  const CardBlock& plugins = b[13];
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
  grt::write_file(dir2 / "manifest.json", run.manifest);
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
  const std::string bad = "{\"not\": \"a manifest\"}";
  grt::write_file(dir3 / "manifest.json", bad);
  w = make_missing_model_card(dir3, bad, h_reg);
  CHECK(w.result == CardWrite::Result::FAILED);
  CHECK_FALSE(w.error.empty());
  CHECK_FALSE(fs::exists(dir3 / "model_card.md"));
}

TEST_CASE("make_missing_model_card holds the output lock of the run or of its campaign", "[gui_results][model_card][lock]") {
  using sim::platform::FileLock;
  const std::string h_reg(sim::core::registry::embedded::registry_hash_hex());
  const auto lock_of = [](fs::path folder) { return folder += ".lock"; };
  const std::string wait = " Wait for it to finish or choose another output folder.";
  grt::SampleOptions o;
  o.card_md = false;
  const fs::path out = grt::fresh_dir("card_lock");
  const grt::SampleRun single = grt::write_sample_run(out / "SCN-BLAIR-T1" / "s20261023-r00007", o);

  // The same run as run 7 of cell 3 of a campaign.
  const fs::path campaign = out / "CAMP";
  const fs::path member = campaign / "c00003" / "r00007";
  grt::write_sample_run(member, o);
  sim::serial::JsonParseResult manifest = sim::serial::parse_json(single.manifest);
  REQUIRE(manifest.ok);
  sim::serial::JsonParseResult origin = sim::serial::parse_json(R"({"id":"CAMP","cell":3,"stage":1,"arm":null})");
  REQUIRE(origin.ok);
  manifest.value.find("run")->set("campaign", origin.value);
  manifest.value.find("run")->set("run_id", sim::serial::Value::string("CAMP/c00003/r00007"));
  std::string of_campaign;
  sim::serial::write_json(manifest.value, of_campaign);
  grt::write_file(member / "manifest.json", of_campaign);

  const auto failed = [&](const fs::path& dir, const std::string& bytes) {
    const CardWrite w = make_missing_model_card(dir, bytes, h_reg);
    CHECK(w.result == CardWrite::Result::FAILED);
    CHECK(w.written.empty());
    CHECK_FALSE(fs::exists(dir / "model_card.md"));
    CHECK_FALSE(fs::exists(dir / "model_card.tex"));
    return w.error;
  };
  {
    const FileLock other(lock_of(campaign));
    REQUIRE(other.status() == FileLock::Status::held);
    CHECK(failed(member, of_campaign) == "Another PHAROS program is writing this campaign." + wait);
  }
  {
    const FileLock other(lock_of(single.dir));
    REQUIRE(other.status() == FileLock::Status::held);
    CHECK(failed(single.dir, single.manifest) == "Another PHAROS program is writing this run." + wait);
    CHECK(make_missing_model_card(member, of_campaign, h_reg).result == CardWrite::Result::WRITTEN);
  }
  // A file with content is no lock file and stays as it is.
  grt::write_file(lock_of(single.dir), "notes");
  CHECK(failed(single.dir, single.manifest) == "cannot write model_card.md");
  CHECK(grt::read_file(lock_of(single.dir)) == "notes");
  fs::remove(lock_of(single.dir));
  // The card describes the manifest that is in the folder under the lock.
  fs::remove(single.dir / "manifest.json");
  CHECK(failed(single.dir, single.manifest) == "cannot read manifest.json");
  grt::write_file(single.dir / "manifest.json", single.manifest);
  CHECK(make_missing_model_card(single.dir, single.manifest, h_reg).result == CardWrite::Result::WRITTEN);
  CHECK_FALSE(fs::exists(lock_of(single.dir)));
  CHECK_FALSE(fs::exists(lock_of(member)));
  CHECK_FALSE(fs::exists(lock_of(campaign)));

  // The campaign's folder can have a different name from its recorded ID.
  const fs::path renamed = out / "campaign_data", run = renamed / "c00003" / "r00007";
  fs::rename(campaign, renamed);
  fs::remove(run / "model_card.md");
  fs::remove(run / "model_card.tex");
  {
    const FileLock other(lock_of(renamed));
    REQUIRE(other.status() == FileLock::Status::held);
    CHECK(failed(run, of_campaign) == "Another PHAROS program is writing this campaign." + wait);
  }
  // A copied cell can have a parent that cannot take a lock. Its run still has its own lock.
  grt::write_file(lock_of(renamed), "notes");
  {
    const FileLock other(lock_of(run));
    REQUIRE(other.status() == FileLock::Status::held);
    CHECK(failed(run, of_campaign) == "Another PHAROS program is writing this run." + wait);
  }
  CHECK(make_missing_model_card(run, of_campaign, h_reg).result == CardWrite::Result::WRITTEN);
  CHECK(grt::read_file(lock_of(renamed)) == "notes");
}
