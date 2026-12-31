// SPDX-License-Identifier: MIT
// SELF_CHECK of CH02 Algorithm 2.4: the code binding table against the registry (2.8.3) and the plug-in
// registration table against its registry entries (2.7a.2 conditions 1 - 7), with the build's tables and with a
// stand-in plug-in whose metadata break each condition; the key of a refused parameter read; a plug-in that changes
// MXCSR; and the plug-in objects of a cold process that runs SELF_CHECK and then one run (2.7a.2, CH08 8.6.5).
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "app/bindings/model_bindings.hpp"
#include "app/cli.hpp"
#include "app/platform/platform.hpp"
#include "app/plugin_table.hpp"
#include "core/serial/json.hpp"
#include "unit/cli/cli_test_util.hpp"

extern const sim::plugin::detail::Registration sim_reg_edf;    // src/plugins/edf/edf.cpp
extern const sim::plugin::detail::Registration sim_reg_wmdd;   // src/plugins/wmdd/wmdd.cpp

namespace {

namespace fs = std::filesystem;
namespace pl = sim::plugin;

bool mentions(const std::vector<std::string>& lines, std::string_view text) {
  for (const std::string& l : lines)
    if (l.find(text) != std::string::npos) return true;
  return false;
}

// A stand-in registered under ALG-EDF-v1 whose metadata break conditions 2 - 7.
class BadPlugin final : public pl::IPlugin {
 public:
  const pl::PluginMeta& meta() const override { return meta_; }
  void init(pl::InitContext&, const pl::ParamSet&) override {}

 private:
  pl::PluginMeta meta_{.alg_id = "ALG-XYZ-v1",
                       .variant = "NO-SUCH-VARIANT",
                       .short_name = "XYZ",
                       .layers = 0,
                       .api_required = {SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR + 1},
                       .l2_mode = pl::L2Mode::KEY,
                       .requires_may_change = 0,
                       .decision_kinds = {},
                       .counters = {},
                       .params = {},
                       .citations = {},
                       .uses_rng = false,
                       .reads_class_meta = false,
                       .admission_release_rule = "tab\there"};
};

std::unique_ptr<pl::IPlugin> make_bad() { return std::make_unique<BadPlugin>(); }
pl::MayChangeMask may_change_k(const pl::ParamSet&) { return static_cast<pl::MayChangeMask>(pl::MayChange::K); }

constexpr pl::detail::Registration kBad{"ALG-EDF-v1", {SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR}, &make_bad,
                                        &may_change_k, &pl::detail::validate_none};

// ALG-EDF-v1 of the build with other static functions: one reads a parameter that no entry declares, the others turn on
// flush-to-zero and denormals-are-zero (MXCSR bits 15 and 6).
pl::MayChangeMask reads_undeclared(const pl::ParamSet& p) {
  (void)p.get_int("no_such_key");
  return sim_reg_edf.requires_may_change_of(p);
}
pl::MayChangeMask sets_mxcsr(const pl::ParamSet& p) {
  sim::platform::restore_mxcsr(sim::platform::read_mxcsr() | 0x8040u);
  return sim_reg_edf.requires_may_change_of(p);
}
pl::MayChangeMask sets_mxcsr_and_throws(const pl::ParamSet& p) {
  (void)sets_mxcsr(p);
  throw std::runtime_error("bad table");
}
pl::MayChangeMask sets_mxcsr_and_throws_a_number(const pl::ParamSet& p) {
  (void)sets_mxcsr(p);
  throw 7;
}
pl::MayChangeMask throws_unprintable(const pl::ParamSet&) { throw std::runtime_error("bad\n\xFF" " table"); }

class NamingProbe final : public pl::IPlugin {
 public:
  explicit NamingProbe(bool fail_meta) : fail_meta_(fail_meta) {}
  ~NamingProbe() override { sim::platform::restore_mxcsr(sim::platform::read_mxcsr() | 0x8040u); }
  const pl::PluginMeta& meta() const override {
    if (fail_meta_) throw 7;
    return meta_;
  }
  pl::IPolicy* policy() override { throw std::runtime_error("no interface"); }
  void init(pl::InitContext&, const pl::ParamSet&) override {}

