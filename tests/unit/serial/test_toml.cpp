// SPDX-License-Identifier: MIT
// tests/unit/serial/test_toml.cpp: toml++ -> own tree, J (CH10 EQ-10-002), JCS hashes of TOML input, S0 rules.
//   TV-ARC-001 (CH02 2.8.6, EQ-02-002), TV-ARC-002 (CH02 2.8.2, EQ-02-001), TV-SCN-001 (CH10 10.1.9, EQ-10-003),
//   TV-SCN-012 S0 rows 1 - 6 (CH10 10.5.3), and the TOML value text of CH10 10.1.8 rule 4.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"
#include "serial_test_util.hpp"

using sim::serial::TomlValue;
using sim::serial::Value;
using serial_test::sha_hex;

namespace {

TomlValue parse_ok(std::string_view text) {
  auto r = sim::serial::parse_toml(text);
  INFO("first issue: " << (r.issues.empty() ? std::string() : std::string(r.issues[0].rule) + " " + r.issues[0].detail));
  REQUIRE(r.ok());
  return std::move(r.root);
}

std::string jcs_of_toml(std::string_view text) { return serial_test::jcs_text(sim::serial::to_json(parse_ok(text))); }

// The rejected alternative of TV-ARC-001 case D: integers mapped to JSON numbers instead of strings.
Value to_json_numbers(const TomlValue& v) {
  switch (v.kind()) {
    case sim::serial::TomlKind::kInt: return Value::number(static_cast<double>(v.as_int()));
    case sim::serial::TomlKind::kArray: {
      sim::serial::Array a;
      for (const TomlValue& e : v.as_array()) a.push_back(to_json_numbers(e));
      return Value::array(std::move(a));
    }
    case sim::serial::TomlKind::kTable: {
      sim::serial::Object o;
      for (const auto& m : v.as_table()) o.push_back(sim::serial::Member{m.key, to_json_numbers(m.value)});
      return Value::object(std::move(o));
    }
    default: return sim::serial::to_json(v);
  }
}

// ------------------------------------------------------------------------------------------- TV-ARC-001 inputs

// CH02 2.8.6, input A as printed.
constexpr std::string_view kArcA =
    "[meta]\n"
    "kind = \"SCENARIO\"\n"
    "format_version = \"1.0\"\n"
    "id = \"SCN-TV-ARC\"\n"
    "resolution = \"CONFIG\"\n"
    "\n"
    "[run]\n"
    "master_seed = 9007199254740993\n"
    "index = 7\n"
    "end_us = 60_000_000\n"
    "\n"
    "[models]\n"
    "MDL-RAD-LOOKCOMB-v1 = \"NCI\"\n"
    "\n"
    "[radar_control]\n"
    "pfa_lin = 1e-06\n"
    "\n"
    "[logging]\n"
    "level = \"L1\"\n"
    "\n"
    "[track_class.aircraft]\n"
    "dwells = 3\n"
    "weight = 2.0\n"
    "band_edges_m = [0.0, 80000.0]\n"
    "label = \"\\uD56D\\uACF5\\uAE30\"\n";

// Case A2 as described in the table: sections and keys reordered, comments, CRLF, 0x3, 8.0e4, 0.000001,
// 9_007_199_254_740_993 and the label in eight-digit \U escapes (the generator's text, tv_arc_cfg.py / tv_arc_set2.py).
constexpr std::string_view kArcA2 =
    "# comment lines do not enter the hash\r\n"
    "[track_class.aircraft]\r\n"
    "label = \"\\U0000D56D\\U0000ACF5\\U0000AE30\"\r\n"
    "band_edges_m = [ 0.0 , 8.0e4 ]\r\n"
    "weight = 2.0\r\n"
    "dwells = 0x3\r\n"
    "[radar_control]\r\n"
    "pfa_lin = 0.000001\r\n"
    "[logging]\r\n"
    "level = \"L1\"\r\n"
    "[models]\r\n"
    "MDL-RAD-LOOKCOMB-v1 = \"NCI\"\r\n"
    "[run]\r\n"
    "end_us = 60000000\r\n"
    "index = 7\r\n"
    "master_seed = 9_007_199_254_740_993\r\n"
    "[meta]\r\n"
    "resolution = \"CONFIG\"\r\n"
    "id = \"SCN-TV-ARC\"\r\n"
    "format_version = \"1.0\"\r\n"
    "kind = \"SCENARIO\"\r\n";

std::string replace_once(std::string_view text, std::string_view from, std::string_view to) {
  std::string s(text);
  const auto p = s.find(from);
  REQUIRE(p != std::string::npos);
  s.replace(p, from.size(), to);
  return s;
}

}  // namespace

