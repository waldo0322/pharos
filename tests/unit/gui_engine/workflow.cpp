// SPDX-License-Identifier: MIT
#include "gui/app/navigation_ui.hpp"
#include "unit/gui_engine/scene_accept.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

#include "imgui_internal.h"
#include "gui/display/draw/theme_style.hpp"
#include "gui/display/symbol_style.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/panels/compare/compare_session.hpp"

namespace {
struct Item {
  ImGuiID id;
  ImGuiWindow* window;
  ImRect bounds;
  std::string label;
  bool disabled;
};
std::vector<Item> items;
}

// These hooks are linked only into the development executable. Bounds come from
// the real widgets, including the column clip rectangle of each comparison side.
void ImGuiTestEngineHook_ItemAdd(ImGuiContext* g, ImGuiID id, const ImRect& rect, const ImGuiLastItemData* data) {
  auto* w = g->CurrentWindow;
  if (!data || !w || w->Hidden) return;
  ImRect bounds = rect;
  bounds.ClipWith(w->ClipRect);
  const char* label = "";
  // At larger text sizes the lower Setup tabs can start below the scroll viewport.
  // ItemAdd supplies their IDs even when clipping skips the visible-label hook.
  for (auto alias : {"##item", "##speed", "##gantt_plot", "##pages", "##run_views", "##run_region", "##report_pages", "##run_pages", "Pin record", "Unpin record", "Inspect B", "Run settings", "Recording", "Show run folder in Explorer", "Run files", "Open in Target outcomes"})
    if (id == w->GetID(alias)) label = alias;
  items.push_back({id, w, bounds, label, (data->ItemFlags & ImGuiItemFlags_Disabled) != 0});
}
void ImGuiTestEngineHook_ItemInfo(ImGuiContext*, ImGuiID id, const char* label, ImGuiItemStatusFlags) {
  auto it = std::find_if(items.rbegin(), items.rend(), [id](const Item& i) { return i.id == id; });
  if (it != items.rend() && label) it->label = label;
}
void ImGuiTestEngineHook_Log(ImGuiContext*, const char*, ...) {}
const char* ImGuiTestEngine_FindItemDebugLabel(ImGuiContext*, ImGuiID) { return nullptr; }

