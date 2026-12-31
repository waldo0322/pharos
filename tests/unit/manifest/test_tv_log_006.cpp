// SPDX-License-Identifier: MIT
// tests/unit/manifest/test_tv_log_006.cpp: TV-LOG-006 (CH12 12.7.7) through the builder: the sample manifest from
// typed inputs byte for byte, its digest and hashes, the invariances, the schema cases of the expectation table and
// the two decision_kinds samples (also produced by plugin_record from a PluginMeta), and the builder branches the
// sample leaves empty or null.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include <pharos/plugin_api.hpp>

#include "core/errors.hpp"
#include "core/serial/jcs.hpp"
#include "log/manifest.hpp"
#include "log/manifest_models.hpp"
#include "log/model_card.hpp"
#include "manifest_test_util.hpp"

namespace {

using sim::serial::Member;
using sim::serial::Value;
namespace lg = sim::log;

constexpr std::string_view kFileSha = "a1ae16f84fd559d176652b7c165273f29a2beadc4a3a5ef5a561d9d8b4cf2b8d";
constexpr std::string_view kDigest = "b87cae8eb6a35056b38fe83f24e212dab77bc56b2942c9a313ab0a7dbc4ef15f";
constexpr std::string_view kHashCell = "0e801a888bd5e90cc20e9270b76d9344b79be2f570dcec947df46de1f5a28b8b";

std::size_t first_difference(std::string_view a, std::string_view b) {
  std::size_t i = 0;
  while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
  return i;
}

Value built_sample() { return lg::build_manifest(mt::Tv006Request{}.request()); }

}  // namespace

TEST_CASE("TV-LOG-006: the builder writes the sample manifest byte for byte (CH12 12.7.7)", "[manifest][TV-LOG-006]") {
  const mt::Tv006Request t;
  const lg::ManifestResult r = lg::write_manifest(t.request(), mt::manifest_schema());
  CHECK(r.schema_ok);
  const std::string expected = mt::read_data("tv_log_006_manifest.json");
  REQUIRE(expected.size() == 12970);
  const std::size_t at = first_difference(r.bytes, expected);
  INFO("first difference at byte " << at << ": ..." << r.bytes.substr(at > 80 ? at - 80 : 0, 160));
  CHECK(r.bytes.size() == 12970);
  CHECK(mt::sha_hex(r.bytes) == kFileSha);
  CHECK(r.bytes == expected);

  // manifest_digest is EQ-12-004 of the object, and the value recomputed from the re-read file is the same.
  const Value m = mt::parse(r.bytes);
  CHECK(m.find("manifest_digest")->as_string() == kDigest);
  CHECK(lg::manifest_digest(m) == kDigest);
  CHECK(m.find("config")->find("hash_cell")->as_string() == kHashCell);
  // config.hash and config.hash_result_keys are the TV-LOG-002 values.
  CHECK(m.find("config")->find("hash")->as_string() == "23d864730d435ff2ee722576587e5cfa58b6c51f2af8ee7ea76cd65cc3ade0e5");
  CHECK(m.find("config")->find("hash_result_keys")->as_string() ==
        "1f1085cf50a30c3cef7ba64b9b8049c98ce239c99548b5abba653af7f4f1c8ed");
  // BLAIR-OR is selected outside a validation or test configuration.
  CHECK(lg::exploratory_reasons(m) == std::vector<std::string>{"VALIDATION_VARIANT"});
}

TEST_CASE("TV-LOG-006: env changes keep the digest, a run_index change does not", "[manifest][TV-LOG-006]") {
  mt::Tv006Request t;
  t.inputs->env.cpu_model = "another CPU";
  t.inputs->env.wall_s = 99.5;
  t.extra_perf = {{"gui_lag_w_us_q99", 16.5}};
  const Value a = lg::build_manifest(t.request());
  CHECK(a.find("manifest_digest")->as_string() == kDigest);
  t.inputs->run.run_index = 8;
  const Value b = lg::build_manifest(t.request());
  CHECK(b.find("manifest_digest")->as_string() != kDigest);
}

