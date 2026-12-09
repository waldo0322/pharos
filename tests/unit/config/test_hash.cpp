// SPDX-License-Identifier: MIT
// tests/unit/config/test_hash.cpp: TV-SCN-001 (H_cfg, CH10 10.1.9), TV-SCN-002 (number spelling of the resolved
// file and of JCS, 10.1.8 rule 4) and TV-ARC-001 (h_cfg, CH02 2.8.6), through the config unit's hash and writer.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

#include "core/config/hash.hpp"
#include "core/config/writer.hpp"
#include "core/serial/toml_tree.hpp"
#include "unit/config/config_test_util.hpp"

namespace {

using namespace cfgtest;
using sim::serial::TomlValue;

TomlValue parse(std::string_view text) {
  auto r = sim::serial::parse_toml(text);
  INFO((r.issues.empty() ? std::string() : r.issues.front().detail));
  REQUIRE(r.ok());
  return r.root;
}

std::string h_cfg_of(std::string_view text) { return cfg::config_hash(parse(text), cfg::hash_exclusions(schema())); }

constexpr std::string_view kTV1 = R"(
[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TV-001"
title = "test vector one"

[run]
master_seed = 9223372036854775807
index = 7
end_us = 180_000_000

[models]
MDL-RAD-LOOKCOMB-v1 = "NCI"
MDL-RRM-SEARCH-v1 = "NONE"

[radar_control]
pfa_lin = 1e-6

[track_class.aircraft]
dwells = 2
weight = 1.0

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [1000000]
k = [2]

[[target]]
id = 0
name = "t1"
kind = "AIRCRAFT-SEGMENTS"
label = "display only"
spawn_us = 0
rcs_mean_m2 = 1.0
cue_range_m = 2.0e5
segments.x0_m = -29460.0
segments.y0_m = 72940.0
segments.alt_m = 1260.0
segments.speed_mps = 290.0
segments.course_deg = 153.35
segments.a_h = [[59570000, 0.0], [61470000, -19.6133]]

[logging]
level = "L3"
)";

constexpr std::string_view kTV1B = R"(# TV1B: same meaning as TV1, different spelling
[[target]]
segments = { a_h = [[59_570_000, 0e0], [61_470_000, -1.96133e1]], course_deg = 153.35, speed_mps = 2.9e2, alt_m = 1.26e3, y0_m = 7.294e4, x0_m = -2.946e4 }
cue_range_m = 200000.0
rcs_mean_m2 = 1e0
spawn_us = 0x0
kind = "AIRCRAFT-SEGMENTS"
name = "t1"
id = 0
label = "other label"

[logging]
level = "L1"

[track_class]
aircraft = { weight = 1e0, dwells = 0x2 }

[alg]
edf = { aircraft = { k = [0b10], period_us = [1_000_000], band_edges_m = [-0.0] } }

[radar_control]
pfa_lin = 0.000001

[models]
"MDL-RRM-SEARCH-v1" = "NONE"
MDL-RAD-LOOKCOMB-v1 = "NCI"

[run]
end_us = 0xABA9500
index = 3
master_seed = 1

[meta]
description = "different text"
id = "SCN-OTHER"
format_version = "1.0"
kind = "SCENARIO"
)";

constexpr std::string_view kTV1Jcs =
    R"({"alg":{"edf":{"aircraft":{"band_edges_m":[0],"k":["2"],"period_us":["1000000"]}}},"meta":{"format_version":"1.0","kind":"SCENARIO"},"models":{"MDL-RAD-LOOKCOMB-v1":"NCI","MDL-RRM-SEARCH-v1":"NONE"},"radar_control":{"pfa_lin":0.000001},"run":{"end_us":"180000000"},"target":[{"cue_range_m":200000,"id":"0","kind":"AIRCRAFT-SEGMENTS","name":"t1","rcs_mean_m2":1,"segments":{"a_h":[["59570000",0],["61470000",-19.6133]],"alt_m":1260,"course_deg":153.35,"speed_mps":290,"x0_m":-29460,"y0_m":72940},"spawn_us":"0"}],"track_class":{"aircraft":{"dwells":"2","weight":1}}})";

std::string with(std::string_view base, std::string_view from, std::string_view to) {
  std::string s(base);
  replace(s, from, to);
  return s;
}

double from_bits(std::uint64_t b) { return std::bit_cast<double>(b); }

}  // namespace

TEST_CASE("the hash exclusion set X is the CH10 10.1.9 list", "[config][hash]") {
  const auto x = cfg::hash_exclusions(schema());
  for (std::string_view p : {"meta.title", "meta.description", "meta.id", "meta.presets", "meta.resolution",
                             "meta.resolved_from", "meta.generator", "meta.campaign.id", "meta.campaign.cell",
                             "meta.campaign.run", "run.master_seed", "run.index", "logging.level", "policy.name",
                             "target.label", "target_group.label", "target.origin.*", "target.derived.*",
                             "axis.name", "arm.label"}) {
    INFO(p);
    CHECK(std::find(x.begin(), x.end(), p) != x.end());
  }
  // meta.purpose changes the accepted input and the exploratory mark, so it is hashed (10.1.6, 10.1.9).
  CHECK(std::find(x.begin(), x.end(), "meta.purpose") == x.end());
}

