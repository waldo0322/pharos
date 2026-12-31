// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/visual_harness.cpp: hidden-window check of the three editor screens (CH13 13.2.1 -
// 13.2.3). The shell core runs with the real editor service (test registry with the TV-RRM-027 test plug-ins, the
// stage-S3 adapter when the scenario unit is configured) and the fake run source; the window is created hidden and
// never shown, so it takes no focus from the desktop user. Each screen is drawn alone in the window, as a docked screen
// is, and the frame is written as PNG in English at these points:
//   READY after opening SCN-ARC-SINGLE (sections, target form, presets, preview; SETTINGS form; POLICY slots, table)
//   EDIT after three edits with errors (CFG_RANGE marks, highlighted fields, opened sections; rule 11 on POLICY)
//   RUNNING of the fake run at t >= 5 s (read only)
// A Catch2 program, so that the fixtures of the editor-model tests can be used.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "implot.h"

#include "core/utf8_path.hpp"
#include "gui/app/d3d_host.hpp"
#include "gui/app/gui_fonts.hpp"
#include "gui/app/gui_main.hpp"
#include "gui/app/png_writer.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/window.hpp"
#include "gui/display/draw/theme_style.hpp"
#include "gui/model/demo_services.hpp"
#include "gui/model/display_text.hpp"
#include "gui/model/shell_core.hpp"
#include "gui/panels/editor/policy_panel.hpp"
#include "gui/panels/editor/policy_view.hpp"
#include "gui/panels/editor/scenario_panel.hpp"
#include "gui/panels/editor/scenario_model.hpp"
#include "gui/panels/editor/settings_panel.hpp"
#include "unit/gui_editor_panels/panels_fixture.hpp"
#if defined(GUI_EDITOR_HAVE_SCENARIO)
#include "unit/gui_editor/world_stage.hpp"
#endif

#include "capture_environment.hpp"
#include "unit/gui_editor_panels/native_picker_capture.hpp"
#include "unit/gui_editor_panels/native_prompt_capture.hpp"

using namespace sim::gui;
namespace fs = std::filesystem;

namespace {

constexpr int kLogicalW = 640;
constexpr int kLogicalH = 1000;
constexpr int kPhaseFrames = 60 * 60;

// The shell core as the screens see it, together with the editor link (editor_link.hpp).
class LinkedShell final : public ShellActions, public editor_panels::EditorLink {
 public:
  LinkedShell(ShellCore& core, editor::EditorService& e) : core_(core), editor_(e) {}
  void raise(GuiEvent e, const UserEventArgs& a) override { core_.raise(e, a); }
  void set_speed(std::int64_t s) override { core_.set_speed(s); }
  void set_truth_shown(bool shown) override { core_.set_truth_shown(shown); }
  void set_selection(std::vector<sim::TrackId> t, std::vector<std::int64_t> g) override {
    core_.set_selection(std::move(t), std::move(g));
  }
  void open_screen(ScreenId id) override { core_.open_screen(id); }
  void copy_text(std::string exact) override { core_.copy_text(std::move(exact)); }
  editor_panels::EditorScreens editor_screens() override {
    return {&editor_, &edtest::test_registry(), &edtest::schema(), edtest::repo_root() / "scenarios"};
  }

 private:
  ShellCore& core_;
  editor::EditorService& editor_;
};

struct Harness {
  MainWindow window;
  D3dHost host;
  SteadyWallClock clock;
  std::unique_ptr<editor::EditorService> editor;
  FakeLauncher launcher{[] {
    FakeRunConfig c;
    c.t_end_us = 60'000'000;
    return c;
  }()};
  NoReplay replay;
  Session session;
  std::unique_ptr<ShellCore> core;
  std::unique_ptr<LinkedShell> link;
  std::unique_ptr<Panel> scenario = panels::make_scenario_panel();
  std::unique_ptr<Panel> settings = panels::make_settings_panel();
  std::unique_ptr<Panel> policy = panels::make_policy_panel();
  fs::path out;
  unsigned dpi = 96;
  int failures = 0;
  int written = 0;
  // Tree nodes and headers the next frames open or close, as (ID scope of the screen, "###<id>", open), through the
  // window's state storage; and whether the window scrolls to its end (the SCENARIO preview).
  struct Node {
    std::string scope;
    std::string id;
    bool open = true;
  };
  std::vector<Node> opened;
  bool scroll_bottom = false;
  // Document edits made as a screen makes them: queued inside the next frame, then one EDIT_VALUE (the editor drops
  // edits queued before its poll at the start of a frame).
  std::vector<editor::DocEditFn> pending;

