// SPDX-License-Identifier: MIT
// CH13 13.5.3 string tables (REQ-GUI-021, REQ-GUI-046), 13.2.0 screen IDs and visibility, 13.6.2 session file,
// EQ-13-020 time text, the 13.2.4 speed steps and the operator-view rules of 13.3.2 / 13.2.10.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <limits>
#include <set>
#include <string>
#include <utility>

#include "core/serial/toml_tree.hpp"
#include "gui/model/display_text.hpp"
#include "gui/model/screen_id.hpp"
#include "gui/model/session.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/truth_filter.hpp"

using namespace sim::gui;

TEST_CASE("string keys follow the parameter-key regex of 00 0.6.1a", "[gui_shell][strings][REQ-GUI-021]") {
  CHECK(is_string_key("menu.file.open"));
  CHECK(is_string_key("panel.b_scope.title"));
  CHECK(is_string_key("msg.cfg_range"));
  CHECK_FALSE(is_string_key("menu"));
  CHECK_FALSE(is_string_key("Menu.file"));
  CHECK_FALSE(is_string_key("menu..file"));
  CHECK_FALSE(is_string_key("menu.file."));
  CHECK_FALSE(is_string_key("menu.1file"));
  CHECK_FALSE(is_string_key("panel.B-SCOPE.title"));
  CHECK_FALSE(is_string_key(""));
}

TEST_CASE("embedded table: sorted, unique, valid keys and English text", "[gui_shell][strings][REQ-GUI-021]") {
  const auto rows = string_rows();
  REQUIRE(rows.size() > 100);
  for (std::size_t i = 0; i < rows.size(); ++i) {
    INFO(rows[i].key);
    CHECK(is_string_key(rows[i].key));
    CHECK(rows[i].en != nullptr);
    if (i > 0) CHECK(std::string_view(rows[i - 1].key) < std::string_view(rows[i].key));
  }
}

TEST_CASE("The three run scenes use their published English labels", "[gui_shell][strings]") {
  const Strings en{};
  const std::pair<std::string_view, std::string_view> wording[] = {
      {"scene.open_example", "Follow one target"},
      {"menu.file.open_scenario", "Open scenario..."},
      {"scene.missing", "Example file not found."},
      {"panel.scenario.title", "Scenario"},
      {"scene.policy", "Scheduling policy"},
      {"scene.seed", "Seed"},
      {"scene.index", "Run number"},
      {"scene.output", "Output destination"},
      {"panel.settings.title", "Experiment settings"},
      {"scene.reference", "Reference model"},
      {"runctl.button.start", "Start run"},
      {"scene.checking", "Checking inputs…"},
      {"scene.ready", "Ready to run"},
      {"scene.fix", "Fix the highlighted setting."},
      {"dialog.open_failed.title", "Could not open scenario"},
      {"scene.save", "Save your changes to start."},
      {"runctl.label.t_disp", "Simulation time"},
      {"runctl.label.speed", "Requested speed"},
      {"runctl.label.engine_speed", "Actual speed"},
      {"menu.run.pause", "Pause"},
      {"menu.run.resume", "Resume"},
      {"menu.run.stop", "Stop run..."},
      {"scene.ten", "Aim for 10 simulated seconds per real second."},
      {"scene.maximum", "Run without pacing delays."},
      {"scene.paused", "Paused"},
      {"panel.ppi.title", "Plan view (PPI)"},
      {"panel.gantt.title", "Beam timeline"},
      {"scene.estimated", "Estimated track"},
      {"scene.position", "Simulated target position"},
      {"panel.tracks.title", "Tracks"},
      {"panel.events.title", "Events"},
      {"panel.resources.title", "Resources"},
      {"scene.finalizing", "Finalizing run…"},
      {"dialog.stop.title", "Stop this run?"},
      {"scene.keep", "Keep running"},
      {"button.stop", "Stop run"},
      {"scene.stay", "Stay paused"},
      {"scene.completed", "Run completed"},
      {"scene.stopped", "Stopped by user"},
      {"runctl.label.run_folder", "Run folder"},
      {"panel.results.button.compare", "Compare with another run..."},
      {"scene.run_a", "Baseline A"},
      {"scene.run_b", "Candidate B"},
      {"compare.head.policy", "Policy"},
      {"compare.head.status", "Run status"},
      {"scene.seed_differ", "Seeds differ."},
      {"scene.different_builds", "Different builds"},
      {"scene.outside", "Settings outside the policy differ"},
      {"compare.summary.metric", "Metric"},
      {"compare.summary.group", "Group"},
      {"compare.summary.unit", "Unit"},
      {"compare.side.a", "A"},
      {"compare.side.b", "B"},
      {"compare.summary.delta", "Difference (B − A)"},
      {"compare.tab.targets", "Target pairs"},
      {"compare.tab.keys", "Input differences"},
      {"compare.keys.absent", "One side only"},
      {"compare.summary.note", "One run per side. Use a campaign for statistical inference (command line: pharos --campaign <file>)."},
      {"scene.trajectories", "The simulated trajectories differ. Targets cannot be paired."},
  };
  for (const auto& [key, label] : wording) {
    INFO(key);
    CHECK(std::string_view(en.tr(key)) == label);
  }
}

