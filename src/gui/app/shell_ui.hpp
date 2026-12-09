// SPDX-License-Identifier: MIT
// Workspace frame, panel adapters and per-workspace layout state. Engine events go through ShellCore.
#pragma once

#include <array>
#include <deque>
#include <memory>
#include <map>
#include <vector>
#include "gui/app/workspaces/workspace.hpp"
#include <string>

#include "gui/app/panel.hpp"
#include "gui/model/engine_rate.hpp"
#include "gui/model/screen_id.hpp"
#include "gui/model/session.hpp"
#include "gui/model/shell_core.hpp"

struct HWND__;
struct ImFont;

namespace sim::gui {

// 13.1.5: screen scale = DPI / 96 x session.font_scale; text 16 px x scale; Dear ImGui and ImPlot sizes scaled too.
void apply_style(unsigned dpi, double font_scale, Theme theme);

class ShellUi : public WorkspaceNavigation {
 public:
  // Scripted windows use injected native pickers. Their ImGui dialogs follow the ordinary UI path.
  // layout_saved: layout.ini exists, so the default layout of 13.2.0 is built only if it lacks the dock space.
  ShellUi(ShellCore& core, HWND__* hwnd, bool script_mode, bool layout_saved);

  void draw(unsigned dpi);           // between ImGui::NewFrame and ImGui::Render
  void reset_layout();
  CommandState command(FrameCommand command) const override;
  bool invoke(FrameCommand command) override;
  WorkspaceSource source() const override;
  WorkspaceFrame frame() const override { return {location_, source(), panel_view()}; }
  bool select(const WorkspaceSource& owner, Selection selection) override;
  bool set_viewpoint(const WorkspaceSource& owner, bool analyst) override;
  Eligibility eligibility(Workspace destination) const override;
  void select_side(Evidence side) override;
  void remember_location() override;
  std::string window_name(ScreenId id) const;
  Workspace workspace() const { return location_.workspace; }
  void browse(Workspace workspace) override;
  void history_move(bool forward) override;
  void open_results(std::string folder);
  std::function<std::optional<std::string>()> results_picker;
  bool script_explorer = false;
  std::function<std::optional<std::string>()> save_picker;
  void open_side(Evidence side, Workspace workspace, bool files) override;
  void show_run_view(int slot, ScreenId id);
  bool session_changed() noexcept;   // theme, text size or recent files changed since the last call
  bool style_changed() noexcept;     // theme or text size changed: apply_style again

  // What the last frame drew (self-test checks).
  struct FrameReport {
    std::array<bool, kScreenCount> submitted{};  // window begun this frame
    std::array<bool, kScreenCount> docked{};     // in the dock space
    std::array<unsigned, kScreenCount> dock_node{};  // dock node ID (0 if floating)
    std::array<bool, kScreenCount> visible{};
    std::array<std::string, kScreenCount> windows{};
    Workspace workspace = Workspace::Setup;
    Evidence evidence = Evidence::Current;
    std::string source_folder;
    int truth_badges = 0;
    std::string scene_text;
    std::string stop_confirmation;
    std::optional<std::array<float, 2>> setup_button_center;
    std::optional<std::array<float, 2>> busy_button_center;
    std::optional<std::array<float, 2>> change_policy_center;
    std::optional<std::array<float, 2>> clear_override_center;
    std::array<bool, max_panes> visible_slots{};
    bool status_bar = false;
    std::string status_text;
    std::array<bool, 3> waiting_regions{};
    bool replay_bar = false;   // the replay controls were drawn (REPLAY)
  };
  const FrameReport& report() const noexcept { return report_; }
  bool screen_open(ScreenId id) const noexcept { return report_.submitted[static_cast<std::size_t>(id)]; }

 private:
  bool screen_available(ScreenId id, GuiState state) const;
  void completed_run_picker(bool trigger, bool baseline);
  void setup_scene();
  std::string configured_run_identity(std::string_view status = {}) const;
  void start_action();
  void setup_workspace();
  void run_workspace();
  void results_workspace();
  void compare_workspace();
  void workspace_row();
  void exit_and_history(bool alongside);
  std::string current_pair_panel_;
  bool replacing_pair() const;
  bool showing_pair_outcome() const;
  void return_to_pairs();
  bool viewpoint_visible_ = false;
  unsigned notice_menu_id_ = 0;
  void draw_viewpoint();
  bool can_return_to_edit() const;
  const char* named_return() const;
  std::optional<std::size_t> parent_entry() const;
  void replay_recovery();
  void return_to_parent();
  void pause_playback();
  Eligibility location_eligibility(const Location& location) const;
  std::string side_folder(Evidence side) const;
  void setup_actions();
  void run_actions();
  void results_actions();
  void compare_actions();
  void synchronize();
  void visit(Location next);
  void pick_results();
  void begin_trial();
  void trial_actions();
  bool comparable_result();
  void pick_pair();
  void register_layout_settings();
  std::string folder() const;
  Panel& panel_adapter(int slot, ScreenId screen, std::string* instance = nullptr);
  bool has_retained_side(const Location& destination) const;
  ViewModel panel_view() const;
  mutable std::deque<LiveViewBuilder> retained_builders_;  // Nested map requests share the frame, each with its own wedges.
  std::string pane_id(int slot) const;
  void panel(int slot, ScreenId id, const char* title = nullptr, bool preview = false);
  bool begin_pane(int slot, const char* title);
  void end_pane();
  void show_page(std::optional<ScreenId> page);
  WorkspaceLayout& layout() { return layouts_[static_cast<int>(workspace())]; }
  void layout_changed();
  void recent_results();
  void recent_scenarios(bool menu);
  void run_view_menu(int slot);
  void step_menu();
  void open_selection_history();
  void primary_hit();
  void close_child();
  bool compact() const;
  bool narrow() const;
  void focus_screen(ScreenId id);
  void pick_scenario();
  std::filesystem::path last_save_directory_;
  std::string pending_save_path_;
  void acknowledge_replay_cancel(const std::string& path, bool failed, bool canceled, std::string_view refusal = {});
  std::string replay_exit_message_, replay_exit_path_;
  std::optional<std::string> pick_scenario_save(std::string id = {});
  void save_scenario(bool save_as);
  void save_copy_dialog();
  bool save_copy_requested_ = false;
  bool center_save_copy_ = false;
  std::array<char, 256> copy_id_{};
  void template_dialog();
  void run_preferences();
  bool template_requested_ = false;
  void scene_line(std::string_view line);
  void record_text(std::string_view line);
  void menu_bar();
  void dock_space();
  void dialogs();
  void about();
  void keyboard();
  void raise(GuiEvent e, UserEventArgs a = {});

