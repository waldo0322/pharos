// SPDX-License-Identifier: MIT
// Catch2 front end of the test-vector pipeline on the release libraries: one test case per binding whose runner is
// the engine or the test executable, named by its TV ID and tagged [TV][<family>][engine|tests]; one section per case
// of the TV file; one check per expected key. The bindings of the test-hooks build run in pu_tv_pipeline_th_tests
// (test_tv_hooks.cpp). Coverage tests require that every vector of the CH10 and CH12 vector indexes of docs has a
// TV file and a binding, except TV-SCN-007 while its CH10 10.9.1 row gives the status "regeneration pending U-14",
// which has neither, and that the TV files in tests/vectors and the binding table name the same IDs.
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <istream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/interfaces/catch_interfaces_test_invoker.hpp>

#include "bindings/bindings.hpp"
#include "tv/binding.hpp"
#include "tv/tv_file.hpp"
#include "tv_test_util.hpp"
#include "world/scenario/resolver.hpp"

namespace {

using sim::test::tv::Binding;

class TvInvoker final : public Catch::ITestInvoker {
 public:
  explicit TvInvoker(const Binding& b) : b_(b) {}
  void invoke() const override { tvt::run_binding(b_); }

 private:
  const Binding& b_;
};

// Registers one Catch2 test case per entry of the binding table at static initialisation, except those of the
// test-hooks build. The table entries are constant-initialised arrays, so they exist before this runs.
struct Registrar {
  Registrar() {
    for (const Binding& b : sim::test::tv::all_bindings()) {
      if (b.runner == sim::test::tv::Runner::kTestHooks) continue;
      const std::string family(b.id.substr(3, b.id.find('-', 3) - 3));
      const std::string tags =
          "[TV][" + family + "][" + (b.runner == sim::test::tv::Runner::kEngine ? "engine" : "tests") + "]" + tvt::acceptance_tags(b.id);
      const Catch::AutoReg reg(Catch::Detail::make_unique<TvInvoker>(b), CATCH_INTERNAL_LINEINFO, Catch::StringRef(),
                               Catch::NameAndTags{Catch::StringRef(b.id.data(), b.id.size()), Catch::StringRef(tags)});
    }
  }
};
const Registrar kRegistrar;

struct IndexRow {
  std::string id;        // first column
  std::string contents;  // second column, trimmed
};

// The one vector of the indexes that docs marks as awaiting regeneration: CH10 10.9.1 row TV-SCN-007, whose
// Contents cell gives the status "regeneration pending U-14" (open item U-14 of the CH10 open items). It has neither a
// TV file nor a binding until it is regenerated.
constexpr std::string_view kAwaitingId = "TV-SCN-007";
constexpr std::string_view kAwaitingStatus = "regeneration pending U-14";

bool awaiting_regeneration(const IndexRow& row) {
  return row.id == kAwaitingId && row.contents.find(kAwaitingStatus) != std::string::npos;
}

std::string trimmed(std::string_view s) {
  const std::size_t a = s.find_first_not_of(' ');
  return a == std::string_view::npos ? std::string() : std::string(s.substr(a, s.find_last_not_of(' ') - a + 1));
}

// The rows of the vector index table under `heading` of a docs chapter text (CH10 10.9.1, CH12 12.12.1), in table
// order: the rows whose first cell is a TV ID.
std::vector<IndexRow> index_rows(std::istream& in, std::string_view heading) {
  std::vector<IndexRow> rows;
  std::string line;
  bool in_section = false, in_table = false;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.starts_with("#")) {
      if (in_section) break;
      in_section = line == heading;
      continue;
    }
    if (!in_section) continue;
    if (line.starts_with("|")) {
      in_table = true;
      std::vector<std::string> cells;
      for (std::size_t a = 1, b = 0; (b = line.find('|', a)) != std::string::npos; a = b + 1)
        cells.push_back(trimmed(std::string_view(line).substr(a, b - a)));
      if (cells.size() >= 2 && cells[0].starts_with("TV-")) rows.push_back(IndexRow{cells[0], cells[1]});
    } else if (in_table) {
      break;
    }
  }
  return rows;
}

#ifdef PILOT_REGISTRY_DOCS
std::vector<IndexRow> index_rows(const std::filesystem::path& chapter, std::string_view heading) {
  std::ifstream in(chapter, std::ios::binary);
  REQUIRE(in.good());
  return index_rows(in, heading);
}
#endif

template <class T>
concept HasCandidateObserver = requires(T o) { o.candidates; };

}  // namespace

