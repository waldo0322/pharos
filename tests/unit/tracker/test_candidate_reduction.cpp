// SPDX-License-Identifier: MIT
// TST-TRK-013, the 300-target run (CH07 REQ-TRK-013, CH14 14.10.5): in every dwell of SCN-VV-OVERLOAD the GNN_ASSIGN of
// the reduced candidate set (the EQ-07-033 range condition) assigns the same pairs as exhaustive gating of every live
// track, once under the default gate MODE-UNION and once under COMBINED. SCN-VV-OVERLOAD is SCN-OVERLOAD-DEMO with
// meta.id, meta.purpose, run.end_us = 30 s and logging.level = L1 changed (CH14 14.7.1): the fixture
// tests/scenarios/scn_vv_overload.toml, checked here against scenarios/scn_overload_demo.toml. The run goes through
// run_one of the test-hooks build of the run assembly
// (pu_runctx_th, CH14 14.1.2 "exhaustive gating with candidate reduction disabled"): TrackerHooks::candidate_check of
// the run's track management solves the exhaustive problem of each dwell next to the reduced one and counts.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "app/run.hpp"
#include "app/run_context.hpp"
#include "app/run_probe.hpp"
#include "app/shared_data.hpp"
#include "control/trackmgmt/track_management.hpp"
#include "core/config/schema.hpp"
#include "core/hash/sha256.hpp"
#include "core/registry/embedded.hpp"
#include "core/serial/jcs.hpp"
#include "core/serial/toml_tree.hpp"
#include "core/test_hooks.hpp"

#if !defined(PHAROS_TEST_HOOKS)
#error "test_candidate_reduction.cpp runs the test-hooks build of the run assembly (PHAROS_TEST_HOOKS)"
#endif