TEST_CASE("English labels and formatted status messages", "[gui_shell][strings][REQ-GUI-046]") {
  Strings s;
  CHECK(std::string_view(s.tr("menu.file.label")) == "File");
  CHECK(std::string_view(s.tr("status.truth_shown")) == "Analyst view");  // 13.3.2
  CHECK(std::string_view(s.tr("no.such_key")) == "no.such_key");
  CHECK(s.fmt("status.ignored", {{"event", "START"}, {"state", "EMPTY"}}) == "START ignored in EMPTY");
  CHECK(format_placeholders("a {x} b {y} {z}", {{"x", "1"}, {"y", "2"}}) == "a 1 b 2 {z}");
  CHECK(format_placeholders("{unclosed", {{"unclosed", "1"}}) == "{unclosed");
}

TEST_CASE("13.2.0: seventeen screen IDs with title keys panel.<id>.title", "[gui_shell][screens]") {
  std::set<std::string_view> tokens;
  const Strings en;
  for (const ScreenInfo& s : screen_table()) {
    INFO(s.token);
    CHECK(tokens.insert(s.token).second);
    CHECK(s.title_key == title_key_rule(s.token));
    CHECK(std::string_view(en.tr(s.title_key)) != s.title_key);
    CHECK(screen_from_token(s.token) == s.id);
    CHECK(&screen_info(s.id) == &s);
  }
  CHECK(tokens.size() == kScreenCount);
  CHECK(title_key_rule("B-SCOPE") == "panel.b_scope.title");
  CHECK(title_key_rule("RUN-CONTROL") == "panel.run_control.title");
}

TEST_CASE("13.2.0: visible states of every screen", "[gui_shell][screens]") {
  using S = GuiState;
  using I = ScreenId;
  CHECK_FALSE(visible_in(I::SCENARIO, S::EMPTY));
  CHECK(visible_in(I::SCENARIO, S::RUNNING));
  CHECK(visible_in(I::POLICY, S::REPLAY));
  for (int i = 0; i < kGuiStateCount; ++i) CHECK(visible_in(I::RUN_CONTROL, static_cast<S>(i)));
  for (I id : {I::PPI, I::B_SCOPE, I::C_SCOPE, I::GANTT, I::TRACKS, I::RESOURCES, I::TARGET_DETAIL}) {
    for (S s : {S::RUNNING, S::PAUSED, S::STEPPING, S::FINALIZING, S::FINISHED, S::ABORTED, S::REPLAY, S::COMPARE}) {
      CHECK(visible_in(id, s));
    }
    for (S s : {S::EMPTY, S::EDIT, S::READY, S::STARTING}) CHECK_FALSE(visible_in(id, s));
  }
  CHECK(visible_in(I::EVENTS, S::EDIT));
  CHECK(visible_in(I::EVENTS, S::READY));
  CHECK(visible_in(I::RESULTS, S::FINISHED));
  CHECK(visible_in(I::RESULTS, S::REPLAY));
  CHECK_FALSE(visible_in(I::RESULTS, S::COMPARE));
  CHECK(visible_in(I::COMPARE, S::COMPARE));
  CHECK_FALSE(visible_in(I::COMPARE, S::REPLAY));
  CHECK(visible_in(I::MANIFEST, S::COMPARE));
  CHECK(visible_in(I::MODEL_CARD, S::ABORTED));
  CHECK(visible_in(I::CAMPAIGN, S::EMPTY));
  CHECK_FALSE(visible_in(I::CAMPAIGN, S::RUNNING));
}