TEST_CASE("TV-ARC-001: configuration hash h_cfg = SHA256(JCS(J(C))) (EQ-02-002)", "[serial][TV-ARC-001]") {
  // label = U+D56D U+ACF5 U+AE30, hashed as its 9 UTF-8 bytes (the table prints them as \u escapes)
  const std::string expected_a =
      "{\"logging\":{\"level\":\"L1\"},\"meta\":{\"format_version\":\"1.0\",\"id\":\"SCN-TV-ARC\",\"kind\":\"SCENARIO\","
      "\"resolution\":\"CONFIG\"},\"models\":{\"MDL-RAD-LOOKCOMB-v1\":\"NCI\"},\"radar_control\":{\"pfa_lin\":0.000001},"
      "\"run\":{\"end_us\":\"60000000\",\"index\":\"7\",\"master_seed\":\"9007199254740993\"},\"track_class\":"
      "{\"aircraft\":{\"band_edges_m\":[0,80000],\"dwells\":\"3\",\"label\":\"\xED\x95\xAD\xEA\xB3\xB5\xEA\xB8\xB0\","
      "\"weight\":2}}}";
  const std::string a = jcs_of_toml(kArcA);
  CHECK(a == expected_a);
  CHECK(a.size() == 363);
  CHECK(sha_hex(a) == "9a11a3e5b8950b719755c6b281a1e8f3d7eee93bf2d5d0bf96dd43aadf98ef3b");

  SECTION("A2: same values, other spelling") {
    CHECK(sha_hex(jcs_of_toml(kArcA2)) == "9a11a3e5b8950b719755c6b281a1e8f3d7eee93bf2d5d0bf96dd43aadf98ef3b");
  }
  SECTION("B: master_seed = 2^53") {
    const std::string b = replace_once(kArcA, "master_seed = 9007199254740993", "master_seed = 9007199254740992");
    CHECK(sha_hex(jcs_of_toml(b)) == "160b9f1fe82977c9185a89a855ed8a07dd22ee220becac7fdda518ad285fd4ce");
  }
  SECTION("C: dwells = 3.0") {
    const std::string c = replace_once(kArcA, "dwells = 3", "dwells = 3.0");
    CHECK(sha_hex(jcs_of_toml(c)) == "bdfd55b235cc173975e5b9036947126cbe5e18937fce993c147a77db4f1d6a1f");
  }
  SECTION("D: integers as JSON numbers (rejected alternative) make A and B collide") {
    const std::string b = replace_once(kArcA, "master_seed = 9007199254740993", "master_seed = 9007199254740992");
    const std::string ja = serial_test::jcs_text(to_json_numbers(parse_ok(kArcA)));
    const std::string jb = serial_test::jcs_text(to_json_numbers(parse_ok(b)));
    CHECK(ja == jb);
    CHECK(sha_hex(ja) == "66da6a6cc7881fc0743f3a51068b4da94f812d14484338a3aa45750c2deeb798");
  }
}

TEST_CASE("TV-ARC-001 cross-check: TV-LOG-002 row 1 by the same rule", "[serial][TV-ARC-001]") {
  // CH02 2.8.6 last bullet: 396 bytes, 6dc0e38a... (the input itself is in test_jcs.cpp, TV-LOG-002).
  const Value v = serial_test::parse_or_throw(
      "{\"run\": {\"master_seed\": \"20261023\", \"index\": \"7\"}, \"radar\": {\"dwell_time_us\": \"1000\", \"pfa\": 1e-06,"
      " \"nci\": {\"angle_var\": \"INTEGRATED-SNR\"}}, \"logging\": {\"level\": \"L1\", \"compress\": \"NONE\"},"
      " \"target\": [{\"rcs_mean_m2\": 1.0, \"cue_range_m\": 135000.0, \"name\": \"A\xc3\xa9\\\"x\"}], \"evaluation\":"
      " {\"lost\": {\"bw_source\": \"MODEL\"}, \"misassoc_count\": \"3\"}, \"z_float_examples\": [1e21, 1e20, 1e-7,"
      " 0.000001, 100.0, -0.0, 5e-324, 0.1, 123456.789]}");
  const std::string j = serial_test::jcs_text(v);
  CHECK(j.size() == 396);
  CHECK(sha_hex(j) == "6dc0e38a435088f025a03b149b735ea6ac46ef17369a81f572353d35c39e00a7");
}

// ------------------------------------------------------------------------------------------- TV-ARC-002