  struct Place {
    Location location;
    WorkspaceSource source;
    Evidence selected_side = Evidence::Baseline;
    Selection selection;
    bool truth_shown = false;
    Time seek_us = -1;
    std::uint64_t seek_epoch = 0;
    std::string focused_instance;
    ScreenId focused = ScreenId::SCENARIO;
    std::optional<Navigation> navigation;
    std::string window;
    unsigned widget = 0;
    float scroll_x = 0, scroll_y = 0;
    WorkspaceLayout layout;
    bool run_info = false, map_drawer = false, checks_drawer = false;
    std::optional<replay::ReplayBookmark> recording;
    std::optional<Time> pair_time;
    std::vector<Panel*> panels;
    std::vector<Panel::Restore> restore_panels;
    struct Scroll { unsigned window; float x, y; };
    std::vector<Scroll> scrolls;

  };
  Place place() const;
  Place bookmark();
  std::vector<Panel*> frame_panels_;
  void restore(const Place& place);
  ShellCore& core_;
  HWND__* hwnd_;
  bool script_mode_;
  Location location_;
  Evidence selected_side_ = Evidence::Baseline;
  std::uint64_t document_serial_ = 0, run_serial_ = 0;
  struct FolderFacts {
    std::string saved, label, scenario, policy, seed, number, level, status, result_hash;
    std::optional<std::int64_t> duration_us;
    Eligibility inputs, replay;
    bool replay_checked = false;
  };
  mutable std::map<std::string, FolderFacts> folder_facts_;
  std::map<std::string, std::pair<std::filesystem::file_time_type, std::string>> recent_titles_;
  struct SaveFailureReason {
    std::string message;
    std::string retained;
    std::string temporary;
  };
  const SaveFailureReason& save_failure_reason();
  bool open_directory(std::string_view directory);
  std::optional<SaveFailureReason> failed_save_;
  const FolderFacts& folder_facts(const std::string& path, bool verify_replay = false) const;
  std::array<WorkspaceLayout, 4> layouts_;
  std::optional<Place> origin_, pending_focus_, previous_frame_;
  std::array<std::array<std::optional<Place>, 4>, 2> side_visits_;
  std::map<std::string, Place> resize_focus_;
  struct TrialPlace { Place report; std::vector<Place> back, forward; };
  std::vector<TrialPlace> trial_places_, suspended_children_;
  std::vector<Place> back_, forward_, origin_back_, origin_forward_;
  GuiState last_state_ = GuiState::EMPTY;
  std::size_t history_index_ = 0;
  std::map<std::string, std::unique_ptr<Panel>> panels_;
  std::string focused_instance_;
  ScreenId focused_ = ScreenId::SCENARIO;
  bool legacy_ini_ = false;
  bool run_info_ = false;
  bool map_drawer_ = false;
  bool checks_drawer_ = false;
  bool next_settings_ = false;
  bool shortcuts_ = false;
  bool linked_playback_ = false;
  bool example_busy_ = true;
  float scale_ = 1;
  std::string shape_;
  unsigned root_ = 0;
  std::array<unsigned, max_panes> nodes_{};
  std::optional<int> focus_slot_;
  bool about_open_ = false;
  bool focus_help_ = false;
  bool about_version_copied_ = false;
  bool session_changed_ = false;
  bool style_changed_ = false;
  bool popup_open_ = false;
  std::optional<FolderFacts> previous_collision_;
  bool refocus_collision_ = false;
  std::map<std::pair<unsigned, ScreenId>, float> evidence_splits_;
  std::optional<ScreenId> last_split_tab_;
  bool dragging_evidence_ = false;
  std::string last_run_shape_;
  float last_divider_y_ = -100.f;
  float evidence_scrollbar_height_ = 0.f;
  bool resource_details_ = false;
  bool automatic_run_region_ = false;
  bool run_regions_tight() const;
  void run_region_choices(bool menu);
  bool run_slot_visible(int slot);
  unsigned last_split_root_ = 0;
  runctl::EngineRateMeter rate_;
  FrameReport report_;
};

}  // namespace sim::gui