 private:
  bool fail_meta_;
  pl::PluginMeta meta_{};
};

std::unique_ptr<pl::IPlugin> throws_in_factory() {
  sim::platform::restore_mxcsr(sim::platform::read_mxcsr() | 0x8040u);
  throw 7;
}
std::unique_ptr<pl::IPlugin> throws_in_meta() { return std::make_unique<NamingProbe>(true); }
std::unique_ptr<pl::IPlugin> throws_in_policy() { return std::make_unique<NamingProbe>(false); }

// The build's ALG-EDF-v1 and ALG-WMDD-v1 under factories that count the objects they make. Each Set is a registration
// table of its own, used by one test case only: no naming of its entries is kept before that case starts, so for
// these registrations the process is cold.
template <int Set>
struct Counted {
  static inline std::atomic<int> edf{0};
  static inline std::atomic<int> wmdd{0};
  static std::unique_ptr<pl::IPlugin> make_edf() {
    edf.fetch_add(1);
    return sim_reg_edf.factory();
  }
  static std::unique_ptr<pl::IPlugin> make_wmdd() {
    wmdd.fetch_add(1);
    return sim_reg_wmdd.factory();
  }
  static inline const pl::detail::Registration reg_edf{"ALG-EDF-v1", sim_reg_edf.api, &make_edf,
                                                       sim_reg_edf.requires_may_change_of, sim_reg_edf.validate_of};
  static inline const pl::detail::Registration reg_wmdd{"ALG-WMDD-v1", sim_reg_wmdd.api, &make_wmdd,
                                                        sim_reg_wmdd.requires_may_change_of, sim_reg_wmdd.validate_of};
  static inline const pl::detail::Registration* const table[] = {&reg_edf, &reg_wmdd};   // ALG ID byte order
};

// The start of pharos.exe up to the command line (CH02 Algorithm 2.4, cli::main_procedure): the table as the generated
// registration_table() returns it (CH02 2.7a.1), then SELF_CHECK on it. Returns that table.
sim::core::config::RegistrationTable cold_start(std::span<const pl::detail::Registration* const> registrations) {
  const sim::core::config::RegistrationTable table = sim::app::named_table(registrations);
  const std::vector<std::string> lines = sim::app::cli::self_check(clitest::embedded_registry(), table);
  for (const std::string& l : lines) UNSCOPED_INFO(l);
  REQUIRE(lines.empty());
  return table;
}

fs::path run_folder(const fs::path& out) {
  fs::path found;
  for (const auto& e : fs::directory_iterator(out / "SCN-BLAIR-T1"))
    if (e.is_directory()) found = e.path();
  return found;
}

std::string run_field(const fs::path& run_dir, std::string_view key) {
  const sim::serial::Value manifest = clitest::read_json(run_dir / "manifest.json");
  const sim::serial::Value* run = manifest.find("run");
  const sim::serial::Value* v = run != nullptr ? run->find(key) : nullptr;
  return v != nullptr && v->is_string() ? v->as_string() : std::string("-");
}

// The rules of the ERROR records of manifest validation[] (CH12 12.7.5).
std::vector<std::string> error_rules(const fs::path& run_dir) {
  const sim::serial::Value manifest = clitest::read_json(run_dir / "manifest.json");
  std::vector<std::string> rules;
  const sim::serial::Value* records = manifest.find("validation");
  if (records == nullptr || !records->is_array()) return rules;
  for (const sim::serial::Value& r : records->as_array()) {
    const sim::serial::Value* severity = r.find("severity");
    const sim::serial::Value* rule = r.find("rule");
    if (severity != nullptr && severity->is_string() && severity->as_string() == "ERROR" && rule != nullptr &&
        rule->is_string())
      rules.push_back(rule->as_string());
  }
  return rules;
}

}  // namespace

