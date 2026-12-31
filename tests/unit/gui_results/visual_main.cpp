// SPDX-License-Identifier: MIT
// Hidden-window visual check of RESULTS (CH13 13.2.12), MANIFEST and MODEL-CARD (13.2.14): the shell's pieces (a Win32
// window that is never shown, D3D11 host, built-in fonts, apply_style, PNG writer) draw each screen from a run folder,
// in the operator and the analyst view, in English, on each tab. Frames go to PNG files for a person to
// look at; the machine checks are: every frame drawn and written, the TRUTH flag as 13.3.2 asks per tab, the folder
// read, Ctrl+C after moving the pointer away copies the selected CSV cell, and the window never shown.
//
//   gui_results_visual <output folder> [--folder <run folder>]
//     without --folder the sample run of the unit tests is written under the output folder and shown;
//     with it, that run folder (for example a run of SCN-LOAD-BASE) is shown. Exit 0 pass, 4 fail.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "implot.h"
#include "imgui_internal.h"

#include "gui/app/d3d_host.hpp"
#include "gui/app/gui_fonts.hpp"
#include "gui/app/png_writer.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/window.hpp"
#include "gui/model/view_model.hpp"
#include "gui/panels/results/manifest_panel.hpp"
#include "gui/panels/results/model_card_panel.hpp"
#include "gui/panels/results/results_panel.hpp"
#include "unit/gui_results/headless_ui.hpp"
#include "unit/gui_results/results_fixture.hpp"
#ifdef PHAROS_RESULTS_RECORDING_CAPTURE
#include "unit/gui_results/workspace_capture.hpp"
#endif

namespace {

using namespace sim::gui;
using namespace sim::gui::results;

enum class Screen { RESULTS, MANIFEST, MODEL_CARD };

struct Frame {
  std::string name;
  Screen screen;
  ResultsTab tab = ResultsTab::SUMMARY;
  bool truth = false;
  GuiState state = GuiState::FINISHED;
  bool expect_truth = false;
  bool validation = false;    // MANIFEST: the validation tab
  bool choose = false;        // MANIFEST: choose config.hash (opens the tree down to it)
  bool hover = false;         // select the first aircraft ID and move away before copying
  bool absent_card = false;   // MODEL-CARD of a folder without model_card.md
};

struct Checks {
  int failures = 0;
  void operator()(bool ok, const std::string& what) {
    std::printf("  [%s] %s\n", ok ? "pass" : "FAIL", what.c_str());
    if (!ok) ++failures;
  }
};

}  // namespace

