// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/test_highlight.cpp: REQ-GUI-037 through the three screens (TST-GUI-005): for the
// TV-SCN-012 inputs that reach S1 - S3 (#7 - #17, #20; with the stage-S3 adapter also #21, #22), every validation
// message with a configuration path frames exactly one input among the rows of the screen that edits its field
// (SCENARIO, SETTINGS, POLICY, the unknown-keys list of SCENARIO, or, for the content of a preset file, that preset's
// row of the preset list).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "gui/panels/editor/policy_view.hpp"
#include "gui/panels/editor/scenario_model.hpp"
#include "gui/panels/editor/screen_rows.hpp"
#include "unit/gui_editor_panels/panels_fixture.hpp"
#if defined(GUI_EDITOR_HAVE_SCENARIO)
#include "unit/gui_editor/world_stage.hpp"
#endif

using namespace eptest;
using namespace sim::gui::editor_panels;
using sim::gui::GuiState;

namespace {

using Mark = std::pair<std::string, std::string>;   // (the framed input, rule of the message)

struct Seen {
  std::size_t with_path = 0;   // messages with a configuration path
  std::vector<Mark> marks;     // over the rows of the screens, one per message and row, sorted
  std::size_t rows_framed = 0;
};

Seen frames(const ed::EditorService& e) {
  const EditorView v = make_view(e, GuiState::EDIT);
  Seen s;
  for (const cfg::Message& m : v.result->messages) s.with_path += m.path != "-" ? 1 : 0;
  const ed::PolicyModel policy = loaded_policy(e.policy(), v);
  std::vector<RowGroup> groups = settings_groups(v);
  for (RowGroup& g : policy_groups(v, policy.plugins())) groups.push_back(std::move(g));
  for (RowGroup& g : scenario_groups(v)) {
    groups.push_back(std::move(g));
  }
  for (const RowGroup& g : groups) {
    for (const KeyRow& r : build_rows(v, g)) {
      for (const std::string& rule : r.rules) s.marks.emplace_back(r.path, rule);
      s.rows_framed += r.highlighted() ? 1 : 0;
    }
  }
  for (const PresetMark& p : preset_marks(v)) {  // content of a preset file: its row of the preset list
    for (const std::string& rule : p.rules) s.marks.emplace_back("preset:" + p.preset, rule);
    s.rows_framed += 1;
  }
  std::sort(s.marks.begin(), s.marks.end());
  return s;
}

std::string marks_text(const std::vector<Mark>& marks) {
  std::string out;
  for (const auto& [field, rule] : marks) out += "(" + field + ", " + rule + ") ";
  return out;
}

// The marks a row's expected messages give: each frames the input of its path, or its field when the row names one.
std::vector<Mark> expected_marks(const std::vector<Tv012Message>& want) {
  std::vector<Mark> out;
  for (const Tv012Message& w : want) out.emplace_back(w.field.empty() ? w.path : w.field, w.rule);
  std::sort(out.begin(), out.end());
  return out;
}

void check_destinations(const ed::EditorService& e, const std::vector<Tv012Message>& expected) {
  using sim::gui::DestinationKind;
  std::vector<Mark> actual;
  for (std::size_t i = 0; i < e.validation_messages().size(); ++i) {
    const auto to = e.validation_destination(i);
    const auto& m = e.validation_messages()[i];
    INFO(m.rule << " " << m.source << " " << m.path);
    REQUIRE((to.kind == DestinationKind::FIELD || to.kind == DestinationKind::PRESET));
    CHECK(to.detail.find(m.source) != std::string::npos);
    if (to.kind == DestinationKind::FIELD) CHECK(e.field_screen(to.path) == to.screen);
    actual.emplace_back((to.kind == DestinationKind::PRESET ? "preset:" : "") + to.path, m.rule);
  }
  std::sort(actual.begin(), actual.end());
  CHECK(actual == expected_marks(expected));
}

// Every message matches one expected entry and every entry one message (a multiset comparison).
bool same_messages(const std::vector<cfg::Message>& got, std::vector<Tv012Message> want) {
  for (const cfg::Message& m : got) {
    const auto it = std::find_if(want.begin(), want.end(), [&m](const Tv012Message& w) {
      return w.stage == m.stage && w.rule == m.rule && (w.path.empty() || w.path == m.path);
    });
    if (it == want.end()) return false;
    want.erase(it);
  }
  return want.empty();
}

}  // namespace

