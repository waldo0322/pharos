// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/app/file_dialogs.hpp"
#include "core/utf8_path.hpp"
#include "gui/editor/output_path.hpp"
#include "imgui.h"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <thread>
#include <mutex>
#include <vector>
#include <imgui_internal.h>
#define NOMINMAX
#include <windows.h>

#ifdef PHAROS_COMPARE_PANEL
#include "gui/panels/compare/compare_panel.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/panels/compare/compare_text.hpp"
#include "gui/panels/compare/compare_service.hpp"
#include <shellapi.h>
#include <shlobj.h>
#endif

namespace sim::gui {
namespace {
class PairChooser final : public Panel {
 public:
  PairChooser(HWND__* owner, ShellCore& core, bool scripted) : owner_(owner), core_(core), scripted_(scripted) {}

  struct Slot {
    std::string path, error, label, saved, scenario;
    std::optional<std::string> seed;
    std::int64_t run = -1;
    bool edited = false, editing = false;
  };

  Restore bookmark() override { return remember(slots_, failure_, fixed_baseline_, replacing); }
  bool replacing = false;
  std::string current_b;
  std::function<void()> cancel;
  std::function<void(const std::string&, const std::string&)> replaced;

  void begin(std::string baseline) {
    replacing = false;
    current_b.clear();
    stop_listing();
    slots_ = {};
    failure_.clear();
    focus_folder_ = -1;
    awaiting_pair_ = false;
    fixed_baseline_ = !baseline.empty();
    if (fixed_baseline_) validate(0, std::move(baseline));
  }

  std::function<std::optional<std::string>()> scripted_picker;
  std::function<std::string(const std::string&)> recent_label;

