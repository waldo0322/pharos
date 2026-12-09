// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/app/shell_ui.hpp"

#include <algorithm>
#include <cstdio>
#include <optional>
#include <utility>

#include "imgui.h"
#include "imgui_internal.h"  // DockBuilder API, FindWindowByName, BeginViewportSideBar
#include "implot.h"
#include "generated/build_info.hpp"
#include <pharos/plugin_api.hpp>

#include "gui/app/file_dialogs.hpp"
#include "core/serial/toml_tree.hpp"
#include <fstream>
#include "gui/panels/results/report_workspace.hpp"
#ifdef PHAROS_RECORDING_SERVICE
#include "gui/replay/replay_controls_ui.hpp"
#endif
#include "gui/app/navigation_ui.hpp"
#include "gui/app/shell_parts.hpp"
#include "gui/model/display_text.hpp"
#include "gui/panels/runctl/run_control_model.hpp"

namespace sim::gui {

namespace {

using Choice = UserEventArgs::StartChoice;
using Answer = UserEventArgs::Answer;


constexpr std::array<double, 5> kTextSizes{0.75, 1.0, 1.25, 1.5, 2.0};  // session.font_scale [0.75, 2.0]

std::size_t idx(ScreenId id) { return static_cast<std::size_t>(id); }

void scale_plot_style(float s) {
  ImPlotStyle ps;  // defaults; colours follow the Dear ImGui style
  // ImPlot sizes and padding follow the same screen scale as the GUI (13.1.5).
  ps.PlotDefaultSize = ImVec2(ps.PlotDefaultSize.x * s, ps.PlotDefaultSize.y * s);
  ps.PlotMinSize = ImVec2(ps.PlotMinSize.x * s, ps.PlotMinSize.y * s);
  ps.MajorTickLen = ImVec2(ps.MajorTickLen.x * s, ps.MajorTickLen.y * s);
  ps.MinorTickLen = ImVec2(ps.MinorTickLen.x * s, ps.MinorTickLen.y * s);
  ps.PlotPadding = ImVec2(ps.PlotPadding.x * s, ps.PlotPadding.y * s);
  ps.LabelPadding = ImVec2(ps.LabelPadding.x * s, ps.LabelPadding.y * s);
  ps.LegendPadding = ImVec2(ps.LegendPadding.x * s, ps.LegendPadding.y * s);
  ps.LegendInnerPadding = ImVec2(ps.LegendInnerPadding.x * s, ps.LegendInnerPadding.y * s);
  ps.LegendSpacing = ImVec2(ps.LegendSpacing.x * s, ps.LegendSpacing.y * s);
  ps.MousePosPadding = ImVec2(ps.MousePosPadding.x * s, ps.MousePosPadding.y * s);
  ps.AnnotationPadding = ImVec2(ps.AnnotationPadding.x * s, ps.AnnotationPadding.y * s);
  ImPlot::GetStyle() = ps;
}

}  // namespace

void apply_style(unsigned dpi, double font_scale, Theme theme) {
  const double fs = font_scale >= 0.75 && std::isfinite(font_scale) ? std::min(2.0, font_scale) : 1.0;
  const float dpi_scale = static_cast<float>((dpi == 0 ? 96u : dpi) / 96.0);
  const float s = dpi_scale * static_cast<float>(fs);
  ImGuiStyle st;
  if (theme == Theme::LIGHT) {
    ImGui::StyleColorsLight(&st);
  } else {
    ImGui::StyleColorsDark(&st);  // session.theme default DARK (13.6.2); colour tokens of 13.4.3 come with the screens
  }
  st.ScaleAllSizes(dpi_scale * static_cast<float>(std::min(fs, 1.5)));
  st.FontSizeBase = 16.0f;  // 13.1.5: 16 px x screen scale
  st.FontScaleMain = static_cast<float>(fs);
  st.FontScaleDpi = dpi_scale;
  scale_plot_style(s);
  apply_display_colors(st, theme);  // 13.4.3 window, text and plot colours (unit gui_display)
  ImGui::GetStyle() = st;
}

ShellUi::ShellUi(ShellCore& core, HWND__* hwnd, bool script_mode, bool layout_saved)
    : core_(core), hwnd_(hwnd), script_mode_(script_mode), legacy_ini_(layout_saved) {
  register_layout_settings();
}

bool ShellUi::session_changed() noexcept { return std::exchange(session_changed_, false); }
bool ShellUi::style_changed() noexcept { return std::exchange(style_changed_, false); }

std::string ShellUi::window_name(ScreenId id) const {
  return report_.windows[idx(id)];
}

void ShellUi::raise(GuiEvent e, UserEventArgs a) { core_.raise(e, a); }

bool ShellUi::screen_available(ScreenId id, GuiState state) const {
  if (id == ScreenId::CAMPAIGN) return false;
  if (id == ScreenId::RESULTS || id == ScreenId::MANIFEST || id == ScreenId::MODEL_CARD)
    return !folder().empty() && !engine_alive(state);
  return visible_in(id, state);
}

void ShellUi::draw(unsigned dpi) {
  retained_builders_.clear();
  report_ = FrameReport{};
  if (!pending_save_path_.empty() && core_.file_path() == pending_save_path_ && !core_.has_unsaved_edits()) {
    last_save_directory_ = std::filesystem::u8path(pending_save_path_).parent_path();
    pending_save_path_.clear();
  }
  viewpoint_visible_ = false;
  scale_ = static_cast<float>((dpi == 0 ? 96u : dpi) / 96.0 * core_.session_file().font_scale);
  synchronize();
  for (ScreenId id : core_.take_open_requests()) {
    if (screen_available(id, core_.state())) focus_screen(id);
  }
  if (auto clip = core_.take_clipboard()) {
    ImGui::SetClipboardText(clip->c_str());
  }
  menu_bar();
  workspace_row();
  dock_space();
  report_.workspace = workspace();
  report_.evidence = location_.evidence;
  frame_panels_.clear();
  switch (workspace()) {
    case Workspace::Setup: setup_workspace(); break;
    case Workspace::Run: run_workspace(); break;
    case Workspace::Results: results_workspace(); break;
    case Workspace::Compare: compare_workspace(); break;
  }
  if (pending_focus_) {
    for (const auto& scroll : pending_focus_->scrolls) {
      if (auto* pane = ImGui::FindWindowByID(scroll.window); pane && pane->Active) {
        ImGui::SetScrollX(pane, scroll.x);
        ImGui::SetScrollY(pane, scroll.y);
      }
    }
    auto* w = ImGui::FindWindowByName(pending_focus_->window.c_str());
    if (w && w->Active && !w->Hidden) {
      ImGui::FocusWindow(w);
      ImGui::SetScrollX(w,pending_focus_->scroll_x);
      ImGui::SetScrollY(w,pending_focus_->scroll_y);
      if (pending_focus_->widget) ImGui::SetFocusID(pending_focus_->widget,w);
    }
    pending_focus_.reset();
  }
  previous_frame_ = place();
  if (!core_.comparison_refusal().empty()) {
    const auto* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x * 0.65f, 0), ImGuiCond_Always);
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool open = true;
    const std::string title = std::string(core_.strings().tr("panel.compare.title")) + "###comparison_refused";
    if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings)) {
      scene_line(core_.comparison_refusal());
      if (ui::dialog_actions({{core_.strings().tr("button.close")}}) == 0) open = false;
    }
    ImGui::End();
    if (!open) core_.dismiss_comparison_refusal();
  }
  replay_recovery();
  run_preferences();
  template_dialog();
  save_copy_dialog();
  dialogs();
  about();
  keyboard();
  finish_typed_frame(core_);
}

