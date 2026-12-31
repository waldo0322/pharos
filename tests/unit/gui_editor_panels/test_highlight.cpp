// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/test_highlight.cpp: REQ-GUI-037 through the three screens (TST-GUI-005): for the
// TV-SCN-012 inputs that reach S1 - S3 (#7 - #17, #20; with the stage-S3 adapter also #21, #22), every validation
// message with a configuration path frames exactly one input among the rows of the screen that edits its field
// (SCENARIO, SETTINGS, POLICY, the unknown-keys list of SCENARIO, or, for the content of a preset file, that preset's
// row of the preset list).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <functional>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "core/failure.hpp"
#include "core/geo/errors.hpp"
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

// True when a finding on the page keeps nothing of the record: no chapter or equation number, no rule.
bool plain(const std::string& shown, const cfg::Message& m) {
  for (std::string_view reference : {"CH0", "CH1", "EQ-"})
    if (shown.find(reference) != shown.npos) return false;
  const bool numbered = m.text.size() > 1 && m.text[0] == 'X' && m.text[1] >= '0' && m.text[1] <= '9';
  return (m.rule.empty() || shown.find(m.rule) == shown.npos) &&
         (!numbered || shown.find(m.text.substr(0, m.text.find(':') + 1)) == shown.npos);
}

// The findings of the check of a scenario file with this text, as the Setup page words them.
std::vector<std::string> page_findings(std::string_view name, const std::string& text,
                                       const std::function<void(ed::EditorConfig&)>& change = {}) {
  const fs::path root = own_root(name);
  const auto file = root / "scenarios" / "case.toml";
  write_text(file, text);
  ed::EditorConfig config = config_at(root);
  if (change) change(config);
  ed::EditorService editor(std::move(config));
  std::int64_t wall = 0;
  open_settled(editor, file, wall);
  const EditorView view = make_view(editor, GuiState::EDIT);
  REQUIRE(view.result != nullptr);
  std::vector<std::string> out;
  for (const cfg::Message& m : view.result->messages) {
    out.push_back(finding_text(m, view, sim::gui::Strings{}));
    INFO(m.line() << "\n" << out.back());
    CHECK(plain(out.back(), m));
  }
  return out;
}

bool contains(const std::vector<std::string>& list, std::string_view text) {
  return std::find(list.begin(), list.end(), text) != list.end();
}

