// SPDX-License-Identifier: MIT
// The settings form generated from the embedded configuration schema (CH13 13.2.2, REQ-GUI-029), headless: one field
// per schema element with the widget of the type-to-widget table, the input rules (int64 and the EQ-13-023 unit input
// of _us keys, the float64 from_chars rule, enumerations, patterns, TOML values), the marks shown next to a field
// (unit, range, default, defining chapter), the immediate range mark CFG_RANGE (the verdict itself
// comes from the validation, 13.3.4), the [models] variant lists, the registry item "info" window, the per-kind target
// and group forms of 13.2.1 and the field a validation message points at (REQ-GUI-037).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/messages.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "core/serial/toml_tree.hpp"
#include "gui/editor/scenario_doc.hpp"

namespace sim::gui::editor {

namespace reg = sim::core::registry;

// Rows of the 13.2.2 type table.
enum class FieldKind : std::uint8_t {
  INT,          // integer box (unit input for _us keys)
  FLOAT,        // text box, from_chars
  BOOL,         // check box
  ENUM,         // list, schema order, "(default)" on the default
  STRING,       // text box, schema pattern
  ARRAY,        // list editor (add, delete, move), one field of the element type per element
  TABLE,        // field editor: name + TOML value rows, the whole as one inline table
  BREAKPOINTS,  // two-column table (t_us, value)
  MACRO_LIST,   // element fields as columns
  TURN_LIST,
  SET_LIST,
  ANY,          // TOML text box
};
std::string_view to_token(FieldKind k) noexcept;

// The three editor screens and the elements none of them shows.
enum class Screen : std::uint8_t { SCENARIO, SETTINGS, POLICY, NONE };
std::string_view to_token(Screen s) noexcept;

// A column of a breakpoints, macro-list, turn-list or set-list table.
struct Column {
  std::string name;
  FieldKind kind = FieldKind::ANY;
  std::vector<std::string> options;  // ENUM
  bool unit_input = false;           // integer-us column
};

struct FieldSpec {
  const cfg::Element* element = nullptr;     // nullptr only for the element field of an ARRAY
  const cfg::TypeSpec* type = nullptr;       // the schema type this field edits (owned by the schema)
  std::string path;                          // schema path ("track_class.*.dwells")
  FieldKind kind = FieldKind::ANY;
  bool unit_input = false;                   // int64 key with the _us suffix: EQ-13-023 input, seconds shown next to it
  std::shared_ptr<const FieldSpec> item;     // ARRAY: the field of one element (row T of the table)
  std::vector<std::string> options;          // ENUM: values in schema order
  std::optional<std::size_t> default_option; // ENUM: index of the default value
  std::vector<Column> columns;               // BREAKPOINTS, MACRO_LIST, TURN_LIST, SET_LIST
  std::string unit;                          // "-" when none
  std::string range;                         // range text, "" = none
  std::string default_text;                  // canonical TOML text, "" when there is no unconditional default
  bool declaration_required = false;         // no default of any kind and not optional
  std::string doc;                           // defining chapter
  Screen screen = Screen::NONE;
  bool hidden = false;                       // written by the recorder only (meta.resolution, meta.generator, ...)
  std::size_t section_order = 0;             // 0-based row of the CH10 10.2.1 section table
  reg::Layer layer = reg::Layer::kReference; // schema layer (CH10 10.1.7): the 13.2.2 default view and REFERENCE lock
};

// The sections of the CH10 10.2.1 table in its order (the top-level keys of a scenario file; the SCENARIO section tree
// of 13.2.1).
std::span<const std::string_view> section_rows() noexcept;

// Result of a field entry: the TOML value, or the string-table key of the error shown next to the field.
struct FieldInput {
  bool ok = false;
  serial::TomlValue value;
  std::string_view error_key;
};

// The immediate mark of 13.2.2 (an out-of-range value may be typed): red border and the rule token.
struct RangeMark {
  bool out_of_range = false;
  std::string_view rule;  // "CFG_RANGE" when out_of_range
};

struct FieldMatch {
  const FieldSpec* field = nullptr;
  std::string cls;  // the class segment of a CLASS key
};

// Where a validation message points (REQ-GUI-037): the field, and for element fields the element of the document.
struct FieldLocation {
  const FieldSpec* field = nullptr;    // nullptr for a key of the "unknown keys" list (13.3.3)
  bool unknown_key = false;            // the row of the unknown-keys list is the field to highlight
  std::string cls;
  std::optional<Section> section;
  std::optional<std::size_t> element;  // file index in the document
  std::string field_path;              // element-relative field ("segments.alt_m") or the concrete path
};

class FormModel {
 public:
  explicit FormModel(const cfg::Schema& schema);

