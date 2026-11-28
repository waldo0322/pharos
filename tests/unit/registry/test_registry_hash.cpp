// SPDX-License-Identifier: MIT
// tests/unit/registry/test_registry_hash.cpp: TV-ARC-002, the registry hash H_reg (CH02 2.8.2, EQ-02-001), through
// the sim_regtool code path (parse, J, JCS of {path(f): J(T(f))}, SHA-256) and the embedded-registry reader.
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

#include "core/registry/registry.hpp"
#include "regtool.hpp"

using sim::regtool::InputFile;
using sim::regtool::ParsedFile;

namespace {

// The inputs of TV-ARC-002 as the generator tv_arc_registry.py writes them (the spec describes them in prose and
// prints the resulting JCS text in full).
constexpr std::string_view kRadA =
    "[meta]\nkind = \"REGISTRY\"\nformat_version = \"1.0\"\narea = \"RAD\"\n\n"
    "[[entry]]\nid = \"MDL-RAD-DWELL-v1\"\nversion = 1\ntitle = \"Dwell length, dwell-set size and set interval\"\n"
    "role = \"WORLD\"\nresult_impact = \"RESULT\"\nstatus = \"ACTIVE\"\nbasis = \"SOURCE\"\ndefault_variant = \"BLAIR\"\n\n"
    "[[entry.variant]]\nname = \"BLAIR\"\nsource = \"blair1996tr, p. 2-1\"\ntag = \"P\"\n\n"
    "[[entry.param]]\nkey = \"radar.dwell_time_us\"\ntype = \"int64\"\nunit = \"us\"\ndefault = 1000\nrange = \"1000\"\n"
    "tag = \"P\"\n";
// Case B: comments, key order, 0x1, 1_000, indentation, CRLF.
constexpr std::string_view kRadB =
    "# Registry file of area RAD (comments are not hashed)\r\n"
    "[meta]\r\nformat_version = \"1.0\"\r\narea = \"RAD\"\r\nkind = \"REGISTRY\"\r\n\r\n"
    "[[entry]]\r\nstatus = \"ACTIVE\"\r\nid = \"MDL-RAD-DWELL-v1\"\r\nversion = 0x1\r\n"
    "title = \"Dwell length, dwell-set size and set interval\"\r\nbasis = \"SOURCE\"\r\n"
    "role = \"WORLD\"\r\nresult_impact = \"RESULT\"\r\ndefault_variant = \"BLAIR\"\r\n"
    "  [[entry.variant]]\r\n  tag = \"P\"\r\n  name = \"BLAIR\"\r\n  source = \"blair1996tr, p. 2-1\"\r\n"
    "  [[entry.param]]\r\n  key = \"radar.dwell_time_us\"\r\n  default = 1_000\r\n  type = \"int64\"\r\n"
    "  unit = \"us\"\r\n  range = \"1000\"\r\n  tag = \"P\"\r\n";
constexpr std::string_view kData = "[meta]\nkind = \"MODEL-DATA\"\nformat_version = \"1.0\"\n[table]\nx_m = [0.0, 1500.5]\n";

constexpr std::string_view kJcsA =
    R"({"registry/data/tv_table.toml":{"meta":{"format_version":"1.0","kind":"MODEL-DATA"},"table":{"x_m":[0,1500.5]}},)"
    R"("registry/rad.toml":{"entry":[{"basis":"SOURCE","default_variant":"BLAIR","id":"MDL-RAD-DWELL-v1","param":)"
    R"([{"default":"1000","key":"radar.dwell_time_us","range":"1000","tag":"P","type":"int64","unit":"us"}],)"
    R"("result_impact":"RESULT","role":"WORLD","status":"ACTIVE","title":"Dwell length, dwell-set size and set )"
    R"(interval","variant":[{"name":"BLAIR","source":"blair1996tr, p. 2-1","tag":"P"}],"version":"1"}],"meta":)"
    R"({"area":"RAD","format_version":"1.0","kind":"REGISTRY"}}})";

sim::regtool::Blob blob_of(std::vector<InputFile> in) {
  std::vector<ParsedFile> parsed;
  std::vector<sim::regtool::Problem> problems;
  sim::regtool::parse_files(in, parsed, problems);
  REQUIRE(problems.empty());
  auto b = sim::regtool::registry_blob(parsed);
  REQUIRE(b.ok);
  return b;
}