std::string joined(const std::vector<std::string>& list) {
  std::string out;
  for (const auto& s : list) out += s + "\n";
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
          "[gui_editor_panels][highlight][TV-SCN-012][REQ-GUI-037]") {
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

TEST_CASE("An error without a setting shows its own explanation", "[gui_editor_panels][highlight]") {
  ed::EditorService editor(editor_config());
  std::int64_t wall = 0;
  open_settled(editor, scenario_file("scn_arc_single"), wall);
  const EditorView view = make_view(editor, GuiState::EDIT);
  // The finding of a check that stopped with this exception.
  const auto shown = [&](std::string_view lead, const std::function<void()>& fail) {
    cfg::Message m;
    try {
      fail();
    } catch (...) {
      const auto stop = sim::core::stop_of_current_exception(-1);
      m.severity = "E-CFG";
      m.rule = stop.rule;
      m.path = "-";
      m.text = sim::core::stop_finding_text(lead, stop);
    }
    INFO(m.text);
    REQUIRE(m.text.starts_with(lead));
    const auto sentence = finding_text(m, view, sim::gui::Strings{});
    CHECK(plain(sentence, m));
    CHECK(sentence.find(" E-") == sentence.npos);
    return sentence;
  };
  CHECK(shown("The scenario check stopped:", [] { throw sim::geo::DomainError(sim::geo::kRuleRMin); }) ==
        "The scenario check stopped: range must be at least 1 m and cannot be NaN.");
  CHECK(shown("The scenario check stopped:", [] {
          sim::core::abort_run(sim::core::ErrorClass::RES, -1, "INTERNAL", "TargetId {} given twice", 7);
        }) == "The scenario check stopped: TargetId 7 given twice.");
  // Failures without a recorded reason: a rule without a condition, no memory and an exception of another type.
  CHECK(shown("The scenario check stopped:", [] { throw sim::geo::DomainError("GEO_NEW_RULE"); }) ==
        "The scenario check stopped because a numerical calculation failed.");
  CHECK(shown("The input check stopped:", [] { throw std::bad_alloc(); }) ==
        "The input check stopped because the memory was not sufficient.");
  CHECK(shown("The input check stopped:", [] { throw 1; }) == "The input check stopped because of an internal error.");
}

TEST_CASE("The warning about the load gives its peak in percent and its time in seconds",
          "[gui_editor_panels][highlight]") {
  const WorldScenarioStage stage(schema(), std::string(kVersion));
  const auto found = page_findings("high_load", read_text(scenario_file("scn_overload_demo")),
                                   [&](ed::EditorConfig& c) { c.scenario_stage = &stage; });
  INFO(joined(found));
  const auto load = std::find_if(found.begin(), found.end(), [](const auto& s) { return s.find("utilization") != s.npos; });
  REQUIRE(load != found.end());
  CHECK(load->starts_with("The estimated requested utilization reaches 1"));
  CHECK(load->ends_with(" s. The estimate counts search and the tracking jobs of the static revisit table of each track "
                        "class, whatever the selected policy requests. At 100 %, these jobs would occupy one antenna "
                        "continuously."));
  CHECK(load->find(" us") == load->npos);
}

TEST_CASE("Setup explains the order required by each X25 list", "[gui_editor_panels][highlight]") {
  ed::EditorService editor(editor_config());
  std::int64_t wall = 0;
  open_settled(editor, scenario_file("scn_arc_single"), wall);
  const EditorView view = make_view(editor, GuiState::EDIT);
  const sim::gui::Strings strings;
  cfg::Message m;
  m.severity = "E-CFG";
  m.rule = "CFG_CROSS_KEY";
  m.path = "alg.edf.aircraft.band_edges_m";
  m.text = "X25: band_edges_m starts at 0.0 and increases";
  CHECK(finding_text(m, view, strings) ==
        "The first range band must start at zero. The other lower edges must increase.");
  m.text = "X25: values are in ascending order";
  m.path = "evaluation.rt.quantiles";
  CHECK(finding_text(m, view, strings) ==
        "Lateness quantiles: the values must be in ascending order. Equal values are allowed.");
  m.path = "evaluation.survival.report_times_s";
  CHECK(finding_text(m, view, strings) ==
        "Survival report times: the values must be in ascending order. Equal values are allowed.");
}

TEST_CASE("A finding about a policy or a combination of settings gives its reason", "[gui_editor_panels][highlight]") {
  const std::string base = read_text(scenario_file("scn_arc_single"));
  const auto no_scheduler = page_findings("policy_layer", base + "\n[policy]\nplugins = [\"ALG-DM-v1\"]\n");
  INFO(joined(no_scheduler));
  CHECK(contains(no_scheduler, "no plugin takes layer L1. Add one L1 owner, for example ALG-EDF-v1."));

  // The rule of a policy itself: one error and one warning.
  using sim::plugin::detail::Registration;
  static const Registration* const edf = [] {
    for (const Registration* r : test_plugins())
      if (r->alg_id == "ALG-EDF-v1") return r;
    return static_cast<const Registration*>(nullptr);
  }();
  REQUIRE(edf);
  static const Registration with_rule{edf->alg_id, edf->api, edf->factory, edf->requires_may_change_of,
                                      [](const sim::plugin::ParamSet&, const sim::plugin::ResolvedConfigView&) {
                                        return sim::plugin::PluginCheck{{"a_us must not exceed b_us"}, {"b_us is long"}};
                                      }};
  static const Registration* const table[] = {&with_rule};
  const auto rule = page_findings("policy_rule", base, [](ed::EditorConfig& c) { c.plugins = table; });
  INFO(joined(rule));
  CHECK(rule == std::vector<std::string>{"ALG-EDF-v1: b_us is long", "ALG-EDF-v1: a_us must not exceed b_us"});

  // The value lies inside the range of its field. Only the reason names the second setting.
  auto periods = base + "\n[radar]\nmin_set_interval_us = 200000\n";
  replace(periods, "period_us = [1_000_000]", "period_us = [150_000]");
  CHECK(page_findings("two_settings", periods) ==
        std::vector<std::string>{"Class Aircraft: Revisit period = [150000] has an invalid value: band period 0 = 150000 us "
                                 "is shorter than radar.min_set_interval_us = 200000 us."});
}

TEST_CASE("The reason for a setting has no reference to a chapter or an equation", "[gui_editor_panels][highlight]") {
  auto slow = read_text(scenario_file("scn_arc_single"));
  replace(slow, "arc.speed_mps = 280.0", "arc.speed_mps = 40.0");
  CHECK(page_findings("slow_arc", slow) ==
        std::vector<std::string>{"Target t1: Arc speed = 40.0 has an invalid value: speed below v_min = 50 m/s "
                                 "(target_model.aircraft.min_speed_mps)."});
  // The recorded reasons are inequalities of the symbols T_f, n_s and C_s.
  const auto base = read_text(scenario_file("scn_load_base"));
  auto uneven = base, short_frame = base;
  replace(uneven, "frame_us = 999_600", "frame_us = 1_000_000");
  CHECK(page_findings("uneven_frame", uneven) ==
        std::vector<std::string>{"Frame duration = 1000000 has an invalid value: it must be a multiple of the number of "
                                 "dwells per frame."});
  replace(short_frame, "frame_us = 999_600", "frame_us = 300_000");
  CHECK(page_findings("short_frame", short_frame) ==
        std::vector<std::string>{"Frame duration = 300000 has an invalid value: the time for each dwell of the frame must be "
                                 "longer than the shortest dwell and the beam switch time together."});
  auto negative = base;
  replace(negative, "count = 100", "count = -1");
  CHECK(page_findings("negative_count", negative) ==
        std::vector<std::string>{"Target group ac: Target count = -1 has an invalid value: value outside [0, 65535]."});
}

TEST_CASE("The input check explains that processing-time sampling has no effect", "[gui_editor_panels][highlight]") {
  const fs::path root = own_root("perf_probe_finding");
  const auto file = root / "scenarios" / "probe.toml";
  write_text(file, read_text(scenario_file("scn_arc_single")) + "\n[logging]\nperf_probe = \"FULL\"\n");
  ed::EditorService editor(config_at(root));
  std::int64_t wall = 0;
  open_settled(editor, file, wall);
  const EditorView view = make_view(editor, GuiState::EDIT);
  REQUIRE(view.result != nullptr);
  const auto& messages = view.result->messages;
  const auto probe = std::find_if(messages.begin(), messages.end(), [](const cfg::Message& m) {
    return m.path == "logging.perf_probe" && m.rule == "CFG_INACTIVE_KEY";
  });
  REQUIRE(probe != messages.end());
  CHECK(finding_text(*probe, view, sim::gui::Strings{}) == "Processing-time sampling has no effect in this version.");
}

TEST_CASE("The input check names the dwell lengths as the setup page does", "[gui_editor_panels][highlight]") {
  const fs::path root = own_root("dwell_rule_finding");
  const auto finding = [&](std::string_view name, std::string_view rule, std::string_view value) {
    std::string text = read_text(scenario_file("scn_arc_single"));
    replace(text, "[models]\n", "[models]\nMDL-RAD-DWELL-v1 = \"" + std::string(rule) + "\"\n");
    const auto file = root / "scenarios" / (std::string(name) + ".toml");
    write_text(file, text + "\n[radar]\n" + std::string(value) + "\n");
    ed::EditorService editor(config_at(root));
    std::int64_t wall = 0;
    open_settled(editor, file, wall);
    const EditorView view = make_view(editor, GuiState::EDIT);
    REQUIRE(view.result != nullptr);
    REQUIRE(view.result->messages.size() == 1);
    return finding_text(view.result->messages.front(), view, sim::gui::Strings{});
  };
  CHECK(finding("one_length", "BLAIR", "dwell_max_us = 3000") ==
        "Longest dwell is not used with one length for all dwells.");
  CHECK(finding("by_range", "BY-RANGE", "dwell_time_us = 2500") ==
        "The shortest dwell is longer than the longest dwell. Raise the longest dwell, or select one length for all "
        "dwells.");
}

#if defined(GUI_EDITOR_HAVE_SCENARIO)
TEST_CASE("A finding about a whole target or group names it and gives a plain reason", "[gui_editor_panels][highlight]") {
  static const WorldScenarioStage stage(schema(), std::string(kVersion));
  const auto with_stage = [](ed::EditorConfig& c) { c.scenario_stage = &stage; };
  auto arc = read_text(scenario_file("scn_arc_single"));
  replace(arc, "arc.slant_range_m = 90_000.0", "arc.slant_range_m = 400_000.0");
  auto found = page_findings("far_arc", arc, with_stage);
  INFO(joined(found));
  CHECK(found.size() == 4);
  CHECK(contains(found, "Target t1 (0) appears outside radar coverage: its range is outside the receiver's range window."));
  CHECK(contains(found, "Target t1 (0) was outside radar coverage at every check."));
  CHECK(contains(found, "Target t1 (0) gets no cue. It is never inside radar coverage within its cue range of 200,000 m."));
  // 400015.34 m and 285762.17 m in the record.
  CHECK(contains(found, "Target t1 (0): a turn away from the radar takes it to a slant range of 400,015 m, beyond the "
                        "maximum receiving range of 285,762 m."));

  // The scenario file holds the group ac, not its members.
  auto far = read_text(scenario_file("scn_load_base"));
  replace(far, "count = 100", "count = 1");
  replace(far, "slant_range_m = [20_000.0, 100_000.0]", "slant_range_m = [380_000.0, 390_000.0]");
  found = page_findings("far_group", far, with_stage);
  INFO(joined(found));
  CHECK(contains(found, "Target ac-0 (65536): member 0 of group ac was not accepted in 100 attempts."));

  auto lateral = read_text(scenario_file("scn_load_base"));
  replace(lateral, "MDL-TGT-AIRRAND-v1 = \"MARKOV-CT\"", "MDL-TGT-AIRRAND-v1 = \"SINGER-LAT\"");
  found = page_findings("group_input", lateral, with_stage);
  INFO(joined(found));
  CHECK(contains(found, "Target group ac: aircraft.singer.sigma_mps2 is required for maneuver = RANDOM with SINGER-LAT."));

  auto empty = read_text(scenario_file("scn_arc_single"));
  empty.erase(empty.find("[[target]]"));
  found = page_findings("no_target", empty, with_stage);
  INFO(joined(found));
  CHECK(contains(found, "the scenario declares no target and no target group"));
}

TEST_CASE("REQ-GUI-037 with stage S3: TV-SCN-012 #20 - #22 frame the target fields their messages name",
          "[gui_editor_panels][highlight][TV-SCN-012][REQ-GUI-037]") {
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
    const EditorView view = make_view(e, GuiState::EDIT);
    const std::vector<std::pair<std::string, std::string>> sentences{
        {"SCN_SPAWN_COVERAGE", " appears outside radar coverage: its range is outside the receiver's range window."},
        {"SCN_NEVER_COVERED", " was outside radar coverage at every check."},
        {"SCN_NOCUE", " gets no cue. It is never inside radar coverage within its cue range of 200,000 m."},
        {"SCN_TEMPLATE", ": turn 1: t_on_us = 90000000 is before the end 102419250 us of the previous turn."}};
    for (const cfg::Message& m : e.last_validation()->messages) {
      CHECK(m.target_id == 0);
      const auto want = std::find_if(sentences.begin(), sentences.end(), [&](const auto& s) { return s.first == m.rule; });
      REQUIRE(want != sentences.end());
      CHECK(finding_text(m, view, sim::gui::Strings{}) == "Target t1 (0)" + want->second);
    }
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