void ShellUi::acknowledge_replay_cancel(const std::string& path, bool failed, bool canceled, std::string_view refusal) {
  const auto& facts = folder_facts(path);
  auto identity = run_identity(facts.scenario, facts.policy, facts.seed, facts.number, {}, {});
  if (facts.scenario.empty()) {
    const auto name = std::filesystem::u8path(path).filename().u8string();
    identity.assign(name.begin(), name.end());
  }
  replay_exit_path_ = path;
  if (refusal.starts_with(path) && !path.empty()) {
    refusal.remove_prefix(path.size());
    const auto start = refusal.find_first_not_of("\r\n ");
    refusal = start == refusal.npos ? std::string_view{} : refusal.substr(start);
  }
  const auto sentence = refusal.find(". ");
  if (sentence != refusal.npos) refusal = refusal.substr(0, sentence + 1);
  replay_exit_message_ = std::string(!refusal.empty() ? "Replay not opened" : canceled && !failed ? "Replay canceled" : "Replay closed") +
      (identity.empty() ? "" : " · " + identity) + (!refusal.empty() ? " · " + std::string(refusal) : failed ? " (could not be replayed)" : "");
  core_.set_status(replay_exit_message_);
}

void ShellUi::replay_recovery() {
#ifdef PHAROS_RECORDING_SERVICE
  const char* title = "Could not replay this run";
  if (!core_.recording_error()) {
    if (ImGui::IsPopupOpen(title)) {
      const auto& popups = GImGui->OpenPopupStack;
      for (int i = 0; i < popups.Size; ++i) {
        if (popups[i].Window && std::string_view(popups[i].Window->Name) == title) {
          ImGui::ClosePopupToLevel(i, true);
          break;
        }
      }
    }
    return;
  }
  const auto refusal = *core_.recording_error();
  if (!ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
  ImGui::SetNextWindowSize({std::min(600.f * scale_, ImGui::GetMainViewport()->WorkSize.x * .85f), 0});
  if (!ui::begin_dialog(title, true)) return;
  if (core_.view().replay && !core_.view().replay->folder().empty()) {
    const auto owner = source();
    const char* side = owner.side == Evidence::Baseline ? "Baseline A" :
                       owner.side == Evidence::Candidate ? "Candidate B" : "Current recording";
    ImGui::TextWrapped("%s remains open", side);
    ui::path_text(core_.view().replay->folder());
  }
  auto close = [this] { core_.dismiss_recording_error(); ImGui::CloseCurrentPopup(); };
  auto retry = [&](const std::string& folder) {
    close();
    UserEventArgs args;
    args.path = folder;
    if (folder == refusal.folder) args.replay_destination = refusal.destination;
    raise(GuiEvent::OPEN_RUN, args);
  };
  replay::ReplayActions actions;
  actions.retry_open = retry;
  actions.cancel = [&] { close(); acknowledge_replay_cancel(refusal.folder, true, false, refusal.message); };
  actions.choose_folder = [&] {
    auto path = results_picker ? results_picker() : script_mode_ ? std::nullopt :
        pick_shell_path(hwnd_, core_, ShellPicker::Replay);
    if (path) retry(*path);
  };
  if (results::has_report_files(std::filesystem::u8path(refusal.folder)))
    actions.open_results = [&](const std::string& folder) { close(); open_results(folder); };
  replay::draw_replay_open_error(refusal.folder, refusal.message, core_.strings(), actions);
  if (ImGui::IsKeyPressed(ImGuiKey_Escape)) actions.cancel();
  ImGui::EndPopup();
#endif
}

void ShellUi::recent_scenarios(bool menu) {
  const auto& paths = core_.session_file().recent_files;
  if (paths.empty() || (menu && !ImGui::BeginMenu("Recent scenarios"))) return;
  if (!menu) ImGui::SeparatorText("Recent scenarios");
  for (const auto& path : paths) {
    const auto file = std::filesystem::u8path(path);
    auto label = file.filename().u8string();
    if (std::count_if(paths.begin(), paths.end(), [&](const auto& other) {
          return std::filesystem::u8path(other).filename() == file.filename();
        }) > 1) label += u8" · " + file.parent_path().u8string();
    ImGui::PushID(path.c_str());
    const std::string filename(label.begin(), label.end());
    std::error_code ec;
    const auto modified = std::filesystem::last_write_time(file, ec);
    auto [entry, fresh] = recent_titles_.try_emplace(path);
    auto& [stamp, title] = entry->second;
    if (fresh || stamp != modified) {
      stamp = modified;
      title.clear();
      std::ifstream input(file, std::ios::binary);
      if (input) {
        const std::string bytes{std::istreambuf_iterator<char>(input), {}};
        const auto parsed = serial::parse_toml(bytes);
        const auto* id = parsed.root.find_path("meta.id");
        const auto* stored = parsed.root.find_path("meta.title");
        const char* name = id && id->is_string() ? supplied_example_title(core_.strings(), id->as_string()) : nullptr;
        if (!name && id && id->is_string()) name = supplied_template_text(id->as_string());
        if (name) title = name;
        else if (stored && stored->is_string()) title = stored->as_string();
      }
    }
    const auto& caption = title.empty() ? filename : title;
    if (menu ? ImGui::MenuItem(caption.c_str(), title.empty() ? nullptr : filename.c_str()) : ui::link(caption.c_str())) {
      UserEventArgs args; args.path = path; raise(GuiEvent::OPEN_SCENARIO, args);
    }
    widget_tip(path.c_str());
    if (!title.empty() && !menu) {
      ui::same_line_if_fits(filename.c_str());
      ImGui::TextDisabled("%s", filename.c_str());
    }
    ImGui::PopID();
  }
  if (menu) ImGui::EndMenu();
}

void ShellUi::menu_bar() {
  const ImVec2 pad = ImGui::GetStyle().FramePadding;
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(pad.x,std::max(2.f, (std::min(26 * scale_, ImGui::GetFontSize() + 13.f) - ImGui::GetFontSize()) / 2)));
  const bool menu = ImGui::BeginMainMenuBar();
  if (menu) ImGui::GetCurrentWindow()->Flags |= ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
  ImGui::PopStyleVar();
  if (!menu) return;
  const Strings& s = core_.strings();
  const GuiState st = core_.state();
  if (!core_.dialog() && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup) && ImGui::IsKeyPressed(ImGuiKey_F10)) {
    auto* bar = ImGui::GetCurrentWindow();
    ImGui::FocusWindow(bar);
    ImGui::SetFocusID(bar->GetID(s.tr("menu.file.label")), bar);
    ImGui::SetNavCursorVisible(true);
  }
  if (ImGui::BeginMenu(s.tr("menu.file.label"))) {
    const char* busy = engine_alive(st) ? "Not available while a run is active." :
        st == GuiState::REPLAY ? "Close the replay first." : st == GuiState::COMPARE ? "Close the comparison first." :
        "Return to editable Setup first.";
    auto scenario_item = [&](FrameCommand cmd, const char* key, const char* shortcut, const char* reason) {
      const auto gate = command(cmd);
      const bool enabled = gate.visible && gate.availability.enabled;
      if (ImGui::MenuItem(s.tr(key), shortcut, false, enabled)) invoke(cmd);
      if (!enabled) ui::hover_reason(gate.availability.reason.empty() ? reason : gate.availability.reason.c_str());
      else if (cmd == FrameCommand::NewScenario) ImGui::SetItemTooltip("Create a new unsaved scenario from a template.");
    };
    scenario_item(FrameCommand::OpenScenario, "menu.file.open_scenario", "Ctrl+O", busy);
    scenario_item(FrameCommand::NewScenario, "menu.file.new", "Ctrl+N", busy);
    const auto open_scenario = command(FrameCommand::OpenScenario);
    if (open_scenario.visible) {
      ImGui::BeginDisabled(!open_scenario.availability.enabled);
      recent_scenarios(true);
      ImGui::EndDisabled();
      if (ImGui::BeginMenu("Open example", open_scenario.availability.enabled)) {
        for (bool busy_example : {true, false})
          if (ImGui::MenuItem(supplied_example_title(s, busy_example ? "SCN-LOAD-BASE" : "SCN-ARC-SINGLE")))
            core_.open_example(busy_example);
        ImGui::EndMenu();
      }
    }
    ImGui::Separator();
    const auto save_reason = st == GuiState::EMPTY ? "Open a scenario first." : busy;
    scenario_item(FrameCommand::Save, "menu.file.save", "Ctrl+S", save_reason);
    scenario_item(FrameCommand::SaveAs, core_.save_requires_copy() ? "menu.file.save_copy" : "menu.file.save_as", "Ctrl+Shift+S", save_reason);
    ImGui::Separator();
#if defined(PHAROS_SETUP_EDITORS)
    if (ImGui::MenuItem("Run preferences...", nullptr, false, !engine_alive(st))) next_settings_ = true;
    ui::hover_reason(engine_alive(st) ? "Run preferences can be changed after the current run ends." :
                    "Set the default starting speed, initial pause and output destination.");
    ImGui::Separator();
#endif
    const bool evidence = !engine_alive(st) && st != GuiState::REPLAY;
    if (ImGui::MenuItem(s.tr("menu.file.open_results"), nullptr, false, evidence)) pick_results();
    ui::hover_reason(evidence ? "Open the run’s report in Results." : busy);
    if (evidence) recent_results();
    if (ImGui::MenuItem(s.tr("menu.file.open_run"), nullptr, false, evidence)) {
      auto path = results_picker ? results_picker() : script_mode_ ? std::nullopt :
          pick_shell_path(hwnd_, core_, ShellPicker::Replay);
      if (path) { UserEventArgs args; args.path = *path; raise(GuiEvent::OPEN_RUN, args); }
    }
    if (!evidence) ui::hover_reason(busy);
    if (ImGui::MenuItem(s.tr("menu.file.open_pair"), nullptr, false, evidence)) pick_pair();
    if (!evidence) ui::hover_reason(busy);
    const bool named_close = named_return() && !location_.files &&
        (location_.evidence == Evidence::Saved || st == GuiState::REPLAY || st == GuiState::COMPARE);
    if (!named_close && !(st == GuiState::COMPARE && core_.guided_pair()) && (location_.evidence == Evidence::Saved || GuiFsm::defined(st, GuiEvent::CLOSE))) {
      ImGui::Separator();
      const char* label = location_.evidence == Evidence::Saved ? "Close saved results" :
          st == GuiState::COMPARE ? "Close comparison" : st == GuiState::REPLAY ? "Close replay" :
          run_display_state(st) ? "Close run and scenario" : "Close scenario";
      if (ImGui::MenuItem(label)) {
        if (location_.evidence == Evidence::Saved) close_child(); else raise(GuiEvent::CLOSE);
      }
    }
    ImGui::Separator();
    if (ImGui::MenuItem(s.tr("menu.file.exit"))) core_.request_exit();
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(s.tr("menu.view.label"))) {
    if (ImGui::BeginMenu(s.tr("menu.view.text_size"))) {
      for (double f : kTextSizes) {
        char label[16];
        std::snprintf(label, sizeof label, "%d%%", static_cast<int>(f * 100.0 + 0.5));
        if (ImGui::MenuItem(label, nullptr, core_.session_file().font_scale == f)) {
          core_.session_file().font_scale = f;
          session_changed_ = style_changed_ = true;
        }
      }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu(s.tr("menu.view.theme"))) {
      Theme& th = core_.session_file().theme;
      if (ImGui::MenuItem(s.tr("menu.view.theme_dark"), nullptr, th == Theme::DARK)) {
        th = Theme::DARK;
        session_changed_ = style_changed_ = true;
      }
      if (ImGui::MenuItem(s.tr("menu.view.theme_light"), nullptr, th == Theme::LIGHT)) {
        th = Theme::LIGHT;
        session_changed_ = style_changed_ = true;
      }
      ImGui::EndMenu();
    }
    if (workspace() == Workspace::Run && ImGui::BeginMenu("Run regions")) {
      run_region_choices(true);
      ImGui::EndMenu();
    }
    if (root_ && ImGui::DockBuilderGetNode(root_) && ImGui::DockBuilderGetNode(root_)->IsSplitNode() &&
        ImGui::MenuItem(s.tr("menu.view.reset_layout"))) reset_layout();
    ImGui::EndMenu();
  }
  const auto help = std::string(s.tr("menu.help.label")) + "###menu_help";
  if (std::exchange(focus_help_, false)) {
    auto* bar = ImGui::GetCurrentWindow();
    ImGui::FocusWindow(bar);
    ImGui::SetFocusID(bar->GetID(help.c_str()), bar);
    ImGui::SetNavCursorVisible(true);
  }
  if (ImGui::BeginMenu(help.c_str())) {
    if (ImGui::MenuItem("Keyboard shortcuts")) shortcuts_ = true;
    if (ImGui::MenuItem(s.tr("menu.help.about"))) about_open_ = true;
    ImGui::EndMenu();
  }

  notice_menu_id_ = 0;
  const auto& notices = core_.notices();
  {
    const auto title = "Recent notices (" + std::to_string(notices.size()) + ")   ";
    const auto width = ImGui::CalcTextSize(title.c_str()).x + 3 * ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - width));
    ImGui::SetNextWindowSizeConstraints({0,0}, {ImGui::GetMainViewport()->Size.x * .8f, ImGui::GetMainViewport()->Size.y * .7f});
    notice_menu_id_ = ImGui::GetID(title.c_str());
    auto* bar = ImGui::GetCurrentWindow();
    const auto start = ImGui::GetCursorScreenPos();
    const auto arrow_x = start.x + ImGui::CalcTextSize(title.c_str()).x;
    const auto arrow_y = bar->MenuBarRect().GetCenter().y;
    const bool open = ImGui::BeginMenu(title.c_str());
    const float radius = 3.5f * scale_;
    bar->DrawList->AddTriangleFilled({arrow_x - radius, arrow_y - radius / 2}, {arrow_x + radius, arrow_y - radius / 2},
                                     {arrow_x, arrow_y + radius}, ImGui::GetColorU32(ImGuiCol_Text));
    if (open) {
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(420 * scale_, ImGui::GetMainViewport()->Size.x * .7f));
      if (notices.empty()) ImGui::TextUnformatted("No warnings or failures in this session.");
      for (auto it = notices.rbegin(); it != notices.rend(); ++it) {
        if (it != notices.rbegin()) ImGui::Separator();
        ImGui::Text("%s · %s%s", it->local_time.c_str(), it->folders.empty() ? it->text.c_str() : "Run folder not opened",
            it->count > 1 ? (" (" + std::to_string(it->count) + "×)").c_str() : "");
        if (!it->folders.empty()) ui::hover_reason(it->text.c_str());
        for (const auto& folder : it->folders) {
          ui::path_text(folder);
          ui::hover_reason(folder.c_str());
        }
      }
      ImGui::PopTextWrapPos();
      ImGui::EndMenu();
    }
  }
  ImGui::EndMainMenuBar();
}