TEST_CASE("SELF_CHECK: the build's binding table and registration table against the embedded registry",
          "[cli][selfcheck]") {
  const std::vector<std::string>& lines = clitest::exe_self_check();
  for (const std::string& l : lines) UNSCOPED_INFO(l);
  CHECK(lines.empty());
  // The binding part is exactly the 2.8.3 check of the code binding table.
  CHECK(sim::app::check_model_bindings(clitest::embedded_registry()).empty());
}

TEST_CASE("SELF_CHECK: 2.7a.2 conditions 1 - 7 on a stand-in plug-in", "[cli][selfcheck]") {
  // Condition 1: strictly increasing ALG IDs (a repeated registration breaks it).
  const std::array<const pl::detail::Registration*, 2> twice = {sim::app::registration_table()[0],
                                                                 sim::app::registration_table()[0]};
  const std::vector<std::string> order = sim::app::cli::self_check(clitest::embedded_registry(), twice);
  CHECK(mentions(order, "registration table not strictly increasing"));

  const std::array<const pl::detail::Registration*, 1> bad = {&kBad};
  const std::vector<std::string> lines = sim::app::cli::self_check(clitest::embedded_registry(), bad);
  for (const std::string& l : lines) UNSCOPED_INFO(l);
  CHECK(mentions(lines, "meta().alg_id is ALG-XYZ-v1"));
  CHECK(mentions(lines, "meta().api_required differs from the registration"));
  CHECK(mentions(lines, "meta().variant NO-SUCH-VARIANT is no variant of the entry"));
  CHECK(mentions(lines, "meta().params has 0 elements, the registry "));
  CHECK(mentions(lines, "meta().layers differs from the registry layers"));
  CHECK(mentions(lines, "requires_may_change_of(registry defaults) differs from meta().requires_may_change"));
  CHECK(mentions(lines, "admission_release_rule is not printable ASCII of at most 200 bytes"));
  CHECK_FALSE(mentions(lines, "condition"));
  CHECK(lines.size() == 7);

  // A registered ID that the registry does not hold.
  constexpr pl::detail::Registration kUnknown{"ALG-NOPE-v1", {SIM_PLUGIN_API_MAJOR, SIM_PLUGIN_API_MINOR}, &make_bad,
                                              &may_change_k, &pl::detail::validate_none};
  const std::array<const pl::detail::Registration*, 1> unknown = {&kUnknown};
  CHECK(mentions(sim::app::cli::self_check(clitest::embedded_registry(), unknown), "no ALG registry entry"));

  // Condition 6 names the key of a refused read.
  const pl::detail::Registration reader{"ALG-EDF-v1", sim_reg_edf.api, sim_reg_edf.factory, &reads_undeclared,
                                        sim_reg_edf.validate_of};
  const std::array<const pl::detail::Registration*, 1> reads = {&reader};
  CHECK(sim::app::cli::self_check(clitest::embedded_registry(), reads) ==
        std::vector<std::string>{"plug-in ALG-EDF-v1: requires_may_change_of read no_such_key, which is absent, "
                                 "undeclared or has another type"});
}

TEST_CASE("SELF_CHECK identifies the failing function and restores MXCSR after destruction", "[cli][selfcheck]") {
  const auto check = [](pl::PluginFactory factory, std::string_view failure) {
    auto reg = sim_reg_edf;
    reg.factory = factory;
    const pl::detail::Registration* const table[] = {&reg};
    const auto before = sim::platform::read_mxcsr();
    const auto lines = sim::app::cli::self_check(clitest::embedded_registry(), table);
    const auto after = sim::platform::read_mxcsr();
    sim::platform::restore_mxcsr(before);
    CHECK(after == before);
    CHECK(lines == std::vector<std::string>{"plug-in ALG-EDF-v1: " + std::string(failure)});
  };
  check(&throws_in_factory, "factory threw");
  check(&throws_in_meta, "meta threw");
  check(&throws_in_policy, "policy threw: no interface");
}

