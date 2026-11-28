// SPDX-License-Identifier: MIT
// Screen interface of the application shell (CH13 13.2). Each of the seventeen screens of 13.2.0 is one Panel. The
// shell creates one Panel per screen through make_screen_panel(), opens the screen's window (title from the string
// table, window ID = screen ID), shows it only in the states
// of the 13.2.0 table, and calls draw() inside the window every frame. A screen reads only the view model and its
// own state, and acts only through ShellActions, so two view models (COMPARE) can be drawn side by side.
//
// Plugging a screen in: a unit gui_panel_<id> (id = screen ID in lower case, '-' -> '_', for example
// gui_panel_b_scope) builds the library pu_gui_panel_<id> and defines
//     std::unique_ptr<sim::gui::Panel> sim::gui::panels::make_<id>_panel();
// cmake/units/gui_shell.cmake links every such library that is configured and generates the table; the screens that
// have none get the placeholder. Header-only, so screen libraries do not depend on the shell's window code.
#pragma once

#include "gui/app/workspaces/workspace.hpp"
#include <cstdint>
#include <functional>
#include <tuple>
#include <memory>

#include "gui/model/screen_id.hpp"
#include "gui/model/session.hpp"
#include "gui/model/shell_actions.hpp"
#include "gui/model/strings.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui {

struct PanelContext {
  const ViewModel& vm;
  const Strings& str;      // English string table (13.5.3)
  ShellActions& actions;
  ScreenId id;             // this screen
  float scale = 1.0f;      // screen scale = DPI / 96 x session.font_scale (13.1.5); multiply pixel sizes by it
  bool truth_drawn = false;  // set by draw() when it drew a truth element: the shell adds the TRUTH badge (13.3.2)
  Theme theme = Theme::DARK;  // session.theme (13.4.3): the colour rules of every screen depend on it
  bool shell_run_controls = false;
  enum class Portion { Whole, ScenarioEditor, Preview, RunSettings, RunInformation, RecordedInputs } portion = Portion::Whole;
  bool read_only_report = false;
  bool linked_playback = false;
  WorkspaceNavigation* navigation = nullptr;
  bool final_timeline = false;
  bool full_timeline = false;
  std::string_view recovery_message, recovery_folder;
};

// Shortcuts the shell routes to the screen that has the keyboard focus (13.3.6).
enum class PanelShortcut : std::uint8_t {
  FOLLOW,  // F: follow the selected track
  FIT,     // Home: fit the view
  COPY,    // Ctrl+C: exact copy of the chosen cell or the value under the mouse (13.4.4)
  FILTER   // Ctrl+F: the screen's filter box
};

class Panel {
 public:
  using Restore = std::function<void()>;
  virtual ~Panel() = default;
  // Capture presentation choices on departure. The shell owns the panels for the lifetime of its history.
  virtual Restore bookmark() { return {}; }

  virtual void draw(PanelContext& ctx) = 0;
  virtual bool plot_shortcuts_visible() const { return true; }
  virtual bool on_shortcut(PanelShortcut, PanelContext&) { return false; }  // true when handled

 protected:
  template <typename... T>
  static Restore remember(T&... values) {
    return [dest = std::tie(values...), saved = std::make_tuple(values...)]() mutable { dest = saved; };
  }
};

std::unique_ptr<Panel> make_placeholder_panel(ScreenId id);  // src/gui/app/panels.cpp
std::unique_ptr<Panel> make_screen_panel(ScreenId id);       // generated panel table

}  // namespace sim::gui
