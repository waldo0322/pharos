// SPDX-License-Identifier: MIT
// The MANIFEST screen in a headless Dear ImGui context (CH13 13.2.14): the tree and the validation tab draw, a search
// hit opens the tree to its node, copy value and copy path, Ctrl+C under the mouse, a missing or broken manifest, no
// TRUTH badge, and no file changed.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <optional>
#include <string>

#include "core/serial/json.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/results/manifest_panel.hpp"
#include "unit/gui_results/headless_ui.hpp"
#include "unit/gui_results/results_fixture.hpp"

using namespace sim::gui;
using namespace sim::gui::results;
namespace fs = std::filesystem;

namespace {

struct Screen {
  grt::SampleRun run;
  grt::HeadlessUi ui{1400.0f, 800.0f};
  grt::RecordingActions act;
  Strings str{};
  ManifestPanel panel;
  std::int64_t wall = 1'000'000;

  explicit Screen(const std::string& name)
      : run(grt::write_sample_run(grt::fresh_dir(name))), panel(grt::fixed_source(grt::to_utf8(run.dir), "")) {}

  bool frame(GuiState s = GuiState::FINISHED, bool truth = false) {
    wall += 16'667;
    ViewModel v;
    v.state = s;
    v.truth_shown = truth;
    v.wall_us = wall;
    bool drawn = false;
    ui.frame([&] {
      PanelContext ctx{v, str, act, ScreenId::MANIFEST, 1.0f, false};
      panel.draw(ctx);
      drawn = ctx.truth_drawn;
    });
    return drawn;
  }
  bool frames(int n, GuiState s = GuiState::FINISHED, bool truth = false) {
    bool d = false;
    for (int i = 0; i < n; ++i) d = frame(s, truth) || d;
    return d;
  }
  std::optional<std::string> copy() {
    ViewModel v;
    PanelContext ctx{v, str, act, ScreenId::MANIFEST, 1.0f, false};
    const std::size_t before = act.copies.size();
    if (!panel.on_shortcut(PanelShortcut::COPY, ctx) || act.copies.size() == before) return std::nullopt;
    return act.copies.back();
  }
};

std::size_t node_of(const JsonTree& t, std::string_view path) {
  for (std::size_t i = 0; i < t.nodes().size(); ++i) {
    if (t.nodes()[i].path == path) return i;
  }
  return t.nodes().size();
}

// The text of the page after the field at the path has been chosen.
std::string page_of(Screen& s, std::string_view path) {
  const auto n = node_of(s.panel.tree(), path);
  REQUIRE(n < s.panel.tree().nodes().size());
  s.panel.choose(n);
  s.frames(2);
  std::string text;
  s.ui.frame([&] {
    ViewModel view;
    view.state = GuiState::FINISHED;
    PanelContext ctx{view, s.str, s.act, ScreenId::MANIFEST};
    ImGui::LogToBuffer(0);
    s.panel.draw(ctx);
    text = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
  });
  return text;
}

std::string value_on(std::string_view page) {
  const auto at = page.find("Value   ");
  REQUIRE(at != page.npos);
  return std::string(page.substr(at + 8, page.find_first_of("\r\n", at) - at - 8));
}

}  // namespace

TEST_CASE("MANIFEST draws the tree and the validation table; no truth element", "[gui_results][manifest_panel]") {
  Screen s("mpanel_draw");
  const std::string before = grt::read_file(s.run.dir / "manifest.json");
  CHECK_FALSE(s.frames(3));
  CHECK_FALSE(s.frames(2, GuiState::REPLAY, true));
  CHECK(s.panel.tree().nodes().size() > 300);
  CHECK(s.panel.messages().size() == 2);
  s.panel.show_validation(true);
  CHECK_FALSE(s.frames(3, GuiState::COMPARE, true));
  s.frames(2);
  s.panel.show_validation(false);
  s.frames(2);
  CHECK(grt::read_file(s.run.dir / "manifest.json") == before);   // the screen changes no file (13.2.14)
  CHECK(s.act.events.empty());
}