TEST_CASE("TV-LOG-006: schema cases of the expectation table, through the builder's check", "[manifest][TV-LOG-006]") {
  const mt::Tv006Request sample;
  const auto finish = [&](Value v) {
    return lg::finish_manifest(std::move(v), mt::manifest_schema(), 4'000'000, sample.results);
  };
  const auto failure_of = [](const lg::ManifestResult& r) {
    const Value m = mt::parse(r.bytes);
    const Value* run = m.find("run");
    CHECK(run->find("status")->as_string() == "ABORT_IO");
    const Value* stop = run->find("stop");
    REQUIRE(stop != nullptr);
    REQUIRE(stop->is_object());
    CHECK(stop->find("code")->as_string() == "E-IO");
    CHECK(stop->find("rule")->as_string() == "MANIFEST_SCHEMA");
    CHECK(stop->find("t_us")->as_string() == "4000000");   // OK run: T_end (CH02 2.8.7)
    // The switched manifest carries its own digest (REQ-LOG-018).
    CHECK(m.find("manifest_digest")->as_string() == lg::manifest_digest(m));
    CHECK(r.failure_path == stop->find("message")->as_string());
    return stop->find("message")->as_string();
  };
  CHECK(finish(built_sample()).schema_ok);

  SECTION("run with an extra member hostname: fails at /run/hostname") {
    Value v = built_sample();
    v.find("run")->set("hostname", Value::string("pc"));
    const lg::ManifestResult r = finish(std::move(v));
    CHECK_FALSE(r.schema_ok);
    CHECK(failure_of(r) == "/run/hostname");
  }
  SECTION("scenario.load without q10: fails") {
    Value v = built_sample();
    REQUIRE(v.find("scenario")->find("load")->erase("q10"));
    const lg::ManifestResult r = finish(std::move(v));
    CHECK_FALSE(r.schema_ok);
    CHECK(failure_of(r) == "/scenario/load");
  }
  SECTION("without plugin_api: fails") {
    Value v = built_sample();
    REQUIRE(v.erase("plugin_api"));
    const lg::ManifestResult r = finish(std::move(v));
    CHECK_FALSE(r.schema_ok);
    CHECK(failure_of(r).empty());   // the root's required list
  }
  SECTION("model and plug-in IDs require a positive version of at most 18 digits") {
    Value limit = built_sample();
    limit.find("models")->as_array()[0].set("id", Value::string("ALG-EDF-v123456789012345678"));
    limit.find("plugins")->as_array()[0].set("alg_id", Value::string("ALG-EDF-v123456789012345678"));
    CHECK(finish(std::move(limit)).schema_ok);
    for (const char* suffix : {"0", "01", "1234567890123456789"}) {
      INFO(suffix);
      const std::string id = std::string("ALG-EDF-v") + suffix;
      Value model = built_sample();
      model.find("models")->as_array()[0].set("id", Value::string(id));
      CHECK(failure_of(finish(std::move(model))) == "/models/0/id");
      Value plugin = built_sample();
      plugin.find("plugins")->as_array()[0].set("alg_id", Value::string(id));
      CHECK(failure_of(finish(std::move(plugin))) == "/plugins/0/alg_id");
    }
    Value v = built_sample();
    v.find("models")->as_array()[0].set("version", Value::integer(0));
    CHECK(failure_of(finish(std::move(v))) == "/models/0/version");
  }
  SECTION("models[0] without deviations_run: fails") {
    Value v = built_sample();
    REQUIRE(v.find("models")->as_array()[0].erase("deviations_run"));
    const lg::ManifestResult r = finish(std::move(v));
    CHECK_FALSE(r.schema_ok);
    CHECK(failure_of(r) == "/models/0");
  }
  SECTION("models[0] without class: fails (REQ-LOG-016)") {
    Value v = built_sample();
    REQUIRE(v.find("models")->as_array()[0].erase("class"));
    const lg::ManifestResult r = finish(std::move(v));
    CHECK_FALSE(r.schema_ok);
    CHECK(failure_of(r) == "/models/0");
  }
  // CH02 2.8.1, CH12 12.7.6: models[].adr holds ADR IDs, and an extension entry (ALG-EXT-) also its definition file's
  // decision labels EXT:<label>. The schema judges the form of an element; the writer also refuses a label that
  // another entry holds.
  const auto with_adr = [](Value v, std::size_t entry, std::string id, std::vector<std::string> adr) {
    Value& e = v.find("models")->as_array()[entry];
    if (!id.empty()) e.set("id", Value::string(std::move(id)));
    Value a = Value::array();
    for (std::string& s : adr) a.push_back(Value::string(std::move(s)));
    e.set("adr", std::move(a));
    return v;
  };
  SECTION("an ALG-EXT- entry with EXT:<label> in adr: passes") {
    const lg::ManifestResult r =
        finish(with_adr(built_sample(), 0, "ALG-EXT-CLASSFP-v1", {"ADR-9020", "EXT:offset", "EXT:A_b-9"}));
    CHECK(r.schema_ok);
    CHECK(mt::parse(r.bytes).find("run")->find("status")->as_string() == "OK");
  }
  SECTION("the built-in ALG-EDF-v1 entry with EXT:local in adr: fails at /models/0/adr/0") {
    REQUIRE(built_sample().find("models")->as_array()[0].find("id")->as_string() == "ALG-EDF-v1");
    const lg::ManifestResult r = finish(with_adr(built_sample(), 0, "", {"EXT:local"}));
    CHECK_FALSE(r.schema_ok);
    CHECK(failure_of(r) == "/models/0/adr/0");
  }
  SECTION("a label after an ADR ID of the third entry (MDL-RAD-LOOKCOMB-v1): fails at /models/2/adr/1") {
    REQUIRE(built_sample().find("models")->as_array()[2].find("id")->as_string() == "MDL-RAD-LOOKCOMB-v1");
    const lg::ManifestResult r = finish(with_adr(built_sample(), 2, "", {"ADR-9006", "EXT:x"}));
    CHECK_FALSE(r.schema_ok);
    CHECK(failure_of(r) == "/models/2/adr/1");
  }
}