TEST_CASE("REQ-GUI-037: each message with a path frames one input of its screen (TV-SCN-012 S1 - S3 inputs)",
          "[gui_editor_panels][highlight][TST-GUI-005][TV-SCN-012][REQ-GUI-037]") {
  int inputs = 0;
  std::size_t messages = 0, expected = 0;
  for (const Tv012Row& row : tv012_s1_s3_rows()) {
    INFO("TV-SCN-012 #" << row.id);
    const fs::path root = own_root("tv012_" + row.id);
    if (row.presets) row.presets(root);
    std::string text = read_text(scenario_file("scn_arc_single"));
    if (row.edit) row.edit(text);
    const fs::path file = root / "scenarios" / ("tv012_" + row.id + ".toml");
    write_text(file, text);
    ed::EditorService e(config_at(root));
    std::int64_t w = 0;
    open_settled(e, file, w);
    INFO(lines(e.last_validation()->messages));
    CHECK(same_messages(e.last_validation()->messages, row.messages));   // (stage, rule, path) of the row
    check_destinations(e, row.messages);
    const Seen s = frames(e);
    INFO("framed: " << marks_text(s.marks));
    CHECK(s.marks == expected_marks(row.messages));   // each message frames its own input, once
    CHECK(s.marks.size() == s.with_path);
    CHECK(s.rows_framed <= s.with_path);
    messages += e.last_validation()->messages.size();
    expected += row.messages.size();
    ++inputs;
  }
  CHECK(inputs == 11);
  CHECK(messages == expected);  // #9 and #10 pass without a message
}

TEST_CASE("A diagnostic without an authored source retains the aircraft, time and explanation", "[gui_editor_panels][highlight]") {
  struct MissingOrigin final : sim::app::IScenarioStage {
    sim::app::ScenarioStageResult run(const cfg::ResolvedConfig&, const cfg::ScenarioInput&, const fs::path&,
        const cfg::FileSource&, std::int64_t, std::uint32_t, const std::atomic<bool>&, cfg::ValidationLog& log) const override {
      cfg::Message m;
      m.stage = cfg::Stage::kS3;
      m.rule = "SCN_NOCUE";
      m.severity = "W-NOCUE";
      m.source.where = "target[missing]#93@400000";
      m.path = "target[missing]";
      m.target_id = 93;
      m.t_us = 400000;
      m.text = "No cue";
      log.add(m);
      return {};
    }
  } stage;
  auto config = editor_config();
  config.scenario_stage = &stage;
  ed::EditorService editor(std::move(config));
  std::int64_t wall = 0;
  open_settled(editor, scenario_file("scn_arc_single"), wall);
  REQUIRE(editor.validation_messages().size() == 1);
  const auto to = editor.validation_destination(0);
  CHECK(to.kind == sim::gui::DestinationKind::MESSAGE);
  CHECK(to.path.empty());
  CHECK(to.target_id == 93);
  CHECK(to.time_us == 400000);
  CHECK(to.detail.find("target[missing]#93@400000") != std::string::npos);
  CHECK(to.detail.find("No cue") != std::string::npos);
}

#if defined(GUI_EDITOR_HAVE_SCENARIO)
TEST_CASE("REQ-GUI-037 with stage S3: TV-SCN-012 #20 - #22 frame the target fields their messages name",
          "[gui_editor_panels][highlight][TST-GUI-005][TV-SCN-012][REQ-GUI-037]") {
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  int inputs = 0;
  for (const Tv012Row& row : tv012_s3_rows()) {
    INFO("TV-SCN-012 #" << row.id);
    const fs::path root = own_root("tv012_s3_" + row.id);
    std::string text = read_text(scenario_file("scn_arc_single"));
    row.edit(text);
    const fs::path file = root / "scenarios" / ("tv012_" + row.id + ".toml");
    write_text(file, text);
    ed::EditorConfig c = config_at(root);
    c.scenario_stage = &stage;
    ed::EditorService e(c);
    std::int64_t w = 0;
    open_settled(e, file, w);
    INFO(lines(e.last_validation()->messages));
    CHECK(e.last_validation()->last_stage == cfg::Stage::kS3);
    CHECK(same_messages(e.last_validation()->messages, row.messages));   // (stage, rule, path) of the row
    check_destinations(e, row.messages);
    const Seen s = frames(e);
    INFO("framed: " << marks_text(s.marks));
    CHECK(s.marks == expected_marks(row.messages));   // the (field, rule) pairs of the row, once each
    CHECK(s.marks.size() == s.with_path);
    ++inputs;
  }
  CHECK(inputs == 3);
}
#endif
