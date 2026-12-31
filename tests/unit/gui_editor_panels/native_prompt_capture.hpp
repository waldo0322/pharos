// SPDX-License-Identifier: MIT
#pragma once

#include "core/config/hash.hpp"
#include "core/config/resolve.hpp"
#include "core/config/writer.hpp"
#include "core/utf8_path.hpp"

// The normal shell renders confirmation dialogs in a hidden window without enabling
// script mode, which suppresses them for automated engine runs.
namespace setup_prompt_capture {

// Only the retained-run lookup is supplied by the fixture. The editor, candidate
// suspension, dirty guard, normal shell dialog and cancellation use production code.
class RetainedRun final : public sim::gui::IReplayService {
 public:
  std::optional<sim::gui::TrialBaseline> baseline;
  std::optional<sim::gui::TrialBaseline> read_baseline(const std::string& folder) const override {
    return baseline && baseline->folder == folder ? baseline : std::nullopt;
  }
  bool open_run(const std::string&) override { return false; }
  bool open_pair(const std::string&,const std::string&) override { return false; }
  std::string last_error() const override { return {}; }
  void close() override {}
  void fill(sim::gui::ViewModel&,std::int64_t) override {}
};

inline void run(sim::gui::IGuiServices& services, RetainedRun& replay, sim::gui::Theme theme, int width,
                const std::filesystem::path& source, const std::filesystem::path& output) {
  using namespace sim::gui;
  const bool com = SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED));
  MainWindow window;
  D3dHost host;
  REQUIRE(window.create(L"PHAROS Setup acceptance",width,width == 1280 ? 760 : 900,false,true));
  REQUIRE(host.create(window.hwnd()));
  ImGui::CreateContext();
  ImPlot::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
  io.FontDefault = build_screen_font(load_font_resource(kResBaseFont),load_font_resource(kResHangulFont));
  REQUIRE(io.FontDefault);
  apply_style(96,1.,theme);
  ImGui_ImplWin32_Init(window.hwnd());
  ImGui_ImplDX11_Init(host.device(),host.context());
  {
    SteadyWallClock clock;
    Session preferences;
    preferences.theme = theme;
    ShellCore core(clock,services.editor(),services.launcher(),services.replay(),preferences);
    services.attach(core);
    ShellUi ui(core,window.hwnd(),false,false);
    auto frame = [&](auto action, std::string_view required, const char* filename, bool modal) {
      window.pump();
      ImGui_ImplDX11_NewFrame();
      ImGui_ImplWin32_NewFrame();
      ImGui::NewFrame();
      core.begin_frame(clock.now_us());
      action();
      ImGui::LogToBuffer(0);
      ui.draw(96);
      core.end_frame();
      const std::string logged = GImGui->LogBuffer.c_str();
      ImGui::LogFinish();
      const auto* popup = GImGui->OpenPopupStack.empty() ? nullptr : GImGui->OpenPopupStack.back().Window;
      const bool matches = modal ? popup && popup->Active && !popup->Hidden &&
          std::string_view(popup->Name).starts_with(required) : logged.find(required) != logged.npos;
      if (matches && filename && std::string_view(filename) == "scheduling-options.png") {
        const ImGuiTable* last = nullptr;
        for (int i=0; i<GImGui->Tables.GetMapSize(); ++i) {
          const auto* t=GImGui->Tables.TryGetMapData(i);
          if (!t || t->LastFrameActive != GImGui->FrameCount || !t->OuterWindow ||
              std::string_view(t->OuterWindow->Name).find("/upper-content-") == std::string_view::npos) continue;
          if (!last || t->OuterRect.Max.y > last->OuterRect.Max.y) last = t;
        }
        REQUIRE(last);
        CHECK(last->InnerClipRect.Min.y <= last->OuterRect.Min.y + 1);
        CHECK(last->InnerClipRect.Max.y >= last->OuterRect.Max.y - 1);
      }
      ImGui::Render();
      const float clear[]{.06f,.06f,.07f,1.f};
      host.begin_frame(clear);
      ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
      if (matches && filename) {
        std::vector<std::uint8_t> pixels;
        unsigned w=0,h=0;
        REQUIRE(host.read_back(&pixels,&w,&h));
        CHECK(w == static_cast<unsigned>(width));
        CHECK(h == static_cast<unsigned>(width == 1280 ? 760 : 900));
        REQUIRE(write_png_bgra(edtest::utf8(output / filename),pixels,w,h).empty());
      }
      host.present(0);
      Sleep(16);
      return matches;
    };
    auto idle = []{};
    auto capture = [&](const char* expected,const char* filename,bool modal = true) {
      INFO(filename);
      bool seen = false;
      for (int i=0; i<90 && !seen; ++i) seen = frame(idle,expected,filename,modal);
      CHECK(seen);
    };
    UserEventArgs open;
    open.path = edtest::utf8(source);
    frame([&]{core.raise(GuiEvent::OPEN_SCENARIO,open);},"",nullptr,false);
    for (int i=0; i<600 && core.state()!=GuiState::READY; ++i) frame(idle,"",nullptr,false);
    REQUIRE(core.state() == GuiState::READY);
    frame([&]{
      auto* bar = ImGui::FindWindowByName("##MainMenuBar");
      REQUIRE(bar);
      ImGui::ActivateItemByID(ImHashStr(core.strings().tr("menu.file.label"),0,bar->GetID("##MenuBar")));
    },"",nullptr,false);
    capture("Open example","file-menu-editable.png",false);
    frame([&]{io.AddKeyEvent(ImGuiKey_Escape,true);},"",nullptr,false);
    frame([&]{io.AddKeyEvent(ImGuiKey_Escape,false);},"",nullptr,false);
    frame([&]{core.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("meta.title","\"Changed capture title\""));},"",nullptr,false);
    REQUIRE(core.has_unsaved_edits());
    capture("Pending","checking-inputs.png",false);
    frame([&]{open.path = edtest::utf8(edtest::scenario_file("scn_blair_t1")); core.raise(GuiEvent::OPEN_SCENARIO,open);},"",nullptr,false);
    REQUIRE(core.dialog());
    REQUIRE(core.dialog()->kind == DialogKind::DISCARD_EDITS);
    for (int i=0; i<600 && core.validating(); ++i) frame(idle,"",nullptr,false);
    CHECK_FALSE(core.validating());
    CHECK(core.setup_status() == "scene.save");
    REQUIRE(core.dialog());
    capture("Unsaved changes in commented.toml","discard-unsaved.png");
    frame([&]{core.answer_dialog(false);},"",nullptr,false);
    REQUIRE(core.has_unsaved_edits());
    frame([&]{core.raise(GuiEvent::SAVE,{});},"",nullptr,false);
    REQUIRE(core.dialog());
    REQUIRE(core.dialog()->kind == DialogKind::SAVE_COMMENTED);
    capture("Save without comments?","save-without-comments.png");
    frame([&]{core.answer_dialog(false);},"",nullptr,false);
    const auto repair = source.parent_path() / "policy-permission.toml";
    auto doc = edtest::read_text(source);
    const auto dwell = doc.find("k = [2]");
    REQUIRE(dwell != doc.npos);
    doc.replace(dwell,7,"k = [1]");
    doc += "\n[radar_control]\npolicy_may_change = []\n";
    edtest::write_text(repair,doc + "\n[alg.wb]\nlambda = 0.7\n[alg.qram]\nk1 = 0.6\n[alg.qram.aircraft]\ngamma = 1.0\n");
    open.path = edtest::utf8(repair);
    open.confirm = UserEventArgs::Answer::YES;
    frame([&]{core.raise(GuiEvent::OPEN_SCENARIO,open);},"",nullptr,false);
    auto* editor = core.editor_screens().editor;
    REQUIRE(editor);
    auto settle = [&]{
      for (int i=0; i<12 || (i<600 && core.validating()); ++i) frame(idle,"",nullptr,false);
    };
    auto field = [&](const char* path) {
      frame([&]{core.reveal({ScreenId::POLICY,DestinationKind::FIELD,path});},"",nullptr,false);
      settle();
    };
    field("policy.plugins");
    capture("Compatibility checks","policy-compatibility.png",false);
    field("alg.wb.lambda");
    capture("Unused policy settings","other-configured-policies.png",false);
    field("alg.qram.k1");
    capture("QRAM coefficient K1","qram-coefficients.png",false);
    field("alg.qram.aircraft.gamma");
    capture("QRAM class exponent","qram-class-exponent.png",false);
    field("alg.qram.wcet_source");
    capture("WCET source","wcet-sources.png",false);
    field("models.MDL-RRM-DECOVH-v1");
    auto scroll_to_last_row = [&] {
      for (int i=0; i<4; ++i) frame([&] {
        for (auto* w : GImGui->Windows)
          if (w->WasActive && std::string_view(w->Name).find("/upper-content-") != std::string_view::npos)
            ImGui::SetScrollY(w,w->ScrollMax.y);
      },"",nullptr,false);
    };
    scroll_to_last_row();
    capture("Scheduling overhead","scheduling-options.png",false);
    field("radar_control.policy_may_change");
    capture("Add required permissions","required-permissions.png",false);
    const auto fixes = editor_panels::rule11_messages(editor_panels::make_view(*editor,core.state()));
    REQUIRE(fixes.size() == 1);
    const auto token = "###"+std::string(screen_info(ScreenId::POLICY).token);
    const auto policy = ImHashStr("policy",0,ImHashStr(token.c_str()));
    const auto permission_group = ImHashStr("Policy permissions",0,policy);
    const auto message = ImHashData(&fixes.front().message,sizeof(fixes.front().message),permission_group);
    frame([&]{ImGui::ActivateItemByID(ImHashStr("Add required permissions",0,message));},"",nullptr,false);
    settle();
    REQUIRE(editor_panels::rule11_messages(editor_panels::make_view(*editor,core.state())).empty());
    capture("Policy permissions","applied-permissions.png",false);
    field("alg.edf.aircraft.k");
    const auto bands = ImHashStr("Policy parameters · edf / aircraft",0,policy);
    auto change_bands = [&](const char* command, std::size_t wanted, const char* filename) {
      frame([&]{ImGui::ActivateItemByID(ImHashStr(command,0,bands));},"",nullptr,false);
      settle();
      for (const auto* path : {"alg.edf.aircraft.band_edges_m","alg.edf.aircraft.k","alg.edf.aircraft.period_us"}) {
        const auto* array = editor->doc()->find(path);
        REQUIRE(array);
        REQUIRE(array->is_array());
        CHECK(array->as_array().size() == wanted);
      }
      capture("Delete band",filename,false);
    };
    change_bands("Add band",2,"added-band.png");
    change_bands("Delete band",1,"deleted-band.png");
    open.path = edtest::utf8(edtest::scenario_file("scn_arc_single"));
    frame([&]{core.raise(GuiEvent::OPEN_SCENARIO,open);},"",nullptr,false);
    settle();
    REQUIRE(core.state() == GuiState::READY);
    const auto a = source.parent_path() / "retained-run";
    std::filesystem::create_directories(a);
    TrialBaseline saved;
    saved.folder = edtest::utf8(a);
    saved.identity = core.identity();
    saved.components = editor->effective_components();
    const auto config = edtest::editor_config();
    sim::core::config::ResolveOptions options;
    options.deploy_root = config.deploy_root;
    options.plugins = config.plugins;
    options.master_seed = saved.identity.master_seed;
    options.run_index = saved.identity.run_index;
    options.set_list.push_back("policy.plugins=[\"ALG-EDF-v1\"]");
    const auto file = edtest::scenario_file("scn_arc_single");
    const auto loaded = sim::core::config::resolve_config({file,{}},options,*config.schema,*config.registry,sim::core::config::DiskFileSource{});
    REQUIRE(loaded.config);
    saved.config_hash = sim::core::config::full_config_hash(sim::core::config::config_file_tree(loaded.config->tree,config.version));
    for (const auto& input : loaded.config->files)
      saved.inputs.emplace_back(input.rel_path,input.sha256);
    REQUIRE(editor->verified_source(saved,edtest::utf8(file)));
    replay.baseline = std::move(saved);
    frame([&]{core.change_policy_for_comparison(edtest::utf8(a));},"",nullptr,false);
    settle();
    INFO(core.trial_issue());
    REQUIRE(core.protected_inputs());
    UserEventArgs copy;
    copy.text = "SCN-DIRTY-CANDIDATE";
    copy.path = edtest::utf8(source.parent_path() / (std::string("leave-")+output.filename().string()+".toml"));
    frame([&]{REQUIRE(core.make_candidate_copy(copy));},"",nullptr,false);
    settle();
    frame([&]{core.raise(GuiEvent::EDIT_VALUE,edtest::edit_args("meta.title","\"Unsaved candidate title\""));},"",nullptr,false);
    REQUIRE(core.has_unsaved_edits());
    field("alg.edf.aircraft.k");
    frame([&]{core.leave_trial();},"",nullptr,false);
    REQUIRE(core.dialog());
    REQUIRE(core.dialog()->kind == DialogKind::DISCARD_EDITS);
    const auto discard = "Unsaved changes in " + sim::core::path_from_utf8(copy.path).filename().string();
    capture(discard.c_str(),"leave-dirty-candidate.png");
    frame([&]{core.answer_dialog(false);},"",nullptr,false);
    CHECK(core.modified_trial());
    CHECK(core.has_unsaved_edits());
    frame([&]{core.leave_trial();},"",nullptr,false);
    frame([&]{core.answer_dialog(true);},"",nullptr,false);
    CHECK_FALSE(core.choosing_policy());
    UserEventArgs draft;
    draft.path = edtest::utf8(edtest::scenario_file("scn_arc_single"));
    draft.text = "SCN-TEMPLATE-PREVIEW";
    frame([&]{core.raise(GuiEvent::NEW,draft);},"",nullptr,false);
    settle();
    frame([&]{core.reveal({ScreenId::SCENARIO,DestinationKind::SCREEN,editor::destination(editor::SetupPage::Overview).name});},"",nullptr,false);
    settle();
    capture("Not saved yet","template-source-file.png",false);
    CHECK_FALSE(window.visible());
  }
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImPlot::DestroyContext();
  ImGui::DestroyContext();
  host.destroy();
  window.destroy();
  if (com) CoUninitialize();
}
} // namespace setup_prompt_capture
