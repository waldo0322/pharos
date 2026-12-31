// SPDX-License-Identifier: MIT
// Headless key rows of the three editor screens (CH13 13.2.1 key rows, 13.2.2 form fields): for one configuration path
// of the scenario file, its schema field, the value of the scenario layer, the resolved value of C with the layer that
// set it (registry, preset:<name>, scenario), and the validation messages that point at it (13.3.4, REQ-GUI-037).
// Rows are built every frame from the editor model; their pointers are valid for that frame only (a new validation
// result or a document change replaces what they point into).
#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/messages.hpp"
#include "core/serial/toml_tree.hpp"
#include "gui/editor/editor_service.hpp"
#include "gui/editor/form_model.hpp"
#include "gui/editor/provenance.hpp"
#include "gui/editor/scenario_doc.hpp"
#include "gui/editor/validation.hpp"
#include "gui/model/gui_fsm.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::editor_panels {

namespace ed = sim::gui::editor;
namespace cfg = sim::core::config;
using serial::TomlValue;

// One validation message of the last result that points at a field of the document (13.3.4).
struct MessageMark {
  ed::FieldLocation loc;
  const cfg::Message* message = nullptr;
};

// What the three screens read of the editor model in one frame.
struct EditorView {
  const ed::ScenarioDoc* doc = nullptr;
  const ed::FormModel* form = nullptr;
  const ed::ValidationResult* result = nullptr;  // the last finished validation; nullptr before the first one
  std::vector<MessageMark> marks;                // message order
  std::vector<std::string> unknown_keys;         // 13.3.3 unknown-keys list of the document
  bool editable = false;                         // 13.3.1: the scenario changes in EDIT and READY only
  bool show_all = false;                         // 13.2.2 Show all of the SETTINGS form (set by that screen)

  const TomlValue* resolved_tree() const noexcept;  // C, or nullptr
};
EditorView make_view(const ed::EditorService& e, GuiState state);
EditorView make_view(const ed::ScenarioDoc* doc, const ed::FormModel& form, const ed::ValidationResult* result,
                     GuiState state, std::vector<std::string> unknown_keys = {});

struct KeyRow {
  std::string path;                       // the path shown and copied (CH10 10.1.3; elements by selector or index)
  const ed::FieldSpec* field = nullptr;   // nullptr: a key the schema does not know (13.3.3 unknown-keys list)
  std::string cls;                        // class segment of a CLASS key or a plug-in class key
  std::optional<ed::Section> section;     // element field: section and file index of the element
  std::size_t element = 0;
  std::string rel;                        // element-relative field ("arc.alt_m"); the path for other keys
  const TomlValue* doc_value = nullptr;   // the scenario layer's value; nullptr when the file does not set it
  const TomlValue* resolved = nullptr;    // the value of C; nullptr without C or when the key is not active
  const ed::KeyOrigin* origin = nullptr;  // the layer that set the resolved value
  std::vector<std::string> rules;         // rule tokens of the messages that point here, message order
  const TomlValue* file_value = nullptr;
  bool from_template = false;
  bool edited = false;
  bool new_entry = false;
  bool inactive_policy = false;
  bool error = false;                     // one of those messages is E-CFG
  bool locked = false;                    // a REFERENCE-layer field of the SETTINGS default view (13.2.2): read only
  bool inactive = false;                  // the selected variant does not use it: read only, its input can be removed

  bool highlighted() const noexcept { return !rules.empty(); }
  bool left_at_default() const noexcept {
    return !doc_value && (origin ? origin->layer == ed::LayerKind::REGISTRY : !resolved);
  }
  bool revertable() const noexcept { return doc_value != nullptr && !locked; }
};

// "track_class.*.dwells" with "aircraft" -> "track_class.aircraft.dwells" (the first "*" only).
std::string concrete_path(std::string_view schema_path, std::string_view cls);
// The element-relative name of a target or group field ("target.arc.alt_m" -> "arc.alt_m").
std::string_view element_relative(std::string_view schema_path) noexcept;

KeyRow key_row(const EditorView& v, const ed::FieldSpec& f, std::string_view cls = {});
KeyRow element_row(const EditorView& v, ed::Section s, std::size_t index, const ed::FieldSpec& f);
KeyRow unknown_row(const EditorView& v, std::string path);

// Case-sensitive filter of the SETTINGS box (Ctrl+F): a row passes when its path contains the text.
bool row_passes(const KeyRow& r, std::string_view filter) noexcept;

// The value the input shows: the scenario layer's, else the resolved one, else the schema default (the class
// default for a CLASS key); nullptr when there is none.
const TomlValue* effective_value(const KeyRow& r) noexcept;
const TomlValue* inherited_value(const KeyRow& row, const ed::ValidationResult* result);
std::optional<TomlValue> run_override_value(const ed::EditorService& editor, std::string_view path);
// The registry item of a [models] key ("models.MDL-RAD-LOOKCOMB-v1" -> "MDL-RAD-LOOKCOMB-v1"), else empty.
std::string_view models_item(const KeyRow& r) noexcept;
// Option text is scoped by model ID or setting path.
std::string_view variant_owner(const KeyRow& r) noexcept;

// Track classes the forms show (13.2.2 class tables): the predefined classes, the classes the document declares and
// the classes of C; predefined first, then byte order.
std::vector<std::string> track_classes(const EditorView& v);
// Classes with a [track_class.<c>] table in the document (byte order): the ones the screen can delete.
std::vector<std::string> declared_classes(const ed::ScenarioDoc& doc);

// ---- text (13.2.1, 13.2.2, 13.4.4)

// The value as the field shows it (13.2.2 display); canonical TOML text for unknown keys.
std::string value_text(const KeyRow& r, const TomlValue& v);
// The exact copy of a value: canonical TOML text (CH10 10.1.8 rule 4), the bytes config.resolved.toml holds.
std::string display_field_value(const KeyRow& row, const TomlValue& value);
std::string copy_text(const TomlValue& v);
// The layer of the resolved value: "registry", "preset:<name>" or "scenario" (tokens, not translated), the
// "inherited" mark of a class key received from the parent class, and the presets the scenario value replaced.
std::string layer_text(const KeyRow& r, std::span<const std::string> shadowed, const Strings& str);
// The presets of the scenario layer's meta.presets that set the same key (13.2.1: "the scenario value wins").
std::vector<std::string> shadowed_presets(const KeyRow& r, std::span<const ed::PresetLayer> presets);
// The marks next to a field (13.2.2): unit, range, extension range, default, defining chapter; one per line.
std::string field_label(const KeyRow& row, const Strings& str);
std::string preset_title(const ed::ValidationResult* result, std::string_view name);
std::string source_text(const KeyRow& row, const ed::ValidationResult* result, const Strings& str);
std::string unit_label(const ed::FieldSpec& field);
std::string field_tip(const KeyRow& row, const Strings& str, const core::registry::Registry* registry = nullptr);
std::string field_marks(const ed::FieldSpec& f, std::string_view cls, const Strings& str);
// The short status of the last validation for the screen head.
std::string validation_status(const EditorView& v, bool validating, const Strings& str);

}  // namespace sim::gui::editor_panels
