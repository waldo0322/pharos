// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/test_scenario_model.cpp: the headless part of the SCENARIO screen (CH13 13.2.1): the
// target list with TargetIds, element edits through the screen, the preset order, "new from template" through the
// shell event (TST-GUI-002 fixture row 1 at screen level), the target-check messages and the preview time mapping.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

#include "core/config/values.hpp"
#include "gui/panels/editor/field_input.hpp"
#include "gui/panels/editor/scenario_model.hpp"
#include "gui/panels/editor/recording_files.hpp"
#include "gui/panels/editor/setup_inspector.hpp"
#include "unit/gui_editor_panels/panels_fixture.hpp"

using namespace eptest;
using namespace sim::gui::editor_panels;
using sim::gui::GuiState;

TEST_CASE("target list: names, kinds, TargetIds of C, add / duplicate / move through the screen edits (13.2.1)",
          "[gui_editor_panels][scenario]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  std::vector<ElementRow> rows = element_rows(make_view(e, GuiState::EDIT), ed::Section::TARGET);
  REQUIRE(rows.size() == 1);
  CHECK(rows[0].name == "t1");
  CHECK(rows[0].kind == "AIRCRAFT-ARC");
  REQUIRE(rows[0].target_id.has_value());
  CHECK(*rows[0].target_id == 0);
  CHECK(rows[0].marks == 0);
  CHECK(element_kinds(e.form(), ed::Section::TARGET) ==
        std::vector<std::string>{"BLAIR-PRESET", "AIRCRAFT-SEGMENTS", "AIRCRAFT-RANDOM", "AIRCRAFT-ARC"});
  CHECK_FALSE(element_kinds(e.form(), ed::Section::GROUP).empty());

  e.queue_edit([](ed::ScenarioDoc& d) { return d.duplicate_element(ed::Section::TARGET, 0); });
  apply_settled(e, w);
  rows = element_rows(make_view(e, GuiState::EDIT), ed::Section::TARGET);
  REQUIRE(rows.size() == 2);
  CHECK(rows[1].name != "t1");
  REQUIRE(rows[1].target_id.has_value());
  CHECK(*rows[1].target_id == 1);
  const std::string second = rows[1].name;
  e.queue_edit([](ed::ScenarioDoc& d) { return d.move_element(ed::Section::TARGET, 1, 0); });
  apply_settled(e, w);
  rows = element_rows(make_view(e, GuiState::EDIT), ed::Section::TARGET);
  CHECK(rows[0].name == second);  // the order decides the TargetIds (EQ-10-006), which the screen asks about first
  CHECK(*rows[0].target_id == 0);
  CHECK(*rows[1].target_id == 1);
}

TEST_CASE("preset list order (13.2.1): moved() and the revalidation it causes", "[gui_editor_panels][scenario]") {
  const std::vector<std::string> list{"a", "b", "c"};
  CHECK(moved(list, 0, 2) == std::vector<std::string>{"b", "c", "a"});
  CHECK(moved(list, 2, 0) == std::vector<std::string>{"c", "a", "b"});
  CHECK(moved(list, 1, 1) == list);
  CHECK(moved(list, 5, 0) == std::vector<std::string>{"c", "a", "b"});  // clamped
  CHECK(moved({}, 0, 1).empty());

  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_blair_t1"), w);
  const std::string hash_before = e.last_validation()->config->config_hash;
  const std::vector<std::string> order = moved(e.doc()->presets(), 1, 0);
  // CH10 10.7.5: presets = ["blair96_geometry", "blair96_radar", "std_edf_cal_blair6"]
  CHECK(order == std::vector<std::string>{"blair96_radar", "blair96_geometry", "std_edf_cal_blair6"});
  e.queue_edit([order](ed::ScenarioDoc& d) { return d.set_presets(order); });
  apply_settled(e, w);
  CHECK(e.doc()->presets() == order);
  CHECK(e.has_unsaved_edits());
  REQUIRE(e.last_validation()->config);
  CHECK(e.last_validation()->config->config_hash == hash_before);  // these two presets set disjoint keys
}

