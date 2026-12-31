// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/test_preview.cpp: CH13 Algorithm 13.7 BUILD_PREVIEW on hand-made S3 products (grid times,
// trail decimation by GuiParams::truth_trail_every, coverage runs clipped at t_stop, cue time, the u_scn grid and its three
// REQ-GUI-048 values), and the hand-over of a stage-S3 port to the editor service (preview and messages).
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <string>
#include <vector>

#include "app/preview.hpp"
#include "unit/gui_editor/editor_test_util.hpp"

using namespace edtest;
using sim::app::PreviewInputs;
using sim::app::PreviewTargetInput;

TEST_CASE("Algorithm 13.7: trail, coverage and cue of one target on its grid G_i", "[gui_editor][preview]") {
  PreviewInputs in;
  in.grid_us = 50000;
  in.t_end_us = 1'000'000;
  in.load_estimated = true;
  for (int m = 0; m < 25; ++m) in.u_scn.push_back(0.1 * m);  // more points than the grid holds: cut at T_end
  PreviewTargetInput t;
  t.target_id = 7;
  t.name = "t7";
  t.track_class = "aircraft";
  t.m0 = 3;               // spawn in (100 000, 150 000] us
  t.t_stop_us = 620'000;  // G_i = {150 000, ..., 600 000}: 10 points
  for (int j = 0; j < 10; ++j) {
    t.p_enu.push_back({1.0 * j, 2.0 * j, 3.0});
    t.visible.push_back(j == 1 || j == 2 || j == 3 || j == 6 || j == 9 ? 1 : 0);
  }
  t.t_cue_us = 250'000;
  in.targets.push_back(t);
  const sim::app::Preview p = sim::app::build_preview(in, 2);
  REQUIRE(p.u_scn.size() == 20);  // {Delta_g m : 0 <= Delta_g m < T_end}
  CHECK(p.u_scn.front().first == 0);
  CHECK(p.u_scn.back().first == 950'000);
  REQUIRE(p.targets.size() == 1);
  const sim::app::PreviewTarget& o = p.targets[0];
  CHECK(o.target_id == 7);
  CHECK(o.label == "t7");
  CHECK(o.cls == "aircraft");
  // (t / Delta_g) mod 2 = 0: m = 4, 6, 8, 10, 12 -> j = 1, 3, 5, 7, 9.
  REQUIRE(o.trail.size() == 5);
  CHECK(o.trail[0].first == 200'000);
  CHECK(o.trail[0].second == std::array<double, 3>{1.0, 2.0, 3.0});
  CHECK(o.trail[4].first == 600'000);
  // Runs of V(t): j = 1..3 -> [200 000, 400 000); j = 6 -> [450 000, 500 000); j = 9 -> [600 000, min(650 000, t_stop)).
  const std::vector<std::pair<sim::Time, sim::Time>> runs = {{200'000, 350'000}, {450'000, 500'000}, {600'000, 620'000}};
  CHECK(o.coverage == runs);
  CHECK(o.t_cue_us == 250'000);
  const sim::app::Preview q = sim::app::build_preview(in, 2);
  CHECK(q.targets[0].coverage == o.coverage);  // the same input gives the same preview (ADR-0134)
}

TEST_CASE("Algorithm 13.7: no load estimate gives an empty u_scn; load_stats of 10.5.4", "[gui_editor][preview]") {
  PreviewInputs in;
  in.t_end_us = 200'000;
  in.load_estimated = false;
  in.u_scn = {1.0, 2.0};
  const sim::app::Preview p = sim::app::build_preview(in, 20);
  CHECK_FALSE(p.load_estimated);
  CHECK(p.u_scn.empty());
  const std::vector<std::pair<sim::Time, double>> u = {{0, 0.25}, {50000, 0.75}, {100000, 0.75}, {150000, 0.5}};
  const sim::app::LoadStats s = sim::app::load_stats(u);
  CHECK(s.max == 0.75);
  CHECK(s.t_max_us == 50000);  // the first time of the maximum
  CHECK(s.mean == (((0.25 + 0.75) + 0.75) + 0.5) / 4.0);
  CHECK(sim::app::load_stats({}).max == 0.0);
}

namespace {

// A stage-S3 stand-in: one target, a fixed series, and one S3 warning.
class FakeStage final : public sim::app::IScenarioStage {
 public:
  sim::app::ScenarioStageResult run(const cfg::ResolvedConfig& c, const cfg::ScenarioInput&, const fs::path&,
                                    const cfg::FileSource&, std::int64_t, std::uint32_t,
                                    const std::atomic<bool>& cancel, cfg::ValidationLog& log) const override {
    ++calls;
    if (fail) throw 1;
    sim::app::ScenarioStageResult r;
    if (cancel.load()) {
      r.cancelled = true;
      return r;
    }
    log.warning(cfg::Stage::kS3, "SCN_HIGHLOAD", cfg::Source::registry(), "-", "-", "fake");
    log.sort();
    r.ok = true;
    r.scenario_hash = std::string(64, 'a');
    PreviewInputs in;
    in.t_end_us = c.find("run.end_us")->as_int();
    in.load_estimated = true;
    in.u_scn.assign(static_cast<std::size_t>(in.t_end_us / 50000), 0.5);
    PreviewTargetInput t;
    t.target_id = 0;
    t.name = "t1";
    t.track_class = "aircraft";
    t.t_stop_us = in.t_end_us;
    t.p_enu = {{1.0, 2.0, 3.0}};
    t.visible = {1};
    in.targets.push_back(t);
    r.preview = std::move(in);
    return r;
  }
  mutable int calls = 0;
  bool fail = false;
};

}  // namespace

TEST_CASE("a failed copy check leaves the document open for edits", "[gui_editor][preview]") {
  FakeStage stage;
  auto config = editor_config();
  config.scenario_stage = &stage;
  ed::EditorService e(config);
  const auto dir = scratch("copy_check");
  const auto file = dir / "s.toml";
  write_text(file, read_text(scenario_file("scn_arc_single")));
  REQUIRE(e.open(utf8(file)));
  std::int64_t w = 0;
  REQUIRE(validation_done(settle(e, w)).attrs.valid);
  stage.fail = true;
  const auto copy = dir / "copy.toml";
  CHECK(e.copy_scenario(save_args(copy, "SCN-USER-COPY")) == "The input check for the scenario copy failed.");
  CHECK_FALSE(fs::exists(copy));
  CHECK(e.doc()->file() == file);
  e.edit(edit_args("meta.title", "\"edited\""));
  CHECK_FALSE(validation_done(settle(e, w)).attrs.valid);
  REQUIRE(e.last_validation());
  CHECK(e.last_validation()->input.revision == e.doc()->revision());
  CHECK(e.last_validation()->input.path == file);
  CHECK(e.has_unsaved_edits());
  stage.fail = false;
  e.edit(edit_args("meta.title", "\"kept\""));
  CHECK(validation_done(settle(e, w)).attrs.valid);
  CHECK(e.doc()->find("meta.title")->as_string() == "kept");
}

TEST_CASE("the validation worker hands S3 messages and the preview over (Algorithm 13.3)", "[gui_editor][preview]") {
  const fs::path dir = scratch("fake_stage");
  const fs::path file = dir / "s.toml";
  write_text(file, read_text(scenario_file("scn_arc_single")));
  FakeStage stage;
  ed::EditorConfig c = editor_config();
  c.scenario_stage = &stage;
  ed::EditorService e(c);
  REQUIRE(e.open(utf8(file)));
  std::int64_t w = 0;
  const auto ev = settle(e, w);
  CHECK(stage.calls == 1);
  CHECK(validation_done(ev).attrs.valid);  // a warning does not block READY (13.3.4)
  REQUIRE(e.preview() != nullptr);
  CHECK(e.preview()->load_estimated);
  CHECK(e.preview()->u_scn.size() == 3600);  // 180 s / 50 ms
  REQUIRE(e.preview()->targets.size() == 1);
  CHECK(e.preview()->targets[0].coverage == std::vector<std::pair<sim::Time, sim::Time>>{{0, 50000}});
  CHECK(e.last_validation()->last_stage == cfg::Stage::kS3);
  CHECK(e.last_validation()->scenario_hash == std::string(64, 'a'));
  REQUIRE_FALSE(e.last_validation()->messages.empty());
  CHECK(e.last_validation()->messages.back().rule == "SCN_HIGHLOAD");
  // An S2 error: S3 does not run and there is no preview (13.2.1).
  e.edit(edit_args("radar_control.pfa_lin", "1"));
  (void)settle(e, w);
  CHECK(stage.calls == 1);
  CHECK(e.preview() == nullptr);
}