namespace gtest {
void collect_widgets() {
  items.clear();
  GImGui->TestEngineHookItems = true;
}
std::optional<std::array<float, 2>> widget_center(std::string_view label, unsigned occurrence, bool include_disabled) {
  for (const auto& item : items) {
    if (!(label.starts_with("###") ? item.label.ends_with(label) : item.label == label) || (item.disabled && !include_disabled) || item.bounds.IsInverted() || occurrence-- != 0) continue;
    const auto point = item.bounds.GetCenter();
    return std::array{point.x, point.y};
  }
  return {};
}
bool select_drawn_tab(std::string_view id) {
  const auto suffix = "###" + std::string(id);
  for (const auto& item : items) {
    if (!item.disabled && item.label.ends_with(suffix) && std::string_view(item.window->Name).find("/Compare/") != std::string_view::npos) {
      ImGui::ActivateItemByID(item.id);
      return true;
    }
  }
  return false;
}
namespace {
using namespace sim::gui;
using S = GuiState;
enum Step { Chooser, Overview, Editor, Start, Running, Pause, SelectJob, Pin, Projection, ResetMenu, ResetLayout, VerifyReset, Speed, Maximum, Resume, Summary,
            FocusTimeline, LeaveTimeline, ReturnTimeline, Count, Outcome, InspectFinal, InspectReturn, Trial, Dispatch, Dm, StartB, Compare, Explorer, Files, Back, ReturnB, Finish,
            FileMenu, OpenSaved, Reopened, Metrics, VerifyMetrics, FileForClose, CloseSaved, NewExample, RunSettings, Recording, VerifyRecording,
             ViewMenu, CheckView, HelpMenu, Shortcuts, CheckShortcuts, HelpAgain, About, CheckAbout, ClosedHelp, RecentFile, RecentMenu, RecentBaseline, VerifyRecent, ClearFile, ClearMenu, ClearList, VerifyCleared, End };
std::string utf8(const std::filesystem::path& p) {
  const auto bytes = p.u8string();
  return {bytes.begin(), bytes.end()};
}
// One line of the logged frame text, from `at` to its end, without the line break.
std::string line_at(const std::string& log, std::size_t at) {
  const auto end = log.find('\n', at);
  auto line = log.substr(at, end == log.npos ? end : end - at);
  if (!line.empty() && line.back() == '\r') line.pop_back();
  return line;
}
// The heading of a selected record: its text and the inspected time. A heading too long for its pane has the time on
// the line below, so the two parts are read apart and compared apart.
struct Heading {
  std::string body, time;
  bool operator==(const Heading&) const = default;
};
std::optional<Heading> heading_at(const std::string& log, std::size_t at) {
  constexpr std::string_view inline_time = " \xC2\xB7 inspected at ", own_line = "inspected at ";
  auto line = line_at(log, at);
  if (const auto cut = line.rfind(inline_time); cut != line.npos)
    return Heading{line.substr(0, cut), line.substr(cut + inline_time.size())};
  const auto next = log.find('\n', at);
  if (next == log.npos) return std::nullopt;
  const auto below = line_at(log, next + 1);
  if (!below.starts_with(own_line)) return std::nullopt;
  return Heading{std::move(line), below.substr(own_line.size())};
}

class Workflow final : public IGuiScript {
 public:
  Workflow(std::filesystem::path dir, bool keys, bool reopen)
      : dir_(std::move(dir)), keys_(keys), step_(reopen ? FileMenu : Chooser),
        trace_(dir_ / (reopen ? "reopen.log" : "workflow.log")) {
    if (reopen) std::getline(std::ifstream(dir_ / "baseline.txt"), baseline_);
  }
  void before_draw(ShellCore&) override {
    items.clear();
    GImGui->TestEngineHookItems = true;
    // The text log is needed only to verify an inspection and the recorded report.
    logging_ = step_ == SelectJob || step_ == InspectFinal || step_ == InspectReturn || step_ == Outcome || step_ == Reopened || step_ == Editor || step_ == Trial || step_ == VerifyRecording || step_ == CheckShortcuts || step_ == CheckAbout || step_ == Overview;
    if (logging_) ImGui::LogToBuffer(0);
  }
  void captured(const std::string&, const std::string& error) override { if (!error.empty()) failure_ = error; }
  std::optional<std::string> pick_results_folder() override { return baseline_; }
  bool done() const override { return step_ == End || !failure_.empty(); }
  int report(const ShellCore&, const ShellUi&, bool hidden, bool, const std::string&) override {
    if (!hidden || !failure_.empty()) {
      std::fprintf(stderr, "Workflow step %d: %s\n", int(step_), failure_.c_str());
      return 4;
    }
    return 0;
  }
  std::string after_draw(ShellCore& core, const ShellUi& ui, ImFont*) override;
 private:
  const Item* find(std::string_view label, unsigned occurrence = 0) {
    for (const auto& i : items) {
      if (!i.label.starts_with(label) || i.disabled) continue;
      if (!occurrence--) return &i;
    }
    return nullptr;
  }
  void key(ImGuiKey k) {
    if (ImGui::GetFrameCount() < 80 || ImGui::GetFrameCount() % 240 < 3)
      trace_ << "key " << ImGui::GetKeyName(k) << " from " << (GImGui->NavWindow ? GImGui->NavWindow->Name : "-")
             << " item " << GImGui->NavId << " layer " << GImGui->NavLayer << std::endl;
    ImGui::GetIO().AddKeyEvent(k, true);
    release_ = k;
    cooldown_ = 2;
  }
  void previous_control() {
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    shifted_ = true;
    key(ImGuiKey_Tab);
  }
  void click(ImVec2 point) {
    auto& io = ImGui::GetIO();
    io.AddMousePosEvent(point.x, point.y);
    io.AddMouseButtonEvent(0, true);
    mouse_down_ = true;
    cooldown_ = 3;
  }
  bool pointer_clear() {
    if (keys_ || (ImGui::GetIO().MousePos.x == 1 && ImGui::GetIO().MousePos.y == 1)) return true;
    ImGui::GetIO().AddMousePosEvent(1, 1);
    cooldown_ = 3;
    return false;
  }
  void next() {
    trace_ << int(step_) << " completed at frame " << ImGui::GetFrameCount() << std::endl;
    step_ = static_cast<Step>(step_ + 1);
    entered_ = std::chrono::steady_clock::now();
    cooldown_ = 3;
  }
  bool activate(const Item* item) {
    if (!item) return false;
    if (keys_) {
      if (keyboard_region(GImGui->NavWindow) != keyboard_region(item->window)) {
        key(ImGuiKey_F6);
        return false;
      }
      auto* focus = GImGui->NavWindow;
      if (focus && (focus->Flags & ImGuiWindowFlags_ChildWindow) && !(focus->Flags & ImGuiWindowFlags_Popup) &&
          focus != item->window && !ImGui::IsWindowChildOf(item->window, focus, false, false)) {
        key(ImGuiKey_Escape);
        return false;
      }
      for (auto* child = item->window; child->Flags & ImGuiWindowFlags_ChildWindow; child = child->ParentWindow) {
        if (GImGui->NavWindow == child->ParentWindow && GImGui->NavId == child->ChildId) {
          key(ImGuiKey_Enter);
          return false;
        }
      }
      if (GImGui->NavId != item->id) {
        const bool menu = item->window->Flags & ImGuiWindowFlags_Popup;
        if (!GImGui->NavIdIsAlive || menu) key(ImGuiKey_DownArrow);
        else key(ImGuiKey_Tab);
        return false;
      }
      key(ImGuiKey_Enter);
    } else {
      if (item->bounds.IsInverted()) {
        const auto clip = item->window->InnerClipRect;
        const float wheel = item->bounds.Min.y >= clip.Max.y ? -1.f : item->bounds.Max.y <= clip.Min.y ? 1.f : 0.f;
        if (wheel && item->window->ScrollMax.y > 0) {
          // Scroll the pane at its margin. Plots in the centre consume the wheel for zoom.
          const ImVec2 point{clip.Min.x + 2.f, clip.GetCenter().y};
          ImGui::GetIO().AddMousePosEvent(point.x, point.y);
          ImGui::GetIO().AddMouseWheelEvent(0, wheel);
          cooldown_ = 2;
        }
        return false;
      }
      const auto point = item->bounds.GetCenter();
      const auto pointer = ImGui::GetIO().MousePos;
      if (std::abs(pointer.x - point.x) > 1 || std::abs(pointer.y - point.y) > 1 || GImGui->HoveredId != item->id) {
        ImGui::GetIO().AddMousePosEvent(point.x, point.y);
        return false;
      }
      click(point);
    }
    return true;
  }
  void press(std::string_view name, unsigned occurrence = 0) { if (activate(find(name, occurrence))) next(); }
  std::string shot(const char* name) const { return utf8(dir_ / (std::string(name) + ".png")); }
  std::filesystem::path dir_;
  bool explorer_checked_ = false, files_captured_ = false, run_information_opened_ = false;
  bool keys_, logging_ = false, mouse_down_ = false, shifted_ = false;
  Step step_;
  std::ofstream trace_;
  std::string failure_, baseline_, outcome_line_;
  Heading job_;
  Selection held_selection_;
  ImGuiKey release_ = ImGuiKey_None;
  int cooldown_ = 5, scan_ = 0;
  std::int64_t progress_us_ = -1;
  std::chrono::steady_clock::time_point entered_ = std::chrono::steady_clock::now();
};

std::string Workflow::after_draw(ShellCore& c, const ShellUi& ui, ImFont*) {
  // Tab headers are submitted as IDs without a label hook in this ImGui version.
  auto& g = *GImGui;
  for (int i = 0; i < g.TabBars.GetMapSize(); ++i) {
    auto* bar = g.TabBars.TryGetMapData(i);
    if (!bar || !bar->Window || bar->CurrFrameVisible != g.FrameCount) continue;
    for (auto& tab : bar->Tabs) {
      if (tab.Window) continue;
      for (auto& item : items) if (item.id == tab.ID) item.label = ImGui::TabBarGetTabName(bar, &tab);
    }
  }
  std::string log;
  if (logging_) { log = GImGui->LogBuffer.c_str(); ImGui::LogFinish(); }
  if (step_ == Files && !c.candidate_folder().empty() &&
      ui.report().scene_text.find("Explorer folder   " + c.candidate_folder()) != std::string::npos) {
    explorer_checked_ = true;
    std::ofstream(dir_ / "explorer-path.txt") << c.candidate_folder();
  }
  if (release_ != ImGuiKey_None) {
    ImGui::GetIO().AddKeyEvent(release_, false);
    if (shifted_) { ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false); shifted_ = false; }
    release_ = ImGuiKey_None;
  }
  if (mouse_down_) { ImGui::GetIO().AddMouseButtonEvent(0, false); mouse_down_ = false; }
  if ((step_ == Summary || step_ == Compare || step_ == Outcome) && c.state() == S::RUNNING &&
      c.view().head && c.view().head->t_us > progress_us_) {
    progress_us_ = c.view().head->t_us;
    entered_ = std::chrono::steady_clock::now();
  } else if (c.state() != S::RUNNING) progress_us_ = -1;
  if (std::chrono::steady_clock::now() - entered_ > std::chrono::seconds(35)) {
    failure_ = "timed out waiting for the rendered control or its destination";
    trace_ << "state " << to_token(c.state()) << " focus " << (GImGui->NavWindow ? GImGui->NavWindow->Name : "none")
           << " id " << GImGui->NavId << "\nheld " << job_.body << " | " << job_.time << " | " << outcome_line_ << '\n' << log << '\n';
    for (auto& i : items) if (!i.label.empty()) trace_ << i.id << ' ' << i.label << " in " << i.window->Name << " at " << i.bounds.Min.x << ',' << i.bounds.Min.y << '\n';
    return shot("failed");
  }
  if (cooldown_ > 0) { --cooldown_; return {}; }
  const auto st = c.state();
  switch (step_) {
    case Chooser:
      if (auto* example = find("100 targets sharing one antenna"); example && activate(example)) {
        next(); return shot("setup_chooser");
      }
      break;
    case Overview:
      if (st == S::READY && !find("Scheduling policy") && GImGui->OpenPopupStack.empty()) {
        activate(find("##pages"));
        break;
      }
      if (st == S::READY) {
        std::istringstream rendered(log);
        std::string words, word;
        while (rendered >> word) { words += word; words += ' '; }
        if (words.find("300 search jobs (one dwell each) per 0.9996 s search frame") != words.npos &&
            words.find("30.01 % of beam time") != words.npos && activate(find("Scheduling policy"))) {
          next(); return shot("setup_overview");
        }
      }
      break;
    case Editor:
      if (log.find("Job dispatch (L2)") != log.npos && find("Start run")) { next(); return shot("setup_editor"); }
      if (log.find("Scheduling policy") != log.npos && activate(find("###expand")))
        cooldown_ = 4;
      break;
    case Start:
    case StartB:
      if (st == S::READY && !c.validating() && (step_ == Start || c.policy_changed())) {
        if (keys_) { key(ImGuiKey_F5); next(); } else press(step_ == Start ? "Start run" : "Start run B");
      }
      break;
    case Running:
      if (st == S::RUNNING && !find("##gantt_plot") && find("##run_region")) {
        if (auto* all = find("All regions")) activate(all);
        else if (GImGui->OpenPopupStack.empty()) activate(find("##run_region"));
        break;
      }
      if (st == S::RUNNING && c.view().t_disp_us >= 2000000 && find("Pause") && pointer_clear()) {
        next(); return shot("run_running");
      }
      break;
    case Pause:
      if (keys_) { key(ImGuiKey_Pause); next(); } else press("Pause");
      break;
    case SelectJob: {
      if (st != S::PAUSED || !find("Resume")) break;
      const auto heading = log.find("\nJob ");
      if (const auto job = heading == log.npos ? std::nullopt : heading_at(log, heading + 1); find("Pin record") && job) {
        if (!ui.screen_open(ScreenId::PPI) || !ui.screen_open(ScreenId::GANTT)) break;
        job_ = *job;
        held_selection_ = c.display().selection;
        if (!pointer_clear()) break;
        trace_ << "selected " << job_.body << " | " << job_.time << std::endl;
        next(); return shot("run_paused_job");
      }
      auto* plot = find("##gantt_plot");
      if (!plot) break;
      if (keys_) {
        if (GImGui->NavWindow && GImGui->NavWindow->RootWindow == plot->window->RootWindow) key(ImGuiKey_RightBracket);
        else key(ImGuiKey_F6);
      } else if (!plot->bounds.IsInverted()) {
        const auto box = plot->bounds;
        // Click inside a painted search job. The first lane contains completed search
        // observations across a range of times even when bar width is only one pixel.
        const auto& vertices = plot->window->DrawList->VtxBuffer;
        const auto tint = ImGui::ColorConvertFloat4ToU32(display::im_color4(display::timeline_style(display::TimelineMark::SEARCH).color));
        std::vector<ImVec2> bars;
        for (int i = 0; i + 2 < vertices.Size; ++i) {
          const auto& a = vertices[i];
          const auto& b = vertices[i + 2];
          if (a.col != tint || b.col != tint || b.pos.x <= a.pos.x || b.pos.y <= a.pos.y) continue;
          const ImVec2 center{(a.pos.x + b.pos.x) / 2, (a.pos.y + b.pos.y) / 2};
          if (box.Contains(center)) bars.push_back(center);
        }
        if (!bars.empty()) click(bars[scan_++ % bars.size()]);
      }
      break;
    }
    case Pin: press("Pin record"); break;
    case Projection:
      if (find("Bearing-elevation (C-scope)")) press("Bearing-elevation (C-scope)");
      else if (GImGui->OpenPopupStack.empty()) activate(find("##run_views"));
      break;
    case ResetLayout: press("Reset workspace layout"); break;
    case VerifyReset:
      if (ui.screen_open(ScreenId::C_SCOPE) && find("Unpin record") &&
          c.display().selection.tracks == held_selection_.tracks && c.display().selection.targets == held_selection_.targets) {
        next(); return shot("layout_reset_keeps_selection");
      }
      break;
    case Speed:
      if (keys_) { key(ImGuiKey_0); next(); } else press("##speed");
      break;
    case Maximum:
      if (keys_) { if (c.display().speed_pm == 0) next(); }
      else if (auto* maximum = find("Maximum"); maximum && !maximum->bounds.IsInverted()) press("Maximum");
      else if (!GImGui->OpenPopupStack.empty()) {
        if (auto* popup = GImGui->OpenPopupStack.back().Window) {
          auto p = popup->InnerRect.GetCenter();
          ImGui::GetIO().AddMousePosEvent(p.x, p.y);
          ImGui::GetIO().AddMouseWheelEvent(0, -3);
          cooldown_ = 3;
        }
      }
      break;
    case Resume:
      if (keys_) { key(ImGuiKey_Pause); next(); } else press("Resume");
      break;
    case Summary:
      if (st == S::FINISHED && ui.screen_open(ScreenId::RESULTS) && find("Run files") && pointer_clear()) {
        baseline_ = c.view().run_folder;
        std::ofstream(dir_ / "baseline.txt") << baseline_;
        next(); return shot("results_summary");
      }
      break;
    case FocusTimeline: case LeaveTimeline: case ReturnTimeline: {
      if (!keys_) { next(); break; }
      const auto* w = GImGui->NavWindow;
      const bool focused = w && std::string_view(w->Name).find("/##retained_timeline_") != std::string_view::npos;
      if (step_ == LeaveTimeline && focused) {
        ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
        shifted_ = true;
        key(ImGuiKey_F6);
      } else if ((step_ == LeaveTimeline) != focused) {
        next();
      } else key(ImGuiKey_F6);
      break;
    }
    case Count: press("Open in Target outcomes"); break;
    case Outcome: {
      const auto row = std::find_if(items.begin(), items.end(), [this](const Item& i) {
        return i.label.ends_with("###row") && !i.disabled &&
            (keys_ ? i.id == GImGui->NavId : i.bounds.GetWidth() > 0 && i.bounds.GetHeight() > 0);
      });
      if (row != items.end()) {
        if (activate(&*row)) next();
      } else if (keys_) {
        auto first = std::find_if(items.begin(), items.end(), [](const Item& i) { return i.label.ends_with("###row") && !i.disabled; });
        if (first != items.end() && activate(&*first)) next();
      } else {
        for (auto* w : GImGui->Windows) {
          if (!w->Active || w->Hidden || std::string_view(w->Name).find("/##report_page_") == std::string_view::npos ||
              w->Scroll.y <= 0 || w->InnerClipRect.IsInverted()) continue;
          auto point = w->InnerClipRect.GetCenter();
          ImGui::GetIO().AddMousePosEvent(point.x, point.y);
          ImGui::GetIO().AddMouseWheelEvent(0, 3);
          cooldown_ = 3;
          break;
        }
      }
      break;
    }
    case InspectFinal: {
      const auto start = log.find("\nTarget ",log.find("Target outcomes"));
      if (start == log.npos) break;
      outcome_line_ = line_at(log, start + 1);
      press("Inspect final view");
      break;
    }
    case InspectReturn: {
      // A narrow pane puts the pinned heading on the line of the link before it.
      constexpr std::string_view prefix = "Pinned ";
      bool pinned = false;
      for (auto at = log.find(prefix); at != log.npos && !pinned; at = log.find(prefix, at + 1))
        pinned = heading_at(log, at + prefix.size()) == job_;
      if (ui.screen_open(ScreenId::C_SCOPE) && find("Unpin record") && pinned &&
          c.display().selection.tracks == held_selection_.tracks &&
          c.display().selection.targets == held_selection_.targets && activate(find("Back to results"))) {
        next(); return shot("retained_c_scope");
      }
      break;
    }
    case Trial:
      if (!outcome_line_.empty() && log.find(outcome_line_) != log.npos) press("Run again with another policy...");
      break;
    case Dispatch: if (st == S::READY) press("##item", 1); break;
    case Dm: press("Non-preemptive DM"); break;
    case Compare: {
      const auto* pair = c.view().compare;
      if (st != S::COMPARE || !pair || !pair->report() || !find("At a glance") || !find("All metrics") || !pointer_clear()) break;
      if (pair->report()->summary.empty() || pair->report()->runs[0].folder_path != baseline_ ||
          !pair->report()->verdict.policy_only) failure_ = "incorrect comparison pair or metrics";
      else { next(); return shot("compare_metric_differences"); }
      break;
    }
    case Explorer:
      if (find("Show run folder in Explorer", 1)) {
        press("Show run folder in Explorer", 1);
      } else if (!run_information_opened_) {
        if (activate(find("Run information"))) {
          run_information_opened_ = true;
          cooldown_ = 4;
        }
      } else if (keys_) {
        key(ImGuiKey_Tab);
      } else {
        for (auto* window : GImGui->Windows) {
          if (!window->Active || window->Hidden || std::string_view(window->Name).find("##scrolling_pair_information") == std::string_view::npos) continue;
          const auto point = window->InnerClipRect.GetCenter();
          ImGui::GetIO().AddMousePosEvent(point.x, point.y);
          ImGui::GetIO().AddMouseWheelEvent(0, -3);
          cooldown_ = 3;
          break;
        }
      }
      break;
    case Files:
      if (explorer_checked_) {
        const auto* inspect = find("Inspect B");
        const bool menu = inspect && !GImGui->OpenPopupStack.empty();
        auto* action = inspect && !menu ? inspect : find("Run files", inspect ? 0 : 1);
        if (keys_ && !menu && (!action || (GImGui->NavWindow == action->window && GImGui->NavId != action->id))) {
          previous_control();
        } else if (activate(action) && action != inspect) next();
      }
      break;
    case Back:
      if (ui.report().evidence == Evidence::Candidate && ui.screen_open(ScreenId::MANIFEST) &&
          ui.report().source_folder == c.candidate_folder()) {
        if (!files_captured_) {
          if (!pointer_clear()) break;
          files_captured_ = true;
          return shot("results_files");
        }
        press("Back to comparison");
      }
      break;
    case ReturnB: press("Back to Candidate B results"); break;
    case Finish:
      if (st == S::FINISHED && ui.workspace() == Workspace::Results && ui.report().source_folder != baseline_) step_ = End;
      break;
    case FileForClose:
      if (find("Close saved results")) next();
      break;
    case FileMenu:
      if (baseline_.empty() || std::find(c.session_file().recent_results.begin(), c.session_file().recent_results.end(),
                                        baseline_) == c.session_file().recent_results.end()) {
        failure_ = "baseline missing from restarted session"; break;
      }
      if (keys_ && (!GImGui->NavWindow || std::string_view(GImGui->NavWindow->Name) != "##MainMenuBar")) {
        key(ImGuiKey_F10);
      } else press("File");
      break;
    case OpenSaved:
      if (auto* open = find("Open saved results"); activate(open)) { next(); return shot("file_menu"); }
      break;
    case Reopened:
      if (ui.report().evidence == Evidence::Saved && ui.report().source_folder == baseline_ &&
          (log.find("Tracking failed for") != log.npos || log.find("No scored tracking failure among") != log.npos)) next();
      break;
    case Metrics:
      if (find("Metrics")) press("Metrics");
      else if (GImGui->OpenPopupStack.empty()) activate(find("##report_pages"));
      break;
    case VerifyMetrics:
      if (find("##summary_filter") && ui.report().source_folder == baseline_) next();
      break;
    case CloseSaved: press("Close saved results"); break;
    case NewExample: press("100 targets sharing one antenna"); break;
    case RunSettings:
      if (st == S::READY) {
        if (find("Run settings")) press("Run settings");
        else if (find("Experiment settings")) press("Experiment settings");
        else if (GImGui->OpenPopupStack.empty()) activate(find("##pages"));
      }
      break;
    case Recording: press("Recording"); break;
    case VerifyRecording:
      if (log.find("Output files") != log.npos && log.find("L1 · results, tracks and events; no replay") != log.npos) next();
      break;
    case ResetMenu: case ViewMenu: case HelpMenu: case HelpAgain: {
      const char* name = (step_ == ViewMenu || step_ == ResetMenu) ? "View" : "Help";
      auto* menu = find(name);
      if (!menu) break;
      if (keys_ && GImGui->NavWindow != menu->window) key(ImGuiKey_F10);
      else if (keys_ && GImGui->NavId != menu->id) key(ImGuiKey_RightArrow);
      else if (activate(menu)) next();
      break;
    }
    case CheckView:
      if (find("Text size") && !find("Workspaces") && !GImGui->OpenPopupStack.empty()) {
        if (keys_) key(ImGuiKey_Escape);
        else click({1, 1});
        next(); return shot("view_menu");
      }
      break;
    case Shortcuts: press("Keyboard shortcuts"); break;
    case About: press("About"); break;
    case CheckShortcuts: case CheckAbout: {
      auto* win = ImGui::FindWindowByName(step_ == CheckShortcuts ? "Keyboard shortcuts" : "About PHAROS");
      if (!win || !win->Active || win->Hidden) break;
      const auto capture = shot(step_ == CheckShortcuts ? "keyboard_shortcuts" : "about_pharos");
      if (keys_) { key(ImGuiKey_Escape); next(); return capture; }
      else for (const auto& item : items) if (item.window == win && item.label == "Close") {
        if (activate(&item)) { next(); return capture; }
        break;
      }
      break;
    }
    case ClosedHelp:
      if (auto* about = ImGui::FindWindowByName("About PHAROS"); about && !about->Active) {
        if (keys_) step_ = End; else next();
      }
      break;
    case RecentFile: case ClearFile: press("File"); break;
    case RecentMenu: case ClearMenu:
      if (find("Clear recent results")) next();
      else if (auto* menu = find("Recent results")) {
        const auto center = menu->bounds.GetCenter();
        ImGui::GetIO().AddMousePosEvent(center.x, center.y);
      }
      break;
    case RecentBaseline:
      for (const auto& item : items) if (item.label.find("Static+EDF") != std::string::npos &&
          (item.window->Flags & ImGuiWindowFlags_Popup) && activate(&item)) { next(); break; }
      break;
    case VerifyRecent:
      if (ui.report().evidence == Evidence::Saved && ui.report().source_folder == baseline_) {
        next(); return shot("recent_reopened");
      }
      break;
    case ClearList: press("Clear recent results"); break;
    case VerifyCleared:
      if (c.session_file().recent_results.empty() && ui.report().source_folder == baseline_) {
        next(); return shot("recent_cleared");
      }
      break;
    case End: break;
  }
  return {};
}
}

std::unique_ptr<sim::gui::IGuiScript> workflow(const std::filesystem::path& dir, bool keys, bool reopen) {
  return std::make_unique<Workflow>(dir, keys, reopen);
}
}  // namespace gtest