TEST_CASE("TV-LOG-006: the two decision_kinds samples, checked and produced by plugin_record", "[manifest][TV-LOG-006]") {
  constexpr std::string_view kDecisionKinds = "/$defs/plugin/properties/decision_kinds";
  const std::string report = mt::example_hash("wcet report example");
  struct Sample {
    const char* file;
    std::array<sim::plugin::DecisionKindDecl, 2> kinds;
    std::vector<std::string> source, basis;
  };
  const Sample samples[] = {
      {"tv_log_006_dk_measured.json",
       {{{"QRAM-RECONFIG", 3000}, {"QRAM-ADMIT", 200}}},
       {"MEASURED", "MEASURED"},
       {report + " reference-machine", report + " reference-machine"}},
      {"tv_log_006_dk_published.json",
       {{{"TEST-A", 1000}, {"TEST-B", 4000}}},
       {"PUBLISHED", "DESIGN"},
       {"", "CH08 TV-RRM-026"}},
  };
  for (const Sample& s : samples) {
    INFO(s.file);
    const Value dk = mt::parse(mt::read_data(s.file));
    CHECK(mt::manifest_schema().validate(dk, kDecisionKinds).ok);
    Value bad = dk;
    bad.as_array()[0].set("name", Value::string("QRAM_ADMIT"));
    const auto r = mt::manifest_schema().validate(bad, kDecisionKinds);
    CHECK_FALSE(r.ok);
    CHECK(r.failure.instance_path == "/0/name");

    // The same array from a metadata copy and the wcet_source / wcet_basis keys (CH08 8.13.2).
    sim::plugin::PluginMeta meta{};
    meta.alg_id = "ALG-QRAM-v1";
    meta.variant = "STANDARD";
    meta.short_name = "QRAM";
    meta.layers = static_cast<sim::plugin::LayerMask>(sim::plugin::Layer::L3);
    meta.api_required = {1, 0};
    meta.decision_kinds = s.kinds;
    meta.admission_release_rule = "immediate at on_track_deleted";
    lg::PluginRecord p = lg::plugin_record(0, meta, s.source, s.basis);
    mt::Tv006Request t;
    t.inputs->plugins = {p};
    const Value m = lg::build_manifest(t.request());
    const Value& produced = *m.find("plugins")->as_array()[0].find("decision_kinds");
    CHECK(sim::serial::json_equal(produced, dk));
    std::string a, b;
    sim::serial::write_json(produced, a);
    sim::serial::write_json(dk, b);
    CHECK(a == b);
    CHECK(m.find("plugins")->as_array()[0].find("admission_release_rule")->as_string() ==
          "immediate at on_track_deleted");
    CHECK(m.find("plugins")->as_array()[0].find("l2_mode")->is_null());
  }
}

TEST_CASE("A missing or empty wcet_source counts as DESIGN in plugins[]", "[manifest]") {
  const std::array<sim::plugin::DecisionKindDecl, 3> kinds{{{"FIRST", 10}, {"SECOND", 20}, {"THIRD", 30}}};
  sim::plugin::PluginMeta meta{};
  meta.alg_id = "ALG-EXT-COST-v1";
  meta.variant = "STANDARD";
  meta.short_name = "COST";
  meta.layers = static_cast<sim::plugin::LayerMask>(sim::plugin::Layer::L3);
  meta.api_required = {1, 0};
  meta.decision_kinds = kinds;
  const std::vector<std::string> source{"PUBLISHED", ""}, basis{"smith2020, table 3"};
  const lg::PluginRecord p = lg::plugin_record(0, meta, source, basis);
  REQUIRE(p.decision_kinds.size() == 3);
  CHECK(p.decision_kinds[0].source == "PUBLISHED");
  CHECK(p.decision_kinds[0].basis == "smith2020, table 3");
  for (std::size_t i : {1u, 2u}) {
    CHECK(p.decision_kinds[i].source == "DESIGN");
    CHECK(p.decision_kinds[i].basis.empty());
  }
}

