// SPDX-License-Identifier: MIT
// CH13 13.2.15, CH02 2.4.5: replay builds the RunStatic of a run folder with sim_app's build_run_static, the function
// the live run's on_run_start value comes from, on the folder's config.resolved.toml and scenario.resolved.toml
// (app::replay_run_static, which the GUI program gives the replay and compare services). A GUI run of SCN-BLAIR-T1 on
// the real engine: the RunStatic its observer published equals the one built from its folder; a folder whose
// scenario.resolved.toml is not the stage S3 result of its config.resolved.toml is refused.
#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <vector>

#include "app/run_launcher.hpp"
#include "core/serial/json.hpp"
#include "gui/replay/open_checks.hpp"
#include "unit/gui_engine/engine_test_util.hpp"
#include "unit/gui_engine/run_static_compare.hpp"

namespace {

namespace gui = sim::gui;

gui::replay::RunFolder folder_of(const gtest::GuiRunOut& out) {
  gui::replay::RunFolder f;   // the members the RunStatic builder reads; replay's checks fill them the same way
  f.dir = out.run_dir;
  f.config_toml = gtest::read_file(out.run_dir / "config.resolved.toml");
  f.scenario_toml = gtest::read_file(out.run_dir / "scenario.resolved.toml");
  const sim::serial::JsonParseResult m = sim::serial::parse_json(out.manifest_text);
  REQUIRE(m.ok);
  f.manifest = m.value;
  return f;
}

}  // namespace

TEST_CASE("13.2.15: the replay RunStatic of a run folder equals the live one (one build_run_static)",
          "[gui_engine][replay][13.2.15]") {
  gtest::GuiRunCase c;
  c.tag = "replay_static";
  const gtest::GuiRunOut out = gtest::run_gui(c);
  REQUIRE(out.outcome.result.status == gui::RunStatus::OK);
  REQUIRE(out.run_static != nullptr);
  REQUIRE_FALSE(out.run_dir.empty());
  const gui::replay::RunStaticBuilder build = sim::app::replay_run_static(gtest::shared_data());
  std::string err;
  const std::optional<gui::RunStatic> rs = build(folder_of(out), &err);
  INFO(err);
  REQUIRE(rs.has_value());
  std::string list;
  for (const std::string& d : gtest::run_static_differences(*out.run_static, *rs)) list += " " + d;
  INFO("differences:" << list);
  CHECK(list.empty());
  // the values only the world models give (not in the configuration alone)
  CHECK(rs->radar.bw_x.size() == 601);
  CHECK_FALSE(rs->radar.eta.empty());
  CHECK(rs->radar.r_max_m > rs->radar.r_min_m);
  REQUIRE_FALSE(rs->plugins.empty());
  CHECK(rs->plugins[0].alg_id == "ALG-EDF-v1");

  gui::replay::RunFolder changed = folder_of(out);
  changed.scenario_toml += "# not the stage S3 text\n";
  CHECK_FALSE(build(changed, &err).has_value());
  CHECK(err.find("scenario.resolved.toml") != std::string::npos);
}
