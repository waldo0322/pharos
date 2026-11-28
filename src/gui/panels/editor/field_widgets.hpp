// SPDX-License-Identifier: MIT
// Dear ImGui inputs of the editor screens: one widget per row of the CH13 13.2.2 type table, the immediate CFG_RANGE
// mark, the frame of a field a validation message points at (REQ-GUI-037), the registry "info" window, and the key-row
// table of 13.2.1 (path, value input, unit, resolved value with its layer, revert).
//
// Text boxes keep what the user types until it is committed (Enter or leaving the box); a commit that does not read by
// the field's input rule stays in the box with its error. A box refills from the document when the document changes
// while the box is not being edited.
#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/registry/registry.hpp"
#include "gui/model/session.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/editor/field_input.hpp"
#include "gui/panels/editor/key_rows.hpp"

namespace sim::gui::editor_panels {

// What a widget keeps between frames.
struct FieldState {
  std::string text;                   // the text box as typed
  std::string synced;                 // the value text the box was filled from
  std::string_view error_key;         // input error of the typed text (13.2.2 input rule)
  std::vector<std::string> cells;     // structured editors: one text per cell, row-major
  std::string cells_synced;           // canonical text of the value the cells were filled from
  std::string_view cell_error_key;
  bool active = false;                // one of the field's text inputs was being edited in the last frame
  std::size_t selected_entry = 0;     // array member affected by the move and delete actions
};

// The states of one screen, by row path.
class FieldStates {
 public:
  FieldState& at(const std::string& key) { return map_[key]; }
  void clear() noexcept { map_.clear(); }

 private:
  std::unordered_map<std::string, FieldState> map_;
};

struct WidgetEnv {
  ShellActions* actions = nullptr;
  ed::EditorService* editor = nullptr;
  Navigation* navigation = nullptr;
  ScreenId screen = ScreenId::SCENARIO;
  const Strings* str = nullptr;
  Theme theme = Theme::DARK;
  float scale = 1.0f;
  bool editable = false;
  const core::registry::Registry* registry = nullptr;  // [models] variant lists and the info window
  std::string_view source;            // provenance of the value this widget displays
};

// The input of a row (its 13.2.2 widget); returns the edit made this frame.
FieldEdit draw_value(const KeyRow& r, FieldState& st, const WidgetEnv& env);

// The registry "info" window of an item (13.2.2): ID, title, role, result impact, basis, deviation (PRM), verification
// status (VS), citation keys, approximation.
void model_information(const core::registry::Entry& model, const Strings& str);
void draw_registry_info(const core::registry::Entry& e, const Strings& str);

struct RowTableOut {
  std::vector<std::pair<std::size_t, FieldEdit>> edits;  // row index, edit
};
// The key rows of 13.2.1 and 13.2.2 as one table: path (the 13.2.2 marks in its tooltip), the value input with its
// unit, the resolved value with the layer that set it, the revert button. Rows that fail the filter are skipped.
void draw_row_table(const char* id, std::span<const KeyRow> rows, FieldStates& states, const WidgetEnv& env,
                    RowTableOut& out, std::string_view filter = {});

}  // namespace sim::gui::editor_panels