  void draw(PanelContext& ctx) override {
    if (awaiting_pair_) {
      awaiting_pair_ = false;
      auto refusal = core_.comparison_refusal();
      core_.dismiss_comparison_refusal();
      if (refusal.empty() && core_.choosing_policy()) refusal = core_.trial_issue();
      if (!refusal.empty()) {
        // A folder can move or change between validation and the Open command.
        for (int i = 0; i < 2; ++i) validate(i, slots_[i].path);
        if (slots_[0].error.empty() && slots_[1].error.empty()) failure_ = std::move(refusal);
      }
    }
    ImGui::TextUnformatted("Candidate B must have Baseline A's scenario, seed and run number.");
    if (ImGui::BeginTable("##folders", 2, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_BordersInnerV)) {
      for (int i = 0; i < 2; ++i) {
        ImGui::TableNextColumn();
        ImGui::PushID(i);
        ImGui::SeparatorText(!i && replacing && fixed_baseline_ ? "Baseline A (kept)" : role(i));
        if (i && replacing && fixed_baseline_) ui::identity_line("Current B · " + current_b);
        auto& slot = slots_[i];
        if (i || !fixed_baseline_) {
          ui::label_control("Run folder");
          if (slot.seed && !slot.editing && focus_folder_ != i) {
            auto preview = slot.path;
            const auto available = ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().FramePadding.x;
            if (ImGui::CalcTextSize(preview.c_str()).x > available) {
              const auto first = preview.find('\\');
              if (first != preview.npos) {
                auto cut = first;
                do {
                  cut = slot.path.find('\\', cut + 1);
                  if (cut != preview.npos) preview = slot.path.substr(0, first + 1) + "…" + slot.path.substr(cut);
                } while (cut != preview.npos && ImGui::CalcTextSize(preview.c_str()).x > available);
              }
            }
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##edit_path", preview.data(), preview.size() + 1, ImGuiInputTextFlags_ReadOnly);
            if (ImGui::IsItemActivated()) {
              slot.editing = true;
              focus_folder_ = i;
            }
            ui::hover_reason(slot.path.c_str());
          } else {
            ImGui::SetNextItemWidth(-1);
            if (focus_folder_ == i) {
              ImGui::SetKeyboardFocusHere();
              focus_folder_ = -1;
            }
            if (ImGui::InputTextWithHint("##folder", "Completed run folder", slot.path.data(), slot.path.capacity() + 1,
                                         ImGuiInputTextFlags_CallbackResize, resize_path, &slot.path)) {
              slot.seed.reset();
              slot.label.clear();
              slot.error.clear();
              slot.edited = true;
              failure_.clear();
            }
            hover(slot.path.empty() ? "Type the full path of a completed run." : slot.path.c_str());
            if (ImGui::IsItemDeactivated()) {
              if (slot.edited) validate(i, slot.path);
              else slot.editing = false;
            }
          }
          if (!slot.error.empty()) ui::warning_text(slot.error.c_str());
          if (slot.error.empty()) ui::status_slot("");
          const bool list_candidates = i == 1 && fixed_baseline_;
          if (list_candidates) completed_runs();
          if (ImGui::Button(i ? "Choose candidate folder..." : "Choose baseline folder...")) browse(i);
          hover("Choose the completed run folder for this side.");
          beside("Paste path");
          if (ImGui::Button("Paste path")) {
            const auto* clip = ImGui::GetClipboardText();
            validate(i, clip ? clip : "");
          }
          hover("Paste a run folder path from the clipboard and check it.");
          const auto& recent = core_.session_file().recent_results;
          if (!recent.empty()) {
            beside("Recent results");
            if (ImGui::Button("Recent results")) ImGui::OpenPopup("##recents");
            hover("Choose a previously opened results folder for this side.");
            if (ImGui::BeginPopup("##recents")) {
              for (const auto& path : recent) {
                ImGui::PushID(path.c_str());
                if (ImGui::Selectable(recent_label(path).c_str())) validate(i, path);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) || ImGui::IsItemFocused()) {
                  const auto viewport = ImGui::GetWindowViewport();
                  const float max_width = viewport->WorkSize.x * .45f;
                  const auto edge = ImGui::GetWindowPos();
                  const auto right = edge.x + ImGui::GetWindowWidth();
                  const float x = right + max_width <= viewport->WorkPos.x + viewport->WorkSize.x ? right :
                      std::max(viewport->WorkPos.x, edge.x - max_width);
                  ImGui::SetNextWindowPos({x, ImGui::GetItemRectMin().y});
                  ImGui::SetNextWindowSize({max_width, 0});
                  if (ImGui::BeginTooltip()) { ui::path_text(path); ImGui::EndTooltip(); }
                }
                ImGui::PopID();
              }
              ImGui::EndPopup();
            }
          }
        } else
          ui::path_text(slot.path);
        if (!slot.label.empty()) {
          ui::saved_identity(slot.label, slot.saved, slot.path);
          if (slot.label.find("Duration unavailable") != std::string::npos) hover("This run did not record its duration.");
        }
        if (fixed_baseline_ && !i && !slot.error.empty()) ui::warning_text(slot.error.c_str());
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    const auto& a = slots_[0];
    const auto& b = slots_[1];
    std::string reason;
    const int repair = a.seed ? 1 : 0;
    if (!a.seed || !b.seed) {
      reason = std::string(role(repair)) + " needs a completed run folder.";
    } else if (a.scenario != b.scenario || a.seed != b.seed || a.run != b.run) {
      std::vector<std::string> parts;
      std::string left, right;
      const bool multiple = (a.scenario != b.scenario) + (a.seed != b.seed) + (a.run != b.run) > 1;
      const auto add = [&](const char* field, const char* label, const std::string& av, const std::string& bv) {
        if (av == bv) return;
        std::string prefix = parts.empty() ? "" : " · ";
        if (multiple) prefix += label;
        left += prefix + av;
        right += prefix + bv;
        parts.emplace_back(field);
      };
      add("scenario", "", a.scenario, b.scenario);
      add("seed", "Seed ", *a.seed, *b.seed);
      add("run number", "Run number ", std::to_string(a.run), std::to_string(b.run));
      std::string fields = parts.front();
      for (std::size_t i = 1; i < parts.size(); ++i) fields += (i + 1 == parts.size() ? " and " : ", ") + parts[i];
      reason = ctx.str.fmt("compare.refuse.identity", {{"fields", fields}, {"a", left}, {"b", right}});
    }
    std::error_code ec;
    const bool same = a.seed && b.seed && std::filesystem::equivalent(core::path_from_utf8(a.path), core::path_from_utf8(b.path), ec);
    ImGui::Separator();
    ImGui::BeginDisabled(!reason.empty());
    if (ui::primary_action("Open comparison")) {
      UserEventArgs args;
      args.path = a.path;
      args.path2 = b.path;
      bool ready = true;
#ifdef PHAROS_COMPARE_PANEL
      if (replacing) {
        auto* service = dynamic_cast<compare::CompareService*>(&core_.replay_service());
        failure_ = service ? service->stage_replacement(args.path, args.path2, fixed_baseline_) : "Comparison service unavailable.";
        ready = failure_.empty();
        if (ready) {
          // Both transitions run at frame end. OPEN_PAIR adopts the already verified session.
          core_.raise(GuiEvent::CLOSE, {});
          replacing = false;
          if (replaced) replaced(a.path, b.path);
        }
      }
#endif
      if (ready) {
        stop_listing();
        core_.raise(GuiEvent::OPEN_PAIR, args);
        awaiting_pair_ = true;
      }
    }
    ImGui::EndDisabled();
    hover(reason.empty() ? "Verify both folders and compare the two runs." : reason.c_str());
    ImGui::SameLine();
    if (ui::ordinary_action("Cancel")) {
      stop_listing();
      if (replacing) replacing = false;
      else if (cancel) cancel();
    }
    hover("Return to the view that opened this chooser.");
    if (!reason.empty()) {
      const char* label = repair ? "Choose candidate folder..." : fixed_baseline_ ? "Recheck Baseline A" : "Choose baseline folder...";
      ImGui::AlignTextToFramePadding();
      if (a.seed && b.seed) ui::warning_text(reason.c_str());
      else ImGui::TextUnformatted(reason.c_str());
      ui::same_line_if_fits(label);
      ImGui::PushID("repair");
      if (ui::link(label)) {
        if (fixed_baseline_ && repair == 0) validate(0, slots_[0].path);
        else browse(repair);
      }
      hover(reason.c_str());
      ImGui::PopID();
    } else if (!failure_.empty()) ui::warning_text(failure_.c_str());
    else if (same) ImGui::TextUnformatted("Same folder on both sides. Recorded values are identical.");
    else ui::status_slot(failure_);
  }