TEST_CASE("Members the TV-LOG-006 sample leaves empty: campaign, groups, n_cov, mxcsr_end",
          "[manifest][optional]") {
  mt::Tv006Request t;
  t.inputs->run.mode = lg::RunMode::CAMPAIGN;
  t.inputs->run.campaign = lg::CampaignRef{"CAMP-1", 3, 2, std::string("EDF")};
  t.inputs->run.run_id = "CAMP-1/c00003/r00007";
  t.inputs->scenario->load->n_cov = {std::int64_t{4}, std::nullopt, std::int64_t{6}};
  t.inputs->scenario->groups = {{"g1", 10, 1.25, 1, 2}};
  t.inputs->env.mxcsr_end.reset();
  const lg::ManifestResult r = lg::write_manifest(t.request(), mt::manifest_schema());
  INFO(r.bytes.substr(0, 1500));
  CHECK(r.schema_ok);
  CHECK(r.bytes.find("    \"mode\": \"CAMPAIGN\",\n") != std::string::npos);
  CHECK(r.bytes.find("    \"campaign\": {\n      \"id\": \"CAMP-1\",\n      \"cell\": 3,\n      \"stage\": 2,\n"
                     "      \"arm\": \"EDF\"\n    },\n") != std::string::npos);
  CHECK(r.bytes.find("      \"n_cov\": [\n        4,\n        null,\n        6\n      ]") != std::string::npos);
  CHECK(r.bytes.find("      {\n        \"name\": \"g1\",\n        \"count\": 10,\n        \"attempts_mean\": 1.25,\n"
                     "        \"reject_spawn\": 1,\n        \"reject_minsep\": 2\n"
                     "      }") != std::string::npos);
  const Value m = mt::parse(r.bytes);
  // log: level and files only (12.7.1), each file with the schema version of its CSV.
  const Value& log_member = *m.find("log");
  REQUIRE(log_member.as_object().size() == 2);
  CHECK(log_member.as_object()[0].name == "level");
  CHECK(log_member.as_object()[1].name == "files");
  CHECK(log_member.find("files")->as_array()[0].find("path")->as_string() == "eval_events.csv");
  CHECK(log_member.find("files")->as_array()[0].find("schema")->as_string() == "1.0");
  CHECK(m.find("env")->find("mxcsr_end")->is_null());
  // The model card of that manifest.
  const lg::RunCard card = lg::make_run_card(r.bytes, mt::example_hash("registry example"), &mt::manifest_schema());
  CHECK(card.md.rfind("# Model card: SCN-BLAIR-T1 s20261023-r00007\n", 0) == 0);
}

TEST_CASE("Members the sample does not hold: run.stop and a validation key in member order", "[manifest][optional]") {
  mt::Tv006Request t;
  const sim::core::StopRecord numeric = sim::core::stop_of(sim::core::RunError{
      sim::core::ErrorClass::NUM, 1'250'000, "NUM_CHOL_PIVOT", sim::core::format_message("tracker {}", 3)});
  t.status = lg::RunStatus::ABORT_NUMERIC;
  t.stop = &numeric;
  t.inputs->validation = {{"WARNING", "W-LAMBDA", "CFG_LAMBDA", std::string("track_mgmt.exist.lambda_per_s"), "line"}};
  const Value m = lg::build_manifest(t.request());
  const auto names = [](const Value& v) {
    std::vector<std::string_view> out;
    for (const Member& x : v.as_object()) out.push_back(x.name);
    return out;
  };
  CHECK(names(*m.find("registry")) == std::vector<std::string_view>{"hash", "n_entries", "deviations_doc"});
  CHECK(names(*m.find("run")->find("stop")) == std::vector<std::string_view>{"t_us", "code", "rule", "message"});
  CHECK(names(m.find("validation")->as_array()[0]) ==
        std::vector<std::string_view>{"severity", "code", "rule", "key", "message"});
  CHECK(m.find("validation")->as_array()[0].find("key")->as_string() == "track_mgmt.exist.lambda_per_s");
  CHECK(mt::manifest_schema().validate(m).ok);
}