std::string replace_once(std::string_view s, std::string_view from, std::string_view to) {
  std::string out(s);
  const auto p = out.find(from);
  REQUIRE(p != std::string::npos);
  out.replace(p, from.size(), to);
  return out;
}

}  // namespace

TEST_CASE("TV-ARC-002: registry hash H_reg (EQ-02-001)", "[registry][TV-ARC-002]") {
  const auto a = blob_of({{"registry/rad.toml", std::string(kRadA)}, {"registry/data/tv_table.toml", std::string(kData)}});
  CHECK(a.jcs == kJcsA);
  CHECK(a.jcs.size() == 583);
  CHECK(a.hash_hex == "4d0d560d25f93337e90545b10ee5af937191eef33b9fcd1ef7d73a3cd498fb4b");

  SECTION("B: same values, other spelling (comments, key order, indentation, CRLF, 0x1, 1_000)") {
    const auto b = blob_of({{"registry/data/tv_table.toml", std::string(kData)}, {"registry/rad.toml", std::string(kRadB)}});
    CHECK(b.jcs.size() == 583);
    CHECK(b.hash_hex == a.hash_hex);
  }
  SECTION("C: default = 1001") {
    const auto c = blob_of({{"registry/rad.toml", replace_once(kRadA, "default = 1000", "default = 1001")},
                            {"registry/data/tv_table.toml", std::string(kData)}});
    CHECK(c.jcs.size() == 583);
    CHECK(c.hash_hex == "76720f7438771fa7de5e5cd38a3038d5f4761acdbc88ae616a7992ea6c8565e6");
  }
  SECTION("D: without the data file") {
    const auto d = blob_of({{"registry/rad.toml", std::string(kRadA)}});
    CHECK(d.jcs.size() == 472);
    CHECK(d.hash_hex == "612776150c8d71c05282909cc9d02ad503875c2628df1dd964b0e1ab063c5bf8");
  }
  SECTION("the type of a value enters the hash: default = 1000.0 differs from 1000") {
    const auto e = blob_of({{"registry/rad.toml", replace_once(kRadA, "default = 1000", "default = 1000.0")},
                            {"registry/data/tv_table.toml", std::string(kData)}});
    CHECK(e.hash_hex != a.hash_hex);
  }
}

TEST_CASE("TV-ARC-002 through the embedded-registry reader: hash check and J undone by type",
          "[registry][TV-ARC-002]") {
  const auto a = blob_of({{"registry/rad.toml", std::string(kRadA)}, {"registry/data/tv_table.toml", std::string(kData)}});
  // The TV input is a hash-only input without the full field set of CH02 2.8.1; the reader needs the full set, so
  // this checks the hash gate (Algorithm 2.4 load_embedded_registry) only.
  sim::core::registry::LoadError err;
  CHECK_FALSE(sim::core::registry::Registry::from_jcs(a.jcs, std::string(64, '0'), &err).has_value());
  CHECK(err.message.find("H_reg") != std::string::npos);
  std::string tampered = a.jcs;
  tampered[tampered.find("1500.5")] = '2';
  CHECK_FALSE(sim::core::registry::Registry::from_jcs(tampered, a.hash_hex, &err).has_value());

  const auto v = sim::serial::parse_json(R"(["1000", 1500.5, [["0", 2]]])");
  REQUIRE(v.ok);
  const auto i = sim::core::registry::value_from_j(v.value.as_array()[0], "int64");
  REQUIRE(i.has_value());
  CHECK(i->is_int());
  CHECK(i->as_int() == 1000);
  CHECK_FALSE(sim::core::registry::value_from_j(v.value.as_array()[0], "float64").has_value());
  const auto f = sim::core::registry::value_from_j(v.value.as_array()[1], "float64");
  REQUIRE(f.has_value());
  CHECK(f->as_float() == 1500.5);
  const auto bp = sim::core::registry::value_from_j(v.value.as_array()[2], "breakpoints");
  REQUIRE(bp.has_value());
  CHECK(bp->as_array()[0].as_array()[0].as_int() == 0);
  CHECK(bp->as_array()[0].as_array()[1].as_float() == 2.0);
}