namespace {

namespace fs = std::filesystem;
using sim::core::test_hooks::CandidateCheck;

fs::path repo_root() { return fs::path(PILOT_REPO_ROOT_U8); }
fs::path out_root() { return fs::path(PILOT_APP_OUT_DIR_U8); }

std::string read_text(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

const sim::core::config::Schema& schema() {
  static const sim::core::config::Schema s = [] {
    std::string err;
    auto x = sim::core::config::Schema::load_embedded(&err);
    INFO(err);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return s;
}

const sim::core::registry::Registry& registry() {
  static const sim::core::registry::Registry r = [] {
    sim::core::registry::LoadError err;
    auto x = sim::core::registry::load_embedded_registry(&err);
    INFO(err.path << ": " << err.message);
    REQUIRE(x.has_value());
    return std::move(*x);
  }();
  return r;
}

fs::path scn_vv_overload() { return repo_root() / "tests" / "scenarios" / "scn_vv_overload.toml"; }

// The parsed tree of a scenario file (CH10 10.1.1 stage S0).
sim::serial::TomlValue tree_of(const fs::path& file) {
  sim::serial::TomlParseResult p = sim::serial::parse_toml(read_text(file));
  const std::u8string name = file.generic_u8string();
  INFO(std::string(name.begin(), name.end()));
  REQUIRE(p.ok());
  return std::move(p.root);
}

// Sets table.key of the tree, where the table and the key exist.
void set_in(sim::serial::TomlValue& root, std::string_view table, std::string_view key, sim::serial::TomlValue v) {
  sim::serial::TomlValue* t = root.find(table);
  INFO(table << "." << key);
  REQUIRE(t != nullptr);
  REQUIRE(t->is_table());
  REQUIRE(t->find(key) != nullptr);
  t->set(key, std::move(v));
}

// The J form of a tree (CH10 EQ-10-002) in JCS: equal for two trees with the same keys, types and values.
std::string jcs_of(const sim::serial::TomlValue& v) {
  std::string out;
  REQUIRE(sim::serial::write_jcs(sim::serial::to_json(v), out).ok());
  return out;
}

// Hands the run's track management the hook before the first event of the run (CH14 14.1.2: a seam acts only when a
// test installs it). The test build's run assembler holds no Seams object, so the probe writes the hook through the
// run's own TrackManagement, which run_one owns as a non-const object. It also reads which gate the run exercises:
// the gate form and tracker.gate.gamma of the run's resolved configuration, and the threshold its track manager holds.
class InstallCheck final : public sim::app::detail::IRunProbe {
 public:
  explicit InstallCheck(CandidateCheck& check) : check_(check) {}
  void context_ready(const sim::app::RunContext& rc) override {
    sim::core::test_hooks::TrackerHooks h;
    h.candidate_check = &check_;
    sim::control::TrackManager& tm = const_cast<sim::control::TrackManagement&>(rc.track_management()).manager();
    tm.set_test_hooks(h);
    form = rc.units().tracker.gate_form;
    gamma = rc.units().tracker.gate_gamma;
    gamma_manager = tm.gamma3();
    installed = true;
  }
  void context_gone() override {}
  bool installed = false;
  sim::control::GateForm form = sim::control::GateForm::COMMON_MAX;
  double gamma = 0.0;
  double gamma_manager = 0.0;

 private:
  CandidateCheck& check_;
};

struct FormRun {
  sim::log::RunStatus status;
  CandidateCheck check;
  double wall_s;
  sim::control::GateForm form;   // the run's gate form, tracker.gate.gamma and the manager's gamma_3
  double gamma;
  double gamma_manager;
};

FormRun run_form(const fs::path& scenario, std::vector<std::string> set_list, std::string_view tag) {
  const fs::path out = out_root() / "trk013" / fs::path(tag);
  std::error_code ec;
  fs::remove_all(out, ec);
  sim::app::SharedData shared(schema(), registry(), sim::app::registration_table(), repo_root(), "1.0.0");
  shared.exe_sha256 = sim::hash::to_hex(sim::hash::sha256(read_text(sim::platform::executable_path())));
  sim::app::RunSpec spec{};
  spec.mode = sim::app::RunMode::RUN;
  spec.scenario_file = scenario;
  spec.set_list = std::move(set_list);
  spec.run_index = 0;
  spec.out_root = out;
  spec.overwrite = false;
  spec.allow_unknown_keys = false;
  FormRun r{};
  InstallCheck probe(r.check);
  const auto t0 = std::chrono::steady_clock::now();
  r.status = sim::app::detail::run_one_probed(spec, shared, nullptr, &probe).status;
  r.wall_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  REQUIRE(probe.installed);
  r.form = probe.form;
  r.gamma = probe.gamma;
  r.gamma_manager = probe.gamma_manager;
  return r;
}

}  // namespace

TEST_CASE("CH14 14.7.1: tests/scenarios/scn_vv_overload.toml is SCN-OVERLOAD-DEMO with only meta.id, meta.purpose, "
          "run.end_us and logging.level changed",
          "[tracker][TST-TRK-013]") {
  using sim::serial::TomlValue;
  TomlValue want = tree_of(repo_root() / "scenarios" / "scn_overload_demo.toml");
  set_in(want, "meta", "id", TomlValue::string("SCN-VV-OVERLOAD"));
  set_in(want, "meta", "purpose", TomlValue::string("TEST"));
  set_in(want, "run", "end_us", TomlValue::integer(30000000));
  set_in(want, "logging", "level", TomlValue::string("L1"));
  const TomlValue fixture = tree_of(scn_vv_overload());
  const TomlValue* groups = fixture.find("target_group");
  REQUIRE(groups != nullptr);
  REQUIRE(groups->is_array());
  REQUIRE(groups->as_array().size() == 1);
  const TomlValue* count = groups->as_array()[0].find("count");
  REQUIRE(count != nullptr);
  CHECK(count->as_int() == 300);
  CHECK(jcs_of(fixture) == jcs_of(want));
}

TEST_CASE("TST-TRK-013: reduced candidates and exhaustive gating assign the same pairs in every dwell of "
          "SCN-VV-OVERLOAD, MODE-UNION and COMBINED (CH07 REQ-TRK-013)",
          "[tracker][TST-TRK-013]") {
  const fs::path scenario = scn_vv_overload();
  // The first run keeps the scenario's own gate (no --set): the default MODE-UNION of CH07 MDL-TRK-GATE-v1. The second
  // sets only the form. Neither the fixture nor its preset sets tracker.gate.gamma, so both run with its default 16
  // (CH07 7.6 parameter table).
  struct Form {
    const char* name;
    std::vector<std::string> set_list;
    sim::control::GateForm form;
    double gamma;
  };
  const Form forms[] = {{"MODE-UNION", {}, sim::control::GateForm::MODE_UNION, 16.0},
                        {"COMBINED", {"models.MDL-TRK-GATE-v1=\"COMBINED\""}, sim::control::GateForm::COMBINED, 16.0}};
  for (const Form& f : forms) {
    INFO("gate form " << f.name);
    const FormRun r = run_form(scenario, f.set_list, f.name);
    CHECK(r.form == f.form);
    CHECK(r.gamma == f.gamma);
    CHECK(r.gamma_manager == f.gamma);
    const CandidateCheck& c = r.check;
    std::printf("TST-TRK-013 %s: status %d, %.1f s; dwells %lld, candidate rows %lld (kept %lld), gated pairs %lld "
                "(in kept rows %lld), assigned pairs %lld, dwells with different pairs %lld\n",
                f.name, static_cast<int>(r.status), r.wall_s, static_cast<long long>(c.dwells),
                static_cast<long long>(c.rows_all), static_cast<long long>(c.rows_kept),
                static_cast<long long>(c.pairs_gated_all), static_cast<long long>(c.pairs_gated_kept),
                static_cast<long long>(c.pairs_assigned), static_cast<long long>(c.dwells_differing));
    CHECK(r.status == sim::log::RunStatus::OK);
    // A 300-target run: many dwells, and the range condition removes most candidate rows, so the comparison is not
    // that of two equal problems.
    CHECK(c.dwells > 1000);
    CHECK(c.rows_kept < c.rows_all);
    CHECK(c.pairs_assigned > 0);
    // EQ-07-033 keeps every row with a pair inside the gate, and the assignment is the same in every dwell.
    CHECK(c.pairs_gated_kept == c.pairs_gated_all);
    CHECK(c.dwells_differing == 0);
  }
}
