// SPDX-License-Identifier: MIT
// Native Direct3D captures of the Compare panel and the application workspace.
// With a prefix alone, use the twin-run fixture. Optional pixel dimensions and the
// SCN-LOAD-BASE EDF/EDF+DM L2 folders exercise the recorded comparison workflows.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <math.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <functional>
#include <fstream>
#include <objbase.h>
#include <string>
#include <thread>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "implot.h"
#include <pharos/geo.hpp>

#include "compare_fixtures.hpp"
#include "core/utf8_path.hpp"
#include "gui/app/d3d_host.hpp"
#include "gui/app/gui_fonts.hpp"
#include "gui/app/png_writer.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/window.hpp"
#include "gui/model/engine_channels.hpp"
#include "gui/model/display_text.hpp"
#include "gui/display/number_text.hpp"
#include "gui/model/demo_services.hpp"
#include "gui/panels/compare/compare_service.hpp"
#include "gui/model/screen_id.hpp"
#include "gui/panels/compare/compare_panel.hpp"
#include "gui/panels/compare/compare_session.hpp"
#include "gui/replay/run_static_build.hpp"
#include "gui/wall_clock.hpp"
#include "twin_run.hpp"

using namespace sim::gui;
using namespace sim::gui::compare;
using sim::Time;

namespace {

// The capture shell runs without the engine launcher. Use the same receive-window
// function as live Run and engine-backed replay with the waveform saved in this folder.
std::optional<RunStatic> capture_run_static(const replay::RunFolder& folder, std::string* error) {
  const auto config = sim::serial::parse_toml(folder.config_toml);
  const auto scenario = sim::serial::parse_toml(folder.scenario_toml);
  if (!config.ok() || !scenario.ok()) {
    if (error) *error = "The recorded settings or scenario could not be read.";
    return std::nullopt;
  }
  auto run = replay::run_static_without_models(replay::run_identity(folder.manifest), config.root, scenario.root);
  if (run.radar.tau_e_us > 0 && run.radar.tau_e_us < run.t_d_us) {
    sim::geo::GeoConfig geometry{};
    geometry.td_s = run.t_d_us * 1e-6;
    const auto bounds = sim::geo::range_window_m(geometry, run.radar.tau_e_us * 1e-6);
    run.radar.r_min_m = bounds.first;
    run.radar.r_max_m = bounds.second;
  }
  return run;
}

std::filesystem::path capture_fixture(std::string_view name) {
  return replay_test::fresh_dir("compare_capture_" + std::to_string(GetCurrentProcessId()) + "_" + std::string(name));
}

class Harness {
 public:
  bool init(int width, int height) {
    if (!window_.create(L"PHAROS compare check", width, height, false, true)) return false;
    if (!host_.create(window_.hwnd())) return false;
    ImGui::CreateContext();
    ImPlot::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    font_ = build_screen_font(load_font_resource(kResBaseFont), load_font_resource(kResHangulFont));
    if (font_ == nullptr) return false;
    io.FontDefault = font_;
    // Acceptance sizes are physical client pixels at 100% text scale.
    dpi_ = 96;
    apply_style(dpi_, 1.0, Theme::DARK);
    ImGui_ImplWin32_Init(window_.hwnd());
    ImGui_ImplDX11_Init(host_.device(), host_.context());
    return true;
  }
  ~Harness() {
    if (ImGui::GetCurrentContext() != nullptr) {
      ImGui_ImplDX11_Shutdown();
      ImGui_ImplWin32_Shutdown();
      ImPlot::DestroyContext();
      ImGui::DestroyContext();
    }
  }
  HWND hwnd() const { return window_.hwnd(); }
  unsigned dpi() const { return dpi_; }
  std::optional<ImVec2> pointer;
  bool shown_ever() const noexcept { return shown_; }
  float scale() const noexcept { return static_cast<float>(dpi_ / 96.0); }

  // Draws n frames of body; writes the last one to path when path is not empty. Returns "" or the failure.
  std::string frames(int n, const std::function<void()>& body, const std::string& path) {
    for (int i = 0; i < n; ++i) {
      window_.pump();
      ImGui_ImplDX11_NewFrame();
      ImGui_ImplWin32_NewFrame();
      if (pointer) ImGui::GetIO().AddMousePosEvent(pointer->x, pointer->y);
      ImGui::NewFrame();
      body();
      ImGui::Render();
      const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};
      host_.begin_frame(clear);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      if (i == n - 1 && !path.empty()) {
        std::vector<std::uint8_t> px;
        unsigned w = 0, h = 0;
        if (!host_.read_back(&px, &w, &h)) return "back buffer read-back failed";
        const std::string err = write_png_bgra(path, px, w, h);
        if (!err.empty()) return err;
      }
      host_.present(0);
      shown_ = shown_ || window_.visible() || GetForegroundWindow() == window_.hwnd();
      Sleep(5);
    }
    return {};
  }

 private:
  MainWindow window_;
  D3dHost host_;
  ImFont* font_ = nullptr;
  unsigned dpi_ = 96;
  bool shown_ = false;
};

// Standalone panel captures use the production widgets and their viewpoint indicators.
bool compare_window(const Strings& str, ImVec2 size, float scale, ComparePanel& panel, CompareSession& s,
                    const ViewModel& vm, ShellActions& act, Theme theme) {
  const ScreenInfo& info = screen_info(ScreenId::COMPARE);
  const std::string name = std::string(str.tr(info.title_key)) + "###" + std::string(info.token);
  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(size);
  bool truth = false;
  if (ImGui::Begin(name.c_str(), nullptr,
                   ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse)) {
    PanelContext ctx{vm, str, act, ScreenId::COMPARE, scale, false, theme};
    panel.draw_pair(ctx, s);
    truth = ctx.truth_drawn;
  }
  ImGui::End();
  return truth;
}

class NullActions final : public ShellActions {
 public:
  void raise(GuiEvent, const UserEventArgs&) override {}
  void set_speed(std::int64_t) override {}
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<sim::TrackId> tracks, std::vector<std::int64_t> targets) override {
    selection.tracks = std::move(tracks);
    selection.targets = std::move(targets);
  }
  void open_screen(ScreenId) override {}
  void copy_text(std::string) override {}
  Selection selection;
};

int failures = 0;
void check(bool ok, const std::string& what) {
  std::printf("  [%s] %s\n", ok ? "pass" : "FAIL", what.c_str());
  if (!ok) ++failures;
}

