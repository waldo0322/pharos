// SPDX-License-Identifier: MIT
// Tests of the test-vector harness itself: hex texts, the toml++ decimal reading against the hex twins, the
// EQ-14-002 corner cases, the freeze hash against tools/vv/tvlib.py, the strict schema check of the loader, the
// repository-file access of bindings and the EQ-02-008 checker of tests/harness/arch.
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "arch/field_names.hpp"
#include "core/serial/toml_tree.hpp"
#include "tv/binding.hpp"
#include "tv/compare.hpp"
#include "tv/tv_file.hpp"
#include "tv_test_util.hpp"

namespace tv = sim::test::tv;

namespace {

std::uint64_t bits(double x) { return std::bit_cast<std::uint64_t>(x); }

// A TV file that passes the schema check; the tests below break one rule at a time.
const char* const kGood = R"([meta]
id = "TV-TST-001"
format_version = "1.0"
title = "Harness self-test"
models = []
evidence = "CLOSED-FORM"
tag = "D"

[meta.generator]
script = "tools/python/ch99/none.py"
script_sha256 = "0000000000000000000000000000000000000000000000000000000000000000"
env = { python = "3.12.7" }

[[case]]
name = "one"

[case.input]
x = 2.0

[case.expected]
y = 0.95449856086334217
y_hex = "0x1.e8b4090df967dp-1"
n = 3

[case.tolerance]
mode = "EXACT"
basis = "EXACT"
)";

std::filesystem::path write_tv(const std::string& id, const std::string& text) {
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "pharos_tv_harness" / "tests" / "vectors";
  std::filesystem::create_directories(dir);
  std::ofstream(dir / (id + ".toml"), std::ios::binary) << text;
  return dir;
}

std::vector<std::string> load_errors(std::string text) {
  const std::filesystem::path dir = write_tv("TV-TST-001", text);
  return tv::load_tv(dir, "TV-TST-001").errors;
}

std::string replace(std::string s, const std::string& from, const std::string& to) {
  const std::size_t p = s.find(from);
  REQUIRE(p != std::string::npos);
  return s.replace(p, from.size(), to);
}

}  // namespace

TEST_CASE("hex texts of tests/vectors/README.md", "[TV][harness]") {
  CHECK(tv::parse_hex_double("0x1.921fb54442d18p+1") == 0x1.921fb54442d18p+1);
  CHECK(tv::parse_hex_double("-0x1.4000000000000p+1") == -2.5);
  CHECK(bits(*tv::parse_hex_double("-0x0.0p+0")) == bits(-0.0));
  CHECK(bits(*tv::parse_hex_double("0x0.0000000000001p-1022")) == 1);
  CHECK_FALSE(tv::parse_hex_double("1.921fb54442d18p+1").has_value());
  CHECK_FALSE(tv::parse_hex_double("0x1.92xp+1").has_value());
  CHECK(tv::parse_u64_text("0xffffffffffffffff") == UINT64_MAX);
  CHECK(tv::parse_u64_text("0x0000000000000000") == 0);
  CHECK_FALSE(tv::parse_u64_text("0xFFFFFFFFFFFFFFFF").has_value());  // lower case only
  CHECK_FALSE(tv::parse_u64_text("0x1").has_value());                 // exactly 16 digits
  CHECK_FALSE(tv::parse_u64_text("4191251fb5850703").has_value());    // prefix required
  CHECK(tv::u64_text(0x4191251fb5850703ull) == "0x4191251fb5850703");
  for (double x : {0.0, -0.0, 1.0, 0.1, -2.5, 5e-324, DBL_MAX, -DBL_MIN, 180.0}) {
    const std::string h = tv::hex_double_text(x);
    INFO(h);
    CHECK(bits(*tv::parse_hex_double(h)) == bits(x));
  }
  CHECK(tv::hex_double_text(180.0) == "0x1.6800000000000p+7");  // Python float.hex() form
  CHECK(tv::hex_double_text(0.0) == "0x0.0p+0");
}

TEST_CASE("toml++ reads the CH14 14.1.6 example decimals to the stated bits", "[TV][harness]") {
  const auto r = sim::serial::parse_toml("a = 0.95449856086334217\nb = 0.85554496902647603\nc = 5e-324\n");
  REQUIRE(r.ok());
  CHECK(bits(r.root.find("a")->as_float()) == bits(0x1.e8b4090df967dp-1));
  CHECK(bits(r.root.find("b")->as_float()) == bits(0x1.b609fd7c73bc8p-1));
  CHECK(bits(r.root.find("c")->as_float()) == 1);
}