namespace {

// Registry inputs of TV-ARC-002 (CH02 2.8.2): the shortened 2.8.1 example and the model-data file, written out as in
// the generator tv_arc_registry.py (the spec describes them in prose and prints the resulting JCS text in full).
constexpr std::string_view kRadV1 =
    "[meta]\n"
    "kind = \"REGISTRY\"\n"
    "format_version = \"1.0\"\n"
    "area = \"RAD\"\n"
    "\n"
    "[[entry]]\n"
    "id = \"MDL-RAD-DWELL-v1\"\n"
    "version = 1\n"
    "title = \"Dwell length, dwell-set size and set interval\"\n"
    "role = \"WORLD\"\n"
    "result_impact = \"RESULT\"\n"
    "status = \"ACTIVE\"\n"
    "basis = \"SOURCE\"\n"
    "default_variant = \"BLAIR\"\n"
    "\n"
    "[[entry.variant]]\n"
    "name = \"BLAIR\"\n"
    "source = \"blair1996tr, p. 2-1\"\n"
    "tag = \"P\"\n"
    "\n"
    "[[entry.param]]\n"
    "key = \"radar.dwell_time_us\"\n"
    "type = \"int64\"\n"
    "unit = \"us\"\n"
    "default = 1000\n"
    "range = \"1000\"\n"
    "tag = \"P\"\n";

// Case B: comments, key order, 0x1, 1_000, indentation, CRLF.
constexpr std::string_view kRadV2 =
    "# Registry file of area RAD (comments are not hashed)\r\n"
    "[meta]\r\nformat_version = \"1.0\"\r\narea = \"RAD\"\r\nkind = \"REGISTRY\"\r\n\r\n"
    "[[entry]]\r\nstatus = \"ACTIVE\"\r\nid = \"MDL-RAD-DWELL-v1\"\r\nversion = 0x1\r\n"
    "title = \"Dwell length, dwell-set size and set interval\"\r\nbasis = \"SOURCE\"\r\n"
    "role = \"WORLD\"\r\nresult_impact = \"RESULT\"\r\ndefault_variant = \"BLAIR\"\r\n"
    "  [[entry.variant]]\r\n  tag = \"P\"\r\n  name = \"BLAIR\"\r\n  source = \"blair1996tr, p. 2-1\"\r\n"
    "  [[entry.param]]\r\n  key = \"radar.dwell_time_us\"\r\n  default = 1_000\r\n  type = \"int64\"\r\n"
    "  unit = \"us\"\r\n  range = \"1000\"\r\n  tag = \"P\"\r\n";

constexpr std::string_view kDataV1 =
    "[meta]\n"
    "kind = \"MODEL-DATA\"\n"
    "format_version = \"1.0\"\n"
    "[table]\n"
    "x_m = [0.0, 1500.5]\n";

// EQ-02-001: blob = UTF8(JCS({path(f): J(T(f))})), H_reg = SHA256(blob).
std::string registry_blob(const std::vector<std::pair<std::string, std::string_view>>& files) {
  Value obj = Value::object();
  for (const auto& [path, text] : files) obj.set(path, sim::serial::to_json(parse_ok(text)));
  return serial_test::jcs_text(obj);
}

}  // namespace

TEST_CASE("TV-ARC-002: registry hash H_reg (EQ-02-001), four cases", "[serial][TV-ARC-002]") {
  const std::string expected_a =
      "{\"registry/data/tv_table.toml\":{\"meta\":{\"format_version\":\"1.0\",\"kind\":\"MODEL-DATA\"},\"table\":"
      "{\"x_m\":[0,1500.5]}},\"registry/rad.toml\":{\"entry\":[{\"basis\":\"SOURCE\",\"default_variant\":\"BLAIR\","
      "\"id\":\"MDL-RAD-DWELL-v1\",\"param\":[{\"default\":\"1000\",\"key\":\"radar.dwell_time_us\",\"range\":\"1000\","
      "\"tag\":\"P\",\"type\":\"int64\",\"unit\":\"us\"}],\"result_impact\":\"RESULT\",\"role\":\"WORLD\",\"status\":"
      "\"ACTIVE\",\"title\":\"Dwell length, dwell-set size and set interval\",\"variant\":[{\"name\":\"BLAIR\",\"source\":"
      "\"blair1996tr, p. 2-1\",\"tag\":\"P\"}],\"version\":\"1\"}],\"meta\":{\"area\":\"RAD\",\"format_version\":\"1.0\","
      "\"kind\":\"REGISTRY\"}}}";
  const std::string a = registry_blob({{"registry/rad.toml", kRadV1}, {"registry/data/tv_table.toml", kDataV1}});
  CHECK(a == expected_a);
  CHECK(a.size() == 583);
  CHECK(sha_hex(a) == "4d0d560d25f93337e90545b10ee5af937191eef33b9fcd1ef7d73a3cd498fb4b");

  const std::string b = registry_blob({{"registry/data/tv_table.toml", kDataV1}, {"registry/rad.toml", kRadV2}});
  CHECK(b.size() == 583);
  CHECK(b == a);

  const std::string c_text = replace_once(kRadV1, "default = 1000", "default = 1001");
  const std::string c = registry_blob({{"registry/rad.toml", c_text}, {"registry/data/tv_table.toml", kDataV1}});
  CHECK(c.size() == 583);
  CHECK(sha_hex(c) == "76720f7438771fa7de5e5cd38a3038d5f4761acdbc88ae616a7992ea6c8565e6");

  const std::string d = registry_blob({{"registry/rad.toml", kRadV1}});
  CHECK(d.size() == 472);
  CHECK(sha_hex(d) == "612776150c8d71c05282909cc9d02ad503875c2628df1dd964b0e1ab063c5bf8");
}