TEST_CASE("The findings of a rejected run read without rules and chapter numbers; details and copy keep the record",
          "[gui_results][manifest_panel]") {
  // The lines of the input check for scn_arc_single: an arc speed of 40 m/s, and a slant range of 400 km.
  const struct {
    const char *severity, *code, *rule, *key, *message, *sentence;
  } findings[]{
      {"ERROR", "E-CFG", "CFG_CROSS_KEY", "target[t1].arc.speed_mps",
       "E-CFG CFG_CROSS_KEY --set#1 target[t1].arc.speed_mps = 40.0: X10: speed below v_min = 50 m/s "
       "(target_model.aircraft.min_speed_mps, CH05 5.2.3)",
       "speed below v_min = 50 m/s (target_model.aircraft.min_speed_mps)"},
      {"ERROR", "E-CFG", "SCN_NEVER_COVERED", "target[t1]",
       "E-CFG SCN_NEVER_COVERED target[t1]#0@0 target[t1] = -: the target is never inside the coverage on its check grid "
       "(CH10 10.2.3)",
       "Target t1 (0) was outside radar coverage at every check."},
      {"WARNING", "W-NOCUE", "SCN_NOCUE", "target[t1]",
       "W-NOCUE SCN_NOCUE target[t1]#0@0 target[t1] = -: the target is never inside the coverage within cue_range_m = "
       "2e+05 m; it gets no cue (CH05 EQ-05-060)",
       "Target t1 (0) gets no cue. It is never inside radar coverage within its cue range of 200,000 m."},
      {"ERROR", "E-CFG", "SCN_SPAWN_COVERAGE", "target[t1]",
       "E-CFG SCN_SPAWN_COVERAGE target[t1]#0@0 target[t1] = -: the target is outside the coverage at spawn (RANGE_WINDOW)",
       "Target t1 (0) appears outside radar coverage: its range is outside the receiver's range window."},
      {"ERROR", "E-CFG", "CFG_ENUM", "logging.level",
       "E-CFG CFG_ENUM --set#2 logging.level = \"event: \\\"full\\\"\": value is not in the enumeration",
       "value is not in the enumeration"},
      {"WARNING", "W-HIGHLOAD", "SCN_HIGHLOAD", "-",
       "W-HIGHLOAD SCN_HIGHLOAD scenarios/scn_overload_demo.toml:1:1 - = -: the nominal utilization estimate reaches "
       "1.2022492598413943 at 9950000 us (CH10 EQ-10-019)",
       "The estimated requested utilization reaches 120.22 % at 9.950 s. The estimate counts search and the tracking "
       "jobs of the static revisit table of each track class, whatever the selected policy requests. At 100 %, these jobs "
       "would occupy one antenna continuously."},
  };
  Screen s("mpanel_rejected");
  using sim::serial::Value;
  auto manifest = sim::serial::parse_json(s.run.manifest);
  REQUIRE(manifest.ok);
  Value list = Value::array();
  for (const auto& f : findings) {
    Value entry = Value::object();
    entry.set("severity", Value::string(f.severity));
    entry.set("code", Value::string(f.code));
    entry.set("rule", Value::string(f.rule));
    entry.set("key", Value::string(f.key));
    entry.set("message", Value::string(f.message));
    list.push_back(std::move(entry));
  }
  manifest.value.set("validation", std::move(list));
  std::string bytes;
  REQUIRE(sim::serial::write_json(manifest.value, bytes).ok());
  grt::write_file(s.run.dir / "manifest.json", bytes);
  s.panel.show_validation(true);
  s.frames(3);
  const auto text = [&] {
    std::string all;
    s.ui.frame([&] {
      ViewModel v;
      v.state = GuiState::FINISHED;
      PanelContext ctx{v, s.str, s.act, ScreenId::MANIFEST};
      ImGui::LogToBuffer(0);
      s.panel.draw(ctx);
      all = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return all;
  };
  const auto internal = [&](const std::string& page) {
    std::string found;
    for (const char* part : {"CH05", "CH10", "EQ-", "X10:", "RANGE_WINDOW", "2e+05"})
      if (page.find(part) != page.npos) found += std::string(part) + " ";
    for (const auto& f : findings)
      if (page.find(f.rule) != page.npos) found += std::string(f.rule) + " ";
    return found;
  };
  const auto page = text();
  INFO(page);
  for (const auto& f : findings) CHECK(page.find(f.sentence) != page.npos);
  CHECK(internal(page).empty());
  // The reason starts after the value, whose text can hold ": " itself.
  CHECK(page.find("\": value is not in the enumeration") == page.npos);

  // The first row of the list, in the order of the rules.
  const auto messages = grt::child_window_pos("##messages");
  REQUIRE(messages);
  s.ui.mouse_at(messages->x + 30, messages->y + 30);
  s.frame();
  s.ui.mouse_button(true);
  s.frame();
  s.ui.mouse_button(false);
  s.frames(2);
  s.ui.mouse_at(-100, -100);
  const auto closed = text();
  INFO(closed);
  const auto details = closed.find("Copy finding");
  REQUIRE(details != closed.npos);
  CHECK(closed.find(findings[0].sentence, details) != closed.npos);
  CHECK(internal(closed).empty());
  CHECK(s.copy() == findings[0].message);
  ImGuiWindow* child = nullptr;
  for (ImGuiWindow* w : GImGui->Windows)
    if (w->Active && std::strstr(w->Name, "##finding_details")) child = w;
  REQUIRE(child);
  ImGui::ActivateItemByID(child->GetID("Exact values"));
  s.frames(2);
  const auto open = text();
  INFO(open);
  CHECK(open.find(std::string("Rule   E-CFG · CFG_CROSS_KEY")) != open.npos);
  CHECK(open.find(std::string("Recorded message   ") + findings[0].message) != open.npos);
}

TEST_CASE("Findings of one rule on different inputs share a heading that names their kind",
          "[gui_results][manifest_panel]") {
  const struct {
    const char *code, *rule, *key, *message;
  } findings[]{
      {"E-CFG", "CFG_CROSS_KEY", "target[t1].arc.speed_mps",
       "E-CFG CFG_CROSS_KEY --set#1 target[t1].arc.speed_mps = 40.0: X10: speed below v_min = 50 m/s "
       "(target_model.aircraft.min_speed_mps, CH05 5.2.3)"},
      {"E-CFG", "CFG_CROSS_KEY", "evaluation.rt.quantiles",
       "E-CFG CFG_CROSS_KEY --set#2 evaluation.rt.quantiles = [0.9, 0.5]: X25: values are in ascending order"},
      {"W-SPAWNOUT", "SCN_SPAWN_COVERAGE", "target[t1]",
       "W-SPAWNOUT SCN_SPAWN_COVERAGE target[t1]#0@0 target[t1] = -: the target is outside the coverage at spawn (RANGE_WINDOW)"},
      {"E-CFG", "SCN_SPAWN_COVERAGE", "target[t2]",
       "E-CFG SCN_SPAWN_COVERAGE target[t2]#1@0 target[t2] = -: the target is outside the coverage at spawn (RANGE_WINDOW)"},
      {"W-NOCUE", "SCN_NOCUE", "target[t1]", "W-NOCUE SCN_NOCUE target[t1]#0@0 target[t1] = -: no cue"},
      {"W-NOCUE", "SCN_NOCUE", "target[t2]", "W-NOCUE SCN_NOCUE target[t2]#1@0 target[t2] = -: no cue"},
      {"W-MINSEP", "SCN_MINSEP", "target[t1]", "W-MINSEP SCN_MINSEP target[t1]#0@0 target[t1] = -: with target id 1"},
      {"W-MINSEP", "SCN_MINSEP", "target[t2]", "W-MINSEP SCN_MINSEP target[t2]#1@0 target[t2] = -: with target id 2"}};
  Screen s("mpanel_group");
  using sim::serial::Value;
  auto manifest = sim::serial::parse_json(s.run.manifest);
  REQUIRE(manifest.ok);
  Value list = Value::array();
  for (const auto& [code, rule, key, message] : findings) {
    Value entry = Value::object();
    entry.set("severity", Value::string(code[0] == 'E' ? "ERROR" : "WARNING"));
    entry.set("code", Value::string(code));
    entry.set("rule", Value::string(rule));
    entry.set("key", Value::string(key));
    entry.set("message", Value::string(message));
    list.push_back(std::move(entry));
  }
  manifest.value.set("validation", std::move(list));
  std::string bytes;
  REQUIRE(sim::serial::write_json(manifest.value, bytes).ok());
  grt::write_file(s.run.dir / "manifest.json", bytes);
  s.panel.show_validation(true);
  s.frames(3);
  std::string page;
  s.ui.frame([&] {
    ViewModel v;
    v.state = GuiState::FINISHED;
    PanelContext ctx{v, s.str, s.act, ScreenId::MANIFEST};
    ImGui::LogToBuffer(0);
    s.panel.draw(ctx);
    page = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
  });
  INFO(page);
  CHECK(page.find("| Error | > Input errors (2)") != page.npos);
  CHECK(page.find("| Error | > Input errors and warnings (2)") != page.npos);
  CHECK(page.find("| Warning | > Input warnings (2)") != page.npos);
  CHECK(page.find("| Warning | > Targets closer than the minimum separation (2)") != page.npos);
  CHECK(page.find(" check (2)") == page.npos);
}

TEST_CASE("MANIFEST search, choose, copy value and copy path", "[gui_results][manifest_panel]") {
  Screen s("mpanel_search");
  s.frames(2);
  s.panel.show_validation(false);
  s.frames(2);
  s.panel.set_query("result_hash");
  s.frames(2);
  const std::span<const std::size_t> hits = s.panel.hits();
  REQUIRE(hits.size() >= 2);   // results.result_hash, results.result_hash16
  const std::size_t node = node_of(s.panel.tree(), "results.result_hash");
  s.panel.choose(node);
  s.panel.set_query("");
  s.frames(3);
  CHECK(s.panel.chosen() == node);
  s.ui.mouse_at(-50.0f, -50.0f);
  s.frames(1);
  CHECK(s.copy() == s.run.result_hash);                     // the chosen node's value
  CHECK(s.panel.tree().copy_path(node) == "results.result_hash");
  s.ui.mouse_at(40, 180);
  s.frame();
  CHECK(s.copy() == s.run.result_hash);
}

TEST_CASE("MANIFEST of a folder without a readable manifest shows the note", "[gui_results][manifest_panel]") {
  Screen s("mpanel_missing");
  fs::remove(s.run.dir / "manifest.json");
  s.frames(2);
  CHECK(s.panel.tree().empty());
  grt::write_file(s.run.dir / "manifest.json", "{\"a\": ");
  s.wall += 2 * FolderWatch::kCheckPeriodUs;
  s.frames(2);
  CHECK(s.panel.tree().empty());
  CHECK(s.panel.messages().empty());
  grt::write_file(s.run.dir / "manifest.json", s.run.manifest);
  s.wall += 2 * FolderWatch::kCheckPeriodUs;
  s.frames(2);
  CHECK_FALSE(s.panel.tree().empty());
  ViewModel v;
  PanelContext ctx{v, s.str, s.act, ScreenId::MANIFEST, 1.0f, false};
  CHECK(s.panel.on_shortcut(PanelShortcut::FILTER, ctx));
  CHECK_FALSE(s.panel.on_shortcut(PanelShortcut::FIT, ctx));
}

TEST_CASE("Files displays inventory and README definitions for the selected CSV", "[gui_results][manifest_panel]") {
  Screen s("manifest_inventory");
  s.panel.in_files = true;
  s.frames(2);
  s.panel.select_file("summary.csv");
  s.frames(2);
  auto* window = ImGui::FindWindowByName("screen");
  REQUIRE(window);
  ImGui::ActivateItemByID(window->GetID("Columns"));
  s.frames(2);
  std::string text;
  s.ui.frame([&] {
    ViewModel v;
    v.state = GuiState::EMPTY;
    PanelContext ctx{v, s.str, s.act, ScreenId::MANIFEST};
    ctx.read_only_report = true;
    ImGui::LogToBuffer();
    s.panel.draw(ctx);
    text = ImGui::GetCurrentContext()->LogBuffer.c_str();
    ImGui::LogFinish();
  });
  CHECK(text.find("Copy folder path") != text.npos);
  CHECK(text.find("One row per metric or count for a run and group.") != text.npos);
  CHECK(text.find("metric-specific") != text.npos);
  CHECK(text.find("Numerator total for RATIO") != text.npos);
  CHECK(text.find("Run-level observation on a defined MEAN row.") != text.npos);
}

TEST_CASE("Recorded inputs show the disappearance probability without a unit", "[gui_results][manifest_panel]") {
  Screen s("mpanel_probability");
  grt::write_file(s.run.dir / "manifest.json", R"({"config":{"resolved":{"track_mgmt":{"exist":{"lambda_per_s":5e-04}}}}})");
  s.frames(2);
  const std::string text = page_of(s, "config.resolved.track_mgmt.exist.lambda_per_s");
  CHECK(text.find("Probability of disappearance in one second") != text.npos);
  CHECK(text.find("0.0005") != text.npos);
  CHECK(text.find("0.0005 s") == text.npos);
}

TEST_CASE("The complete run record shows the settings of a model exactly and with their unit", "[gui_results][manifest_panel]") {
  Screen s("mpanel_model_params");
  grt::write_file(s.run.dir / "manifest.json",
                  R"({"models":[{"id":"MDL-RAD-DWELL-v1","params":{"alg.edf.aircraft.period_us":["1000400"],)"
                  R"("radar.dwell_margin_m":5000.0,"radar.dwell_max_us":"1500"}}]})");
  s.frames(2);
  CHECK(value_on(page_of(s, R"(models[0].params["radar.dwell_max_us"])")) == "0.0015 s");
  CHECK(value_on(page_of(s, R"(models[0].params["radar.dwell_margin_m"])")) == "5000 m");
  CHECK(value_on(page_of(s, R"(models[0].params["alg.edf.aircraft.period_us"][0])")) == "1.0004 s");
}

TEST_CASE("Recorded inputs name the dwell length rule and show its lengths exactly", "[gui_results][manifest_panel]") {
  Screen s("mpanel_dwell");
  const auto shown = [&](const std::string& rule, std::string_view field) {
    grt::write_file(s.run.dir / "manifest.json",
                    R"({"config":{"resolved":{"radar":{"dwell_time_us":"1000","dwell_step_us":"500","dwell_max_us":"2000",)"
                    R"("dwell_margin_m":5000.0},"models":{"MDL-RAD-DWELL-v1":")" + rule + R"("}}}})");
    s.wall += 10'000'000;  // the panel looks for a changed file from time to time
    s.frames(2);
    const std::string text = page_of(s, field);
    INFO(text);
    if (field.find("MDL-RAD-DWELL-v1") != field.npos) {
      CHECK(text.find("Dwell length rule") != text.npos);
      CHECK(text.find("MDL-RAD-DWELL-v1") == text.npos);
    }
    return value_on(text);
  };
  CHECK(shown("BY-RANGE", R"(config.resolved.models["MDL-RAD-DWELL-v1"])") == "Dwell length by range");
  CHECK(shown("BY-RANGE", "config.resolved.radar.dwell_time_us") == "0.001 s");
  CHECK(shown("BY-RANGE", "config.resolved.radar.dwell_step_us") == "0.0005 s");
  CHECK(shown("BY-RANGE", "config.resolved.radar.dwell_max_us") == "0.002 s");
  CHECK(shown("BY-RANGE", "config.resolved.radar.dwell_margin_m") == "5000 m");
  CHECK(shown("BLAIR", R"(config.resolved.models["MDL-RAD-DWELL-v1"])") == "One length for all dwells");
}

TEST_CASE("A finding about an unused setting names the setting and the choice by their screen names",
          "[gui_results][manifest_panel]") {
  Screen s("mpanel_unused");
  const auto page = [&](const std::string& key, const std::string& value, const std::string& choice) {
    grt::write_file(s.run.dir / "manifest.json",
                    R"({"validation":[{"severity":"WARNING","code":"W-CFGINACTIVE","rule":"CFG_INACTIVE_KEY","key":")" + key +
                    R"(","message":"W-CFGINACTIVE CFG_INACTIVE_KEY saved.toml:19:1 )" + key + " = " + value +
                    ": key is not used by variant " + choice + R"("}]})");
    s.wall += 10'000'000;  // the panel looks for a changed file from time to time
    s.panel.show_validation(true);
    s.frames(3);
    std::string text;
    s.ui.frame([&] {
      ViewModel view;
      view.state = GuiState::FINISHED;
      PanelContext ctx{view, s.str, s.act, ScreenId::MANIFEST};
      ImGui::LogToBuffer(0);
      s.panel.draw(ctx);
      text = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return text;
  };
  const auto margin = page("radar.dwell_margin_m", "5321.5", "BLAIR of MDL-RAD-DWELL-v1");
  INFO(margin);
  CHECK(margin.find("Range margin of a dwell is not used with one length for all dwells.") != margin.npos);
  CHECK(margin.find("BLAIR") == margin.npos);
  CHECK(margin.find("MDL-") == margin.npos);
  const auto block = page("search.block_us", "100000", "SCHEDULED of MDL-RRM-SEARCH-v1");
  INFO(block);
  CHECK(block.find("Reservation duration is not used by Scheduled search.") != block.npos);
  CHECK(block.find("SCHEDULED") == block.npos);
  CHECK(block.find("MDL-") == block.npos);
}