 private:
  struct Completed { std::string path, label, saved, details; bool matching; };
  std::mutex list_mutex_;
  std::vector<Completed> completed_;
  std::string list_root_;
  bool listing_ = false;
  bool listing_failed_ = false;
  std::jthread scanner_;

  void stop_listing() {
    if (scanner_.joinable()) {
      scanner_.request_stop();
      scanner_.join();
    }
    completed_.clear();
    listing_ = false;
    listing_failed_ = false;
    list_root_.clear();
  }

  void completed_runs() {
#ifdef PHAROS_COMPARE_PANEL
    const auto root = editor::full_output_path(core_.view().out_root);
    if (root != list_root_ || !scanner_.joinable()) {
      stop_listing();
      list_root_ = root;
      listing_ = true;
      scanner_ = std::jthread([this, root, baseline = slots_[0]](std::stop_token stop) {
        std::vector<Completed> found;
        bool failed = false;
        try {
          namespace fs = std::filesystem;
          std::error_code ec;
          const auto schema = replay::embedded_manifest_schema();
          const auto directory = core::path_from_utf8(root.empty() ? "out" : root);
          for (fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec), end;
               schema && !stop.stop_requested() && !ec && it != end; it.increment(ec)) {
            if (it.depth() == 0 && (it->path().filename() == "_deps" || it->path().filename() == "build"))
              it.disable_recursion_pending();
            if (it.depth() >= 3) it.disable_recursion_pending();
            if ((it.depth() != 2 && it.depth() != 3) || it->path().filename() != "DONE") continue;
            const auto folder = it->path().parent_path();
            std::error_code same_error;
            if (fs::equivalent(folder, core::path_from_utf8(baseline.path), same_error)) continue;
            replay::RunFolder run;
            std::string digest;
            if (!compare::read_compare_manifest(folder, *schema, run, digest).ok() || run.done_status != "OK") continue;
            const auto h = compare::run_head(run);
            const auto label = h.scenario_id + " · " + h.policy_name + " · Seed " + h.master_seed +
                               " · Run number " + std::to_string(h.run_index) + " · " + h.saved;
            Completed entry{h.folder_path, label, h.saved, h.identity + "\n" + h.folder_path,
                            h.scenario_id == baseline.scenario && baseline.seed == h.master_seed && baseline.run == h.run_index};
            found.push_back(std::move(entry));
          }
          std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
            if (a.matching != b.matching) return a.matching;
            if (a.saved != b.saved) return a.saved > b.saved;
            return a.path < b.path;
          });
        } catch (...) {
          failed = true;
        }
        std::lock_guard lock(list_mutex_);
        listing_failed_ = failed;
        if (!failed) completed_ = std::move(found);
        listing_ = false;
      });
    }
    std::vector<Completed> entries;
    bool searching, failed;
    {
      std::lock_guard lock(list_mutex_);
      entries = completed_;
      searching = listing_;
      failed = listing_failed_;
    }
    ImGui::TextUnformatted("Completed runs in the output destination");
    if (failed) {
      ui::warning_text("Could not list completed runs in the output folder.");
      if (ui::link("Try again")) stop_listing();
      return;
    }
    if (entries.empty()) {
      if (searching) ImGui::TextUnformatted("Looking for completed runs…");
      else {
        const auto directory = core::path_from_utf8(root);
        const auto parent = directory.parent_path();
        const auto abbreviated = (parent == directory.root_path() || parent == directory ? directory :
            directory.root_path() / core::path_from_utf8("…") / parent.filename() / directory.filename()).u8string();
        const std::string display(abbreviated.begin(), abbreviated.end());
        ImGui::TextWrapped("No completed run %s was found under output folder %s. Choose a candidate folder%s.",
                           current_b.empty() ? "other than Baseline A" : "to replace the current B", display.c_str(),
                           core_.session_file().recent_results.empty() ? "" : " or use Recent results");
        hover(root.c_str());
        if (slots_[0].seed && !slots_[0].scenario.empty()) ImGui::TextWrapped("Runs matching %s, Seed %s and Run number %lld are listed first.",
            slots_[0].scenario.c_str(), slots_[0].seed->c_str(), static_cast<long long>(slots_[0].run));
      }
      return;
    }
    if (ImGui::BeginListBox("##completed", {-1, ui::row_height() * std::min<std::size_t>(entries.size(), 6) +
                                                   2 * ImGui::GetStyle().FramePadding.y})) {
      for (const auto& entry : entries) {
        ImGui::PushID(entry.path.c_str());
        if (ImGui::Selectable(entry.label.c_str(), entry.path == slots_[1].path))
          validate(1, entry.path);
        hover(entry.details.c_str());
        ImGui::PopID();
      }
      ImGui::EndListBox();
    }
#endif
  }

  static const char* role(int i) { return i ? "Candidate B" : "Baseline A"; }
  static int resize_path(ImGuiInputTextCallbackData* event) {
    auto& path = *static_cast<std::string*>(event->UserData);
    path.resize(event->BufTextLen);
    event->Buf = path.data();
    return 0;
  }
  static void hover(const char* help) {
    const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled);
    const bool keyboard = ImGui::IsItemFocused() && GImGui->NavCursorVisible && GImGui->NavInputSource == ImGuiInputSource_Keyboard;
    if (!hovered && !keyboard) return;
    if (keyboard && !hovered) {
      const auto anchor = ImGui::GetItemRectMin();
      const auto* vp = ImGui::GetWindowViewport();
      const auto pad = ImGui::GetStyle().WindowPadding;
      const auto size = ImGui::CalcTextSize(help);
      const float right = vp->WorkPos.x + vp->WorkSize.x - size.x - 2 * pad.x;
      const float below = ImGui::GetItemRectMax().y + ImGui::GetStyle().ItemSpacing.y;
      const float y = below + size.y + 2 * pad.y <= vp->WorkPos.y + vp->WorkSize.y ? below : anchor.y - size.y - 2 * pad.y;
      ImGui::SetNextWindowPos({std::clamp(anchor.x, vp->WorkPos.x, std::max(vp->WorkPos.x, right)), std::max(vp->WorkPos.y, y)});
    }
    ui::hover_reason(help);
  }
  static void beside(const char* label) {
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize(label).x +
            2 * ImGui::GetStyle().FramePadding.x <
        ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
      ImGui::SameLine();
  }
  void browse(int i) {
    auto path = scripted_ ? (scripted_picker ? scripted_picker() : std::nullopt)
                          : pick_shell_path(owner_, core_, i ? ShellPicker::Candidate : ShellPicker::Baseline);
    if (path) validate(i, std::move(*path));
  }
  void validate(int i, std::string path) {
    auto& slot = slots_[i];
    slot = {};
    failure_.clear();
    const auto first = path.find_first_not_of(" \t\r\n");
    if (first != path.npos) slot.path = path.substr(first, path.find_last_not_of(" \t\r\n") - first + 1);
    if (slot.path.size() >= 2 && slot.path.front() == '"' && slot.path.back() == '"')
      slot.path = slot.path.substr(1, slot.path.size() - 2);
#ifdef PHAROS_COMPARE_PANEL
    std::replace(slot.path.begin(), slot.path.end(), '/', '\\');
    static const auto schema = replay::embedded_manifest_schema();
    compare::CompareFolder checked;
    std::error_code path_error;
    const auto folder = core::path_from_utf8(slot.path);
    if (!schema)
      slot.error = "Run schema unavailable.";
    else if (slot.path.empty())
      slot.error = "Enter a completed run folder.";
    else if (!std::filesystem::exists(folder,path_error))
      slot.error = path_error ? "This path could not be read." : "This folder does not exist.";
    else if (!std::filesystem::is_directory(folder,path_error))
      slot.error = "This path does not name a folder.";
    else if (auto err = compare::check_compare_folder(folder, *schema, checked); !err.ok())
      slot.error = compare::folder_error_text(core_.strings(), err);
    else {
      const auto h = compare::run_head(checked.folder);
      slot.scenario = h.scenario_id;
      slot.saved = saved_time(slot.path);
      slot.label = h.identity;
      if (h.status == "OK") {
        slot.seed = h.master_seed;
        slot.run = h.run_index;
      } else
        slot.error = "Choose a completed run.";
    }
#else
    slot.error = "Comparison support is unavailable in this build.";
#endif

  }
  HWND__* owner_;
  ShellCore& core_;
  bool scripted_;
  std::array<Slot, 2> slots_;
  int focus_folder_ = -1;
  bool fixed_baseline_ = false, awaiting_pair_ = false;
  std::string failure_;
};