// The observer of the generator's candidates is a seam of the test-hooks build (CH14 14.1.2, 14.2.4 rule S6): the
// release scenario library that pharos.exe links has none, so TV-SCN-009 has no evaluation function here, pharos.exe
// --verify vectors reports it NOT-RUN and pu_tv_pipeline_th_tests evaluates it.
TEST_CASE("TV-SCN-009 belongs to the test-hooks build; the release stage S3 has no candidate observer", "[TV][SCN]") {
  STATIC_REQUIRE_FALSE(HasCandidateObserver<sim::world::scenario::ScenarioResolverOptions>);
  const Binding* b = sim::test::tv::find_binding(sim::test::tv::all_bindings(), "TV-SCN-009");
  REQUIRE(b != nullptr);
  CHECK(b->runner == sim::test::tv::Runner::kTestHooks);
  CHECK(b->eval == nullptr);
  const sim::test::tv::LoadResult r = sim::test::tv::load_tv(tvt::vectors_dir(), "TV-SCN-009");
  REQUIRE(r.tv.has_value());
  REQUIRE_FALSE(r.tv->cases.empty());
  const sim::test::tv::CaseResult cr = sim::test::tv::evaluate_case(*r.tv, r.tv->cases.front(), *b);
  CHECK_FALSE(cr.pass());
  CHECK(cr.error == "TV-SCN-009 has no evaluation function in this build (runner: the test-hooks build)");
}

#ifdef PILOT_REGISTRY_DOCS
TEST_CASE("every vector of the CH10 and CH12 vector indexes has a TV file and a binding", "[TV][coverage]") {
  const std::filesystem::path docs = tvt::vectors_dir().parent_path().parent_path() / "docs";
  const std::vector<std::string> files = sim::test::tv::list_tv_ids(tvt::vectors_dir());
  for (const auto& [chapter, heading, count] :
       {std::tuple{"10_scenarios.md", "### 10.9.1 Test vectors", std::size_t{16}},
        std::tuple{"12_logs_manifest.md", "### 12.12.1 Test vectors", std::size_t{10}}}) {
    const std::vector<IndexRow> rows = index_rows(docs / chapter, heading);
    INFO(chapter << " " << heading);
    CHECK(rows.size() == count);  // the rows of the index table
    for (const IndexRow& row : rows) {
      const bool awaiting = awaiting_regeneration(row);
      INFO(row.id << (awaiting ? " (awaiting regeneration: neither file nor binding)" : ""));
      CHECK((std::find(files.begin(), files.end(), row.id) != files.end()) != awaiting);
      CHECK((sim::test::tv::find_binding(sim::test::tv::all_bindings(), row.id) != nullptr) != awaiting);
    }
  }
}

#endif

// CH10 10.9.1: only TV-SCN-007 with its status "regeneration pending U-14" is exempt from the file and binding
// requirement. Another row that mentions pending work, or the TV-SCN-007 row without that status, is not.
TEST_CASE("vector index: only TV-SCN-007 with its regeneration status awaits regeneration", "[TV][coverage]") {
  std::istringstream text(
      "### 10.9.1 Test vectors\n"
      "\n"
      "| TV | Contents | Source script | Section |\n"
      "|---|---|---|---|\n"
      "| TV-SCN-006 | T1 lateral-acceleration channel expansion | `tv_misc.py` | 10.3.2 |\n"
      "| TV-SCN-007 | Scenario load estimate; regeneration pending U-14 | `tv_misc.py` | 10.5.4 |\n"
      "| TV-SCN-008 | Load with pending jobs; regeneration pending U-14 | `tv_misc.py` | 10.5.4 |\n"
      "| TV-SCN-009 | Generator samples and the redraws of pending members | `tv_mixgen.py` | 10.4.6 |\n"
      "\n"
      "### 10.9.2 Required tests, defined in CH14\n"
      "| TV-SCN-010 | Minimum-separation decisions; regeneration pending U-14 | `tv_mixgen.py` | 10.5 |\n");
  const std::vector<IndexRow> rows = index_rows(text, "### 10.9.1 Test vectors");
  REQUIRE(rows.size() == 4);
  CHECK(rows[1].contents == "Scenario load estimate; regeneration pending U-14");
  CHECK_FALSE(awaiting_regeneration(rows[0]));
  CHECK(awaiting_regeneration(rows[1]));
  CHECK_FALSE(awaiting_regeneration(rows[2]));  // the status, but another vector
  CHECK_FALSE(awaiting_regeneration(rows[3]));  // mentions pending, but has no regeneration status
  CHECK_FALSE(awaiting_regeneration(IndexRow{"TV-SCN-007", "Scenario load estimate"}));
  CHECK_FALSE(awaiting_regeneration(IndexRow{"TV-SCN-007", "Scenario load estimate; pending"}));
}

