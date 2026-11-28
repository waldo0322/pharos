// SPDX-License-Identifier: MIT
// tests/unit/gui_editor_panels/panels_fixture.hpp: fixtures of the editor-screen tests: a ShellActions that also
// carries the editor link (and, when asked, applies EDIT_VALUE to the editor as the state machine does in EDIT and
// READY), a headless Dear ImGui + ImPlot context, a deploy root of its own, and the TV-SCN-012 inputs of
// REQ-GUI-008 / 037 (CH13 13.3.4) that are GUI inputs.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>
#include <implot.h>

#include "gui/app/panel.hpp"
#include "gui/editor/editor_service.hpp"
#include "gui/panels/editor/editor_link.hpp"
#include "unit/gui_editor/editor_test_util.hpp"

namespace eptest {

namespace fs = std::filesystem;
using namespace edtest;

class LinkedActions final : public sim::gui::ShellActions, public sim::gui::editor_panels::EditorLink {
 public:
  explicit LinkedActions(ed::EditorService* e, bool apply_edits = true) : editor_(e), apply_(apply_edits) {}
  void raise(GuiEvent e, const UserEventArgs& a) override;
  void set_speed(std::int64_t) override {}
  void set_truth_shown(bool) override {}
  void set_selection(std::vector<sim::TrackId>, std::vector<std::int64_t>) override {}
  void open_screen(sim::gui::ScreenId id) override { opened.push_back(id); }
  void copy_text(std::string exact) override { copies.push_back(std::move(exact)); }
  sim::gui::editor_panels::EditorScreens editor_screens() override;

  std::vector<GuiEvent> events;
  std::vector<UserEventArgs> args;
  std::vector<sim::gui::ScreenId> opened;
  std::vector<std::string> copies;
  fs::path template_folder = repo_root() / "scenarios";

 private:
  ed::EditorService* editor_;
  bool apply_;
};

// A Dear ImGui and ImPlot context without a window or renderer: one full-size window per frame.
class HeadlessUi {
 public:
  explicit HeadlessUi(float width = 900.0f, float height = 1400.0f);
  ~HeadlessUi();
  HeadlessUi(const HeadlessUi&) = delete;
  HeadlessUi& operator=(const HeadlessUi&) = delete;
  void frame(const std::function<void()>& body);
  void mouse_at(float x, float y) { ImGui::GetIO().AddMousePosEvent(x, y); }
  // A left click at (x, y): move, press, release, one frame each.
  void click(float x, float y, const std::function<void()>& body);
  void type(const char* utf8) { ImGui::GetIO().AddInputCharactersUTF8(utf8); }

 private:
  ImGuiContext* ctx_ = nullptr;
  ImPlotContext* plot_ = nullptr;
};

// A deploy root of its own: presets/ copied from the tree, scenarios/ empty.
fs::path own_root(std::string_view name);
// An editor over that root (test registry, test plug-ins, no thread, no debounce).
ed::EditorConfig config_at(const fs::path& root);
// Opens the file and polls until the validation is done.
void open_settled(ed::EditorService& e, const fs::path& file, std::int64_t& wall_us);
// Applies the queued screen edits as EDIT_VALUE does and waits for the validation.
void apply_settled(ed::EditorService& e, std::int64_t& wall_us);

// One expected validation message of a TV-SCN-012 row (CH10 10.5.2 stage, rule, the row's key); an empty path where
// CH10 names none. field: the input the message frames (REQ-GUI-037) when it is not the input of the path, written
// "preset:<name>" for the row of that preset in the preset list.
struct Tv012Message {
  cfg::Stage stage = cfg::Stage::kS1;
  std::string rule;
  std::string path;
  std::string field;
};

// The TV-SCN-012 rows that are GUI inputs and pass S0 (#7 - #17, #20; CH13 REQ-GUI-008), as edits of SCN-ARC-SINGLE,
// with the messages of stages S0 - S2 each gives.
struct Tv012Row {
  std::string id;
  std::function<void(std::string&)> edit;
  std::function<void(const fs::path& root)> presets;  // edits of the deploy root's presets
  std::vector<Tv012Message> messages;                 // the expected multiset of (stage, rule, path) through S2
};
std::vector<Tv012Row> tv012_s1_s3_rows();

// The TV-SCN-012 rows that stage S3 decides (#20 - #22), as edits of SCN-ARC-SINGLE, with every message through S3
// (CH10 10.5.2 rule table and the TV-SCN-012 table) and the input each frames: a target check names the target's path
// target[t1] (10.5.3) and frames the name input of that target, target[t1].name.
std::vector<Tv012Row> tv012_s3_rows();

}  // namespace eptest