// ------------------------------------------------------------------------------------------- TV-SCN-001

namespace {

// CH10 10.1.9, TV1 as printed.
constexpr std::string_view kTv1 =
    "[meta]\n"
    "kind = \"SCENARIO\"\n"
    "format_version = \"1.0\"\n"
    "id = \"SCN-TV-001\"\n"
    "title = \"test vector one\"\n"
    "\n"
    "[run]\n"
    "master_seed = 9223372036854775807\n"
    "index = 7\n"
    "end_us = 180_000_000\n"
    "\n"
    "[models]\n"
    "MDL-RAD-LOOKCOMB-v1 = \"NCI\"\n"
    "MDL-RRM-SEARCH-v1 = \"NONE\"\n"
    "\n"
    "[radar_control]\n"
    "pfa_lin = 1e-6\n"
    "\n"
    "[track_class.aircraft]\n"
    "dwells = 2\n"
    "weight = 1.0\n"
    "\n"
    "[alg.edf.aircraft]\n"
    "band_edges_m = [0.0]\n"
    "period_us = [1000000]\n"
    "k = [2]\n"
    "\n"
    "[[target]]\n"
    "id = 0\n"
    "name = \"t1\"\n"
    "kind = \"AIRCRAFT-SEGMENTS\"\n"
    "label = \"display only\"\n"
    "spawn_us = 0\n"
    "rcs_mean_m2 = 1.0\n"
    "cue_range_m = 2.0e5\n"
    "segments.x0_m = -29460.0\n"
    "segments.y0_m = 72940.0\n"
    "segments.alt_m = 1260.0\n"
    "segments.speed_mps = 290.0\n"
    "segments.course_deg = 153.35\n"
    "segments.a_h = [[59570000, 0.0], [61470000, -19.6133]]\n"
    "\n"
    "[logging]\n"
    "level = \"L3\"\n";

// CH10 10.1.9, TV1B as printed.
constexpr std::string_view kTv1b =
    "# TV1B: same meaning as TV1, different spelling\n"
    "[[target]]\n"
    "segments = { a_h = [[59_570_000, 0e0], [61_470_000, -1.96133e1]], course_deg = 153.35, speed_mps = 2.9e2, "
    "alt_m = 1.26e3, y0_m = 7.294e4, x0_m = -2.946e4 }\n"
    "cue_range_m = 200000.0\n"
    "rcs_mean_m2 = 1e0\n"
    "spawn_us = 0x0\n"
    "kind = \"AIRCRAFT-SEGMENTS\"\n"
    "name = \"t1\"\n"
    "id = 0\n"
    "label = \"other label\"\n"
    "\n"
    "[logging]\n"
    "level = \"L1\"\n"
    "\n"
    "[track_class]\n"
    "aircraft = { weight = 1e0, dwells = 0x2 }\n"
    "\n"
    "[alg]\n"
    "edf = { aircraft = { k = [0b10], period_us = [1_000_000], band_edges_m = [-0.0] } }\n"
    "\n"
    "[radar_control]\n"
    "pfa_lin = 0.000001\n"
    "\n"
    "[models]\n"
    "\"MDL-RRM-SEARCH-v1\" = \"NONE\"\n"
    "MDL-RAD-LOOKCOMB-v1 = \"NCI\"\n"
    "\n"
    "[run]\n"
    "end_us = 0xABA9500\n"
    "index = 3\n"
    "master_seed = 1\n"
    "\n"
    "[meta]\n"
    "description = \"different text\"\n"
    "id = \"SCN-OTHER\"\n"
    "format_version = \"1.0\"\n"
    "kind = \"SCENARIO\"\n";

// The hash-excluded keys X of CH10 10.1.9 (schema hash = false), in the pattern form of prune_paths.
constexpr std::string_view kX[] = {
    "meta.title", "meta.description", "meta.id", "meta.presets", "meta.resolution", "meta.resolved_from",
    "meta.generator", "meta.campaign", "run.master_seed", "run.index", "logging.*", "policy.name",
    "target.label", "target_group.label", "target.origin.*", "target.derived.*"};

std::string h_cfg_jcs(std::string_view toml) {
  Value v = sim::serial::to_json(parse_ok(toml));
  sim::serial::prune_paths(v, kX);
  return serial_test::jcs_text(v);
}

}  // namespace