// CH10 10.3.4 TV-SCN-011 acceptance: the maximum slant range of the 125 km column is strictly below waveform 8's
// receive-window bound 135 865.9 m. The binding judges that inequality on the product truth: with a bound below the
// 128 228.6 m maximum that CH10 prints for that column the case fails, with the printed bound it passes.
TEST_CASE("TV-SCN-011 trajectory: the maximum range is checked strictly against range_limit_m", "[TV][SCN][TST-SCN-014]") {
  const sim::test::tv::LoadResult r = sim::test::tv::load_tv(tvt::vectors_dir(), "TV-SCN-011");
  REQUIRE(r.tv.has_value());
  const auto it = std::find_if(r.tv->cases.begin(), r.tv->cases.end(), [](const sim::test::tv::Case& c) {
    return c.name == "trajectory, R_a = 125000 m";
  });
  REQUIRE(it != r.tv->cases.end());
  const Binding* b = sim::test::tv::find_binding(sim::test::tv::all_bindings(), "TV-SCN-011");
  REQUIRE(b != nullptr);
  const auto verdict = [&](double limit_m) {
    sim::test::tv::Case c = *it;
    c.input.set("range_limit_m", sim::serial::TomlValue::real(limit_m));
    const sim::test::tv::CaseResult cr = sim::test::tv::evaluate_case(*r.tv, c, *b);
    INFO(cr.error);
    REQUIRE(cr.error.empty());
    const auto k = std::find_if(cr.keys.begin(), cr.keys.end(), [](const sim::test::tv::KeyVerdict& v) {
      return v.key == "range_max_below_limit";
    });
    REQUIRE(k != cr.keys.end());
    return k->pass;
  };
  CHECK(verdict(135865.9));
  CHECK_FALSE(verdict(128000.0));
  CHECK_FALSE(verdict(100000.0));
}

TEST_CASE("TV files and the binding table name the same TV IDs", "[TV][coverage]") {
  const std::vector<std::string> files = sim::test::tv::list_tv_ids(tvt::vectors_dir());
  REQUIRE_FALSE(files.empty());
  std::set<std::string, std::less<>> bound;
  for (const Binding& b : sim::test::tv::all_bindings()) {
    INFO(b.id);
    CHECK(bound.emplace(b.id).second);  // each ID bound once
  }
  for (const std::string& id : files) {
    INFO("tests/vectors/" << id << ".toml has no binding");
    CHECK(bound.count(id) == 1);
  }
  for (const std::string& id : bound) {
    INFO(id << " is bound but tests/vectors has no file for it");
    CHECK(std::find(files.begin(), files.end(), id) != files.end());
  }
}

// CH12 12.12.3: the DONE file of TV-LOG-007 is built from TV-LOG-006's manifest. The DONE case names the manifest
// file that TV-LOG-006 lists, and its expected third line is the SHA-256 that TV-LOG-006 expects of that file.
TEST_CASE("TV-LOG-007 DONE case: the manifest file and its SHA-256 are those of TV-LOG-006", "[TV][cross-vector]") {
  const sim::test::tv::LoadResult log7 = sim::test::tv::load_tv(tvt::vectors_dir(), "TV-LOG-007");
  const sim::test::tv::LoadResult log6 = sim::test::tv::load_tv(tvt::vectors_dir(), "TV-LOG-006");
  REQUIRE(log7.tv.has_value());
  REQUIRE(log6.tv.has_value());
  const auto named = [](const sim::test::tv::TvFile& tv, std::string_view name) {
    const auto it = std::find_if(tv.cases.begin(), tv.cases.end(),
                                 [&](const sim::test::tv::Case& c) { return c.name == name; });
    REQUIRE(it != tv.cases.end());
    return *it;
  };
  const sim::test::tv::Case done = named(*log7.tv, "DONE");
  const sim::test::tv::Case file = named(*log6.tv, "manifest file");
  const sim::serial::TomlValue* manifest = done.input.find("manifest");
  REQUIRE(manifest != nullptr);
  REQUIRE(manifest->is_string());
  CHECK(manifest->as_string() == "tests/vectors/data/tv-log-006_manifest.json");
  const std::string& sha = log6.tv->data_file(manifest->as_string()).sha256;
  CHECK(log7.tv->data_file(manifest->as_string()).sha256 == sha);
  CHECK(file.input.find("manifest")->as_string() == manifest->as_string());
  CHECK(file.expected.find("sha256")->as_string() == sha);
  CHECK(done.expected.find("content")->as_string().ends_with("\nmanifest_sha256=" + sha + "\n"));
}