TEST_CASE("13.6.2 session file: defaults, round trip, per-key fall-back", "[gui_shell][session_file]") {
  const Session d;
  CHECK(d.theme == Theme::DARK);
  CHECK(d.font_scale == 1.0);
  CHECK(d.out_root == "out");
  CHECK(d.validate_debounce_us == 500000);
  CHECK(d.recent_files.empty());

  Session s;
  s.theme = Theme::LIGHT;
  s.start_paused = true;
  s.font_scale = 1.25;
  s.out_root = "D:/runs/\uD55C\uAE00 \uD3F4\uB354";
  s.validate_debounce_us = 0;
  s.recent_files = {"a.toml", "b \"quoted\".toml"};
  for (int i = 0; i < 19; ++i) add_recent_result(s, "result-" + std::to_string(i));
  add_recent_result(s,"result-8");
  REQUIRE(s.recent_results.size() == 16);
  CHECK(s.recent_results.front() == "result-8");
  const SessionLoad back = parse_session(write_session(s));
  CHECK(back.problems.empty());
  CHECK_FALSE(back.rewrite);
  CHECK(back.session == s);

  const SessionLoad legacy = parse_session("[session]\nlanguage = \"KO\"\ntheme = \"LIGHT\"\n");
  CHECK(legacy.problems.empty());
  CHECK_FALSE(legacy.rewrite);
  CHECK(legacy.session.theme == Theme::LIGHT);
  CHECK(write_session(legacy.session).find("language") == std::string::npos);

  const SessionLoad bad = parse_session(
      "[session]\nlanguage = \"DE\"\ntheme = \"DARK\"\nfont_scale = 5.0\nvalidate_debounce_us = 7\nextra = 1\n");
  CHECK(bad.session.font_scale == 2.0);
  CHECK(bad.session.validate_debounce_us == 7);
  CHECK(bad.problems.size() == 1);  // the unknown key
  CHECK(bad.rewrite);
  const SessionLoad junk = parse_session("this is not = = toml");
  CHECK(junk.session == Session{});
  CHECK(junk.rewrite);
  CHECK(junk.problems.size() == 1);
  CHECK(parse_session("[session]\nfont_scale = 2\n").session.font_scale == 1.0);  // an integer is not a real
}

TEST_CASE("recent files: newest first, no duplicates, at most 16", "[gui_shell][session_file]") {
  Session s;
  for (int i = 0; i < 20; ++i) add_recent_file(s, "f" + std::to_string(i) + ".toml");
  CHECK(s.recent_files.size() == kMaxRecentFiles);
  CHECK(s.recent_files.front() == "f19.toml");
  add_recent_file(s, "f10.toml");
  CHECK(s.recent_files.front() == "f10.toml");
  CHECK(std::count(s.recent_files.begin(), s.recent_files.end(), "f10.toml") == 1);
}

