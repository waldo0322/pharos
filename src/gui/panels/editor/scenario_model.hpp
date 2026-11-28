// SPDX-License-Identifier: MIT
// Headless part of the SCENARIO screen (CH13 13.2.1): the target and group lists, the preset list order, "new from
// template", the target-check messages, and the time mapping of the preview (Algorithm 13.7 products, display only).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "gui/model/view_model.hpp"
#include "gui/panels/editor/key_rows.hpp"

namespace sim::gui::editor_panels {

// One row of the target or group list.
struct ElementRow {
  std::size_t index = 0;                // file index (the TargetId order of explicit targets, CH10 EQ-10-006)
  std::string name;
  std::string kind;
  std::optional<std::int64_t> target_id;  // explicit targets: the TargetId S2 gave (C), when validated
  std::size_t marks = 0;                  // validation messages that point into the element (REQ-GUI-037)
};
std::vector<ElementRow> element_rows(const EditorView& v, ed::Section s);

// The kinds an element can have (CH10 10.3 target kinds, 10.3.7 group kinds), from the schema's enum.
std::vector<std::string> element_kinds(const ed::FormModel& form, ed::Section s);

// The list with the element at from moved to to (both clamped; drag and the move buttons of the preset list).
std::vector<std::string> moved(std::vector<std::string> list, std::size_t from, std::size_t to);

// Messages about the content of a preset file that no input of the document holds (an element only the preset has,
// CFG_SECTION_NOT_ALLOWED; a key of the preset the schema does not know): the preset's row of the preset list is the
// field they frame (REQ-GUI-037).
// SPEC-GAP: 13.3.4 names only "the input of the configuration path"; such a path has none in the scenario editor.
struct PresetMark {
  std::string preset;               // the name in meta.presets
  std::vector<std::string> rules;   // message order
  bool error = false;
};
std::vector<PresetMark> preset_marks(const EditorView& v);

// The standard scenarios of CH10 10.6.1 that "new from template" offers (file stems, table order).
std::span<const std::string_view> standard_templates() noexcept;
// Those that exist in the folder, as paths.
std::vector<std::filesystem::path> available_templates(const std::filesystem::path& folder);
std::string_view template_name(const std::filesystem::path& file);
std::string_view template_description(const std::filesystem::path& file);
// Why a new meta.id cannot be used (string-table key), empty when it can: the meta.id pattern of the schema, and the
// standard IDs of CH10 10.6.1, which a user scenario may not take (CH10 10.2.2).
using ed::new_id_error;

// A target-check message (CH10 10.5.3 source target[<name>]#<TargetId>@<t_us>, 13.3.4) and the file index of the
// explicit target it names, when there is one.
struct TargetMessage {
  const cfg::Message* message = nullptr;
  std::optional<std::size_t> element;
};
std::vector<TargetMessage> target_messages(const EditorView& v);

// Preview (13.2.1): the index of the last trail point at or before t, nullopt before the first point or after the
// target's last point plus one grid step.
std::optional<std::size_t> trail_index_at(const PreviewTarget& p, Time t_us, Time grid_us);
// The preview's end time: run.end_us of C, else the last time of any series.
Time preview_end(const PreviewData& p, const TomlValue* c);
// The check grid step Delta_g: the internal constant scenario.check_grid_us of CH10 10.2.3 (50 000 us).
Time preview_grid() noexcept;

// Linear time-to-pixel mapping of the coverage bars.
struct TimeAxis {
  Time t0 = 0;
  Time t1 = 1;
  float x0 = 0.0f;
  float x1 = 1.0f;
  float x(Time t) const noexcept;
};

}  // namespace sim::gui::editor_panels