TEST_CASE("TV-SCN-001: H_cfg = SHA256(JCS(J(C \\ X))) (EQ-10-003)", "[serial][TV-SCN-001][TST-SCN-005]") {
  const std::string expected =
      "{\"alg\":{\"edf\":{\"aircraft\":{\"band_edges_m\":[0],\"k\":[\"2\"],\"period_us\":[\"1000000\"]}}},\"meta\":"
      "{\"format_version\":\"1.0\",\"kind\":\"SCENARIO\"},\"models\":{\"MDL-RAD-LOOKCOMB-v1\":\"NCI\",\"MDL-RRM-SEARCH-v1\":"
      "\"NONE\"},\"radar_control\":{\"pfa_lin\":0.000001},\"run\":{\"end_us\":\"180000000\"},\"target\":[{\"cue_range_m\":"
      "200000,\"id\":\"0\",\"kind\":\"AIRCRAFT-SEGMENTS\",\"name\":\"t1\",\"rcs_mean_m2\":1,\"segments\":{\"a_h\":"
      "[[\"59570000\",0],[\"61470000\",-19.6133]],\"alt_m\":1260,\"course_deg\":153.35,\"speed_mps\":290,\"x0_m\":-29460,"
      "\"y0_m\":72940},\"spawn_us\":\"0\"}],\"track_class\":{\"aircraft\":{\"dwells\":\"2\",\"weight\":1}}}";
  const std::string j1 = h_cfg_jcs(kTv1);
  CHECK(j1 == expected);
  CHECK(sha_hex(j1) == "d7b8592f5c02e474d98880beb348a048c1bf896facc082dd6f78368ab73e993e");

  SECTION("TV1B: same meaning, other spelling") {
    CHECK(sha_hex(h_cfg_jcs(kTv1b)) == "d7b8592f5c02e474d98880beb348a048c1bf896facc082dd6f78368ab73e993e");
  }
  SECTION("TV1C: pfa_lin one ulp larger") {
    const std::string t = replace_once(kTv1, "pfa_lin = 1e-6", "pfa_lin = 1.0000000000000002e-6");
    CHECK(sha_hex(h_cfg_jcs(t)) == "ac82479c37b0d3acc300ac7a252ca25c597b3108cbebdfaf48f1c4c97560ab67");
  }
  SECTION("TV1D: dwells = 2.0") {
    const std::string t = replace_once(kTv1, "dwells = 2\n", "dwells = 2.0\n");
    CHECK(sha_hex(h_cfg_jcs(t)) == "58777fcefc9d91cb2359f96b5a8a131d0f85ee0a6e2e4642a05e2b2da70ee79e");
  }
}

// ------------------------------------------------------------------------------------------- TV-SCN-012 S0

namespace {

// CH10 10.7.6 SCN-ARC-SINGLE, the base file of TV-SCN-012.
constexpr std::string_view kArcSingle =
    "# SPDX-License-Identifier: MIT\n"
    "# scenarios/scn_arc_single.toml -- SCN-ARC-SINGLE\n"
    "# One aircraft on a constant-slant-range arc at 90 km: a 3 g turn toward the radar,\n"
    "# then a 5 g turn away from it. Look combining and RCS fluctuation keep their registry defaults.\n"
    "[meta]\n"
    "kind = \"SCENARIO\"\n"
    "format_version = \"1.0\"\n"
    "id = \"SCN-ARC-SINGLE\"\n"
    "title = \"Single aircraft on a constant-range arc (R = 90 km, k = 2, T = 1 s)\"\n"
    "purpose = \"EXPERIMENT\"\n"
    "\n"
    "[run]\n"
    "master_seed = 1101\n"
    "end_us = 180_000_000\n"
    "\n"
    "[models]\n"
    "MDL-RRM-SEARCH-v1 = \"NONE\"\n"
    "\n"
    "[track_class.aircraft]\n"
    "dwells = 2                  # declared k; equal to the EDF band k below (rule 11 of CFG_COMBINATION)\n"
    "\n"
    "[alg.edf.aircraft]\n"
    "band_edges_m = [0.0]\n"
    "period_us = [1_000_000]\n"
    "k = [2]\n"
    "\n"
    "[[target]]\n"
    "name = \"t1\"\n"
    "kind = \"AIRCRAFT-ARC\"\n"
    "spawn_us = 0\n"
    "rcs_mean_m2 = 1.0\n"
    "cue_range_rule = \"DECLARED\"  # the registry default is PD-LEVEL\n"
    "cue_range_m = 200_000.0\n"
    "arc.slant_range_m = 90_000.0\n"
    "arc.alt_m = 5000.0\n"
    "arc.speed_mps = 280.0\n"
    "arc.center_bearing_deg = 0.0\n"
    "arc.direction = \"CW\"\n"
    "arc.turns = [\n"
    "  { t_on_us = 40_000_000, n_g = 3.0, angle_deg = 360.0, side = \"TOWARD\" },\n"
    "  { t_on_us = 110_000_000, n_g = 5.0, angle_deg = 360.0, side = \"AWAY\" },\n"
    "]\n";

std::vector<std::string_view> rules_of(std::string_view text) {
  const auto r = sim::serial::parse_toml(text);
  std::vector<std::string_view> rules;
  for (const auto& i : r.issues) rules.push_back(i.rule);
  return rules;
}

}  // namespace

