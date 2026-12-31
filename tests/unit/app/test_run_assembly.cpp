// SPDX-License-Identifier: MIT
// Run assembler cases: the manifest of an MXCSR_START run, the fixed waveform table, the per-target RCS keys, the
// false-alarm probability of the rows of tables.eta_k, the stop and folder paths of CH02 2.4b.3 and Algorithm 2.3, and
// rows added to dwells.csv for the bound target when the sensor left it out. Also check T_min and the run's
// pattern passed to the evaluator, the base tables passed to the load estimate, the manifest of a run rejected
// at S3, env.threads and the live exploratory reasons.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/geo.hpp>
#include <pharos/plugin_api.hpp>

#include "app/platform/platform.hpp"
#include "app/run.hpp"
#include "app/run_context.hpp"
#include "app/shared_data.hpp"
#include "app/unit_config.hpp"
#include "control/rrm/threshold.hpp"
#include "core/config/resolve.hpp"
#include "core/errors.hpp"
#include "core/event_queue.hpp"
#include "core/geo/errors.hpp"
#include "core/hash/record_hasher.hpp"
#include "core/hash/sha256.hpp"
#include "core/records/truth_records.hpp"
#include "core/serial/jcs.hpp"
#include "log/run_folder.hpp"
#include "unit/app/app_test_util.hpp"
#include "world/scenario/resolver.hpp"

extern const sim::plugin::detail::Registration sim_reg_edf;   // src/plugins/edf/edf.cpp

using apptest::Case;
using apptest::RunOut;
using sim::Time;
namespace fs = std::filesystem;
namespace cfg = sim::core::config;
using sim::core::Control;
using sim::core::StepKind;

namespace {

const std::string kL3 = "logging.level=\"L3\"";
// The result hash of a run with no record in any of the five streams (CH03 EQ-03-024, EQ-03-025).
const std::string kNoRecordHash = "852eaef7f68636805e71a7df9b8884bc4b4caa91b61f26c44fb90bea9fe1d2e1";

const sim::serial::Value* member(const sim::serial::Value& v, std::string_view a, std::string_view b = {}) {
  const sim::serial::Value* x = v.find(a);
  if (x != nullptr && !b.empty()) x = x->find(b);
  return x;
}

std::string text_of(const sim::serial::Value* v) {
  return v != nullptr && v->is_string() ? v->as_string() : std::string("<none>");
}

std::string stop_field(const RunOut& r, std::string_view name) {
  const sim::serial::Value* stop = member(r.manifest, "run", "stop");
  if (stop == nullptr || !stop->is_object()) return "<no stop>";
  const sim::serial::Value* v = stop->find(name);
  if (v == nullptr) return "<none>";
  return v->is_null() ? std::string("null") : text_of(v);
}

struct Validation {
  std::string severity, rule, key, message;
};

std::vector<Validation> validation_of(const RunOut& r) {
  std::vector<Validation> out;
  const sim::serial::Value* v = r.manifest.find("validation");
  if (v == nullptr || !v->is_array()) return out;
  for (const sim::serial::Value& m : v->as_array()) {
    const sim::serial::Value* key = m.find("key");
    out.push_back(Validation{text_of(m.find("severity")), text_of(m.find("rule")),
                             key != nullptr && key->is_string() ? key->as_string() : std::string(),
                             text_of(m.find("message"))});
  }
  return out;
}

std::vector<Validation> errors_of(const RunOut& r) {
  std::vector<Validation> out;
  for (Validation& v : validation_of(r))
    if (v.severity == "ERROR") out.push_back(std::move(v));
  return out;
}

void info_validation(const RunOut& r) {
  UNSCOPED_INFO("run.stop: " << r.stop_text());
  for (const Validation& v : validation_of(r)) UNSCOPED_INFO(v.message);
}

// DONE (CH12 12.1.3): the status token, the result hash and the SHA-256 of manifest.json; no work folder left.
void check_done(const RunOut& r, const std::string& status) {
  const std::string manifest = apptest::read_text(r.run_dir / "manifest.json");
  REQUIRE(!manifest.empty());
  const std::string hash = status == "REJECTED" ? std::string() : r.result_hash();
  CHECK(r.done == "status=" + status + "\nresult_hash=" + hash +
                      "\nmanifest_sha256=" + sim::hash::to_hex(sim::hash::sha256(manifest)) + "\n");
  CHECK(r.status() == status);
  CHECK(!fs::exists(sim::log::work_folder(r.run_dir)));
  CHECK_FALSE(fs::exists(fs::path(r.run_dir) += ".lock"));
}

std::size_t csv_rows(const RunOut& r, std::string_view file) {
  return apptest::read_csv(r.run_dir / fs::path(file)).rows.size();
}

// The value of "<prefix>0x<hex4>" in a message, or -1.
std::int64_t hex_after(std::string_view message, std::string_view prefix) {
  const std::size_t at = message.find(prefix);
  if (at == std::string_view::npos) return -1;
  const std::string_view h = message.substr(at + prefix.size(), 4);
  std::uint32_t v = 0;
  const std::from_chars_result res = std::from_chars(h.data(), h.data() + h.size(), v, 16);
  return res.ec == std::errc() && res.ptr == h.data() + h.size() ? static_cast<std::int64_t>(v) : -1;
}

// A copy of a scenario file of the tree with text appended (the last table of every file used here is a target or
// target group element, so appended keys belong to it), written next to the data files a test adds.
fs::path scenario_copy(std::string_view tag, std::string_view scenario, std::string_view appended) {
  const fs::path dir = apptest::out_root() / "scenarios" / fs::path(tag);
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  const fs::path file = dir / fs::path(std::string(scenario) + ".toml");
  std::ofstream os(file, std::ios::binary);
  os << apptest::read_text(apptest::repo_root() / "scenarios" / fs::path(std::string(scenario) + ".toml"));
  os << "\n" << appended << "\n";
  return file;
}

// The checks every stopped run of the CH02 2.4b.3 table shares: a valid folder with a three-line DONE, no work
// folder, run.stop in the manifest and in on_run_end, and the run-end files with their header only.
void check_stopped(const RunOut& r, sim::log::RunStatus status, std::string_view token, std::string_view t_us,
                   std::string_view code, std::string_view rule, std::string_view message) {
  info_validation(r);
  CHECK(r.result.status == status);
  CHECK(r.result.reject == sim::app::RejectRule::NONE);
  check_done(r, std::string(token));
  CHECK(stop_field(r, "t_us") == t_us);
  CHECK(stop_field(r, "code") == code);
  CHECK(stop_field(r, "rule") == rule);
  CHECK(stop_field(r, "message") == message);
  REQUIRE(r.run_end_calls == 1);
  REQUIRE(r.run_end);
  CHECK(r.run_end->status == status);
  REQUIRE(r.run_end->stop);
  CHECK(r.run_end->stop->rule == rule);
  CHECK(r.run_end->stop->message == message);
  CHECK(std::to_string(r.run_end->stop->t_us) == t_us);
  CHECK(r.run_end->stop->code.has_value() == (code != "null"));
  for (const char* f : {"targets.csv", "tracks.csv", "quant.csv"}) {
    INFO(f);
    CHECK(fs::exists(r.run_dir / f));
    CHECK(csv_rows(r, f) == 0);
  }
  CHECK(csv_rows(r, "summary.csv") == 125);
}

// A Case whose observer runs `act` once, at the first at_step with time >= t (and kind, if given).
Case at_first_step(std::string tag, Time t, std::function<void()> act,
                   std::optional<StepKind> kind = std::nullopt) {
  Case c{.scenario = "scn_blair_t1", .set_list = {kL3}, .tag = std::move(tag)};
  auto fired = std::make_shared<bool>(false);
  c.at_step = [fired, t, act = std::move(act), kind](StepKind k, Time now, std::int64_t,
                                                   const sim::core::EngineReadView&) {
    if (!*fired && now >= t && (!kind || *kind == k)) {
      *fired = true;
      act();
    }
    return Control::CONTINUE;
  };
  return c;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// The manifest of an MXCSR_START run

TEST_CASE("an MXCSR_START run keeps the manifest groups of configuration resolution", "[app]") {
  const RunOut ok = apptest::run(Case{.scenario = "scn_blair_t1", .set_list = {kL3}, .tag = "d1_ok"});
  REQUIRE(ok.result.status == sim::log::RunStatus::OK);
  const RunOut r = apptest::run(
      Case{.scenario = "scn_blair_t1", .set_list = {kL3}, .tag = "d1_mxcsr", .mxcsr_on_entry = 0x1FC0u});
  info_validation(r);
  CHECK(r.result.status == sim::log::RunStatus::ABORT_RESOURCE);
  check_done(r, "ABORT_RESOURCE");
  CHECK(stop_field(r, "rule") == "MXCSR_START");
  CHECK(stop_field(r, "t_us") == "-1");
  CHECK(stop_field(r, "code") == "E-RES");
  const std::int64_t start = hex_after(stop_field(r, "message"), "MXCSR_START: start=0x");
  CHECK((start & 0xFFC0) == 0x1FC0);
  // The identity campaign resume compares (CH12 Algorithm 12.2) and the other "at resolution" groups (Algorithm 2.8).
  CHECK(text_of(member(r.manifest, "config", "hash_cell")) == text_of(member(ok.manifest, "config", "hash_cell")));
  CHECK(text_of(member(r.manifest, "config", "hash")) == text_of(member(ok.manifest, "config", "hash")));
  CHECK(text_of(member(r.manifest, "config", "hash_cell")) !=
        "44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a");   // not the hash of {}
  REQUIRE(r.manifest.find("validation") != nullptr);
  REQUIRE(ok.manifest.find("validation") != nullptr);
  CHECK(sim::serial::jcs_sha256_hex(*r.manifest.find("validation")) ==
        sim::serial::jcs_sha256_hex(*ok.manifest.find("validation")));
  CHECK(text_of(member(r.manifest, "log", "level")) == "L3");
  CHECK(r.result_hash() == kNoRecordHash);
  for (const char* s : {"truth", "timeline", "meas", "track", "eval"}) CHECK(r.stream_records(s) == 0);
  CHECK(!fs::exists(r.run_dir / "config.resolved.toml"));
  CHECK(!fs::exists(r.run_dir / "scenario.resolved.toml"));
  CHECK(r.run_ending_calls == 0);
  CHECK(r.run_end_calls == 1);
  CHECK((r.mxcsr_after & sim::platform::kMxcsrControlMask) == sim::platform::kMxcsrStandard);
}

// ---------------------------------------------------------------------------------------------------------------------
// The fixed waveform table of CH06 6.3

TEST_CASE("the fixed waveform arrays of CH06 6.3 with other values are refused before the run",
          "[app]") {
  const struct {
    const char* key;
    const char* set;
  } rows[] = {
      {"radar.waveform.tau_e_s",
       "radar.waveform.tau_e_s=[1.35e-06, 2.25e-06, 4.05e-06, 5.85e-06, 1.17e-05, 2.34e-05, 4.68e-05, 5.0e-05]"},
      {"radar.waveform.dr_m", "radar.waveform.dr_m=[22.5, 22.5, 22.5, 22.5, 22.5, 22.5, 90.0, 45.0]"},
      {"radar.waveform.n_sub", "radar.waveform.n_sub=[9, 15, 27, 39, 78, 156, 78, 100]"}};
  int i = 0;
  for (const auto& row : rows) {
    INFO(row.set);
    const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1", .set_list = {row.set},
                                       .tag = "d2_" + std::to_string(i++), .observe = false});
    info_validation(r);
    CHECK(r.result.status == sim::log::RunStatus::REJECTED);
    CHECK(r.result.reject == sim::app::RejectRule::CFG);
    check_done(r, "REJECTED");
    const std::vector<Validation> errors = errors_of(r);
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].rule == "CFG_RANGE");
    CHECK(errors[0].key == row.key);
    // Rejected at stage S2 (CH10 10.1.7: the three waveform arrays are S2 CFG_RANGE): neither resolved file is
    // written (CH02 Algorithm 2.3).
    CHECK(!fs::exists(r.run_dir / "config.resolved.toml"));
    CHECK(!fs::exists(r.run_dir / "scenario.resolved.toml"));
  }
  // The values of the table itself, written out, run as the default does.
  const RunOut same = apptest::run(Case{
      .scenario = "scn_blair_t1",
      .set_list = {"radar.waveform.tau_e_s=[1.35e-06, 2.25e-06, 4.05e-06, 5.85e-06, 1.17e-05, 2.34e-05, 4.68e-05, "
                   "9.36e-05]",
                   "radar.waveform.n_sub=[9, 15, 27, 39, 78, 156, 78, 156]",
                   "radar.waveform.dr_m=[22.5, 22.5, 22.5, 22.5, 22.5, 22.5, 90.0, 90.0]"},
      .tag = "d2_same",
      .observe = false});
  info_validation(same);
  CHECK(same.result.status == sim::log::RunStatus::OK);
  CHECK(same.result.result_hash == apptest::blair_t1().result.result_hash);
}

