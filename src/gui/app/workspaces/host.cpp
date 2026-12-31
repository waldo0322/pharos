// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/app/shell_ui.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/app/navigation_ui.hpp"
#include "imgui_internal.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace sim::gui {
namespace {
using W = Workspace;
using S = GuiState;
using I = ScreenId;
constexpr std::array shapes{"chooser", "setup", "recorded", "run", "replay", "replay-wait", "starting", "results", "files", "compare", "single", "run-region", "run-evidence"};
std::string root_name(W w, const char* shape, int size) {
  constexpr std::array suffix{"/wide","/compact","/narrow"};
  return std::string("PHAROS.v3/") + workspace_names[static_cast<int>(w)] + "/" + shape + suffix[size];
}
float split_fraction(const ImGuiDockNode* parent, ImGuiDir side, float fallback) {
  const bool horizontal = side == ImGuiDir_Left || side == ImGuiDir_Right;
  if (!parent || !parent->IsSplitNode() || parent->SplitAxis != (horizontal ? ImGuiAxis_X : ImGuiAxis_Y)) return fallback;
  const auto first = parent->ChildNodes[0]->SizeRef, second = parent->ChildNodes[1]->SizeRef;
  const float a = horizontal ? first.x : first.y, b = horizontal ? second.x : second.y;
  if (a <= 0 || b <= 0) return fallback;
  return std::clamp((side == ImGuiDir_Left || side == ImGuiDir_Up ? a : b) / (a + b), .12f, .80f);
}
std::string v2_root(std::string name) { name.replace(7, 2, "v2"); return name; }
}  // namespace

bool ShellUi::compact() const { return ImGui::GetMainViewport()->Size.x < 1120 * scale_; }
bool ShellUi::narrow() const { return ImGui::GetMainViewport()->Size.x < 760 * scale_; }
bool ShellUi::run_regions_tight() const {
  const auto size = ImGui::GetMainViewport()->Size;
  return size.x < 1000.f * scale_ || size.y < 625.f * scale_;
}
bool ShellUi::run_slot_visible(int slot) {
  const int region = layout().expanded;
  return region < 0 || slot == 4 || region == slot || (region == 2 && slot == 3);
}
void ShellUi::layout_changed() { ImGui::MarkIniSettingsDirty(); }

void ShellUi::register_layout_settings() {
  ImGuiSettingsHandler h;
  h.UserData = this;
  h.ReadOpenFn = [](ImGuiContext*, ImGuiSettingsHandler* handler, const char* name) -> void* {
    auto& ui = *static_cast<ShellUi*>(handler->UserData);
    return std::strcmp(name, "Run") == 0 ? &ui.layouts_[static_cast<int>(W::Run)].keep : nullptr;
  };
  h.ReadLineFn = [](ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line) {
    int keep = 0;
    if (sscanf_s(line, "Keep=%d", &keep) == 1 ||
        sscanf_s(line, "Layout=%*u,%*d,%*d,%d", &keep) == 1) *static_cast<bool*>(entry) = keep == 1;
  };
  // Only the completion preference crosses workspace versions here. dock_space migrates compatible splitters.
  h.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler*, ImGuiTextBuffer*) {};  // read-only migration
  h.TypeName = "PharosWorkspace2";
  h.TypeHash = ImHashStr(h.TypeName);
  ImGui::AddSettingsHandler(&h);
  h.TypeName = "PharosWorkspace3";
  h.TypeHash = ImHashStr(h.TypeName);
  h.WriteAllFn = [](ImGuiContext*, ImGuiSettingsHandler* h, ImGuiTextBuffer* out) {
    auto& ui = *static_cast<ShellUi*>(h->UserData);
    out->appendf("[PharosWorkspace3][Run]\nKeep=%d\n\n", ui.layouts_[static_cast<int>(W::Run)].keep);
  };
  ImGui::AddSettingsHandler(&h);
}

