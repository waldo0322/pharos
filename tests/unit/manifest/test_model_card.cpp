// SPDX-License-Identifier: MIT
// tests/unit/manifest/test_model_card.cpp: TV-LOG-008 (CH12 12.9.3, the four hashes and both blocks) and the rules of
// Algorithm 12.4 the sample does not reach: the measured-WCET mark, escaping, the refusals of the 12.9 domain.
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "core/serial/json.hpp"
#include "log/model_card.hpp"
#include "manifest_test_util.hpp"

namespace {

using sim::serial::Value;
namespace lg = sim::log;

std::string sample() { return mt::read_data("tv_log_006_manifest.json"); }
std::string registry_hash() { return mt::example_hash("registry example"); }

std::string text_of(const Value& v) {
  std::string out;
  REQUIRE(sim::serial::write_json(v, out).ok());
  return out;
}

}  // namespace

TEST_CASE("TV-LOG-008: model_card.md and model_card.tex of the TV-LOG-006 manifest (CH12 12.9.3)", "[manifest][TV-LOG-008]") {
  const lg::RunCard card = lg::make_run_card(sample(), registry_hash(), &mt::manifest_schema());
  CHECK_FALSE(card.w_registry);
  CHECK(card.md == mt::read_data("tv_log_008_model_card.md"));
  CHECK(mt::sha_hex(card.md) == "5b9d0c91314d4a7ab84371bc4cd6eca8220dc7780e2d31ba48b20ee96f7e4b3d");
  CHECK(card.tex == mt::read_data("tv_log_008_model_card.tex"));
  CHECK(mt::sha_hex(card.tex) == "4e32a4fbaa0daa5edbba5d96609bddadb00fd226d1b200f6b987f7ebdf627c68");
}

TEST_CASE("TV-LOG-008: the W-REGISTRY line and the outside envelope line", "[manifest][TV-LOG-008]") {
  const lg::RunCard w = lg::make_run_card(sample(), mt::example_hash("another registry"));
  CHECK(w.w_registry);
  CHECK(mt::sha_hex(w.md) == "4a1f1f8eb3c0ea7a641a5761a847d0f23c01960a6d52326139f05af7ea75f309");
  CHECK(w.md.find("- Class metadata read by: EDF\n- Warning: W-REGISTRY (registry of this executable differs from the "
                  "manifest)\n") != std::string::npos);

  Value m = mt::parse(sample());
  Value outside = Value::array();
  outside.push_back(Value::string("RANGE"));
  outside.push_back(Value::string("ELEV"));
  m.find("scenario")->find("truth_envelope")->set("outside", std::move(outside));
  const lg::RunCard o = lg::make_run_card(text_of(m), registry_hash());
  CHECK(mt::sha_hex(o.md) == "42a20c1f4ead23c5e1d6d396f20203066745f6b313592708cc959d685c90cf9d");
  CHECK(o.md.find("- Source target envelope: outside RANGE (PRM-402), ELEV (PRM-402)\n") != std::string::npos);
}

TEST_CASE("Algorithm 12.4: run-end card from the builder's bytes equals the --model-card path", "[manifest][card]") {
  const lg::ManifestResult r = lg::write_manifest(mt::Tv006Request{}.request(), mt::manifest_schema());
  REQUIRE(r.schema_ok);
  const lg::ModelCardWriter writer = lg::make_model_card_writer(registry_hash());
  CHECK(writer(r.bytes) == mt::read_data("tv_log_008_model_card.md"));
}

TEST_CASE("Algorithm 12.4: measured WCET above the declared value, envelope null, escaping", "[manifest][card]") {
  Value m = mt::parse(sample());
  Value& p = m.find("plugins")->as_array()[0];
  Value dk = mt::parse(mt::read_data("tv_log_006_dk_measured.json"));
  p.set("decision_kinds", std::move(dk));
  p.set("l2_mode", Value::string("KEY"));
  m.find("env")->find("perf")->set("decision_us_max_0_1", Value::number(212.5));   // QRAM-ADMIT, declared 200
  m.find("env")->find("perf")->set("decision_us_max_0_0", Value::number(2999.0));  // below its 3000
  m.find("scenario")->set("truth_envelope", Value::null());
  Value& link = m.find("models")->as_array()[1];
  link.set("approx", Value::string("a|b\\c & 5% $x #1 _y {z} ~ ^"));
  const lg::RunCard card = lg::make_run_card(text_of(m), registry_hash(), &mt::manifest_schema());
  CHECK(card.md.find("| QRAM-RECONFIG=3000 (MEASURED); QRAM-ADMIT=200 (MEASURED) (measured max 212.5)! |") !=
        std::string::npos);
  CHECK(card.md.find("| KEY |") != std::string::npos);
  CHECK(card.md.find("- Source target envelope: -\n") != std::string::npos);
  CHECK(card.md.find("| a\\|b\\\\c & 5% $x #1 _y {z} ~ ^ |") != std::string::npos);
  CHECK(card.tex.find("& a|b\\textbackslash{}c \\& 5\\% \\$x \\#1 \\_y \\{z\\} \\textasciitilde{} \\textasciicircum{} \\\\") !=
        std::string::npos);
}

TEST_CASE("Algorithm 12.4: 'Class metadata read by' and the plug-in table in plug-in index order", "[manifest][card]") {
  // A schema-valid manifest whose plugins[] holds index 1 (WMDD) before index 0 (EDF), both reading class metadata.
  Value m = mt::parse(sample());
  const Value p0 = m.find("plugins")->as_array()[0];
  Value p1 = p0;
  p1.set("index", Value::integer(1));
  p1.set("alg_id", Value::string("ALG-WMDD-v1"));
  p1.set("short_name", Value::string("WMDD"));
  Value plugins = Value::array();
  plugins.push_back(p1);
  plugins.push_back(p0);
  m.set("plugins", std::move(plugins));
  const std::string text = text_of(m);
  REQUIRE(mt::manifest_schema().validate(mt::parse(text)).ok);
  const lg::RunCard card = lg::make_run_card(text, registry_hash(), &mt::manifest_schema());
  CHECK(card.md.find("- Class metadata read by: EDF, WMDD\n") != std::string::npos);
  const std::size_t row0 = card.md.find("| 0 | ALG-EDF-v1");
  const std::size_t row1 = card.md.find("| 1 | ALG-WMDD-v1");
  REQUIRE(row0 != std::string::npos);
  REQUIRE(row1 != std::string::npos);
  CHECK(row0 < row1);
}

TEST_CASE("INF-MODELCARD-v1 domain: schema-invalid and REJECTED manifests are refused", "[manifest][card]") {
  Value m = mt::parse(sample());
  m.find("run")->set("hostname", Value::string("pc"));
  CHECK_THROWS_AS(lg::make_run_card(text_of(m), registry_hash(), &mt::manifest_schema()), lg::ModelCardError);
  Value rej = mt::parse(sample());
  rej.find("run")->set("status", Value::string("REJECTED"));
  rej.set("results", Value::null());
  CHECK_THROWS_AS(lg::make_run_card(text_of(rej), registry_hash(), &mt::manifest_schema()), lg::ModelCardError);
  CHECK_THROWS_AS(lg::make_run_card("{not json", registry_hash()), lg::ModelCardError);
}
