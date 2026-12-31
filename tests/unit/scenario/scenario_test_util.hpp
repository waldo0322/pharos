// SPDX-License-Identifier: MIT
// tests/unit/scenario/scenario_test_util.hpp: fixtures of the scenario unit tests. Configuration resolution through
// the config unit (S0 - S2) followed by stage S3, on the files of the tree with in-memory edits, with the embedded
// registry.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "world/scenario/resolver.hpp"

namespace scntest {

namespace cfg = sim::core::config;
namespace reg = sim::core::registry;
namespace scn = sim::world::scenario;
namespace fs = std::filesystem;

const cfg::Schema& schema();
const reg::Registry& embedded_registry();

fs::path repo_root();
std::string read_text(const fs::path& p);
fs::path scenario_path(std::string_view name);
void replace(std::string& s, std::string_view from, std::string_view to);

inline constexpr std::string_view kVersion = "0.0.0-pilot";

struct Case {
  std::string scenario = "scn_arc_single";
  std::function<void(std::string&)> edit;  // edits the scenario bytes
  std::optional<std::string> bytes;        // replaces the scenario bytes (after edit is ignored)
  std::vector<std::string> set_list;
  std::optional<std::int64_t> seed;
  std::optional<std::int64_t> run;
  const reg::Registry* registry = nullptr;  // embedded_registry() when null
  bool keep_grids = false;
  std::optional<scn::EdfTables> base_edf;   // ScenarioResolverOptions::base_edf
  const std::atomic<bool>* cancel = nullptr;
};

struct Result {
  cfg::ResolveResult config;               // S0 - S2
  std::optional<scn::ResolvedScenario> s;  // S3 (only when S0 - S2 had no E-CFG)
  cfg::ValidationLog log;                  // all messages, sorted
  std::vector<std::string> rules() const;
  std::string lines() const;
  std::size_t count(std::string_view rule) const { return log.count(rule); }
  const cfg::Message* first(std::string_view rule) const;
};

Result resolve(const Case& c);

// The resolved scenario file text written and resolved again as a scenario file (10.1.8 re-reading, TST-SCN-013).
Result reresolve(const Result& first, const Case& c);

// Scenario bytes resolved as scenarios/scn_vv_unit.toml.
Result resolve_bytes(std::string bytes, bool keep_grids = false, std::vector<std::string> set_list = {});

// meta.presets of the inputs: none (the registry site 0 / 0 / 0 on CURVED-SPHERE, LOS SPHERICAL) or the validation
// preset blair96_geometry (FLAT, LOS NONE).
inline constexpr std::string_view kCurved = "";
inline constexpr std::string_view kFlat = "[\"blair96_geometry\"]";

// The [models] line of one length for all dwells: coverage with the receive window of a 1 ms dwell (135 865.9 m)
// instead of the one of the longest dwell of BY-RANGE (2 ms, 285 762.2 m).
inline constexpr std::string_view kOneLength = "MDL-RAD-DWELL-v1 = \"BLAIR\"\n";

// Adds the line meta.presets = <presets> to a scenario that names no preset (SCN-ARC-SINGLE, 10.7.6); nothing for an
// empty presets.
void add_presets(std::string& s, std::string_view presets);

// The target t1 of SCN-ARC-SINGLE (10.7.6, cue_range_rule = DECLARED with cue_range_m) with cue_range_rule = PD-LEVEL
// and cue_pd = 0.9; keep_range keeps the line cue_range_m = 200_000.0 (a declared range with PD-LEVEL, 10.3.1).
void arc_pd_level(std::string& s, bool keep_range = false);

// SCN-ARC-SINGLE (M = 1101, T_end = 180 s, search NONE, class aircraft with k = 2, T = 1 s) without its target and
// with scenario.min_elev_deg = 0.5: a base for inputs with groups or explicit targets. presets is the meta.presets
// array, models are lines added to [models], scenario lines added to [scenario].
std::string arc_base(std::string_view presets = kCurved, std::string_view models = "", std::string_view scenario = "");

// One [[target_group]] as key = value lines. The default is a valid AIRCRAFT group "ac" of four NONE members with
// the declared cue range 200 km (cue_range_rule = DECLARED; the registry default is PD-LEVEL).
class GroupText {
 public:
  GroupText();
  GroupText& set(std::string_view key, std::string_view value);  // replaces the line of key, or appends one
  GroupText& drop(std::string_view key);
  std::string text() const;

 private:
  std::vector<std::pair<std::string, std::string>> kv_;
};

// A group "pt" whose members are all drawn at one point (R0 = 50 km, B0 within 0.001 deg, 3000 m, 300 m/s, course
// spread 0): from the second member on, every attempt violates EQ-10-017 with the first member.
GroupText point_group(std::int64_t count);

// A level straight AIRCRAFT-SEGMENTS target at (x, y), 3000 m, 250 m/s, 1 m^2, cue range 200 km; extra lines follow.
std::string straight_target(std::string_view name, double x_m, double y_m, double course_deg,
                            std::string_view extra = "");

}  // namespace scntest