TEST_CASE("A first naming lookup without SELF_CHECK restores MXCSR on return and on failure", "[cli][selfcheck]") {
  static const pl::detail::Registration bad{"ALG-EDF-v1", sim_reg_edf.api, &throws_in_factory,
                                             sim_reg_edf.requires_may_change_of, sim_reg_edf.validate_of};
  static const pl::detail::Registration good{
      "ALG-EDF-v1", sim_reg_edf.api, []() -> std::unique_ptr<pl::IPlugin> {
        sim::platform::restore_mxcsr(sim::platform::read_mxcsr() | 0x8040u);
        return sim_reg_edf.factory();
      }, sim_reg_edf.requires_may_change_of, sim_reg_edf.validate_of};
  const auto before = sim::platform::read_mxcsr();
  const auto failed = sim::app::registered_naming(bad);
  const auto after_failure = sim::platform::read_mxcsr();
  sim::platform::restore_mxcsr(before);
  const auto naming = sim::app::registered_naming(good);
  const auto after_return = sim::platform::read_mxcsr();
  sim::platform::restore_mxcsr(before);
  CHECK_FALSE(failed);
  CHECK(after_failure == before);
  REQUIRE(naming);
  CHECK(naming->short_name == "EDF");
  CHECK(after_return == before);
}

TEST_CASE("SELF_CHECK names the plug-in whose check ends with an exception of any type", "[cli][selfcheck]") {
  const pl::detail::Registration number{"ALG-EDF-v1", sim_reg_edf.api, sim_reg_edf.factory,
                                        &sets_mxcsr_and_throws_a_number, sim_reg_edf.validate_of};
  const pl::detail::Registration* const first[] = {&number};
  const std::uint32_t before = sim::platform::read_mxcsr();
  const std::vector<std::string> lines = sim::app::cli::self_check(clitest::embedded_registry(), first);
  const std::uint32_t after = sim::platform::read_mxcsr();
  sim::platform::restore_mxcsr(before);
  CHECK(after == before);
  CHECK(lines == std::vector<std::string>{"plug-in ALG-EDF-v1: requires_may_change_of threw"});

  const pl::detail::Registration unprintable{"ALG-EDF-v1", sim_reg_edf.api, sim_reg_edf.factory, &throws_unprintable,
                                             sim_reg_edf.validate_of};
  const pl::detail::Registration* const second[] = {&unprintable};
  CHECK(sim::app::cli::self_check(clitest::embedded_registry(), second) ==
        std::vector<std::string>{"plug-in ALG-EDF-v1: requires_may_change_of threw: bad?? table"});
}

TEST_CASE("SELF_CHECK restores MXCSR after each plug-in, so that stage S2 refuses the plug-in that changes it",
          "[cli][selfcheck]") {
  static const pl::detail::Registration thrower{"ALG-EDF-v1", sim_reg_edf.api, sim_reg_edf.factory,
                                                &sets_mxcsr_and_throws, sim_reg_edf.validate_of};
  static const pl::detail::Registration setter{"ALG-EDF-v1", sim_reg_edf.api, sim_reg_edf.factory, &sets_mxcsr,
                                               sim_reg_edf.validate_of};
  static const pl::detail::Registration* const throwing[] = {&thrower};
  static const pl::detail::Registration* const setting[] = {&setter};
  const std::uint32_t before = sim::platform::read_mxcsr();
  REQUIRE((before & sim::platform::kMxcsrControlMask) == sim::platform::kMxcsrStandard);

  const std::vector<std::string> lines = sim::app::cli::self_check(clitest::embedded_registry(), throwing);
  const std::uint32_t after_exception = sim::platform::read_mxcsr();
  sim::platform::restore_mxcsr(before);
  CHECK(after_exception == before);
  CHECK(lines == std::vector<std::string>{"plug-in ALG-EDF-v1: requires_may_change_of threw: bad table"});

  // The start of the program, then one run on the same thread.
  const sim::core::config::RegistrationTable table = cold_start(setting);
  const std::uint32_t after_return = sim::platform::read_mxcsr();
  const fs::path out = clitest::fresh_dir("self_check_mxcsr");
  const clitest::Result r = clitest::run_in_process(
      {"--run", clitest::u8string(clitest::repo_root() / "scenarios" / "scn_blair_t1.toml"), "--out",
       clitest::u8string(out)},
      clitest::embedded_registry(), table);
  sim::platform::restore_mxcsr(before);
  CHECK(after_return == before);
  INFO(r.err);
  CHECK(r.code == 2);
  CHECK(run_field(run_folder(out), "status") == "REJECTED");
  CHECK(error_rules(run_folder(out)) == std::vector<std::string>{"CFG_PLUGIN"});
}

