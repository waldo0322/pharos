// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/app/navigation_ui.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/display/number_text.hpp"
#include "imgui_internal.h"
#include <algorithm>
#include <cctype>
#ifdef PHAROS_RECORDING_SERVICE
#include "gui/replay/replay_service.hpp"
#endif
#ifdef PHAROS_COMPARE_PANEL
#include "gui/panels/compare/compare_session.hpp"
#endif
#ifdef PHAROS_SETUP_EDITORS
#include "gui/editor/editor_service.hpp"
#endif

namespace sim::gui {
namespace {
using W = Workspace;
using S = GuiState;
using I = ScreenId;
bool child(S state) { return state == S::COMPARE || state == S::REPLAY; }
}

std::string ShellUi::folder() const {
  if (core_.state() == S::COMPARE && location_.evidence == Evidence::Current) return side_folder(selected_side_);
  return location_.evidence == Evidence::Current ? std::string(core_.view().run_folder) : location_.folder;
}
ShellUi::Place ShellUi::place() const {
  auto* nav = GImGui->NavWindow;
  Place saved;
  saved.location = location_;
  saved.source = source();
  saved.selected_side = selected_side_;
  saved.selection = core_.display().selection;
  saved.truth_shown = core_.display().truth_shown;
  saved.seek_us = core_.display().seek_us;
  saved.seek_epoch = core_.display().seek_epoch;
  saved.focused_instance = focused_instance_;
  saved.focused = focused_;
  saved.navigation = core_.navigation;
  saved.layout = layouts_[static_cast<int>(workspace())];
  saved.run_info = run_info_;
  saved.map_drawer = map_drawer_;
  saved.checks_drawer = checks_drawer_;
  saved.panels = frame_panels_;
#ifdef PHAROS_RECORDING_SERVICE
  if (core_.state() == S::REPLAY && core_.view().replay)
    saved.recording = core_.view().replay->bookmark(core_.view().wall_us);
#endif
#ifdef PHAROS_COMPARE_PANEL
  if (workspace() == W::Compare) {
    if (auto* pair = core_.view().compare; pair && pair->showing_playback && pair->axis_phase() == compare::AxisPhase::READY)
      saved.pair_time = pair->t_disp(core_.view().wall_us);
  }
#endif
  if (nav && std::string_view(nav->RootWindow->Name).find("###PHAROS.v3/") != std::string_view::npos) {
    saved.window = nav->Name;
    saved.widget = GImGui->NavId;
    saved.scroll_x = nav->Scroll.x;
    saved.scroll_y = nav->Scroll.y;
  } else if (previous_frame_ && previous_frame_->location == location_) {
    saved.window = previous_frame_->window;
    saved.widget = previous_frame_->widget;
    saved.scroll_x = previous_frame_->scroll_x;
    saved.scroll_y = previous_frame_->scroll_y;
  }
  return saved;
}

ShellUi::Place ShellUi::bookmark() {
  auto saved = previous_frame_ && previous_frame_->location == location_ ? *previous_frame_ : place();
#ifdef PHAROS_SETUP_EDITORS
  if (workspace() == W::Setup && location_.evidence == Evidence::Current) {
    if (auto* e = core_.editor_screens().editor) {
      saved.restore_panels.push_back([this, page = e->setup_page, inspected = e->inspected_path,
                                      random_scope = e->random_run_only, next = next_settings_] {
        if (auto* active = core_.editor_screens().editor) {
          active->setup_page = page;
          active->inspected_path = inspected;
          active->random_run_only = random_scope;
        }
        next_settings_ = next;
      });
    }
  }
#endif
  for (auto* panel : saved.panels)
    if (auto restore = panel->bookmark()) saved.restore_panels.push_back(std::move(restore));
  for (auto* w : GImGui->Windows) {
    if (w->WasActive && std::string_view(w->RootWindow->Name).find("###" + shape_ + "/") != std::string_view::npos)
      saved.scrolls.push_back({w->ID, w->Scroll.x, w->Scroll.y});
  }
  if (saved.source.kind == SourceKind::PairSide && saved.location.evidence != Evidence::Current &&
      saved.location.workspace != W::Compare) {
    const auto side = saved.source.side == Evidence::Candidate ? 1 : 0;
    side_visits_[side][static_cast<int>(saved.location.workspace)] = saved;
  }
  return saved;
}
void ShellUi::restore(const Place& saved) {
  location_ = saved.location;
  const bool keep = layout().keep;
  layout() = saved.layout;
  layout().keep = keep;
  selected_side_ = saved.selected_side;
  run_info_ = saved.run_info;
  map_drawer_ = saved.map_drawer;
  checks_drawer_ = saved.checks_drawer;
  for (const auto& restore_panel : saved.restore_panels) restore_panel();
  core_.set_truth_shown(saved.truth_shown);
  core_.restore_inspection(saved.seek_us, saved.seek_epoch);
  focused_ = saved.focused;
  focused_instance_ = saved.focused_instance;
#ifdef PHAROS_RECORDING_SERVICE
  if (saved.recording && core_.state() == S::REPLAY && core_.view().replay)
    core_.view().replay->restore(*saved.recording, core_.view().wall_us);
#endif
#ifdef PHAROS_COMPARE_PANEL
  if (saved.pair_time && core_.view().compare) core_.view().compare->seek(*saved.pair_time, core_.view().wall_us);
#endif
  core_.restore_selection(saved.selection);
  core_.navigation = saved.navigation;
  focus_slot_ = layout().focus;
  pending_focus_ = saved;
  layout_changed();
}
void ShellUi::remember_location() {
  back_.push_back(bookmark());
  forward_.clear();
}
void ShellUi::visit(Location next) {
  core_.set_status({});
  if (next == location_ || !location_eligibility(next).enabled || !core_.commit_typed()) return;
  pause_playback();
  remember_location();
  if (next.evidence != location_.evidence || next.folder != location_.folder) core_.restore_selection({});
  location_ = std::move(next);
  focus_slot_ = layout().focus;
  pending_focus_.reset();
  run_info_ = false;
}
void ShellUi::history_move(bool forward) {
  auto& from = forward ? forward_ : back_;
  auto& to = forward ? back_ : forward_;
  if (from.empty()) {
    if (!forward && origin_) { if (named_return()) return_to_parent(); else close_child(); }
    return;
  }
  if (!location_eligibility(from.back().location).enabled || !core_.commit_typed()) return;
  pause_playback();
  to.push_back(bookmark());
  auto saved = std::move(from.back());
  from.pop_back();
  restore(saved);
}
void ShellUi::show_page(std::optional<I> page) {
  auto next = location_;
  next.page = page;
  visit(std::move(next));
}
void ShellUi::close_child() {
  if (!core_.commit_typed()) return;
  if (location_.evidence == Evidence::Saved) {
    const auto path = location_.folder;
    auto belongs = [&](const Place& p) { return p.location.evidence == Evidence::Saved && p.location.folder == path; };
    std::erase_if(back_, belongs);
    std::erase_if(forward_, belongs);
    if (!back_.empty()) { auto opener = std::move(back_.back()); back_.pop_back(); restore(opener); }
    else location_ = {default_workspace(core_.state())};
  } else if (child(core_.state())) {
    const auto path = folder();
    const bool recording = core_.state() == S::REPLAY;
    bool failed = false;
#ifdef PHAROS_RECORDING_SERVICE
    if (recording && core_.view().replay) failed = !core_.view().replay->failed_folder().empty();
#endif
    raise(GuiEvent::CLOSE);
    if (recording) acknowledge_replay_cancel(path, failed, false);
  }
}
std::optional<std::size_t> ShellUi::parent_entry() const {
  for (std::size_t i = back_.size(); i-- > 0;) {
    const auto& p = back_[i];
    if (location_.files) {
      if (!p.location.files) return i;
    } else if (workspace() == W::Setup && core_.state() == S::REPLAY) {
      if (p.location.workspace == W::Run && p.source.folder == source().folder) return i;
    } else if (workspace() == W::Results && location_.evidence == Evidence::Saved && core_.choosing_policy()) {
      if (p.location.workspace == W::Setup && p.location.evidence == Evidence::Current) return i;
    } else if (workspace() == W::Run && source().kind == SourceKind::RetainedRun) {
      if (p.location.workspace == W::Results && !p.location.files && p.source == source()) return i;
    } else break;
  }
  return {};
}

bool ShellUi::can_return_to_edit() const {
  return workspace() == W::Results && location_.evidence == Evidence::Current && !location_.files &&
         (core_.state() == S::ABORTED || core_.state() == S::FINISHED) && !core_.choosing_policy();
}
const char* ShellUi::named_return() const {
  if (can_return_to_edit()) return "Return to editable setup";
  if (workspace() == W::Setup && location_.evidence == Evidence::Current && core_.choosing_policy())
    return "Leave comparison setup";
  if (workspace() == W::Compare && (core_.state() != S::COMPARE || replacing_pair())) return nullptr;
  if (showing_pair_outcome()) return "Back to target pairs";
  if (core_.state() == S::COMPARE && workspace() == W::Compare && !replacing_pair() && core_.guided_pair() && origin_)
    return core_.strings().tr("compare.choose.return_b");
  if (auto i = parent_entry()) {
    switch (back_[*i].location.workspace) {
      case W::Run: return core_.state() == S::REPLAY ? "Back to replay" : "Back to Run";
      case W::Results: return "Back to results";
      case W::Compare: return "Back to comparison";
      case W::Setup: return !core_.choosing_policy() ? "Back to setup" : "Back to comparison setup";
    }
  }
  if (location_.evidence == Evidence::Saved && !core_.choosing_policy()) return "Close saved results";
  if (core_.state() == S::COMPARE && workspace() != W::Compare) return "Back to comparison";
  if (location_.files && !back_.empty()) {
    const auto w = back_.back().location.workspace;
    return w == W::Run ? "Back to replay" : w == W::Results ? "Back to results" : nullptr;
  }
  if (core_.state() == S::REPLAY && origin_ && workspace() == W::Run) {
    if (origin_->location.workspace == W::Compare) return "Back to comparison";
    if (origin_->location.workspace == W::Results && origin_->source.folder == core_.view().run_folder && !origin_->location.files) return "Back to results";
  }
  if (location_.evidence == Evidence::Saved && core_.choosing_policy() && folder() == core_.baseline_folder())
    return "Back to comparison setup";
  if (location_.evidence == Evidence::Saved) return "Close saved results";
  if (workspace() == W::Compare && core_.state() == S::COMPARE && !replacing_pair()) return "Close comparison";
  if (workspace() == W::Run && core_.state() == S::REPLAY) return "Close replay";
  return nullptr;
}
void ShellUi::return_to_parent() {
  if (can_return_to_edit()) { raise(GuiEvent::BACK_TO_EDIT); return; }
  if (workspace() == W::Setup && location_.evidence == Evidence::Current && core_.choosing_policy()) {
    core_.leave_trial();
    return;
  }
  if (showing_pair_outcome()) {
    remember_location();
    return_to_pairs();
    return;
  }
  if (core_.state() == S::COMPARE && workspace() == W::Compare && !replacing_pair() && core_.guided_pair() && origin_) {
    const auto* outcome = core_.session().outcome();
    const bool current_b = outcome && !outcome->run_folder.empty() && outcome->run_folder == core_.candidate_folder();
    const Location destination = current_b ? Location{Workspace::Results} :
        Location{Workspace::Results, Evidence::Saved, core_.candidate_folder(), ScreenId::RESULTS};
    const auto b_report = [&](const Place& p) {
      return p.location.workspace == Workspace::Results && !p.location.files &&
             p.location.evidence == destination.evidence && p.location.folder == destination.folder;
    };
    if (!b_report(*origin_)) {
      origin_back_.push_back(*origin_);
      const auto prior = std::find_if(origin_back_.rbegin(), origin_back_.rend(), b_report);
      if (prior != origin_back_.rend()) origin_ = *prior;
      else {
        origin_ = Place{};
        origin_->location = destination;
        origin_->layout = layouts_[static_cast<int>(Workspace::Results)];
        origin_->truth_shown = origin_back_.back().truth_shown;
      }
    }
    raise(GuiEvent::CLOSE);
    return;
  }
  if (workspace() == W::Compare && core_.state() == S::COMPARE && !replacing_pair()) { close_child(); return; }
  if (const auto i = parent_entry()) {
    if (!location_eligibility(back_[*i].location).enabled || !core_.commit_typed()) return;
    pause_playback();
    forward_.push_back(bookmark());
    while (back_.size() > *i + 1) {
      forward_.push_back(std::move(back_.back()));
      back_.pop_back();
    }
    auto parent = std::move(back_.back());
    back_.pop_back();
    restore(parent);
    return;
  }
  if (location_.evidence == Evidence::Saved) { close_child(); return; }
  if (core_.state() == S::COMPARE && workspace() != W::Compare) { browse(W::Compare); return; }
  if (location_.files) { history_move(false); return; }
  if (core_.state() == S::REPLAY || location_.evidence == Evidence::Saved) close_child();
  else history_move(false);
}
void ShellUi::browse(W w) {
  if (w == workspace() || !eligibility(w).enabled) return;
  const auto st = core_.state();
  if (st == S::REPLAY && w == W::Compare && !suspended_children_.empty()) { close_child(); return; }
  if (st == S::COMPARE && w != W::Compare) {
    const auto path = side_folder(selected_side_);
    const auto& previous = side_visits_[selected_side_ == Evidence::Candidate ? 1 : 0][static_cast<int>(w)];
    if (previous && previous->location.folder == path &&
        previous->source.baseline_folder == side_folder(Evidence::Baseline) &&
        previous->source.candidate_folder == side_folder(Evidence::Candidate) &&
        location_eligibility(previous->location).enabled && (w != W::Run || has_retained_side(previous->location))) {
      auto target = *previous;
      if (!core_.commit_typed()) return;
      visit(target.location);
      restore(target);
    } else open_side(selected_side_, w, false);
    return;
  }
  if (w == W::Run && location_.evidence == Evidence::Saved) {
    UserEventArgs args; args.path = location_.folder; raise(GuiEvent::OPEN_RUN, args); return;
  }
  if (w == W::Compare && st != S::COMPARE) { pick_pair(); return; }
  Location next{w};
  if (w != W::Compare && location_.evidence == Evidence::Saved) {
    next.evidence = Evidence::Saved; next.folder = location_.folder;
    next.page = w == W::Setup ? I::MANIFEST : I::RESULTS;
  }
  // Recover the most recent investigation at this workspace for the same source.
  auto prior = std::find_if(back_.rbegin(), back_.rend(), [&](const Place& p) {
    return p.location.workspace == w && p.location.evidence == next.evidence && p.location.folder == next.folder &&
        (st == S::COMPARE || p.source == source() ||
         (p.source.kind == SourceKind::LiveRun && source().kind == SourceKind::RetainedRun && p.source.serial == run_serial_));
  });
  std::optional<Place> target;
  if (prior != back_.rend()) target = *prior;
  if (!core_.commit_typed()) return;
  visit(target ? target->location : next);
  if (target) {
    const auto side = selected_side_;
    restore(*target);
    if (w == W::Compare) selected_side_ = side;
  }
}
void ShellUi::focus_screen(I id) {
  if (id == I::CAMPAIGN) return;
  const bool setup = id == I::SCENARIO || id == I::POLICY || id == I::SETTINGS ||
      (id == I::EVENTS && can_edit_scenario(core_.state())) ||
      (id == I::RUN_CONTROL && default_workspace(core_.state()) == W::Setup);
  if (setup) {
    if (core_.state() == S::COMPARE && location_.evidence == Evidence::Current) {
      open_side(selected_side_, W::Setup, false);
      return;
    }
    if (child(core_.state()) || location_.evidence != Evidence::Current) {
      auto next = location_;
      next.workspace = W::Setup; next.files = false; next.page = I::MANIFEST;
      visit(next); focus_slot_ = 0; return;
    }
    Location next = workspace() == W::Setup ? location_ : Location{W::Setup};
    if (id == I::EVENTS) next.checks = true;
    else next.page = id;
    visit(next);
    if (core_.state() == S::EMPTY) next_settings_ = true;
    focus_slot_ = id == I::EVENTS ? 2 : 1;
    if (id == I::EVENTS) checks_drawer_ = true;
    if (layout().expanded >= 0 && layout().expanded != *focus_slot_) layout().expanded = -1;
  } else if (id == I::RESULTS || id == I::MANIFEST || id == I::MODEL_CARD) {
    auto next = location_;
    next.workspace = W::Results;
    next.files = id != I::RESULTS;
    next.page = id;
    if (core_.state() == S::COMPARE && next.evidence == Evidence::Current) {
      next.evidence = selected_side_;
      next.folder = side_folder(selected_side_);
    }
    visit(next);
    focus_slot_ = 0;
  } else if (id == I::COMPARE) {
    visit({W::Compare});
    focus_slot_ = 0;
  } else {
    browse(W::Run);
    if (workspace() != W::Run) return;
    if (id == I::RUN_CONTROL) { run_info_ = true; focus_slot_ = 4; return; }
    if (id == I::TARGET_DETAIL) { open_selection_history(); return; }
    int slot = 1;
    for (int i = 0; i < max_panes; ++i) {
      if ((layout().visible & (1u << i)) && layout().views[i] == id) { slot = i; break; }
    }
    show_run_view(slot, id);
    if (compact() && slot == 1) map_drawer_ = true;
  }
}

void ShellUi::synchronize() {
  if (legacy_ini_) { layout_changed(); legacy_ini_ = false; }
  core_.keep_run_view = layouts_[1].keep;
  core_.follow_completion = workspace() == W::Run;
  const auto st = core_.state();
  for (; history_index_ < core_.history().size(); ++history_index_) {
    const auto& event = core_.history()[history_index_];
    if (event.outcome != StepOutcome::TRANSITION) continue;
    if (event.to == S::STARTING && event.from != S::STARTING) {
      ++run_serial_;
      failed_save_.reset();
      location_ = {W::Run};
      focus_slot_ = 4;
      folder_facts_.clear();
      layouts_[1].views = WorkspaceLayout{}.views;
      layouts_[1].focus = 1;
      layouts_[1].expanded = run_regions_tight() ? 1 : -1;
      layouts_[1].visible = 15;
      map_drawer_ = false;
    }
    if (event.event == GuiEvent::OPEN_SCENARIO || event.event == GuiEvent::NEW) {
      ++document_serial_;
      folder_facts_.clear();
      auto depends_on_document = [](const Place& p) { return p.location.evidence == Evidence::Current; };
      std::erase_if(back_, depends_on_document);
      std::erase_if(forward_, depends_on_document);
      location_ = {}; next_settings_ = false;
      focus_slot_ = 1;
    }
  }
  if (core_.take_trial_return() && !trial_places_.empty()) {
    auto origin = std::move(trial_places_.back());
    trial_places_.pop_back();
    restore(origin.report);
    back_ = std::move(origin.back);
    forward_ = std::move(origin.forward);
    last_state_ = st;
    return;
  }
  if (st == S::REPLAY && last_state_ != S::REPLAY) layouts_[1].expanded = run_regions_tight() ? 1 : -1;
  if (core_.take_replaced_recording() && st == S::REPLAY) {
    layouts_[1].expanded = run_regions_tight() ? 1 : -1;
    const auto departed = [&](const Place& p) {
      return p.source.kind == SourceKind::Recording && p.source.folder != core_.view().run_folder;
    };
    std::erase_if(back_, departed);
    std::erase_if(forward_, departed);
    location_ = {W::Run};
    previous_frame_.reset();
    pending_focus_.reset();
    focus_slot_ = 1;
    run_info_ = false;
    folder_facts_.erase(std::string(core_.view().run_folder));
    add_recent_result(core_.session_file(), std::string(core_.view().run_folder));
    session_changed_ = true;
  }
  if (st == last_state_) return;
  if (last_state_ == S::REPLAY && st == S::COMPARE && !suspended_children_.empty()) {
    restore(*origin_);
    back_ = std::move(origin_back_);
    forward_ = std::move(origin_forward_);
    auto saved = std::move(suspended_children_.back());
    suspended_children_.pop_back();
    origin_ = std::move(saved.report);
    origin_back_ = std::move(saved.back);
    origin_forward_ = std::move(saved.forward);
  } else if (child(st)) {
    if (last_state_ == S::COMPARE && origin_)
      suspended_children_.push_back({std::move(*origin_), std::move(origin_back_), std::move(origin_forward_)});
    if (st == S::COMPARE) {
      selected_side_ = Evidence::Baseline;
      side_visits_ = {};
    }
    origin_ = bookmark();
    if (last_state_ == S::COMPARE && origin_->source.kind == SourceKind::PairSide) {
      origin_->selected_side = selected_side_;
      origin_->source.side = selected_side_;
      origin_->source.folder = selected_side_ == Evidence::Candidate ? origin_->source.candidate_folder : origin_->source.baseline_folder;
    }
    // A completed B can enter Compare before a single frame of its Results is drawn.
    if (core_.guided_pair() && engine_alive(last_state_) && !core_.keep_run_view) {
      origin_ = Place{};
      origin_->location = {W::Results};
      origin_->layout = layouts_[static_cast<int>(W::Results)];
    }
    origin_back_ = std::move(back_);
    origin_forward_ = std::move(forward_);
    location_ = {default_workspace(st)};
    focus_slot_ = 0;
    if (!core_.view().run_folder.empty()) {
      add_recent_result(core_.session_file(),std::string(core_.view().run_folder));
      if (st == S::COMPARE && !core_.candidate_folder().empty()) add_recent_result(core_.session_file(),core_.candidate_folder());
      session_changed_ = true;
    }
  } else if (child(last_state_) && origin_) {
    restore(*origin_);
    origin_.reset();
    back_ = std::move(origin_back_);
    forward_ = std::move(origin_forward_);
  } else if (default_workspace(st) != default_workspace(last_state_) || st == S::EMPTY) {
    if (engine_alive(last_state_) && default_workspace(st) == W::Results) {
      if (workspace() != W::Run) core_.set_status("Run finished. Open Results to inspect this run.");
      else if (!core_.keep_run_view) { remember_location(); location_ = {W::Results}; }
    } else {
      const bool invalidated = st == S::EMPTY || st == S::STARTING || default_workspace(st) == W::Setup;
      if (invalidated) {
        const auto expired = [](const Place& p) { return p.location.evidence == Evidence::Current; };
        std::erase_if(back_, expired);
        std::erase_if(forward_, expired);
      }
      location_ = {default_workspace(st)};
    }
    focus_slot_ = workspace() == W::Setup ? 1 : layout().focus;
    next_settings_ = false;
    run_info_ = false;
  }
  if ((st == S::FINISHED || st == S::ABORTED) && !core_.view().run_folder.empty()) {
    add_recent_result(core_.session_file(), std::string(core_.view().run_folder));
    session_changed_ = true;
  }
  last_state_ = st;
}

namespace {
float button_width(const char* label) {
  return ImGui::CalcTextSize(label).x + 2 * ImGui::GetStyle().FramePadding.x;
}
float history_width(const char* named) {
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  return (named ? button_width(named) + 2 * gap : 0.f) + 2 * ImGui::GetFrameHeight() + gap;
}
}

void ShellUi::exit_and_history(bool alongside) {
  if (workspace() == W::Compare && (core_.state() != S::COMPARE || replacing_pair())) return;
  const char* named = named_return();
  if (workspace() != W::Run && !named && back_.empty() && forward_.empty()) return;
  if (alongside) ImGui::SameLine();
  const float width = history_width(named);
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, ImGui::GetContentRegionAvail().x - width));
  if (named) {
    if (ui::ordinary_action(named)) return_to_parent();
    widget_tip("Return to the parent view and its selected evidence.");
    ImGui::SameLine(0, 2 * ImGui::GetStyle().ItemSpacing.x);
  }
  for (const bool forward : {false, true}) {
    if (forward) ImGui::SameLine();
    const auto& stack = forward ? forward_ : back_;
    const auto gate = stack.empty() ? Eligibility::unavailable("No location in this direction.") :
                                      location_eligibility(stack.back().location);
    ImGui::BeginDisabled(!gate.enabled);
    const bool pressed = ImGui::ArrowButton(forward ? "##Forward" : "##Back", forward ? ImGuiDir_Right : ImGuiDir_Left);
    ImGui::EndDisabled();
    widget_tip(gate.enabled ? (forward ? "Forward (Alt+Right)" : "Back (Alt+Left)") : gate.reason.c_str());
    if (pressed) history_move(forward);
  }
}