  void frame(ScreenId id, const std::string& capture = {}) {
    window.pump();
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    core->begin_frame(clock.now_us());
    if (!pending.empty()) {
      for (editor::DocEditFn& fn : pending) editor->queue_edit(std::move(fn));
      pending.clear();
      core->raise(GuiEvent::EDIT_VALUE, UserEventArgs{});
    }
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    const ScreenInfo& info = screen_info(id);
    const std::string name = std::string(core->strings().tr(info.title_key)) + "###" + std::string(info.token);
    if (ImGui::Begin(name.c_str(), nullptr, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                                ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
      for (const Node& n : opened) {
        ImGui::PushID(n.scope.c_str());
        ImGui::GetStateStorage()->SetInt(ImGui::GetID(n.id.c_str()), n.open ? 1 : 0);
        ImGui::PopID();
      }
      PanelContext ctx{core->view(), core->strings(), *link, id, static_cast<float>(dpi / 96.0), false};
      Panel& p = id == ScreenId::SCENARIO ? *scenario : id == ScreenId::SETTINGS ? *settings : *policy;
      p.draw(ctx);
      ImGui::SetScrollY(scroll_bottom ? ImGui::GetScrollMaxY() : 0.0f);
    }
    ImGui::End();
    core->end_frame();
    ImGui::Render();
    const float clear[4] = {0.06f, 0.06f, 0.07f, 1.0f};
    host.begin_frame(clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    if (!capture.empty()) {
      std::vector<std::uint8_t> px;
      unsigned w = 0, h = 0;
      const fs::path file = out / sim::core::path_from_utf8(capture);
      std::string err = "read-back failed";
      if (host.read_back(&px, &w, &h)) err = write_png_bgra(utf8_from_wide(file.wstring()), px, w, h);
      if (err.empty()) {
        ++written;
        std::printf("  wrote %s (%u x %u)\n", capture.c_str(), w, h);
      } else {
        ++failures;
        std::printf("  FAIL %s: %s\n", capture.c_str(), err.c_str());
      }
    }
    host.present(0);
    Sleep(16);
  }

  bool until(const char* what, const std::function<bool()>& cond) {
    for (int i = 0; i < kPhaseFrames; ++i) {
      frame(ScreenId::SCENARIO);
      if (cond()) return true;
    }
    std::printf("  FAIL: %s not reached (state %s)\n", what, std::string(to_token(core->state())).c_str());
    ++failures;
    return false;
  }
  // A few frames for a screen to settle, then capture the frame.
  void capture(ScreenId id, const std::string& name) {
    const std::string token(screen_info(id).token);
    for (int i = 0; i < 4; ++i) frame(id);
    frame(id, "editor_panels_" + name + "_" + token + "_en.png");
  }
};

}  // namespace

TEST_CASE("visual check of SCENARIO, SETTINGS and POLICY in a hidden window", "[gui_editor_panels][visual]") {
  Harness h;
  h.out = fs::path(EDITOR_PANELS_VISUAL_OUT_U8);
  std::error_code ec;
  fs::create_directories(h.out, ec);
  const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
  enable_per_monitor_dpi();
  REQUIRE(h.window.create(L"PHAROS editor screens check", kLogicalW, kLogicalH, false));
  REQUIRE(h.host.create(h.window.hwnd()));
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImPlot::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  ImFont* font = build_screen_font(load_font_resource(kResBaseFont), load_font_resource(kResHangulFont));
  REQUIRE(font != nullptr);
  io.FontDefault = font;
  h.dpi = h.window.dpi();
  apply_style(h.dpi, 1.0, Theme::DARK);
  display::apply_theme_colors(ImGui::GetStyle(), Theme::DARK);
  display::apply_plot_colors(ImPlot::GetStyle(), Theme::DARK);
  ImGui_ImplWin32_Init(h.window.hwnd());
  ImGui_ImplDX11_Init(h.host.device(), h.host.context());

  editor::EditorConfig cfg = edtest::editor_config();
#if defined(GUI_EDITOR_HAVE_SCENARIO)
  const edtest::WorldScenarioStage stage(edtest::schema(), std::string(edtest::kVersion));
  cfg.scenario_stage = &stage;
#endif
  h.editor = std::make_unique<editor::EditorService>(cfg);
  h.core = std::make_unique<ShellCore>(h.clock, *h.editor, h.launcher, h.replay, h.session);
  h.link = std::make_unique<LinkedShell>(*h.core, *h.editor);

  std::puts("editor screens visual check");
  UserEventArgs open;
  open.path = edtest::utf8(edtest::scenario_file("scn_arc_single"));
  h.core->raise(GuiEvent::OPEN_SCENARIO, open);
  if (h.until("READY", [&] { return h.core->state() == GuiState::READY; })) {
    h.opened = {{"scenario", "###sec_target"}};
    h.editor->setup_page = editor::SetupPage::Flights;
    h.capture(ScreenId::SCENARIO, "1_ready");
    h.scroll_bottom = true;
    h.capture(ScreenId::SCENARIO, "1_ready_preview");
    h.scroll_bottom = false;
    h.editor->setup_page = editor::SetupPage::Audit;
    h.capture(ScreenId::SETTINGS, "1_ready");
    h.capture(ScreenId::POLICY, "1_ready");
  }

  // Two edits with errors: range violations of a scenario key and of a settings key (TV-SCN-012 #8).
  const auto invalid = [&] {
    return h.core->state() == GuiState::EDIT && h.editor->last_validation() != nullptr &&
           !h.editor->last_validation()->valid && !h.editor->validating();
  };
  h.pending.push_back([](editor::ScenarioDoc& d) { return d.set_value("run.end_us", "0"); });
  h.pending.push_back([](editor::ScenarioDoc& d) { return d.set_value("radar_control.pfa_lin", "1"); });
  h.opened.clear();
  if (h.until("EDIT with range errors", invalid)) {
    h.editor->setup_page = editor::SetupPage::Run;
    h.capture(ScreenId::SETTINGS, "2_duration_errors");
    h.editor->setup_page = editor::SetupPage::Radar;
    h.capture(ScreenId::SETTINGS, "2_radar_errors");
  }
  // Withhold K and request a band count different from the class count (CFG_COMBINATION rule 11, S2).
  h.pending.push_back([](editor::ScenarioDoc& d) { return d.set_value("run.end_us", "180000000"); });
  h.pending.push_back([](editor::ScenarioDoc& d) { return d.revert("radar_control.pfa_lin"); });
  h.pending.push_back([](editor::ScenarioDoc& d) { return d.set_value("radar_control.policy_may_change", "[]"); });
  h.pending.push_back([](editor::ScenarioDoc& d) { return d.set_value("alg.edf.aircraft.k", "[1]"); });
  if (h.until("EDIT with rule 11", [&] {
        if (!invalid()) return false;
        for (const auto& m : h.editor->last_validation()->messages) {
          if (m.rule == "CFG_COMBINATION") return true;
        }
        return false;
      })) {
    h.capture(ScreenId::POLICY, "2_errors");
  }

  // Back to a valid file, then a run of the fake source.
  h.pending.push_back([](editor::ScenarioDoc& d) { return d.set_value("alg.edf.aircraft.k", "[2]"); });
  h.pending.push_back([](editor::ScenarioDoc& d) { return d.revert("radar_control.policy_may_change"); });
  if (h.until("valid again", [&] { return h.editor->last_validation() != nullptr && h.editor->last_validation()->valid; })) {
    const fs::path saved = fs::path(edtest::scratch("visual")) / "scn_visual.toml";
    UserEventArgs save;
    save.path = edtest::utf8(saved);
    save.text = "SCN-VISUAL-1";
    h.core->raise(GuiEvent::SAVE, save);
    if (h.until("READY after save", [&] { return h.core->state() == GuiState::READY; })) {
      h.core->set_speed(10000);
      h.core->raise(GuiEvent::START, {});
      if (h.until("RUNNING at t >= 5 s", [&] {
            return h.core->state() == GuiState::RUNNING && h.core->view().head != nullptr &&
                   h.core->view().head->t_us >= 5'000'000;
          })) {
        h.capture(ScreenId::SCENARIO, "3_running");
        h.capture(ScreenId::SETTINGS, "3_running");
      }
      UserEventArgs stop;
      stop.confirm = UserEventArgs::Answer::YES;
      h.core->raise(GuiEvent::STOP, stop);
      (void)h.until("ABORTED", [&] { return h.core->state() == GuiState::ABORTED; });
    }
  }
  const bool hidden = !h.window.visible();
  h.core->session().reset();
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImPlot::DestroyContext();
  ImGui::DestroyContext();
  h.host.destroy();
  h.window.destroy();
  if (com) CoUninitialize();
  std::printf("%d PNG written, %d failures, window never shown: %s\n", h.written, h.failures, hidden ? "yes" : "no");
  CHECK(h.failures == 0);
  CHECK(h.written == 9);
  CHECK(hidden);
}

namespace {

// Use the application's Win32/D3D loop, shell and real editor. These checks exercise Setup without
// depending on a simulated observation or transferring keyboard focus to a desktop window.
class SetupServices final : public IGuiServices, private IRunLauncher {
 public:
  SetupServices(fs::path templates,std::optional<std::int64_t>& launch_speed, std::string& launch_root,
                std::int64_t debounce_us = 0)
      : templates_(std::move(templates)), launch_speed_(launch_speed), launch_root_(launch_root) {
    auto cfg = edtest::editor_config();
    cfg.debounce_us = debounce_us;
#if defined(GUI_EDITOR_HAVE_SCENARIO)
    cfg.scenario_stage = &world_;
#endif
    editor_ = std::make_unique<editor::EditorService>(std::move(cfg));
  }
  IEditorService& editor() override { return *editor_; }
  IRunLauncher& launcher() override { return *this; }
  EngineSession::RunFn make_run(const StartRequest& req) override {
    launch_speed_ = req.speed_pm;
    launch_root_ = req.out_root;
    return launcher_.make_run(req);
  }
  IReplayService* retained_run = nullptr;
  IReplayService& replay() override { return retained_run ? *retained_run : replay_; }
  void attach(ShellCore& shell) override {
    shell.set_editor_screens({editor_.get(), &edtest::test_registry(), &edtest::schema(), templates_});
  }
 private:
#if defined(GUI_EDITOR_HAVE_SCENARIO)
  edtest::WorldScenarioStage world_{edtest::schema(),std::string(edtest::kVersion)};
#endif
  fs::path templates_;
  std::optional<std::int64_t>& launch_speed_;
  std::string& launch_root_;
  FakeLauncher launcher_{FakeRunConfig{}};
  NoReplay replay_;
  std::unique_ptr<editor::EditorService> editor_;
};

// Activate controls through ImGui keyboard navigation. The window's live ID seed accounts for
// size-specific docking trees and gives the same action as pressing Space on the focused item.
void activate_setup_control(std::string_view window_fragment, const char* label, const char* scope = nullptr) {
  for (auto* window : GImGui->Windows) {
    const std::string_view name = window->Name;
    if (!window->WasActive || name.find(window_fragment) == name.npos) continue;
    if (window_fragment == "/upper_" && name.find("/upper-content") != name.npos) continue;
    if (window_fragment == "/lower_" && name.find("/lower-content") != name.npos) continue;
    ImGui::ActivateItemByID(scope ? ImHashStr(label,0,window->GetID(scope)) : window->GetID(label));
    return;
  }
  FAIL("Expected an active window containing " << window_fragment << " for " << label);
}

void activate_scenario_item(const char* section,const char* label,int row = -1) {
  const auto token = "###" + std::string(screen_info(ScreenId::SCENARIO).token);
  auto id = ImHashStr("scenario",0,ImHashStr(token.c_str()));
  if (*section) id = ImHashStr(section,0,id);
  if (row >= 0) id = ImHashData(&row,sizeof(row),id);
  ImGui::ActivateItemByID(ImHashStr(label,0,id));
}

void activate_setup_menu(const char* label) {
  auto* bar = ImGui::FindWindowByName("##MainMenuBar");
  REQUIRE(bar);
  ImGui::ActivateItemByID(ImHashStr(label,0,bar->GetID("##MenuBar")));
}

void activate_menu_item(const char* label) {
  REQUIRE_FALSE(GImGui->OpenPopupStack.empty());
  auto* menu = GImGui->OpenPopupStack.back().Window;
  REQUIRE(menu);
  ImGui::ActivateItemByID(menu->GetID(label));
}

void open_policy_selector(int layer) {
  const auto token = "###" + std::string(screen_info(ScreenId::POLICY).token);
  const auto slots = ImHashStr("##slots",0,ImHashStr("policy",0,ImHashStr(token.c_str())));
  ImGui::ActivateItemByID(ImHashStr("##item",0,ImHashData(&layer,sizeof(layer),slots)));
}

void activate_editor_item(ScreenId screen,const char* panel,const char* label,const char* section = "") {
  const auto token = "###" + std::string(screen_info(screen).token);
  auto seed = ImHashStr(panel,0,ImHashStr(token.c_str()));
  if (*section) seed = ImHashStr(section,0,seed);
  ImGui::ActivateItemByID(ImHashStr(label,0,seed));
}

struct SetupTestDirectory {
  fs::path path;
  SetupTestDirectory() {
    const auto prefix = "pharos-setup-" + std::to_string(GetCurrentProcessId()) + "-";
    for (unsigned suffix = 0;; ++suffix) {
      path = fs::temp_directory_path() / (prefix + std::to_string(suffix));
      if (fs::create_directory(path)) break;
    }
  }
  ~SetupTestDirectory() { std::error_code ec; fs::remove_all(path,ec); }
};

struct SetupCapture {
  std::string filename, expected;
  std::function<void(ShellCore&)> open;
};

class SetupWalkthrough final : public IGuiScript {
 public:
  SetupWalkthrough(fs::path dir, fs::path templates,bool large_text = false) : directory_(std::move(dir)), templates_(std::move(templates)) {
    using Page = editor::SetupPage;
    const auto select_encounter = [this](ShellCore& core) {
      auto* editor = core.editor_screens().editor;
      const auto* result = editor->last_validation();
      REQUIRE(result);
      const auto finding = std::find_if(result->messages.begin(),result->messages.end(),
          [](const auto& message){ return message.t_us == 145550000; });
      REQUIRE(finding != result->messages.end());
      REQUIRE(editor->preview());
      const auto& aircraft = editor->preview()->targets;
      const auto member = std::find_if(aircraft.begin(),aircraft.end(),
          [&](const auto& target){ return target.target_id == finding->target_id; });
      REQUIRE(member != aircraft.end());
      selected_member_ = member->label;
      Destination to{ScreenId::SCENARIO,DestinationKind::SCREEN,sim::gui::editor::destination(Page::Overview).name};
      to.time_us = finding->t_us;
      to.target_id = finding->target_id;
      core.reveal(std::move(to));
    };
    const auto expand_findings = [](ShellCore&){
      auto& tables = GImGui->Tables;
      for (int i = 0; i < tables.GetMapSize(); ++i) {
        const auto* table = tables.TryGetMapData(i);
        if (!table || !table->OuterWindow || table->LastFrameActive < GImGui->FrameCount - 1 ||
            std::string_view(table->OuterWindow->Name).find("/findings") == std::string_view::npos) continue;
        ImGui::ActivateItemByID(ImHashStr("###Targets closer than the minimum separation (34)",0,ImHashStr("SCN_MINSEP",0,table->ID)));
        return;
      }
      FAIL("Expected the grouped Input checks table");
    };
    if (large_text) {
      steps_.push_back({"chooser","100 targets sharing one antenna",{}});
      steps_.push_back({"large-example","SCN-LOAD-BASE",[](ShellCore& c){c.open_example(true);}});
      steps_.push_back({"large-selected-flight","Edit source group",select_encounter});
      steps_.push_back({"large-site","Face tilt",[](ShellCore& c){
        c.reveal({ScreenId::SETTINGS,DestinationKind::SCREEN,editor::destination(Page::Site).name});
      }});
      steps_.push_back({"large-group","Group name",[](ShellCore& c){
        c.reveal({ScreenId::SCENARIO,DestinationKind::FIELD,"target_group[ac].name"});
      }});
      steps_.push_back({"large-findings","SCN-LOAD-BASE",expand_findings});
      steps_.push_back({"large-slant-range","Slant range",[](ShellCore& c){
        c.reveal({ScreenId::SCENARIO,DestinationKind::FIELD,"target_group[ac].slant_range_m"});
      }});
      steps_.push_back({"large-appearance-time","Appearance time",[](ShellCore& c){
        c.reveal({ScreenId::SCENARIO,DestinationKind::FIELD,"target_group[ac].spawn_us"});
      }});
      return;
    }
    steps_.push_back({"chooser","100 targets sharing one antenna",{}});
    steps_.push_back({"startup","Output destination",[](ShellCore& c){ c.open_screen(ScreenId::RUN_CONTROL); }});
    steps_.push_back({"cancel-startup","Follow one target",[](ShellCore&){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true);
    }});
    steps_.push_back({"reopen-startup","Output destination",[](ShellCore& c){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);
      c.open_screen(ScreenId::RUN_CONTROL);
    }});
    steps_.push_back({"startup-destination","launch-destination",[](ShellCore&){
      activate_setup_control("Run preferences","##root");
    }});
    steps_.push_back({"startup-paused","Start paused",[](ShellCore&){ activate_setup_control("Run preferences","Start paused"); }});
    steps_.push_back({"startup-speed","Maximum",[](ShellCore&){ activate_setup_control("Run preferences","##starting-speed"); }});
    steps_.push_back({"chosen-speed","Maximum",[](ShellCore&){ activate_setup_control("##Combo_00","Maximum"); }});
    steps_.push_back({"applied-startup","Follow one target",[](ShellCore&){ activate_setup_control("Run preferences","Apply"); }});
    steps_.push_back({"example","SCN-LOAD-BASE",[](ShellCore& c){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);
      c.open_example(true);
    }});
    steps_.push_back({"supplied-policy","This run only",[](ShellCore& c){
      c.reveal({ScreenId::POLICY,DestinationKind::SCREEN,editor::destination(Page::Policy).name});
    }});
    steps_.push_back({"setup-example-recording-changed","Recording level changed on a read-only example.",[](ShellCore& c){
      c.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("logging.level","\"L2\""));
      c.reveal({ScreenId::SETTINGS,DestinationKind::FIELD,"logging.level"});
    }});
    steps_.push_back({"example-copy-prompt","New scenario ID",[](ShellCore&){
      activate_setup_control("Experiment overview###","Save scenario copy...","##setup-launch");
    }});
    steps_.push_back({"cancel-example-copy","Recording level changed on a read-only example.",[](ShellCore&){
      activate_setup_control("Save scenario copy###save_copy","Cancel");
    }});
    steps_.push_back({"reverted-example-recording","Ready to run",[](ShellCore&){
      activate_setup_control("Experiment overview###","Revert to saved","##setup-launch");
    }});
    steps_.push_back({"supplied-duration-changed","Duration changed on a read-only example.",[](ShellCore& c){
      c.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("run.end_us","179500000"));
      c.reveal({ScreenId::SETTINGS,DestinationKind::FIELD,"run.end_us"});
    }});
    steps_.push_back({"supplied-two-settings-changed","2 settings changed on a read-only example.",[](ShellCore& c){
      c.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("logging.level","\"L2\""));
    }});
    steps_.push_back({"reverted-two-settings","Ready to run",[](ShellCore&){
      activate_setup_control("Experiment overview###","Revert to saved","##setup-launch");
    }});
    steps_.push_back({"policy-after-revert","Components",[](ShellCore& c){
      c.reveal({ScreenId::POLICY,DestinationKind::SCREEN,editor::destination(Page::Policy).name});
    }});
    steps_.push_back({"multi-layer-policy","Maneuver-state revisit",[](ShellCore& c){
      UserEventArgs override;
      override.field = UserEventArgs::RunField::POLICY;
      override.policy_plugins = std::vector<std::string>{"ALG-MWMR-v1"};
      c.raise(GuiEvent::EDIT_VALUE,override);
    }});
    steps_.push_back({"restore-example-policy","Flight paths",[](ShellCore& c){
      UserEventArgs restore;
      restore.field = UserEventArgs::RunField::POLICY;
      c.raise(GuiEvent::EDIT_VALUE,restore);
      c.reveal({ScreenId::SCENARIO,DestinationKind::SCREEN,editor::destination(Page::Overview).name});
    }});
    steps_.push_back({"form-before-find","Group name",[](ShellCore&){
      activate_setup_control("/upper_","Targets","Section tabs");
    }});
    steps_.push_back({"find-checks-from-form","ac-7",[this](ShellCore& c){ find_from_form(c); }});
    steps_.push_back({"reset-checks","Find finding or setting",[](ShellCore&){
      auto* input = ImGui::GetInputTextState(ImGui::GetActiveID());
      REQUIRE(input);
      input->SelectAll();
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Backspace,true);
    }});
    for (auto page : {Page::Flights,Page::Search,Page::Details,Page::Presets,Page::Site,Page::AircraftModels,
                      Page::Radar,Page::Tracking,Page::Classes,Page::Evaluation,Page::Policy,Page::Recording,Page::Audit}) {
      const auto dest = editor::destination(page);
      steps_.push_back({"page-"+std::to_string(static_cast<unsigned>(page)),dest.name,[dest](ShellCore& c){
        c.reveal({dest.screen,DestinationKind::SCREEN,dest.name});
      }});
    }
    steps_.push_back({"hidden-tracker-field","Show reference settings",[](ShellCore& c){
      c.reveal({ScreenId::SETTINGS,DestinationKind::FIELD,"tracker.gate.gamma"});
    }});
    steps_.push_back({"focus-form-for-audit","Show reference settings",[](ShellCore&){
      // Leave the field's native text editor before invoking the workspace shortcut.
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true);
    }});
    steps_.push_back({"find-audit-from-form","Gate threshold",[this](ShellCore& c){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);
      find_from_form(c);
    }});
    steps_.push_back({"findings-before-jump","Find finding or setting",[](ShellCore& c){ c.reveal({ScreenId::EVENTS}); }});
    steps_.push_back({"expanded-separation-findings","comes closer than the minimum separation",expand_findings});
    steps_.push_back({"selected-separation-finding","Show target and time",[](ShellCore& c){
      const auto& messages = c.editor_screens().editor->last_validation()->messages;
      const auto warning = std::find_if(messages.begin(), messages.end(), [](const auto& m){return m.t_us == 145550000;});
      REQUIRE(warning != messages.end());
      const int row = static_cast<int>(warning - messages.begin());
      auto& tables = GImGui->Tables;
      for (int i = 0; i < tables.GetMapSize(); ++i) {
        const auto* table = tables.TryGetMapData(i);
        if (!table || !table->OuterWindow || table->LastFrameActive < GImGui->FrameCount - 1 ||
            table->ColumnsCount != 3 || std::string_view(table->OuterWindow->Name).find("/findings") == std::string_view::npos) continue;
        ImGui::ActivateItemByID(ImHashStr("##severity", 0, ImHashData(&row, sizeof row, ImHashStr("SCN_MINSEP",0,table->ID))));
        return;
      }
      FAIL("Expected the visible Input checks table");
    }});
    steps_.push_back({"warning-time","Edit source group",select_encounter});
    steps_.push_back({"choose-coverage-and-cues","Coverage and cues",[](ShellCore&){activate_scenario_item("preview","##preview_plot");}});
    steps_.push_back({"coverage-and-cues","Time (s)",[](ShellCore&){activate_menu_item("Coverage and cues");}});
    steps_.push_back({"choose-estimated-workload","Estimated utilization",[](ShellCore&){activate_scenario_item("preview","##preview_plot");}});
    steps_.push_back({"estimated-workload","Estimated requested utilization",[](ShellCore&){activate_menu_item("Estimated utilization");}});
    steps_.push_back({"choose-flight-paths","Flight paths",[](ShellCore&){activate_scenario_item("preview","##preview_plot");}});
    steps_.push_back({"flight-paths","Visible paths",[](ShellCore&){activate_menu_item("Flight paths");}});
    steps_.push_back({"visible-paths","paths visible",[](ShellCore&){activate_scenario_item("preview","Visible paths...");}});
    steps_.push_back({"close-visible-paths","Visible paths",[](ShellCore&){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true);
    }});
    steps_.push_back({"expanded-preview","Planned path",[](ShellCore&){ ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false); activate_setup_control("/upper_","###expand"); }});
    steps_.push_back({"restored-preview","Planned path",[](ShellCore&){ activate_setup_control("/upper_","###expand"); }});
    steps_.push_back({"source-group","Group name",[](ShellCore&){activate_scenario_item("preview","Edit source group");}});
    steps_.push_back({"return-to-aircraft","145.550",[](ShellCore&){
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt,true);
      ImGui::GetIO().AddKeyEvent(ImGuiKey_LeftArrow,true);
    }});
    steps_.push_back({"forward-to-group","Group name",[](ShellCore&){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_LeftArrow,false);
      ImGui::GetIO().AddKeyEvent(ImGuiKey_RightArrow,true);
    }});
    steps_.push_back({"expanded-form","Group name",[](ShellCore&){ activate_setup_control("/upper_","###expand"); }});
    steps_.push_back({"restored-form","Group name",[](ShellCore&){ activate_setup_control("/upper_","###expand"); }});
    steps_.push_back({"resumed-group-edit","Group name",[this](ShellCore&){
      auto* text = ImGui::GetInputTextState(group_widget_);
      REQUIRE(text);
      CHECK(std::string_view(text->TextA.Data) == group_name_);
    }});
    steps_.push_back({"restore-group-name","Group name",[this](ShellCore&){
      REQUIRE(ImGui::GetInputTextState(group_widget_));
    }});
    steps_.push_back({"preset-order","2 s starting period",[](ShellCore& c){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_RightArrow,false);
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt,false);
      c.editor_screens().editor->queue_edit([](editor::ScenarioDoc& d){return d.set_presets({"std_edf_cal_ladder","std_edf_cal_ladder_t2"});});
      c.raise(GuiEvent::EDIT_VALUE,{});
      c.reveal({ScreenId::SCENARIO,DestinationKind::PRESET,"std_edf_cal_ladder_t2"});
    }});
    steps_.push_back({"reordered-presets","2 s starting period",[](ShellCore&){
      activate_scenario_item("presets","Move up");
    }});
    steps_.push_back({"reserved-search","Reservation period",[](ShellCore& c){
      c.editor_screens().editor->queue_edit([](editor::ScenarioDoc& d){return d.set_presets({"std_edf_cal_ladder"});});
      c.raise(GuiEvent::EDIT_VALUE,{});
      c.reveal({ScreenId::SETTINGS,DestinationKind::FIELD,"models.MDL-RRM-SEARCH-v1"});
      c.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("models.MDL-RRM-SEARCH-v1","\"RESERVED\""));
    }});
    steps_.push_back({"scheduled-search","Dwells per frame",[](ShellCore& c){
      c.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("models.MDL-RRM-SEARCH-v1","\"SCHEDULED\""));
    }});
    steps_.push_back({"unknown-input","v3_unknown_test",[](ShellCore& c){
      c.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("run.v3_unknown_test","7"));
      c.reveal({ScreenId::SCENARIO,DestinationKind::FIELD,"run.v3_unknown_test"});
    }});
    steps_.push_back({"removed-input","0 errors",[](ShellCore& c){
      c.editor_screens().editor->queue_edit([](editor::ScenarioDoc& doc){return doc.revert("run.v3_unknown_test");});
      c.raise(GuiEvent::EDIT_VALUE,{});
    }});
    steps_.push_back({"recording-l2","L2",[](ShellCore& c){
      c.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("logging.level","\"L2\""));
      c.reveal({ScreenId::SETTINGS,DestinationKind::FIELD,"logging.level"});
    }});
    steps_.push_back({"recording-output-files","manifest.json",[this](ShellCore&){
      ImGui::ActivateItemByID(ImHashStr("Output files",0,ImHashStr("settings",0,recording_panel_)));
    }});
    steps_.push_back({"recording-copy","SCN-RECORDING-COPY",[this](ShellCore& c){
      UserEventArgs args;
      args.text = "SCN-RECORDING-COPY";
      args.path = edtest::utf8(templates_ / "recording-copy.toml");
      copy_path_ = args.path;
      c.raise(GuiEvent::SAVE,args);
    }});
    steps_.push_back({"reopened-recording","L2",[this](ShellCore& c){
      UserEventArgs args;
      args.path = copy_path_;
      c.raise(GuiEvent::OPEN_SCENARIO,args);
    }});
    steps_.push_back({"template-dialog","New scenario ID",[](ShellCore&){
      ImGui::ClearActiveID();
      auto& io = ImGui::GetIO();
      io.AddKeyEvent(ImGuiMod_Ctrl,true);
      io.AddKeyEvent(ImGuiKey_N,true);
    }});
    steps_.push_back({"ten-templates","300 targets sharing one antenna",[](ShellCore&){
      auto& io = ImGui::GetIO();
      io.AddKeyEvent(ImGuiKey_N,false);
      io.AddKeyEvent(ImGuiMod_Ctrl,false);
      activate_setup_control("Create scenario from template","###Template");
    }});
    steps_.push_back({"selected-template","One target on a constant-range arc",[](ShellCore&){ activate_setup_control("##Combo_00","One target on a constant-range arc"); }});
    steps_.push_back({"template-id","SCN-TEMPLATE-PREVIEW",[](ShellCore&){ activate_setup_control("Create scenario from template","##new-id"); }});
    steps_.push_back({"created-template","SCN-TEMPLATE-PREVIEW",[](ShellCore&){ activate_setup_control("Create scenario from template","Create"); }});
    steps_.push_back({"retry-template-dialog","New scenario ID",[](ShellCore&){
      ImGui::ClearActiveID();
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl,true);
      ImGui::GetIO().AddKeyEvent(ImGuiKey_N,true);
    }});
    steps_.push_back({"retry-template-id","SCN-RETRY-DRAFT",[](ShellCore&){
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl,false);
      ImGui::GetIO().AddKeyEvent(ImGuiKey_N,false);
      activate_setup_control("Create scenario from template","##new-id");
    }});
    steps_.push_back({"bad-template","Retry",[this](ShellCore&){
      edtest::write_text(templates_ / "scn_blair_t1.toml","[broken template");
      activate_setup_control("Create scenario from template","Create");
    }});
    steps_.push_back({"template-parser","Parser details",[](ShellCore&){
      activate_setup_control("Create scenario from template","Parser details");
    }});
    steps_.push_back({"template-repaired","Benchmark flight 1 of 6 (Blair et al.)",[this](ShellCore&){
      const auto name = "scn_blair_t1.toml";
      edtest::write_text(templates_ / name,edtest::read_text(edtest::repo_root() / "scenarios" / name));
      activate_setup_control("Create scenario from template","Retry");
    }});
    steps_.push_back({"template-cancel","SCN-TEMPLATE-PREVIEW",[](ShellCore&){
      activate_setup_control("Create scenario from template","Cancel");
    }});
    steps_.push_back({"reference-locked","Edit reference values",[](ShellCore& c){
      c.reveal({ScreenId::SETTINGS,DestinationKind::SCREEN,editor::destination(Page::Tracking).name});
    }});
    steps_.push_back({"reference-unlocked","Edit reference values",[](ShellCore&){
      activate_editor_item(ScreenId::SETTINGS,"settings","Edit reference values");
    }});
    steps_.push_back({"reference-defaults","Edit reference values",[](ShellCore&){
      activate_editor_item(ScreenId::SETTINGS,"settings","###show-reference");
    }});
    steps_.push_back({"individual-collection","Individual targets",[](ShellCore& c){
      c.reveal({ScreenId::SCENARIO,DestinationKind::FIELD,"target[t1].name"});
    }});
    steps_.push_back({"add-individual-target","Add target",[](ShellCore&){
      activate_scenario_item("target","Add target");
    }});
    steps_.push_back({"duplicate-target","Duplicate",[](ShellCore& c){activate_scenario_item("target",c.strings().tr("editor_panels.scenario.duplicate"));}});
    steps_.push_back({"duplicate-target-form","Benchmark flight",[](ShellCore& c){
      c.reveal({ScreenId::SCENARIO,DestinationKind::FIELD,"target[t3].preset"});
    }});
    steps_.push_back({"target-order-confirmation","Cancel",[](ShellCore& c){activate_scenario_item("target",c.strings().tr("editor_panels.scenario.move_up"));}});
    steps_.push_back({"cancel-order-change","Individual targets",[](ShellCore&){ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true);}});
    steps_.push_back({"delete-individual-target","Add target",[](ShellCore& c){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);
      activate_scenario_item("target",c.strings().tr("editor_panels.scenario.delete"));
    }});
    steps_.push_back({"group-collection","Target groups",[](ShellCore&){activate_scenario_item("","Target groups");}});
    steps_.push_back({"add-target-group","Group name",[](ShellCore&){activate_scenario_item("target_group","Add target group");}});
    steps_.push_back({"select-class-page","New class",[](ShellCore& c){c.reveal({ScreenId::SETTINGS,DestinationKind::SCREEN,editor::destination(Page::Classes).name});}});
    steps_.push_back({"new-class","Parent class",[](ShellCore&){activate_editor_item(ScreenId::SETTINGS,"settings","New class");}});
    steps_.push_back({"enter-class-name","captureclass",[](ShellCore&){activate_editor_item(ScreenId::SETTINGS,"settings","##new_class");}});
    steps_.push_back({"added-class","captureclass",[](ShellCore& c){activate_editor_item(ScreenId::SETTINGS,"settings",c.strings().tr("editor_panels.class.add"));}});
    steps_.push_back({"deleted-class","New class",[](ShellCore& c){
      activate_editor_item(ScreenId::SETTINGS,"settings",c.strings().tr("editor_panels.class.delete"),"captureclass");
    }});
    steps_.push_back({"policy-metadata-page","Components",[](ShellCore& c){c.reveal({ScreenId::POLICY,DestinationKind::SCREEN,editor::destination(Page::Policy).name});}});
    steps_.push_back({"plugin-metadata","Required plug-in API",[](ShellCore& c){
      c.reveal({ScreenId::POLICY,DestinationKind::FIELD,"policy.plugins"});
    }});
    steps_.push_back({"select-run-policy","This run only",[](ShellCore& c){c.select_run_policy();}});
    steps_.push_back({"observation-component-options","Observation requests",[](ShellCore&){ open_policy_selector(0); }});
    steps_.push_back({"close-observation-options","Components",[](ShellCore&){ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true);}});
    steps_.push_back({"admission-component-options","Admission and resources",[](ShellCore&){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);
      open_policy_selector(2);
    }});
    steps_.push_back({"close-admission-options","Components",[](ShellCore&){ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true);}});
    steps_.push_back({"policy-expanded","Components",[](ShellCore&){activate_setup_control("/upper_","###expand");}});
    steps_.push_back({"policy-restored","Components",[](ShellCore&){activate_setup_control("/upper_","###expand");}});
    steps_.push_back({"model-details-selected","Model information",[](ShellCore& c){c.reveal({ScreenId::SETTINGS,DestinationKind::FIELD,"models.MDL-RRM-SEARCH-v1"});}});
    steps_.push_back({"model-information","Model information",[](ShellCore&){activate_editor_item(ScreenId::SETTINGS,"settings","Model information");}});
    steps_.push_back({"dismiss-model-information","Model information",[](ShellCore&){ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true);}});
    steps_.push_back({"open-commented-scenario","SCN-RECORDING-COPY",[this](ShellCore& c){
      auto file = templates_ / "commented.toml";
      edtest::write_text(file,"# Measurement notes\n" + edtest::read_text(sim::core::path_from_utf8(copy_path_)));
      UserEventArgs a; a.path = edtest::utf8(file); a.confirm = UserEventArgs::Answer::YES;
      c.raise(GuiEvent::OPEN_SCENARIO,a);
    }});
    steps_.push_back({"edit-commented-scenario","Notes for this run",[](ShellCore& c){
      c.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("meta.title","\"Notes for this run\""));
    }});
    steps_.push_back({"launch-inputs","SCN-RECORDING-COPY",[this](ShellCore& c){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);
      UserEventArgs args;
      args.path = copy_path_;
      args.confirm = UserEventArgs::Answer::YES;
      c.raise(GuiEvent::OPEN_SCENARIO,args);
    }});
    steps_.push_back({"run-only-copy-source","918273645",[](ShellCore& c){
      UserEventArgs args;
      args.field = UserEventArgs::RunField::SEED; args.value = 918273645;
      c.raise(GuiEvent::EDIT_VALUE,args);
      c.editor_screens().editor->random_run_only = true;
      c.reveal({ScreenId::RUN_CONTROL,DestinationKind::FIELD,"###runctl_seed"});
    }});
    steps_.push_back({"pointer-over-other-row","918273645",[](ShellCore&){
      auto& tables = GImGui->Tables;
      for (int i = 0; i < tables.GetMapSize(); ++i) {
        auto* t = tables.TryGetMapData(i);
        if (!t || !t->OuterWindow || t->LastFrameActive < GImGui->FrameCount - 1 ||
            std::string_view(t->OuterWindow->Name).find("/findings") == std::string_view::npos) continue;
        const auto first_row = t->OuterRect.Min;
        ImGui::GetIO().AddMousePosEvent(first_row.x + 20, first_row.y + 2 * ImGui::GetTextLineHeight());
        return;
      }
      FAIL("Expected a visible findings table");
    }});
    steps_.push_back({"copy-away-from-table","918273645",[](ShellCore&){
      ImGui::GetIO().AddMousePosEvent(-FLT_MAX,-FLT_MAX);
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl,true);
      ImGui::GetIO().AddKeyEvent(ImGuiKey_C,true);
    }});
    steps_.push_back({"paste-into-findings","918273645",[](ShellCore&){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_C,false);
      ImGui::GetIO().AddKeyEvent(ImGuiKey_F,true);
    }});
    steps_.push_back({"restore-seed","20270202",[](ShellCore& c){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_V,false);
      ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl,false);
      UserEventArgs args;
      args.field = UserEventArgs::RunField::SEED; args.value = -1;
      c.raise(GuiEvent::EDIT_VALUE,args);
      c.editor_screens().editor->random_run_only = false;
      c.reveal({ScreenId::EVENTS});
    }});
    steps_.push_back({"launched-at-maximum","",[](ShellCore& c){
      c.raise(GuiEvent::START,{});
    }});
    steps_.push_back({"frozen-setup","Inputs used for this run",[](ShellCore& c){c.open_screen(ScreenId::SCENARIO);}});
    steps_.push_back({"file-menu","Exit",[](ShellCore& c){activate_setup_menu(c.strings().tr("menu.file.label"));}});
    steps_.push_back({"close-file-menu","Inputs used for this run",[](ShellCore&){ ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true); }});
    steps_.push_back({"view-menu","Theme",[](ShellCore& c){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);
      activate_setup_menu(c.strings().tr("menu.view.label"));
    }});
    steps_.push_back({"close-view-menu","Inputs used for this run",[](ShellCore&){ ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,true); }});
    steps_.push_back({"help-menu","Keyboard shortcuts",[](ShellCore&){
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);
      activate_setup_menu("###menu_help");
    }});
    steps_.push_back({"keyboard-shortcuts","Replay and Linked playback",[](ShellCore&){ activate_menu_item("Keyboard shortcuts"); }});
    steps_.push_back({"close-shortcuts","Inputs used for this run",[](ShellCore&){activate_setup_control("Keyboard shortcuts","Close");}});
    steps_.push_back({"reopen-help","Keyboard shortcuts",[](ShellCore&){activate_setup_menu("###menu_help");}});
    steps_.push_back({"about","Developed by",[](ShellCore& c){activate_menu_item(c.strings().tr("menu.help.about"));}});
    steps_.push_back({"about-repository","Source repository",[](ShellCore&){activate_setup_control("About PHAROS","Source repository");}});
    steps_.push_back({"about-copy","Citation",[](ShellCore&){activate_setup_control("About PHAROS","Copy version information");}});
  }
  void before_draw(ShellCore& core) override {
    if (frame_ == 2) ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape,false);
    if (steps_[index_].filename == "reset-checks" && frame_ == 2)
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Backspace,false);
    if (steps_[index_].filename == "restore-group-name" && (frame_ == 2 || frame_ == 3))
      ImGui::GetIO().AddKeyEvent(ImGuiKey_Enter,frame_ == 2);
    if (index_ == 0 && frame_ == 0) {
      auto& platform = ImGui::GetPlatformIO();
      platform.Platform_OpenInShellUserData = &opened_url_;
      platform.Platform_OpenInShellFn = [](ImGuiContext* context, const char* url) {
        *static_cast<std::string*>(context->PlatformIO.Platform_OpenInShellUserData) = url;
        return true;
      };
      platform.Platform_ClipboardUserData = &clipboard_;
      platform.Platform_GetClipboardTextFn = [](ImGuiContext* context) {
        return static_cast<std::string*>(context->PlatformIO.Platform_ClipboardUserData)->c_str();
      };
      platform.Platform_SetClipboardTextFn = [](ImGuiContext* context,const char* text) {
        *static_cast<std::string*>(context->PlatformIO.Platform_ClipboardUserData) = text;
      };
    }
    if (frame_++ == 0 && steps_[index_].open) steps_[index_].open(core);
    if (frame_ >= 4 && (steps_[index_].filename == "large-slant-range" ||
                        steps_[index_].filename == "large-appearance-time")) ImGui::SetNavCursorVisible(false);
    const bool metadata = steps_[index_].filename == "plugin-metadata";
    if ((metadata || steps_[index_].filename == "select-run-policy") && frame_ <= 4)
      for (auto* window : GImGui->Windows) if (window->WasActive && std::string_view(window->Name).find("/upper-content-") != std::string_view::npos)
        ImGui::SetScrollY(window,metadata ? window->ScrollMax.y : 0.f);
    if (frame_ == 3 && steps_[index_].filename == "enter-class-name") ImGui::GetIO().AddInputCharactersUTF8("captureclass");
    if (frame_ == 3 && steps_[index_].filename == "template-id") ImGui::GetIO().AddInputCharactersUTF8("SCN-TEMPLATE-PREVIEW");
    if (frame_ == 3 && steps_[index_].filename == "retry-template-id") ImGui::GetIO().AddInputCharactersUTF8("SCN-RETRY-DRAFT");
    if (frame_ == 4 && steps_[index_].filename == "paste-into-findings") {
      ImGui::GetIO().AddKeyEvent(ImGuiKey_F,false);
      ImGui::GetIO().AddKeyEvent(ImGuiKey_V,true);
    }
    if (steps_[index_].filename == "find-checks-from-form" || steps_[index_].filename == "find-audit-from-form") {
      if (frame_ == 3) {
        ImGui::GetIO().AddKeyEvent(ImGuiKey_F,false);
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl,false);
      }
      if (frame_ == 4) ImGui::GetIO().AddInputCharactersUTF8(
          steps_[index_].filename == "find-checks-from-form" ? "ac-7" : "gate.gamma");
    }
    if (steps_[index_].filename == "startup-destination") {
      auto& io = ImGui::GetIO();
      if (frame_ == 3) { io.AddKeyEvent(ImGuiMod_Ctrl,true); io.AddKeyEvent(ImGuiKey_A,true); }
      if (frame_ == 4) { io.AddKeyEvent(ImGuiKey_A,false); io.AddKeyEvent(ImGuiMod_Ctrl,false); }
      if (frame_ == 5) io.AddInputCharactersUTF8(edtest::utf8(templates_ / "launch-destination").c_str());
    }
    ImGui::LogToBuffer(0);
  }
  std::string after_draw(ShellCore& core,const ShellUi& ui,ImFont*) override {
    const auto owner = ui.source();
    const auto kind = owner.kind == SourceKind::RetainedRun ? SourceKind::LiveRun : owner.kind;
    const auto key = "Setup/3/" + std::string(screen_info(ScreenId::SETTINGS).token) + "/" +
        std::to_string(static_cast<int>(kind)) + "/" + std::to_string(owner.serial) + "/" +
        std::to_string(static_cast<int>(owner.side)) + "/" + (kind == SourceKind::LiveRun ? std::string{} : owner.folder);
    recording_panel_ = ImHashStr(key.c_str());
    const std::string rendered = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
    if (frame_ < 5 || (core.validating() && frame_ < 1200)) return {};
    const auto& step = steps_[index_];
    if (rendered.find(step.expected) == rendered.npos && frame_ < 25) return {};
    if (step.filename == "launched-at-maximum" && core.state() != GuiState::PAUSED && frame_ < 300) return {};
    INFO(step.filename);
    if (step.filename == "launched-at-maximum") {
      CHECK(core.state() == GuiState::PAUSED);
      CHECK_FALSE(core.starting_speed().has_value());
    }
    CHECK(rendered.find(step.expected) != rendered.npos);
    if (step.filename == "example-copy-prompt") {
      const auto* dialog = ImGui::FindWindowByName("Save scenario copy###save_copy");
      REQUIRE(dialog);
      const auto center = dialog->Rect().GetCenter();
      const auto viewport_center = ImGui::GetMainViewport()->GetCenter();
      CHECK(ImAbs(center.x - viewport_center.x) <= 1.f);
      CHECK(ImAbs(center.y - viewport_center.y) <= 1.f);
    }
    if (step.filename == "large-example" || step.filename == "large-selected-flight") {
      ImGuiWindow* upper = nullptr;
      ImGuiWindow* lower = nullptr;
      for (auto* window : GImGui->Windows) {
        if (!window->Active) continue;
        const std::string_view name = window->Name;
        if (name.find("/upper-content-") != name.npos) upper = window;
        if (name.find("/lower-content-") != name.npos) lower = window;
      }
      REQUIRE(upper);
      REQUIRE(lower);
      CHECK(upper->Pos.y + upper->Size.y <= lower->Pos.y);
      CHECK(lower->Size.y > 2 * ImGui::GetTextLineHeight());
      const float extent = lower->ContentSize.y + 2 * lower->WindowPadding.y;
      if (extent > lower->InnerRect.GetHeight() + 1.f) CHECK(lower->ScrollMax.y > 0.f);
      else CHECK(lower->ScrollMax.y <= 1.f);
      CHECK(rendered.find("Run settings") != rendered.npos);
    }
    if (step.filename == "chooser") {
      CHECK(rendered.find("Each job holds the antenna until it finishes.") != rendered.npos);
      CHECK(rendered.find("from its first looks to its tracking results.") != rendered.npos);
    }
    if (step.filename == "hidden-tracker-field") {
      REQUIRE(core.navigation);
      CHECK_FALSE(core.navigation->pending);
      auto* widget_window = GImGui->NavWindow;
      REQUIRE(widget_window);
      CHECK(GImGui->NavId != 0);
      CHECK(ui.window_name(ScreenId::SETTINGS) == widget_window->Name);
      CHECK(widget_window->RootWindow->DockTabIsVisible);
      CHECK(widget_window->InnerClipRect.Contains(ImGui::WindowRectRelToAbs(widget_window,widget_window->NavRectRel[0]).GetCenter()));
    }
    if (step.filename == "unknown-input") {
      CHECK(rendered.find("Unrecognized input.") != rendered.npos);
      CHECK(rendered.find("Review input") != rendered.npos);
      CHECK(rendered.find("Remove input") != rendered.npos);
      CHECK(rendered.find("Unavailable") != rendered.npos);
      CHECK(rendered.find("Pending") == rendered.npos);
    }
    if (step.filename == "find-checks-from-form" || step.filename == "find-audit-from-form") {
      REQUIRE(GImGui->NavWindow);
      CHECK(std::string_view(GImGui->NavWindow->Name).find("/findings") != std::string_view::npos);
      REQUIRE(GImGui->InputTextState.ID != 0);
      CHECK(GImGui->ActiveId == GImGui->InputTextState.ID);
      CHECK(core.editor_screens().editor->setup_page == search_page_);
      CHECK(core.editor_screens().editor->inspected_path == search_selection_);
    }
    if (step.filename.ends_with("component-options") || step.filename == "visible-paths" || step.filename == "model-information")
      CHECK_FALSE(GImGui->OpenPopupStack.empty());
    if (step.filename == "added-class" || step.filename == "deleted-class") {
      REQUIRE(core.editor_screens().editor->doc());
      CHECK((core.editor_screens().editor->doc()->find("track_class.captureclass") != nullptr) == (step.filename == "added-class"));
    }
    if (step.filename == "reordered-presets")
      CHECK(core.editor_screens().editor->doc()->presets() == std::vector<std::string>{"std_edf_cal_ladder_t2","std_edf_cal_ladder"});
    if (step.filename == "source-group") {
      group_widget_ = GImGui->ActiveId;
      CHECK(group_widget_ != 0);
      const auto* field = ImGui::GetInputTextState(group_widget_);
      REQUIRE(field);
      group_name_ = field->TextA.Data;
    }
    if (step.filename == "restore-group-name")
      CHECK(core.editor_screens().editor->doc()->element_by_name(editor::Section::GROUP,group_name_).has_value());
    if (step.filename == "run-only-copy-source") {
      const auto* editor = core.editor_screens().editor;
      CHECK(editor->inspected_path == "run.master_seed");
      REQUIRE(editor->doc()->find("run.master_seed"));
      CHECK(editor->doc()->find("run.master_seed")->as_int() != 918273645);
    }
    if (step.filename == "copy-away-from-table") CHECK(clipboard_ == "918273645");
    if (step.filename == "paste-into-findings") {
      REQUIRE(GImGui->NavWindow);
      CHECK(std::string_view(GImGui->NavWindow->Name).find("/findings") != std::string_view::npos);
      const auto& state = GImGui->InputTextState;
      REQUIRE(state.TextA.Data);
      CHECK(std::string_view(state.TextA.Data) == "918273645");
    }
    if (step.filename.starts_with("expanded-") && step.filename != "expanded-separation-findings") {
      bool visible_lower = false;
      for (const auto* window : GImGui->Windows)
        if (window->Active && std::string_view(window->Name).find("/lower-content-") != std::string_view::npos) visible_lower = true;
      CHECK_FALSE(visible_lower);
    }
    if (step.filename == "restored-form") CHECK(GImGui->ActiveId == group_widget_);
    if (step.filename == "about-repository") CHECK(opened_url_ == "https://github.com/waldo0322/pharos");
    if (step.filename == "about-copy") {
      CHECK(rendered.find("Version information copied.") != rendered.npos);
      for (const char* expected : {"Developed by  Jinsoo Park", "Contact  waldo0322@gmail.com", "Jinsoo Park, Wonyeong Lee, and Jinkyu Lee,",
          "Scheduling,\" manuscript under review, 2026.", "Report the version with the citation: PHAROS version ",
          ", build ", "https://github.com/waldo0322/pharos"})
        CHECK(clipboard_.find(expected) != std::string::npos);
    }
    if (step.filename == "resumed-group-edit") {
      REQUIRE(GImGui->ActiveId == group_widget_);
      const auto* field = ImGui::GetInputTextState(group_widget_);
      REQUIRE(field);
      CHECK(std::string_view(field->TextA.Data) == group_name_);
    }
    if (step.filename == "warning-time" || step.filename == "return-to-aircraft") {
      CHECK(rendered.find(selected_member_) != rendered.npos);
      CHECK(rendered.find("145.550") != rendered.npos);
    }
    if (step.filename == "selected-separation-finding" || step.filename == "warning-time")
      CHECK(rendered.find("Target ac-7 (65543) comes closer than the minimum separation to ac-0 (65536).") != rendered.npos);
    if (step.filename == "warning-time") {
      CHECK(rendered.find("Show target and time") != rendered.npos);
      CHECK(rendered.find("Edit source group") == rendered.rfind("Edit source group"));
    }
    if (step.filename == "expanded-preview" || step.filename == "restored-preview") {
      CHECK(rendered.find(selected_member_) != rendered.npos);
      CHECK(rendered.find("145.550") != rendered.npos);
    }
    if (step.filename == "ten-templates") for (const char* name : {"Benchmark flight 1 of 6 (Blair et al.)","Benchmark flight 6 of 6 (Blair et al.)",
          "One target on a constant-range arc","100 targets sharing one antenna","Two target groups with different weights","300 targets sharing one antenna"})
      CHECK(rendered.find(name) != rendered.npos);
    if (step.filename == "reopened-recording") {
      REQUIRE(core.editor_screens().editor->doc() != nullptr);
      CHECK(core.editor_screens().editor->doc()->meta_id() == "SCN-RECORDING-COPY");
    }
    if (step.filename == "example") {
      REQUIRE(core.editor_screens().editor->doc()->standard_origin());
      CHECK(core.selecting_run_policy());
      CHECK(core.editor_screens().editor->random_run_only);
      CHECK_FALSE(core.has_unsaved_edits());
      CHECK(rendered.find("0 errors · 34 warnings") != rendered.npos);
      CHECK(core.starting_speed() == 0);
      CHECK(core.display().speed_pm == 0);
    }
    if (step.filename == "created-template" || step.filename == "bad-template" || step.filename == "template-repaired" ||
        step.filename == "template-cancel") {
      REQUIRE(core.editor_screens().editor->doc());
      CHECK(core.editor_screens().editor->doc()->meta_id() == "SCN-TEMPLATE-PREVIEW");
      CHECK(core.has_unsaved_edits());
    }
    if (step.filename == "bad-template" || step.filename == "template-parser" || step.filename == "template-repaired")
      CHECK(rendered.find("SCN-RETRY-DRAFT") != rendered.npos);
    if (step.filename == "template-repaired") CHECK(rendered.find("Parser details") == rendered.npos);
    if (step.filename == "applied-startup" || step.filename == "example") {
      CHECK(core.session_file().start_paused);
      CHECK(core.session_file().out_root == edtest::utf8(templates_ / "launch-destination"));
    }
    if (step.filename == "cancel-startup" || step.filename == "applied-startup")
      CHECK(rendered.find("Output destination") == rendered.npos);
    ++index_; frame_ = 0;
    return edtest::utf8(directory_ / (step.filename+".png"));
  }
  void captured(const std::string& png,const std::string& error) override { INFO(png); CHECK(error.empty()); }
  bool done() const override { return index_ == steps_.size(); }
  int report(const ShellCore&,const ShellUi&,bool hidden,bool,const std::string&) override {
    CHECK(hidden);
    CHECK(done());
    return done() && hidden ? 0 : 1;
  }
 private:
  void find_from_form(ShellCore& c) {
    const auto* editor = c.editor_screens().editor;
    search_page_ = editor->setup_page;
    search_selection_ = editor->inspected_path;
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl,true);
    ImGui::GetIO().AddKeyEvent(ImGuiKey_F,true);
  }
  fs::path directory_, templates_;
  std::string selected_member_, copy_path_, search_selection_, clipboard_, group_name_, opened_url_;
  editor::SetupPage search_page_{};
  ImGuiID group_widget_ = 0, recording_panel_ = 0;
  std::vector<SetupCapture> steps_;
  std::size_t index_ = 0;
  unsigned frame_ = 0;
};

}  // namespace

