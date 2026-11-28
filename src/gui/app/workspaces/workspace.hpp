// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstdint>
#include <utility>
#include <optional>
#include <string>
#include "gui/model/screen_id.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui {
enum class Workspace { Setup, Run, Results, Compare };
constexpr std::array workspace_names{"Setup", "Run", "Results", "Compare"};
constexpr Workspace default_workspace(GuiState state) {
  if (state == GuiState::COMPARE) return Workspace::Compare;
  if (state == GuiState::FINISHED || state == GuiState::ABORTED) return Workspace::Results;
  if (engine_alive(state) || state == GuiState::REPLAY) return Workspace::Run;
  return Workspace::Setup;
}
constexpr bool can_browse(Workspace workspace, GuiState state) {
  if (workspace == Workspace::Run)
    return engine_alive(state) || run_display_state(state) || state == GuiState::REPLAY || state == GuiState::COMPARE;
  if (workspace == Workspace::Compare) return !engine_alive(state) && state != GuiState::REPLAY;
  if (workspace == Workspace::Results) return !engine_alive(state);
  return true;
}
enum class Evidence { Current, Saved, Baseline, Candidate };
struct Location {
  Workspace workspace = Workspace::Setup;
  Evidence evidence = Evidence::Current;
  std::string folder;
  std::optional<ScreenId> page;
  bool files = false;
  bool checks = false;
  bool operator==(const Location&) const = default;
};
// Serials distinguish unsaved documents and successive runs at the same destination.
enum class SourceKind { Landing, EditableScenario, LiveRun, RetainedRun, SavedFolder, Recording, PairSide };
struct WorkspaceSource {
  SourceKind kind = SourceKind::Landing;
  std::uint64_t serial = 0;
  std::string scenario_path, folder;
  Evidence side = Evidence::Current;
  std::string baseline_folder, candidate_folder;
  bool operator==(const WorkspaceSource&) const = default;
};
struct Eligibility {
  bool enabled = true;
  std::string reason;
  static Eligibility unavailable(std::string reason) { return {false, std::move(reason)}; }
};
enum class FrameCommand { NewScenario, OpenScenario, Save, SaveAs, Start, Stop, PauseResume,
                          StepObservation, StepEvent, StepTracking, StepSelectedTrack };
struct CommandState {
  bool visible = false;
  Eligibility availability;
};
// The view borrows the source's data for this draw only. Never retain it across frames.
struct WorkspaceFrame {
  Location location;
  WorkspaceSource source;
  ViewModel view;
};
struct WorkspaceNavigation {
  virtual ~WorkspaceNavigation() = default;
  virtual WorkspaceSource source() const = 0;
  virtual WorkspaceFrame frame() const = 0;
  virtual bool select(const WorkspaceSource& owner, Selection selection) = 0;
  virtual bool set_viewpoint(const WorkspaceSource& owner, bool analyst) = 0;
  virtual Eligibility eligibility(Workspace destination) const = 0;
  virtual CommandState command(FrameCommand command) const = 0;
  virtual bool invoke(FrameCommand command) = 0;
  virtual void browse(Workspace destination) = 0;
  virtual void open_side(Evidence side, Workspace destination, bool files) = 0;
  virtual void select_side(Evidence side) = 0;
  // Call before changing a local tab or row that opens a destination.
  virtual void remember_location() = 0;
  virtual void history_move(bool forward) = 0;
};
constexpr int max_panes = 8;
struct WorkspaceLayout {
  std::array<ScreenId, max_panes> views{ScreenId::GANTT, ScreenId::PPI, ScreenId::TRACKS, ScreenId::TARGET_DETAIL,
                                       ScreenId::RESOURCES, ScreenId::EVENTS, ScreenId::B_SCOPE, ScreenId::C_SCOPE};
  unsigned visible = 15;
  int expanded = -1;
  int focus = 0;
  bool keep = false;
};
}  // namespace sim::gui
