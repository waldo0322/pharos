// SPDX-License-Identifier: MIT
// The scenario document of the editor (CH13 13.2.1, 13.3.3): the scenario layer L3 of CH10 EQ-10-001 as a TOML tree,
// i.e. the keys read from the scenario file plus the keys the user set, minus the keys the user reverted. Values of
// the registry (L1) and of presets (L2) never enter it; the resolved value and the layer that set it come from the
// validation result (provenance.hpp). Render-thread object; the validation worker gets serialized bytes only.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/config/messages.hpp"
#include "core/config/path.hpp"
#include "core/serial/toml_tree.hpp"
#include "gui/model/strings.hpp"

namespace sim::gui::editor {

namespace cfg = sim::core::config;
using serial::TomlValue;

// The two arrays of tables of a scenario file (CH10 10.2.1).
enum class Section : std::uint8_t { TARGET, GROUP };
std::string_view section_key(Section s) noexcept;  // "target", "target_group"

enum class EditError : std::uint8_t {
  NONE,
  PATH,        // not the path grammar of CH10 10.1.3, or a target / group field without a selector
  VALUE,       // the text is not one TOML 1.0 value (CH10 10.1.3: the text of "x = <text>")
  NO_ELEMENT,  // the selector names no element or more than one, or the element index is out of range
  CONFLICT,    // a segment of the path is a value, not a table
};
std::string_view edit_error_key(EditError e) noexcept;  // string-table key (src/gui/strings/en_editor.toml)

struct EditResult {
  EditError error = EditError::NONE;
  bool changed = false;  // the document differs from before the call
  bool ok() const noexcept { return error == EditError::NONE; }
};

// Standard scenario IDs of CH10 10.6.1 (reserved, 10.2.2): SCN-BLAIR-T1 - T6, SCN-BLAIR-ALL, SCN-ARC-SINGLE,
// SCN-LOAD-BASE, SCN-LOAD-<n>, SCN-LOAD-W2-BASE, SCN-LOAD-W2-<n>, SCN-OVERLOAD-DEMO, SCN-DEMO-50AC.
bool is_standard_scenario_id(std::string_view id) noexcept;

inline bool is_resolved_scenario(const TomlValue& tree) {
  const auto* resolution = tree.find_path("meta.resolution");
  return resolution && resolution->is_string() &&
         (resolution->as_string() == "CONFIG" || resolution->as_string() == "FULL");
}

// An empty title leaves the file name as the caption in Recent scenarios.
inline std::string recent_scenario_title(const Strings& strings, const TomlValue& tree) {
  const auto* id = tree.find_path("meta.id");
  if (id && id->is_string() && !is_resolved_scenario(tree)) {
    if (const auto* title = supplied_example_title(strings, id->as_string())) return title;
    if (const auto* title = supplied_template_text(id->as_string())) return title;
  }
  const auto* stored = tree.find_path("meta.title");
  return stored && stored->is_string() ? stored->as_string() : std::string{};
}

// True when the TOML text has a comment (a '#' outside every string form of TOML 1.0).
bool has_toml_comment(std::string_view bytes) noexcept;

class ScenarioDoc {
 public:
  ScenarioDoc() = default;
  // A document from a parsed tree (the result of S0 of the file at path).
  ScenarioDoc(TomlValue tree, std::filesystem::path path, bool has_comments, bool from_run = false);

  // "New from template" (13.2.1): the template's tree with meta.id = new_id and logging.level = "L3"
  // (CH12 12.1a); never saved, its virtual path is the template's path.
  static ScenarioDoc from_template(const ScenarioDoc& tmpl, std::string_view new_id);

  const TomlValue& tree() const noexcept { return tree_; }
  const ScenarioDoc* saved_document() const { return saved_.get(); }
  std::uint64_t revision() const noexcept { return revision_; }

  // The saved file; empty while the document was never saved (13.3.4: then the virtual path is used).
  const std::filesystem::path& file() const noexcept { return file_; }
  // Path of the validation input: the saved file, else the template's path (13.3.4).
  const std::filesystem::path& base_path() const noexcept { return base_; }
  // After a successful save to path.
  void identify_copy(const std::string& id);
  void saved_as(const std::filesystem::path& path);

