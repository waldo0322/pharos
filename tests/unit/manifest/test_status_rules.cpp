// SPDX-License-Identifier: MIT
// tests/unit/manifest/test_status_rules.cpp: the contents by status of CH12 12.7.5, Algorithm 12.3 (TST-LOG-019 style:
// each reason alone, all reasons in order, the validation and experimental cases of REQ-LOG-019), the finiteness rule
// and the other writer refusals, the env.perf merge, and the input contract of manifest_inputs.hpp.
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/errors.hpp"
#include "log/manifest.hpp"
#include "manifest_test_util.hpp"

namespace {

using sim::serial::Member;
using sim::serial::Value;
namespace lg = sim::log;

const Value& at(const Value& v, std::string_view a) { return *v.find(a); }
const Value& at(const Value& v, std::string_view a, std::string_view b) { return *v.find(a)->find(b); }

lg::ManifestResult write(const mt::Tv006Request& t) { return lg::write_manifest(t.request(), mt::manifest_schema()); }

// run.stop of a manifest switched to ABORT_IO / MANIFEST_SCHEMA by FINALIZE: status, the four members, own digest.
void check_switched(const Value& m, std::string_view t_us, std::string_view pointer) {
  CHECK(at(m, "run", "status").as_string() == "ABORT_IO");
  const Value& stop = at(m, "run", "stop");
  REQUIRE(stop.is_object());
  CHECK(stop.find("t_us")->as_string() == t_us);
  CHECK(stop.find("code")->as_string() == "E-IO");
  CHECK(stop.find("rule")->as_string() == "MANIFEST_SCHEMA");
  CHECK(stop.find("message")->as_string() == pointer);
  CHECK(at(m, "manifest_digest").as_string() == lg::manifest_digest(m));
}

// The input model of an item (the builder writes models[] in ID order; ALG-EDF-v1 is models[0] of the sample).
lg::ModelRecord& input_model(mt::Tv006Request& t, std::string_view id) {
  for (lg::ModelRecord& m : t.inputs->resolved->models) {
    if (m.id == id) return m;
  }
  throw std::runtime_error("no model " + std::string(id));
}

}  // namespace

TEST_CASE("12.7.5: a run rejected before S2 takes the REJECTED defaults and passes the schema", "[manifest][status]") {
  mt::Tv006Request t;
  t.inputs = mt::minimal_inputs();
  t.inputs->validation = {{"ERROR", "E-CFG", "CFG_TOML_SYNTAX", std::nullopt,
                           "E-CFG CFG_TOML_SYNTAX scenarios/scn_blair_t1.toml:3:1 - = -: invalid TOML"}};
  t.status = lg::RunStatus::REJECTED;
  t.files.clear();
  lg::FileStats summary;
  summary.path = "summary.csv";
  t.files.push_back(summary);
  const lg::ManifestResult r = write(t);
  INFO(r.bytes);
  CHECK(r.schema_ok);
  const Value m = mt::parse(r.bytes);
  CHECK(at(m, "run", "status").as_string() == "REJECTED");
  CHECK(at(m, "run", "stop").is_null());
  CHECK(at(m, "run", "policy_name").as_string() == "NONE");
  CHECK(at(m, "results").is_null());
  for (std::string_view h : {"hash", "hash_result_keys", "hash_cell", "hash_scenario"}) {
    CHECK(at(m, "config", h).as_string() == lg::kEmptyObjectHash);
  }
  CHECK(at(m, "config", "resolved").as_object().empty());
  CHECK(at(m, "scenario", "load").is_null());
  CHECK(at(m, "scenario", "groups").as_array().empty());
  CHECK(at(m, "scenario", "truth_envelope").is_null());
  CHECK(at(m, "models").as_array().empty());
  CHECK(at(m, "plugins").as_array().empty());
  CHECK(at(m, "logmeta", "tracker_modes").as_array().empty());
  CHECK(at(m, "rng", "draws").as_array().empty());
  CHECK(at(m, "tables", "eta_k").as_array().empty());
  CHECK(at(m, "tables").as_object().size() == 1);
  CHECK(at(m, "log", "level").as_string() == "L1");
  REQUIRE(at(m, "log", "files").as_array().size() == 1);
  CHECK(at(m, "log", "files").as_array()[0].find("path")->as_string() == "summary.csv");
  CHECK(at(m, "flags", "experimental_marks").as_array().empty());
  CHECK(at(m, "flags", "reference_marks").as_array().empty());
  REQUIRE(at(m, "validation").as_array().size() == 1);
  CHECK(at(m, "validation").as_array()[0].find("key")->is_null());
  CHECK(at(m, "validation").as_array()[0].find("severity")->as_string() == "ERROR");
  // Every key of schemas.csv is written, used or not (12.7.1): the thirteen CSV logs of 12.2.5.
  CHECK(at(m, "schemas", "csv").as_object().size() == 13);
}

