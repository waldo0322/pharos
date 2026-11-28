// SPDX-License-Identifier: MIT
// What the three editor screens draw the same way: the head of the screen (the editor link, the editor view of the
// frame, the widget environment, and the status lines: not connected, no scenario, read only, the state of the last
// validation), the submission of the edits of a row table, and Ctrl+C for the selected cell.
#pragma once

#include <optional>
#include <span>
#include <string>
#include <unordered_map>

#include "gui/app/panel.hpp"
#include "gui/panels/editor/editor_link.hpp"
#include "gui/panels/editor/field_widgets.hpp"
#include "gui/panels/editor/screen_rows.hpp"

namespace sim::gui::editor_panels {

struct ScreenFrame {
  EditorScreens screens;
  EditorView view;
  WidgetEnv env;
  bool ready = false;  // an editor with an open scenario
};

// Draws the head lines and returns the frame; ready is false (and nothing more should be drawn) without an editor or
// an open scenario.
ScreenFrame begin_screen(PanelContext& ctx);

// Turns the edits of a row table into queued document edits (field_input.hpp submit()).
inline constexpr char supplied_read_only[] =
    "Supplied examples are read-only. Use Save scenario copy... to keep changes in a file.";

struct ReferenceRows {
  unsigned visible = 0;
  unsigned hidden = 0;
  void count(bool hidden_by_default);
  void controls(const ScreenFrame& frame, bool editable, bool& show, bool& unlock) const;
};

bool requested_group(const ScreenFrame& f, const RowGroup& group);
void reveal_header(const ScreenFrame& f, const RowGroup& group);

void submit_edits(PanelContext& ctx, ed::EditorService& e, std::span<const KeyRow> rows, const RowTableOut& out);

// 13.3.4, choosing a message moves to its input field: a group (section, class table, element) opens when a validation
// message starts to point into it; the user may close it again.
class AutoOpen {
 public:
  // True in the frame in which group id goes from no message to some message.
  bool opens(const std::string& id, bool marked);

 private:
  std::unordered_map<std::string, bool> marked_;
};

// Copies the exact content of the selected Setup cell. Active text selection belongs to the input.
bool copy_selected_cell(PanelContext& ctx);

}  // namespace sim::gui::editor_panels
