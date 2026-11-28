// SPDX-License-Identifier: MIT
// The RESOURCES screen drawn into a Dear ImGui / ImPlot context without a window: frames during and after the demo
// run, the TRUTH badge flag, the shortcuts, and Ctrl+C over a bin of the occupancy plot (an OCC read-out) and over a
// table cell (its exact copy string).
#include <functional>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <imgui.h>
#include <implot.h>

#include "gui/app/panel.hpp"
#include "gui/panels/resources/resources_panel.hpp"
#include "unit/gui_resources/scene.hpp"

namespace {

using namespace sim::gui;
using sim::Time;

struct Actions final : ShellActions {
  void raise(GuiEvent, const UserEventArgs&) override {}
  void set_speed(std::int64_t) override {}
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<sim::TrackId>, std::vector<std::int64_t>) override {}
  void open_screen(ScreenId) override {}
  void copy_text(std::string s) override { copies.push_back(std::move(s)); }
  std::vector<std::string> copies;
};

class Headless {
 public:
  Headless() {
    ctx_ = ImGui::CreateContext();
    plot_ = ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1400.0f, 1600.0f);
    io.DeltaTime = 1.0f / 60.0f;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    io.Fonts->AddFontDefault();
  }
  ~Headless() {
    ImPlot::DestroyContext(plot_);
    ImGui::DestroyContext(ctx_);
  }
  Headless(const Headless&) = delete;
  Headless& operator=(const Headless&) = delete;

  bool frame(Panel& p, const ViewModel& vm, const Strings& str, Actions& act, ImVec2 mouse,
             const std::function<void(PanelContext&)>& after = {}) {
    ImGui::GetIO().AddMousePosEvent(mouse.x, mouse.y);
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
    ImGui::Begin("RESOURCES", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove);
    PanelContext ctx{vm, str, act, ScreenId::RESOURCES, 1.0f, false};
    p.draw(ctx);
    if (after) after(ctx);
    ImGui::End();
    ImGui::Render();
    return ctx.truth_drawn;
  }

 private:
  ImGuiContext* ctx_;
  ImPlotContext* plot_;
};

}  // namespace

TEST_CASE("RESOURCES draws headless through a run, in English, with shortcuts and exact copy", "[panel]") {
  Headless hx;
  res_test::DemoRun run(res_test::DemoRun::Options{});
  const Strings en{};
  Actions act;
  std::unique_ptr<Panel> p = resources::make_resources_panel(nullptr, resources::MetricsWorker::Mode::INLINE);
  for (Time t = 100'000; t <= 6'000'000; t += 100'000) {
    run.advance(t);
    const ViewModel vm = run.scene.view(t);
    CHECK_FALSE(hx.frame(*p, vm, en, act, ImVec2(-1.0f, -1.0f)));
  }
  const ViewModel vm = run.scene.view(6'000'000);
  // Click a bin and a measured cell, then copy each after moving the pointer out of the panel.
  bool bin_copied = false;
  bool cell_copied = false;
  for (float y = 40.0f; y < 1600.0f && !(bin_copied && cell_copied); y += 7.0f) {
    for (float x = 80.0f; x < 1300.0f; x += 60.0f) {
      hx.frame(*p, vm, en, act, ImVec2(x, y));
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
      hx.frame(*p, vm, en, act, ImVec2(x, y));
      ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
      hx.frame(*p, vm, en, act, ImVec2(x, y));
      hx.frame(*p, vm, en, act, ImVec2(-1.f,-1.f), [&](PanelContext& ctx) {
        act.copies.clear();
        if (!p->on_shortcut(PanelShortcut::COPY, ctx)) return;
        REQUIRE(act.copies.size() == 1);
        if (act.copies[0].starts_with("j\tocc_track_us")) bin_copied = true;
        else if (!act.copies[0].empty()) cell_copied = true;
      });
      if (bin_copied && cell_copied) break;
    }
  }
  CHECK(bin_copied);
  CHECK(cell_copied);
  PanelContext ctx{vm, en, act, ScreenId::RESOURCES, 1.0f, false};
  CHECK(p->on_shortcut(PanelShortcut::FIT, ctx));
  CHECK(p->on_shortcut(PanelShortcut::FOLLOW, ctx));
  CHECK_FALSE(p->on_shortcut(PanelShortcut::FILTER, ctx));
  hx.frame(*p, vm, en, act, ImVec2(-1.0f, -1.0f));

  // FINISHED with summary.csv in the analyst view: rows of the 13.3.2 closed list are drawn, so the badge is due.
  run.advance(run.opt.t_end_us);
  const sim::eval::RtValues direct =
      sim::eval::rt_metrics(run.eval_jobs, run.eval_stops, run.eval_blocks, run.eval_clamps, run.eval_tracks,
                            run.params(), run.opt.t_end_us);
  const resources::SummaryParse sp = resources::parse_summary_csv(res_test::summary_csv(direct, run.quantiles));
  REQUIRE(sp.table);
  const resources::SummaryTable table = *sp.table;
  std::unique_ptr<Panel> fin = resources::make_resources_panel(
      [&table](const ViewModel& v) { return v.state == GuiState::FINISHED ? &table : nullptr; },
      resources::MetricsWorker::Mode::INLINE);
  ViewModel end = run.scene.view(run.opt.t_end_us, GuiState::FINALIZING);
  hx.frame(*fin, end, en, act, ImVec2(-1.0f, -1.0f));
  end.wall_us += 1'000'000;
  hx.frame(*fin, end, en, act, ImVec2(-1.0f, -1.0f));
  end.state = GuiState::FINISHED;
  end.wall_us += 1'000'000;
  CHECK_FALSE(hx.frame(*fin, end, en, act, ImVec2(-1.0f, -1.0f)));
  run.scene.truth_shown = true;
  ViewModel analyst = run.scene.view(run.opt.t_end_us, GuiState::FINISHED);
  analyst.wall_us = end.wall_us + 1'000'000;
  CHECK(hx.frame(*fin, analyst, en, act, ImVec2(-1.0f, -1.0f)));

  // No run: a muted line, nothing else.
  const ViewModel none;
  CHECK_FALSE(hx.frame(*p, none, en, act, ImVec2(-1.0f, -1.0f)));
}

TEST_CASE("Resource readouts distinguish recorded occupancy and requested load", "[panel]") {
  sim::gui::Strings strings;
  CHECK(std::string_view(strings.tr("panel.resources.occupancy.title")) == "Share of beam time");
  CHECK(std::string_view(strings.tr("panel.resources.unom.title")) == "Requested utilization");
  CHECK(std::string_view(strings.tr("panel.resources.row.search_declared_tip")).find("ρₛ") != std::string_view::npos);
  CHECK(std::string_view(strings.tr("panel.resources.note.detail_tip")).find("Recording level L3") != std::string_view::npos);
}