TEST_CASE("12.7.5: a run rejected at S3 keeps the S2 hashes; hash_scenario is that of {}", "[manifest][status]") {
  mt::Tv006Request t;
  t.inputs->scenario.reset();
  t.inputs->plugins.clear();
  t.inputs->envelope.clear();
  t.status = lg::RunStatus::REJECTED;
  const lg::ManifestResult r = write(t);
  CHECK(r.schema_ok);
  const Value m = mt::parse(r.bytes);
  CHECK(at(m, "config", "hash").as_string() == "23d864730d435ff2ee722576587e5cfa58b6c51f2af8ee7ea76cd65cc3ade0e5");
  CHECK(at(m, "config", "hash_scenario").as_string() == lg::kEmptyObjectHash);
  CHECK(at(m, "models").as_array().size() == 4);
  CHECK(at(m, "results").is_null());
  // The reasons come from models[] and config.resolved, which an S3 rejection keeps (VALIDATION_VARIANT).
  CHECK(at(m, "flags", "exploratory_reasons").as_array().size() == 1);
}

TEST_CASE("12.7.5: an ABORT run carries run.stop; ABORT_USER has a null code", "[manifest][status]") {
  mt::Tv006Request t;
  const sim::core::StopRecord numeric = sim::core::stop_of(sim::core::RunError{
      sim::core::ErrorClass::NUM, 1'250'000, "NUM_CHOL_PIVOT", sim::core::format_message("tracker {}", 3)});
  t.status = lg::RunStatus::ABORT_NUMERIC;
  t.stop = &numeric;
  lg::ManifestResult r = write(t);
  CHECK(r.schema_ok);
  Value m = mt::parse(r.bytes);
  CHECK(at(m, "run", "status").as_string() == "ABORT_NUMERIC");
  CHECK(at(m, "run", "stop").find("t_us")->as_string() == "1250000");
  CHECK(at(m, "run", "stop").find("code")->as_string() == "E-NUM");
  CHECK(at(m, "run", "stop").find("rule")->as_string() == "NUM_CHOL_PIVOT");
  CHECK(at(m, "run", "stop").find("message")->as_string() == std::string(numeric.message.view()));
  CHECK(at(m, "results").is_object());

  const sim::core::StopRecord user = sim::core::stop_of_user(2'000'000, 0);
  t.status = lg::RunStatus::ABORT_USER;
  t.stop = &user;
  r = write(t);
  CHECK(r.schema_ok);
  m = mt::parse(r.bytes);
  CHECK(at(m, "run", "stop").find("code")->is_null());
  CHECK(at(m, "run", "stop").find("rule")->as_string() == "STOP_USER");

  // A stop before the engine's first instant has t_us -1 (CH02 2.4b.3).
  const sim::core::StopRecord early = sim::core::stop_of_bad_alloc(-1);
  t.status = lg::RunStatus::ABORT_RESOURCE;
  t.stop = &early;
  r = write(t);
  CHECK(r.schema_ok);
  CHECK(at(mt::parse(r.bytes), "run", "stop").find("t_us")->as_string() == "-1");
}

TEST_CASE("An extension entry with EXT:<label> in adr: the OK run stays OK (CH02 2.8.1, CH12 12.7.6)",
          "[manifest][status]") {
  mt::Tv006Request t;
  lg::ModelRecord ext = input_model(t, "ALG-EDF-v1");
  ext.id = "ALG-EXT-OFFSET-v1";
  ext.title = "One key for every job (test policy)";
  ext.variant = "STANDARD";
  ext.adr = {"EXT:offset", "ADR-9020"};
  t.inputs->resolved->models.push_back(ext);
  const lg::ManifestResult r = write(t);
  CHECK(r.schema_ok);
  const Value m = mt::parse(r.bytes);
  CHECK(at(m, "run", "status").as_string() == "OK");
  CHECK(at(m, "run", "stop").is_null());
  const Value* written = nullptr;
  for (const Value& e : at(m, "models").as_array())
    if (e.find("id")->as_string() == "ALG-EXT-OFFSET-v1") written = &e;
  REQUIRE(written != nullptr);
  REQUIRE(written->find("adr")->as_array().size() == 2);
  CHECK(written->find("adr")->as_array()[0].as_string() == "EXT:offset");
  CHECK(mt::manifest_schema().validate(m).ok);
  // A label of another form still fails the schema at its element.
  t.inputs->resolved->models.back().adr = {"EXT:off set"};
  const lg::ManifestResult bad = write(t);
  CHECK_FALSE(bad.schema_ok);
  check_switched(mt::parse(bad.bytes), "4000000", "/models/1/adr/0");   // models[] in ID order
}