void ShellUi::draw_viewpoint() {
  viewpoint_visible_ = true;
  bool analyst = core_.display().truth_shown;
  if (ui::viewpoint(analyst)) set_viewpoint(source(), analyst);
}
void ShellUi::dialogs() {
  const std::optional<PendingDialog>& d = core_.dialog();
  if (!d) {
    if (popup_open_) {
      auto& popups = GImGui->OpenPopupStack;
      for (int i = 0; i < popups.Size; ++i) {
        if (popups[i].Window && std::string_view(popups[i].Window->Name).ends_with("###pharos_dialog")) {
          ImGui::ClosePopupToLevel(i, true);
          break;
        }
      }
    }
    popup_open_ = false;
    return;
  }
  const Strings& s = core_.strings();
  const char* cancel_key = d->kind != DialogKind::STOP && d->kind != DialogKind::EXIT_RUNNING ? "button.cancel"
                           : core_.state() == GuiState::STEPPING ? "scene.continue_stepping" : core_.state() == GuiState::PAUSED ? "scene.stay" : "scene.keep";
  if (d->kind == DialogKind::STOP && script_mode_) {
    report_.stop_confirmation = std::string(s.tr("dialog.stop.title")) + "\n" + s.tr(cancel_key) + "\n" + s.tr("button.stop");
  }
  const char* title_key = "dialog.stop.title";
  const char* text_key = "dialog.stop.text";
  switch (d->kind) {
    case DialogKind::STOP: break;
    case DialogKind::EXIT_RUNNING:
      title_key = "dialog.exit_running.title";
      text_key = "dialog.exit_running.text";
      break;
    case DialogKind::DISCARD_EDITS:
      title_key = "dialog.discard.title";
      text_key = "dialog.discard.text";
      break;
    case DialogKind::OVERWRITE:
      title_key = "dialog.overwrite.title";
      text_key = "dialog.overwrite.text";
      break;
    case DialogKind::OPEN_FAILED:
      title_key = "dialog.open_failed.title";
      text_key = "dialog.open_failed.text";
      break;
    case DialogKind::SAVE_COMMENTED:
      title_key = "dialog.save_commented.title";
      text_key = "dialog.save_commented.text";
      break;
  }
  const auto filename = std::filesystem::u8path(core_.file_path()).filename().u8string();
  const std::string file(filename.begin(), filename.end());
  const auto discard_title = "Unsaved changes in " + (file.empty() ? core_.identity().scenario_id : file);
  const std::string id = std::string(d->kind == DialogKind::DISCARD_EDITS ? discard_title.c_str() : d->kind == DialogKind::OVERWRITE && !d->destination.exists && !d->destination.folder.empty() ?
      "Confirm run folder" : s.tr(title_key)) + "###pharos_dialog";
  if (!popup_open_) {
    if (d->kind == DialogKind::OVERWRITE) {
      previous_collision_.reset();
      folder_facts_.erase(d->destination.folder);
    }
    ImGui::OpenPopup(id.c_str());
    popup_open_ = true;
  }
  if (!ui::begin_dialog(id.c_str(), d->kind == DialogKind::OVERWRITE || d->kind == DialogKind::OPEN_FAILED ||
      d->kind == DialogKind::SAVE_COMMENTED)) return;
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(38.0f * ImGui::GetFontSize(), ImGui::GetMainViewport()->WorkSize.x * 0.78f));
  if (d->kind == DialogKind::OVERWRITE && !d->destination.folder.empty()) {
    const auto& target = d->destination;
    ui::subheading("Run folder");
    ui::path_text(target.folder);
    if (target.exists) {
      const auto& existing = folder_facts(target.folder);
      const auto next = core_.identity();
      const auto identity = configured_run_identity();
      const auto at = identity.rfind("Recording level ");
      const auto recording = at == identity.npos ? "Unavailable" : identity.substr(at + 16);
      if (ImGui::BeginTable("##collision", 3, ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableSetupColumn("Setting", ImGuiTableColumnFlags_WidthStretch, .9f);
        ImGui::TableSetupColumn(core_.preparing_candidate() ? "Run B (new)" : "New run", ImGuiTableColumnFlags_WidthStretch, 1.f);
        ImGui::TableSetupColumn("Existing run", ImGuiTableColumnFlags_WidthStretch, 1.65f);
        ImGui::TableHeadersRow();
        auto row = [&](const char* label, const std::string& proposed, const std::string& saved,
                       const std::string FolderFacts::*member = nullptr) {
          ImGui::TableNextColumn(); ImGui::Text("%s%s", label, member != &FolderFacts::status && member != &FolderFacts::saved && proposed != saved ? " · Differs" : "");
          ImGui::TableNextColumn(); ImGui::TextWrapped("%s", proposed.c_str());
          ImGui::TableNextColumn();
          const auto previous = member && previous_collision_ ? (*previous_collision_).*member : std::string{};
          const auto earlier = member == &FolderFacts::saved && previous.starts_with("saved ") ? previous.substr(6) :
              member == &FolderFacts::status ? std::string(variant_text(previous).name) : previous;
          if (member && previous_collision_ && earlier != saved)
            ImGui::TextWrapped("Changed · %s", saved.c_str());
          else if (member == &FolderFacts::saved && previous_collision_)
            ImGui::TextWrapped("Files changed · %s", saved.c_str());
          else ImGui::TextWrapped("%s", saved.empty() ? "Unavailable" : saved.c_str());
        };
        row("Scenario ID", next.scenario_id, existing.scenario, &FolderFacts::scenario);
        row("Policy", next.policy_name, existing.policy, &FolderFacts::policy);
        row("Seed", std::to_string(next.master_seed), existing.seed, &FolderFacts::seed);
        row("Run number", std::to_string(next.run_index), existing.number, &FolderFacts::number);
        row("Recording level", recording, existing.level, &FolderFacts::level);
        row("Status", "Ready to run", variant_text(existing.status).name, &FolderFacts::status);
        row("Saved", "—", existing.saved.starts_with("saved ") ? existing.saved.substr(6) : existing.saved, &FolderFacts::saved);
        ui::hover_reason(target.folder.c_str());
        ImGui::TableNextRow(); ImGui::TableSetColumnIndex(2);
        if (results::has_report_files(std::filesystem::u8path(target.folder)) && ui::link("Open existing results")) {
          const auto path = target.folder;
          core_.answer_dialog(false);
          open_results(path);
          ImGui::EndTable();
          ImGui::PopTextWrapPos();
          ImGui::CloseCurrentPopup(); popup_open_ = false;
          ImGui::EndPopup();
          return;
        }
        ImGui::EndTable();
      }
      if (core_.preparing_candidate() && !core_.protects_baseline(d->args)) {
        const auto* a = core_.baseline();
        if (a && existing.scenario == a->identity.scenario_id && existing.seed == std::to_string(a->identity.master_seed)
            && existing.number == std::to_string(a->identity.run_index))
          ImGui::TextWrapped("This folder holds another %s run with the same scenario, seed and run number.", existing.policy.c_str());
        ImGui::TextWrapped("Baseline A is stored in a different folder and is not changed.");
        ui::hover_reason(core_.baseline_folder().c_str());
      }
      if (!core_.protects_baseline(d->args)) ImGui::TextWrapped("Replace existing run deletes the existing run's files. This cannot be undone.");
    } else ImGui::TextWrapped("The new run will use this folder.");
    const float warning_y = ImGui::GetCursorPosY();
    for (const auto& message : d->messages) ui::warning_text(message.c_str());
    ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), warning_y + 2 * ImGui::GetTextLineHeightWithSpacing()));
  } else if (d->kind == DialogKind::SAVE_COMMENTED) {
    ImGui::TextWrapped("Saving rewrites %s in the standard PHAROS layout and removes its comments and manual formatting.", file.c_str());
    ui::path_text(core_.file_path());
    ImGui::TextWrapped("To keep %s as it is, save the changes to a new file.", file.c_str());
  } else if (d->kind == DialogKind::DISCARD_EDITS) {
    ImGui::TextWrapped("%s Edits made since the scenario was opened are otherwise lost.",
        core_.discard_for_exit() ? "Save changes before exiting PHAROS?" :
        d->event == GuiEvent::NEW ? "Save changes before creating a scenario?" :
        d->event == GuiEvent::OPEN_SCENARIO ? "Save changes before opening another scenario?" :
        core_.choosing_policy() ? "Save changes before leaving comparison setup?" : "Save changes before closing the scenario?");
  } else {
    ImGui::TextUnformatted(s.tr(text_key));
    if ((d->kind == DialogKind::STOP || d->kind == DialogKind::EXIT_RUNNING) && core_.state() == GuiState::RUNNING)
      ImGui::TextUnformatted("The run keeps going until you choose.");
  }
  if (d->kind == DialogKind::OPEN_FAILED) ui::path_text(d->args.path);
  if (d->kind != DialogKind::OVERWRITE || d->destination.folder.empty())
    for (const auto& m : d->messages) ImGui::TextUnformatted(m.c_str());
  ImGui::PopTextWrapPos();
  ImGui::Separator();
  bool done = false;
  // Escape always dismisses the confirmation.
  switch (d->kind) {
    case DialogKind::OPEN_FAILED:
      if (ui::dialog_actions({{s.tr("button.close")}}) == 0 || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        core_.answer_dialog(false);
        done = true;
      }
      break;
    case DialogKind::OVERWRITE: {
      const auto target = d->destination;
      const bool launch = !core_.protects_baseline(d->args) && (target.readable || target.folder.empty());
      const bool replace = target.exists || target.folder.empty();
      const char* start = core_.preparing_candidate() ? "Start run B" : "Start run";
      const auto choice = ui::dialog_actions({{launch && !replace ? start : nullptr},
          {s.tr("button.other_root")}, {nullptr},
          {launch && replace ? s.tr("button.overwrite") : nullptr, true, nullptr, true}, {s.tr("button.cancel")}}, 1, std::exchange(refocus_collision_, false));
      if (choice == 0) {
        const auto root = d->args.path.empty() ? core_.session_file().out_root : d->args.path;
        core_.answer_dialog(true, Choice::OTHER_ROOT, root);
        done = true;
      } else if (choice == 1) {
        auto path = results_picker ? results_picker() : script_mode_ ? std::nullopt :
            pick_shell_path(hwnd_, core_, ShellPicker::OutputFolder);
        if (path) { folder_facts_.clear(); core_.preview_collision_root(*path); done = !core_.dialog(); }
      } else if (choice == 3) {
        const auto previous = folder_facts(target.folder);
        core_.answer_dialog(true, Choice::OVERWRITE);
        done = !core_.dialog();
        if (!done) { previous_collision_ = previous; folder_facts_.erase(target.folder); refocus_collision_ = true; }
      }
      const bool cancel = choice == 4;
      if (!done && (cancel || ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        core_.answer_dialog(false);
        done = true;
      }
      break;
    }
    case DialogKind::SAVE_COMMENTED: {
      const int choice = ui::dialog_actions({{"Save without comments", true, nullptr, true}, {"Save as new file..."}, {s.tr("button.cancel")}}, 2);
      if (choice >= 0 || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        if (choice == 1) {
          core_.save_commented_as_new();
          save_scenario(true);
        } else core_.answer_dialog(choice == 0);
        done = true;
      }
      break;
    }
    default: {
      const char* yes_key = d->kind == DialogKind::DISCARD_EDITS    ? "button.discard"
                            : d->kind == DialogKind::EXIT_RUNNING   ? "button.stop_and_exit"
                            : d->kind == DialogKind::SAVE_COMMENTED ? "button.save"
                                                                    : "button.stop";
      const bool discard = d->kind == DialogKind::DISCARD_EDITS && can_edit_scenario(core_.state());
      const char* save = core_.save_requires_copy() ? "Save copy..." : "Save";
      const auto action = ui::dialog_actions({{discard ? save : nullptr}, {s.tr(yes_key), true, nullptr, true}, {s.tr(cancel_key)}}, 2);
      if (action == 0) {
        core_.save_before_discard();
        save_scenario(false);
        done = true;
      }
      if (action == 1) {
        core_.answer_dialog(true);
        done = true;
      }
      const bool cancel = action == 2;
      if (!done && (cancel || ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        core_.answer_dialog(false);
        done = true;
      }
      break;
    }
  }
  if (done) {
    ImGui::CloseCurrentPopup();
    popup_open_ = false;
  }
  ImGui::EndPopup();
}

void ShellUi::about() {
  if (shortcuts_) { ImGui::OpenPopup("Keyboard shortcuts"); shortcuts_ = false; }
  if (about_open_) { ImGui::OpenPopup("About PHAROS"); about_open_ = false; }
  const auto close = [this] {
    if (ui::dialog_actions({{"Close"}}) == 0 || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      ImGui::CloseCurrentPopup();
      focus_help_ = true;
    }
    ImGui::SetItemDefaultFocus();
  };
  if (ImGui::IsPopupOpen("Keyboard shortcuts"))
    ImGui::SetNextWindowSize({std::min(52 * ImGui::GetFontSize(), ImGui::GetMainViewport()->WorkSize.x - 16.f), 0}, ImGuiCond_Appearing);
  if (ui::begin_dialog("Keyboard shortcuts")) {
    const bool live = command(FrameCommand::Stop).visible;
    const bool playback = !live && command(FrameCommand::PauseResume).visible;
    const bool editable = workspace() == Workspace::Setup && location_.evidence == Evidence::Current;
    const float key_width = std::max({ImGui::CalcTextSize("Ctrl+. / Ctrl+Shift+.").x,
                                      ImGui::CalcTextSize("Ctrl+S / Ctrl+Shift+S").x,
                                      ImGui::CalcTextSize("Alt+Left / Alt+Right").x}) + ImGui::GetFontSize() * 1.5f;
    bool table = false;
    auto section = [&](const char* heading) {
      if (table) ImGui::EndTable();
      if (ImGui::GetMainViewport()->Size.y >= 800.f) ImGui::Spacing();
      ui::subheading(heading);
      table = ImGui::BeginTable(heading, 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoSavedSettings);
      if (table) {
        ImGui::TableSetupColumn("Shortcut", ImGuiTableColumnFlags_WidthFixed, key_width);
        ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
      }
    };
    auto key = [&](const char* binding, const char* meaning) {
      if (!table) return;
      ImGui::TableNextColumn(); ImGui::TextUnformatted(binding);
      ImGui::TableNextColumn(); ImGui::TextWrapped("%s", meaning);
    };
    section("Everywhere");
    key("F10", "Open the menu bar");
    key("Tab / Shift+Tab", "Next / previous control");
    key("F6 / Shift+F6", "Next / previous region");
    key("Enter or Space", "Activate the focused control");
    key("Escape", "Close or cancel");
    key("Alt+Left / Alt+Right", "Back / Forward");

    section(editable ? "Setup (this workspace)" : "Setup");
    key("Ctrl+N / Ctrl+O", "New from template... / Open scenario...");
    key("Ctrl+S / Ctrl+Shift+S", "Save scenario / Save scenario as... (Save scenario copy... for a supplied example)");
    key("F5", "Start run");


    section(live ? "Live run (this workspace)" : "Live run");
    key("Shift+F5", "Stop run...");
    key("Space or Pause", "Pause or resume");
    key("0 / 1", "Maximum speed / Real-time speed (×1)");
    key("+ / −", "Faster / slower");
    key(". / Shift+.", "Next observation / Next engine event");
    key("Ctrl+. / Ctrl+Shift+.", "Next tracking observation / Next observation for selected track");


    section(playback ? "Replay and Linked playback (this workspace)" : "Replay and Linked playback");
    key("Space or Pause", "Play or pause");


    section("Focused plot or table");
    key("Ctrl+F / Ctrl+C", "Find in this view / Copy exact value");
    key("Home", "Fit the view (Map: Fit; Beam timeline: Fit full run)");
    key("F", "Switch on or off: Keep selection centered (Map) or Timeline follows current time (Beam timeline)");
    key("[ / ]", "Previous / next job");
    key("Ctrl+Wheel", "Zoom the Beam timeline");
    key("T", "Change viewpoint");


    if (table) ImGui::EndTable();
    ImGui::TextUnformatted("Space acts on a focused control first.");
    close();
    ImGui::EndPopup();
  }
  if (ImGui::IsPopupOpen("About PHAROS"))
    ImGui::SetNextWindowSize({std::min(42 * ImGui::GetFontSize(), ImGui::GetMainViewport()->WorkSize.x - 16.f), 0}, ImGuiCond_Appearing);
  if (ui::begin_dialog("About PHAROS")) {
    const auto& str = core_.strings();
    ui::subheading(str.tr("app.title"));
    ImGui::TextUnformatted("Phased-Array Radar Open Simulator");
    const std::string program_version(build_info::kProgramVersion);
    const auto commit = build_info::kCodeCommit;
    const std::string hash = commit.find_first_not_of('0') == commit.npos ? "Unavailable" : std::string(commit.substr(0,12));
    const auto api = std::to_string(SIM_PLUGIN_API_MAJOR) + "." + std::to_string(SIM_PLUGIN_API_MINOR);
    auto version = [](std::string text) {
      if (text.ends_with(" WIP")) text.replace(text.size()-4, 4, " (development snapshot)");
      return text;
    };
    std::string info = "PHAROS";
    auto row = [&](const char* name, const std::string& value) {
      ImGui::TableNextColumn(); ImGui::TextUnformatted(name);
      ImGui::TableNextColumn(); ImGui::TextUnformatted(value.c_str());
      info += "\n" + std::string(name) + "  " + value;
    };
    if (ImGui::BeginTable("##about", 2, ImGuiTableFlags_SizingFixedFit)) {
      ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, std::max(ImGui::CalcTextSize("Build commit").x, ImGui::CalcTextSize("Developed by").x));
      ImGui::TableSetupColumn("Value");
      row("Version", program_version); row("Build commit", hash); row("Plug-in API", api); row("License", "MIT");
      row("Developed by", "Jinsoo Park");
      row("Contact", "waldo0322@gmail.com");
      ImGui::EndTable();
    }
    ui::subheading("Libraries");
    if (ImGui::BeginTable("##libraries", 2, ImGuiTableFlags_SizingFixedFit)) {
      ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, std::max(ImGui::CalcTextSize("Build commit").x, ImGui::CalcTextSize("Developed by").x));
      ImGui::TableSetupColumn("Value");
      row("Dear ImGui", version(IMGUI_VERSION)); row("ImPlot", version(IMPLOT_VERSION));
      ImGui::EndTable();
    }
    ui::subheading("Citation");
    const std::string citation = R"(Jinsoo Park, Wonyeong Lee, and Jinkyu Lee, "PHAROS: Phased-Array Radar Open Simulator for Real-Time Beam Scheduling," manuscript under review, 2026.)";
    const auto citation_version = "Report the version with the citation: PHAROS version " + program_version + ", build " + hash + ".";
    ImGui::TextWrapped("%s", citation.c_str());
    ImGui::TextWrapped("%s", citation_version.c_str());
    const char* repository = "https://github.com/waldo0322/pharos";
    if (ImGui::TextLinkOpenURL("Source repository", repository) || ImGui::IsWindowAppearing())
      about_version_copied_ = false;
    ImGui::Spacing();
    info += "\n" + citation + "\n" + citation_version + "\n" + repository;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(about_version_copied_ ? "Version information copied." : "");
    ui::same_line_if_fits("Copy version information       Close");
    const auto action = ui::dialog_actions({{"Copy version information"}, {"Close"}}, 1);
    if (action == 0) {
      ImGui::SetClipboardText(info.c_str());
      about_version_copied_ = true;
    }
    if (action == 1 || ImGui::IsKeyPressed(ImGuiKey_Escape)) { ImGui::CloseCurrentPopup(); focus_help_ = true; }
    ImGui::EndPopup();
  }
}

