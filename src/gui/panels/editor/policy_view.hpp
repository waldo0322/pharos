// SPDX-License-Identifier: MIT
// Headless part of the POLICY screen (CH13 13.2.3): the three slots over the editor's policy model loaded with the
// document's policy.plugins, the slot edits, the messages that decide whether the combination is allowed (CFG_PLUGIN,
// CFG_COMBINATION; the GUI does not judge it, 13.2.3), the "add that item" fix of combination rule 11, and the rows of
// the PluginMeta table.
#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gui/editor/policy_model.hpp"
#include "gui/model/strings.hpp"
#include "gui/panels/editor/key_rows.hpp"

namespace sim::gui::editor_panels {

// policy.plugins of the document, else of C, else the schema default (the list the slots show).
std::vector<std::string> document_plugins(const EditorView& v);
// A copy of the editor's model with the slots of document_plugins().
ed::PolicyModel loaded_policy(const ed::PolicyModel& base, const EditorView& v);

struct SlotView {
  ed::Slot slot = ed::Slot::L1;
  const ed::SlotItem* chosen = nullptr;  // nullptr: empty (L2 host NP-EDF, L3 every confirmed track accepted)
  bool locked = false;                   // filled by an item that takes more than one layer (13.2.3: it locks them)
  bool owner = false;                    // the lowest layer of that item: the slot that changes or clears it
  std::span<const ed::SlotItem> items;   // REQ-GUI-049: ACTIVE, registered and taking this layer, ALG ID order
};
std::array<SlotView, 3> slot_views(const ed::PolicyModel& m);

// "ALG-EDF-v1  <title>" (13.2.3).
std::string item_label(const ed::SlotItem& it);
std::string component_description(const ed::SlotItem& item);
std::string parameter_component(const ed::FieldSpec& field, const ed::PolicyModel& model);

// The slot edits (13.2.3): choosing an item fills every slot it takes, clearing a slot clears every slot of its item;
// both write policy.plugins in plug-in order.
ed::DocEditFn choose_edit(ed::PolicyModel m, ed::Slot s, std::string alg_id);
ed::DocEditFn clear_edit(ed::PolicyModel m, ed::Slot s);

// The messages of the last validation about the policy: CFG_PLUGIN, CFG_COMBINATION, and every message whose path is
// in [policy], [plugins] or [alg.*].
std::string finding_text(const cfg::Message& message, const EditorView& view, const Strings& strings, bool compact_pair = false);
std::vector<const cfg::Message*> policy_messages(const EditorView& v);

// CFG_COMBINATION rule 11 (a token of requires_may_change missing from radar_control.policy_may_change) with the
// tokens the "add that item" button writes.
struct Rule11 {
  const cfg::Message* message = nullptr;
  std::vector<std::string> missing;
};
std::vector<Rule11> rule11_messages(const EditorView& v);
// The edit of the button (editor model add_may_change: the validated list plus the missing tokens).
ed::DocEditFn rule11_edit(const cfg::Message& m);

// Component details use the resolved configuration only after the check of the current document finishes.
std::optional<ed::MetaRow> component_details(const ed::PolicyModel& model, std::string_view alg_id, const EditorView& v,
                                            const cfg::Schema& schema, bool validating);

// The PluginMeta table (13.2.3 list order): (string-table key of the field name, value text).
std::vector<std::pair<std::string_view, std::string>> meta_table(const ed::MetaRow& m, const Strings& str);

}  // namespace sim::gui::editor_panels
