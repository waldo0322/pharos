// SPDX-License-Identifier: MIT
// Headless part of the value inputs of the editor screens (CH13 13.2.2 type table): which widget a field gets, how a
// cell of a structured editor reads its text, the first value of a new list element, and the edits the screens queue
// on the scenario document. The Dear ImGui drawing is field_widgets.hpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gui/app/panel.hpp"
#include "gui/editor/editor_service.hpp"
#include "gui/panels/editor/key_rows.hpp"

namespace sim::gui::editor_panels {

// The input of one field, a row of the 13.2.2 table.
enum class Widget : std::uint8_t {
  INT_BOX,           // int64: integer box
  UNIT_BOX,          // int64 key with the _us suffix: unit input (EQ-13-023), seconds (EQ-13-020) next to it
  FLOAT_BOX,         // float64: text box, from_chars rule
  CHECK_BOX,         // bool
  LIST,              // enum{...}: list in schema order, "(default)" on the default
  VARIANT_LIST,      // a [models] key: the variant list of the registry item (13.2.2 [models] bullet)
  TEXT_BOX,          // string: text box, the schema pattern as a range mark
  LIST_EDITOR,       // array<T>: add, delete, move; one input of row T per element
  FIELD_EDITOR,      // table: (field name, TOML value) rows, the whole as one inline table
  TWO_COLUMN_TABLE,  // breakpoints: (t_us, value) rows
  COLUMN_TABLE,      // macro-list, turn-list, set-list: element fields as columns
  TOML_BOX,          // any: one TOML 1.0 value
};
std::string_view to_token(Widget w) noexcept;
// models_key: the field is a [models] key (its enum lists the variants of a registry item).
Widget widget_of(const ed::FieldSpec& f, bool models_key) noexcept;
Widget widget_of(const KeyRow& r) noexcept;

// A change a widget made this frame.
struct FieldEdit {
  enum class Op : std::uint8_t { NONE, SET, REVERT };
  Op op = Op::NONE;
  TomlValue value;
  static FieldEdit set(TomlValue v) { return {Op::SET, std::move(v)}; }
  static FieldEdit revert() { return {Op::REVERT, {}}; }
};

// The document edit of a row: set or revert a key, an element field or an unknown key.
ed::DocEditFn edit_of(const KeyRow& r, FieldEdit e);
// Queues an edit and raises EDIT_VALUE with an empty key (gui_editor_core: the state machine applies it in rows 5 and
// 10 only, so REQ-GUI-006 holds). False, and nothing queued, outside EDIT and READY.
bool submit(PanelContext& ctx, ed::EditorService& e, ed::DocEditFn fn);

// The text of a cell of a structured editor (a list element or a table column) read by the rule of its kind: integer
// (unit input for _us columns), float64 (from_chars), bool, enum value, string, or one TOML value.
struct CellInput {
  bool ok = false;
  TomlValue value;
  std::string_view error_key;  // string-table key when !ok
};
std::optional<std::string> ungroup_number(std::string_view text);
CellInput parse_cell(const ed::Column& c, std::string_view text);
// The column of the element field of an ARRAY (the T row of the table).
ed::Column item_column(const ed::FieldSpec& item);
// The text a cell shows for a value (13.2.2 display of its kind).
std::string cell_text(const ed::Column& c, const TomlValue& v);

// The first value of a new element (13.2.2 adding an element): 0, 0.0, false, the first enum value, "", the last
// element's value for other kinds (an empty inline table when there is none).
TomlValue new_element(const ed::Column& c, const TomlValue* last);
// A new breakpoint row after the last one: (t_last + 1 s, value_last), or (0, 0.0).
TomlValue new_breakpoint(const TomlValue* last);

// List editor operations on an array value (out-of-range indices leave it unchanged).
TomlValue with_element(const TomlValue& array, std::size_t i, TomlValue v);
TomlValue without_element(const TomlValue& array, std::size_t i);
TomlValue swapped(const TomlValue& array, std::size_t i, std::size_t j);
TomlValue appended(const TomlValue& array, TomlValue v);

}  // namespace sim::gui::editor_panels
