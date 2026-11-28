// SPDX-License-Identifier: MIT
// The MANIFEST screen in a headless Dear ImGui context (CH13 13.2.14): the tree and the validation tab draw, a search
// hit opens the tree to its node, copy value and copy path, Ctrl+C under the mouse, a missing or broken manifest, no
// TRUTH badge, and no file changed.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <optional>
#include <string>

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