// Drive the same chooser, shell, side navigation and comparison service used by the application.
void workspace_frames(Harness& h, const std::string& prefix, const std::string& a, const std::string& b,
                      const std::filesystem::path& recorded_cases, bool native = false, bool checks_only = false, bool chooser_only = false) {
  SteadyWallClock clock;
  DemoEditor editor{0};
  FakeLauncher launcher{FakeRunConfig{}};
  Session preferences;
  const Theme theme = prefix.find("light/") != prefix.npos || prefix.find("light\\") != prefix.npos ? Theme::LIGHT : Theme::DARK;
  preferences.theme = theme;
  if (chooser_only) preferences.out_root = replay_test::utf8(recorded_cases);
  std::filesystem::path native_folder;
  if (native) {
    native_folder = std::filesystem::absolute(ct::run_folder("R2_D_native_explorer", ct::RunSpec{}));
    preferences.out_root = replay_test::utf8(native_folder.parent_path());
  }
  apply_style(h.dpi(), 1.0, theme);
  Strings strings;
  CompareService service(strings, capture_run_static);
  ShellCore core(clock, editor, launcher, service, preferences);
  core.make_side_recording = [&strings] { return std::make_unique<replay::ReplayService>(strings, capture_run_static); };
  ShellUi ui(core, h.hwnd(), !native, false);
  const auto shot = [&](const std::string& name, int frames = 3) {
    const auto error = h.frames(
        frames,
        [&] {
          core.begin_frame(clock.now_us());
          ui.draw(h.dpi());
          core.end_frame();
        },
        name.empty() || (native && !name.starts_with("native_")) ||
            (checks_only && name != "overhead_and_build_checks" && name != "input_categories" &&
             name != "side_change_notice" && name != "side_change_history" && name != "recorded_held_at" &&
             name != "world_gate_hover" && name != "double_text_metrics" && name != "opened_self_pair" &&
             name != "linked_timeline_150" && name != "default_linked_maps" &&
             name != "input_parameter_help") ? "" : prefix + "_" + name + ".png");
    check(error.empty(), "workspace " + name + " " + error);
  };
  const auto keypress = [&](ImGuiKey key) {
    ImGui::GetIO().AddKeyEvent(key, true);
    shot("", 1);
    ImGui::GetIO().AddKeyEvent(key, false);
    shot("", 1);
  };
  const auto click_at = [&](ImVec2 pos) {
    h.pointer = pos;
    shot("", 1);
    ImGui::GetIO().AddMouseButtonEvent(0, true);
    shot("", 1);
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    shot("", 1);
    h.pointer = ImVec2(2, 54);
  };
  shot("");
  click_at({18, 12});
  shot("file_compare_saved_runs");
  keypress(ImGuiKey_Escape);
  ui.browse(Workspace::Compare);
  shot("empty_chooser");
  const auto report_tab_center = [&](std::string_view key) -> std::optional<ImVec2> {
    const char* keys[] = {"summary", "targets", "keys", "time"};
    for (int i = 0; i < GImGui->Tables.GetMapSize(); ++i) {
      auto* t = GImGui->Tables.TryGetMapData(i);
      if (!t || t->LastFrameActive != ImGui::GetFrameCount() || t->ColumnsCount != 2 ||
          std::string_view(t->ColumnsNames.Buf.Data ? t->ColumnsNames.Buf.Data : "") != "Reports") continue;
      float x = t->Columns[0].WorkMinX;
      for (auto id : keys) {
        const auto label = strings.tr("compare.tab." + std::string(id));
        const float width = ImGui::CalcTextSize(label).x + 2 * ImGui::GetStyle().FramePadding.x;
        if (key == id) return ImVec2(x + width * .5f, t->OuterRect.Min.y + ImGui::GetFrameHeight() * .5f);
        x += width + ImGui::GetStyle().ItemSpacing.x;
      }
    }
    return {};
  };
  const auto choose_report = [&](const char* key) {
    const auto position = report_tab_center(key);
    check(position.has_value(), std::string("report tab is visible: ") + key);
    if (!position) return;
    h.pointer = *position;
    shot("");
    ImGui::GetIO().AddMouseButtonEvent(0, true);
    shot("");
    ImGui::GetIO().AddMouseButtonEvent(0, false);
    shot("");
    h.pointer = ImVec2(2, 54);
    shot("");
    h.pointer.reset();
  };
  const auto folders = [&]() -> ImGuiTable* {
    auto& tables = GImGui->Tables;
    for (int i = 0; i < tables.GetMapSize(); ++i) {
      auto* t = tables.TryGetMapData(i);
      if (t && t->LastFrameActive == ImGui::GetFrameCount() && t->ColumnsCount == 2 &&
          t->ID == t->OuterWindow->GetID("##folders"))
        return t;
    }
    return nullptr;
  };
  auto* columns = folders();
  check(columns != nullptr, "the open chooser has two folder columns");
  if (!columns) return;
  auto chooser_item = [&](int side, const char* label) {
    columns = folders();
    if (!columns) return;
    const auto seed = side < 0 ? columns->OuterWindow->IDStack.front() : ImHashData(&side, sizeof(side), columns->ID);
    ImGui::ActivateItemByID(ImHashStr(label, 0, seed));
  };
  const auto pair_scope = [&] {
    const auto owner = ui.source();
    const auto instance = "Compare/0/" + std::string(screen_info(ScreenId::COMPARE).token) + "/" +
                          std::to_string(static_cast<int>(owner.kind)) + "/" + std::to_string(owner.serial) + "/" +
                          std::to_string(static_cast<int>(Evidence::Current)) + "/" + owner.baseline_folder + "|" +
                          owner.candidate_folder;
    const int generation = static_cast<int>(service.pair().generation());
    return ImHashData(&generation, sizeof(generation), ImHashStr("Pair report", 0, ImHashStr(instance.c_str())));
  };
  const auto press = [&](ImGuiID base, const char* label) { ImGui::ActivateItemByID(ImHashStr(label, 0, base)); };
  if (checks_only) {
    UserEventArgs open;
    open.path = a;
    open.path2 = b;
    core.raise(GuiEvent::OPEN_PAIR, open);
    shot("");
    check(core.state() == GuiState::COMPARE, "the qualification pair opens");
    if (core.state() != GuiState::COMPARE) return;
    service.pair().wait_ready();
    shot("");
    press(ImHashStr("##qualification_controls", 0, pair_scope()), "###checks");
    shot("overhead_and_build_checks");
    choose_report("keys");
    shot("input_categories");
    for (int i = 0; i < GImGui->Tables.GetMapSize(); ++i) {
      auto* table = GImGui->Tables.TryGetMapData(i);
      if (!table || table->LastFrameActive != ImGui::GetFrameCount() ||
          table->ID != table->OuterWindow->GetID("##keys")) continue;
      h.pointer = ImVec2(table->Columns[0].WorkMinX + ImGui::GetFontSize(),
                         table->OuterRect.Min.y + table->InstanceDataFirst.LastTopHeadersRowHeight +
                             ImGui::GetTextLineHeightWithSpacing() * .5f);
      shot("input_parameter_help", 85);
      h.pointer.reset();
      break;
    }
    press(ImHashStr("##qualification_controls", 0, pair_scope()), "###checks");
    shot("");
    press(ImHashStr("##qualification_controls", 0, pair_scope()), "Run information");
    shot("");
    const auto folder_scope = ImHashStr("##run_information", 0, pair_scope());
    const int candidate = 1;
    const auto candidate_scope = ImHashData(&candidate, sizeof(candidate), folder_scope);
    const auto before = core.notices().size();
    press(candidate_scope, "Show run folder in Explorer");
    shot("side_change_notice");
    check(ui.source().side == Evidence::Candidate && core.notices().size() == before,
          "opening B updates the inspected side and keeps feedback at the radio pair");
    press(candidate_scope, "Show run folder in Explorer");
    shot("");
    check(core.notices().size() == before, "repeating the action adds no global notice");
    click_at({ImGui::GetMainViewport()->Size.x - 64, 12});
    shot("side_change_history");
    if (!recorded_cases.empty()) {
      keypress(ImGuiKey_Escape);
      const auto reopen = [&](const std::filesystem::path& left, const std::filesystem::path& right) {
        UserEventArgs close;
        close.confirm = UserEventArgs::Answer::YES;
        core.raise(GuiEvent::CLOSE, close);
        shot("");
        open.path = replay_test::utf8(left);
        open.path2 = replay_test::utf8(right);
        core.raise(GuiEvent::OPEN_PAIR, open);
        shot("");
        if (core.state() != GuiState::COMPARE) return false;
        service.pair().wait_ready();
        shot("");
        return true;
      };
      const auto load = std::filesystem::path("SCN-LOAD-BASE/s20270202-r00000");
      if (reopen(recorded_cases / "L2-EDF" / load, recorded_cases / "L2-EDF" / load)) {
        press(ImHashStr("##qualification_controls", 0, pair_scope()), "Run information");
        shot("opened_self_pair");
      } else check(false, "the recorded self-pair opens");
      if (reopen(recorded_cases / "L2-EDF" / load, recorded_cases / "L2-DM" / load)) {
        ui.set_viewpoint(ui.source(), true);
        core.session_file().font_scale = 2.0;
        apply_style(h.dpi(), 2.0, theme);
        shot("double_text_metrics");
        core.session_file().font_scale = 1.0;
        apply_style(h.dpi(), 1.0, theme);
        shot("");
        choose_report("time");
        service.seek(12'000'000, clock.now_us());
        core.session_file().font_scale = 1.5;
        apply_style(h.dpi(), 1.5, theme);
        shot("linked_timeline_150");
        core.session_file().font_scale = 1.;
        apply_style(h.dpi(), 1., theme);
        shot("");
        ImGuiWindow* report = nullptr;
        for (auto* window : GImGui->Windows)
          if (window->Active && window->ChildId == ImHashStr("##report", 0, pair_scope())) report = window;
        check(report != nullptr, "the linked report opens");
        if (report) {
          press(report->ID, "##Show in both rows");
          shot("");
          auto* popup = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
          check(popup != nullptr, "the shared view choice opens");
          if (popup) {
            press(popup->ID, "Plan view (PPI)");
            shot("default_linked_maps");
            for (auto side : {Side::A, Side::B}) {
              const auto& radar = service.pair().view(side).rs->radar;
              check(radar.r_min_m > 0 && radar.r_max_m > radar.r_min_m,
                    "the default linked map has its recorded receive-window bounds");
            }
          }
        }
      } else check(false, "the archived pair opens at double text size");
      if (reopen(recorded_cases / "L2-short12" / load, recorded_cases / "L2-short18" / load)) {
        service.seek(15'000'000, clock.now_us());
        choose_report("time");
        shot("recorded_held_at");
      } else check(false, "the two shortened recordings open");
      if (reopen(recorded_cases / "L1-EDF" / load, recorded_cases / "arc-other-world/SCN-ARC-SINGLE/s20270202-r00000")) {
        if (auto position = report_tab_center("targets")) {
          h.pointer = *position;
          shot("world_gate_hover", 85);
        } else check(false, "the cross-world target tab is visible");
      } else check(false, "the recorded cross-world pair opens");
    }
    return;
  }
  if (native) {
    for (int side = 0; side < 2; ++side) {
      chooser_item(side, side ? "Choose candidate folder..." : "Choose baseline folder...");
      shot("", 1);  // The capture driver verifies and cancels this process's actual dialog.
    }
    const auto directory = replay_test::utf8(native_folder);
    UserEventArgs open;
    open.path = directory;
    open.path2 = directory;
    core.raise(GuiEvent::OPEN_PAIR, open);
    shot("");
    if (!service.pair().report()) { check(false, "native Explorer fixture opens"); return; }
    service.pair().wait_ready();
    std::ofstream(sim::core::path_from_utf8(prefix + "_explorer_path.txt")) << directory;
    service.pair().request(Side::A, CardAction::ShowFolder);
    shot("native_explorer_action");
    return;
  }
  bool picker_opened = false;
  ui.results_picker = [&]() -> std::optional<std::string> { picker_opened = true; return {}; };
  press(ImHashStr("repair", 0, folders()->OuterWindow->IDStack.front()), "Choose baseline folder...");
  shot("baseline_picker_cancelled");
  check(picker_opened, "the corrective link opens the baseline folder picker");
  ui.results_picker = {};
  auto& platform = ImGui::GetPlatformIO();
  const auto get_clip = platform.Platform_GetClipboardTextFn;
  auto* userdata = platform.Platform_ClipboardUserData;
  std::string clipboard = "missing-comparison-folder";
  platform.Platform_ClipboardUserData = &clipboard;
  const auto read_clipboard = [](ImGuiContext*) {
    return static_cast<std::string*>(ImGui::GetPlatformIO().Platform_ClipboardUserData)->c_str();
  };
  platform.Platform_GetClipboardTextFn = read_clipboard;
  keypress(ImGuiKey_Tab);
  shot("chooser_keyboard_focus");
  const auto first_focus = GImGui->NavId;
  keypress(ImGuiKey_Tab);
  shot("chooser_keyboard_next");
  check(first_focus && GImGui->NavId && first_focus != GImGui->NavId, "Tab advances the chooser focus");
  chooser_item(0, "Paste path");
  shot("invalid_paste");
  if (!recorded_cases.empty()) {
    for (const auto& type : {"L1-EDF", "L1-DM", "L2-short12", "L2-short18"})
      add_recent_result(core.session_file(), replay_test::utf8(recorded_cases / type / "SCN-LOAD-BASE/s20270202-r00000"));
  }
  add_recent_result(core.session_file(), a);
  add_recent_result(core.session_file(), b);
  chooser_item(1, "Recent results");
  shot("recent_folders");
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
  shot("");
  ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
  shot("");
  clipboard = "  " + a + "\r\n";
  chooser_item(0, "Paste path");
  shot("");
  chooser_item(1, "Paste path");
  shot("same_folder_chooser");
  chooser_item(-1, "Open comparison");
  shot("");
  if (!service.pair().report() || !service.pair().report()->same_folder) {
    check(false, "the chooser opened the selected self-pair");
    return;
  }
  press(ImHashStr("##qualification_controls", 0, pair_scope()), "Run information");
  shot("opened_self_pair");
  const auto* folders_table = GImGui->Tables.GetByKey(ImHashStr("##run_information", 0, pair_scope()));
  check(folders_table && folders_table->LastFrameActive == ImGui::GetFrameCount(),
        "the opened self-pair displays both run folders");
  check(service.pair().report()->runs[0].folder_path == a && service.pair().report()->runs[1].folder_path == a,
        "the self-pair identifies the same verified folder in both columns");
  UserEventArgs close;
  close.confirm = UserEventArgs::Answer::YES;
  click_at({18, 12});
  shot("file_open_pair");
  keypress(ImGuiKey_Escape);
  if (auto* bar = ImGui::FindWindowByName("##workspaces")) press(bar->ID, "Close comparison");
  shot("closed_comparison");
  check(core.state() != GuiState::COMPARE, "closing the independent comparison restores its opener");
  ui.browse(Workspace::Compare);
  shot("");
  chooser_item(0, "Paste path");
  shot("");
  clipboard = replay_test::utf8(ct::run_folder("capture_conflicting_identity", ct::RunSpec{}));
  chooser_item(1, "Paste path");
  shot("conflicting_seed_run");
  if (!recorded_cases.empty()) {
    const auto other_number = recorded_cases / "L1-EDF-r1/SCN-LOAD-BASE/s20270202-r00001";
    if (std::filesystem::exists(other_number / "DONE")) {
      clipboard = replay_test::utf8(other_number);
      chooser_item(1, "Paste path");
      shot("conflicting_run_number");
    }
  }
  clipboard = b;
  chooser_item(1, "Paste path");
  shot("verified_folders");
  platform.Platform_GetClipboardTextFn = get_clip;
  platform.Platform_ClipboardUserData = userdata;
  if (chooser_only) {
    chooser_item(-1, "Cancel");
    shot("");
    ui.open_results(a);
    shot("");
    core.change_policy_for_comparison(a);
    ui.browse(Workspace::Compare);
    ImGuiWindow* runs = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (!runs && std::chrono::steady_clock::now() < deadline) {
      shot("", 1);
      if (const auto* table = folders()) {
        const int candidate = 1;
        const auto scope = ImHashData(&candidate, sizeof(candidate), table->ID);
        const auto list_id = ImHashStr("##completed", 0, scope);
        for (auto* window : GImGui->Windows)
          if (window->Active && window->ChildId == list_id) runs = window;
      }
      if (!runs) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    shot("completed_run_choices");
    check(runs != nullptr, "the saved-B chooser lists completed runs from the configured output destination");
    if (!runs) return;
    click_at({runs->WorkRect.Min.x + 18, runs->WorkRect.Min.y + ImGui::GetTextLineHeight() * .5f});
    chooser_item(-1, "Open comparison");
    shot("");
    const auto* report = service.pair().report();
    check(core.guided_pair() && !folders() && report && report->runs[0].folder_path == a &&
          report->runs[0].folder_path != report->runs[1].folder_path &&
          report->runs[0].scenario_id == report->runs[1].scenario_id &&
          report->runs[0].master_seed == report->runs[1].master_seed,
          "selecting a matching completed candidate opens a different run against the protected baseline");
    return;
  }
  chooser_item(-1, "Open comparison");
  shot("open_pair");
  if (service.pair().axis_phase() == AxisPhase::INDEXING) shot("indexing", 1);
  check(core.state() == GuiState::COMPARE, "the chooser opens the comparison through the shell");
  if (core.state() != GuiState::COMPARE) return;
  service.pair().wait_ready();
  shot("");
  ui.set_viewpoint(ui.source(), true);
  shot("analyst_metrics");
  check(core.view().truth_shown, "Analyst viewpoint stays selected after indexing");
  const auto& data = *service.pair().report();
  check(data.targets.counts.both_success == 98 && data.targets.counts.both_fail == 2,
        "98 shared non-failures and two shared failures");
  const auto verify_metric = [&](const char* token, const char* a_text, const char* b_text, const char* delta_text) {
    const auto row = std::find_if(data.summary.begin(), data.summary.end(),
                                  [&](const auto& line) { return line.metric == token && line.group == "ALL"; });
    const bool valid = row != data.summary.end() && row->a && row->b &&
                       display::summary_value_text(token, row->form, *row->a) == a_text &&
                       display::summary_value_text(token, row->form, *row->b) == b_text &&
                       display::summary_value_text(token, row->form, row->delta) == delta_text;
    check(valid, std::string(token) + "  " + a_text + " / " + b_text + " / " + delta_text);
  };
  verify_metric("RMSE_GRID_POS_M", "65.16", "60.68", "-4.48");
  verify_metric("JITTER_RMS_US", "1.030", "1.451", "0.421");
  core.session_file().font_scale = 1.5;
  apply_style(h.dpi(), core.session_file().font_scale, theme);
  shot("metric_differences_150");
  core.session_file().theme = Theme::LIGHT;
  core.session_file().font_scale = 1.5;
  apply_style(h.dpi(), core.session_file().font_scale, core.session_file().theme);
  shot("light_large_text_metrics");
  core.session_file().theme = theme;
  core.session_file().font_scale = 2.0;
  apply_style(h.dpi(), core.session_file().font_scale, theme);
  shot("double_text_metrics");
  core.session_file().theme = theme;
  core.session_file().font_scale = 1;
  apply_style(h.dpi(), core.session_file().font_scale, core.session_file().theme);
  shot("");
  const auto seed = pair_scope();
  auto& tables = GImGui->Tables;
  auto* matrix = tables.GetByKey(ImHashStr("##report_navigation", 0, seed));
  check(matrix && matrix->LastFrameActive == ImGui::GetFrameCount(), "matrix uses the current pair's source");
  if (matrix && matrix->LastFrameActive == ImGui::GetFrameCount()) {
    const auto matrix_id = ImHashStr("##pair_identity", 0, seed);
    auto* matrix_window = matrix->OuterWindow;
    auto report_window = [&]() -> ImGuiWindow* {
      for (auto* w : GImGui->Windows)
        if (w->Active && w->ParentWindow == matrix_window &&
            std::string_view(w->Name).find("##report") != std::string_view::npos)
          return w;
      return nullptr;
    };
    if (auto* report = report_window()) {
      if (const auto* metrics = tables.GetByKey(ImHashStr("##metrics", 0, report->ID))) {
        const float first_row = metrics->OuterRect.Min.y + metrics->InstanceDataFirst.LastTopHeadersRowHeight;
        std::printf("First metric row y=%.1f at width %.0f\n", first_row, ImGui::GetIO().DisplaySize.x);
        if (ImGui::GetIO().DisplaySize.x == 1600) check(first_row < 300, "first report row starts above y300");
        h.pointer = ImVec2(metrics->Columns[3].WorkMinX + 5, first_row + ImGui::GetTextLineHeight() * .5f);
        shot("");
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        shot("");
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        shot("");
        h.pointer = ImVec2(2, 54);
        shot("selected_metric_pointer_away");
        h.pointer.reset();
      }
      press(report->ID, "All metrics");
      shot("all_metrics");
      press(report->ID, "##filter");
      shot("");
      const std::pair<const char*, const char*> unit_captures[] = {
          {"Mean NIS", "unit_ratio"}, {"Mean energy rate", "unit_energy_rate"},
          {"pointing error", "unit_decibels"}, {"sampling period", "unit_seconds"},
          {"acceleration RMSE", "unit_acceleration"}, {"revisit", "find_revisit"}};
      for (const auto& [query, image] : unit_captures) {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
        keypress(ImGuiKey_A);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddInputCharactersUTF8(query);
        shot(image);
      }
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
      keypress(ImGuiKey_A);
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
      ImGui::GetIO().AddInputCharactersUTF8("maneuver");
      shot("manoeuvre_thresholds");
      keypress(ImGuiKey_Enter);
      press(report->ID, "At a glance");
      shot("");
    }
    choose_report("keys");
    shot("dispatch_difference");
    if (auto* report = report_window()) {
      const auto keytable = ImHashStr("##role_owners", 0, report->ID);
      const int col = 2;
      press(ImHashData(&col, sizeof(col), keytable), "##value");
      shot("selected_input_cell");
      press(report->ID, "Exact values");
      shot("exact_input_record");
      press(report->ID, "Copy setting path");
      shot("copied_field_path");
      press(report->ID, "Copy exact value");
      shot("copied_input_value");
    }
    choose_report("targets");
    ui.history_move(false);
    shot("history_back_inputs");
    ui.history_move(true);
    shot("history_forward_pairs");
    shot("aircraft_pairs");
    core.session_file().font_scale = 1.5;
    apply_style(h.dpi(), 1.5, theme);
    shot("target_pairs_150");
    core.session_file().font_scale = 1.;
    apply_style(h.dpi(), 1., theme);
    shot("");
    if (auto* report = report_window()) {
      press(report->ID, "##Target ID");
      shot("");
      ImGui::GetIO().AddInputCharactersUTF8("65544");
      shot("find_target_id");
      keypress(ImGuiKey_Escape);
      press(report->ID, "##Outcome");
      shot("outcome_counts");
      if (!GImGui->OpenPopupStack.empty()) {
        auto* w = GImGui->OpenPopupStack.back().Window;
        if (w) press(w->ID, "Failed in both (2)");
        shot("failed_in_both");
      }
      ImGuiWindow* list = nullptr;
      ImGuiWindow* details = nullptr;
      for (auto* w : GImGui->Windows) if (w->Active && w->ParentWindow == report) {
        if (w->ChildId == ImHashStr("##pair_list", 0, report->ID)) list = w;
        if (w->ChildId == ImHashStr("##pair_outcomes", 0, report->ID)) details = w;
      }
      check(list && details, "both the target list and the paired details column are visible");
      if (list) press(ImHashStr("##targets", 0, list->ID), "###65544");
      shot("selected_65544");
      shot("paired_outcomes_65544");
      if (details) press(details->ID, "Replay B at 2.301 s");
      shot("inspect_b_time");
      check(core.state() == GuiState::REPLAY, "the selected B outcome opens B replay");
      if (core.state() == GuiState::REPLAY) {
        for (int frame = 0; frame < 1200 && !core.view().rs; ++frame) shot("", 1);
        shot("inspect_b_ready");
        check(core.view().rs != nullptr, "B replay reached its recorded data");
          check(core.view().selection && core.view().selection->targets == std::vector<std::int64_t>{65544},
                "B replay selects the target inspected in Compare");
        ui.browse(Workspace::Compare);
      }
      shot("restored_65544");
    }
    choose_report("time");
    shot("");
    service.seek(12'000'000, clock.now_us());
    shot("linked_timeline");
    core.session_file().font_scale = 1.5;
    apply_style(h.dpi(), 1.5, theme);
    shot("linked_timeline_150");
    core.session_file().font_scale = 1.;
    apply_style(h.dpi(), 1., theme);
    shot("");
    if (auto* report = report_window()) {
      const auto choose = [&](const char* control, const char* value) {
        press(report->ID, control);
        shot("");
        const bool opened = !GImGui->OpenPopupStack.empty() && GImGui->OpenPopupStack.back().Window;
        check(opened, std::string(control) + " opens");
        if (opened) {
          press(GImGui->OpenPopupStack.back().Window->ID, value);
          shot("");
        }
      };
      for (auto speed : kSpeedSteps) {
        const auto label = speed == 0 ? std::string(strings.tr("replay.controls.speed_max")) : speed_factor_text(speed);
        choose("##playback_speed", label.c_str());
        check(service.pair().clock().speed_pm() == speed, "selected playback speed " + label);
        if (speed == 2000) shot("linked_speed");
      }
      choose("##playback_speed", speed_factor_text(1000).c_str());
      check(service.pair().clock().speed_pm() == 1000, "the speed selector restores real time");
      std::vector<ImGuiWindow*> playback_rows;
      for (auto* w : GImGui->Windows)
        if (w->Active && w->ParentWindow && w->ParentWindow->ParentWindow == report &&
            std::string_view(w->Name).find("/##row_") != std::string_view::npos)
          playback_rows.push_back(w);
      check(playback_rows.size() == 2, "there are two separately addressable side queues");
      for (auto* w : playback_rows) {
        press(w->ID, "###queue");
        shot("");
        check(w->StateStorage.GetInt(ImHashStr("###queue", 0, w->ID)) == 1, "this side's queue opens");
        press(w->ID, "##display_order");
        shot("");
        if (!GImGui->OpenPopupStack.empty() && GImGui->OpenPopupStack.back().Window) {
          press(GImGui->OpenPopupStack.back().Window->ID, "Deadline");
          shot("");
        } else check(false, "the open queue offers its display order");
        shot(w->Pos.y < report->Pos.y + report->Size.y * .5f ? "baseline_queue" : "candidate_queue");
        press(w->ID, "###queue");
        shot("");
      }
      service.seek(service.pair().clock().t_end(), clock.now_us());
      shot("play_from_start");
      press(report->ID, "###play");
      shot("playing_from_start");
      check(service.pair().clock().playing() && service.pair().t_disp(clock.now_us()) < service.pair().clock().t_end(),
            "Play from start restarts the shared clock");
      press(report->ID, "###play");
      shot("");
      service.seek(12'000'000, clock.now_us());
      shot("");
      const auto visible_text = [&] {
        std::string logged;
        const auto setter = platform.Platform_SetClipboardTextFn;
        auto* previous = platform.Platform_ClipboardUserData;
        platform.Platform_ClipboardUserData = &logged;
        platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* value) {
          *static_cast<std::string*>(ImGui::GetPlatformIO().Platform_ClipboardUserData) = value;
        };
        h.frames(1, [&] {
          ImGui::LogToClipboard(0);
          core.begin_frame(clock.now_us());
          ui.draw(h.dpi());
          core.end_frame();
          ImGui::LogFinish();
        }, "");
        platform.Platform_SetClipboardTextFn = setter;
        platform.Platform_ClipboardUserData = previous;
        return logged;
      };
      if (!playback_rows.empty()) {
        auto* row = playback_rows.front();
        ImGui::FocusWindow(row);
        keypress(ImGuiKey_RightBracket);
        shot("linked_job_details");
        bool interval = false;
        for (const auto* lane : GImGui->Windows) {
          if (!lane->Active || lane->ParentWindow != row || std::string_view(lane->Name).find("##gantt_lanes") == std::string_view::npos) continue;
          const auto bounds = lane->InnerClipRect;
          for (const float x : {.32f, .45f, .62f}) {
            click_at({bounds.Min.x + bounds.GetWidth() * x, bounds.Min.y + .5f * ImGui::GetTextLineHeight()});
            interval = visible_text().find("Zoom to interval") != std::string::npos;
            if (interval) break;
          }
          break;
        }
        check(interval, "an aggregated lane interval opens its recorded totals");
        shot("linked_interval_details");
      }
      press(report->ID, "Hide details");
      shot("");
      press(report->ID, "Timeline settings");
      shot("");
      press(report->ID, "Zoom in");
      shot("shared_timeline_zoom");
      press(report->ID, "Timeline settings");
      shot("");
      choose("##Show in both rows", "Plan view (PPI)");
      press(report->ID, "Map settings");
      shot("");
      choose("##Range", "Ground range");
      choose("###Layers", strings.tr("geo.layer.range_rings"));
      shot("shared_layer_selection");
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
      shot("");
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
      shot("");
      shot("shared_map_axis");
      choose("##Show in both rows", "Tracks");
      press(report->ID, "Show details");
      shot("");
      press(report->ID, "###track_filters");
      shot("");
      choose("##Status", "Confirmed");
      shot("shared_track_filter");
      check(visible_text().find("Zoom to interval") == std::string::npos, "Tracks clears the timeline interval on both sides");
      press(report->ID, "###track_filters");
      shot("collapsed_track_filter");
      choose("Columns", "Track class");
      shot("shared_columns");
      ImGuiTable* bottom = nullptr;
      int track_tables = 0;
      for (int i = 0; i < tables.GetMapSize(); ++i) {
        auto* t = tables.TryGetMapData(i);
        if (!t || t->LastFrameActive != ImGui::GetFrameCount() || t->ID != t->OuterWindow->GetID("##linked_tracks"))
          continue;
        ++track_tables;
        check(t->ColumnsCount == 6, "this track list gained the selected Track class column");
        if (!bottom || bottom->OuterRect.Min.y < t->OuterRect.Min.y) bottom = t;
      }
      check(track_tables == 2, "the shared column selection is visible in both track lists");
      const auto subjects = service.pair().view(Side::B).tracks;
      if (bottom && !subjects.empty()) {
        const auto id = std::to_string(subjects.front().id);
        press(bottom->ID, id.c_str());
        shot("b_track_details");
        const auto& pair = service.pair();
        const auto& selected = pair.view(Side::B).selection->tracks;
        check(!selected.empty() && selected.front() == subjects.front().id, "B retains its selected track");
        tables::TrackTableModel from, to;
        from.refresh(pair.view(Side::B), true);
        to.refresh(pair.view(Side::A), true);
        const auto source = std::find_if(from.rows().begin(), from.rows().end(),
            [&](const auto& r) { return r.id == subjects.front().id; });
        std::vector<sim::TrackId> matching;
        if (source != from.rows().end() && source->target_id && pair.view(Side::B).truth_shown)
          for (const auto& r : to.rows())
            if (!r.ended && r.target_id == source->target_id) matching.push_back(r.id);
        check(pair.view(Side::A).selection->tracks == matching, "A selects exactly the live tracks following B's target");
        ImGuiTable* fields = nullptr;
        for (int i = 0; i < tables.GetMapSize(); ++i) {
          auto* t = tables.TryGetMapData(i);
          if (t && t->LastFrameActive == ImGui::GetFrameCount() && t->ID == t->OuterWindow->GetID("##record")) fields = t;
        }
        check(fields != nullptr, "B has a recorded-field table");
        if (fields) {
          // Values scroll in a child. The copy action stays in the parent details pane.
          const auto detail_window = fields->OuterWindow->ParentWindow->ID;
          press(ImHashStr("Track ID", 0, fields->ID), id.c_str());
          shot("exact_track_id");
          std::string copied;
          const auto setter = platform.Platform_SetClipboardTextFn;
          const auto previous = platform.Platform_ClipboardUserData;
          platform.Platform_ClipboardUserData = &copied;
          platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* value) {
            *static_cast<std::string*>(ImGui::GetPlatformIO().Platform_ClipboardUserData) = value;
          };
          press(detail_window, "Copy exact value");
          shot("");
          platform.Platform_SetClipboardTextFn = setter;
          platform.Platform_ClipboardUserData = previous;
          check(copied == id, "Copy exact value copies B's selected recorded track ID");
        }
      }
      press(report->ID, "###play");
      shot("playing_before_b_files");
      check(service.pair().clock().playing(), "linked playback is playing at departure");
    }
    const auto selected_b = service.pair().view(Side::B).selection->tracks;
    const int candidate = 1;
    press(ImHashData(&candidate, sizeof(candidate), matrix_id), "Run files");
    shot("files_from_linked");
    const Time held = service.pair().t_disp(clock.now_us());
    check(ui.workspace() == Workspace::Results && ui.source().side == Evidence::Candidate &&
              !service.pair().clock().playing() && held > 12'000'000, "B Files pauses the advancing pair clock");
    ui.history_move(false);
    shot("returned_to_linked");
    const Time restored = service.pair().t_disp(clock.now_us());
    std::printf("B Files departure: %lld us, return: %lld us, B selection:", static_cast<long long>(held),
                static_cast<long long>(restored));
    for (const auto id : selected_b) std::printf(" %u", static_cast<unsigned>(id));
    std::putchar('\n');
    check(!service.pair().clock().playing() && restored == held &&
              service.pair().view(Side::B).selection->tracks == selected_b && !selected_b.empty(),
          "return restores the exact departure time and B selection");
    if (auto* report = report_window()) {
      press(report->ID, "##Show in both rows");
      shot("");
      if (!GImGui->OpenPopupStack.empty() && GImGui->OpenPopupStack.back().Window) {
        press(GImGui->OpenPopupStack.back().Window->ID, "Plan view (PPI)");
        shot("");
        for (auto* w : GImGui->Windows) {
          if (w->Active && w->ParentWindow == report && w->ChildId == ImHashStr("##playback_rows", 0, report->ID))
            ImGui::SetScrollY(w, w->ScrollMax.y);
        }
        shot("selected_b_map");
      } else check(false, "the bookmarked tracks can reopen the common map with the same B selection");
    }
    choose_report("time");
    if (auto* report = report_window()) {
      const auto select_value = [&](const char* control, const char* value) {
        press(report->ID, control);
        shot("");
        if (GImGui->OpenPopupStack.empty()) return;
        press(GImGui->OpenPopupStack.back().Window->ID, value);
        shot("");
      };
      select_value("##Show in both rows", "Beam timeline");
      const auto& a_view = service.pair().view(Side::A);
      const auto& b_view = service.pair().view(Side::B);
      if (a_view.tracks.size() > 1 && !b_view.tracks.empty()) {
        service.pair().select(Side::A, {a_view.tracks[1].id}, {});
        service.pair().select(Side::B, {b_view.tracks[0].id}, {});
        press(report->ID, "Timeline settings");
        shot("");
        select_value("##Rows by", "Selected track");
        shot("side_local_track_lanes");
      }
    }
    choose_report("summary");
    shot("");
  }
  for (const auto [side, dest, files, name] : {std::tuple{Evidence::Baseline, Workspace::Results, false, "a_results"},
                                               {Evidence::Candidate, Workspace::Results, true, "b_files"},
                                               {Evidence::Baseline, Workspace::Setup, false, "a_inputs"},
                                               {Evidence::Candidate, Workspace::Setup, false, "b_inputs"}}) {
    ui.open_side(side, dest, files);
    shot(name);
    check(ui.workspace() == dest && ui.source().side == side, std::string(name) + " has its requested source");
    ui.history_move(false);
    shot("");
    check(ui.workspace() == Workspace::Compare, "Back restores the comparison");
  }
  service.pair().request(Side::B, CardAction::Replace);
  shot("replace_b");
  columns = folders();
  check(columns != nullptr, "replacement chooses a new B");
  if (columns) {
    chooser_item(-1, "Cancel");
    shot("cancel_replace_b");
    check(!folders() && service.pair().report()->runs[1].folder_path == b, "Cancel retains the original pair");
  }
  const auto demo_a = ct::run_folder("capture_reference", ct::RunSpec{});
  const auto variant = [&](const std::filesystem::path& x, const std::filesystem::path& y, const char* name,
                           CompareTab tab) {
    UserEventArgs end;
    end.confirm = UserEventArgs::Answer::YES;
    core.raise(GuiEvent::CLOSE, end);
    shot("");
    UserEventArgs open;
    open.path = replay_test::utf8(x);
    open.path2 = replay_test::utf8(y);
    core.raise(GuiEvent::OPEN_PAIR, open);
    shot("");
    check(core.state() == GuiState::COMPARE, std::string(name) + " opens");
    if (core.state() != GuiState::COMPARE) return;
    service.pair().wait_ready();
    check(service.pair().report()->runs[1].folder_path == open.path2, std::string(name) + " uses its candidate");
    if (std::string_view(name) == "l1_playback_gate")
      check(service.pair().axis_phase() == AxisPhase::UNAVAILABLE, "L1 recording disables linked playback");
    shot("");
    const auto o = ui.source();
    const auto key = "Compare/0/" + std::string(screen_info(ScreenId::COMPARE).token) + "/" +
                     std::to_string(static_cast<int>(o.kind)) + "/" + std::to_string(o.serial) + "/" +
                     std::to_string(static_cast<int>(Evidence::Current)) + "/" + o.baseline_folder + "|" +
                     o.candidate_folder;
    const int gen = static_cast<int>(service.pair().generation());
    const auto base = ImHashData(&gen, sizeof(gen), ImHashStr("Pair report", 0, ImHashStr(key.c_str())));
    if (tab == CompareTab::TIME && service.pair().axis_phase() == AxisPhase::UNAVAILABLE) {
      const auto position = report_tab_center("time");
      check(position.has_value(), "the disabled report tab is present above the report");
      if (position) {
        h.pointer = *position;
        shot("l1_disabled_reason", 75);
        h.pointer = ImVec2(2, 54);
        shot("");
        h.pointer.reset();
      }
    }
    if (tab == CompareTab::TARGETS)
      choose_report("targets");
    else if (tab == CompareTab::TIME && service.pair().axis_phase() == AxisPhase::READY) {
      const auto* a_index = service.pair().index(Side::A);
      const auto* b_index = service.pair().index(Side::B);
      const auto shorter = std::min(a_index->t_end(), b_index->t_end());
      service.seek(shorter + (service.pair().clock().t_end() - shorter) / 2, clock.now_us());
      choose_report("time");
    } else
      press(ImHashStr("##qualification_controls", 0, base), "###checks");
    shot(name);
    if (!service.pair().report()->verdict.crn) {
      if (auto position = report_tab_center("targets")) {
        h.pointer = *position;
        shot("world_gate_hover", 85);
        h.pointer = ImVec2(2, 54);
        shot("");
      }
    }
    if (!service.pair().report()->target_error.empty() && service.pair().axis_phase() != AxisPhase::READY) {
      if (auto position = report_tab_center("time")) {
        h.pointer = *position;
        shot("unreadable_playback_hover", 85);
        h.pointer = ImVec2(2, 54);
        shot("");
      }
    }
    if (tab == CompareTab::KEYS) {
      choose_report("keys");
      shot("input_categories");
    }
    if (tab == CompareTab::TARGETS && !service.pair().report()->runs[1].outcomes_error.empty()) {
      ImGuiWindow* report = nullptr;
      for (auto* w : GImGui->Windows)
        if (w->Active && w->ChildId == ImHashStr("##report", 0, base)) report = w;
      check(report != nullptr, "the unreadable-outcomes report is visible");
      if (report) {
        const int candidate = 1;
        press(ImHashData(&candidate, sizeof(candidate), report->ID), "Show targets.csv in Explorer");
        shot("", 1);
        const auto file = replay_test::utf8(y / "targets.csv");
        check(ui.source().side == Evidence::Candidate &&
                  ui.report().scene_text.find("Explorer file   " + file) != std::string::npos,
              "the file action identifies the unreadable Candidate B outcomes file");
      }
    }
  };
  const auto precision_a = ct::run_folder("capture_precision_a", ct::RunSpec{});
  const auto precision_b = ct::run_folder("capture_precision_b", ct::RunSpec{.policy = ct::Policy::QRAM});
  ct::replace_log_file(precision_a, "summary.csv", ct::summary_csv(std::array{std::string("0.123451")}));
  ct::replace_log_file(precision_b, "summary.csv", ct::summary_csv(std::array{std::string("0.123452")}));
  variant(precision_a, precision_b, "fourth_decimal", CompareTab::SUMMARY);
  const auto with_policy = ct::run_folder("capture_policy_qualifications",
      ct::RunSpec{.policy = ct::Policy::VKB, .build_config = "Debug", .extra_group = true});
  const auto without_policy = ct::run_folder("capture_policy_reference",
      ct::RunSpec{.policy = ct::Policy::WB, .inactive_group = true});
  replay_test::edit_manifest(with_policy, [](sim::serial::Value& run) {
    run.find("config")->find("resolved")->find("radar")->set("dwell_time_us", sim::serial::Value::string("1200"));
  });
  // A recorded miss ratio without all three deadline-qualification rows is explicitly indeterminate.
  for (const auto& directory : {with_policy, without_policy}) {
    auto summary = ct::summary_csv({});
    const auto metric = summary.find(",1,FAIL_FRAC,");
    if (metric == summary.npos) { check(false, "expected a failure fraction in the fixture summary"); continue; }
    const auto start = summary.rfind('\n', metric) + 1;
    auto row = summary.substr(start, summary.find('\n', metric) - start);
    row.replace(metric - start, std::string_view(",1,FAIL_FRAC,").size(), ",27,DEADLINE_MISS_FRAC,");
    ct::replace_log_file(directory, "summary.csv", summary + row + "\n");
  }
  variant(without_policy, with_policy, "overhead_and_build_checks", CompareTab::KEYS);
  const auto mismatch = ct::run_folder("capture_different_world", ct::RunSpec{.truth_digest = std::string(64, '5')});
  variant(demo_a, mismatch, "different_worlds", CompareTab::SUMMARY);
  const auto damaged = ct::run_folder("capture_unreadable", ct::RunSpec{});
  ct::replace_log_file(damaged, "targets.csv", "unexpected,columns\n");
  variant(demo_a, damaged, "unreadable_b_targets", CompareTab::TARGETS);
  replay_test::FinishSpec low_recording;
  low_recording.level = "L1";
  const auto l1 = ct::run_folder("capture_l1", ct::RunSpec{.level = "L1"}, low_recording);
  const auto low_b = ct::run_folder("capture_l1_candidate", ct::RunSpec{.policy = ct::Policy::QRAM, .level = "L1"}, low_recording);
  variant(l1, low_b, "l1_playback_gate", CompareTab::TIME);
  replay_test::FinishSpec longer;
  longer.config_toml = replay_test::minimal_config(6'000'000);
  const auto unequal = ct::run_folder("capture_longer", ct::RunSpec{}, longer);
  variant(demo_a, unequal, "shorter_row_held", CompareTab::TIME);
  if (!recorded_cases.empty()) {
    const std::filesystem::path load = "SCN-LOAD-BASE/s20270202-r00000";
    const auto baseline = recorded_cases / "L1-EDF" / load;
    const auto candidate = recorded_cases / "L1-DM" / load;
    variant(baseline, candidate, "recorded_l1_pair", CompareTab::TIME);
    variant(baseline, recorded_cases / "arc-other-world/SCN-ARC-SINGLE/s20270202-r00000",
            "recorded_different_world", CompareTab::SUMMARY);
    variant(recorded_cases / "L2-short12" / load, recorded_cases / "L2-short18" / load,
            "recorded_held_at", CompareTab::TIME);
    const auto broken = capture_fixture("recorded_damaged_candidate");
    std::filesystem::copy(candidate, broken, std::filesystem::copy_options::recursive);
    ct::replace_log_file(broken, "targets.csv", "unexpected,columns\n");
    variant(baseline, broken, "recorded_unreadable_outcomes", CompareTab::TARGETS);
  }

  core.raise(GuiEvent::CLOSE, close);
  shot("");
  ui.open_results(a);
  shot("");
  core.change_policy_for_comparison(a);
  check(core.choosing_policy(), "the archived baseline starts a guided trial");
  ui.browse(Workspace::Compare);
  shot("guided_saved_b_chooser");
  if (!folders()) {
    check(false, "the saved-B chooser is open");
    return;
  }
  clipboard = b;
  platform.Platform_ClipboardUserData = &clipboard;
  platform.Platform_GetClipboardTextFn = read_clipboard;
  chooser_item(1, "Paste path");
  shot("");
  platform.Platform_GetClipboardTextFn = get_clip;
  platform.Platform_ClipboardUserData = userdata;
  chooser_item(-1, "Open comparison");
  shot("guided_saved_b_pair");
  check(core.guided_pair() && service.pair().report() && service.pair().report()->runs[0].folder_path == a &&
            service.pair().report()->runs[1].folder_path == b,
        "the guided comparison retains its original A and opens the selected saved B");
  choose_report("targets");
  shot("");
  ImGuiTable* pairs = nullptr;
  for (int i = 0; i < tables.GetMapSize(); ++i) {
    auto* table = tables.TryGetMapData(i);
    if (table && table->LastFrameActive == ImGui::GetFrameCount() &&
        table->ID == table->OuterWindow->GetID("##targets")) pairs = table;
  }
  check(pairs != nullptr, "the guided pair shows the target table");
  if (pairs) {
    press(pairs->ID, "###65544");
    shot("guided_target_pair");
  }
  choose_report("keys");
  shot("guided_input_differences");
  check(service.pair().wait_ready(), "both guided recordings are ready for linked playback");
  shot("");
  choose_report("time");
  service.seek(12'000'000, clock.now_us());
  shot("guided_linked_playback");
  std::string guided_readout;
  h.frames(1, [&] {
    core.begin_frame(clock.now_us());
    ImGui::LogToBuffer(0);
    ui.draw(h.dpi());
    guided_readout = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
    core.end_frame();
  }, "");
  check(guided_readout.find("Speed") != std::string::npos,
        "the guided linked-playback capture shows the transport");
}