void ShellUi::reset_layout() {
  evidence_splits_.clear();
  last_split_root_ = 0;
  auto investigation = bookmark();
  for (const char* shape : shapes)
    for (int size = 0; size < 3; ++size) {
      const auto name = root_name(workspace(), shape, size);
      ImGui::DockBuilderRemoveNode(ImHashStr(v2_root(name).c_str()));
      ImGui::DockBuilderRemoveNode(ImHashStr(name.c_str()));
    }
  restore(investigation);
  layout_changed();
}
std::string ShellUi::pane_id(int slot) const {
  return "###" + shape_ + "/" + std::to_string(slot);
}
void ShellUi::dock_space() {
  const bool small = compact();
  const auto st = core_.state();
  const char* shape = "single";
  switch (workspace()) {
    case W::Setup:
      shape = st == S::REPLAY || st == S::COMPARE || location_.evidence == Evidence::Saved ? "recorded" :
              st == S::EMPTY ? "chooser" : "setup";
      break;
    case W::Run: shape = st == S::REPLAY ? (panel_view().head ? "replay" : "replay-wait") : "run"; break;
    case W::Results: shape = location_.files ? "files" :
        folder().empty() && default_workspace(st) != W::Results ? "single" : "results"; break;
    case W::Compare: shape = "compare"; break;
  }
  if (layout().expanded >= 0) {
    if (workspace() == W::Run) shape = layout().expanded == 2 ? "run-evidence" : "run-region";
    else if (std::strcmp(shape, "setup") == 0 || std::strcmp(shape, "results") == 0) shape = "single";
  }
  const auto next_shape = root_name(workspace(), shape, narrow() ? 2 : small ? 1 : 0);
  if (next_shape != shape_) {
    const auto prefix = next_shape.substr(0, next_shape.rfind('/') + 1);
    if (shape_.starts_with(prefix) && previous_frame_ && previous_frame_->location == location_) {
      resize_focus_[shape_] = *previous_frame_;
      auto saved = resize_focus_.find(next_shape);
      if (saved != resize_focus_.end() && saved->second.location == location_) {
        pending_focus_ = saved->second;
        focus_slot_ = saved->second.layout.focus;
      } else if (small && workspace() == W::Run && layout().focus == 1 && !map_drawer_) focus_slot_ = 0;
      else if (small && workspace() == W::Setup && (layout().focus == 2 || narrow())) focus_slot_ = 1;
    } else resize_focus_.clear();
    if (!focus_slot_) focus_slot_ = layout().focus;
  }
  shape_ = next_shape;
  root_ = ImHashStr(shape_.c_str());
  // A detached window is submitted only in its own workspace. Keep dormant docking trees intact.
  for (int i = 0; i < 4; ++i) for (const char* other : shapes) for (int c = 0; c < 3; ++c) {
    const auto id = ImHashStr(root_name(static_cast<W>(i), other, c).c_str());
    if (id != root_ && ImGui::DockBuilderGetNode(id))
      ImGui::DockSpace(id, {}, ImGuiDockNodeFlags_KeepAliveOnly);
  }
  auto* vp = ImGui::GetMainViewport();
  const bool restoring = next_shape != last_run_shape_ && workspace() == W::Run;
  if (workspace() == W::Run) last_run_shape_ = next_shape;
  const bool existing_layout = ImGui::DockBuilderGetNode(root_) != nullptr;
  if (!existing_layout) {
    ImGui::DockBuilderAddNode(root_, ImGuiDockNodeFlags_DockSpace);
    ImVec2 size = vp->WorkSize;
    ImGui::DockBuilderSetNodeSize(root_, size);
    nodes_.fill(root_);
    auto split = [&](unsigned parent, ImGuiDir dir, float fraction, int first, int rest) {
      ImGui::DockBuilderSplitNode(parent, dir, fraction, &nodes_[first], &nodes_[rest]);
    };
    const auto* old = ImGui::DockBuilderGetNode(ImHashStr(v2_root(shape_).c_str()));
    if (std::strcmp(shape, "setup") == 0) {
      split(root_, ImGuiDir_Left, 460.f / 1280.f, 1, 0);
      split(nodes_[0], ImGuiDir_Right, 380.f / 820.f, 2, 0);
    } else if (std::strcmp(shape, "chooser") == 0 && !small) {
      split(root_, ImGuiDir_Left, .65f, 1, 2);
    } else if (std::strcmp(shape, "run-region") == 0 || std::strcmp(shape, "run-evidence") == 0) {
      const float rail_fraction = std::clamp(200.f * scale_ / std::max(1.f, size.x), .16f, .32f) + ImGui::GetStyle().ScrollbarSize / size.x;
      split(root_, ImGuiDir_Left, rail_fraction, 4, 1);
      nodes_[0] = nodes_[2] = nodes_[3] = nodes_[1];
      if (layout().expanded == 2) split(nodes_[1], ImGuiDir_Down, .4f, 3, 2);
    } else if (std::strcmp(shape, "run") == 0 || std::string_view(shape).starts_with("replay")) {
      const bool replay = std::string_view(shape).starts_with("replay");
      const float timeline = ui::timeline_height(scale_, replay, replay && !panel_view().head);
      split(root_, ImGuiDir_Down, split_fraction(old, ImGuiDir_Down, std::min(.55f, timeline / std::max(1.f, size.y))), 0, 1);
      const float rail = std::clamp(200.f * scale_ / std::max(1.f, size.x), .145f, .25f) + ImGui::GetStyle().ScrollbarSize / size.x;
      split(nodes_[1], ImGuiDir_Left, rail, 4, 1);
      split(nodes_[1], ImGuiDir_Right, .37f, 2, 1);
      split(nodes_[2], ImGuiDir_Down, .35f, 3, 2);
    }
    for (int j = 0; j < max_panes; ++j) ImGui::DockBuilderDockWindow(pane_id(j).c_str(), nodes_[j]);
    ImGui::DockBuilderFinish(root_);
  }
  if (workspace() == W::Results) {
    if (auto* node = ImGui::DockBuilderGetNode(root_); node && node->IsSplitNode()) {
      ImGui::DockBuilderRemoveNodeChildNodes(root_);
      ImGui::DockBuilderDockWindow(pane_id(0).c_str(), root_);
      ImGui::DockBuilderFinish(root_);
    }
  }
  if (workspace() == W::Run) {
    // DockBuilderDockWindow also sets the persistent window setting before first draw.
    const auto list_name = pane_id(2);
    auto* window = ImGui::FindWindowByName(list_name.c_str());
    auto* list = window ? window->DockNode : nullptr;
    if (!list && restoring && existing_layout) {
      if (const auto* settings = ImGui::FindWindowSettingsByID(ImHashStr(list_name.c_str())))
        list = ImGui::DockBuilderGetNode(settings->DockId);
    }
    if (list && list->ParentNode && list->ParentNode->SplitAxis == ImGuiAxis_Y &&
        list->ParentNode->ChildNodes[0] == list && list->Size.y > 0) {
      auto* parent = list->ParentNode;
      auto* detail = parent->ChildNodes[1];
      const auto tab = layout().views[2];
      const auto available = parent->Size.y - ImGui::GetStyle().DockingSeparatorSize;
      if (available > 1.f) {
        const auto& style = ImGui::GetStyle();
        const bool closed = tab == I::RESOURCES && !resource_details_;
        const float detail_min = 2 * ImGui::GetFrameHeightWithSpacing() + 5 * ui::row_height() + 2 * style.WindowPadding.y;
        const bool tracks = tab == I::TRACKS;
        const float preferred = layout().expanded == 2 ? available - detail_min :
            ui::evidence_list_minimum(tab == I::EVENTS ? 3 : 2, scale_, tracks, tracks && queue_at_end(panel_view()), tab == I::EVENTS) +
            evidence_scrollbar_height_ + 2.f;
        const auto key = std::pair{root_, tab};
        if (restoring && existing_layout && !closed && !evidence_splits_.contains(key) &&
            list->SizeRef.y > 0 && detail->SizeRef.y > 3 * ImGui::GetFrameHeight())
          evidence_splits_[key] = list->SizeRef.y / (list->SizeRef.y + detail->SizeRef.y);
        const auto split = evidence_splits_.find(key);
        const bool dragging = ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
            std::abs(ImGui::GetIO().MouseClickedPos[0].y - last_divider_y_) <= 5.f &&
            ImGui::GetIO().MouseClickedPos[0].x >= parent->Pos.x &&
            ImGui::GetIO().MouseClickedPos[0].x < parent->Pos.x + parent->Size.x;
        if (dragging && !closed && last_split_tab_ == tab && last_split_root_ == root_)
          dragging_evidence_ = true;
        if (dragging_evidence_ && !closed) {
          evidence_splits_[key] = std::clamp(list->Size.y / available, .05f, .95f);
          if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { dragging_evidence_ = false; layout_changed(); }
        } else {
          const float wanted = closed ? available - ImGui::GetFrameHeight() - 2 * style.WindowPadding.y :
              split == evidence_splits_.end() ? preferred : split->second * available;
          const float height = std::clamp(wanted, 1.f, available - 1.f);
          list->Size.y = list->SizeRef.y = height;
          detail->SizeRef.y = available - height;
          list->WantLockSizeOnce = true;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) last_divider_y_ = parent->Pos.y + list->Size.y;
        last_split_tab_ = tab;
        last_split_root_ = root_;
      }
    }
  }
  constexpr ImGuiDockNodeFlags flags = static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_NoUndocking) |
      ImGuiDockNodeFlags_NoDocking | ImGuiDockNodeFlags_NoWindowMenuButton | ImGuiDockNodeFlags_NoTabBar;
  ImGui::DockSpaceOverViewport(root_, vp, flags);
}
bool ShellUi::begin_pane(int slot, const char* title) {
  const std::string name = title + pane_id(slot);
  if (focus_slot_ == slot) {
    ImGui::SetNextWindowFocus();
    ImGui::SetNextWindowCollapsed(false);
    if (auto* w = ImGui::FindWindowByName(name.c_str()); w && w->DockNode && w->DockNode->TabBar)
      w->DockNode->TabBar->NextSelectedTabId = w->TabId;
  }
  ImGuiWindowClass window_class;
  window_class.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoWindowMenuButton;
  ImGui::SetNextWindowClass(&window_class);
  const bool visible = ImGui::Begin(name.c_str(), nullptr, ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoTitleBar);
  auto* pane = ImGui::GetCurrentWindow();
  if (slot == 4 && workspace() == W::Run && pane->BeginCount == 1 && !pane->ScrollbarY) {
    pane->WorkRect.Max.x -= ImGui::GetStyle().ScrollbarSize;
    pane->ContentRegionRect.Max.x -= ImGui::GetStyle().ScrollbarSize;
  }
  if (visible && !ImGui::GetCurrentWindow()->Hidden) report_.visible_slots[slot] = true;
  if (visible && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    if (layout().focus != slot) { layout().focus = slot; layout_changed(); }
    if (focus_slot_ == slot) {
      if (!pending_focus_ && (!core_.navigation || !core_.navigation->pending ||
                              core_.navigation->to.kind == DestinationKind::SCREEN))
        ImGui::NavInitWindow(ImGui::GetCurrentWindow(), true);
      focus_slot_.reset();
    }
  }
  return visible;
}
void ShellUi::end_pane() { ImGui::End(); }