TEST_CASE("TV-SCN-012 S0 rows 1 - 6 (and the S0 part of rows 9, 10)", "[serial][TV-SCN-012]") {
  using V = std::vector<std::string_view>;
  const V bom = {sim::serial::kRuleBom};
  const V forbidden = {sim::serial::kRuleForbiddenType};
  const V syntax = {sim::serial::kRuleTomlSyntax};

  CHECK(rules_of(kArcSingle).empty());
  SECTION("#1 EF BB BF before the file") {
    CHECK(rules_of(std::string("\xEF\xBB\xBF") + std::string(kArcSingle)) == bom);
  }
  SECTION("#2 when = 2026-10-23 in [meta]") {
    const std::string t = replace_once(kArcSingle, "purpose = \"EXPERIMENT\"", "purpose = \"EXPERIMENT\"\nwhen = 2026-10-23");
    const auto r = sim::serial::parse_toml(t);
    REQUIRE(r.issues.size() == 1);
    CHECK(r.issues[0].rule == sim::serial::kRuleForbiddenType);
    CHECK(r.issues[0].path == "meta.when");
    CHECK(r.issues[0].pos.line == 11);
    CHECK(r.issues[0].pos.column == 1);
  }
  SECTION("#3 pfa_lin = inf, nan, 1e400") {
    for (const char* v : {"inf", "nan", "1e400", "-1e400", "+inf", "-nan"}) {
      INFO(v);
      const std::string t = replace_once(kArcSingle, "[run]", std::string("[radar_control]\npfa_lin = ") + v + "\n\n[run]");
      CHECK(rules_of(t) == forbidden);
    }
  }
  SECTION("#4 end_us twice in [run]") {
    CHECK(rules_of(replace_once(kArcSingle, "end_us = 180_000_000", "end_us = 180_000_000\nend_us = 180_000_000")) == syntax);
  }
  SECTION("#5 [target] table before [[target]]") {
    CHECK(rules_of(replace_once(kArcSingle, "[[target]]", "[target]\nx = 1\n\n[[target]]")) == syntax);
  }
  SECTION("#6 master_seed = 9223372036854775808") {
    CHECK(rules_of(replace_once(kArcSingle, "master_seed = 1101", "master_seed = 9223372036854775808")) == syntax);
  }
  SECTION("#9 end_us = 0xABA9500 passes S0 with the value 180 000 000") {
    const TomlValue t = parse_ok(replace_once(kArcSingle, "end_us = 180_000_000", "end_us = 0xABA9500"));
    REQUIRE(t.find_path("run.end_us") != nullptr);
    CHECK(t.find_path("run.end_us")->as_int() == 180000000);
  }
  SECTION("#10 quoted key equals the bare key") {
    const TomlValue t = parse_ok(replace_once(kArcSingle, "MDL-RRM-SEARCH-v1 = \"NONE\"", "\"MDL-RRM-SEARCH-v1\" = \"NONE\""));
    CHECK(t.find_path("models")->find("MDL-RRM-SEARCH-v1")->as_string() == "NONE");
    CHECK(sha_hex(serial_test::jcs_text(sim::serial::to_json(t))) ==
          sha_hex(serial_test::jcs_text(sim::serial::to_json(parse_ok(kArcSingle)))));
  }
}

TEST_CASE("S0 reports every issue of a file and keeps going after a BOM", "[serial][toml]") {
  const auto r = sim::serial::parse_toml("\xEF\xBB\xBF" "a = 1\nb = 1979-05-27\nc = [1.5, nan]\n");
  REQUIRE(r.issues.size() == 3);
  CHECK(r.issues[0].rule == sim::serial::kRuleBom);
  CHECK(r.issues[1].rule == sim::serial::kRuleForbiddenType);
  CHECK(r.issues[1].path == "b");
  CHECK(r.issues[2].path == "c[1]");
  // CH10 10.1.1: a real literal that underflows to zero is CFG_TOML_SYNTAX.
  CHECK(rules_of("x = 1e-400\n") == std::vector<std::string_view>{sim::serial::kRuleTomlSyntax});
}

namespace {

struct Expected {
  std::string_view rule;
  std::string_view path;
  std::uint32_t line;
  std::uint32_t column;
};

void check_issues(std::string_view text, const std::vector<Expected>& want) {
  const auto r = sim::serial::parse_toml(text);
  INFO("input: " << text);
  REQUIRE(r.issues.size() == want.size());
  for (std::size_t i = 0; i < want.size(); ++i) {
    const auto& got = r.issues[i];
    INFO("issue " << i << ": " << got.rule << " '" << got.path << "' " << got.pos.line << ":" << got.pos.column << " "
                  << got.detail);
    CHECK(got.rule == want[i].rule);
    CHECK(got.path == want[i].path);
    CHECK(got.pos.line == want[i].line);
    CHECK(got.pos.column == want[i].column);
  }
}

}  // namespace

