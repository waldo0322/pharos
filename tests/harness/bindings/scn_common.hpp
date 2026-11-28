// SPDX-License-Identifier: MIT
// tests/harness/bindings/scn_common.hpp. What the bindings of CH10 and of the campaign unit share: the embedded
// configuration schema and registry, a file source that replaces files of the tree by case inputs, the stand-in
// registration of ALG-EDF-v1 for stage S2, the resolution of a scenario file of the tree through stages S0 - S2 and,
// with the scenario unit, through stage S3 (CH10 Algorithm 10.1), and reads of the resolved scenario tree.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/messages.hpp"
#include "core/config/plugin_views.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/toml_tree.hpp"
#include "tv/binding.hpp"
#include "world/scenario/scenario.hpp"

namespace sim::test::tv {

const core::config::Schema& embedded_schema();
const core::registry::Registry& embedded_registry();

// The configuration files of the tree, with in-memory replacements by path.
class OverlayFiles final : public core::config::FileSource {
 public:
  void put(const std::filesystem::path& p, std::string bytes);
  std::optional<std::string> read(const std::filesystem::path& p) const override;

 private:
  std::map<std::filesystem::path, std::string> files_;
};

// S2 calls requires_may_change_of and validate_of of every listed plug-in (CH02 Algorithm 2.6); the factory is never
// called at S2. The stand-in registration of ALG-EDF-v1 has the CH09 9.1.3 rule (K when a band k differs from the
// declared dwells of its class), and edf_registration() is the table that holds it alone.
const plugin::detail::Registration& edf_stand_in();
core::config::RegistrationTable edf_registration();

// One resolution of a scenario file of the tree, whose bytes the case may replace.
struct ResolveCase {
  std::string scenario_file = "scn_arc_single";                    // scenarios/<name>.toml
  std::optional<std::string> scenario;                             // its bytes; the tree's file when absent
  std::vector<std::pair<std::string, std::string>> presets;        // presets/<name>.toml -> bytes
  std::vector<std::string> set;                                    // --set arguments
  std::optional<core::config::CampaignCell> cell;                  // layer L4
  const core::registry::Registry* registry = nullptr;              // the embedded registry when null
  core::config::RegistrationTable plugins = edf_registration();
#if defined(PHAROS_TEST_HOOKS)
  world::scenario::ICandidateObserver* candidates = nullptr;       // receives the candidates of stage S3
#endif
};

// Stages S0 - S2.
core::config::ResolveResult resolve_case(const CaseContext& cx, const ResolveCase& rc);

// Stages S0 - S3: S3 runs when S0 - S2 found no E-CFG; log holds the messages of every stage run, sorted (10.5.1).
struct ScenarioRun {
  core::config::ResolveResult config;
  std::optional<world::scenario::ResolvedScenario> s;
  core::config::ValidationLog log;
};
ScenarioRun resolve_scenario(const CaseContext& cx, const ResolveCase& rc, bool keep_grids = false);

// The resolved scenario of a run without E-CFG; TvError with the message lines otherwise.
const world::scenario::ResolvedScenario& accepted(const ScenarioRun& r);

std::string stage_token(core::config::Stage s);

// Fields of a resolved [[target]] element or of a table of C (dotted paths); TvError when absent or of another type.
std::int64_t int_field(const serial::TomlValue& t, std::string_view path);
double real_field(const serial::TomlValue& t, std::string_view path);
const std::string& string_field(const serial::TomlValue& t, std::string_view path);

}  // namespace sim::test::tv