ViewModel ShellUi::panel_view() const {
  if (core_.state() == S::COMPARE && workspace() == W::Compare && location_.evidence == Evidence::Current) {
    auto vm = core_.view();
    vm.run_folder = selected_side_ == Evidence::Candidate ? std::string_view(core_.candidate_folder()) : core_.view().run_folder;
    return vm;
  }
  if (location_.evidence == Evidence::Current) {
    auto vm = core_.view();
    // A confirmed command can change the lifecycle state after the last observation snapshot.
    vm.state = core_.state();
    return vm;
  }
  // An archived folder has its own identity, times, rows and actions. Never borrow those of the open document or A.
  ViewModel vm;
  if (has_retained_side(location_)) {
    const auto& session = core_.session();
    retained_builders_.emplace_back().build(vm, session.snapshot(), session.stores(), session.display_failed(),
                                            core_.view().wall_us, core_.display(), GuiState::FINISHED);
    vm.run_folder = location_.folder;
    vm.out_root = core_.view().out_root;
    return vm;
  }
  vm.state = core_.state();
  vm.wall_us = core_.view().wall_us;
  vm.out_root = core_.view().out_root;
  vm.run_folder = location_.folder;
  core_.display().into(vm);
  return vm;
}

Panel& ShellUi::panel_adapter(int slot, I id, std::string* instance) {
  const auto owner = source();
  const auto kind = owner.kind == SourceKind::RetainedRun ? SourceKind::LiveRun : owner.kind;
  const bool matrix = workspace() == W::Compare && kind == SourceKind::PairSide;
  const auto side = matrix ? Evidence::Current : owner.side;
  const auto path = matrix ? owner.baseline_folder + "|" + owner.candidate_folder :
      kind == SourceKind::LiveRun ? std::string{} : owner.folder;
  const auto key = std::string(workspace_names[static_cast<int>(workspace())]) + "/" +
      std::to_string(slot) + "/" + std::string(screen_info(id).token) + "/" +
      std::to_string(static_cast<int>(kind)) + "/" + std::to_string(owner.serial) + "/" +
      std::to_string(static_cast<int>(side)) + "/" + path;
  if (instance) *instance = key;
  auto& adapter = panels_[key];
  if (!adapter) adapter = make_screen_panel(id);
  return *adapter;
}