// One twin run folder (L3, 20 s) with the policy data of r in its manifest and richer summary and target tables.
std::filesystem::path twin_folder(std::string_view name, Time period_us, const ct::RunSpec& r,
                                  const std::vector<std::string>& summary_values,
                                  const std::vector<TargetRow>& targets) {
  SteadyWallClock clock;
  EngineChannels ch(clock);
  replay_test::TwinConfig cfg;
  cfg.period_us = period_us;
  cfg.observer.speed_pm = 0;  // maximum: no pacing
  cfg.folder = capture_fixture(name);
  replay_test::run_twin(ch, cfg);
  replay_test::edit_manifest(cfg.folder, [&r](sim::serial::Value& m) { ct::apply(m, r); });
  ct::replace_log_file(cfg.folder, "summary.csv", ct::summary_csv(summary_values));
  ct::replace_log_file(cfg.folder, "targets.csv", ct::targets_csv(targets));
  return cfg.folder;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  _set_FMA3_enable(0);
  enable_per_monitor_dpi();
  SetConsoleOutputCP(CP_UTF8);
  const bool native = argc == 5 && std::wstring_view(argv[4]) == L"--native";
  const bool mixed_kind_maps = argc == 5 && std::wstring_view(argv[4]) == L"--mixed-kind-maps";
  if (!native && !mixed_kind_maps && argc != 2 && argc != 4 && argc != 6 && argc != 7 && !(argc == 8 && (std::wstring_view(argv[6]) == L"--checks-only" || std::wstring_view(argv[6]) == L"--chooser-only"))) {
    std::fprintf(stderr, "Unexpected argument list (%d arguments, mode %ls). Usage: gui_compare_visual <prefix> <width> <height> [--mixed-kind-maps | <A> <B> [--checks-only|--chooser-only] <recorded cases>]\n", argc - 1, argc > 6 ? argv[6] : L"(none)");
    return 2;
  }
  const int width = argc >= 4 ? _wtoi(argv[2]) : 1600;
  const int height = argc >= 4 ? _wtoi(argv[3]) : 900;
  const std::string prefix = utf8_from_wide(argv[1]);
  Harness h;
  if (width < 640 || height < 480 || !h.init(width, height)) {
    std::fputs("Could not create the hidden capture window, device or fonts.\n", stderr);
    return 1;
  }
  if (native) {
    ShowWindow(h.hwnd(), SW_HIDE);  // Consume the hidden process startup preference before showing a picker.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) return 3;
    workspace_frames(h, prefix, {}, {}, {}, true);
    CoUninitialize();
    return failures == 0 ? 0 : 4;
  }
  if (argc >= 7 && std::wstring_view(argv[6]) == L"--chooser-only") {
    workspace_frames(h, prefix, utf8_from_wide(argv[4]), utf8_from_wide(argv[5]),
                     argc == 8 ? std::filesystem::path(argv[7]) : std::filesystem::path{}, false, false, true);
    std::printf("RESULT %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 4;
  }
  if (argc >= 7 && std::wstring_view(argv[6]) == L"--checks-only") {
    workspace_frames(h, prefix, utf8_from_wide(argv[4]), utf8_from_wide(argv[5]),
                     argc == 8 ? std::filesystem::path(argv[7]) : std::filesystem::path{}, false, true);
    std::printf("RESULT %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 4;
  }
  const float sc = h.scale();
  const Theme theme = prefix.find("light/") != prefix.npos || prefix.find("light\\") != prefix.npos ? Theme::LIGHT : Theme::DARK;
  apply_style(h.dpi(), 1.0, theme);
  const ImVec2 full(static_cast<float>(width), static_cast<float>(height));

  const std::vector<TargetRow> ta{{1, "CENSORED", "NONE"},
                                  {2, "FAILED", "F1"},
                                  {3, "CENSORED", "NONE"},
                                  {4, "FAILED", "F2A"},
                                  {5, "EXCLUDED", "NONE"}};
  const std::vector<TargetRow> tb{{1, "CENSORED", "NONE"},
                                  {2, "CENSORED", "NONE"},
                                  {3, "FAILED", "F0"},
                                  {4, "FAILED", "F2B"},
                                  {5, "EXCLUDED", "NONE"}};
  const auto a = mixed_kind_maps ? ct::run_folder("capture_known_look_kind", {}) : argc >= 6 ? std::filesystem::path(argv[4])
                           : twin_folder("visual_A", 500'000, ct::RunSpec{.policy = ct::Policy::EDF},
                                         {"0.4", "75.25", "-998000", "5"}, ta);
  const auto b = mixed_kind_maps ? ct::run_folder("capture_unknown_look_kind", {}) : argc >= 6 ? std::filesystem::path(argv[5])
                           : twin_folder("visual_B", 300'000, ct::RunSpec{.policy = ct::Policy::QRAM},
                                         {"0.4", "61.5", "-421000", "5"}, tb);
  if (mixed_kind_maps) {
    // L3 records the kind on both the look and its dwell. Either one can supply the map.
    for (const char* file : {"looks.csv", "dwells.csv"}) {
      auto csv = replay_test::read_file(b / file);
      const auto kind = csv.find(",TRACK,", csv.find('\n'));
      check(kind != csv.npos, std::string(file) + " names the fixture's single tracking job");
      if (kind == csv.npos) return 4;
      csv.erase(kind + 1, 5);
      ct::replace_log_file(b, file, csv);
    }
  }

  const std::optional<sim::serial::JsonSchema> schema = replay::embedded_manifest_schema();
  check(schema.has_value(), "embedded manifest schema");
  if (!schema) return 4;
  CompareSession pair(ct::k0(), capture_run_static);
  check(pair.open(a, b, *schema), "pair A (EDF, 500 ms) / B (QRAM, 300 ms) opens");
  if (!pair.is_open()) return 4;
  check(pair.wait_ready(), "both run folders indexed");

  NullActions act;
  GuiParams gui;
  ViewModel shell;
  shell.state = GuiState::COMPARE;
  shell.selection = &act.selection;
  shell.gui = &gui;
  act.selection.tracks = {2};
  ComparePanel panel;
  std::int64_t wall = 1'000'000;

  struct Shot {
    const char* name;
    CompareTab tab;
    Time t_us;
    bool truth;
    int view = 0;
  };
  const std::vector<Shot> shots{
      {"keys_en", CompareTab::KEYS, 0, false},
      {"summary_en", CompareTab::SUMMARY, 0, false},
      {"targets_en", CompareTab::TARGETS, 0, false},
      {"time_en_t06", CompareTab::TIME, 6'000'000, false},
      {"track_map", CompareTab::TIME, 14'000'000, true, 1},
      {"tracks", CompareTab::TIME, 20'000'000, false, 2},
  };
  const Strings str;
  for (const Shot& shot : shots) {
    if (mixed_kind_maps && shot.view != 1) continue;
    shell.truth_shown = shot.truth;
    pair.seek(shot.t_us, wall);
    panel.select_tab(shot.tab);
    panel.select_playback_view(shot.view);
    bool truth = false;
    const std::string err = h.frames(
        6,
        [&] {
          wall += 16'667;
          shell.wall_us = wall;
          pair.frame(shell, wall);
          truth = compare_window(str, full, sc, panel, pair, shell, act, theme);
        },
        prefix + "_" + shot.name + ".png");
    check(err.empty(), std::string("frame ") + shot.name + " written " + err);
    check(panel.tab() == shot.tab, std::string(shot.name) + ": the tab is in front");
    check(pair.report()->verdict.crn, std::string(shot.name) + ": banners CRN, POLICY_ONLY");
    if (shot.tab == CompareTab::TIME) {
      check(panel.sub_screens_drawn() == 2, std::string(shot.name) + ": two aligned views");
      check(pair.view(Side::A).t_disp_us == pair.view(Side::B).t_disp_us,
            std::string(shot.name) + ": both runs at t_disp = " + std::to_string(pair.view(Side::A).t_disp_us));
      check(pair.view(Side::A).t_disp_us == std::min<Time>(shot.t_us, pair.clock().t_end()),
            std::string(shot.name) + ": t_disp is the seek time");
      if (!shot.truth) check(!truth, std::string(shot.name) + ": observer view shows no truth overlay");
      if (mixed_kind_maps) {
        const auto& left = pair.view(Side::A).wedges;
        const auto& right = pair.view(Side::B).wedges;
        check(!left.empty() && std::ranges::all_of(left, [](const auto& w) { return w.kind.has_value(); }),
              "Baseline A names the job kind of each visible look");
        check(!right.empty() && std::ranges::none_of(right, [](const auto& w) { return w.kind.has_value(); }),
              "Candidate B omits the job kind of each visible look");
      }
    }
  }

  if (argc < 6 && !mixed_kind_maps) {
    const auto c = twin_folder("visual_C", 300'000,
                               ct::RunSpec{.policy = ct::Policy::VKB, .overload = "SHED-LOWEST", .build_config = "Debug"},
                               {"0.6", "88.125", "-102000", "5"}, tb);
    CompareSession warn(ct::k0());
    check(warn.open(a, c, *schema), "pair A (EDF) / C (VKB, SHED-LOWEST, Debug build) opens");
    warn.wait_ready();
    panel.select_tab(CompareTab::KEYS);
    const std::string err = h.frames(
        6,
        [&] {
          wall += 16'667;
          shell.wall_us = wall;
          warn.frame(shell, wall);
          compare_window(str, full, sc, panel, warn, shell, act, theme);
        },
        prefix + "_warnings_en.png");
    check(err.empty(), "warnings frame written " + err);
    check(panel.drawn_banners() == std::vector<std::string_view>{"DIFFERENT_BUILD", "NON_POLICY", "CRN"},
          "warnings: DIFFERENT_BUILD, NON_POLICY, CRN");
  }
  check(!h.shown_ever(), "the window was never shown and never took the foreground");
  if (argc >= 6) workspace_frames(h, prefix, replay_test::utf8(a), replay_test::utf8(b),
                                  argc == 7 ? std::filesystem::path(argv[6]) : std::filesystem::path{});
  std::printf("RESULT %s\n", failures == 0 ? "PASS" : "FAIL");
  return failures == 0 ? 0 : 4;
}
