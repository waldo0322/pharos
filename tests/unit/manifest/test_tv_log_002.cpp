// SPDX-License-Identifier: MIT
// tests/unit/manifest/test_tv_log_002.cpp: TV-LOG-002 (CH12 12.7.3) through the manifest unit's configuration hashes
// (config.hash, EQ-12-013 config.hash_result_keys with K_0), K_0 from the real exclusion set X, and the embedded
// schema files against the chapter blocks.
#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/config/hash.hpp"
#include "core/config/schema.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/jcs.hpp"
#include "log/manifest.hpp"
#include "manifest_test_util.hpp"

namespace {

using sim::serial::Value;
namespace lg = sim::log;

constexpr std::string_view kInput =
    "{\"run\": {\"master_seed\": \"20261023\", \"index\": \"7\"},\n"
    " \"radar\": {\"dwell_time_us\": \"1000\", \"pfa\": 1e-06, \"pattern\": {\"angle_arg\": \"BE-SEPARABLE\"}},\n"
    " \"logging\": {\"level\": \"L1\", \"detail_runs_per_cell\": \"2\"},\n"
    " \"target\": [{\"rcs_mean_m2\": 1.0, \"cue_range_m\": 135000.0, \"name\": \"A\xc3\xa9\\\"x\"}],\n"
    " \"evaluation\": {\"lost\": {\"bw_source\": \"MODEL\"}, \"misassoc_count\": \"3\"},\n"
    " \"z_float_examples\": [1e21, 1e20, 1e-7, 0.000001, 100.0, -0.0, 5e-324, 0.1, 123456.789]}\n";

constexpr std::string_view kJcs =
    "{\"evaluation\":{\"lost\":{\"bw_source\":\"MODEL\"},\"misassoc_count\":\"3\"},\"logging\":{\"detail_runs"
    "_per_cell\":\"2\",\"level\":\"L1\"},\"radar\":{\"dwell_time_us\":\"1000\",\"pattern\":{\"angle_arg\":\"B"
    "E-SEPARABLE\"},\"pfa\":0.000001},\"run\":{\"index\":\"7\",\"master_seed\":\"20261023\"},\"target\":[{\"c"
    "ue_range_m\":135000,\"name\":\"A\xc3\xa9\\\"x\",\"rcs_mean_m2\":1}],\"z_float_examples\":[1e+21,10000000"
    "0000000000000,1e-7,0.000001,100,0,5e-324,0.1,123456.789]}";

constexpr std::string_view kFullHash = "23d864730d435ff2ee722576587e5cfa58b6c51f2af8ee7ea76cd65cc3ade0e5";
constexpr std::string_view kResultKeysHash = "1f1085cf50a30c3cef7ba64b9b8049c98ce239c99548b5abba653af7f4f1c8ed";

}  // namespace

TEST_CASE("TV-LOG-002: config.hash and config.hash_result_keys of the printed input (CH12 12.7.3)",
          "[manifest][TV-LOG-002]") {
  const Value input = mt::parse(kInput);
  std::string jcs;
  REQUIRE(sim::serial::write_jcs(input, jcs).ok());
  CHECK(jcs.size() == 407);
  CHECK(jcs == kJcs);
  CHECK(sim::serial::jcs_sha256_hex(input) == kFullHash);
  // K_0 = logging.* for this input (the X keys it holds, without run.master_seed and run.index).
  const std::vector<std::string> x = {"logging.*", "run.index", "run.master_seed"};
  const std::vector<std::string> k0 = lg::result_key_exclusions(x);
  CHECK(k0 == std::vector<std::string>{"logging.*"});
  CHECK(lg::result_keys_hash(input, k0) == kResultKeysHash);

  // logging.level = L3: the full hash changes, h_res does not (REQ-LOG-020).
  Value l3 = input;
  l3.find("logging")->set("level", Value::string("L3"));
  CHECK(sim::serial::jcs_sha256_hex(l3) != kFullHash);
  CHECK(lg::result_keys_hash(l3, k0) == kResultKeysHash);
  // A seed change changes h_res (it holds M and r, unlike H_cfg).
  Value seed = input;
  seed.find("run")->set("master_seed", Value::string("20261024"));
  CHECK(lg::result_keys_hash(seed, k0) != kResultKeysHash);
}

