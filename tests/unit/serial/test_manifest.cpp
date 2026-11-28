// SPDX-License-Identifier: MIT
// tests/unit/serial/test_manifest.cpp: the sample manifests of CH12 through the JSON reader, the CH12 12.2.3 writer,
// JCS digests (EQ-12-004) and the schema checker (CH02 2.8.7).
//   TV-LOG-006 (CH12 12.7.7, schema 12.7.6) and TV-LOG-010 (CH12 12.10.2).
// data/*.json are the JSON blocks of those sections, byte for byte (each block plus one final LF; the file sizes
// and SHA-256 printed in the spec are checked below, so a wrong extraction would show).
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

#include "core/serial/jcs.hpp"
#include "core/serial/json.hpp"
#include "core/serial/schema.hpp"
#include "serial_test_util.hpp"

using sim::serial::JsonSchema;
using sim::serial::Member;
using sim::serial::Value;
using serial_test::parse_or_throw;
using serial_test::read_data;
using serial_test::sha_hex;

namespace {

// EQ-12-004: h_man = SHA256(UTF8(JCS(M \ {env, manifest_digest}))).
std::string manifest_digest(Value m) {
  m.erase("env");
  m.erase("manifest_digest");
  return sim::serial::jcs_sha256_hex(m);
}

JsonSchema compile_schema(std::string_view file) {
  sim::serial::SchemaFailure err;
  auto s = JsonSchema::compile(parse_or_throw(read_data(file)), &err);
  INFO("schema compile error at " << err.schema_path << ": " << err.detail);
  REQUIRE(s.has_value());
  return *s;
}

std::string written(const Value& v) {
  std::string s;
  const auto r = sim::serial::write_json(v, s);
  INFO("write_json failed at " << r.path);
  REQUIRE(r.ok());
  return s;
}

}  // namespace

TEST_CASE("TV-LOG-006: sample manifest bytes, manifest_digest and configuration hashes", "[serial][TV-LOG-006]") {
  const std::string file = read_data("tv_log_006_manifest.json");
  REQUIRE(file.size() == 12970);
  REQUIRE(sha_hex(file) == "599ddb5fc7a06f1a91dfb8cc9044a2d69fee097893c2144652323373e2ba6efa");
  const Value m = parse_or_throw(file);

  // The CH12 12.2.3 writer gives the same 12970 bytes back (member order, indent, EQ-12-001 numbers, final LF).
  const std::string again = written(m);
  CHECK(again.size() == 12970);
  CHECK(sha_hex(again) == "599ddb5fc7a06f1a91dfb8cc9044a2d69fee097893c2144652323373e2ba6efa");
  CHECK(again == file);

  const std::string digest = manifest_digest(m);
  CHECK(digest == "b13dbf3b2b3a520bb27ae66851e5b3621a4f553aa3891d2751e0accf0284784d");
  CHECK(m.find("manifest_digest")->as_string() == digest);

  // config.hash (TV-LOG-002 full hash), config.hash_result_keys (K-empty = logging.*), config.hash_cell
  // (config.resolved without its CH10 10.1.9 X keys run.master_seed, run.index and logging.*).
  const Value& config = *m.find("config");
  const Value& resolved = *config.find("resolved");
  CHECK(sim::serial::jcs_sha256_hex(resolved) == config.find("hash")->as_string());
  CHECK(config.find("hash")->as_string() == "23d864730d435ff2ee722576587e5cfa58b6c51f2af8ee7ea76cd65cc3ade0e5");
  Value res = resolved;
  const std::string_view k_empty[] = {"logging.*"};
  sim::serial::prune_paths(res, k_empty);
  CHECK(sim::serial::jcs_sha256_hex(res) == config.find("hash_result_keys")->as_string());
  Value cell = resolved;
  const std::string_view x[] = {"run.master_seed", "run.index", "logging.*"};
  sim::serial::prune_paths(cell, x);
  CHECK(sim::serial::jcs_sha256_hex(cell) == "0e801a888bd5e90cc20e9270b76d9344b79be2f570dcec947df46de1f5a28b8b");
  CHECK(config.find("hash_cell")->as_string() == "0e801a888bd5e90cc20e9270b76d9344b79be2f570dcec947df46de1f5a28b8b");

  SECTION("env.cpu_model and env.wall_s changed: same h_man") {
    Value v = m;
    v.find("env")->set("cpu_model", Value::string("another CPU"));
    v.find("env")->set("wall_s", Value::number(99.75));
    CHECK(manifest_digest(v) == digest);
  }
  SECTION("run.run_index = 8: another h_man") {
    Value v = m;
    v.find("run")->set("run_index", Value::integer(8));
    CHECK(manifest_digest(v) != digest);
  }
}