// ---------------------------------------------------------------------------------------------------------------------
// Dwell counts requested by the policy

TEST_CASE("Static can request three dwells in a two-dwell class unless the scenario withholds K", "[app][policy]") {
  Case c{.scenario = "scn_load_base", .set_list = {"alg.edf.aircraft.k=[3,3,3,3,3,3,3]", "run.end_us=12000000"},
         .tag = "edf_three"};
  const RunOut r = apptest::run(c);
  info_validation(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  std::size_t tracks = 0;
  for (const auto& look : r.looks) {
    if (look.kind != "TRACK") continue;
    CHECK(look.k == 3);
    ++tracks;
  }
  CHECK(tracks > 0);
  CHECK(apptest::read_text(r.run_dir / "model_card.md").find("- Policy may change: K, SHED, REJECT\n") != std::string::npos);

  c.set_list.push_back("radar_control.policy_may_change=[]");
  c.tag = "edf_three_denied";
  const RunOut denied = apptest::run(c);
  REQUIRE(denied.result.status == sim::log::RunStatus::REJECTED);
  const auto errors = errors_of(denied);
  REQUIRE(errors.size() == 1);
  CHECK(errors[0].rule == "CFG_COMBINATION");
  CHECK(errors[0].key == "radar_control.policy_may_change");
}

// ---------------------------------------------------------------------------------------------------------------------
// The per-target RCS keys

TEST_CASE("OU-GRID with a target group that declares no rcs.tau_c_s is refused before the run",
          "[app][multi]") {
  const RunOut r = apptest::run(Case{.scenario = "scn_load_base",
                                     .set_list = {"models.MDL-TGT-RCSCORR-v1=\"OU-GRID\""},
                                     .tag = "d3_ou_missing",
                                     .observe = false});
  info_validation(r);
  CHECK(r.result.status == sim::log::RunStatus::REJECTED);
  CHECK(r.result.reject == sim::app::RejectRule::CFG);
  check_done(r, "REJECTED");
  const std::vector<Validation> errors = errors_of(r);
  CHECK(errors.size() == 100);   // one per generated target
  for (const Validation& e : errors) {
    INFO(e.message);
    CHECK(e.rule == "CFG_REQUIRED");
    CHECK(e.key.rfind("target[", 0) == 0);
    CHECK(e.key.size() > std::string_view(".rcs.tau_c_s").size());
    CHECK(e.key.substr(e.key.size() - std::string_view(".rcs.tau_c_s").size()) == ".rcs.tau_c_s");
  }
  // No event was processed: no events.csv; and no scenario.resolved.toml.
  CHECK(!fs::exists(r.run_dir / "events.csv"));
  CHECK(!fs::exists(r.run_dir / "scenario.resolved.toml"));
}

TEST_CASE("a group that declares its RCS keys runs; the members take the group's values",
          "[app][multi]") {
  // 20 s of SCN-LOAD-BASE are enough to reach the looks of every spawned target.
  SECTION("OU-GRID, group rcs.tau_c_s = 2.0") {
    const RunOut r = apptest::run(Case{.set_list = {"models.MDL-TGT-RCSCORR-v1=\"OU-GRID\"", "run.end_us=20000000"},
                                       .tag = "d3_grp_ou",
                                       .observe = false,
                                       .scenario_file = scenario_copy("d3_grp_ou", "scn_load_base", "rcs.tau_c_s = 2.0")});
    info_validation(r);
    CHECK(r.result.status == sim::log::RunStatus::OK);
    check_done(r, "OK");
    CHECK(r.stream_records("meas") > 0);
  }
}

TEST_CASE("per-target RCS values reach the sampler; OU-GRID without rcs.tau_c_s is refused",
          "[app]") {
  // An explicit target: stage S2 refuses the missing key itself (CFG_REQUIRED at S2, before the run assembler).
  const RunOut missing = apptest::run(Case{.set_list = {"models.MDL-TGT-RCSCORR-v1=\"OU-GRID\""},
                                           .tag = "d3_ou_explicit_missing",
                                           .observe = false});
  CHECK(missing.result.status == sim::log::RunStatus::REJECTED);
  bool required = false;
  for (const Validation& e : errors_of(missing)) required = required || e.rule == "CFG_REQUIRED";
  CHECK(required);
  // Two declared values give two different runs: the target's own tau_c is used.
  const RunOut t2 = apptest::run(Case{.set_list = {"models.MDL-TGT-RCSCORR-v1=\"OU-GRID\""},
                                      .tag = "d3_ou2",
                                      .observe = false,
                                      .scenario_file = scenario_copy("d3_ou2", "scn_blair_t1", "rcs.tau_c_s = 2.0")});
  const RunOut t8 = apptest::run(Case{.set_list = {"models.MDL-TGT-RCSCORR-v1=\"OU-GRID\""},
                                      .tag = "d3_ou8",
                                      .observe = false,
                                      .scenario_file = scenario_copy("d3_ou8", "scn_blair_t1", "rcs.tau_c_s = 8.0")});
  info_validation(t2);
  info_validation(t8);
  REQUIRE(t2.result.status == sim::log::RunStatus::OK);
  REQUIRE(t8.result.status == sim::log::RunStatus::OK);
  CHECK(t2.stream_digest("truth") == t8.stream_digest("truth"));
  CHECK(t2.stream_digest("meas") != t8.stream_digest("meas"));
}

// ---------------------------------------------------------------------------------------------------------------------
// The false-alarm probability of the rows of tables.eta_k

TEST_CASE("the threshold table keeps the false-alarm probability of each row", "[app]") {
  using sim::LookCombine;
  using sim::control::rrm::ThresholdTable;
  const double pfa = 1e-6;
  const ThresholdTable blair_or(pfa, LookCombine::BLAIR_OR, 5);
  const ThresholdTable nci(pfa, LookCombine::NCI, 5);
  for (int k = 1; k <= 5; ++k) {
    CAPTURE(k);
    CHECK(blair_or.track_pfa(k) == pfa);
    CHECK(nci.track_pfa(k) == pfa);
    // BLAIR-OR: eta = -ln P_fa for every dwell decision and every k (EQ-08-028).
    CHECK(std::bit_cast<std::uint64_t>(-std::log(pfa)) == std::bit_cast<std::uint64_t>(blair_or.track_threshold(k)));
  }
  CHECK(std::isnan(blair_or.track_pfa(0)));
  CHECK(std::isnan(blair_or.track_pfa(6)));
  CHECK(std::isnan(nci.track_pfa(0)));
  CHECK(std::isnan(nci.track_pfa(6)));
}

TEST_CASE("tables.eta_k[].pfa is the probability that made the row's threshold", "[app]") {
  // SCN-BLAIR-T1 (BLAIR-OR): every row keeps radar_control.pfa_lin and the threshold -ln P_fa (EQ-08-028).
  const sim::serial::Value* rows = member(apptest::blair_t1().manifest, "tables", "eta_k");
  REQUIRE(rows != nullptr);
  REQUIRE(rows->is_array());
  REQUIRE(rows->as_array().size() == 5);
  for (std::size_t i = 0; i < 5; ++i) {
    CAPTURE(i);
    const sim::serial::Value& row = rows->as_array()[i];
    REQUIRE(row.find("k") != nullptr);
    CHECK(row.find("k")->as_double() == static_cast<double>(i + 1));
    REQUIRE(row.find("pfa") != nullptr);
    const double pfa = row.find("pfa")->as_double();
    CHECK(std::bit_cast<std::uint64_t>(pfa) == std::bit_cast<std::uint64_t>(1e-6));
    CHECK(text_of(row.find("eta_hex")) == "0x402ba18a998fffa0");
    const std::uint64_t eta_bits = std::bit_cast<std::uint64_t>(-std::log(pfa));
    CHECK(text_of(row.find("eta_hex")) == [eta_bits] {
      char buf[24];
      std::snprintf(buf, sizeof buf, "0x%016llx", static_cast<unsigned long long>(eta_bits));
      return std::string(buf);
    }());
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// The time limit of a run and the order of the truth records

TEST_CASE("run.end_us at 2^51 us fails pre-run validation", "[app][REQ-EXE-005]") {
  Case c{.set_list = {"run.end_us=2251799813685248"}, .tag = "end_range", .stop_at_us = 0};
  const RunOut r = apptest::run(c);
  REQUIRE(r.result.status == sim::log::RunStatus::REJECTED);
  const auto errors = errors_of(r);
  REQUIRE(errors.size() == 1);
  CHECK(errors[0].rule == "CFG_RANGE");
  CHECK(errors[0].key == "run.end_us");
}

TEST_CASE("Truth stream interleaves off-grid spawn and end with 50 ms samples in target order",
          "[app][REQ-LOG-021][REQ-LOG-022][REQ-EXE-009]") {
  namespace rec = sim::core::records;
  const auto file = scenario_copy("truth_times", "scn_blair_t1", R"(
[[target]]
name = "short"
kind = "AIRCRAFT-SEGMENTS"
spawn_us = 125000
life_us = 1100000
rcs_mean_m2 = 1.0
cue_range_rule = "DECLARED"
cue_range_m = 200_000.0
segments.x0_m = 5000.0
segments.y0_m = 60000.0
segments.alt_m = 3000.0
segments.speed_mps = 250.0
segments.course_deg = 0.0
)");
  Case c{.set_list = {"logging.level=\"L3\"", "run.end_us=2000000"}, .tag = "truth_times", .scenario_file = file};
  sim::hash::StreamHasher expected("truth", 1);
  c.before_context_gone = [&](const sim::app::RunContext& rc) {
    rec::RecordBuffer buf;
    for (Time t = 0; t < 2000000; t += 25000) {
      if (t == 0 || t == 125000) {
        const std::uint32_t id = t == 0 ? 0 : 1;
        const auto s = rc.targets().query_enu(id, t);
        expected.add(rec::encode(rec::TruthSpawnRec{id, t, rec::TargetClass::AIRCRAFT, id == 0 ? 4.0 : 1.0,
                                                    s.p_enu_m, s.v_enu_mps}, buf));
      }
      if (t == 1225000)
        expected.add(rec::encode(rec::TruthEndRec{1, t, rec::TruthEndReason::DECLARED_END}, buf));
      if (t % 50000 != 0) continue;
      for (std::uint32_t id : {0u, 1u}) {
        if (id == 1 && (t < 125000 || t >= 1225000)) continue;
        const auto s = rc.targets().query_enu(id, t);
        expected.add(rec::encode(rec::TruthSampleRec{id, t, s.p_enu_m, s.v_enu_mps, s.a_enu_mps2}, buf));
      }
    }
  };
  const RunOut r = apptest::run(c);
  info_validation(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  CHECK(r.stream_records("truth") == 40 + 22 + 3);
  CHECK(r.stream_digest("truth") == expected.digest().hex());
}

// ---------------------------------------------------------------------------------------------------------------------
// A target path through the radar site

TEST_CASE("a truth sample within one meter of the radar has empty range and angle cells", "[app][truth]") {
  // Flat earth and a radar height of 0 m. Both targets fly north at 250 m/s and 0 m height: target 1 is at the radar
  // after 2500 m / (250 m/s) = 10 s, target 2 passes 1 m east of it after 20 s.
  const auto flight = [](const std::string& name, const std::string& x0_m, const std::string& y0_m) {
    return "[[target]]\nname = \"" + name + "\"\nkind = \"AIRCRAFT-SEGMENTS\"\nspawn_us = 0\nspawn_outside_ok = true\n"
           "rcs_mean_m2 = 1.0\ncue_range_rule = \"DECLARED\"\ncue_range_m = 200_000.0\nsegments.x0_m = " + x0_m +
           "\nsegments.y0_m = " + y0_m + "\nsegments.alt_m = 0.0\nsegments.speed_mps = 250.0\n"
           "segments.course_deg = 0.0\n";
  };
  const std::string flights = flight("over", "0.0", "-2500.0") + flight("beside", "1.0", "-5000.0");
  const RunOut r = apptest::run(Case{.set_list = {"logging.level=\"L2\"", "run.end_us=90000000"},
                                     .tag = "site_l2",
                                     .observe = false,
                                     .scenario_file = scenario_copy("site_l2", "scn_blair_t1", flights)});
  info_validation(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);

  const apptest::Csv truth = apptest::read_csv(r.run_dir / "truth.csv");
  const auto real = [&truth](std::size_t row, const char* column) { return apptest::csv_real(truth.at(row, column)); };
  std::size_t at_site = 0, at_1m = 0, later = 0, empty_cells = 0;
  for (std::size_t i = 0; i < truth.rows.size(); ++i) {
    const std::string& target = truth.at(i, "target_id");
    const std::string& t_us = truth.at(i, "t_us");
    if (target == "1" && t_us == "10000000") at_site = i;
    if (target == "2" && t_us == "20000000") at_1m = i;
    if (target == "1" && t_us == "89950000") later = i;
    for (const char* column : {"range_m", "b_rad", "e_rad"}) empty_cells += truth.at(i, column).empty() ? 1 : 0;
  }
  REQUIRE(at_site > 0);
  REQUIRE(at_1m > at_site);
  REQUIRE(later > at_1m);
  // 0 m: the position is there, its range and angles are not, and it is outside the coverage.
  CHECK(real(at_site, "p_e_m") == 0.0);
  CHECK(real(at_site, "p_n_m") == 0.0);
  CHECK(real(at_site, "p_u_m") == 0.0);
  for (const char* column : {"range_m", "b_rad", "e_rad"}) CHECK(truth.at(at_site, column).empty());
  CHECK(truth.at(at_site, "in_cov") == "0");
  CHECK(empty_cells == 3);   // no other sample is nearer than 1 m
  // Exactly 1 m, due east of a radar that faces north: a bearing of a quarter turn.
  CHECK(real(at_1m, "range_m") == 1.0);
  CHECK(real(at_1m, "b_rad") == std::acos(0.0));
  CHECK(real(at_1m, "e_rad") == 0.0);
  CHECK(truth.at(at_1m, "in_cov") == "0");
  // Target 1 at 89.95 s, 250 * 89.95 - 2500 m north of the radar.
  CHECK(real(later, "range_m") == 19987.5);
  CHECK(truth.at(later, "in_cov") == "1");
  // The envelope covers the samples with a range.
  const sim::serial::Value* envelope = member(r.manifest, "scenario", "truth_envelope");
  REQUIRE(envelope != nullptr);
  REQUIRE(envelope->find("range_m") != nullptr);
  CHECK(envelope->find("range_m")->as_array()[0].as_double() == 1.0);

  const RunOut l0 = apptest::run(Case{.set_list = {"logging.level=\"L0\"", "run.end_us=90000000"},
                                      .tag = "site_l0",
                                      .observe = false,
                                      .scenario_file = scenario_copy("site_l0", "scn_blair_t1", flights)});
  REQUIRE(l0.result.status == sim::log::RunStatus::OK);
  CHECK(!fs::exists(l0.run_dir / "truth.csv"));
  CHECK(l0.result_hash() == r.result_hash());
}

// ---------------------------------------------------------------------------------------------------------------------
// The stop paths of CH02 2.4b.3 (SCN-BLAIR-T1, L3, injected stops)

TEST_CASE("RunAbort of each class, bad_alloc, any other exception and DomainError from a step",
          "[app][stop]") {
  using sim::core::ErrorClass;
  using sim::log::RunStatus;
  SECTION("RunAbort{PLG} at the first step") {
    const RunOut r = apptest::run(at_first_step("r1_plg", 0, [] {
      sim::core::abort_run(ErrorClass::PLG, 0, "INJECTED", "class {}", 1);
    }));
    check_stopped(r, RunStatus::ABORT_PLUGIN, "ABORT_PLUGIN", "0", "E-PLG", "INJECTED", "INJECTED: class 1");
    CHECK(r.run_ending_calls == 0);
  }
  SECTION("RunAbort{NUM} stamped 123 at the first step of 20 000 000: the engine time is recorded") {
    const RunOut r = apptest::run(at_first_step("r1_num", 20000000, [] {
      sim::core::abort_run(ErrorClass::NUM, 123, "INJECTED", "class {}", 2);
    }));
    check_stopped(r, RunStatus::ABORT_NUMERIC, "ABORT_NUMERIC", "20000000", "E-NUM", "INJECTED", "INJECTED: class 2");
    CHECK(r.run_ending_calls == 0);
  }
  SECTION("RunAbort{RES} at 20 150 000") {
    const RunOut r = apptest::run(at_first_step("r1_res", 20150000, [] {
      sim::core::abort_run(ErrorClass::RES, 20150000, "INJECTED", "class {}", 3);
    }));
    check_stopped(r, RunStatus::ABORT_RESOURCE, "ABORT_RESOURCE", "20150000", "E-RES", "INJECTED",
                  "INJECTED: class 3");
  }
  SECTION("RunAbort{IO} at 50 000 000") {
    const RunOut r = apptest::run(at_first_step("r1_io", 50000000, [] {
      sim::core::abort_run(ErrorClass::IO, 50000000, "INJECTED", "class {}", 4);
    }));
    check_stopped(r, RunStatus::ABORT_IO, "ABORT_IO", "50000000", "E-IO", "INJECTED", "INJECTED: class 4");
  }
  SECTION("std::bad_alloc at 10 000 000") {
    const RunOut r = apptest::run(at_first_step("r1_mem", 10000000, [] { throw std::bad_alloc(); }));
    check_stopped(r, RunStatus::ABORT_RESOURCE, "ABORT_RESOURCE", "10000000", "E-RES", "MEMORY", "MEMORY");
  }
  SECTION("any other exception at 10 000 000") {
    const RunOut r =
        apptest::run(at_first_step("r1_other", 10000000, [] { throw std::runtime_error("injected"); }));
    check_stopped(r, RunStatus::ABORT_RESOURCE, "ABORT_RESOURCE", "10000000", "E-RES", "INTERNAL", "INTERNAL");
  }
  SECTION("sim::geo::DomainError at 10 000 000") {
    const RunOut r = apptest::run(
        at_first_step("r1_geo", 10000000, [] { throw sim::geo::DomainError(sim::geo::kRuleRMin); }));
    check_stopped(r, RunStatus::ABORT_NUMERIC, "ABORT_NUMERIC", "10000000", "E-NUM", "GEO_R_MIN",
                  "GEO_R_MIN: range must be at least 1 m and cannot be NaN");
  }
}

TEST_CASE("an exception in on_run_start stops the run before the first instant", "[app][stop]") {
  Case c{.scenario = "scn_blair_t1", .set_list = {kL3}, .tag = "r1_run_start"};
  c.on_run_start = [] { throw std::runtime_error("injected"); };
  const RunOut r = apptest::run(c);
  check_stopped(r, sim::log::RunStatus::ABORT_RESOURCE, "ABORT_RESOURCE", "-1", "E-RES", "INTERNAL", "INTERNAL");
  CHECK(r.run_ending_calls == 0);
  const apptest::Csv events = apptest::read_csv(r.run_dir / "events.csv");
  std::vector<std::string> kinds;
  for (std::size_t i = 0; i < events.rows.size(); ++i) {
    kinds.push_back(events.at(i, "event"));
    CHECK(events.at(i, "t_us") == "0");
  }
  CHECK(kinds == std::vector<std::string>{"ERROR", "RUN_END"});
}

TEST_CASE("the MXCSR end check stops the run at T_end without run-end records", "[app][stop]") {
  Case c{.scenario = "scn_blair_t1", .set_list = {kL3, "run.end_us=30000000"}, .tag = "r1_mxcsr_end"};
  auto set = std::make_shared<bool>(false);
  c.at_step = [set](StepKind k, Time t, std::int64_t, const sim::core::EngineReadView&) {
    if (!*set && k == StepKind::QUEUE_ITEM && t == 30000000) {   // a step of the T_end instant, before SCENARIO_END
      *set = true;
      sim::platform::restore_mxcsr(0x1FC0u);
    }
    return Control::CONTINUE;
  };
  const RunOut r = apptest::run(c);
  info_validation(r);
  CHECK(r.result.status == sim::log::RunStatus::ABORT_RESOURCE);
  check_done(r, "ABORT_RESOURCE");
  CHECK(stop_field(r, "t_us") == "30000000");
  CHECK(stop_field(r, "code") == "E-RES");
  CHECK(stop_field(r, "rule") == "MXCSR_END");
  const std::string message = stop_field(r, "message");
  CHECK((hex_after(message, "MXCSR_END: start=0x") & 0xFFC0) == 0x1F80);
  CHECK((hex_after(message, ", end=0x") & 0xFFC0) == 0x1FC0);
  CHECK(r.run_ending_calls == 0);
  CHECK(csv_rows(r, "targets.csv") == 0);
  CHECK(csv_rows(r, "tracks.csv") == 0);
  CHECK((r.mxcsr_after & sim::platform::kMxcsrControlMask) == sim::platform::kMxcsrStandard);
}

TEST_CASE("STOP_USER before the first instant, at an instant boundary and at a dispatch step",
          "[app][stop]") {
  using sim::log::RunStatus;
  SECTION("before_instant answers STOP_USER at once: no record") {
    Case c{.scenario = "scn_blair_t1", .set_list = {kL3}, .tag = "r1_user_first"};
    c.before_instant = [](Time) { return Control::STOP_USER; };
    const RunOut r = apptest::run(c);
    check_stopped(r, RunStatus::ABORT_USER, "ABORT_USER", "-1", "null", "STOP_USER", "STOP_USER: step=-1");
    CHECK(r.run_ending_calls == 1);
    CHECK(r.run_ending_status == RunStatus::ABORT_USER);
    CHECK(r.result_hash() == kNoRecordHash);
  }
  SECTION("before_instant answers STOP_USER for t >= 20 101 000: the last finished instant") {
    Case c{.scenario = "scn_blair_t1", .set_list = {kL3}, .tag = "r1_user_instant"};
    c.before_instant = [](Time t) { return t >= 20101000 ? Control::STOP_USER : Control::CONTINUE; };
    const RunOut r = apptest::run(c);
    check_stopped(r, RunStatus::ABORT_USER, "ABORT_USER", "20100000", "null", "STOP_USER", "STOP_USER: step=-1");
    CHECK(r.run_ending_calls == 1);
  }
  SECTION("at_step(DISPATCH) answers STOP_USER for t >= 20 000 000") {
    Case c{.scenario = "scn_blair_t1", .set_list = {kL3}, .tag = "r1_user_dispatch"};
    c.at_step = [](StepKind k, Time t, std::int64_t, const sim::core::EngineReadView&) {
      return k == StepKind::DISPATCH && t >= 20000000 ? Control::STOP_USER : Control::CONTINUE;
    };
    const RunOut r = apptest::run(c);
    check_stopped(r, RunStatus::ABORT_USER, "ABORT_USER", "20000000", "null", "STOP_USER", "STOP_USER: step=3");
    CHECK(r.run_ending_calls == 1);
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// Folder rules of Algorithm 2.3 and the campaign-cell path

TEST_CASE("A busy single run refuses even an overwrite before checking or recovering folders", "[app][folder][lock]") {
  Case c{.keep_out = true};
  SECTION("a completed run exists") { c.tag = "busy_present"; }
  SECTION("a displaced run awaits recovery") {
    c.tag = "busy_displaced";
    c.overwrite = true;
  }
  const fs::path parent = apptest::out_root() / c.tag / "SCN-BLAIR-T1";
  const fs::path dir = parent / "s1996-r00000";
  const fs::path tmp = parent / "s1996-r00000.tmp";
  const fs::path trash = parent / "s1996-r00000.trash";
  const fs::path file = parent / "s1996-r00000.lock";
  fs::create_directories(tmp);
  fs::create_directories(trash);
  std::ofstream(tmp / "config.resolved.toml") << "in progress";
  std::ofstream(trash / "DONE") << "previous";
  if (!c.overwrite) fs::create_directory(dir);
  {
    const auto lock = sim::log::lock_output(dir / "");
    REQUIRE(lock.status() == sim::platform::FileLock::Status::held);
    REQUIRE(fs::exists(file));
    const RunOut r = apptest::run(c);
    CHECK(r.result.status == sim::log::RunStatus::ABORT_IO);
    CHECK(r.result.output_error.find("Another PHAROS program") != std::string::npos);
    CHECK(r.run_id.empty());
    CHECK(fs::exists(dir) == !c.overwrite);
    CHECK(apptest::read_text(tmp / "config.resolved.toml") == "in progress");
    CHECK(apptest::read_text(trash / "DONE") == "previous");
    CHECK(fs::exists(file));
  }
  CHECK_FALSE(fs::exists(file));
}

TEST_CASE("A run holds the lock while it writes and releases it on return", "[app][folder][lock]") {
  using sim::platform::FileLock;
  const fs::path file = apptest::out_root() / "writer" / "SCN-BLAIR-T1" / "s1996-r00000.lock";
  Case c{.tag = "writer"};
  bool busy = false;
  c.on_run_start = [&] { busy = FileLock(file).status() == FileLock::Status::busy; };
  const RunOut r = apptest::run(c);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  CHECK(busy);
  CHECK_FALSE(fs::exists(file));
  c.keep_out = true;
  CHECK(apptest::run(c).result.reject == sim::app::RejectRule::OUTPUT_EXISTS);
  CHECK_FALSE(fs::exists(file));
}

TEST_CASE("--overwrite replaces the run folder; a stale work folder is removed", "[app][folder]") {
  SECTION("overwrite") {
    const RunOut first = apptest::run(Case{.scenario = "scn_blair_t1", .tag = "r1_overwrite", .observe = false});
    REQUIRE(first.result.status == sim::log::RunStatus::OK);
    { std::ofstream(first.run_dir / "marker.txt") << "old"; }
    const RunOut second = apptest::run(
        Case{.scenario = "scn_blair_t1", .tag = "r1_overwrite", .observe = false, .keep_out = true, .overwrite = true});
    CHECK(second.result.status == sim::log::RunStatus::OK);
    check_done(second, "OK");
    CHECK(!fs::exists(second.run_dir / "marker.txt"));
    CHECK(!fs::exists(sim::log::trash_folder(second.run_dir)));
    CHECK(second.result.result_hash == first.result.result_hash);
  }
  SECTION("stale <run>.tmp") {
    const fs::path run_dir = apptest::out_root() / "r1_stale" / "SCN-BLAIR-T1" / "s1996-r00000";
    std::error_code ec;
    fs::remove_all(apptest::out_root() / "r1_stale", ec);
    const fs::path stale = sim::log::work_folder(run_dir);
    fs::create_directories(stale / "inputs");
    { std::ofstream(stale / "stale.txt") << "stale"; }
    { std::ofstream(stale / "inputs" / "stale.bin") << "stale"; }
    const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1", .tag = "r1_stale", .observe = false, .keep_out = true});
    CHECK(r.result.status == sim::log::RunStatus::OK);
    REQUIRE(r.run_dir == run_dir);
    check_done(r, "OK");
    CHECK(!fs::exists(r.run_dir / "stale.txt"));
    CHECK(!fs::exists(r.run_dir / "inputs"));
  }
}

TEST_CASE("a campaign cell runs as --run with the same run index", "[app][folder]") {
  const sim::app::SharedData shared = apptest::shared_data();
  const fs::path file = apptest::repo_root() / "scenarios" / "scn_arc_single.toml";
  cfg::ResolveOptions opt;
  opt.deploy_root = shared.deploy_root();
  opt.run_index = 0;
  opt.plugins = shared.plugins();
  cfg::ResolveResult res = cfg::resolve_config(cfg::ScenarioInput{file, std::nullopt}, opt, shared.schema(),
                                               shared.registry(), cfg::DiskFileSource());
  REQUIRE(res.config);
  REQUIRE(!res.log.has_error());
  const sim::app::SharedData::CellConfig cell{*res.config, res.log};
  const sim::app::CampaignCellRef ref{"CAMP-RV", 2, 1, std::nullopt, 0};
  const struct {
    std::uint32_t r;
    const char* run_id;
    const char* hash16;
    const char* level;
  } rows[] = {{0, "CAMP-RV/c00002/r00000", "dbdeb92af3d397b2", "L3"}, {3, "CAMP-RV/c00002/r00003", "db4cefa105e89377", "L1"}};
  for (const auto& row : rows) {
    CAPTURE(row.r);
    const RunOut c = apptest::run(Case{.scenario = "scn_arc_single", .run_index = row.r,
                                       .tag = "r1_cell_" + std::to_string(row.r), .observe = false, .cell = &cell,
                                       .cell_ref = ref});
    const RunOut s = apptest::run(Case{.scenario = "scn_arc_single", .run_index = row.r,
                                       .tag = "r1_single_" + std::to_string(row.r), .observe = false});
    info_validation(c);
    REQUIRE(c.result.status == sim::log::RunStatus::OK);
    REQUIRE(s.result.status == sim::log::RunStatus::OK);
    CHECK(c.run_id == row.run_id);
    CHECK(c.result.result_hash == s.result.result_hash);
    CHECK(c.result_hash().substr(0, 16) == row.hash16);
    CHECK(apptest::read_text(c.run_dir / "config.resolved.toml") == apptest::read_text(s.run_dir / "config.resolved.toml"));
    CHECK(apptest::read_text(c.run_dir / "scenario.resolved.toml") ==
          apptest::read_text(s.run_dir / "scenario.resolved.toml"));
    CHECK(text_of(member(c.manifest, "log", "level")) == row.level);
  }
}

TEST_CASE("standard scenarios reproduce the calibrated and published monopulse hashes", "[app][monopulse]") {
  const struct {
    const char* scenario;
    std::int64_t seed;
    const char* calibrated_hash;
    const char* linear_hash;
  } cases[] = {
      {"scn_blair_t1", 1996, "9acb09f497ca5bad", "89fcd4338742a631"},
      {"scn_arc_single", 1101, "dbdeb92af3d397b2", "43869e71173834e8"},
      {"scn_load_base", 20270202, "e991d4614b409021", "49399e115143cd30"}};
  for (const auto& row : cases) {
    for (bool linear : {false, true}) {
      CAPTURE(row.scenario, row.seed, linear);
      Case c{.scenario = row.scenario, .seed = row.seed,
             .tag = std::string(linear ? "mono_signal_" : "mono_cal_") + row.scenario, .observe = false};
      if (linear) c.set_list = {"models.MDL-RAD-MONOPULSE-v1=\"BLAIR-SIGNAL\""};
      const RunOut r = apptest::run(c);
      info_validation(r);
      REQUIRE(r.result.status == sim::log::RunStatus::OK);
      CHECK(r.result_hash().substr(0, 16) == (linear ? row.linear_hash : row.calibrated_hash));
    }
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// Rows added to dwells.csv for the bound target when the sensor left it out

TEST_CASE("a dwell after the bound target's end has a NOT_ALIVE row", "[app][rows]") {
  // With the probe: the posterior range after each look gives the band of the next request (CH09 EQ-09-004).
  const RunOut r =
      apptest::run(Case{.scenario = "scn_blair_t1", .set_list = {kL3, "run.end_us=170000000"}, .tag = "r2_not_alive"});
  info_validation(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  const apptest::Csv d = apptest::read_csv(r.run_dir / "dwells.csv");
  std::vector<std::string> starts;
  for (std::size_t i = 0; i < d.rows.size(); ++i) {
    if (d.at(i, "truth_gate_reason") != "NOT_ALIVE") continue;
    starts.push_back(d.at(i, "start_us"));
    CHECK(d.at(i, "truth_bound") == "1");
    CHECK(d.at(i, "truth_in_gate") == "0");
    CHECK(d.at(i, "truth_t_us") == d.at(i, "start_us"));   // the truth time of a one-dwell look of this run
    CHECK(apptest::csv_int(d.at(i, "truth_t_us")).value_or(0) >= 165000000);   // T1 ends at 165 s
    for (const char* col : {"truth_range_m", "truth_b_rad", "truth_e_rad", "truth_vr_mps", "truth_bin"})
      CHECK(d.at(i, col).empty());
  }
  // The first look after the end of the target is the first TRACK look at or after 165 s of the periods of table
  // blair6 (CH09 EQ-09-001, EQ-09-004), each the period of the band of the posterior range after the look before:
  // 164 780 000 + 980 000 us. The track keeps its binding for some looks more.
  const apptest::EdfLooks want =
      apptest::edf_track_looks(apptest::table_blair6(), 700000, 165000000, apptest::posterior_range(r));
  CHECK(want.next_release == 165760000);
  REQUIRE(!starts.empty());
  CHECK(starts.front() == std::to_string(want.next_release));
}

TEST_CASE("a dwell whose gate misses the alive bound target has a RANGE_GATE row with its truth",
          "[app][rows]") {
  constexpr Time first_gate_us = 156700000;
  struct Truth {
    bool have = false;
    sim::world::TruthStateEnu s{};
    sim::geo::Site site{};
  };
  auto truth = std::make_shared<Truth>();
  // One band of 4 s in place of table blair6 (all three keys: the arrays must have one length, CFG_CROSS_KEY X3).
  Case c{.scenario = "scn_blair_t6",
         .set_list = {kL3, "alg.edf.aircraft.band_edges_m=[0.0]", "alg.edf.aircraft.period_us=[4000000]",
                      "alg.edf.aircraft.k=[1]"},
         .tag = "r2_gate"};
  c.before_context_gone = [truth](const sim::app::RunContext& rc) {
    truth->s = rc.targets().query_enu(0, first_gate_us);
    truth->site = rc.units().geo.site;
    truth->have = true;
  };
  const RunOut r = apptest::run(c);
  info_validation(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  REQUIRE(truth->have);
  REQUIRE(truth->s.alive);
  const apptest::Csv d = apptest::read_csv(r.run_dir / "dwells.csv");
  // The first RANGE_GATE row of the file (dwells.csv rows are in dwell start order).
  std::optional<std::size_t> row;
  for (std::size_t i = 0; i < d.rows.size() && !row; ++i)
    if (d.at(i, "truth_gate_reason") == "RANGE_GATE") row = i;
  REQUIRE(row);
  const std::size_t i = *row;
  for (std::size_t j = 1; j < d.rows.size(); ++j)
    CHECK(apptest::csv_int(d.at(j - 1, "start_us")).value_or(0) <= apptest::csv_int(d.at(j, "start_us")).value_or(-1));
  CHECK(d.at(i, "start_us") == std::to_string(first_gate_us));
  CHECK(d.at(i, "job_id") == "47");
  CHECK(d.at(i, "truth_target_id") == "0");
  CHECK(d.at(i, "truth_bound") == "1");
  CHECK(d.at(i, "truth_in_gate") == "0");
  CHECK(d.at(i, "truth_t_us") == std::to_string(first_gate_us));
  // The four truth values recomputed from the target's ENU state at truth_t_us (CH04 EQ-04-009, EQ-04-033).
  const sim::geo::Rbe rbe = sim::geo::enu_to_rbe(truth->site, truth->s.p_enu_m);
  const double vr = sim::geo::range_rate(truth->s.p_enu_m, truth->s.v_enu_mps);
  const auto bits = [](std::optional<double> v) { return v ? std::bit_cast<std::uint64_t>(*v) : 0u; };
  CHECK(bits(apptest::csv_real(d.at(i, "truth_range_m"))) == std::bit_cast<std::uint64_t>(rbe.range_m));
  CHECK(bits(apptest::csv_real(d.at(i, "truth_b_rad"))) == std::bit_cast<std::uint64_t>(rbe.b_rad));
  CHECK(bits(apptest::csv_real(d.at(i, "truth_e_rad"))) == std::bit_cast<std::uint64_t>(rbe.e_rad));
  CHECK(bits(apptest::csv_real(d.at(i, "truth_vr_mps"))) == std::bit_cast<std::uint64_t>(vr));
  // Outside the gate: |r - r_hat| > the gate half width.
  const double r_hat = apptest::csv_real(d.at(i, "r_hat_m")).value_or(0.0);
  CHECK(std::abs(rbe.range_m - r_hat) > apptest::csv_real(d.at(i, "gate_half_m")).value_or(0.0));
  for (const char* col : {"truth_bin", "truth_rcs_m2", "truth_snr_mean_lin", "truth_snr_inst_lin", "truth_sigma_lin",
                          "truth_pointing_loss_db", "truth_scan_gain_db", "truth_doppler_loss_db", "truth_illum",
                          "truth_obs_snr_lin", "truth_bin_det", "truth_det_id", "truth_n_contrib", "truth_merged"}) {
    INFO(col);
    CHECK(d.at(i, col).empty());
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// The track's last look, with and without a sensor row for the assigned target.

TEST_CASE("the look that deletes a track keeps the binding in dwells.csv", "[app][rows]") {
  for (bool outside : {false, true}) {
    CAPTURE(outside);
    // Low gain prevents initialization. On T6 the first range-gate miss ends the track under COUNT-K with K = 1.
    Case c{.scenario = outside ? "scn_blair_t6" : "scn_blair_t1", .tag = outside ? "last_gate" : "last_init"};
    c.set_list = {kL3, "radar.gain_lin=1.0", "run.end_us=5000000"};
    if (outside) {
      c.set_list = {kL3, "alg.edf.aircraft.band_edges_m=[0.0]", "alg.edf.aircraft.period_us=[4000000]",
                    "alg.edf.aircraft.k=[1]", "models.MDL-TRK-DELETE-v1='COUNT-K'", "track_mgmt.delete.count_k=1"};
    }
    const RunOut r = apptest::run(c);
    info_validation(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    const auto looks = apptest::read_csv(r.run_dir / "looks.csv");
    const auto dwells = apptest::read_csv(r.run_dir / "dwells.csv");
    std::size_t matches = 0;
    for (std::size_t i = 0; i < looks.rows.size(); ++i) {
      if (looks.at(i, "deleted") != "1") continue;
      CHECK(looks.at(i, "delete_reason") == (outside ? "COUNT_K" : "INIT_FAIL"));
      CHECK(looks.at(i, "truth_target_id") == "0");
      for (std::size_t j = 0; j < dwells.rows.size(); ++j) {
        if (dwells.at(j, "job_id") != looks.at(i, "job_id")) continue;
        ++matches;
        CHECK(dwells.at(j, "truth_target_id") == "0");
        CHECK(dwells.at(j, "truth_bound") == "1");
        CHECK(dwells.at(j, "truth_in_gate") == (outside ? "0" : "1"));
        CHECK(dwells.at(j, "truth_gate_reason") == (outside ? "RANGE_GATE" : ""));
        CHECK(dwells.at(j, "n_rows") == "1");
      }
    }
    CHECK(matches == 1);
  }
}

TEST_CASE("a dwell without a track or assignment adds no target row", "[app][rows]") {
  struct Sink : sim::core::IRecordSink {
    int parts = 0, closes = 0;
    void hash_record(sim::core::StreamId, std::span<const std::byte>) override {}
    void row(sim::core::FileId, const sim::core::RowView&) override {}
    void row_part(sim::core::FileId, const sim::core::RowKey&, const sim::core::RowPart&) override { ++parts; }
    void row_close(sim::core::FileId, const sim::core::RowKey&) override { ++closes; }
    void warn(std::string_view, Time, const sim::core::RowView&) override {}
  } sink;
  Case c{.scenario = "scn_blair_t1", .set_list = {kL3, "run.end_us=2000000"}, .tag = "unassigned"};
  c.before_context_gone = [&](const sim::app::RunContext& rc) {
    sim::app::WorldRecorder recorder(sink, {});
    sim::core::DwellCommand cmd{};
    sim::control::StartedLook look{};
    look.cmd = {&cmd, 1};
    for (sim::TrackId id : {0u, 2u}) {   // only track 1 has a binding in this run
      look.exec.track = cmd.track_id = id;
      recorder.look_closed(look, {}, rc.evaluator(), rc.targets());
    }
  };
  REQUIRE(apptest::run(c).result.status == sim::log::RunStatus::OK);
  CHECK(sink.closes == 2);
  CHECK(sink.parts == 0);
}

// ---------------------------------------------------------------------------------------------------------------------
// The status code of a stop record

TEST_CASE("the run status code of every row of the CH02 2.4b.3 table", "[app]") {
  using sim::core::records::RunStatus;
  using sim::core::ErrorClass;
  CHECK(sim::core::run_status_of(sim::core::stop_of_bad_alloc(5)) == RunStatus::ABORT_RESOURCE);
  CHECK(sim::core::run_status_of(sim::core::stop_of_other_exception(5)) == RunStatus::ABORT_RESOURCE);
  CHECK(sim::core::run_status_of(sim::core::stop_of_mxcsr_end(5, 0x1F80, 0x1FC0)) == RunStatus::ABORT_RESOURCE);
  CHECK(sim::core::run_status_of(sim::core::stop_of_user(5, 2)) == RunStatus::ABORT_USER);
  const struct {
    ErrorClass cls;
    RunStatus code;
  } rows[] = {{ErrorClass::PLG, RunStatus::ABORT_PLUGIN}, {ErrorClass::NUM, RunStatus::ABORT_NUMERIC},
              {ErrorClass::RES, RunStatus::ABORT_RESOURCE}, {ErrorClass::IO, RunStatus::ABORT_IO}};
  for (const auto& row : rows) {
    const sim::core::RunError e{row.cls, 7, "X", sim::core::MessageText()};
    CHECK(sim::core::run_status_of(sim::core::stop_of(e)) == row.code);
  }
  CHECK(sim::core::run_status_code("OK") == RunStatus::OK);
  CHECK(sim::core::run_status_code("REJECTED") == RunStatus::REJECTED);
  CHECK(sim::core::run_status_code("ABORT") == RunStatus::NONE);
  // The codes are the finaliser's (log::RunStatus) code for code.
  CHECK(static_cast<int>(sim::core::run_status_code("ABORT_IO")) == static_cast<int>(sim::log::RunStatus::ABORT_IO));
}

// ---------------------------------------------------------------------------------------------------------------------
// Values that the run assembly passes on: T_min to the evaluator (CH11 EQ-11-002), the run's pattern to the pointing
// loss (EQ-11-020), the base tables to the load estimate (CH10 10.5.4) and the manifest members of CH12 12.7.5.

namespace {

// C and S of SCN-BLAIR-T1 with the given --set values, and the unit configurations made from them.
sim::app::UnitConfigs units_of(const std::vector<std::string>& set_list) {
  const sim::app::SharedData shared = apptest::shared_data();
  cfg::ResolveOptions opt;
  opt.deploy_root = shared.deploy_root();
  opt.set_list = set_list;
  opt.plugins = shared.plugins();
  cfg::ResolveResult res =
      cfg::resolve_config(cfg::ScenarioInput{apptest::repo_root() / "scenarios" / "scn_blair_t1.toml", std::nullopt},
                          opt, shared.schema(), shared.registry(), cfg::DiskFileSource());
  for (const cfg::Message& m : res.log.messages()) UNSCOPED_INFO(m.line());
  REQUIRE(res.config);
  sim::world::scenario::ScenarioResolverOptions so;
  so.version = shared.spec_version();
  so.schema = &shared.schema();
  const sim::world::scenario::ResolvedScenario s =
      sim::world::scenario::ScenarioResolver(so).resolve(*res.config, res.config->master_seed, 0, res.log);
  REQUIRE(s.ok);
  REQUIRE(s.env != nullptr);
  REQUIRE(s.env->pattern != nullptr);
  sim::app::UnitConfigs u;
  REQUIRE(sim::app::build_unit_configs(*res.config, s, shared.registry(), u, res.log));
  // The evaluator's pattern parameters are those of the pattern the sensor uses.
  CHECK(u.eval.pattern_params.n_elem == s.env->pattern->params().n_elem);
  CHECK(u.eval.pattern_params.norm_const_lin == s.env->pattern->params().norm_const_lin);
  CHECK(u.eval.pattern_params.squint0_deg == s.env->pattern->params().squint0_deg);
  return u;
}

std::string hex_bits(double v) {
  char buf[24];
  std::snprintf(buf, sizeof buf, "0x%016llx", static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(v)));
  return std::string(buf);
}

// A copy of a scenario file of the tree with one text replaced.
fs::path scenario_edit(std::string_view tag, std::string_view scenario, std::string_view from, std::string_view to) {
  const fs::path dir = apptest::out_root() / "scenarios" / fs::path(tag);
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  std::string text = apptest::read_text(apptest::repo_root() / "scenarios" / fs::path(std::string(scenario) + ".toml"));
  const std::size_t at = text.find(from);
  REQUIRE(at != std::string::npos);
  text.replace(at, from.size(), to);
  const fs::path file = dir / fs::path(std::string(scenario) + ".toml");
  std::ofstream(file, std::ios::binary) << text;
  return file;
}

std::vector<std::string> strings_of(const sim::serial::Value* v) {
  std::vector<std::string> out;
  if (v == nullptr || !v->is_array()) return out;
  for (const sim::serial::Value& e : v->as_array()) out.push_back(text_of(&e));
  return out;
}

}  // namespace

TEST_CASE("EQ-11-002: the earliest confirmation uses the resolved radar.min_set_interval_us", "[app]") {
  // n_init = 8, IMMEDIATE (m_c = 0), k_h = 1, t_d = 1 000 us, t_sw = 0: T_cm = 7 T_min + 1 000 us.
  const sim::app::UnitConfigs nominal = units_of({});
  CHECK(nominal.rrm.min_revisit_us == 100000);
  CHECK(nominal.eval.t_cm_us == 7 * 100000 + 1000);
  const sim::app::UnitConfigs slow = units_of({"radar.min_set_interval_us=200000"});
  CHECK(slow.rrm.min_revisit_us == 200000);
  CHECK(slow.eval.t_cm_us == 7 * 200000 + 1000);
}

TEST_CASE("EQ-11-020: the evaluator's pointing loss is the sensor's, also with other pattern parameters",
          "[app][TST-EVL-013]") {
  CHECK(units_of({}).eval.pattern_params.n_elem == 55);
  CHECK(units_of({"radar.n_elem=53", "models.MDL-RAD-MONOPULSE-v1=\"BLAIR-SIGNAL\""}).eval.pattern_params.n_elem == 53);
  // Every own TRACK look of the primary track of T1 has the target in the gate of its one dwell: the evaluator's
  // pointing-loss samples (targets.csv n_pl, sum_ploss_db, summed from 0.0 in look order) are the first-dwell
  // truth_pointing_loss_db values of dwells.csv, whose truth time is t_s (CH11 EQ-11-020, TST-EVL-013).
  const struct {
    const char* set;
    const char* tag;
  } rows[] = {{"radar.n_elem=55", "ploss_55"}, {"radar.n_elem=53", "ploss_53"}};
  for (const auto& row : rows) {
    CAPTURE(row.set);
    const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1",
                                       .set_list = {kL3, "run.end_us=30000000", row.set, "models.MDL-RAD-MONOPULSE-v1=\"BLAIR-SIGNAL\""},
                                       .tag = row.tag,
                                       .observe = false});
    info_validation(r);
    REQUIRE(r.result.status == sim::log::RunStatus::OK);
    const apptest::Csv d = apptest::read_csv(r.run_dir / "dwells.csv");
    double sum = 0.0;
    std::int64_t n = 0;
    for (std::size_t i = 0; i < d.rows.size(); ++i) {
      if (d.at(i, "task_kind") != "TRACK" || d.at(i, "idx") != "0" || d.at(i, "truth_target_id") != "0") continue;
      REQUIRE(d.at(i, "truth_t_us") == d.at(i, "start_us"));
      const std::optional<double> lp = apptest::csv_real(d.at(i, "truth_pointing_loss_db"));
      REQUIRE(lp);
      sum = sum + *lp;
      ++n;
    }
    const apptest::Csv t = apptest::read_csv(r.run_dir / "targets.csv");
    REQUIRE(t.rows.size() == 1);
    CHECK(n > 20);
    CHECK(apptest::csv_int(t.at(0, "n_pl")) == n);
    const std::optional<double> total = apptest::csv_real(t.at(0, "sum_ploss_db"));
    REQUIRE(total);
    CHECK(std::bit_cast<std::uint64_t>(*total) == std::bit_cast<std::uint64_t>(sum));
  }
}

#if defined(PHAROS_PLUGINS_POLICIES_L1)
TEST_CASE("CH10 10.5.4: the load estimate takes the base file's declarations, also when its policy drops them from C",
          "[app]") {
  // EQ-10-019 for T1 alone (no search, inside the coverage at t = 0): U = (k t_d + t_sw) / T = 1 000 / 980 000, the
  // period of band [60, 80) km of table blair6 (CH15 TV-EXP-015) for its range of 78.7 .. 78.1 km in the first 2 s.
  const auto load_of = [](const RunOut& r) -> const sim::serial::Value* {
    const sim::serial::Value* load = member(r.manifest, "scenario", "load");
    return load != nullptr && load->is_object() ? load : nullptr;
  };
  // The file selects ALG-VKB-v1 alone: stage S2 drops alg.edf.* from C, the declarations of the file stay the base.
  const fs::path vkb =
      scenario_edit("load_vkb", "scn_blair_t1", "plugins = [\"ALG-EDF-v1\"]", "plugins = [\"ALG-VKB-v1\"]");
  const RunOut a = apptest::run(
      Case{.set_list = {"run.end_us=2000000"}, .tag = "load_vkb", .observe = false, .scenario_file = vkb});
  info_validation(a);
  REQUIRE(a.result.status == sim::log::RunStatus::OK);
  CHECK(text_of(member(a.manifest, "run", "policy_name")) == "VKB+EDF");
  REQUIRE(load_of(a) != nullptr);
  CHECK(load_of(a)->find("max")->as_double() == 1000.0 / 980000.0);
  CHECK(text_of(load_of(a)->find("t_max_us")) == "0");
  // --set of the period table (one band of 4 s, all three keys): the base keeps the table of the file's presets.
  const RunOut b = apptest::run(Case{.scenario = "scn_blair_t1",
                                     .set_list = {"run.end_us=2000000", "alg.edf.aircraft.band_edges_m=[0.0]",
                                                  "alg.edf.aircraft.period_us=[4000000]", "alg.edf.aircraft.k=[1]"},
                                     .tag = "load_set",
                                     .observe = false});
  info_validation(b);
  REQUIRE(b.result.status == sim::log::RunStatus::OK);
  REQUIRE(load_of(b) != nullptr);
  CHECK(load_of(b)->find("max")->as_double() == 1000.0 / 980000.0);
}
#endif

TEST_CASE("CH12 12.7.5: a run that stage S3 rejects keeps run.policy_name and tables.eta_k of S2", "[app]") {
  const RunOut r = apptest::run(Case{.tag = "s3_rejected",
                                     .observe = false,
                                     .scenario_file = scenario_copy("s3_rejected", "scn_blair_t1",
                                                                    "track_class = \"nosuch\"")});
  info_validation(r);
  REQUIRE(r.result.status == sim::log::RunStatus::REJECTED);
  check_done(r, "REJECTED");
  bool s3 = false;
  for (const Validation& e : errors_of(r)) s3 = s3 || e.rule == "SCN_TRACK_CLASS";
  CHECK(s3);
  // S2 completed: the ordinary configuration hashes; S3 did not: the hash of {} (CH12 12.7.5).
  const std::string empty = "44136fa355b3678a1146ad16f7e8649e94fb4fc21fe77e8310c060f61caaff8a";
  CHECK(text_of(member(r.manifest, "config", "hash_cell")) != empty);
  CHECK(text_of(member(r.manifest, "config", "hash_scenario")) == empty);
  // CH08 8.6.2: ALG-EDF-v1 owns L1, the host dispatch is EDF, the two names collapse.
  CHECK(text_of(member(r.manifest, "run", "policy_name")) == "EDF");
  // BLAIR-OR (preset blair96_radar), radar_control.pfa_lin = 1e-6, k_max = 5: every row eta = -ln P_fa (EQ-08-028).
  const sim::serial::Value* rows = member(r.manifest, "tables", "eta_k");
  REQUIRE(rows != nullptr);
  REQUIRE(rows->is_array());
  REQUIRE(rows->as_array().size() == 5);
  for (std::size_t i = 0; i < 5; ++i) {
    CAPTURE(i);
    const sim::serial::Value& row = rows->as_array()[i];
    CHECK(row.find("k")->as_double() == static_cast<double>(i + 1));
    CHECK(std::bit_cast<std::uint64_t>(row.find("pfa")->as_double()) == std::bit_cast<std::uint64_t>(1e-6));
    CHECK(text_of(row.find("eta_hex")) == hex_bits(-std::log(1e-6)));
  }
  const sim::serial::Value* plugins = r.manifest.find("plugins");
  REQUIRE(plugins != nullptr);
  REQUIRE(plugins->is_array());
  CHECK(plugins->as_array().empty());   // no plug-in reached init
}

TEST_CASE("CH12 12.7.1: env.threads is the campaign worker count; env is outside the manifest digest",
          "[app]") {
  const RunOut one = apptest::run(
      Case{.scenario = "scn_blair_t1", .set_list = {"run.end_us=2000000"}, .tag = "threads_1", .observe = false});
  const RunOut eight = apptest::run(Case{.scenario = "scn_blair_t1",
                                         .set_list = {"run.end_us=2000000"},
                                         .tag = "threads_8",
                                         .observe = false,
                                         .threads = 8});
  REQUIRE(one.result.status == sim::log::RunStatus::OK);
  REQUIRE(eight.result.status == sim::log::RunStatus::OK);
  REQUIRE(member(one.manifest, "env", "threads") != nullptr);
  REQUIRE(member(eight.manifest, "env", "threads") != nullptr);
  CHECK(member(one.manifest, "env", "threads")->as_double() == 1.0);
  CHECK(member(eight.manifest, "env", "threads")->as_double() == 8.0);
  CHECK(text_of(one.manifest.find("manifest_digest")) == text_of(eight.manifest.find("manifest_digest")));
  CHECK(one.result.result_hash == eight.result.result_hash);
}

namespace {

// ALG-EDF-v1 with a factory that counts the objects it makes.
std::atomic<int> g_edf_objects{0};
std::unique_ptr<sim::plugin::IPlugin> counting_edf() {
  g_edf_objects.fetch_add(1);
  return sim_reg_edf.factory();
}
const sim::plugin::detail::Registration kCountingEdf{"ALG-EDF-v1", sim_reg_edf.api, &counting_edf,
                                                     sim_reg_edf.requires_may_change_of, sim_reg_edf.validate_of};
const sim::plugin::detail::Registration* const kCountingTable[] = {&kCountingEdf};

sim::serial::Value manifest_at(const fs::path& run_dir) {
  const sim::serial::JsonParseResult m = sim::serial::parse_json(apptest::read_text(run_dir / "manifest.json"));
  REQUIRE(m.ok);
  return m.value;
}

}  // namespace

TEST_CASE("CH02 2.7a, CH08 8.6.5: one plug-in object per run, none for a run that stage S3 rejects", "[app]") {
  // run.policy_name comes from the registered naming, kept once per process. No startup self-check runs in this
  // program, so the naming of this test table is read at its first lookup, in the first run below: that run constructs
  // one object for the naming and the plug-in host's object. The run's own object is the one the plug-in host
  // constructs after S3. The cold start through the self-check is tested with the command line
  // (tests/unit/cli/test_self_check.cpp).
  sim::app::SharedData shared(apptest::schema(), apptest::embedded_registry(), kCountingTable, apptest::repo_root(),
                              "1.0.0");
  shared.exe_sha256 = apptest::shared_data().exe_sha256;
  const fs::path out = apptest::out_root() / "plugin_objects";
  std::error_code ec;
  fs::remove_all(out, ec);
  const auto run = [&](const fs::path& scenario, std::uint32_t run_index) {
    sim::app::RunSpec spec{};
    spec.mode = sim::app::RunMode::RUN;
    spec.scenario_file = scenario;
    spec.set_list = {"run.end_us=2000000"};
    spec.run_index = run_index;
    spec.out_root = out;
    spec.overwrite = false;
    spec.allow_unknown_keys = false;
    return sim::app::run_one(spec, shared, nullptr);
  };
  const fs::path t1 = apptest::repo_root() / "scenarios" / "scn_blair_t1.toml";
  g_edf_objects.store(0);
  const sim::app::RunResult first = run(t1, 0);
  REQUIRE(first.status == sim::log::RunStatus::OK);
  CHECK(g_edf_objects.load() == 2);
  // An accepted run: the host's object only.
  g_edf_objects.store(0);
  const sim::app::RunResult ok = run(t1, 1);
  REQUIRE(ok.status == sim::log::RunStatus::OK);
  CHECK(g_edf_objects.load() == 1);
  CHECK(text_of(member(manifest_at(out / fs::path(ok.run_id)), "run", "policy_name")) == "EDF");
  // A run that S3 rejects (an undeclared track class) constructs none and keeps the S2 policy name (CH12 12.7.5).
  g_edf_objects.store(0);
  const sim::app::RunResult rejected =
      run(scenario_copy("plugin_objects_s3", "scn_blair_t1", "track_class = \"nosuch\""), 2);
  REQUIRE(rejected.status == sim::log::RunStatus::REJECTED);
  REQUIRE(rejected.reject == sim::app::RejectRule::CFG);   // rejected at S3, with its folder
  CHECK(g_edf_objects.load() == 0);
  CHECK(text_of(member(manifest_at(out / fs::path(rejected.run_id)), "run", "policy_name")) == "EDF");
}

TEST_CASE("CH12 12.7.1: one snapshot of the input files per preparation", "[app]") {
  // The first read of a path is kept: a file that changes after S0 - S2 read it gives the base tables of S3 (CH10
  // 10.5.4) the bytes that config.files authenticates. Two spellings of one path are one file.
  const fs::path dir = apptest::out_root() / "snapshot";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  const fs::path file = dir / "p.toml";
  std::ofstream(file, std::ios::binary) << "period_us = [1000000]\n";
  sim::app::SnapshotFileSource files;
  REQUIRE(files.read(file) == std::optional<std::string>("period_us = [1000000]\n"));
  std::ofstream(file, std::ios::binary | std::ios::trunc) << "period_us = [2000000]\n";
  CHECK(files.read(file) == std::optional<std::string>("period_us = [1000000]\n"));
  CHECK(files.read(dir / "." / "p.toml") == std::optional<std::string>("period_us = [1000000]\n"));
  CHECK(sim::core::config::DiskFileSource().read(file) == std::optional<std::string>("period_us = [2000000]\n"));
  // A file that did not exist at the first read stays absent for the preparation.
  CHECK_FALSE(files.read(dir / "late.toml").has_value());
  std::ofstream(dir / "late.toml", std::ios::binary) << "x = 1\n";
  CHECK_FALSE(files.read(dir / "late.toml").has_value());
}

TEST_CASE("CH13 13.2.0: the live RunStatic carries the manifest's exploratory reasons", "[app]") {
  const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1",
                                     .set_list = {"run.end_us=2000000", "radar.pt_w=2.0e6"},
                                     .tag = "live_reasons"});
  info_validation(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  REQUIRE(r.run_static);
  const std::vector<std::string> manifest = strings_of(member(r.manifest, "flags", "exploratory_reasons"));
  CHECK(r.run_static->exploratory_reasons == manifest);
  CHECK(std::find(manifest.begin(), manifest.end(), "REFERENCE_CHANGED") != manifest.end());
}

TEST_CASE("OWN-ECHO follows the cue that opened each track", "[app][bindings][REQ-RAD-038]") {
  const std::string option = "models.MDL-RAD-MULTITGT-v1=\"OWN-ECHO\"";
  const auto units = units_of({option});
  CHECK(units.radar.multi_target == sim::world::radar::MultiTargetVariant::OWN_ECHO);
  CHECK(units.tracker.own_echo);
  const auto defaults = units_of({});
  CHECK(defaults.radar.multi_target == sim::world::radar::MultiTargetVariant::SUPERPOSE_ALL);
  CHECK_FALSE(defaults.tracker.own_echo);

  // The arc (47) cues first. Three colocated targets follow. Two cue together in ID order, one never cues.
  std::string extra = "id = 47\n";
  for (const int id : {19, 3, 8}) {
    extra += "\n[[target]]\nid = " + std::to_string(id) + "\nname = \"flight" + std::to_string(id) + "\"\n";
    extra += id == 8 ? "cue_range_m = 1000.0\n" : "cue_range_m = 200000.0\n";
    extra += R"(kind = "AIRCRAFT-SEGMENTS"
spawn_us = 125000
life_us = 4000000
rcs_mean_m2 = 4.0
cue_range_rule = "DECLARED"
segments.x0_m = 5000.0
segments.y0_m = 60000.0
segments.alt_m = 3000.0
segments.speed_mps = 250.0
segments.course_deg = 0.0
)";
  }
  const auto file = scenario_copy("echo_cues", "scn_arc_single", extra);
  const RunOut r = apptest::run(Case{.set_list = {kL3, option, "models.MDL-RRM-SEARCH-v1=\"SCHEDULED\"",
                                                  "search.frame_us=1000000", "search.dwells_per_frame=10"},
                                     .tag = "echo_cues", .scenario_file = file});
  info_validation(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  const auto reasons = strings_of(member(r.manifest, "flags", "exploratory_reasons"));
  CHECK(std::find(reasons.begin(), reasons.end(), "VALIDATION_VARIANT") != reasons.end());
  CHECK(apptest::read_text(r.run_dir / "model_card.md").find("| WORLD | OWN-ECHO |") != std::string::npos);
  CHECK(std::any_of(r.looks.begin(), r.looks.end(), [](const auto& l) { return l.kind == "SEARCH"; }));
  std::vector<std::int64_t> cues;
  std::map<std::string, std::string> binding;
  for (const auto& e : r.events) {
    if (e.event == "CUE") {
      REQUIRE(e.target);
      CHECK(e.i1 == static_cast<std::int64_t>(cues.size()));
      cues.push_back(*e.target);
    } else if (e.event == "TRACK_INIT") {
      REQUIRE(e.track);
      REQUIRE(e.i1);
      CHECK_FALSE(e.target);
      binding.emplace(std::to_string(*e.track), std::to_string(cues.at(static_cast<std::size_t>(*e.i1))));
    }
  }
  CHECK(!r.warnings.contains("W-SAMEBIN"));
  REQUIRE(cues == std::vector<std::int64_t>{47, 3, 19});
  REQUIRE(binding.size() == 3);
  const auto detections = apptest::read_csv(r.run_dir / "detections.csv");
  std::map<std::string, std::string> observed;
  for (std::size_t i = 0; i < detections.rows.size(); ++i) {
    const auto& track = detections.at(i, "track_id");
    const auto& target = detections.at(i, "truth_provenance");
    CHECK(target == binding.at(track));
    CHECK(detections.at(i, "truth_n_contrib") == "1");
    CHECK(detections.at(i, "truth_merged") == "0");
    const auto& assoc = detections.at(i, "assoc");
    CHECK((assoc == "OWN" || assoc == "NONE"));
    CHECK(detections.at(i, "assoc_track_id") == (assoc == "OWN" ? track : ""));
    observed.emplace(track, target);
  }
  CHECK(observed == binding);
}

TEST_CASE("OWN-ECHO keeps the single-target result and the validation exemptions", "[app][bindings][REQ-RAD-038]") {
  for (const std::string purpose : {"VALIDATION", "TEST"}) {
    CAPTURE(purpose);
    const auto file = scenario_edit("echo_" + purpose, "scn_arc_single", "purpose = \"EXPERIMENT\"",
                                    "purpose = \"" + purpose + "\"");
    Case c{.tag = "echo_standard_" + purpose, .scenario_file = file};
    const auto standard = apptest::run(c);
    REQUIRE(standard.result.status == sim::log::RunStatus::OK);
    c.tag = "echo_own_" + purpose;
    c.set_list = {"models.MDL-RAD-MULTITGT-v1=\"OWN-ECHO\""};
    const auto own = apptest::run(c);
    info_validation(own);
    REQUIRE(own.result.status == sim::log::RunStatus::OK);
    CHECK(own.result_hash() == standard.result_hash());
    const auto reasons = strings_of(member(own.manifest, "flags", "exploratory_reasons"));
    CHECK(std::find(reasons.begin(), reasons.end(), "VALIDATION_VARIANT") == reasons.end());
    const auto* models = own.manifest.find("models");
    REQUIRE(models != nullptr);
    bool found = false;
    for (const auto& e : models->as_array()) {
      if (text_of(e.find("id")) != "MDL-RAD-MULTITGT-v1") continue;
      found = true;
      CHECK(text_of(e.find("variant")) == "OWN-ECHO");
      CHECK(text_of(e.find("class")) == "VALIDATION");
    }
    CHECK(found);
  }
}

TEST_CASE("models.MDL-RAD-MONOPULSE-v1 = BLAIR-CAL: binding, models[] class, exploratory reason and model card",
          "[app][bindings]") {
  // The binding table sets the sensor's monopulse variant (CH02 2.8.3).
  CHECK(units_of({}).radar.monopulse == sim::world::radar::MonopulseVariant::BLAIR_CAL);
  CHECK(units_of({"models.MDL-RAD-MONOPULSE-v1=\"BLAIR-SIGNAL\""}).radar.monopulse ==
        sim::world::radar::MonopulseVariant::BLAIR_SIGNAL);
  // A short run of SCN-BLAIR-T1 with the default variant (ADR-9029).
  const RunOut r = apptest::run(Case{.scenario = "scn_blair_t1",
                                     .set_list = {"run.end_us=3000000"},
                                     .tag = "mono_cal"});
  info_validation(r);
  REQUIRE(r.result.status == sim::log::RunStatus::OK);
  const sim::serial::Value* models = r.manifest.find("models");
  REQUIRE(models != nullptr);
  bool found = false;
  for (const sim::serial::Value& e : models->as_array()) {
    if (text_of(e.find("id")) != "MDL-RAD-MONOPULSE-v1") continue;
    found = true;
    CHECK(text_of(e.find("variant")) == "BLAIR-CAL");
    CHECK(text_of(e.find("class")) == "STANDARD");
  }
  CHECK(found);
  const std::vector<std::string> reasons = strings_of(member(r.manifest, "flags", "exploratory_reasons"));
  CHECK(std::find(reasons.begin(), reasons.end(), "EXPERIMENTAL_VARIANT") == reasons.end());
  const std::string card = apptest::read_text(r.run_dir / "model_card.md");
  CHECK(card.find("BLAIR-CAL") != std::string::npos);
  CHECK(card.find("EXPERIMENTAL_VARIANT") == std::string::npos);
}