TEST_CASE("EQ-12-013: K_0 from the embedded schema keeps M and r and drops the logging keys", "[manifest][TV-LOG-002][TST-LOG-005]") {
  std::string err;
  const std::optional<sim::core::config::Schema> schema = sim::core::config::Schema::load_embedded(&err);
  INFO(err);
  REQUIRE(schema.has_value());
  const std::vector<std::string> x = sim::core::config::hash_exclusions(*schema);
  const std::vector<std::string> k0 = lg::result_key_exclusions(x);
  CHECK(std::find(x.begin(), x.end(), "run.master_seed") != x.end());
  CHECK(std::find(x.begin(), x.end(), "run.index") != x.end());
  CHECK(std::find(k0.begin(), k0.end(), "run.master_seed") == k0.end());
  CHECK(std::find(k0.begin(), k0.end(), "run.index") == k0.end());
  CHECK(k0.size() + 2 == x.size());
  CHECK(std::find(k0.begin(), k0.end(), "logging.level") != k0.end());
  CHECK(std::find(k0.begin(), k0.end(), "logging.detail_runs_per_cell") != k0.end());
}

TEST_CASE("schemas/manifest.schema.json and campaign_manifest.schema.json are the chapter blocks", "[manifest][schema]") {
  // The serial unit's data holds the blocks extracted from CH12 12.7.6 and 12.10.2 byte for byte; the embedded copies
  // (generated/schema_blob.cpp) must equal them and must compile with the CH02 2.8.7 subset.
  const struct {
    std::string_view path;
    std::string_view extract;
  } files[] = {{lg::kManifestSchemaPath, "manifest.schema.json"},
               {lg::kCampaignManifestSchemaPath, "campaign_manifest.schema.json"}};
  for (const auto& f : files) {
    INFO(f.path);
    const std::string extract = mt::read_file(mt::fs::path(PILOT_REPO_ROOT_U8) / "tests" / "unit" / "serial" / "data" /
                                              std::string(f.extract));
    REQUIRE_FALSE(extract.empty());
    bool found = false;
    for (const auto& e : sim::core::registry::embedded::schema_files()) {
      if (e.path != f.path) continue;
      found = true;
      CHECK(std::string(reinterpret_cast<const char*>(e.bytes.data()), e.bytes.size()) == extract);
    }
    CHECK(found);
    std::string err;
    CHECK(lg::load_embedded_schema(f.path, &err).has_value());
    INFO(err);
  }
  // The repository files are the same blocks.
  for (const auto& f : files) {
    INFO(f.extract);
    const std::string repo = mt::read_file(mt::fs::path(PILOT_REPO_ROOT_U8) / "schemas" / std::string(f.extract));
    REQUIRE_FALSE(repo.empty());
    CHECK(mt::sha_hex(repo) == mt::sha_hex(mt::read_file(mt::fs::path(PILOT_REPO_ROOT_U8) / "tests" / "unit" /
                                                         "serial" / "data" / std::string(f.extract))));
  }
  // JCS hash of {} (CH12 12.7.6): the configuration hashes of a run that did not reach S2.
  CHECK(sim::serial::jcs_sha256_hex(Value::object()) == lg::kEmptyObjectHash);
}

TEST_CASE("load_embedded_schema: compiled once per process, the copies judge alike from several threads",
          "[manifest][schema]") {
  const std::string sample = mt::read_data("tv_log_006_manifest.json");
  Value bad = mt::parse(sample);
  bad.find("run")->set("hostname", Value::string("pc"));
  std::vector<int> verdicts(8, -1);
  {
    std::vector<std::jthread> threads;
    for (std::size_t i = 0; i < verdicts.size(); ++i) {
      threads.emplace_back([&, i] {
        const std::optional<sim::serial::JsonSchema> s = lg::load_embedded_schema(lg::kManifestSchemaPath);
        const Value good = mt::parse(sample);
        verdicts[i] = s && s->validate(good).ok && !s->validate(bad).ok &&
                              s->validate(bad).failure.instance_path == "/run/hostname"
                          ? 1
                          : 0;
      });
    }
  }
  for (int v : verdicts) CHECK(v == 1);
  std::string err;
  CHECK_FALSE(lg::load_embedded_schema("schemas/none.schema.json", &err).has_value());
  CHECK(err == "schemas/none.schema.json: not embedded");
}