TEST_CASE("CH02 2.7a.2, CH08 8.6.5: a cold start constructs each plug-in once in SELF_CHECK; an accepted run adds the "
          "plug-in host's object only",
          "[cli][selfcheck]") {
  using C = Counted<1>;
  const sim::core::config::RegistrationTable table = cold_start(C::table);
  // SELF_CHECK constructs every registered plug-in once, without init.
  CHECK(C::edf.load() == 1);
  CHECK(C::wmdd.load() == 1);
  // One run of SCN-BLAIR-T1 (policy ALG-EDF-v1), shortened. run.policy_name at stage S2 uses the naming SELF_CHECK
  // kept; the plug-in host then constructs the run's object (CH02 Algorithm 2.6). ALG-WMDD-v1 is not selected.
  const fs::path out = clitest::fresh_dir("self_check_cold_run");
  const std::string t1 = clitest::u8string(clitest::repo_root() / "scenarios" / "scn_blair_t1.toml");
  const clitest::Result r =
      clitest::run_in_process({"--run", t1, "--out", clitest::u8string(out), "--set", "run.end_us=2000000"},
                              clitest::embedded_registry(), table);
  INFO(r.err);
  REQUIRE(r.code == 0);
  const fs::path dir = run_folder(out);
  REQUIRE_FALSE(dir.empty());
  CHECK(run_field(dir, "status") == "OK");
  CHECK(run_field(dir, "policy_name") == "EDF");
  CHECK(C::edf.load() == 2);
  CHECK(C::wmdd.load() == 1);
}

TEST_CASE("CH02 2.7a.2, CH12 12.7.5: a cold start and a run that stage S3 rejects construct each plug-in once, in "
          "SELF_CHECK",
          "[cli][selfcheck]") {
  using C = Counted<2>;
  const sim::core::config::RegistrationTable table = cold_start(C::table);
  CHECK(C::edf.load() == 1);
  CHECK(C::wmdd.load() == 1);
  // SCN-BLAIR-T1 with an undeclared track class on its target: stage S3 rejects the run (CH10 10.2.5), after S2 has
  // set run.policy_name.
  const fs::path dir_in = clitest::fresh_dir("self_check_cold_s3_input");
  const fs::path scenario = dir_in / "scn_blair_t1.toml";
  std::ofstream(scenario, std::ios::binary)
      << clitest::read_text(clitest::repo_root() / "scenarios" / "scn_blair_t1.toml") << "\ntrack_class = \"nosuch\"\n";
  const fs::path out = clitest::fresh_dir("self_check_cold_s3");
  const clitest::Result r = clitest::run_in_process(
      {"--run", clitest::u8string(scenario), "--out", clitest::u8string(out), "--set", "run.end_us=2000000"},
      clitest::embedded_registry(), table);
  INFO(r.err);
  CHECK(r.code == 2);
  const fs::path dir = run_folder(out);
  REQUIRE_FALSE(dir.empty());
  CHECK(run_field(dir, "status") == "REJECTED");
  CHECK(error_rules(dir) == std::vector<std::string>{"SCN_TRACK_CLASS"});
  CHECK(run_field(dir, "policy_name") == "EDF");
  CHECK(C::edf.load() == 1);
  CHECK(C::wmdd.load() == 1);
}