TEST_CASE("new from template: templates of CH10 10.6.1, the new meta.id rule, NEW through the screen (13.2.1)",
          "[gui_editor_panels][scenario]") {
  CHECK(standard_templates().size() == 11);
  const std::vector<fs::path> found = available_templates(repo_root() / "scenarios");
  std::size_t on_disk = 0;  // the tree may lack some standard files
  for (std::string_view stem : standard_templates()) {
    on_disk += fs::is_regular_file(repo_root() / "scenarios" / (std::string(stem) + ".toml")) ? 1 : 0;
  }
  CHECK(found.size() == on_disk);
  CHECK(found.size() == 11);
  CHECK(found.front().filename() == "scn_blair_t1.toml");
  CHECK(available_templates({}).empty());
  const auto partial = own_root("template-catalog") / "scenarios";
  std::ofstream(partial / "scn_demo_50ac.toml") << "[meta]\n";
  std::ofstream(partial / "scn_arc_single.toml") << "[meta\n";
  std::ofstream(partial / "scn_blair_t3.toml") << "[meta]\n";
  CHECK(available_templates(partial) ==
        std::vector<fs::path>{partial / "scn_blair_t3.toml", partial / "scn_arc_single.toml",
                              partial / "scn_demo_50ac.toml"});
  CHECK(template_name(partial / "scn_blair_t3.toml") == "Benchmark flight 3 of 6 (Blair et al.)");
  CHECK(template_description(partial / "scn_arc_single.toml").find("Follow one target") != std::string_view::npos);
  CHECK(template_name(partial / "scn_demo_50ac.toml") == "50 maneuvering targets");
  for (const auto& path : found) {
    CHECK_FALSE(template_name(path).empty());
    CHECK_FALSE(template_description(path).empty());
  }

  ed::EditorService e(editor_config());
  CHECK(new_id_error(e.form(), "") == "editor_panels.template.id_empty");
  CHECK(new_id_error(e.form(), "SCN-ARC-SINGLE") == "editor_panels.template.id_standard");
  CHECK(new_id_error(e.form(), "SCN-LOAD-120") == "editor_panels.template.id_standard");
  CHECK(new_id_error(e.form(), "my id with spaces") == "editor_panels.template.id_pattern");
  CHECK(new_id_error(e.form(), "SCN-MY-ARC").empty());

  // The screen raises NEW with the template and the new ID; the shell's row 1 calls create().
  UserEventArgs a;
  a.path = utf8(repo_root() / "scenarios" / "scn_arc_single.toml");
  a.text = "SCN-MY-ARC";
  e.create(a);
  REQUIRE(e.doc() != nullptr);
  CHECK(e.doc()->meta_id() == "SCN-MY-ARC");
  CHECK(sim::core::config::value_text(*e.doc()->find("logging.level")) == "\"L3\"");
  CHECK(e.has_unsaved_edits());
  CHECK(e.doc()->file().empty());
}