TEST_CASE("Schema failure: ABORT_IO / MANIFEST_SCHEMA with the earlier t_us, written once", "[manifest][status]") {
  SECTION("OK run: t_us = T_end, the message is the first failing path") {
    mt::Tv006Request t;
    t.inputs->run.scenario_id = "not an id";
    const lg::ManifestResult r = write(t);
    CHECK_FALSE(r.schema_ok);
    const Value m = mt::parse(r.bytes);
    CHECK(at(m, "run", "status").as_string() == "ABORT_IO");
    CHECK(at(m, "run", "stop").find("t_us")->as_string() == "4000000");
    CHECK(at(m, "run", "stop").find("message")->as_string() == "/run/scenario_id");
    CHECK(at(m, "manifest_digest").as_string() == lg::manifest_digest(m));
    // Written without a second check: the object still fails it.
    CHECK_FALSE(mt::manifest_schema().validate(m).ok);
  }
  SECTION("stopped run: the earlier run.stop.t_us is kept") {
    mt::Tv006Request t;
    t.inputs->tool.commit = "XYZ";
    const sim::core::StopRecord user = sim::core::stop_of_user(1'500'000, 0);
    t.status = lg::RunStatus::ABORT_USER;
    t.stop = &user;
    const lg::ManifestResult r = write(t);
    CHECK_FALSE(r.schema_ok);
    const Value m = mt::parse(r.bytes);
    CHECK(at(m, "run", "stop").find("t_us")->as_string() == "1500000");
    CHECK(at(m, "run", "stop").find("code")->as_string() == "E-IO");
    CHECK(at(m, "run", "stop").find("message")->as_string() == "/tool/code/commit");
  }
  SECTION("REJECTED run: -1") {
    mt::Tv006Request t;
    t.inputs = mt::minimal_inputs();
    t.inputs->build.exe_sha256 = "";
    t.status = lg::RunStatus::REJECTED;
    t.results = sim::hash::RecordHasher{}.summary();
    const lg::ManifestResult r = write(t);
    CHECK_FALSE(r.schema_ok);
    const Value m = mt::parse(r.bytes);
    CHECK(at(m, "run", "status").as_string() == "ABORT_IO");
    CHECK(at(m, "run", "stop").find("t_us")->as_string() == "-1");
    CHECK(at(m, "results", "result_hash").as_string() == t.results.result.hex());
    CHECK(at(m, "manifest_digest").as_string() == lg::manifest_digest(m));
  }
}

TEST_CASE("Finiteness: a non-finite number fails at its pointer and is written as null; env.perf drops it",
          "[manifest][status]") {
  mt::Tv006Request t;
  t.inputs->env.perf.emplace_back("nan_probe", std::numeric_limits<double>::quiet_NaN());
  t.extra_perf = {{"inf_probe", std::numeric_limits<double>::infinity()}};
  lg::ManifestResult r = write(t);
  CHECK(r.schema_ok);
  CHECK(at(mt::parse(r.bytes), "env", "perf").find("nan_probe") == nullptr);
  CHECK(at(mt::parse(r.bytes), "env", "perf").find("inf_probe") == nullptr);

  t.inputs->scenario->load->q50 = std::numeric_limits<double>::infinity();
  r = write(t);
  CHECK_FALSE(r.schema_ok);
  const Value m = mt::parse(r.bytes);
  CHECK(at(m, "run", "stop").find("message")->as_string() == "/scenario/load/q50");
  CHECK(at(m, "scenario", "load").find("q50")->is_null());
}

