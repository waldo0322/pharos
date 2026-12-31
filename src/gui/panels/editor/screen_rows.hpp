// SPDX-License-Identifier: MIT
// Configuration fields grouped by their owning Setup destination. The audit reuses these groups.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "gui/panels/editor/key_rows.hpp"
#include "gui/editor/setup_pages.hpp"

namespace sim::gui::editor_panels {

// 13.2.2 default view of a form field (class cls for a CLASS key): an EXPERIMENT-layer key, a key the document sets,
// or a key a validation message of the last result names.
bool default_view_field(const EditorView& v, const ed::FieldSpec& f, std::string_view cls);

enum class GroupKind : std::uint8_t {
  PLAIN,         // the fields of one section
  CLASS,         // [track_class.<c>] (13.2.2 class tables)
  MODELS,        // [models] keys: variant lists (13.2.2)
  PLUGIN,        // [alg.<s>] (13.2.3 plug-in parameter forms)
  PLUGIN_CLASS,  // [alg.<s>.<c>]
  ELEMENT,       // one [[target]] or [[target_group]] element (13.2.1 kind forms)
  UNKNOWN,       // keys the schema does not know (13.3.3)
};

struct RowSpec {
  const ed::FieldSpec* field = nullptr;  // nullptr: unknown key
  std::string cls;
  std::string unknown_path;              // the unknown key as the document holds it
};

struct RowGroup {
  GroupKind kind = GroupKind::PLAIN;
  std::string section;                   // top-level key ("radar", "track_class", "target")
  std::size_t section_order = 0;         // row of the CH10 10.2.1 table (0-based)
  bool reference_lock = false;           // Require an explicit unlock to edit reference fields.
  std::string title;                     // Visible group heading.
  std::string cls;                       // CLASS, PLUGIN_CLASS
  std::string plugin;                    // PLUGIN, PLUGIN_CLASS: the configuration prefix s of alg.<s>
  std::optional<ed::Section> element_section;  // ELEMENT
  std::size_t element = 0;
  std::string kind_value;                // ELEMENT: the element's kind
  ed::SetupPage page = ed::SetupPage::None;
  std::vector<RowSpec> specs;
};

std::vector<KeyRow> build_rows(const EditorView& v, const RowGroup& g);
// The number of validation messages that point into the group (the group header shows it).
std::size_t group_marks(const EditorView& v, const RowGroup& g);

// SETTINGS (13.2.2): the SETTINGS fields in section order, CLASS keys once per class of track_classes(); with
// v.show_all every field, else the default view (default_view_field) with the REFERENCE lock.
std::vector<RowGroup> settings_groups(const EditorView& v);
// POLICY (13.2.3): [policy], [plugins], the [models] keys of ALG items and of the common variants, and the
// [alg.<s>] forms of the chosen plug-ins and of every plug-in table the document sets.
std::vector<RowGroup> policy_groups(const EditorView& v, std::span<const std::string> chosen_alg_ids);
// Preset list, authored flight entities and unsupported input paths.
std::vector<RowGroup> scenario_groups(const EditorView& v);

// The kind of an element ("" when it has none).
std::string element_kind(const ed::ScenarioDoc& doc, ed::Section s, std::size_t i);
// "<name>" of an element, else "#<index>".
std::string element_label(const ed::ScenarioDoc& doc, ed::Section s, std::size_t i);

}  // namespace sim::gui::editor_panels
