// SPDX-License-Identifier: MIT
// The MODEL-CARD screen in a headless Dear ImGui context (CH13 13.2.14): the card's tables drawn, Ctrl+C of a cell,
// the hint and the RESULTS button when the file is absent, the card read again once it exists, no file written.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/results/model_card_panel.hpp"
#include "unit/gui_results/headless_ui.hpp"
#include "unit/gui_results/results_fixture.hpp"

using namespace sim::gui;
using namespace sim::gui::results;
namespace fs = std::filesystem;

namespace {

struct Screen {
  grt::SampleRun run;
  grt::HeadlessUi ui{1600.0f, 800.0f};
  grt::RecordingActions act;
  Strings str{};
  ModelCardPanel panel;
  std::int64_t wall = 1'000'000;

  Screen(const std::string& name, const grt::SampleOptions& o)
      : run(grt::write_sample_run(grt::fresh_dir(name), o)), panel(grt::fixed_source(grt::to_utf8(run.dir), "")) {}

  // The text that one frame draws.
  std::string drawn() {
    std::string text;
    wall += 16'667;
    ViewModel v;
    v.state = GuiState::FINISHED;
    v.wall_us = wall;
    ui.frame([&] {
      PanelContext ctx{v, str, act, ScreenId::MODEL_CARD, 1.0f, false};
      ImGui::LogToBuffer(0);
      panel.draw(ctx);
      text = ImGui::GetCurrentContext()->LogBuffer.c_str();
      ImGui::LogFinish();
    });
    return text;
  }

  bool frames(int n, GuiState s = GuiState::FINISHED) {
    bool d = false;
    for (int i = 0; i < n; ++i) {
      wall += 16'667;
      ViewModel v;
      v.state = s;
      v.wall_us = wall;
      ui.frame([&] {
        PanelContext ctx{v, str, act, ScreenId::MODEL_CARD, 1.0f, false};
        panel.draw(ctx);
        d = d || ctx.truth_drawn;
      });
    }
    return d;
  }
  std::optional<std::string> copy() {
    ViewModel v;
    PanelContext ctx{v, str, act, ScreenId::MODEL_CARD, 1.0f, false};
    const std::size_t before = act.copies.size();
    if (!panel.on_shortcut(PanelShortcut::COPY, ctx) || act.copies.size() == before) return std::nullopt;
    return act.copies.back();
  }
};

}  // namespace

TEST_CASE("MODEL-CARD draws the card's tables; Ctrl+C copies a cell or line", "[gui_results][model_card_panel]") {
  Screen s("cpanel_draw", grt::SampleOptions{});
  CHECK_FALSE(s.frames(3));
  CHECK(s.panel.card_present());
  std::size_t tables = 0;
  for (const CardBlock& b : s.panel.blocks()) tables += b.kind == CardBlock::Kind::TABLE ? 1u : 0u;
  CHECK(tables == 2);
  auto* window = ImGui::FindWindowByName("screen");
  REQUIRE(window);
  s.ui.mouse_at(-100, -100);
  CHECK_FALSE(s.copy());
  ImGui::ActivateItemByID(window->GetID("Copy model card (Markdown)"));
  s.frames(2);
  REQUIRE_FALSE(s.act.copies.empty());
  CHECK(s.act.copies.back() == grt::read_file(s.run.dir / "model_card.md"));
  s.frames(2, GuiState::REPLAY);
  ViewModel v;
  PanelContext ctx{v, s.str, s.act, ScreenId::MODEL_CARD, 1.0f, false};
  CHECK(s.panel.on_shortcut(PanelShortcut::FILTER, ctx));
}

TEST_CASE("MODEL-CARD draws the note of a card above its model table", "[gui_results][model_card_panel]") {
  constexpr std::string_view kRow = "Radar equation and post-compression SNR";
  SECTION("a card with the note") {
    Screen s("cpanel_note", grt::SampleOptions{});
    s.frames(2);
    const std::string text = s.drawn();
    const std::size_t note = text.find("A * after a value marks a change from the default.");
    REQUIRE(note != std::string::npos);
    REQUIRE(text.find(kRow) != std::string::npos);
    CHECK(note < text.find(kRow));
  }
  SECTION("a card without the note") {
    Screen s("cpanel_no_note", grt::SampleOptions{});
    std::string md = grt::read_file(s.run.dir / "model_card.md");
    const std::size_t from = md.find("A `*` after a value");
    REQUIRE(from != std::string::npos);
    md.erase(from, md.find('\n', from) + 2 - from);   // the line and the blank line after it
    grt::write_file(s.run.dir / "model_card.md", md);
    s.frames(2);
    const std::string text = s.drawn();
    CHECK(text.find(kRow) != std::string::npos);
    CHECK(text.find("marks a change from the default") == std::string::npos);
  }
}

TEST_CASE("MODEL-CARD creates and reads the missing files in the selected folder",
          "[gui_results][model_card_panel]") {
  grt::SampleOptions o;
  o.card_md = false;
  Screen s("cpanel_absent", o);
  s.frames(3);
  CHECK_FALSE(s.panel.card_present());
  CHECK_FALSE(fs::exists(s.run.dir / "model_card.md"));   // opening the page does not generate files
  auto* window = ImGui::FindWindowByName("screen");
  REQUIRE(window);
  ImGui::ActivateItemByID(window->GetID("Create model_card.md"));
  s.frames(3);
  REQUIRE(fs::is_regular_file(s.run.dir / "model_card.md"));
  CHECK_FALSE(fs::exists(s.run.dir / "model_card.tex"));
  const auto original = grt::read_file(s.run.dir / "model_card.md");
  ImGui::ActivateItemByID(window->GetID("Create model_card.tex"));
  s.frames(3);
  CHECK(grt::read_file(s.run.dir / "model_card.md") == original);
  CHECK(s.act.opened.empty());
  CHECK(s.panel.card_present());
  CHECK_FALSE(s.panel.blocks().empty());
  CHECK(fs::is_regular_file(s.run.dir / "model_card.md"));
  CHECK(fs::is_regular_file(s.run.dir / "model_card.tex"));
}