  // The opened file had comments; saving to the same path for the first time asks first (13.3.3).
  bool had_comments() const noexcept { return had_comments_; }
  bool comment_question_due(const std::filesystem::path& target) const;
  void comment_question_answered() noexcept { comments_confirmed_ = true; }
  // The opened file is a standard scenario (its meta.id is reserved) and has been edited: only "save as" with a new
  // meta.id is allowed (13.2.1).
  bool standard_edited() const noexcept { return standard_ && edited_; }
  bool standard_origin() const noexcept { return standard_; }
  // The opened file is a resolved file. It belongs to the record of a run, which no save may change.
  bool from_run() const noexcept { return from_run_; }

  // EDIT_VALUE: path of CH10 10.1.3 and the TOML text of one value.
  EditResult set_value(std::string_view path, std::string_view value_text);
  EditResult set(std::string_view path, TomlValue v);
  // "Revert to the inherited value" (13.2.1): removes the key (or table) from the scenario layer.
  EditResult revert(std::string_view path);
  // The scenario-layer value at path (selectors allowed); nullptr when the layer does not set it.
  const TomlValue* find(std::string_view path) const;

  std::string meta_id() const;
  std::vector<std::string> presets() const;            // meta.presets in order
  EditResult set_presets(const std::vector<std::string>& names);

  // Arrays of tables: elements are addressed by file index (the TargetId order of explicit targets, EQ-10-006).
  std::size_t element_count(Section s) const;
  const TomlValue* element(Section s, std::size_t i) const;
  // Appends {name = <new unique name>, kind = kind}; returns its index.
  std::size_t add_element(Section s, std::string_view kind);
  // Inserts a copy after element i with a new unique name (and, when the source declares one, a new id).
  EditResult duplicate_element(Section s, std::size_t i);
  EditResult delete_element(Section s, std::size_t i);
  // Moves element from to index to (the TargetId of explicit targets follows the order: the screen asks first).
  EditResult move_element(Section s, std::size_t from, std::size_t to);
  // A field of element i by its element-relative dotted path ("segments.alt_m").
  EditResult set_element_field(Section s, std::size_t i, std::string_view field, TomlValue v);
  EditResult revert_element_field(Section s, std::size_t i, std::string_view field);
  // The selector path of a field of element i: target[<name>].<field> when the element has a name of the selector
  // grammar that no other element has, else empty.
  std::string element_path(Section s, std::size_t i, std::string_view field) const;
  // The element a "target[<name>]" or "target_group[<name>]" selector names; nullopt unless exactly one.
  std::optional<std::size_t> element_by_name(Section s, std::string_view name) const;

  // Every leaf of the scenario layer as a configuration path (element fields as section[<index>].<field>), in tree
  // order. A leaf is a value that is not a table; an empty table is a leaf too.
  std::vector<std::string> leaf_paths() const;
  std::vector<std::string> changed_settings() const;
  EditResult restore_saved();
  const char* supplied_text(std::string_view field) const;

 private:
  TomlValue* element_mut(Section s, std::size_t i);
  TomlValue& elements_mut(Section s);
  EditResult resolve_target(const cfg::ConfigPath& p, TomlValue*& table, std::vector<std::string>& rest);
  std::string unique_name(Section s) const;
  void touch() noexcept;

  TomlValue tree_;
  std::shared_ptr<const ScenarioDoc> saved_;
  std::filesystem::path file_;
  std::filesystem::path base_;
  bool had_comments_ = false;
  bool comments_confirmed_ = false;
  bool standard_ = false;
  bool from_run_ = false;
  bool edited_ = false;
  std::uint64_t revision_ = 0;
};

// Stage S0 of one scenario file alone (13.3a.2 row 2, CH10 10.1.5): no preset is read. On success the document is
// the file's tree; otherwise log holds the S0 messages in the 10.5.3 form.
struct OpenResult {
  std::optional<ScenarioDoc> doc;
  cfg::ValidationLog log;
};
// rel_source: the <source> spelling of the file in messages (CH10 10.5.3).
OpenResult open_scenario(std::optional<std::string> bytes, std::filesystem::path path, std::string rel_source);

}  // namespace sim::gui::editor
