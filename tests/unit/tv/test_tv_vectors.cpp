// SPDX-License-Identifier: MIT
// Catch2 front end of the test-vector pipeline on the release libraries: one test case per binding whose runner is
// the engine or the test executable, named by its TV ID and tagged [TV][<family>][engine|tests]; one section per case
// of the TV file; one check per expected key. The bindings of the test-hooks build run in pu_tv_pipeline_th_tests
// (test_tv_hooks.cpp). The coverage test checks that the files in tests/vectors and the binding table name the same IDs.
#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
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