PairChooser& chooser(std::map<std::string, std::unique_ptr<Panel>>& panels, HWND__* owner, ShellCore& core,
                     bool scripted) {
  auto& panel = panels["Compare/choose"];
  if (!panel) panel = std::make_unique<PairChooser>(owner, core, scripted);
  return static_cast<PairChooser&>(*panel);
}
}  // namespace

bool ShellUi::replacing_pair() const {
  const auto form = panels_.find("Compare/choose");
  return form != panels_.end() && static_cast<const PairChooser&>(*form->second).replacing;
}

bool ShellUi::showing_pair_outcome() const {
#ifdef PHAROS_COMPARE_PANEL
  if (workspace() == Workspace::Compare && core_.state() == GuiState::COMPARE && !replacing_pair()) {
    const auto entry = panels_.find(current_pair_panel_);
    if (entry != panels_.end())
      if (auto* panel = dynamic_cast<compare::ComparePanel*>(entry->second.get())) return panel->showing_outcome();
  }
#endif
  return false;
}
void ShellUi::return_to_pairs() {
#ifdef PHAROS_COMPARE_PANEL
  if (showing_pair_outcome()) static_cast<compare::ComparePanel&>(*panels_.at(current_pair_panel_)).return_to_pairs();
#endif
}
void ShellUi::pick_pair() {
  std::string baseline;
  if (core_.choosing_policy())
    baseline = core_.baseline_folder();
  else if (workspace() == Workspace::Results && !folder().empty() &&
           ((location_.evidence == Evidence::Current && core_.state() == GuiState::FINISHED) || comparable_result()))
    baseline = folder();
  auto& form = chooser(panels_, hwnd_, core_, script_mode_);
  form.begin(std::move(baseline));
  form.replacing = core_.state() == GuiState::COMPARE;
  visit({Workspace::Compare});
  focus_slot_ = 0;
}

