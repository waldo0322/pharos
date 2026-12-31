// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/test_world_preview.cpp: the editor with the stage-S3 adapter over the scenario resolver of
// sim_world (built only when the scenario unit is configured): REQ-GUI-048 (the preview load series is the EQ-10-019
// grid and gives the manifest scenario.load values bit for bit), the S3 rows #20 - #23 of TV-SCN-012 through the GUI
// path (REQ-GUI-008, 036), and the determinism of the preview (two validations, the same preview).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "unit/gui_editor/editor_test_util.hpp"
#include "unit/gui_editor/world_stage.hpp"
#include "world/scenario/resolver.hpp"

using namespace edtest;

namespace {

// RUN_ONE's path: S0 - S2 and S3 of the file with M from the file and r = 0 (the manifest scenario.load values).
struct Batch {
  std::vector<cfg::Message> messages;
  std::optional<sim::world::scenario::LoadSummary> load;
  std::size_t series_points = 0;
};

Batch batch(const fs::path& file, const fs::path& root) {
  cfg::ResolveOptions o;
  o.deploy_root = root;
  o.plugins = test_plugins();
  cfg::ResolveResult r =
      cfg::resolve_config(cfg::ScenarioInput{file, std::nullopt}, o, schema(), test_registry(), cfg::DiskFileSource());
  Batch b;
  if (r.config) {
    sim::world::scenario::ScenarioResolverOptions so;
    so.version = std::string(kVersion);
    so.schema = &schema();
    so.base_edf = sim::world::scenario::base_edf_tables(cfg::ScenarioInput{file, std::nullopt}, root,
                                                        cfg::DiskFileSource());
    const sim::world::scenario::ScenarioResolver s3(so);
    const sim::world::scenario::ResolvedScenario s =
        s3.resolve(*r.config, r.config->master_seed, static_cast<std::uint32_t>(r.config->run_index), r.log);
    b.load = s.load;
    b.series_points = s.load_series.u.size();
  }
  b.messages.assign(r.log.messages().begin(), r.log.messages().end());
  return b;
}

ed::EditorConfig with_world(const WorldScenarioStage& stage, const fs::path& root) {
  ed::EditorConfig c = editor_config();
  c.scenario_stage = &stage;
  c.deploy_root = root;
  return c;
}

using Key = std::tuple<std::string, std::string, std::string, std::string>;
std::vector<Key> keys(const std::vector<cfg::Message>& m) {
  std::vector<Key> out;
  for (const cfg::Message& x : m) out.emplace_back(x.severity, x.rule, x.path, x.value);
  return out;
}

}  // namespace

TEST_CASE("REQ-GUI-048: the preview u_scn is the EQ-10-019 grid and gives manifest scenario.load bit for bit",
          "[gui_editor][preview][world][REQ-GUI-048]") {
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  for (std::string_view name : {"scn_blair_t1", "scn_arc_single", "scn_overload_demo"}) {
    INFO(name);
    const fs::path file = scenario_file(name);
    const Batch b = batch(file, repo_root());
    INFO(lines(b.messages));
    REQUIRE(b.load.has_value());
    ed::EditorService e(with_world(stage, repo_root()));
    REQUIRE(e.open(utf8(file)));
    std::int64_t w = 0;
    const auto ev = settle(e, w);
    INFO(lines(e.last_validation()->messages));
    CHECK(validation_done(ev).attrs.valid);
    CHECK(keys(e.last_validation()->messages) == keys(b.messages));
    REQUIRE(e.preview() != nullptr);
    const sim::gui::PreviewData& p = *e.preview();
    CHECK(p.load_estimated);
    const std::int64_t t_end = e.last_validation()->config->find("run.end_us")->as_int();
    CHECK(p.u_scn.size() == static_cast<std::size_t>((t_end - 1) / 50000 + 1));  // {Delta_g m < T_end}
    CHECK(p.u_scn.size() == b.series_points);
    const sim::app::LoadStats s = sim::app::load_stats(p.u_scn);
    CHECK(s.max == b.load->max);
    CHECK(s.mean == b.load->mean);
    CHECK(s.t_max_us == b.load->t_max_us);
    // Every target is listed; its cue time lies inside its coverage (13.2.1).
    for (const sim::gui::PreviewTarget& t : p.targets) {
      INFO("target " << t.target_id);
      if (!t.t_cue_us) continue;
      bool inside = false;
      for (const auto& [a, z] : t.coverage) inside = inside || (*t.t_cue_us >= a && *t.t_cue_us < z);
      CHECK(inside);
    }
  }
}

