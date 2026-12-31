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
  CHECK(mt::sha_hex(card.md) == "198378e6542cd2062d382905cdfc42f4cb4d4537ad32c36e4c5d9bd214f74119");
  CHECK(card.tex == mt::read_data("tv_log_008_model_card.tex"));
  CHECK(mt::sha_hex(card.tex) == "867c06760408fa64a237bc28a5126cd07e41c0b272091c4e97fa7b5c4e94652f");
}

TEST_CASE("TV-LOG-008: the W-REGISTRY line and the outside envelope line", "[manifest][TV-LOG-008]") {
  const lg::RunCard w = lg::make_run_card(sample(), mt::example_hash("another registry"));
  CHECK(w.w_registry);
  CHECK(mt::sha_hex(w.md) == "dd2bc30a0524b6ac16021dbbc3e3dcb694fa83927fab232b28d4ff65e5c07701");
  CHECK(w.md.find("- Class metadata read by: EDF\n- Warning: W-REGISTRY (registry of this executable differs from the "
                  "manifest)\n") != std::string::npos);

  Value m = mt::parse(sample());
  Value outside = Value::array();
  outside.push_back(Value::string("RANGE"));
  outside.push_back(Value::string("ELEV"));
  m.find("scenario")->find("truth_envelope")->set("outside", std::move(outside));
  const lg::RunCard o = lg::make_run_card(text_of(m), registry_hash());
  CHECK(mt::sha_hex(o.md) == "729e859051c684618a3bd5e1326259436ef8dcfad2e0624e3ec4a52e135abec3");
  CHECK(o.md.find("- Source target envelope: outside RANGE (PRM-402), ELEV (PRM-402)\n") != std::string::npos);
}

TEST_CASE("Algorithm 12.4: an empty premises list leaves out its line only", "[manifest][card]") {
  Value m = mt::parse(sample());
  m.find("registry")->set("deviations_doc", Value::array());
  const lg::RunCard card = lg::make_run_card(text_of(m), registry_hash(), &mt::manifest_schema());
  std::string expected = mt::read_data("tv_log_008_model_card.md");
  const std::string line = "- Document-level premises: PRM-001, PRM-013\n";
  const std::size_t at = expected.find(line);
  REQUIRE(at != std::string::npos);
  expected.erase(at, line.size());
  CHECK(card.md == expected);
  CHECK(card.tex == mt::read_data("tv_log_008_model_card.tex"));
}

TEST_CASE("A run lists the policy folders of its build in manifest order", "[manifest][card]") {
  mt::Tv006Request t;
  t.inputs->tool.policy_folders = mt::parse(R"([
    {"name":"first folder","alg_ids":["ALG-A-v1","ALG-B-v1"],
     "sha256":"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef","commit":null,"dirty":null},
    {"name":"second","alg_ids":["ALG-C-v1"],
     "sha256":"abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789",
     "commit":"0123456789abcdef0123456789abcdef01234567","dirty":false}])");
  const auto r = lg::write_manifest(t.request(), mt::manifest_schema());
  REQUIRE(r.schema_ok);
  const auto card = lg::make_run_card(r.bytes, registry_hash(), &mt::manifest_schema());
  CHECK(card.md.find("- Policy folder: first folder, ALG-A-v1, ALG-B-v1, 0123456789abcdef\n"
                     "- Policy folder: second, ALG-C-v1, abcdef0123456789\n") != std::string::npos);
  t.inputs->tool.policy_folders.as_array()[0].set("sha256", Value::string("0123456789abcdef"));
  CHECK_FALSE(lg::write_manifest(t.request(), mt::manifest_schema()).schema_ok);
}

TEST_CASE("Algorithm 12.4: the deviations of the registry entry and the mark of a changed value", "[manifest][card]") {
  // The card reads models[].deviations; the run's own selection, empty in every manifest of the supplied registry,
  // changes nothing.
  Value m = mt::parse(sample());
  for (Value& e : m.find("models")->as_array()) e.set("deviations_run", Value::array());
  CHECK(lg::make_run_card(text_of(m), registry_hash()).md == mt::read_data("tv_log_008_model_card.md"));
  Value& link = m.find("models")->as_array()[1];
  Value changed = Value::array();
  changed.push_back(Value::string("radar.pt_w"));
  link.set("params_changed", std::move(changed));
  link.set("deviations", Value::array());
  const lg::RunCard card = lg::make_run_card(text_of(m), registry_hash(), &mt::manifest_schema());
  CHECK(card.md.find("| radar.omega0_db=257.6; radar.pt_w=1e+06* |") != std::string::npos);
  CHECK(card.md.find("| SOURCE | - | TV-RAD-001, TV-RAD-002 |") != std::string::npos);
}

TEST_CASE("Algorithm 12.4: run-end card from the builder's bytes equals the --model-card path", "[manifest][card]") {
  const lg::ManifestResult r = lg::write_manifest(mt::Tv006Request{}.request(), mt::manifest_schema());
  REQUIRE(r.schema_ok);
  const lg::ModelCardWriter writer = lg::make_model_card_writer(registry_hash());
  CHECK(writer(r.bytes) == mt::read_data("tv_log_008_model_card.md"));
}

TEST_CASE("Algorithm 12.4: declared WCET from measurements, envelope null, escaping", "[manifest][card]") {
  Value m = mt::parse(sample());
  Value& p = m.find("plugins")->as_array()[0];
  Value dk = mt::parse(mt::read_data("tv_log_006_dk_measured.json"));
  p.set("decision_kinds", std::move(dk));
  p.set("l2_mode", Value::string("KEY"));
  m.find("scenario")->set("truth_envelope", Value::null());
  Value& link = m.find("models")->as_array()[1];
  link.set("approx", Value::string("a|b\\c & 5% $x #1 _y {z} ~ ^"));
  const lg::RunCard card = lg::make_run_card(text_of(m), registry_hash(), &mt::manifest_schema());
  CHECK(card.md.find("| QRAM-RECONFIG=3000 (MEASURED); QRAM-ADMIT=200 (MEASURED) |") !=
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