TEST_CASE("EQ-14-001 and EQ-14-002 corner cases", "[TV][harness]") {
  CHECK(tv::ulp_distance(0.0, -0.0) == 0);
  CHECK(tv::ulp_distance(5e-324, -5e-324) == 2);
  CHECK(tv::ulp_distance(-DBL_MAX, DBL_MAX) == 2 * bits(DBL_MAX));  // above 2^63: no int64 overflow
  CHECK(tv::ulp_distance(1.0, std::nextafter(1.0, 2.0)) == 1);
  CHECK(tv::pass_tol(1.0, 1.0, 0.0, 0.0));
  CHECK_FALSE(tv::pass_tol(std::nan(""), 1.0, 1.0, 1.0));
  CHECK_FALSE(tv::pass_tol(INFINITY, INFINITY, 1.0, 1.0));
  tv::Tolerance exact;
  const auto v = tv::compare_value(sim::serial::TomlValue::real(1.0), sim::serial::TomlValue::integer(1), exact);
  CHECK_FALSE(v.pass);  // a real and an integer never compare equal
}

TEST_CASE("freeze hash equals tools/vv/tvlib.py on a probe document", "[TV][harness]") {
  // The document below hashed by tvlib.freeze_hash (Python 3.12.7) gives the constant; its J image covers integers
  // above 2^53, JCS exponent forms (1e-7, 1e+21), -0.0, subnormals, escapes, non-ASCII text and unsorted [[data]].
  const char* const doc = R"([meta]
id = "TV-XXX-001"

[[case]]
name = "numbers \"and\" text \u00E9"
calib = true

[case.input]
big = 9007199254740993
neg = -42
r = [1e-07, 1e16, 1e21, 1e22, -0.0, 0.1, 5e-324, 123.456, -2.5e-06, 1.7976931348623157e308]
s = "tab\tline\u0001 \uD55C\uAE00"
k = "0x8000000000000001"
nested = { b = true, a = [[1, 2], [3.5]] }

[case.expected]
x = 0.30000000000000004
x_hex = "0x1.3333333333334p-2"

[case.tolerance]
mode = "EXACT"
basis = "EXACT"

[[data]]
path = "tests/vectors/data/z.json"
sha256 = "00"
format = "JSON"

[[data]]
path = "tests/vectors/data/a.csv"
sha256 = "11"
format = "CSV"
)";
  const auto r = sim::serial::parse_toml(doc);
  REQUIRE(r.ok());
  CHECK(tv::freeze_hash(r.root) == "4752c898dca988669b4af1997127351bb1b44e545acaec1b7972b82ebf9493b3");
}

TEST_CASE("loader accepts a good file and reports each schema violation", "[TV][harness]") {
  const std::filesystem::path dir = write_tv("TV-TST-001", kGood);
  const tv::LoadResult ok = tv::load_tv(dir, "TV-TST-001");
  for (const std::string& e : ok.errors) UNSCOPED_INFO(e);
  REQUIRE(ok.tv.has_value());
  REQUIRE(ok.tv->cases.size() == 1);
  CHECK(ok.tv->cases[0].expected.find("y_hex") == nullptr);  // twins are folded into their key
  CHECK(ok.tv->cases[0].tolerance_of("n").mode == tv::Mode::kExact);

  const std::string good = kGood;
  CHECK_FALSE(load_errors(replace(good, "y_hex = \"0x1.e8b4090df967dp-1\"\n", "")).empty());              // twin missing
  CHECK_FALSE(load_errors(replace(good, "0x1.e8b4090df967dp-1", "0x1.e8b4090df967ep-1")).empty());       // twin bits
  CHECK_FALSE(load_errors(replace(good, "tag = \"D\"", "tag = \"D\"\nrunner = \"ENGINE\"")).empty());     // meta key
  CHECK_FALSE(load_errors(replace(good, "id = \"TV-TST-001\"", "id = \"TV-TST-002\"")).empty());          // id
  CHECK_FALSE(load_errors(replace(good, "basis = \"EXACT\"\n", "")).empty());                             // basis
  CHECK_FALSE(load_errors(replace(good, "mode = \"EXACT\"\nbasis = \"EXACT\"",
                                  "y = { mode = \"EXACT\", basis = \"EXACT\" }")).empty());              // key n
  CHECK_FALSE(load_errors(replace(good, "mode = \"EXACT\"", "mode = \"TOL\"\nabs = 1e-8")).empty());     // twin + TOL
  CHECK_FALSE(load_errors(replace(good, "[case.input]", "[case.inputs]")).empty());                      // case key
  CHECK_FALSE(load_errors(good + "\n[[data]]\npath = \"tools/x.json\"\nsha256 = \"0\"\nformat = \"JSON\"\n").empty());
}