TEST_CASE("S0: a real that overflows binary64 is reported at its key, with its path, among all issues of the file",
          "[serial][toml]") {
  // CH10 10.1.1 (finite check whatever the parser does), 10.1.5 (all messages of a stage),
  // 10.5.1 (the column of the first byte of the key), 10.5.3 (<path>).
  using sim::serial::kRuleForbiddenType;
  using sim::serial::kRuleTomlSyntax;
  check_issues("x = inf\n", {{kRuleForbiddenType, "x", 1, 1}});
  check_issues("x = 1e400\n", {{kRuleForbiddenType, "x", 1, 1}});
  check_issues("a = nan\nb = 1e400\n", {{kRuleForbiddenType, "a", 1, 1}, {kRuleForbiddenType, "b", 2, 1}});
  check_issues("a = 1e400\nb = 1979-05-27\n[t]\nc = -1e999\nd = nan\n",
               {{kRuleForbiddenType, "a", 1, 1},
                {kRuleForbiddenType, "b", 2, 1},
                {kRuleForbiddenType, "t.c", 4, 1},
                {kRuleForbiddenType, "t.d", 5, 1}});
  check_issues("x = [1, +1e400]\n", {{kRuleForbiddenType, "x[1]", 1, 9}});
  // Literal forms and places: underscores, signed exponents, inline tables, a comment, the end of the file without
  // LF, CRLF, a key of 3-byte characters and a BOM before it (its 3 bytes count on line 1).
  check_issues("x=1_0e4_00 # c\r\ny = {z = 2E+3_09}\n",
               {{kRuleForbiddenType, "x", 1, 1}, {kRuleForbiddenType, "y.z", 2, 6}});
  check_issues("\"\xed\x95\x9c\" = [ -9.9e999 ]", {{kRuleForbiddenType, "\xed\x95\x9c[0]", 1, 11}});
  check_issues("\xEF\xBB\xBF" "v = 1e400\n", {{sim::serial::kRuleBom, "", 1, 1}, {kRuleForbiddenType, "v", 1, 4}});
  // The text of the message is the unit's own sentence, not toml++'s.
  const auto one = sim::serial::parse_toml("x = 1e400\n");
  REQUIRE(one.issues.size() == 1);
  CHECK(one.issues[0].detail == "real value is outside the binary64 range");
  // A real syntax error after overflowing reals: those are reported at their literal without a path, then the error.
  check_issues("a = 1e400\nb = [1e999, 2]\nc = = 1\n",
               {{kRuleForbiddenType, "", 1, 5}, {kRuleForbiddenType, "", 2, 6}, {kRuleTomlSyntax, "", 3, 5}});
  // Underflow stays a syntax error (CH10 10.1.1); integer overflow too (TV-SCN-012 #6).
  check_issues("a = 1e400\nb = 1e-400\n", {{kRuleForbiddenType, "", 1, 5}, {kRuleTomlSyntax, "", 2, 11}});
  // Values that are finite in binary64 are read unchanged.
  const TomlValue t = parse_ok("a = 1.7976931348623157e308\nb = 123456789e300\nc = 0.0000001e315\n");
  CHECK(t.find("a")->as_float() == std::numeric_limits<double>::max());
  CHECK(t.find("b")->as_float() == 1.23456789e308);
  CHECK(t.find("c")->as_float() == 1e308);
}

TEST_CASE("S0 positions behind 3- and 4-byte characters, issue order, other forbidden and refused values",
          "[serial][toml]") {
  // line 1: x = ["<U+D56D><U+D56D>", "<U+1F600><U+1F600>", nan]: nan starts at byte column 28 (code-point column 18)
  const auto r = sim::serial::parse_toml(
      "x = [\"\xed\x95\xad\xed\x95\xad\", \"\xf0\x9f\x98\x80\xf0\x9f\x98\x80\", nan]\nb = 07:32:00\na = nan\n");
  REQUIRE(r.issues.size() == 3);
  CHECK(r.issues[0].path == "x[2]");
  CHECK(r.issues[0].pos.line == 1);
  CHECK(r.issues[0].pos.column == 28);
  CHECK(r.issues[1].path == "b");  // line 2 before line 3 although the tree order is a, b, x
  CHECK(r.issues[1].rule == sim::serial::kRuleForbiddenType);
  CHECK(r.issues[2].path == "a");
  const auto d = sim::serial::parse_toml("d = 1979-05-27T07:32:00\ne = 1979-05-27T07:32:00Z\n");
  REQUIRE(d.issues.size() == 2);
  CHECK(d.issues[0].rule == sim::serial::kRuleForbiddenType);
  CHECK(d.issues[1].rule == sim::serial::kRuleForbiddenType);
  CHECK(sim::serial::parse_toml("x = 0.5e400\n").issues.at(0).rule == sim::serial::kRuleForbiddenType);
  CHECK(sim::serial::parse_toml("x = 0.0000001e316\n").issues.at(0).rule == sim::serial::kRuleForbiddenType);  // 1e309
  CHECK(sim::serial::parse_toml("x = 123456789e300\n").ok());                                                  // 1.23456789e308
  CHECK(sim::serial::parse_toml("x = 2e-324\n").issues.at(0).rule == sim::serial::kRuleTomlSyntax);  // underflow
  CHECK(sim::serial::parse_toml("x = 3e-324\n").ok());  // rounds to the smallest subnormal
  CHECK(sim::serial::parse_toml("x = 0x1E00000000000000000\n").issues.at(0).rule == sim::serial::kRuleTomlSyntax);
  std::string key;
  sim::serial::append_toml_key(key, "");
  CHECK(key == "\"\"");
  std::string s;
  sim::serial::append_toml_string(s, std::string_view("\x1f\x7f\x00", 3));
  CHECK(s == "\"\\u001F\\u007F\\u0000\"");
}