  // One field per schema element, in schema order (REQ-GUI-029 walks them all).
  std::span<const FieldSpec> fields() const noexcept { return fields_; }
  const FieldSpec* find(std::string_view schema_path) const;
  FieldMatch match(std::string_view concrete_path) const;
  // Fields of a screen that the screen shows (not hidden), in section-table order then schema order.
  std::vector<const FieldSpec*> screen_fields(Screen s) const;
  // Target or group fields that kind allows (CH10 10.3.1 kind matrix; 10.3.7 aircraft group fields and
  // the fields a group passes to its members), element-relative names in schema order.
  std::vector<const FieldSpec*> kind_fields(Section s, std::string_view kind) const;

  // REQ-GUI-037: the input field of a message path; nullopt for "-" and for paths no field matches.
  std::optional<FieldLocation> locate(std::string_view message_path, const ScenarioDoc& doc) const;

 private:
  const cfg::Schema* schema_;
  std::vector<FieldSpec> fields_;
};

// Reads the text typed into a field (13.2.2 input rule). The text is never trimmed.
FieldInput parse_field_text(const FieldSpec& f, std::string_view text);
// A table field from its rows (name, TOML text of the value): names of bare-key characters only (CH10 10.1.1).
FieldInput build_table(std::span<const std::pair<std::string, std::string>> rows);
// The display text of a value in a field (13.2.2 display: integer as is, float64 shortest round trip, true / false,
// the token, the string, one-line arrays, canonical TOML for tables and any).
std::string display_text(const FieldSpec& f, const serial::TomlValue& v);
// The range mark of a value: range (or the class range of cls); arrays element by element and their len; strings by
// the schema pattern.
RangeMark range_mark(const FieldSpec& f, const serial::TomlValue& v, std::string_view cls);

std::string_view new_id_error(const FormModel& form, std::string_view id);

// [models] variant list of one registry item (13.2.2): the default variant first, then the others in registry order.
struct VariantChoice {
  std::string name;
  bool is_default = false;
  bool selectable = false;        // ACTIVE and implemented
  std::string_view reason_key;    // string-table key of why it cannot be chosen; empty when selectable
  reg::VariantClass cls = reg::VariantClass::kStandard;  // registry class of the variant (00 0.6.3)
};
struct ModelField {
  const reg::Entry* entry = nullptr;
  bool declaration_required = false;  // the default variant is undecided (an explicit selection is required)
  std::vector<VariantChoice> choices;
};
ModelField model_field(const reg::Entry& e);
// The 13.2.2 label of a registry variant class: the string-table key of "experimental" or "validation"; empty for a
// STANDARD variant.
std::string_view class_label_key(reg::VariantClass c) noexcept;
// Every MDL and ALG item with variants, ID byte order (the [models] keys of the registry).
std::vector<const reg::Entry*> model_items(const reg::Registry& r);

// Tokens of the registry "info" window (13.2.2): role, result impact, basis, status.
std::string_view to_token(reg::Role r) noexcept;
std::string_view to_token(reg::ResultImpact r) noexcept;
std::string_view to_token(reg::Basis b) noexcept;
std::string_view to_token(reg::Status s) noexcept;

// Class tables of 13.2.2: adds [track_class.<name>] to the document (with inherit = parent when given, else
// dwells = 1, the registry value of a new class, so that the table is declared), or removes it.
EditResult add_class(ScenarioDoc& doc, std::string_view name, std::string_view parent);
EditResult delete_class(ScenarioDoc& doc, std::string_view name);

}  // namespace sim::gui::editor