void ShellUi::keyboard() {
  if (core_.dialog() || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) return;  // Esc belongs to the dialog
  const ImGuiIO& io = ImGui::GetIO();
  const bool text = io.WantTextInput || (GImGui->InputTextState.ID && GImGui->InputTextState.ID == ImGui::GetActiveID());                 // 13.3.6: an input field takes one-letter keys, Ctrl+C, Ctrl+F
  const bool nav_focus = io.NavActive && io.NavVisible;  // Space presses the focused item; ".", "Shift+." too
  const auto chord = [](ImGuiKeyChord c) { return ImGui::IsKeyChordPressed(c); };
  if (chord(ImGuiMod_Alt | ImGuiKey_LeftArrow)) history_move(false);
  if (chord(ImGuiMod_Alt | ImGuiKey_RightArrow)) history_move(true);
  using C = FrameCommand;
  if (chord(ImGuiKey_F5)) invoke(C::Start);
  if (chord(ImGuiMod_Shift | ImGuiKey_F5)) invoke(C::Stop);
  if (chord(ImGuiKey_Pause) || (!text && !nav_focus && chord(ImGuiKey_Space))) invoke(C::PauseResume);
  if (!text) {
    if (chord(ImGuiKey_Period)) invoke(C::StepObservation);
    if (chord(ImGuiMod_Shift | ImGuiKey_Period)) invoke(C::StepEvent);
    if (chord(ImGuiMod_Ctrl | ImGuiKey_Period)) invoke(C::StepTracking);
    if (chord(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Period)) invoke(C::StepSelectedTrack);
  }
  const bool live = command(C::Stop).visible;
  if (!text && live) {
    const std::int64_t pm = core_.display().speed_pm;
    if (chord(ImGuiKey_Equal) || chord(ImGuiMod_Shift | ImGuiKey_Equal) || chord(ImGuiKey_KeypadAdd)) {
      core_.set_speed(speed_step_up(pm));
    }
    if (chord(ImGuiKey_Minus) || chord(ImGuiKey_KeypadSubtract)) core_.set_speed(speed_step_down(pm));
    if (chord(ImGuiKey_1)) core_.set_speed(1000);
    if (chord(ImGuiKey_0)) core_.set_speed(0);
  }
  if (!text && viewpoint_visible_ && chord(ImGuiKey_T))
    set_viewpoint(source(), !core_.display().truth_shown);
  // Screen shortcuts go to the focused screen (13.3.6).
  const auto to_screen = [this](PanelShortcut k) {
    const std::size_t i = idx(focused_);
    const auto* nav = GImGui->NavWindow;
    const auto* panel_window = ImGui::FindWindowByName(report_.windows[i].c_str());
    if (!nav || !panel_window || !report_.visible[i] || !panels_.contains(focused_instance_) ||
        nav->RootWindow != panel_window->RootWindow) return;
    const ViewModel vm = panel_view();
    PanelContext ctx{vm, core_.strings(), core_, focused_, scale_, false, core_.session_file().theme};
    ctx.navigation = this;
    panels_[focused_instance_]->on_shortcut(k, ctx);
  };
  if (!text && chord(ImGuiKey_F)) to_screen(PanelShortcut::FOLLOW);
  if (!text && chord(ImGuiKey_Home)) to_screen(PanelShortcut::FIT);
  if (!text && chord(ImGuiMod_Ctrl | ImGuiKey_C)) to_screen(PanelShortcut::COPY);
  if (!text && chord(ImGuiMod_Ctrl | ImGuiKey_F)) to_screen(PanelShortcut::FILTER);
  if (chord(ImGuiKey_F6) || chord(ImGuiMod_Shift | ImGuiKey_F6)) {
    const int direction = io.KeyShift ? -1 : 1;
    // Include frame controls and report tabs. Each is a separate window in the docking layout.
    std::vector<ImGuiWindow*> regions;
    auto add = [&](const std::string& name) {
      auto* w = ImGui::FindWindowByName(name.c_str());
      if (w && w->Active && !w->Hidden) regions.push_back(w);
    };
    for (int i = 0; i < max_panes; ++i) {
      if (!report_.visible_slots[i]) continue;
      add(pane_id(i));
      auto* pane = ImGui::FindWindowByName(pane_id(i).c_str());
      for (auto* w : GImGui->Windows) {
        if (!pane || w == pane || w->RootWindow != pane || !w->Active || w->Hidden) continue;
        if (keyboard_region(w) == w) regions.push_back(w);
      }
    }
    add("##workspaces");
    add("##MainMenuBar");
    auto it = regions.end();
    for (auto* w = GImGui->NavWindow; w && it == regions.end(); w = w->ParentWindow)
      it = std::find(regions.begin(), regions.end(), w);
    if (!regions.empty()) {
      const int count = static_cast<int>(regions.size());
      const int current = it == regions.end() ? (direction == 1 ? -1 : 0) : static_cast<int>(it - regions.begin());
      auto* region = regions[(current + direction + count) % count];
      ImGui::FocusWindow(region);
      if (std::string_view(region->Name) == "##MainMenuBar") {
        GImGui->NavLayer = ImGuiNavLayer_Menu;
        ImGui::SetNavID(notice_menu_id_, ImGuiNavLayer_Menu, region->NavRootFocusScopeId, {});
      } else ImGui::NavInitWindow(region, true);
      ImGui::SetNavCursorVisible(true);
    }
  }
  if (chord(ImGuiMod_Ctrl | ImGuiKey_N)) invoke(C::NewScenario);
  if (chord(ImGuiMod_Ctrl | ImGuiKey_O)) invoke(C::OpenScenario);
  if (chord(ImGuiMod_Ctrl | ImGuiKey_S)) invoke(C::Save);
  if (chord(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S)) invoke(C::SaveAs);
}

}  // namespace sim::gui