TEST_CASE("TV-SCN-001: TV1, TV1B, TV1C, TV1D configuration hashes", "[config][hash][TV-SCN-001][TST-SCN-005]") {
  const auto x = cfg::hash_exclusions(schema());
  CHECK(cfg::canonical_json(parse(kTV1), x) == kTV1Jcs);
  CHECK(h_cfg_of(kTV1) == "d7b8592f5c02e474d98880beb348a048c1bf896facc082dd6f78368ab73e993e");
  CHECK(h_cfg_of(kTV1B) == "d7b8592f5c02e474d98880beb348a048c1bf896facc082dd6f78368ab73e993e");
  CHECK(h_cfg_of(with(kTV1, "pfa_lin = 1e-6", "pfa_lin = 1.0000000000000002e-6")) ==
        "ac82479c37b0d3acc300ac7a252ca25c597b3108cbebdfaf48f1c4c97560ab67");
  CHECK(h_cfg_of(with(kTV1, "dwells = 2", "dwells = 2.0")) ==
        "58777fcefc9d91cb2359f96b5a8a131d0f85ee0a6e2e4642a05e2b2da70ee79e");
}

TEST_CASE("TV-SCN-002: JCS and resolved-file spelling of 16 binary64 values", "[config][hash][writer][TV-SCN-002][TST-SCN-006]") {
  struct Row {
    double x;
    std::string_view jcs, to_chars, toml;
  };
  // Row 12: the to_chars and TOML cells are CH12 TV-LOG-001's exact-integer spelling; the spec cells
  // 123456789012345680000 / 123456789012345680000.0 are checked as wrong below.
  const Row rows[] = {
      {0.1, "0.1", "0.1", "0.1"},
      {1e-7, "1e-7", "1e-07", "1e-07"},
      {1e-6, "0.000001", "1e-06", "1e-06"},
      {1e-4, "0.0001", "1e-04", "1e-04"},
      {2.5e-6, "0.0000025", "2.5e-06", "2.5e-06"},
      {4.0, "4", "4", "4.0"},
      {100.0, "100", "100", "100.0"},
      {-0.0, "0", "-0", "0.0"},
      {1e16, "10000000000000000", "1e+16", "1e+16"},
      {1e20, "100000000000000000000", "1e+20", "1e+20"},
      {1e21, "1e+21", "1e+21", "1e+21"},
      {from_bits(0x441ac53a7e04bcdaULL), "123456789012345680000", "123456789012345683968", "123456789012345683968.0"},
      {7 * 9.80665, "68.64654999999999", "68.64654999999999", "68.64654999999999"},
      {68.64655, "68.64655", "68.64655", "68.64655"},
      {5e-324, "5e-324", "5e-324", "5e-324"},
      {std::numeric_limits<double>::max(), "1.7976931348623157e+308", "1.7976931348623157e+308",
       "1.7976931348623157e+308"},
  };
  for (const Row& r : rows) {
    INFO(r.toml);
    char buf[64];
    const auto res = std::to_chars(buf, buf + sizeof buf, r.x);
    CHECK(std::string_view(buf, static_cast<std::size_t>(res.ptr - buf)) == r.to_chars);
    TomlValue t;
    t.set("x", TomlValue::real(r.x));
    CHECK(cfg::canonical_json(t, {}) == "{\"x\":" + std::string(r.jcs) + "}");
    // The resolved-file writer (10.1.8 rule 4) and the bit-exact re-read (REQ-SCN-006).
    TomlValue tree;
    tree.set("radar_control", TomlValue()).set("pfa_lin", TomlValue::real(r.x));
    const std::string text = cfg::write_canonical(tree, kVersion);
    CHECK(text.find("pfa_lin = " + std::string(r.toml) + "\n") != std::string::npos);
    const TomlValue back = parse(text);
    const double y = back.find_path("radar_control.pfa_lin")->as_float();
    CHECK(std::bit_cast<std::uint64_t>(y) == std::bit_cast<std::uint64_t>(r.x == 0.0 ? 0.0 : r.x));
  }
  TomlValue ints;
  ints.set("a", TomlValue::integer(0));
  ints.set("b", TomlValue::integer(-3));
  ints.set("c", TomlValue::integer(9223372036854775807));
  CHECK(cfg::canonical_json(ints, {}) == R"({"a":"0","b":"-3","c":"9223372036854775807"})");
}

// The two printed cells of row 12 that contradict CH12 EQ-12-001, TV-LOG-001 and CH10 10.1.8 rule 4.
// Each is an expected failure of its own, so that either one starting to pass shows as a failure.
TEST_CASE("TV-SCN-002 row 12 to_chars cell as printed", "[config][hash][TV-SCN-002][!shouldfail]") {
  char buf[64];
  const auto res = std::to_chars(buf, buf + sizeof buf, from_bits(0x441ac53a7e04bcdaULL));
  CHECK(std::string_view(buf, static_cast<std::size_t>(res.ptr - buf)) == "123456789012345680000");
}