TEST_CASE("Normal Setup confirmations in a hidden native window", "[.setup-prompts]") {
  const auto root = setup_capture::environment(L"PHAROS_SETUP_CAPTURE_ROOT");
  REQUIRE(root);
  const auto library = edtest::repo_root() / "scenarios";
  SetupTestDirectory scratch;
  const auto source = scratch.path / "commented.toml";
  auto document = edtest::read_text(edtest::scenario_file("scn_arc_single"));
  const auto marker = document.find("\"SCN-ARC-SINGLE\"");
  REQUIRE(marker != document.npos);
  document.replace(marker+1,14,"SCN-PROMPT-CAPTURE");
  const auto title = document.find("title = ");
  REQUIRE(title != document.npos);
  document.replace(title, document.find('\n', title) - title, "title = \"One target on a constant-range arc\"");
  edtest::write_text(source,"# Session notes\n" + document);
  for (int width : {1280,1600}) for (auto theme : {Theme::DARK,Theme::LIGHT}) {
    std::optional<std::int64_t> speed;
    std::string run_root;
    SetupServices services(library,speed,run_root,300'000);
    const auto output = fs::path(*root) / ("setup-" + std::to_string(width) + (theme == Theme::DARK ? "-dark" : "-light"));
    fs::create_directories(output);
    MSG quit{};
    while (PeekMessageW(&quit,nullptr,WM_QUIT,WM_QUIT,PM_REMOVE)) {}
    setup_prompt_capture::RetainedRun retained;
    services.retained_run = &retained;
    setup_prompt_capture::run(services,retained,theme,width,source,output);
  }
}

TEST_CASE("Native Setup picker evidence on a private Windows desktop", "[.native-picker]") {
  const auto root = setup_capture::environment(L"PHAROS_SETUP_CAPTURE_ROOT");
  REQUIRE(root);
  const auto dir = fs::path(*root) / "native-windows";
  fs::create_directories(dir);
  SteadyWallClock clock;
  DemoEditor editor{0};
  FakeLauncher launcher{FakeRunConfig{}};
  NoReplay replay;
  Session preferences;
  preferences.recent_files = {edtest::utf8(edtest::scenario_file("scn_arc_single"))};
  preferences.out_root = edtest::utf8(edtest::repo_root() / "out");
  ShellCore core(clock, editor, launcher, replay, preferences);
  CHECK(setup_picker_capture::capture(dir, core, "open-scenario", ShellPicker::OpenScenario).empty());
  CHECK(setup_picker_capture::capture(dir, core, "save-scenario-copy", ShellPicker::SaveCopy, "SCN-ARC-SINGLE-COPY").empty());
  CHECK(setup_picker_capture::capture(dir, core, "output-destination", ShellPicker::OutputFolder).empty());
  CHECK(setup_picker_capture::capture(dir, core, "choose-saved-b", ShellPicker::Candidate).empty());
  CHECK(setup_picker_capture::capture(dir, core, "locate-source", ShellPicker::LocateSource).empty());
  CHECK(setup_picker_capture::capture(dir, core, "locate-baseline", ShellPicker::LocateBaseline).empty());
  CHECK(setup_picker_capture::capture(dir, core, "file-open-results", ShellPicker::Results).empty());
  CHECK(setup_picker_capture::capture(dir, core, "file-replay", ShellPicker::Replay).empty());
  CHECK(setup_picker_capture::capture(dir, core, "file-compare-baseline", ShellPicker::Baseline).empty());
}

#if defined(GUI_EDITOR_HAVE_SCENARIO)
TEST_CASE("Setup workspace screen evidence at both release sizes", "[gui_editor_panels][visual][workspace]") {
  const auto root = setup_capture::environment(L"PHAROS_SETUP_CAPTURE_ROOT");
  const auto single = setup_capture::environment(L"PHAROS_SETUP_CAPTURE_PASS");
  const int passes = root ? 8 : 4;
  for (int pass = 0; pass < passes; ++pass) {
    if (single && std::stoi(*single) != pass) continue;
    const bool large = pass >= 4;
    const bool light = pass % 4 >= 2;
    const int width = pass % 2 ? 1600 : 1280;
    const int percent = large ? (width == 1280 ? 150 : 200) : 100;
    const auto dir = (root ? fs::path(*root) : fs::path(EDITOR_PANELS_VISUAL_OUT_U8)) /
        ("setup-"+std::to_string(width)+(light ? "-light" : "-dark")+(large ? "-"+std::to_string(percent) : ""));
    fs::create_directories(dir);
    // Destroying the previous native test window posts WM_QUIT on this same Catch2 thread.
    MSG previous_quit{};
    while (PeekMessageW(&previous_quit,nullptr,WM_QUIT,WM_QUIT,PM_REMOVE)) {}
    const SetupTestDirectory scratch;
    const auto& templates = scratch.path;
    fs::create_directories(templates / "launch-destination");
    for (auto stem : editor_panels::standard_templates()) {
      const auto name = std::string(stem) + ".toml";
      edtest::write_text(templates / name,edtest::read_text(edtest::repo_root() / "scenarios" / name));
    }
    SetupWalkthrough script(dir,templates,large);
    GuiLaunch launch;
    launch.width = width;
    launch.height = width == 1280 ? 760 : 900;
    launch.script_dpi = 96;
    launch.font_scale = percent / 100.;
    {
      Session prefs;
      add_recent_file(prefs,edtest::utf8(templates / "scn_blair_t1.toml"));
      prefs.theme = light ? Theme::LIGHT : Theme::DARK;
      prefs.font_scale = launch.font_scale.value_or(1.);
      fs::create_directories(dir / "gui");
      REQUIRE(save_session_file(dir / "gui" / "session.toml",prefs).empty());
      launch.resume_script_session = true;
    }
    launch.script = &script;
    launch.script_dir = edtest::utf8(dir);
    std::optional<std::int64_t> launch_speed;
    std::string launch_root;
    launch.services = [templates,&launch_speed,&launch_root](const Session&){
      return std::make_unique<SetupServices>(templates,launch_speed,launch_root);
    };
    REQUIRE(gui_main(launch) == 0);
    if (!large) {
      CHECK(launch_speed == 0);
      CHECK(launch_root == edtest::utf8(templates / "launch-destination"));
    }
  }
}
#endif