TEST_CASE("Writer refusals: an integer >= 2^53 fails at its own pointer and is written null",
          "[manifest][status][refusal]") {
  mt::Tv006Request t;
  t.inputs->rng_draws[0].draws = std::int64_t{1} << 53;   // purpose 9: rng.draws[3] after the purpose sort
  lg::ManifestResult r;
  REQUIRE_NOTHROW(r = write(t));
  CHECK_FALSE(r.schema_ok);
  const Value m = mt::parse(r.bytes);
  check_switched(m, "4000000", "/rng/draws/3/draws");
  CHECK(at(m, "rng", "draws").as_array()[3].find("draws")->is_null());
  CHECK(at(m, "rng", "draws").as_array()[3].find("purpose")->as_int() == 9);
}

TEST_CASE("Writer refusals: a string that is not UTF-8 fails at its own pointer; two never throw",
          "[manifest][status][refusal]") {
  SECTION("one message") {
    mt::Tv006Request t;
    t.inputs->validation = {{"WARNING", "W-CFG", "CFG_X", std::nullopt, std::string("bad \xff byte")}};
    lg::ManifestResult r;
    REQUIRE_NOTHROW(r = write(t));
    CHECK_FALSE(r.schema_ok);
    const Value m = mt::parse(r.bytes);
    check_switched(m, "4000000", "/validation/0/message");
    CHECK(at(m, "validation").as_array()[0].find("message")->is_null());
  }
  SECTION("two messages: the first in written order is reported, both are written null") {
    mt::Tv006Request t;
    t.inputs->validation = {{"WARNING", "W-CFG", "CFG_X", std::nullopt, std::string("bad \xff byte")},
                            {"WARNING", "W-CFG", "CFG_Y", std::nullopt, std::string("bad \xfe byte")}};
    lg::ManifestResult r;
    REQUIRE_NOTHROW(r = write(t));
    CHECK_FALSE(r.schema_ok);
    const Value m = mt::parse(r.bytes);
    check_switched(m, "4000000", "/validation/0/message");
    CHECK(at(m, "validation").as_array()[0].find("message")->is_null());
    CHECK(at(m, "validation").as_array()[1].find("message")->is_null());
  }
  SECTION("env (outside the digest) is checked too; an earlier run.stop.t_us is kept") {
    mt::Tv006Request t;
    t.inputs->env.cpu_model = std::string("cpu \xff");
    const sim::core::StopRecord user = sim::core::stop_of_user(1'500'000, 0);
    t.status = lg::RunStatus::ABORT_USER;
    t.stop = &user;
    const lg::ManifestResult r = write(t);
    CHECK_FALSE(r.schema_ok);
    const Value m = mt::parse(r.bytes);
    check_switched(m, "1500000", "/env/cpu_model");
    CHECK(at(m, "env", "cpu_model").is_null());
  }
}

TEST_CASE("Writer refusals: member names, duplicate or not UTF-8, are dropped",
          "[manifest][status][refusal]") {
  SECTION("a duplicate name: the later member goes, the pointer names the member") {
    mt::Tv006Request t;
    sim::serial::Object& params = input_model(t, "ALG-EDF-v1").params.as_object();
    params.push_back(Member{"zz.dup", Value::number(1.0)});
    params.push_back(Member{"zz.dup", Value::number(2.0)});
    const lg::ManifestResult r = write(t);
    CHECK_FALSE(r.schema_ok);
    const Value m = mt::parse(r.bytes);
    check_switched(m, "4000000", "/models/0/params/zz.dup");
    const Value& written = *at(m, "models").as_array()[0].find("params");
    std::size_t n = 0;
    for (const Member& p : written.as_object()) n += p.name == "zz.dup" ? 1 : 0;
    CHECK(n == 1);
    CHECK(written.find("zz.dup")->as_double() == 1.0);
  }
  SECTION("a name that is not UTF-8: the member goes, the pointer names its object") {
    mt::Tv006Request t;
    input_model(t, "ALG-EDF-v1").params.set(std::string("bad\xff"), Value::number(1.0));
    const lg::ManifestResult r = write(t);
    CHECK_FALSE(r.schema_ok);
    const Value m = mt::parse(r.bytes);   // the text is UTF-8 again
    check_switched(m, "4000000", "/models/0/params");
    CHECK(at(m, "models").as_array()[0].find("params")->as_object().size() ==
          input_model(t, "ALG-EDF-v1").params.as_object().size() - 1);
  }
  SECTION("clear_unwritable leaves a writable object as it is") {
    Value m = lg::build_manifest(mt::Tv006Request{}.request());
    const Value before = m;
    CHECK_FALSE(lg::clear_unwritable(m).has_value());
    CHECK(sim::serial::json_equal(m, before));
  }
}