TEST_CASE("session file on disk: first run writes the defaults, a second load reads them back", "[gui_shell][session_file]") {
  // A fresh folder per run: a file indexer or sync client may still hold the files of an earlier run for a moment.
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const std::filesystem::path dir = std::filesystem::current_path() / ("gui_shell_test_session_" + std::to_string(stamp));
  std::error_code ec;
  const std::filesystem::path f = dir / "gui" / "session.toml";
  const SessionLoad first = load_session_file(f);
  CHECK_FALSE(first.found);
  CHECK(first.rewrite);
  CHECK(save_session_file(f, first.session).empty());
  const SessionLoad second = load_session_file(f);
  CHECK(second.found);
  CHECK_FALSE(second.rewrite);
  CHECK(second.session == first.session);
  CHECK_FALSE(std::filesystem::exists(dir / "gui" / "session.toml.tmp"));
  std::filesystem::remove_all(dir, ec);  // best effort
}

TEST_CASE("EQ-13-020 time text and the 13.2.4 speed list", "[gui_shell][display_text]") {
  CHECK(txt_s(0) == "0.000000");
  CHECK(txt_s(12'345'678) == "12.345678");
  CHECK(txt_s(-1) == "-0.000001");
  CHECK(txt_s(std::numeric_limits<std::int64_t>::min()) == "-9223372036854.775808");
  CHECK(txt_ms(250'000) == "250.000");
  CHECK(txt_ms(-1'500) == "-1.500");
  CHECK(run_tag(20261023, 7) == "s20261023-r00007");
  CHECK(run_tag(1, 123456) == "s1-r123456");
  CHECK(speed_factor_text(100) == "\xC3\x97" "0.1");
  CHECK(speed_factor_text(1000) == "\xC3\x97" "1");
  CHECK(speed_factor_text(1500) == "\xC3\x97" "1.5");
  CHECK(speed_factor_text(1'000'000) == "\xC3\x97" "1000");
  CHECK(speed_factor_text(0).empty());
  CHECK(speed_step_up(1000) == 2000);
  CHECK(speed_step_up(1'000'000) == 0);
  CHECK(speed_step_up(0) == 0);
  CHECK(speed_step_up(750) == 1000);
  CHECK(speed_step_down(1000) == 500);
  CHECK(speed_step_down(0) == 1'000'000);
  CHECK(speed_step_down(100) == 100);
  CHECK(speed_step_down(1500) == 1000);
}

TEST_CASE("operator view of 13.2.10: events rows", "[gui_shell][truth_filter][REQ-GUI-022]") {
  CHECK_FALSE(operator_view_event("TRUTH_SPAWN", "TARGET_SIM", "").visible);
  CHECK_FALSE(operator_view_event("TRUTH_END", "TARGET_SIM", "").visible);
  const EventRowView cue = operator_view_event("CUE", "TARGET_SIM", "");
  CHECK(cue.visible);
  CHECK(cue.blanked(kEvTarget));
  CHECK_FALSE(cue.blanked(kEvI1));
  CHECK_FALSE(cue.blanked(kEvF1));
  CHECK_FALSE(cue.blanked(kEvF3));
  CHECK(cue.blanked(kEvI2));
  CHECK(cue.blanked(kEvTag));
  CHECK_FALSE(operator_view_event("EVAL_FAIL", "EVALUATOR", "").visible);
  CHECK_FALSE(operator_view_event("WARNING", "SENSOR", "W-SAMEBIN").visible);
  const EventRowView mono = operator_view_event("WARNING", "SENSOR", "W-MONODOMAIN");
  CHECK(mono.visible);
  CHECK(mono.blanked(kEvTarget));
  CHECK_FALSE(mono.blanked(kEvI1));
  const EventRowView end = operator_view_event("SCENARIO_END", "ENGINE", "");
  CHECK(end.visible);
  CHECK(end.blanked(kEvI1));
  CHECK_FALSE(end.blanked(kEvI2));
  const EventRowView conf = operator_view_event("TRACK_CONFIRM", "TRACK_MGMT", "");
  CHECK(conf.visible);
  CHECK(conf.blank == 0);
}

TEST_CASE("operator view of 13.3.2: closed hide list", "[gui_shell][truth_filter][REQ-GUI-022]") {
  for (const char* t : {"N_TARGETS", "N_EVALUATED", "N_EXCLUDED", "N_MAN_UNDETECTED"}) CHECK(operator_view_hides_count(t));
  for (const char* t : {"N_TRACKS", "N_LOOKS", "N_CLAMP", "N_STOPS", "N_DECISIONS"}) CHECK_FALSE(operator_view_hides_count(t));
  for (const char* w : {"W-SAMEBIN", "W-UNCUED", "W-CUEOUTCOV", "W-EVLBWCLAMP", "W-NEESPD"}) {
    CHECK(operator_view_hides_warning_class(w));
  }
  CHECK_FALSE(operator_view_hides_warning_class("W-MONODOMAIN"));
  // The rt_metrics outputs of CH11 11.8: 27 - 31, 36 - 44, 69, 70, 76 - 79, 83 - 87.
  int shown = 0;
  for (int e = 1; e <= 120; ++e) shown += operator_view_shows_metric(e) ? 1 : 0;
  CHECK(shown == 5 + 9 + 2 + 4 + 5);
  CHECK_FALSE(operator_view_shows_metric(32));
  CHECK_FALSE(operator_view_shows_metric(45));
  CHECK(operator_view_shows_metric(76));
  CHECK(operator_view_shows_metric(87));
  CHECK_FALSE(operator_view_shows_metric(88));
  CHECK_FALSE(operator_view_shows_metric(89));
}

namespace {
sim::serial::TomlValue read_test_toml(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  REQUIRE(input.good());
  auto doc = sim::serial::parse_toml(std::string(std::istreambuf_iterator<char>(input), {}));
  REQUIRE(doc.ok());
  return doc.root;
}
}  // namespace

TEST_CASE("Every registry variant and enumerated input has readable GUI text", "[gui_shell][strings]") {
  namespace fs = std::filesystem;
  const auto root = fs::u8path(PHAROS_GUI_CATALOG_ROOT);
  for (const auto& row : string_rows()) {
    const std::string_view key(row.key), label(row.en);
    if (key.starts_with("variant.") && key.ends_with(".name")) {
      CAPTURE(key, label);
      if (key == "variant.v_cmle_lb.name")
        CHECK(label == "Lower-bound maximum-likelihood (ML) estimate");
      else if (key == "variant.v_cv_ct.name")
        CHECK(label == "Constant velocity and coordinated turn (CV, CT)");
      else if (key == "variant.v_cv_ca.name")
        CHECK(label == "Constant velocity and constant acceleration (CV, CA)");
      else if (key == "variant.v_cv_ct_ca.name")
        CHECK(label == "Constant velocity, coordinated turn and constant acceleration (CV, CT, CA)");
      else if (key == "variant.v_ipda.name")
        CHECK(label == "Integrated probabilistic data association (IPDA)");
      else if (key == "variant.v_ipda_pda.name")
        CHECK(label == "IPDA with probabilistic data association (PDA) updates");
      else if (key == "variant.v_w_minsep.name")
        CHECK(label == "Targets closer than the minimum separation");
      else if (key == "variant.v_f2b.name")
        CHECK(label == "Primary track deleted outside coverage");
      else
        CHECK(std::count_if(label.begin(), label.end(), [](unsigned char c) { return (c & 0xc0) != 0x80; }) <= 36);
    }
  }
  auto check = [](std::string_view code) {
    CAPTURE(code);
    const auto text = variant_text(code);
    CHECK(text.recognized);
    CHECK_FALSE(std::string_view(text.name).empty());
    CHECK(std::string_view(text.tooltip).ends_with("."));
  };
  auto check_type = [&](const sim::serial::TomlValue& field) {
    const auto* type = field.find("type");
    if (!type || !type->is_string()) return;
    const auto& s = type->as_string();
    auto start = s.find("enum{");
    if (start == s.npos) return;
    start += 5;
    const auto end = s.find('}', start);
    REQUIRE(end != s.npos);
    while (start < end) {
      const auto comma = std::min(s.find(',', start), end);
      auto code = std::string_view(s).substr(start, comma - start);
      code.remove_prefix(code.find_first_not_of(" "));
      code.remove_suffix(code.size() - code.find_last_not_of(" ") - 1);
      check(code);
      start = comma + 1;
    }
  };
  for (const auto& file : fs::directory_iterator(root / "registry")) {
    if (file.path().extension() != ".toml") continue;
    const auto doc = read_test_toml(file.path());
    for (const auto& entry : doc.find("entry")->as_array()) {
      if (const auto* variants = entry.find("variant")) {
        std::set<std::string> labels;
        for (const auto& variant : variants->as_array()) {
          const auto& code = variant.find("name")->as_string();
          check(code);
          CHECK(labels.insert(variant_text(code, entry.find("id")->as_string()).name).second);
        }
      }
      if (const auto* params = entry.find("param"))
        for (const auto& field : params->as_array()) check_type(field);
    }
  }
  for (const auto* file : {"events", "targets", "tracks", "looks"}) {
    const auto schema = read_test_toml(root / "schemas" / (std::string(file) + ".schema.toml"));
    for (const auto& column : schema.find("column")->as_array()) {
      const auto& type = column.find("type")->as_string();
      if (!type.starts_with("enum{")) continue;
      std::set<std::string> names;
      std::string_view values(type.data()+5, type.size()-6);
      while (!values.empty()) {
        const auto end = values.find(',');
        auto token = values.substr(0, end);
        token.remove_prefix(token.find_first_not_of(' '));
        const auto text = variant_text(token);
        if (text.recognized) { CAPTURE(file, token); CHECK(names.insert(text.name).second); }
        if (end == values.npos) break;
        values.remove_prefix(end+1);
      }
    }
  }
  const auto config = read_test_toml(root / "schemas/config.schema.toml");
  for (const auto& field : config.find("element")->as_array()) check_type(field);
  CHECK(std::string_view(variant_text("DWNA").name) == "Discrete white-noise acceleration");
  CHECK(std::string_view(variant_text("EXISTENCE").name) == "Existence probability");
  CHECK_FALSE(variant_text("UNRECOGNIZED-VARIANT").recognized);
}


TEST_CASE("Run guide reader tables follow the recorded column order and vocabulary", "[gui_shell][output-guide]") {
  namespace fs = std::filesystem;
  const auto root = fs::u8path(PHAROS_GUI_CATALOG_ROOT);
  struct Entry { std::string_view file, row, body; };
  constexpr Entry generated[] = {
#include "log/output_guide_data.inc"
  };
  for (const auto& file : fs::directory_iterator(root / "schemas")) {
    if (!file.path().filename().string().ends_with(".schema.toml")) continue;
    const auto schema = read_test_toml(file.path());
    const auto* columns = schema.find("column");
    const auto* meta = schema.find("meta");
    if (!columns || !meta || !meta->find("row")) continue;
    const auto& name = meta->find("file")->as_string();
    CAPTURE(name);
    const auto entry = std::find_if(std::begin(generated), std::end(generated),
        [&](const Entry& e) { return e.file == name; });
    REQUIRE(entry != std::end(generated));
    CHECK(entry->row == meta->find("row")->as_string());
    auto body = entry->body;
    for (const auto& field : columns->as_array()) {
      const auto end = body.find('\n');
      REQUIRE(end != body.npos);
      const auto line = body.substr(0, end);
      CHECK(line.starts_with("  " + field.find("name")->as_string() + " ["));
      CHECK(line.ends_with("] " + field.find("desc")->as_string()));
      body.remove_prefix(end + 1);
    }
    if (name == "events.csv") CHECK(entry->row.ends_with("The recording level determines which events are saved."));
  }
}