TEST_CASE("REQ-GUI-048, CH10 10.5.4: an edited policy without ALG-EDF-v1 keeps the declared tables of the load",
          "[gui_editor][preview][world]") {
  // SCN-ARC-SINGLE declares alg.edf.aircraft (one band, T = 1 s, k = 2); the edit selects ALG-WB-v1 as L1. A run of
  // the file estimates the load from the declaration (2 x 1000 us per second), and so does the preview.
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  const fs::path file = scratch("preview_no_edf") / "s.toml";
  std::string text = read_text(scenario_file("scn_arc_single"));
  replace(text, "[models]\n", "[policy]\nplugins = [\"ALG-WB-v1\"]\n\n[models]\n");
  write_text(file, text);
  const Batch b = batch(file, repo_root());
  INFO(lines(b.messages));
  REQUIRE(b.load.has_value());
  CHECK(b.load->max == 2000.0 / 1000000.0);
  ed::EditorService e(with_world(stage, repo_root()));
  REQUIRE(e.open(utf8(file)));
  std::int64_t w = 0;
  const auto ev = settle(e, w);
  INFO(lines(e.last_validation()->messages));
  CHECK(validation_done(ev).attrs.valid);
  CHECK(keys(e.last_validation()->messages) == keys(b.messages));
  REQUIRE(e.preview() != nullptr);
  CHECK(e.preview()->load_estimated);
  const sim::app::LoadStats s = sim::app::load_stats(e.preview()->u_scn);
  CHECK(s.max == b.load->max);
  CHECK(s.mean == b.load->mean);
  CHECK(s.t_max_us == b.load->t_max_us);
}

TEST_CASE("REQ-GUI-048: the same input validated twice gives the same preview", "[gui_editor][preview][world]") {
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  ed::EditorService e(with_world(stage, repo_root()));
  REQUIRE(e.open(utf8(scenario_file("scn_load_base"))));
  std::int64_t w = 0;
  (void)settle(e, w);
  REQUIRE(e.preview() != nullptr);
  const sim::gui::PreviewData first = *e.preview();
  e.restart_validation();
  (void)settle(e, w);
  REQUIRE(e.preview() != nullptr);
  const sim::gui::PreviewData& second = *e.preview();
  CHECK(second.u_scn == first.u_scn);
  REQUIRE(second.targets.size() == first.targets.size());
  for (std::size_t i = 0; i < first.targets.size(); ++i) {
    CHECK(second.targets[i].target_id == first.targets[i].target_id);
    CHECK(second.targets[i].trail == first.targets[i].trail);
    CHECK(second.targets[i].coverage == first.targets[i].coverage);
    CHECK(second.targets[i].t_cue_us == first.targets[i].t_cue_us);
  }
}

TEST_CASE("TV-SCN-012 #20 - #23 through the GUI path with stage S3 (REQ-GUI-008, 036)",
          "[gui_editor][validate][world][TV-SCN-012]") {
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  const auto far = [](std::string& s) {
    replace(s, "arc.slant_range_m = 90_000.0", "arc.slant_range_m = 150_000.0");
    replace(s, "arc.alt_m = 5000.0", "arc.alt_m = 3000.0");
    s.erase(s.find("arc.turns = ["));
    s += "arc.turns = []\n";
  };
  const auto base_20 = [&far](std::string& s) {
    far(s);
    replace(s, "[models]\n", "[models]\nMDL-RAD-DWELL-v1 = \"BLAIR\"\n");
  };
  struct Row {
    std::string id;
    std::function<void(std::string&)> edit;
    std::vector<std::string> errors;  // the E-CFG rules, sorted
  };
  const std::vector<Row> rows = {
      {"20", base_20, {"SCN_NEVER_COVERED", "SCN_SPAWN_COVERAGE"}},
      {"21",
       [&](std::string& s) {
         base_20(s);
         replace(s, "spawn_us = 0", "spawn_us = 0\nspawn_outside_ok = true");
       },
       {"SCN_NEVER_COVERED"}},
      {"22", [](std::string& s) { replace(s, "t_on_us = 110_000_000", "t_on_us = 90_000_000"); }, {"SCN_TEMPLATE"}},
      {"23", far, {}},
  };
  const fs::path dir = scratch("tv012_s3");
  for (const Row& row : rows) {
    INFO("TV-SCN-012 #" << row.id);
    std::string text = read_text(scenario_file("scn_arc_single"));
    row.edit(text);
    const fs::path file = dir / ("tv012_" + row.id + ".toml");
    write_text(file, text);
    const Batch b = batch(file, repo_root());
    ed::EditorService e(with_world(stage, repo_root()));
    REQUIRE(e.open(utf8(file)));
    std::int64_t w = 0;
    const auto ev = settle(e, w);
    const std::vector<cfg::Message>& gui = e.last_validation()->messages;
    INFO(lines(gui));
    CHECK(keys(gui) == keys(b.messages));
    std::vector<std::string> errors;
    for (const cfg::Message& m : gui) {
      if (m.error()) errors.push_back(m.rule);
    }
    std::sort(errors.begin(), errors.end());
    errors.erase(std::unique(errors.begin(), errors.end()), errors.end());
    CHECK(errors == row.errors);
    CHECK(validation_done(ev).attrs.valid == row.errors.empty());
    CHECK((e.preview() == nullptr) == !row.errors.empty());  // an E-CFG of S3 leaves no preview (13.2.1)
  }
}