void ShellUi::open_side(Evidence side, Workspace dest, bool files) {
  if (core_.state() != GuiState::COMPARE) return;
  if (side != Evidence::Baseline && side != Evidence::Candidate) return;
  const auto path = side_folder(side);
  Location next{dest, side, path, dest == Workspace::Setup || files ? ScreenId::MANIFEST : ScreenId::RESULTS, files};
  if (!location_eligibility(next).enabled || !core_.commit_typed()) return;
#ifdef PHAROS_COMPARE_PANEL
  auto* pair = core_.view().compare;
  const bool leaving_playback = workspace() == Workspace::Compare && pair && pair->showing_playback;
  if (leaving_playback && pair->clock().playing()) pair->toggle(core_.view().wall_us);
#endif
  if (dest == Workspace::Run && !has_retained_side(next)) {
    pause_playback();
    select_side(side);
    UserEventArgs args;
    args.path = path;
    raise(GuiEvent::OPEN_RUN, args);
    return;
  }
  visit(std::move(next));
#ifdef PHAROS_COMPARE_PANEL
  if (leaving_playback && workspace() == dest && !back_.empty())
    back_.back().pair_time = pair->t_disp(core_.view().wall_us);
#endif
  select_side(side);
  focus_slot_ = 0;
}

void ShellUi::compare_workspace() {
  auto& form = chooser(panels_, hwnd_, core_, script_mode_);
  if (core_.state() != GuiState::COMPARE || form.replacing) {
    if (begin_pane(0, core_.strings().tr("compare.choose.title"))) {
      PanelContext ctx{core_.view(), core_.strings(), core_, ScreenId::COMPARE, scale_};
      ctx.navigation = this;
      form.cancel = [this] {
        if (!back_.empty()) history_move(false);
        else browse(default_workspace(core_.state()));
      };
      ui::subheading(form.replacing && !form.current_b.empty() ? "Choose another Candidate B" : "Choose runs");
      form.scripted_picker = results_picker;
      form.recent_label = [this](const std::string& path) {
        const auto& facts = folder_facts(path);
        return facts.label + " · " + facts.saved;
      };
      form.replaced = [this](const std::string& baseline, const std::string& candidate) {
        select_side(Evidence::Baseline);
        back_.clear();
        forward_.clear();
        add_recent_result(core_.session_file(), baseline);
        add_recent_result(core_.session_file(), candidate);
        session_changed_ = true;
      };
      frame_panels_.push_back(&form);
      form.draw(ctx);
    }
    end_pane();
    return;
  }
#ifdef PHAROS_COMPARE_PANEL
  if (auto* session = core_.view().compare) session->independent_exit = !core_.guided_pair() && !named_return();
#endif
  panel(0, ScreenId::COMPARE);
#ifdef PHAROS_COMPARE_PANEL
  if (const auto* report = dynamic_cast<compare::ComparePanel*>(&panel_adapter(0, ScreenId::COMPARE, &current_pair_panel_)))
    viewpoint_visible_ = report->tab() == compare::CompareTab::SUMMARY || report->tab() == compare::CompareTab::TIME;
  auto* pair = core_.view().compare;
  if (!pair || !pair->report()) return;
  if (auto request = pair->take_request()) {
    const auto side = request->side == compare::Side::A ? Evidence::Baseline : Evidence::Candidate;
    if (request->action == compare::CardAction::Close) {
      if (pair->independent_exit) raise(GuiEvent::CLOSE);
    } else if (request->action == compare::CardAction::Replace) {
      pause_playback();
      form.begin(side_folder(Evidence::Baseline));
      form.current_b = folder_facts(side_folder(Evidence::Candidate)).label;
      form.replacing = true;
    } else if (request->action == compare::CardAction::InspectTime) {
      pause_playback();
      select_side(side);
      UserEventArgs args;
      args.path = side_folder(side);
      args.replay_destination = UserEventArgs::ReplayDestination{request->time, {}};
      if (request->target) args.replay_destination->selection.targets.push_back(*request->target);
      else if (request->track) args.replay_destination->selection.tracks.push_back(*request->track);
      raise(GuiEvent::OPEN_RUN, args);
    } else if (request->action == compare::CardAction::ShowOutcomesFile) {
      select_side(side);
      const auto path = core::path_from_utf8(side_folder(side)) / "targets.csv";
      const auto name = path.u8string();
      const std::string file(name.begin(), name.end());
      if (script_mode_) record_text("Explorer file   " + file);
      else {
        std::error_code ec;
        const auto absolute = std::filesystem::absolute(path, ec);
        const auto item = ec ? nullptr : ILCreateFromPathW(absolute.c_str());
        if (!item || FAILED(SHOpenFolderAndSelectItems(item, 0, nullptr, 0)))
          core_.notice("Could not show the target outcomes file in Explorer: " + file);
        CoTaskMemFree(item);
      }
    } else if (request->action == compare::CardAction::ShowFolder) {
      select_side(side);
      const auto& path = pair->report()->runs[compare::side_index(request->side)].folder_path;
      if (script_mode_) {
        record_text("Explorer folder   " + path);
        if (!script_explorer) return;
      }
      const auto dir = core::path_from_utf8(path);
      std::error_code ec;
      if (!std::filesystem::is_directory(dir, ec) ||
          reinterpret_cast<std::intptr_t>(
              ShellExecuteW(hwnd_, L"explore", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        core_.notice("Could not open the run folder: " + path, path);
    } else {
      open_side(side, request->action == compare::CardAction::Inputs ? Workspace::Setup : Workspace::Results,
                request->action == compare::CardAction::Files);
    }
  }
#endif
}
}  // namespace sim::gui