TEST_CASE("TV-SCN-002 row 12 TOML cell as printed", "[config][hash][TV-SCN-002][!shouldfail]") {
  TomlValue tree;
  tree.set("radar_control", TomlValue()).set("pfa_lin", TomlValue::real(from_bits(0x441ac53a7e04bcdaULL)));
  CHECK(cfg::write_canonical(tree, kVersion).find("pfa_lin = 123456789012345680000.0\n") != std::string::npos);
}

namespace {

constexpr std::string_view kArcA = R"(
[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TV-ARC"
resolution = "CONFIG"

[run]
master_seed = 9007199254740993
index = 7
end_us = 60_000_000

[models]
MDL-RAD-LOOKCOMB-v1 = "NCI"

[radar_control]
pfa_lin = 1e-06

[logging]
level = "L1"

[track_class.aircraft]
dwells = 3
weight = 2.0
band_edges_m = [0.0, 80000.0]
label = ")" "\xED\x95\xAD\xEA\xB3\xB5\xEA\xB8\xB0" R"("
)";

// A2: sections and keys reordered, comments, CRLF, 0x3, 8.0e4, 0.000001, digit separators, \U escapes.
constexpr std::string_view kArcA2 =
    "# same values, other spelling\r\n[track_class.aircraft]\r\nlabel = \"\\U0000D56D\\U0000ACF5\\U0000AE30\"\r\n"
    "band_edges_m = [0.0, 8.0e4]\r\nweight = 2.0\r\ndwells = 0x3\r\n\r\n[logging]\r\nlevel = \"L1\"\r\n\r\n"
    "[radar_control]\r\npfa_lin = 0.000001 # comment\r\n\r\n[models]\r\nMDL-RAD-LOOKCOMB-v1 = \"NCI\"\r\n\r\n"
    "[run]\r\nend_us = 60_000_000\r\nindex = 7\r\nmaster_seed = 9_007_199_254_740_993\r\n\r\n[meta]\r\n"
    "resolution = \"CONFIG\"\r\nid = \"SCN-TV-ARC\"\r\nformat_version = \"1.0\"\r\nkind = \"SCENARIO\"\r\n";

constexpr std::string_view kArcAJcs =
    "{\"logging\":{\"level\":\"L1\"},\"meta\":{\"format_version\":\"1.0\",\"id\":\"SCN-TV-ARC\",\"kind\":\"SCENARIO\","
    "\"resolution\":\"CONFIG\"},\"models\":{\"MDL-RAD-LOOKCOMB-v1\":\"NCI\"},\"radar_control\":{\"pfa_lin\":0.000001},"
    "\"run\":{\"end_us\":\"60000000\",\"index\":\"7\",\"master_seed\":\"9007199254740993\"},\"track_class\":{\"aircraft\":"
    "{\"band_edges_m\":[0,80000],\"dwells\":\"3\",\"label\":\"\xED\x95\xAD\xEA\xB3\xB5\xEA\xB8\xB0\",\"weight\":2}}}";

// Case D: the rejected mapping of integers to JSON numbers.
TomlValue ints_to_reals(TomlValue v) {
  if (v.is_int()) return TomlValue::real(static_cast<double>(v.as_int()));
  if (v.is_array()) {
    for (TomlValue& e : v.as_array()) e = ints_to_reals(e);
  }
  if (v.is_table()) {
    for (sim::serial::TomlMember& m : v.as_table()) m.value = ints_to_reals(m.value);
  }
  return v;
}

}  // namespace

TEST_CASE("TV-ARC-001: h_cfg of A, A2, B, C, D (CH02 EQ-02-002)", "[config][hash][TV-ARC-001]") {
  CHECK(cfg::canonical_json(parse(kArcA), {}) == kArcAJcs);
  CHECK(cfg::canonical_json(parse(kArcA), {}).size() == 363);
  CHECK(cfg::full_config_hash(parse(kArcA)) == "9a11a3e5b8950b719755c6b281a1e8f3d7eee93bf2d5d0bf96dd43aadf98ef3b");
  CHECK(cfg::full_config_hash(parse(kArcA2)) == "9a11a3e5b8950b719755c6b281a1e8f3d7eee93bf2d5d0bf96dd43aadf98ef3b");
  const std::string b = with(kArcA, "master_seed = 9007199254740993", "master_seed = 9007199254740992");
  CHECK(cfg::full_config_hash(parse(b)) == "160b9f1fe82977c9185a89a855ed8a07dd22ee220becac7fdda518ad285fd4ce");
  CHECK(cfg::full_config_hash(parse(with(kArcA, "dwells = 3", "dwells = 3.0"))) ==
        "bdfd55b235cc173975e5b9036947126cbe5e18937fce993c147a77db4f1d6a1f");
  const std::string da = cfg::full_config_hash(ints_to_reals(parse(kArcA)));
  const std::string db = cfg::full_config_hash(ints_to_reals(parse(b)));
  CHECK(da == db);
  CHECK(da == "66da6a6cc7881fc0743f3a51068b4da94f812d14484338a3aa45750c2deeb798");
}