TEST_CASE("Writer refusals come before the schema check, whatever their place",
          "[manifest][status][refusal]") {
  // /tool/code/commit (a pattern failure) comes first in the document, the NaN later; the finiteness check runs
  // before the schema check, so the NaN is reported.
  mt::Tv006Request t;
  t.inputs->tool.commit = "XYZ";
  t.inputs->scenario->load->q50 = std::numeric_limits<double>::quiet_NaN();
  const lg::ManifestResult r = write(t);
  CHECK_FALSE(r.schema_ok);
  check_switched(mt::parse(r.bytes), "4000000", "/scenario/load/q50");
}

TEST_CASE("12.7.5: a run without the resolved configuration writes log.level L1 whatever the bus level",
          "[manifest][status]") {
  mt::Tv006Request t;
  t.inputs = mt::minimal_inputs();
  t.status = lg::RunStatus::REJECTED;
  t.files.clear();
  lg::FileStats summary;
  summary.path = "summary.csv";
  t.files.push_back(summary);
  for (lg::LogLevel level : {lg::LogLevel::L0, lg::LogLevel::L3}) {
    t.level = level;
    const lg::ManifestResult r = write(t);
    CHECK(r.schema_ok);
    CHECK(at(mt::parse(r.bytes), "log", "level").as_string() == "L1");
  }
  // A resolved run writes the level of the bus.
  mt::Tv006Request resolved;
  resolved.level = lg::LogLevel::L3;
  CHECK(at(lg::build_manifest(resolved.request()), "log", "level").as_string() == "L3");
}

TEST_CASE("Input contract: the groups without a schema-valid default (manifest_inputs.hpp)", "[manifest][status]") {
  SECTION("env start values not filled: a REJECTED run ends ABORT_IO at /env/wall_start_utc") {
    mt::Tv006Request t;
    t.inputs = mt::minimal_inputs();
    t.inputs->env = lg::EnvInputs{};
    t.status = lg::RunStatus::REJECTED;
    t.results = sim::hash::RecordHasher{}.summary();
    t.files.clear();
    const lg::ManifestResult r = write(t);
    CHECK_FALSE(r.schema_ok);
    const Value m = mt::parse(r.bytes);
    check_switched(m, "-1", "/env/wall_start_utc");
    CHECK(at(m, "results", "result_hash").as_string() == t.results.result.hex());
  }
  SECTION("nothing filled at all: no exception, the first failure is /tool/name") {
    mt::Tv006Request t;
    t.inputs = std::make_unique<lg::ManifestInputs>();
    t.status = lg::RunStatus::REJECTED;
    t.files.clear();
    lg::ManifestResult r;
    REQUIRE_NOTHROW(r = write(t));
    CHECK_FALSE(r.schema_ok);
    check_switched(mt::parse(r.bytes), "-1", "/tool/name");
  }
}

TEST_CASE("env.perf: one map in key order, INF-PERF-v1 value kept on a duplicate", "[manifest][status]") {
  mt::Tv006Request t;
  // INF-PERF-v1 values (a planned item; its code stays) and the observer's extra_perf entries.
  t.inputs->env.perf = {{"peak_working_set_bytes", 52428800.0}, {"look_proc_us_p50", 31.5}, {"look_proc_us_p99", 120.0}};
  t.extra_perf = {{"zz_probe_ms", 3.5}, {"look_proc_us_p50", 99.0}, {"aa_probe", 1.0}};
  const Value m = mt::parse(write(t).bytes);
  const sim::serial::Object& perf = at(m, "env", "perf").as_object();
  REQUIRE(perf.size() == 5);
  CHECK(perf[0].name == "aa_probe");
  CHECK(perf[1].name == "look_proc_us_p50");
  CHECK(perf[1].value.as_double() == 31.5);
  CHECK(perf[4].name == "zz_probe_ms");
}