namespace {
constexpr const char* region_name(int region) {
  constexpr const char* labels[]{"All regions", "Beam timeline", "Map", "Tracks, Events, Resources"};
  return labels[region + 1];
}
}
void ShellUi::run_region_choices(bool menu) {
  for (const int region : {-1, 1, 2, 0}) {
    const bool selected = layout().expanded == region;
    const bool pressed = menu ? ImGui::MenuItem(region_name(region), nullptr, selected) :
                                ImGui::Selectable(region_name(region), selected);
    if (pressed) {
      layout().expanded = region;
      focus_slot_ = region < 0 ? layout().focus : region;
      layout_changed();
    }
  }
}
void ShellUi::workspace_row() {
  auto* vp = ImGui::GetMainViewport();
  const auto& style = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8 * scale_, 5 * scale_});
  ImGui::PushFont(nullptr, style.FontSizeBase * 1.10f);
  float width = 0;
  for (auto label : workspace_names) width += button_width(label) + style.ItemSpacing.x;
  ImGui::PopFont();
  const bool history = workspace() == W::Run || named_return() || !back_.empty() || !forward_.empty();
  const bool selector = workspace() == W::Run;
  const bool tight = selector && run_regions_tight();
  const float selector_width = selector
      ? ImGui::CalcTextSize("Show").x + style.ItemSpacing.x + ImGui::CalcTextSize(region_name(2)).x +
            ImGui::GetFrameHeight() + 2.f * style.FramePadding.x + 1.f
      : 0.f;
  const bool alongside = width + selector_width + history_width(named_return()) <= vp->Size.x - 2 * style.WindowPadding.x;
  if (selector && tight != automatic_run_region_) {
    automatic_run_region_ = tight;
    if (tight && layout().expanded < 0) { layout().expanded = 1; focus_slot_ = 1; }
  }
  const float spacing_scale = std::min(scale_, 1.5f);
  const float height = std::max(34 * spacing_scale, std::ceil(1.10f * ImGui::GetFontSize()) + 2 * style.FramePadding.y + 10 * spacing_scale) +
                       (history && !alongside ? ImGui::GetFrameHeightWithSpacing() : 0.f);
  if (ImGui::BeginViewportSideBar("##workspaces", vp, ImGuiDir_Up, height, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
    constexpr std::array tips{"Prepare and inspect scenario inputs.", "Inspect observations from the selected run.",
                              "Read the selected run’s reports and files.", "Compare two saved runs."};
    for (int i = 0; i < 4; ++i) {
      const auto w = static_cast<W>(i);
      const auto gate = eligibility(w);
      ImGui::BeginDisabled(!gate.enabled);
      const bool pressed = ui::tab(workspace_names[i], workspace() == w, i == 0, ui::TabLevel::Workspace);
      ImGui::EndDisabled();
      widget_tip(gate.enabled ? tips[i] : gate.reason.c_str());
      if (!gate.enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) &&
          ImGui::IsMouseClicked(ImGuiMouseButton_Left)) core_.set_status(gate.reason);
      if (pressed) browse(w);
    }
    if (selector) {
      ImGui::SameLine();
      const float history_space = history && alongside ? history_width(named_return()) + 2 * style.ItemSpacing.x : 0.f;
      const float available = ImGui::GetContentRegionAvail().x - history_space;
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, available - selector_width));
      ui::label_control("Show");
      const float remaining = ImGui::GetContentRegionAvail().x - history_space;
      if (ui::value_combo("##run_region", region_name(layout().expanded), std::max(ImGui::GetFrameHeight(), remaining))) {
        run_region_choices(false);
        ImGui::EndCombo();
      }
      widget_tip("Show one region of Run at full size.");
    }
    exit_and_history(alongside);
  }
  ImGui::End();
  ImGui::PopStyleVar();
}
}  // namespace sim::gui
