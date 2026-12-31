// SPDX-License-Identifier: MIT
// tests/unit/registry/test_regtool_build.cpp: the whole build step of sim_regtool (CH02 2.8.2 Algorithm 2.7) on a
// copy of this repository's registry/ and schemas/ in a temporary folder: folder scan, generated files written
// only when their bytes change, and the JSON Schema subset check of the schema files.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

#include "builtin_entries.hpp"
#include "core/registry/embedded.hpp"
#include "regtool.hpp"

namespace fs = std::filesystem;

namespace {

std::string read(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  REQUIRE(f);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void write(const fs::path& p, std::string_view text) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f.write(text.data(), static_cast<std::streamsize>(text.size()));
  REQUIRE(f);
}

bool mentions(const std::vector<sim::regtool::Problem>& ps, std::string_view text) {
  for (const auto& p : ps) {
    if (p.message.find(text) != std::string::npos || p.where.find(text) != std::string::npos) return true;
  }
  return false;
}

// A temporary repository root with the committed registry/ and the top-level schemas/ files; removed at the end.
struct TempRoot {
  fs::path dir;
  TempRoot() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    dir = fs::temp_directory_path() / ("pharos_regtool_" + std::to_string(stamp));
    const fs::path repo(PILOT_REPO_ROOT_U8);
    fs::create_directories(dir);
    fs::copy(repo / "registry", dir / "registry", fs::copy_options::recursive);
    fs::create_directories(dir / "schemas");
    for (const auto& e : fs::directory_iterator(repo / "schemas")) {
      if (e.is_regular_file()) fs::copy_file(e.path(), dir / "schemas" / e.path().filename());
    }
  }
  ~TempRoot() {
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
  TempRoot(const TempRoot&) = delete;
  TempRoot& operator=(const TempRoot&) = delete;
};

}  // namespace

TEST_CASE("run_build: the committed registry, written once, unchanged on a second run", "[registry][regtool][build]") {
  TempRoot t;
  sim::regtool::BuildOptions o;
  o.root = t.dir;
  o.out = t.dir / "generated";
  o.plugins = {"ALG-EDF-v1"};
  const auto r = sim::regtool::run_build(o);
  for (const auto& p : r.problems) UNSCOPED_INFO(p.where << ": " << p.message);
  REQUIRE(r.problems.empty());
  CHECK(r.files == 16);
  CHECK(regtest::builtin_entry_count(t.dir) == 93);   // Built-in entries only, without ALG-EXT- (CH00 0.6.3).
  CHECK(r.entries == sim::core::registry::embedded::registry_entry_count());
  CHECK(r.hash_hex == sim::core::registry::embedded::registry_hash_hex());
  const fs::path blob = o.out / "registry_blob.cpp";
  const fs::path schema = o.out / "schema_blob.cpp";
  REQUIRE(fs::exists(blob));
  REQUIRE(fs::exists(schema));
  CHECK(read(blob).find(std::string(r.hash_hex)) != std::string::npos);
  CHECK(read(schema).find("\"schemas/config.schema.toml\"") != std::string::npos);
  // write_if_changed: a second run with the same inputs leaves the files alone
  const auto t1 = fs::last_write_time(blob);
  const auto t2 = fs::last_write_time(schema);
  const auto again = sim::regtool::run_build(o);
  REQUIRE(again.problems.empty());
  CHECK(fs::last_write_time(blob) == t1);
  CHECK(fs::last_write_time(schema) == t2);
  // an unknown ALG ID of SIM_PLUGIN_LIST fails the build and writes nothing
  o.plugins.push_back("ALG-EXT-NONE-v1");
  CHECK(mentions(sim::regtool::run_build(o).problems, "ALG-EXT-NONE-v1 is no ALG entry"));
}

TEST_CASE("run_build: F is registry/ only, and the schema files (CH02 2.8.2, 2.8.7)", "[registry][regtool][build]") {
  TempRoot t;
  // a registry file in another folder of the root is not in F (Algorithm 2.7)
  write(t.dir / "registry_private" / "rad.toml",
        "[meta]\nkind = \"REGISTRY\"\nformat_version = \"1.0\"\narea = \"RAD\"\n\n[[entry]]\nid = \"MDL-RAD-DWELL-v1\"\n\n"
        "  [[entry.variant]]\n  name = \"PRIVATE-TIMING\"\n  tag = \"A\"\n  implemented = false\n  class = \"EXPERIMENTAL\"\n");
  sim::regtool::BuildOptions o;
  o.root = t.dir;
  o.out = t.dir / "generated";
  const auto pub = sim::regtool::run_build(o);
  for (const auto& p : pub.problems) UNSCOPED_INFO(p.where << ": " << p.message);
  REQUIRE(pub.problems.empty());
  CHECK(pub.files == 16);
  CHECK(regtest::builtin_entry_count(t.dir) == 93);
  CHECK(pub.entries == sim::core::registry::embedded::registry_entry_count());
  CHECK(pub.hash_hex == sim::core::registry::embedded::registry_hash_hex());
  const std::string src = read(o.out / "registry_blob.cpp");
  CHECK(src.find("registry_entry_count() noexcept { return " + std::to_string(pub.entries) + "; }") != std::string::npos);
  // a schema file outside the JSON Schema keyword subset, and one that is no JSON
  write(t.dir / "schemas" / "extra.schema.json", "{\"$schema\": \"https://json-schema.org/draft/2020-12/schema\", \"not\": {}}");
  CHECK(mentions(sim::regtool::run_build(o).problems, "outside the JSON Schema subset"));
  write(t.dir / "schemas" / "extra.schema.json", "{");
  CHECK(mentions(sim::regtool::run_build(o).problems, "not JSON"));
}