TEST_CASE("Algorithm 12.3: each reason alone, all reasons in order (TST-LOG-019)", "[manifest][explore][TST-LOG-019]") {
  const auto base = [] {
    Value m = lg::build_manifest(mt::Tv006Request{}.request());
    for (Value& e : m.find("models")->as_array()) {
      e.set("class", Value::string("STANDARD"));
    }
    return m;
  };
  REQUIRE(lg::exploratory_reasons(base()).empty());
  using Edit = void (*)(Value&);
  struct Case {
    const char* reason;
    Edit edit;
  };
  const auto set_purpose = [](Value& m, std::string_view purpose) {
    Value meta = Value::object();
    meta.set("purpose", Value::string(std::string(purpose)));
    m.find("config")->find("resolved")->set("meta", std::move(meta));
  };
  const Case cases[] = {
      {"UNDOCUMENTED_BASIS",
       [](Value& m) {
         Value& e = m.find("models")->as_array()[0];   // ALG-EDF-v1, DESIGN, no deviations
         e.set("adr", Value::array());
       }},
      {"DEFERRED_ITEM", [](Value& m) { m.find("models")->as_array()[0].set("status", Value::string("DEFERRED")); }},
      {"UNKNOWN_KEYS_ALLOWED", [](Value& m) { m.find("flags")->set("allow_unknown_keys", Value::boolean(true)); }},
      {"ORACLE", [](Value& m) { m.find("flags")->set("oracle", Value::boolean(true)); }},
      {"PLUGIN_LENIENT", [](Value& m) { m.find("flags")->set("plugin_lenient", Value::boolean(true)); }},
      {"EXPERIMENTAL_VARIANT",
       [](Value& m) {
         Value marks = Value::array();
         marks.push_back(Value::string("oracle.enabled"));
         m.find("flags")->set("experimental_marks", std::move(marks));
       }},
      {"REFERENCE_CHANGED",
       [](Value& m) {
         Value keys = Value::array();
         keys.push_back(Value::string("radar.omega0_db"));
         m.find("models")->as_array()[1].set("reference_changed", std::move(keys));
       }},
      {"VALIDATION_VARIANT",
       [](Value& m) { m.find("models")->as_array()[2].set("class", Value::string("VALIDATION")); }},
  };
  std::vector<std::string> all;
  Value every = base();
  for (const Case& c : cases) {
    INFO(c.reason);
    Value m = base();
    c.edit(m);
    CHECK(lg::exploratory_reasons(m) == std::vector<std::string>{c.reason});
    c.edit(every);
    all.emplace_back(c.reason);
  }
  CHECK(lg::exploratory_reasons(every) == all);
  lg::apply_exploratory(every);
  CHECK(every.find("flags")->find("exploratory")->as_bool());
  CHECK(every.find("flags")->find("exploratory_reasons")->as_array().size() == all.size());
  Value none = base();
  lg::apply_exploratory(none);
  CHECK_FALSE(none.find("flags")->find("exploratory")->as_bool());
  CHECK(none.find("flags")->find("exploratory_reasons")->as_array().empty());

  // The other carriers of the three new reasons (models[].class, experimental_values, validation_values,
  // flags.reference_marks).
  Value ev = base();
  ev.find("models")->as_array()[3].set("class", Value::string("EXPERIMENTAL"));
  CHECK(lg::exploratory_reasons(ev) == std::vector<std::string>{"EXPERIMENTAL_VARIANT"});
  Value ex = base();
  Value ex_values = Value::array();
  ex_values.push_back(Value::string("plugins.error_mode=LENIENT"));
  ex.find("models")->as_array()[0].set("experimental_values", std::move(ex_values));
  CHECK(lg::exploratory_reasons(ex) == std::vector<std::string>{"EXPERIMENTAL_VARIANT"});
  Value rm = base();
  Value ref_marks = Value::array();
  ref_marks.push_back(Value::string("target_group.rcs_set_m2"));
  rm.find("flags")->set("reference_marks", std::move(ref_marks));
  CHECK(lg::exploratory_reasons(rm) == std::vector<std::string>{"REFERENCE_CHANGED"});
  // A validation variant or value: no reason in a VALIDATION or TEST scenario, VALIDATION_VARIANT in any other.
  for (int carrier = 0; carrier < 2; ++carrier) {
    INFO("carrier " << carrier);
    Value v = base();
    if (carrier == 0) {
      v.find("models")->as_array()[2].set("class", Value::string("VALIDATION"));
    } else {
      Value values = Value::array();
      values.push_back(Value::string("radar.pattern.norm=UNIT-BORESIGHT"));
      v.find("models")->as_array()[2].set("validation_values", std::move(values));
    }
    CHECK(lg::exploratory_reasons(v) == std::vector<std::string>{"VALIDATION_VARIANT"});
    for (std::string_view purpose : {"VALIDATION", "TEST"}) {
      Value w = v;
      set_purpose(w, purpose);
      CHECK(lg::exploratory_reasons(w).empty());
    }
    Value other = v;
    set_purpose(other, "EXPERIMENT");
    CHECK(lg::exploratory_reasons(other) == std::vector<std::string>{"VALIDATION_VARIANT"});
  }
}