TEST_CASE("preview mapping: trail point at a time, end time, grid, time axis (13.2.1, Algorithm 13.7)",
          "[gui_editor_panels][scenario][preview]") {
  sim::gui::PreviewTarget t;
  for (int m = 2; m < 6; ++m) t.trail.push_back({m * 1'000'000, {double(m), 0.0, 0.0}});  // every 1 s from 2 s
  CHECK_FALSE(trail_index_at(t, 1'999'999, 50'000).has_value());
  CHECK(trail_index_at(t, 2'000'000, 50'000) == 0u);
  CHECK(trail_index_at(t, 3'500'000, 50'000) == 1u);
  CHECK(trail_index_at(t, 5'999'999, 50'000) == 3u);
  CHECK_FALSE(trail_index_at(t, 6'000'000, 50'000).has_value());  // after the last point plus one trail step
  sim::gui::PreviewTarget one;
  one.trail.push_back({0, {0.0, 0.0, 0.0}});
  CHECK(trail_index_at(one, 49'999, 50'000) == 0u);
  CHECK_FALSE(trail_index_at(one, 50'000, 50'000).has_value());

  sim::gui::PreviewData p;
  p.u_scn = {{0, 0.1}, {50'000, 0.2}};
  p.targets.push_back(t);
  CHECK(preview_end(p, nullptr) == 5'000'000);
  sim::serial::TomlValue c;
  c.set("run", sim::serial::TomlValue()).set("end_us", sim::serial::TomlValue::integer(180'000'000));
  CHECK(preview_end(p, &c) == 180'000'000);
  CHECK(preview_grid() == 50'000);

  const TimeAxis ax{0, 10'000'000, 100.0f, 300.0f};
  CHECK(ax.x(0) == 100.0f);
  CHECK(ax.x(5'000'000) == 200.0f);
  CHECK(ax.x(10'000'000) == 300.0f);
  const TimeAxis flat{5, 5, 10.0f, 20.0f};
  CHECK(flat.x(7) == 10.0f);
}

TEST_CASE("target-check messages name the explicit target they are about (13.3.4)", "[gui_editor_panels][scenario]") {
  ed::EditorService e(editor_config());
  std::int64_t w = 0;
  open_settled(e, scenario_file("scn_arc_single"), w);
  EditorView v = make_view(e, GuiState::EDIT);
  CHECK(target_messages(v).empty());
  // A message as the S3 target checks write it (CH10 10.5.3 source target[<name>]#<TargetId>@<t_us>).
  ed::ValidationResult r = *e.last_validation();
  cfg::Message m;
  m.severity = "W-NOCUE";
  m.rule = "W_NOCUE";
  m.target_id = 0;
  m.t_us = 12'000'000;
  r.messages.push_back(m);
  v.result = &r;
  const std::vector<TargetMessage> tm = target_messages(v);
  REQUIRE(tm.size() == 1);
  CHECK(tm[0].element == 0u);
  CHECK(tm[0].message->t_us == 12'000'000);
}

TEST_CASE("Experiment overview distinguishes authorship, population and recording capability", "[gui_editor_panels][scenario]") {
  ed::EditorService editor(editor_config());
  std::int64_t wall = 0;
  const auto file = scenario_file("scn_load_base");
  open_settled(editor,file,wall);
  auto lines = overview_lines(editor);
  const auto contains = [&](std::string_view text) {
    return std::any_of(lines.begin(),lines.end(),[&](const auto& line) { return line.text.find(text) != std::string::npos && line.tip[0]; });
  };
  CHECK(contains("100 targets in 1 group (ac)"));
  CHECK(std::any_of(lines.begin(),lines.end(),[](const auto& line){ return line.label == "Individual targets" && line.text == "0"; }));
  CHECK(contains("L1 · results, tracks and events; no replay"));
  CHECK_FALSE(editor.has_unsaved_edits());

  UserEventArgs args;
  args.path = utf8(file);
  args.text = "SCN-GROUP-COPY";
  editor.create(args);
  lines = overview_lines(editor);
  CHECK(contains("L3 · adds dwells, detections and track updates; replay possible"));
  CHECK(editor.has_unsaved_edits());
}


TEST_CASE("Recording lists the CSV files declared at each shipped level", "[gui_editor_panels][recording]") {
  std::size_t schemas = 0;
  for (const auto& entry : fs::directory_iterator(repo_root() / "schemas")) {
    const auto filename = entry.path().filename().string();
    if (!filename.ends_with(".schema.toml") || filename == "config.schema.toml") continue;
    std::ifstream input(entry.path());
    std::string name, level_text, line;
    while (std::getline(input, line)) {
      const auto quoted = [&] { return line.substr(line.find('"') + 1, line.rfind('"') - line.find('"') - 1); };
      if (line.starts_with("file = ")) name = quoted();
      if (line.starts_with("min_level = ")) level_text = quoted();
      if (!level_text.empty() && !name.empty()) break;
    }
    INFO(entry.path().string());
    REQUIRE_FALSE(name.empty());
    REQUIRE(level_text.size() == 2);
    const int minimum = level_text[1] - '0';
    for (int level = 0; level <= 3; ++level) {
      CHECK(recorded_csv(name, level, true) == (level >= minimum));
      CHECK(recorded_csv(name, level, false) == (level >= minimum && name != "gospa.csv"));
    }
    ++schemas;
  }
  CHECK(schemas == std::size(recording_csvs));
}
