// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

#include "imgui_internal.h"
#include "implot.h"
#include "gui/app/shell_ui.hpp"
#include "gui/app/widgets.hpp"
#include <cmath>
#include "gui/model/demo_services.hpp"
#include "gui/model/display_text.hpp"

namespace {
using namespace sim::gui;
namespace fs = std::filesystem;

class FolderPair final : public IReplayService {
 public:
  bool open_run(const std::string&) override { return true; }
  bool open_pair(const std::string&,const std::string&) override { return true; }
  void close() override {}
  std::string last_error() const override { return {}; }
  void fill(ViewModel&,std::int64_t) override {}
};

// A simulated run that ends after stop_us with the given status and stop record.
class StoppingLauncher final : public IRunLauncher {
 public:
  StoppingLauncher(RunStatus status, StopInfo stop, sim::Time stop_us = 20'000)
      : status_(status), stop_(std::move(stop)), stop_us_(stop_us) {}
  EngineSession::RunFn make_run(const StartRequest& req) override {
    FakeRunConfig cfg;
    cfg.abort_at_us = stop_us_;
    return [run = FakeLauncher(cfg).make_run(req), status = status_, stop = stop_](EngineChannels& channels) {
      RunOutcome end = run(channels);
      end.result.status = status;
      end.diagnosis.stop = stop;
      end.diagnosis.operation = stop.rule;
      return end;
    };
  }

 private:
  RunStatus status_;
  StopInfo stop_;
  sim::Time stop_us_;
};

// Two independent contexts use the same real INI file. No GPU, installed preferences or native dialogs are involved.
class LayoutSession {
 public:
  explicit LayoutSession(const fs::path& ini, bool start = true, bool open = true, IRunLauncher* launcher = nullptr)
      : path_(ini.string()),
        core_(clock_, services_.editor(), launcher ? *launcher : services_.launcher(), replay_, {}) {
    ImGui::CreateContext();
    ImPlot::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = path_.c_str();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    io.DisplaySize = {1280,760};
    unsigned char* pixels;
    int w,h;
    io.Fonts->GetTexDataAsRGBA32(&pixels,&w,&h);
    ui = std::make_unique<ShellUi>(core_,nullptr,true,fs::exists(ini));
    frame();
    if (!open) return;
    UserEventArgs a;
    a.path = "scenario.toml";
    core_.raise(GuiEvent::OPEN_SCENARIO,a);
    until(GuiState::READY);
    if (!start) return;
    core_.session_file().start_paused = true;
    core_.raise(GuiEvent::START,{});
    until(GuiState::PAUSED);
  }
  ~LayoutSession() {
    core_.session().reset();
    ImGui::SaveIniSettingsToDisk(path_.c_str());
    ImPlot::DestroyContext();
    ImGui::DestroyContext();
  }
  void frame(int count = 1) {
    while (count-- > 0) {
      ImGui::NewFrame();
      core_.begin_frame(clock_.now_us());
      ui->draw(96);
      core_.end_frame();
      ImGui::Render();
    }
  }
  // The text of one frame with its disclosures open.
  std::string text() {
    ImGui::NewFrame();
    core_.begin_frame(clock_.now_us());
    ImGui::LogToBuffer();
    ui->draw(96);
    const std::string drawn = GImGui->LogBuffer.c_str();
    ImGui::LogFinish();
    core_.end_frame();
    ImGui::Render();
    return drawn;
  }
  void until(GuiState state) {
    for (int i = 0; i < 600 && core_.state() != state; ++i) {
      frame();
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    REQUIRE(core_.state() == state);
    frame(4);
  }
  ImGuiWindow* window(ScreenId id) { return ImGui::FindWindowByName(ui->window_name(id).c_str()); }
  ShellCore& core() { return core_; }
  std::unique_ptr<ShellUi> ui;
 private:
  std::string path_;
  SteadyWallClock clock_;
  DemoServices services_{0,"out"};
  FolderPair replay_;
  ShellCore core_;
};
}  // namespace

TEST_CASE("the fresh frame has two rows and source-bound commands", "[gui_shell][layout]") {
  const auto dir = fs::path("workspace_layout_test") / std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
  fs::create_directories(dir);
  LayoutSession app(dir / "layout.ini", false, false);
  app.frame(4);
  const auto* menu = ImGui::FindWindowByName("##MainMenuBar");
  const auto* tabs = ImGui::FindWindowByName("##workspaces");
  REQUIRE(menu);
  REQUIRE(tabs);
  CHECK(menu->Pos.y == 0);
  CHECK(menu->Size.y == 26);
  CHECK(tabs->Pos.y == 26);
  CHECK(tabs->Size.y == 34);
  CHECK(app.core().notices().empty());
  const auto landing = app.ui->frame();
  CHECK(landing.source.kind == SourceKind::Landing);
  CHECK(landing.location.workspace == Workspace::Setup);
  CHECK_FALSE(app.ui->eligibility(Workspace::Run).enabled);
  CHECK_FALSE(app.ui->invoke(FrameCommand::Start));
  app.ui->browse(Workspace::Run);
  app.frame(2);
  CHECK(app.ui->workspace() == Workspace::Setup);
  app.ui->browse(Workspace::Results);
  app.frame(2);
  CHECK(app.ui->workspace() == Workspace::Results);
  app.ui->history_move(false);
  app.frame(2);
  CHECK(app.ui->workspace() == Workspace::Setup);
  app.ui->history_move(true);
  app.frame(2);
  CHECK(app.ui->workspace() == Workspace::Results);
}

TEST_CASE("obsolete pane substitutions migrate to fixed regions and reset preserves investigation", "[gui_shell][layout]") {
  using I = ScreenId;
  const auto dir = fs::path("workspace_layout_test") / std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
  fs::create_directories(dir);
  const auto ini = dir / "layout.ini";
  {
    std::ofstream fixture(ini);
    const auto old = ImHashStr("PHAROS.v2/Run/run/wide");
    fixture << "[Window][###B-SCOPE]\nPos=40,80\nSize=300,230\nDockId=0x0000BB02,0\n\n"
               "[Window][###GANTT]\nPos=0,60\nSize=1280,420\nDockId=0x0000BB01,0\n\n"
               "[PharosWorkspace2][Run]\nLayout=255,5,6,1\nCustomize=1\nPane=1,6\n\n"
               "[Docking][Data]\nDockSpace ID=0x" << std::hex << old << " Pos=0,60 Size=1280,700 Split=Y\n"
               "  DockNode ID=0x0000BB01 Parent=0x" << old << " SizeRef=1280,420\n"
               "  DockNode ID=0x0000BB02 Parent=0x" << old << " SizeRef=1280,280\n\n";
  }
  {
    LayoutSession first(ini);
    REQUIRE(first.ui->screen_open(I::PPI));
    CHECK_FALSE(first.ui->screen_open(I::B_SCOPE));
    CHECK(first.core().keep_run_view);
    const auto* root = ImGui::DockBuilderGetNode(ImHashStr("PHAROS.v3/Run/run/wide"));
    REQUIRE(root);
    REQUIRE(root->IsSplitNode());
    const auto top = root->ChildNodes[0]->SizeRef.y, bottom = root->ChildNodes[1]->SizeRef.y;
    CHECK(bottom / (top + bottom) > .38f);
    CHECK(bottom / (top + bottom) < .42f);
    first.ui->show_run_view(1, I::C_SCOPE);
    first.core().set_selection({1}, {});
    first.frame(3);
    first.ui->reset_layout();
    first.frame(3);
    REQUIRE(first.window(I::C_SCOPE));
    REQUIRE(first.window(I::C_SCOPE)->DockNode);
    CHECK(first.window(I::C_SCOPE)->DockNode->MergedFlags & ImGuiDockNodeFlags_NoUndocking);
    CHECK(first.core().display().selection.has_track(1));
    CHECK(first.core().keep_run_view);
    first.ui->browse(Workspace::Setup);
    first.frame(3);
    first.ui->history_move(false);
    first.frame(3);
    CHECK(first.ui->screen_open(I::C_SCOPE));
  }
  LayoutSession second(ini);
  REQUIRE(second.ui->screen_open(I::PPI));
  CHECK(second.core().keep_run_view);
}
TEST_CASE("saved reports and both compare sides preserve the underlying document and return location", "[gui_shell][layout]") {
  const auto dir = fs::path("workspace_layout_test") /
      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
  const auto a = (dir / "A").string();
  const auto b = (dir / "B").string();
  fs::create_directories(a);
  fs::create_directories(b);
  for (const auto& path : {a, b}) std::ofstream(fs::path(path) / "DONE") << "status=OK\n";
  for (const auto& path : {a,b}) std::ofstream(fs::path(path) / "manifest.json") << R"({"config":{"resolved":{"run":{}}}})";
  LayoutSession app(dir / "layout.ini",false);
  auto& core = app.core();
  auto& io = ImGui::GetIO();
  io.AddKeyEvent(ImGuiMod_Ctrl, true);
  io.AddKeyEvent(ImGuiKey_N, true);
  app.frame(3);
  auto* chooser = ImGui::FindWindowByName("Create scenario from template");
  REQUIRE(chooser);
  CHECK(chooser->Active);
  CHECK(core.state() == GuiState::READY);
  io.AddKeyEvent(ImGuiKey_N, false);
  io.AddKeyEvent(ImGuiMod_Ctrl, false);
  io.AddKeyEvent(ImGuiKey_Escape, true);
  app.frame(2);
  io.AddKeyEvent(ImGuiKey_Escape, false);
  app.frame(2);
  core.raise(GuiEvent::EDIT_VALUE,{});
  app.until(GuiState::EDIT);
  const auto document = core.file_path();
  core.restore_selection({{12},{}});
  core.set_truth_shown(true);
  core.seek_time(7234);
  app.frame();
  app.ui->open_results(b);
  app.frame(3);
  REQUIRE(app.ui->workspace() == Workspace::Results);
  CHECK(app.ui->report().source_folder == b);
  const auto archived = app.ui->frame();
  CHECK(archived.source.kind == SourceKind::SavedFolder);
  CHECK(archived.view.run_folder == b);
  CHECK_FALSE(archived.view.head);
  CHECK_FALSE(archived.view.run);
  CHECK_FALSE(app.ui->command(FrameCommand::Start).visible);
  CHECK_FALSE(app.ui->eligibility(Workspace::Run).reason.empty());
  CHECK(core.file_path() == document);
  core.set_truth_shown(false);
  core.seek_time(35);
  app.frame();
  UserEventArgs pair;
  pair.path = a;
  pair.path2 = b;
  core.raise(GuiEvent::OPEN_PAIR,pair);
  app.until(GuiState::COMPARE);
  io.DisplaySize = {720,760};
  app.frame(3);
  CHECK_FALSE(app.ui->eligibility(Workspace::Run).enabled);
  app.ui->select_side(Evidence::Candidate);
  auto side = app.ui->source();
  CHECK(side.kind == SourceKind::PairSide);
  CHECK(side.folder == b);
  CHECK(side.baseline_folder == a);
  CHECK(side.candidate_folder == b);
  CHECK_FALSE(app.ui->select(archived.source, {{20}, {2}}));
  REQUIRE(app.ui->set_viewpoint(side, false));
  REQUIRE(app.ui->select(side, {{9}, {2}}));
  CHECK(core.display().selection.has_track(9));
  CHECK_FALSE(core.display().selection.has_target(2));
  core.make_side_recording = [] { return std::make_unique<FolderPair>(); };
  app.frame();
  UserEventArgs child;
  child.path = document;
  core.raise(GuiEvent::OPEN_RUN, child);
  app.frame(2);
  REQUIRE(core.state() == GuiState::COMPARE);
  child.path = b;
  core.raise(GuiEvent::OPEN_RUN, child);
  app.until(GuiState::REPLAY);
  CHECK(app.ui->source().kind == SourceKind::Recording);
  CHECK(app.ui->source().folder == b);
  CHECK(app.ui->source().side == Evidence::Candidate);
  CHECK(app.ui->eligibility(Workspace::Compare).enabled);
  app.ui->browse(Workspace::Compare);
  app.until(GuiState::COMPARE);
  CHECK(app.ui->source() == side);
  CHECK(core.display().selection.has_track(9));
  app.ui->browse(Workspace::Setup);
  io.DisplaySize = {1280,760};
  app.frame(3);
  REQUIRE(app.ui->workspace() == Workspace::Setup);
  CHECK(app.ui->report().visible[static_cast<int>(ScreenId::MANIFEST)]);
  CHECK(app.ui->report().source_folder == b);
  app.ui->open_side(Evidence::Candidate,Workspace::Results,true);
  app.frame(3);
  CHECK(app.ui->report().visible[static_cast<int>(ScreenId::MANIFEST)]);
  CHECK(app.ui->report().source_folder == b);
  app.ui->history_move(false);
  app.frame(3);
  app.ui->browse(Workspace::Compare);
  app.frame(3);
  app.ui->select_side(Evidence::Candidate);
  app.ui->browse(Workspace::Results);
  app.frame(3);
  CHECK(app.ui->report().visible[static_cast<int>(ScreenId::MANIFEST)]);
  CHECK(app.ui->report().source_folder == b);
  app.ui->open_side(Evidence::Baseline,Workspace::Results,false);
  app.frame(3);
  CHECK(app.ui->report().source_folder == a);
  app.ui->history_move(false);
  app.frame(3);
  CHECK(app.ui->report().source_folder == b);
  app.ui->history_move(true);
  app.frame(3);
  CHECK(app.ui->report().source_folder == a);
  core.raise(GuiEvent::CLOSE,{});
  app.frame(4);
  CHECK(app.ui->report().evidence == Evidence::Saved);
  CHECK(app.ui->report().source_folder == b);
  app.ui->history_move(false);
  app.frame(3);
  CHECK(app.ui->workspace() == Workspace::Setup);
  CHECK(core.file_path() == document);
  CHECK(core.display().selection.has_track(12));
  CHECK(core.display().truth_shown);
  CHECK(core.display().seek_us == 7234);
}

TEST_CASE("The details of a stop without a saved run give the rule once", "[gui_shell][layout]") {
  const auto dir = fs::path("workspace_layout_test") /
      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
  fs::create_directories(dir);
  std::string page;   // the text above the details
  auto details = [&](RunStatus status, const StopInfo& stop) {
    StoppingLauncher launcher(status, stop);
    LayoutSession app(dir / "layout.ini", false, true, &launcher);
    app.core().raise(GuiEvent::START, {});
    app.until(GuiState::ABORTED);
    app.ui->browse(Workspace::Results);
    app.frame(3);
    REQUIRE(app.ui->workspace() == Workspace::Results);
    const auto text = app.text();
    const auto from = text.find("Recorded status   ");
    page = text.substr(0, from);
    REQUIRE(from != text.npos);
    const auto to = text.find("Code   " + *stop.code, from);
    REQUIRE(to != text.npos);
    return text.substr(from, to - from);
  };
  // A stop message begins with its rule.
  const auto numeric = details(RunStatus::ABORT_NUMERIC, {20'000, "E-NUM", "RAD_MONO_CAL", "RAD_MONO_CAL: bin 0"});
  CHECK(numeric.find("Recorded message   RAD_MONO_CAL: bin 0") != numeric.npos);
  CHECK(numeric.find("RAD_MONO_CAL") == numeric.rfind("RAD_MONO_CAL"));
  // The message for an output folder that could not be created does not.
  const auto output = details(RunStatus::ABORT_IO, {-1, "E-IO", "OUTPUT_CREATE", "The output folder was not created."});
  CHECK(output.find("Operation   OUTPUT_CREATE") != output.npos);
  CHECK(output.find("Recorded message   The output folder was not created.") != output.npos);
  CHECK(output.find("OUTPUT_CREATE") == output.rfind("OUTPUT_CREATE"));
  // A policy error has many causes: the page itself gives the recorded one, without the rule.
  details(RunStatus::ABORT_PLUGIN, {0, "E-PLG", "MXCSR_PLUGIN",
                                    "MXCSR_PLUGIN: ALG-EDF-v1 on_look_complete returned with other MXCSR control bits"});
  INFO(page);
  const auto reason = page.find("PHAROS stopped the run after a policy error.");
  REQUIRE(reason != page.npos);
  CHECK(page.find("ALG-EDF-v1 on_look_complete returned with other MXCSR control bits", reason) != page.npos);
  CHECK(page.find("MXCSR_PLUGIN") == page.npos);
}

TEST_CASE("The pages of a run that failed name the time of its last update", "[gui_shell][layout]") {
  const auto dir = fs::path("workspace_layout_test") /
      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
  fs::create_directories(dir);
  // The run is longer than the largest lag of its pacing, so its last snapshot has a running look.
  StoppingLauncher launcher(RunStatus::ABORT_PLUGIN,
                            {600'000, "E-PLG", "MXCSR_PLUGIN", "MXCSR_PLUGIN: a policy error"}, 600'000);
  LayoutSession app(dir / "layout.ini", false, true, &launcher);
  app.core().raise(GuiEvent::START, {});
  app.until(GuiState::ABORTED);
  const auto& view = app.core().view();
  REQUIRE(view.head);
  REQUIRE(view.head->boundary != Boundary::END);
  REQUIRE(view.beam->has_running);
  const std::string update = time_readout(view.head->t_us) + ", the last update before the run ended";
  // Without a selection the key takes the job with the highest number, the running one. The frame that text() draws
  // opens the queue in place of the bars, so the key comes first.
  app.ui->browse(Workspace::Run);
  app.frame(3);
  ImGui::SetWindowFocus(app.ui->window_name(ScreenId::GANTT).c_str());
  app.frame(2);
  ImGui::GetIO().AddKeyEvent(ImGuiKey_LeftBracket, true);
  app.frame(2);
  ImGui::GetIO().AddKeyEvent(ImGuiKey_LeftBracket, false);
  app.frame(2);
  const std::string run_page = app.text();
  INFO(run_page);
  CHECK(run_page.find("This is the last update before the run ended.") != std::string::npos);
  CHECK(run_page.find("This job is shown as it was at " + update) != std::string::npos);
  app.ui->browse(Workspace::Results);
  app.frame(3);
  const std::string results_page = app.text();
  INFO(results_page);
  CHECK(results_page.find("Final view at " + update + " · ") != std::string::npos);
}

TEST_CASE("Interactive outlines remain visible against both workspace backgrounds", "[gui_shell][style]") {
  auto luminance = [](ImVec4 c) {
    auto linear = [](double x) { return x <= .04045 ? x / 12.92 : std::pow((x + .055) / 1.055, 2.4); };
    return .2126*linear(c.x) + .7152*linear(c.y) + .0722*linear(c.z);
  };
  for (bool light : {false,true}) {
    ImGuiStyle s;
    if (light) ImGui::StyleColorsLight(&s); else ImGui::StyleColorsDark(&s);
    sim::gui::ui::control_style(s,light,1.f);
    const auto gray = light ? 242.f/255 : 30.f/255;
    const ImVec4 bg{gray,gray,gray,1};
    CHECK(s.DisabledAlpha == .45f);
    // ordinary_action draws the disabled separator independently of the label's alpha.
    for (auto role : {ImGuiCol_Border, ImGuiCol_Separator}) {
      const auto a = luminance(s.Colors[role]), b = luminance(bg);
      CHECK((std::max(a,b)+.05)/(std::min(a,b)+.05) >= 3.);
    }
    CHECK(s.FrameBorderSize >= 1.f);
    CHECK(s.Colors[ImGuiCol_Button].w == 1.f);
    CHECK(s.FramePadding.x >= 8.f);
    CHECK(s.FramePadding.y >= 4.f);
    CHECK(s.ChildBorderSize == 0.f);
    CHECK(s.WindowBorderSize == 0.f);
  }
}

TEST_CASE("Destructive confirmations focus the first enabled safe action in visual order", "[gui_shell][dialogs]") {
  using namespace sim::gui::ui;
  CHECK(default_dialog_action({{"Stop run", true, nullptr, true}, {"Keep running"}}) == 1);
  CHECK(default_dialog_action({{nullptr}, {"Save", false}, {"Cancel"}}) == 2);
  CHECK(default_dialog_action({{"Save"}, {"Cancel"}}) == 0);
}