TEST_CASE("Recorded inputs survive a damaged manifest as explicitly unverified resolved evidence", "[gui_results][manifest_panel]") {
  Screen s("mpanel_recovered");
  SECTION("Invalid JSON") { grt::write_file(s.run.dir / "manifest.json", "{broken"); }
  SECTION("Readable record missing the configuration") {
    grt::write_file(s.run.dir / "manifest.json", R"({"tool":{"name":"PHAROS"}})");
  }
  grt::write_file(s.run.dir / "config.resolved.toml", "[logging]\nlevel = \"L2\"\n");
  s.frames(2);
  const auto n = node_of(s.panel.tree(), "config.resolved.logging.level");
  REQUIRE(n < s.panel.tree().nodes().size());
  CHECK(s.panel.tree().copy_value(n) == "L2");
  s.panel.choose(n);
  s.frames(2);
  CHECK(s.copy() == "L2");
}


TEST_CASE("The folder guide reads its file and the configuration link opens canonical recorded inputs",
          "[gui_results][manifest_panel][files]") {
  Screen screen("selected_folder_artifact");
  grt::write_file(screen.run.dir / "README.txt", "This folder records the reference flight.");
  grt::write_file(screen.run.dir / "config.resolved.toml", "[logging]\nlevel = \"L3\"\n");
  screen.panel.in_files = true;
  screen.frames(2);
  auto* window = ImGui::FindWindowByName("screen");
  REQUIRE(window);
  auto activate = [&](const char* label) {
    ImGui::ActivateItemByID(window->GetID(label));
    screen.frames(2);
  };
  auto visible = [&] {
    std::string text;
    screen.ui.frame([&] {
      ViewModel view;
      PanelContext ctx{view, screen.str, screen.act, ScreenId::MANIFEST};
      ctx.read_only_report = true;
      ImGui::LogToBuffer(0);
      screen.panel.draw(ctx);
      text = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return text;
  };

  screen.panel.select_file("README.txt");
  auto selected_file = screen.panel.bookmark();
  activate("Read folder guide");
  CHECK(visible().find("This folder records the reference flight.") != std::string::npos);
  activate("Back to folder contents");
  CHECK(visible().find("Read folder guide") != std::string::npos);

  screen.panel.select_file("config.resolved.toml");
  const auto config_file = screen.panel.bookmark();
  activate("Open recorded inputs");
  CHECK(screen.panel.page == FilePage::Record);
  CHECK(visible().find("Recorded inputs") != std::string::npos);
  CHECK(visible().find("Read-only · config.resolved.toml") == std::string::npos);
  config_file();
  CHECK(visible().find("Open recorded inputs") != std::string::npos);
  selected_file();
  CHECK(visible().find("Read folder guide") != std::string::npos);
}