TEST_CASE("the generator digest requires 64 lowercase hexadecimal digits", "[TV][harness]") {
  const std::string zeros(64, '0');
  CHECK(load_errors(replace(kGood, zeros, std::string(64, 'f'))).empty());
  for (char bad : {'g', 'A'}) {
    CHECK_FALSE(load_errors(replace(kGood, zeros, std::string(63, '0') + bad)).empty());
  }
}

TEST_CASE("judge requires exactly the expected key set", "[TV][harness]") {
  const std::filesystem::path dir = write_tv("TV-TST-001", kGood);
  const tv::LoadResult r = tv::load_tv(dir, "TV-TST-001");
  REQUIRE(r.tv.has_value());
  const tv::Case& c = r.tv->cases[0];
  // 1 pass, 0 fail, -1 no verdict for the key
  const auto verdict = [](const std::vector<tv::KeyVerdict>& v, const std::string& key) {
    for (const tv::KeyVerdict& k : v)
      if (k.key == key) return k.pass ? 1 : 0;
    return -1;
  };
  std::vector<std::pair<std::string, sim::serial::TomlValue>> act;
  act.emplace_back("y", sim::serial::TomlValue::real(0x1.e8b4090df967dp-1));
  auto v = tv::judge(c, act);
  REQUIRE(v.size() == 2);
  CHECK(verdict(v, "y") == 1);
  CHECK(verdict(v, "n") == 0);  // missing
  act.emplace_back("n", sim::serial::TomlValue::integer(3));
  act.emplace_back("extra", sim::serial::TomlValue::integer(0));
  v = tv::judge(c, act);
  REQUIRE(v.size() == 3);
  CHECK(verdict(v, "y") == 1);
  CHECK(verdict(v, "n") == 1);
  CHECK(verdict(v, "extra") == 0);  // a key the case does not expect
  act.pop_back();
  act[0].second = sim::serial::TomlValue::real(std::nextafter(0x1.e8b4090df967dp-1, 1.0));
  v = tv::judge(c, act);
  CHECK(verdict(v, "y") == 0);  // EXACT: one ulp off fails
}

TEST_CASE("TvFile::repo_file reads product files of the tree and refuses other paths", "[TV][harness]") {
  const tv::LoadResult r = tv::load_tv(tvt::vectors_dir(), "TV-LOG-006");
  REQUIRE(r.tv.has_value());
  CHECK(r.tv->repo_root == tvt::vectors_dir().parent_path().parent_path());
  const std::string schema = r.tv->repo_file("schemas/manifest.schema.json");
  CHECK(schema.rfind("{", 0) == 0);
  CHECK_THROWS_AS(r.tv->repo_file("../outside.txt"), tv::TvError);
  CHECK_THROWS_AS(r.tv->repo_file("/schemas/manifest.schema.json"), tv::TvError);
  CHECK_THROWS_AS(r.tv->repo_file("schemas/no_such_file.json"), tv::TvError);
}

TEST_CASE("EQ-02-008 checker: categories, suffixes and the rule cases outside TV-ARC-005", "[TV][harness]") {
  namespace arch = sim::test::arch;
  CHECK(arch::category_of("Time") == arch::FieldCategory::kTime);
  CHECK(arch::category_of("Vec<6>") == arch::FieldCategory::kReal);
  CHECK(arch::category_of("Mat<6,6>") == arch::FieldCategory::kReal);
  CHECK(arch::category_of("TrackId") == arch::FieldCategory::kOther);
  CHECK(arch::unit_suffix("kgpm2") == "_kgpm2");
  CHECK(arch::unit_suffix("-").empty());
  CHECK(arch::unit_suffix("deg").empty());
  CHECK(arch::rule_suffix("rcs_dbsm") == "_dbsm");   // the longest suffix wins over _s
  CHECK(arch::rule_suffix("_m").empty());            // at least one character before the suffix
  CHECK(arch::rule_suffix("a_mps2") == "_mps2");
  CHECK(arch::field_name_ok("rcs_dbsm", arch::FieldCategory::kReal, "dbsm"));
  CHECK_FALSE(arch::field_name_ok("snr__lin", arch::FieldCategory::kReal, "-"));   // empty segment
  CHECK_FALSE(arch::field_name_ok("snr_lin_", arch::FieldCategory::kReal, "-"));   // trailing underscore
  CHECK_FALSE(arch::field_name_ok("range_km", arch::FieldCategory::kReal, "km"));  // km is not a boundary unit
  CHECK_FALSE(arch::field_name_ok("t_us", arch::FieldCategory::kTime, "s"));       // Time is in microseconds
  CHECK_FALSE(arch::field_name_ok("count_m", arch::FieldCategory::kOther, "-"));   // integers carry no unit suffix
  CHECK(arch::field_name_ok("p_ecef_m", arch::FieldCategory::kReal, "m"));
}