TEST_CASE("tree positions are UTF-8 byte columns of the key (CH10 10.5.1)", "[serial][toml]") {
  const auto r = sim::serial::parse_toml("\xEF\xBB\xBF" "a = 1\n");
  REQUIRE(r.issues.size() == 1);
  REQUIRE(r.root.find("a") != nullptr);
  CHECK(r.root.find("a")->pos().column == 4);  // the 3 BOM bytes count on line 1
  const auto r2 = sim::serial::parse_toml("x = [\"\xC3\xA9\", 1]\n[s]\n  key = 2\n");
  REQUIRE(r2.ok());
  const TomlValue& x = *r2.root.find("x");
  CHECK(x.pos().line == 1);
  CHECK(x.pos().column == 1);
  CHECK(x.as_array()[1].pos().column == 12);  // code-point column 11; the e-acute takes two bytes
  const TomlValue& key = *r2.root.find_path("s.key");
  CHECK(key.pos().line == 3);
  CHECK(key.pos().column == 3);
}

TEST_CASE("J of CH10 EQ-10-002 on single values", "[serial][toml]") {
  const TomlValue t = parse_ok("i = -3\nbig = 9223372036854775807\nf = -0.0\ns = \"x\"\nb = false\nt = {}\na = []\n");
  CHECK(serial_test::jcs_text(sim::serial::to_json(t)) ==
        "{\"a\":[],\"b\":false,\"big\":\"9223372036854775807\",\"f\":0,\"i\":\"-3\",\"s\":\"x\",\"t\":{}}");
}

TEST_CASE("TOML value text of CH10 10.1.8 rule 4", "[serial][toml]") {
  const TomlValue t = parse_ok(
      "i = -42\nf = 100.0\ng = 1e-4\nz = -0.0\ns = \"q\\\"b\\\\\\b\\t\\n\\f\\r\\u0001\\u007f\\u00e9\"\nb = true\n"
      "a = [1, 2.5, \"x\"]\ne = []\nt = { y = 1, x = { k = \"v\" } }\nu = {}\n");
  const auto text = [&](std::string_view key) {
    std::string s;
    REQUIRE(sim::serial::append_toml_value(s, *t.find(key)));
    return s;
  };
  CHECK(text("i") == "-42");
  CHECK(text("f") == "100.0");
  CHECK(text("g") == "1e-04");
  CHECK(text("z") == "0.0");
  CHECK(text("s") == "\"q\\\"b\\\\\\b\\t\\n\\f\\r\\u0001\\u007F\xC3\xA9\"");
  CHECK(text("b") == "true");
  CHECK(text("a") == "[1, 2.5, \"x\"]");
  CHECK(text("e") == "[]");
  CHECK(text("t") == "{ x = { k = \"v\" }, y = 1 }");
  CHECK(text("u") == "{}");
  std::string k;
  sim::serial::append_toml_key(k, "MDL-RAD-LOOKCOMB-v1");
  k += ' ';
  sim::serial::append_toml_key(k, "a.b");
  CHECK(k == "MDL-RAD-LOOKCOMB-v1 \"a.b\"");
  std::string bad;
  CHECK_FALSE(sim::serial::append_toml_value(
      bad, TomlValue::array({TomlValue::integer(1), TomlValue::real(std::numeric_limits<double>::infinity())})));
  CHECK(bad.empty());
}

TEST_CASE("TOML tree: sorted tables, set, erase, find_path", "[serial][toml]") {
  TomlValue t;
  t.set("b", TomlValue::integer(2));
  t.set("a", TomlValue::table());
  t.find("a")->set("x", TomlValue::real(1.5));
  t.set("b", TomlValue::integer(3));
  REQUIRE(t.as_table().size() == 2);
  CHECK(t.as_table()[0].key == "a");
  CHECK(t.find("b")->as_int() == 3);
  CHECK(t.find_path("a.x")->as_float() == 1.5);
  CHECK(t.find_path("a.y") == nullptr);
  CHECK(t.find_path("b.x") == nullptr);
  CHECK(t.erase("b"));
  CHECK_FALSE(t.erase("b"));
  CHECK(t.find("b") == nullptr);
}