int wmain(int argc, wchar_t** argv) {
  Checks check;
  if (argc < 2) {
    std::fputs("usage: gui_results_visual <output folder> [--folder <run folder>]\n", stderr);
    return 2;
  }
  const std::filesystem::path out_dir(argv[1]);
  std::error_code ec;
  std::filesystem::create_directories(out_dir, ec);
  std::filesystem::path folder;
  if (argc >= 4 && std::wstring(argv[2]) == L"--folder") {
    folder = argv[3];
  } else {
    folder = out_dir / "sample_run";
    std::filesystem::remove_all(folder, ec);
    grt::SampleOptions o;
    o.n_targets = 40;
    grt::write_sample_run(folder, o);
  }
  const std::filesystem::path no_card = out_dir / "sample_run_no_card";
  const std::filesystem::path export_root = out_dir / "export_root";

  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  enable_per_monitor_dpi();
  MainWindow window;
  auto has = [&](std::wstring_view option) {
    return std::any_of(argv + 2, argv + argc, [=](const wchar_t* arg) { return option == arg; });
  };
  const bool compact = has(L"--compact");
  const auto theme = has(L"--light") ? Theme::LIGHT : Theme::DARK;
  const double font_scale = has(L"--200") ? 2.0 : has(L"--150") ? 1.5 : has(L"--large-text") ? 1.25 : 1.0;
  if (!window.create(L"gui_results_visual", compact ? 1280 : 1600, compact ? 760 : 900, false, true)) return 1;
  D3dHost host;
  if (!host.create(window.hwnd())) return 1;
  RECT rc{};
  GetClientRect(window.hwnd(), &rc);
  const auto width = static_cast<float>(rc.right - rc.left);
  const auto height = static_cast<float>(rc.bottom - rc.top);
  host.resize(static_cast<unsigned>(width), static_cast<unsigned>(height));

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImPlot::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  ImFont* font = build_screen_font(load_font_resource(kResBaseFont), load_font_resource(kResHangulFont));
  if (font == nullptr) return 1;
  io.FontDefault = font;
  const unsigned dpi = 96;
  apply_style(dpi, font_scale, theme);
  ImGui_ImplDX11_Init(host.device(), host.context());
  const float scale = static_cast<float>((dpi == 0 ? 96u : dpi) / 96.0);

  const std::string folder_u8 = grt::to_utf8(folder);
#ifdef PHAROS_RESULTS_RECORDING_CAPTURE
  const bool terminal = has(L"--terminal");
  if (has(L"--workspace") || terminal || has(L"--report")) {
    const auto expected = (terminal || has(L"--report")) && argc >= 7 ? grt::to_utf8(std::filesystem::path(argv[6])) : std::string{};
    const int status = grt::capture_workspace(window, host, out_dir, folder_u8, width, height, expected, terminal, theme, font_scale);
    ImGui_ImplDX11_Shutdown(); ImPlot::DestroyContext(); ImGui::DestroyContext();
    host.destroy(); window.destroy(); CoUninitialize();
    return status;
  }
  #endif
  // Only the standalone panel fixtures need a run without its Markdown card.
  std::filesystem::remove_all(no_card, ec);
  grt::SampleOptions card_options;
  card_options.card_md = false;
  grt::write_sample_run(no_card, card_options);
  ResultsPanel results(grt::fixed_source(folder_u8, grt::to_utf8(export_root)));
  ManifestPanel manifest(grt::fixed_source(folder_u8, ""));
  ModelCardPanel card(grt::fixed_source(folder_u8, ""));
  ModelCardPanel card_absent(grt::fixed_source(grt::to_utf8(no_card), ""));
  grt::RecordingActions actions;
  Strings strings{};
  Selection sel;

  const std::vector<Frame> frames{
      {"results_overview_en", Screen::RESULTS, ResultsTab::OVERVIEW, false},
      {"results_summary_operator_en", Screen::RESULTS, ResultsTab::SUMMARY, false},
      {"results_summary_analyst_en", Screen::RESULTS, ResultsTab::SUMMARY, true, GuiState::FINISHED, true},
      {"results_targets_operator_en", Screen::RESULTS, ResultsTab::TARGETS, false, GuiState::FINISHED,
       false, false, false, true},
      {"results_targets_analyst_en", Screen::RESULTS, ResultsTab::TARGETS, true},
      {"results_tracks_operator_en", Screen::RESULTS, ResultsTab::TRACKS, false},
      {"results_tracks_analyst_en", Screen::RESULTS, ResultsTab::TRACKS, true, GuiState::REPLAY, false},
      {"results_bands_operator_en", Screen::RESULTS, ResultsTab::BANDS, false},
      {"results_bands_analyst_en", Screen::RESULTS, ResultsTab::BANDS, true, GuiState::FINISHED, true},
      {"results_bands_analyst_replay_en", Screen::RESULTS, ResultsTab::BANDS, true, GuiState::REPLAY, true},
      {"manifest_tree_en", Screen::MANIFEST, ResultsTab::SUMMARY, false, GuiState::FINISHED, false, false,
       true},
      {"manifest_validation_en", Screen::MANIFEST, ResultsTab::SUMMARY, true, GuiState::REPLAY, false,
       true},
      {"model_card_en", Screen::MODEL_CARD, ResultsTab::SUMMARY, false},
      {"model_card_absent_en", Screen::MODEL_CARD, ResultsTab::SUMMARY, false, GuiState::FINISHED, false,
       false, false, false, true},
  };

  std::int64_t wall = 1'000'000;
  const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};
  std::printf("GUI_RESULTS_VISUAL %.0f x %.0f, scale %.2f, folder %s\n", width, height, scale, folder_u8.c_str());
  for (const Frame& f : frames) {
    if (f.screen == Screen::RESULTS) results.show_tab(f.tab);
    if (f.screen == Screen::MANIFEST) manifest.show_validation(f.validation);
    Panel* panel = f.screen == Screen::RESULTS     ? static_cast<Panel*>(&results)
                   : f.screen == Screen::MANIFEST ? static_cast<Panel*>(&manifest)
                   : f.absent_card                ? static_cast<Panel*>(&card_absent)
                                                  : static_cast<Panel*>(&card);
    const ScreenId id = f.screen == Screen::RESULTS    ? ScreenId::RESULTS
                        : f.screen == Screen::MANIFEST ? ScreenId::MANIFEST
                                                       : ScreenId::MODEL_CARD;
    const char* title_key = f.screen == Screen::RESULTS    ? "panel.results.title"
                            : f.screen == Screen::MANIFEST ? "panel.manifest.title"
                                                           : "panel.model_card.title";
    bool truth_drawn = false;
    std::string png_error = "not written";
    bool copied = false;
    std::optional<ImVec2> table_top;
    const int n_frames = f.hover ? 12 : 8;
    for (int frame = 0; frame < n_frames; ++frame) {
      if (f.choose && frame == 1) {   // the tree exists after the first frame read the folder
        for (std::size_t i = 0; i < manifest.tree().nodes().size(); ++i) {
          if (manifest.tree().nodes()[i].path == "config.hash") manifest.choose(i);
        }
      }
      window.pump();
      io.DisplaySize = ImVec2(width, height);
      io.DeltaTime = 1.0f / 60.0f;
      if (f.hover && frame >= 4 && frame <= 8 && table_top) {
        if (frame == 6) io.AddMouseButtonEvent(0, true);
        if (frame == 7) io.AddMouseButtonEvent(0, false);
        io.AddMousePosEvent(table_top->x + 30.0f * scale, table_top->y + 1.6f * ImGui::GetTextLineHeightWithSpacing());
      } else {
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
      }
      ImGui_ImplDX11_NewFrame();
      ImGui::NewFrame();
      wall += 16'667;
      ViewModel vm;
      vm.state = f.state;
      vm.source = f.state == GuiState::REPLAY ? ViewSource::REPLAY : ViewSource::LIVE;
      vm.truth_shown = f.truth;
      vm.wall_us = wall;
      vm.selection = &sel;
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
      ImGui::SetNextWindowSize(ImVec2(width, height));
      const std::string title = std::string(strings.tr(title_key)) + "###" + std::string(screen_info(id).token);
      ImGui::Begin(title.c_str(), nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse);
      PanelContext ctx{vm, strings, actions, id, scale, false};
      panel->draw(ctx);
      truth_drawn = ctx.truth_drawn;
      if (ctx.truth_drawn) {   // the shell's TRUTH badge (13.3.2)
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 ts = ImGui::CalcTextSize("TRUTH");
        const float pad = 4.0f * scale;
        const ImVec2 a(wp.x + width - ts.x - 3.0f * pad - ImGui::GetStyle().ScrollbarSize, wp.y + ImGui::GetFrameHeight() + pad);
        const ImVec2 b(a.x + ts.x + 2.0f * pad, a.y + ts.y + pad);
        dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_FrameBg));
        dl->AddRect(a, b, ImGui::GetColorU32(ImGuiCol_Text), 0.0f, 0, std::max(1.0f, scale));
        dl->AddText(ImVec2(a.x + pad, a.y + pad * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), "TRUTH");
      }
      if (f.hover && !f.absent_card && frame == n_frames - 1) {
        const std::size_t before = actions.copies.size();
        copied = panel->on_shortcut(PanelShortcut::COPY, ctx) && actions.copies.size() == before + 1;
      }
      ImGui::End();
      ImGui::Render();
      host.begin_frame(clear);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      if (frame == n_frames - 1) {
        std::vector<std::uint8_t> px;
        unsigned w = 0;
        unsigned h = 0;
        if (host.read_back(&px, &w, &h)) {
          png_error = write_png_bgra(
              utf8_from_wide((out_dir / (L"gui_results_" + std::filesystem::path(f.name).wstring() + L".png")).wstring()),
              px, w, h);
        }
      }
      host.present(0);
      if (frame < 4 && f.hover) {   // the target table's position, once the layout has settled
        ImGuiContext& g = *ImGui::GetCurrentContext();
        for (ImGuiWindow* w : g.Windows) {
          if ((w->Flags & ImGuiWindowFlags_ChildWindow) != 0 && std::strstr(w->Name, "##targets") != nullptr) {
            table_top = w->Pos;
          }
        }
      }
    }
    check(png_error.empty(), f.name + ": frame written " + png_error);
    check(truth_drawn == f.expect_truth, f.name + ": TRUTH flag " + (truth_drawn ? "set" : "not set"));
    if (f.hover && !f.absent_card) {
      const auto* table = results.model().targets();
      std::optional<std::int64_t> first_aircraft;
      if (table) for (std::size_t row = 0; row < table->rows(); ++row) {
        const auto target_id = cell_int(table->csv().at(row, "target_id"));
        if (target_id && (!first_aircraft || *target_id < *first_aircraft)) first_aircraft = target_id;
      }
      check(copied && first_aircraft && actions.copies.back() == std::to_string(*first_aircraft),
            f.name + ": Ctrl+C away from the selected target ID copied \"" +
                        (actions.copies.empty() ? std::string() : actions.copies.back()) + "\"");
    }
  }
  check(results.model().loaded() && results.model().notes().empty(), "RESULTS read the folder without notes");
  check(!manifest.tree().empty(), "MANIFEST read manifest.json");
  check(card.card_present() && !card_absent.card_present(), "MODEL-CARD with and without model_card.md");
  check(!window.visible(), "the window was never shown");

  ImGui_ImplDX11_Shutdown();
  ImPlot::DestroyContext();
  ImGui::DestroyContext();
  host.destroy();
  window.destroy();
  CoUninitialize();
  std::printf("RESULT %s\n", check.failures == 0 ? "PASS" : "FAIL");
  return check.failures == 0 ? 0 : 4;
}