TEST_CASE("TV-LOG-006: schema checks of the sample manifest (CH12 12.7.6)", "[serial][TV-LOG-006]") {
  const JsonSchema schema = compile_schema("manifest.schema.json");
  const Value m = parse_or_throw(read_data("tv_log_006_manifest.json"));
  const auto passes = [&](const Value& v) {
    const auto r = schema.validate(v);
    INFO("first failure " << r.failure.instance_path << " (" << r.failure.schema_path << "): " << r.failure.detail);
    return r.ok;
  };
  CHECK(passes(m));

  SECTION("run with an extra member hostname: fails") {
    Value v = m;
    v.find("run")->set("hostname", Value::string("pc"));
    const auto r = schema.validate(v);
    CHECK_FALSE(r.ok);
    CHECK(r.failure.instance_path == "/run/hostname");
  }
  SECTION("scenario.load without q10: fails") {
    Value v = m;
    REQUIRE(v.find("scenario")->find("load")->erase("q10"));
    CHECK_FALSE(passes(v));
  }
  SECTION("without plugin_api: fails") {
    Value v = m;
    REQUIRE(v.erase("plugin_api"));
    const auto r = schema.validate(v);
    CHECK_FALSE(r.ok);
    CHECK(r.failure.schema_path == "/required");
  }
  SECTION("models[0] without deviations_run: fails") {
    Value v = m;
    REQUIRE(v.find("models")->as_array()[0].erase("deviations_run"));
    CHECK_FALSE(passes(v));
  }
  // The schema judges the form of an element; that only an ALG-EXT- entry holds EXT:<label> is the writer's check
  // (src/log/manifest.cpp, tests/unit/manifest/test_tv_log_006.cpp). The forms are checked on an extension entry.
  SECTION("models[].adr: an ADR ID, or EXT:<label> as an extension entry holds it (CH02 2.8.1)") {
    const auto with_adr = [&](std::string element) {
      Value v = m;
      Value adr = Value::array();
      adr.push_back(Value::string(std::move(element)));
      Value& entry = v.find("models")->as_array()[0];
      entry.set("id", Value::string("ALG-EXT-CLASSFP-v1"));
      entry.set("adr", std::move(adr));
      return v;
    };
    for (const std::string good : {std::string("ADR-9020"), std::string("EXT:offset"), std::string("EXT:A_b-9"),
                                   "EXT:" + std::string(32, 'z')}) {
      INFO(good);
      CHECK(passes(with_adr(good)));
    }
    for (const std::string bad : {std::string("EXT:"), std::string("EXT:bad label"), "EXT:" + std::string(33, 'z'),
                                  std::string("ext:offset"), std::string("EXT:a.b"), std::string("ADR-90200"),
                                  std::string("EXT:offset\n")}) {
      INFO(bad);
      const auto r = schema.validate(with_adr(bad));
      CHECK_FALSE(r.ok);
      CHECK(r.failure.instance_path == "/models/0/adr/0");
    }
  }
}

TEST_CASE("TV-LOG-006: the two decision_kinds samples (CH12 12.7.7)", "[serial][TV-LOG-006]") {
  const JsonSchema schema = compile_schema("manifest.schema.json");
  constexpr std::string_view kDecisionKinds = "/$defs/plugin/properties/decision_kinds";
  for (const char* f : {"tv_log_006_dk_measured.json", "tv_log_006_dk_published.json"}) {
    INFO(f);
    const Value dk = parse_or_throw(read_data(f));
    CHECK(schema.validate(dk, kDecisionKinds).ok);
    Value bad = dk;
    bad.as_array()[0].set("name", Value::string("QRAM_ADMIT"));
    const auto r = schema.validate(bad, kDecisionKinds);
    CHECK_FALSE(r.ok);
    CHECK(r.failure.instance_path == "/0/name");
  }
}

TEST_CASE("TV-LOG-010: sample campaign manifest bytes, digest and schema checks (CH12 12.10.2)", "[serial][TV-LOG-010]") {
  const std::string file = read_data("tv_log_010_campaign_manifest.json");
  REQUIRE(file.size() == 3942);
  REQUIRE(sha_hex(file) == "a8992b91ce7c80365c03bced61314ae248941a673f2fe6093ddf98077da9f330");
  const Value m = parse_or_throw(file);

  const std::string again = written(m);
  CHECK(again.size() == 3942);
  CHECK(sha_hex(again) == "a8992b91ce7c80365c03bced61314ae248941a673f2fe6093ddf98077da9f330");

  const std::string digest = manifest_digest(m);
  CHECK(digest == "c304f77682314cff09ad8aa484337c0c032fedbec59b0ef4d97926b945602936");
  CHECK(m.find("manifest_digest")->as_string() == digest);

  const JsonSchema schema = compile_schema("campaign_manifest.schema.json");
  CHECK(schema.validate(m).ok);

  SECTION("env.threads and env.wall_s changed: same manifest_digest") {
    Value v = m;
    v.find("env")->set("threads", Value::integer(8));
    v.find("env")->set("wall_s", Value::number(12.5));
    CHECK(manifest_digest(v) == digest);
  }
  SECTION("stage2 with one cell element that lacks criterion: fails") {
    Value v = m;
    Value element = Value::object({
        Member{"cell", Value::integer(0)},
        Member{"criterion", Value::string("POOLED")},
        Member{"decision1", Value::string("UNDECIDED")},
        Member{"lower", Value::number(0.05)},
        Member{"upper", Value::number(0.2)},
        Member{"n_stopped", Value::integer(0)},
        Member{"add_runs", Value::integer(20)},
    });
    v.set("stage2", Value::object({Member{"rule", Value::string("EXTEND-UNDECIDED")},
                                   Member{"cells", Value::array({element})}}));
    CHECK(schema.validate(v).ok);  // the complete element passes, so the next failure is the missing member
    v.find("stage2")->find("cells")->as_array()[0].erase("criterion");
    const auto r = schema.validate(v);
    CHECK_FALSE(r.ok);
    CHECK(r.failure.instance_path == "/stage2");
  }
}