void ShellUi::panel(int slot, I id, const char* title, bool preview) {
  if (workspace() == W::Run && !run_slot_visible(slot)) return;
  const auto i = static_cast<std::size_t>(id);
  const auto& info = screen_info(id);
  const auto vm = panel_view();
  if (!title) title = core_.strings().tr(info.title_key);
  const bool visible = begin_pane(slot, title);
  auto* w = ImGui::GetCurrentWindow();
  report_.submitted[i] = true;
  if (!preview || report_.windows[i].empty()) report_.windows[i] = w->Name;
  report_.docked[i] = w->DockId != 0;
  report_.dock_node[i] = w->DockId;
  if (visible && !w->Hidden) report_.visible[i] = true;
  if (visible) {
    report_.source_folder = vm.run_folder;
    // Separate objects retain camera, filters, selection and scroll for each source and pane instance.
    const bool recorded = core_.state() == S::COMPARE || core_.state() == S::REPLAY;
    std::string key;
    auto* adapter = &panel_adapter(slot, id, &key);
    frame_panels_.push_back(adapter);
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    if (focused) { focused_ = id; focused_instance_ = key; }
    // Keep compatible table settings for the original instance, with independent IDs for additional panes.
    const bool canonical = location_.evidence == Evidence::Current && !recorded && !preview &&
        (workspace() != W::Run || slot == (id == I::GANTT ? 0 : id == I::TRACKS ? 2 : id == I::TARGET_DETAIL ? 3 : 1));
    const std::string token = "###" + std::string(info.token);
    ImGui::PushOverrideID(ImHashStr(canonical ? token.c_str() : key.c_str()));
    PanelContext ctx{vm, core_.strings(), core_, id, scale_, false, core_.session_file().theme, true};
    ctx.full_timeline = workspace() == W::Run && layout().expanded == 0 && id == I::GANTT;
    ctx.navigation = this;
    ctx.read_only_report = location_.evidence != Evidence::Current || core_.state() == S::REPLAY;
    ctx.linked_playback = id == I::COMPARE && std::exchange(linked_playback_, false);
    if (id == I::MANIFEST && workspace() == W::Setup) ctx.portion = PanelContext::Portion::RecordedInputs;
    if (id == I::SCENARIO) ctx.portion = preview ? PanelContext::Portion::Preview : PanelContext::Portion::ScenarioEditor;
    if (id == I::RUN_CONTROL) ctx.portion = workspace() == W::Setup ? PanelContext::Portion::RunSettings :
                                                                     PanelContext::Portion::RunInformation;
    std::string diagnosis;
    if (ctx.portion == PanelContext::Portion::RunInformation && core_.state() == S::ABORTED) {
      const auto* outcome = core_.session().outcome();
      if (outcome && outcome->result.status == RunStatus::ABORT_IO) {
        const auto& failure = save_failure_reason();
        diagnosis = failure.message + "\n" + failure.retained;
        ctx.recovery_message = diagnosis;
        ctx.recovery_folder = failure.temporary;
      }
    }
    auto& nav = core_.navigation;
    const bool landing = !preview && focused && nav && nav->pending && nav->to.screen == id && !w->Hidden;
    if (landing) {
      nav->seen = false;
      if (nav->to.kind == DestinationKind::SCREEN) nav->pending = false;
      if (nav->to.kind == DestinationKind::MESSAGE) {
        ImGui::TextWrapped("%s", nav->to.detail.c_str());
        if (ImGui::Button(core_.strings().tr("button.close"))) nav.reset();
      }
    }
    if (workspace() == W::Run && slot == 0) {
      if (vm.source == ViewSource::REPLAY && vm.head) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Beam timeline");
        ImGui::SameLine();
      } else ui::subheading("Beam timeline");
    }
    if (workspace() == W::Run && slot == 3 && id != I::TARGET_DETAIL) ui::subheading(title);
    if (workspace() == W::Run && slot < 4) run_view_menu(slot);
    adapter->draw(ctx);
    if (workspace() == W::Run && slot == 2)
      evidence_scrollbar_height_ = id == I::RESOURCES ? 0.f : ui::table_scrollbar_height(id == I::EVENTS ? "##events" : "##tracks");
    if (landing && nav && nav->pending && !nav->seen && nav->to.kind != DestinationKind::MESSAGE) {
      nav->to.kind = DestinationKind::MESSAGE;
      nav->to.detail += " " + std::string(core_.strings().tr("navigation.unavailable"));
    }
    if (ctx.truth_drawn) ++report_.truth_badges;  // The plot legend identifies simulated positions.
    ImGui::PopID();
  }
  end_pane();
}
}  // namespace sim::gui
