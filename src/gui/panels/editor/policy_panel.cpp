// SPDX-License-Identifier: MIT
#include "app/plugin_table.hpp"
#include "gui/app/widgets.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/panels/editor/policy_panel.hpp"

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <imgui.h>

#include "gui/panels/editor/panel_common.hpp"
#include "core/registry/ids.hpp"
#include "gui/app/navigation_ui.hpp"
#include "gui/panels/editor/policy_view.hpp"
#include "gui/panels/editor/screen_rows.hpp"
#include "gui/panels/editor/band_editor.hpp"
#include "gui/panels/editor/ui_util.hpp"

namespace sim::gui {

namespace editor_panels {
namespace {

constexpr std::string_view kSlotLabel[] = {K("editor_panels.policy.slot_l1"), K("editor_panels.policy.slot_l2"),
                                           K("editor_panels.policy.slot_l3")};
constexpr std::string_view kEmptyLabel[] = {K("editor_panels.policy.empty_l1"), K("editor.policy.host_dispatch"),
                                            K("editor.policy.no_l3")};

class PolicyPanel final : public Panel {
 public:
  void draw(PanelContext& ctx) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

 private:
  Restore bookmark() override { return remember(show_reference_, edit_reference_, last_layer_); }
  void slots(PanelContext& ctx, const ScreenFrame& f, const ed::PolicyModel& m);
  void verdict(PanelContext& ctx, const ScreenFrame& f);

  FieldStates states_;
  AutoOpen open_;
  std::optional<ed::Slot> last_layer_;
  bool show_reference_ = false;
  bool edit_reference_ = false;
};

void PolicyPanel::slots(PanelContext& ctx, const ScreenFrame& f, const ed::PolicyModel& m) {
  const Strings& str = ctx.str;
  ed::EditorService& e = *f.screens.editor;
  const auto select_slot = [&](ed::Slot slot, const std::string* id) {
    last_layer_ = slot;
    e.inspected_path = "component:" + std::to_string(static_cast<unsigned>(slot));
    if (f.screens.run_policy) {
      ed::PolicyModel next = m;
      if (id) {
        if (!next.choose(slot, *id)) return;
      } else {
        next.clear(slot);
      }
      UserEventArgs args;
      args.field = UserEventArgs::RunField::POLICY;
      args.policy_plugins = next.plugins();
      ctx.actions.raise(GuiEvent::EDIT_VALUE, args);
    } else {
      submit(ctx, e, id ? choose_edit(m, slot, *id) : clear_edit(m, slot));
    }
  };
  // REQ-GUI-037: a message on policy.plugins points at the slots.
  bool marked = false;
  std::string rules;
  for (const MessageMark& mk : f.view.marks) {
    if (mk.loc.field != nullptr && mk.loc.field->path == "policy.plugins") {
      marked = true;
      if (rules.find(mk.message->rule) == std::string::npos) rules += (rules.empty() ? "" : " ") + mk.message->rule;
    }
  }
  ImGui::BeginGroup();
  const bool paired = e.baseline_components.has_value();
  const auto layers = slot_views(m);
  const auto can_choose = [](const SlotView& slot) { return !slot.items.empty() && (!slot.locked || slot.owner); };
  auto preferred = paired ? last_layer_.value_or(ed::Slot::L2) : ed::Slot::L1;
  if (!can_choose(layers[static_cast<unsigned>(preferred)])) {
    const auto first = std::find_if(layers.begin(),layers.end(),can_choose);
    if (first != layers.end()) preferred = first->slot;
  }
  auto baseline = m;
  if (paired) baseline.load(*e.baseline_components);
  if ((paired && e.inspected_path.empty()) ||
      (f.env.navigation && f.env.navigation->pending && f.env.navigation->to.path == "policy.plugins"))
    e.inspected_path = "component:" + std::to_string(static_cast<unsigned>(preferred));
  if (ImGui::BeginTable("##slots",paired ? 3 : 2,ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Layer",ImGuiTableColumnFlags_WidthStretch,1);
    if (paired) ImGui::TableSetupColumn("Baseline A",ImGuiTableColumnFlags_WidthStretch,0.85f);
    ImGui::TableSetupColumn(paired ? "Candidate B" : "Component",ImGuiTableColumnFlags_WidthStretch,1.30f);
    ImGui::TableHeadersRow();
    for (const SlotView& sv : layers) {
      const auto k = static_cast<std::size_t>(sv.slot);
      ImGui::PushID(static_cast<int>(k));
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      const auto detail = "component:" + std::to_string(k);
      const auto name = std::string(str.tr(kSlotLabel[k]));
      const auto& layer_label = name;
      const bool selected_layer = selectable_wrapped("##layer",layer_label,false,
          ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap);
      const bool layer_focused = selected_layer || ImGui::IsItemFocused();
      if (layer_focused) {
        e.inspected_path = detail;
        last_layer_ = sv.slot;
      }
      tooltip_last_item(name + "\n" + str.tr(k == 0 ? "editor_tips.layer_one" : k == 1 ? "editor_tips.layer_two" : "editor_tips.layer_three"));

      if (paired) {
        ImGui::TableSetColumnIndex(1);
        const auto* a = baseline.chosen(sv.slot);
        const std::string baseline_label = a ? item_label(*a) : str.tr(kEmptyLabel[k]);
        text_wrapped(baseline_label);
        tooltip_last_item(baseline_label);
      }
      ImGui::TableSetColumnIndex(paired ? 2 : 1);
      const auto current = sv.chosen ? item_label(*sv.chosen) : std::string(str.tr(kEmptyLabel[k]));
      const std::string scope = f.screens.run_policy ? "This run only" : "Scenario";
      if (layer_focused)
        e.selected_cell = ed::SelectedSetupCell{detail,"component",scope,sv.chosen ? sv.chosen->alg_id : current};
      const bool fixed = !f.view.editable || (sv.locked && !sv.owner) || sv.items.empty();
      if (fixed) {
        if (f.view.editable) {
          ImGui::BeginDisabled();
          ui::value_combo("##item", current.c_str(), -FLT_MIN);
          ImGui::EndDisabled();
        } else text_wrapped(current);
      }
      else {
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool opened = ui::value_combo("##item", current.c_str());
        if (opened) {
          last_layer_ = sv.slot;
          e.inspected_path = detail;
          e.selected_cell = ed::SelectedSetupCell{detail,"component",scope,sv.chosen ? sv.chosen->alg_id : current};
          if (k != 0 && ImGui::Selectable(str.tr(kEmptyLabel[k]),!sv.chosen) && sv.chosen) select_slot(sv.slot,nullptr);
          for (const auto& item : sv.items) {
            const bool selected = sv.chosen && sv.chosen->alg_id == item.alg_id;
            if (ImGui::Selectable(item_label(item).c_str(),selected) && !selected && ctx.actions.commit_typed())
              select_slot(sv.slot,&item.alg_id);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
              const auto right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth();
              ImGui::SetNextWindowPos({right, ImGui::GetItemRectMin().y});
              ImGui::SetTooltip("%s", component_description(item).c_str());
            }
          }
          ImGui::EndCombo();
        }
        if (!opened && GImGui->NavId == ImGui::GetID("##item") && ImGui::IsWindowFocused()) {
          last_layer_ = sv.slot;
          e.inspected_path = detail;
          e.selected_cell = ed::SelectedSetupCell{detail,"component",scope,sv.chosen ? sv.chosen->alg_id : current};
        }
      }
      if (sv.locked && !sv.owner) {
        const auto owner = std::find_if(layers.begin(),layers.end(),[&](const auto& layer) {
          return layer.owner && layer.chosen && layer.chosen->alg_id == sv.chosen->alg_id;
        });
        if (owner != layers.end()) tooltip_last_item(str.fmt("editor_panels.policy.owned_by",
            {{"name",current},{"role",str.tr(kSlotLabel[static_cast<unsigned>(owner->slot)])}}));
      }
      else if (sv.items.empty() && f.view.editable)
        tooltip_last_item("No selectable component is registered for this layer.");
      else if (sv.chosen) tooltip_last_item(component_description(*sv.chosen));
      else tooltip_last_item(str.tr(k == 0 ? "editor_tips.empty_one" : k == 1 ? "editor_tips.empty_two" : "editor_tips.empty_three"));
      if (auto* nav = f.env.navigation; nav && nav->pending && sv.slot == preferred && nav->to.path == "policy.plugins") {
        reveal_last_item(*nav);
        if (!nav->pending && !fixed && nav->to.subfield == "choose-layer")
          ImGui::ActivateItemByID(ImGui::GetID("##item"));
      }
      ImGui::PopID();
    }
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    text_wrapped("Composed policy");
    if (paired) { ImGui::TableSetColumnIndex(1); text_wrapped(baseline.policy_name()); }
    ImGui::TableSetColumnIndex(paired ? 2 : 1);
    text_wrapped(m.policy_name());
    std::string composition_tip;
    for (const auto& slot : layers) {
      if (slot.locked && !slot.owner) continue;
      if (!composition_tip.empty()) composition_tip += " · ";
      const auto index = static_cast<std::size_t>(slot.slot);
      composition_tip += slot.chosen ? item_label(*slot.chosen) : str.tr(kEmptyLabel[index]);
    }
    tooltip_last_item(m.policy_name() + ": " + composition_tip);
    const auto* composition = f.view.form->find("policy.plugins");
    if (composition) {
      const auto row = key_row(f.view,*composition);
      if (!f.screens.run_policy && row.doc_value && f.view.editable) {
        const auto* restored = inherited_value(row,f.view.result);
        if (restored && restored->is_array()) {
          std::vector<std::string> components;
          for (const auto& value : restored->as_array()) if (value.is_string()) components.push_back(value.as_string());
          auto inherited = m;
          inherited.load(components);
          const auto link = "Use default policy (" + inherited.policy_name() + ")";
          if (paired && m.plugins() == inherited.plugins()) {
            const auto file = f.view.doc->file().filename().u8string();
            text_wrapped("Set in " + std::string(file.begin(), file.end()));
          }
          ui::same_line_if_fits(link.c_str());
          if (ui::link(link.c_str())) submit(ctx,*f.screens.editor,edit_of(row,FieldEdit::revert()));
          std::string help = "Restore the default components: ";
          for (const auto& slot : slot_views(inherited)) {
            if (slot.locked && !slot.owner) continue;
            const auto layer = static_cast<unsigned>(slot.slot);
            if (help.back() != ' ') help += " · ";
            help += (slot.chosen ? item_label(*slot.chosen) : std::string(str.tr(kEmptyLabel[layer]))) +
                    " (L" + std::to_string(layer + 1) + ")";
          }
          tooltip_last_item(help + ".");
        }
      }
    }
    ImGui::EndTable();
  }
  ImGui::EndGroup();
  if (marked) {
    ui::severity_mark(true);
    tooltip_last_item("Review the compatibility checks for these components.");
  }

}

void PolicyPanel::verdict(PanelContext& ctx, const ScreenFrame& f) {
  const Strings& str = ctx.str;
  const std::vector<const cfg::Message*> msgs = policy_messages(f.view);
  const std::vector<Rule11> fixes = rule11_messages(f.view);
  if (msgs.empty() && fixes.empty()) return;
  ImGui::SeparatorText(str.tr("editor_panels.policy.verdict"));
  tooltip_last_item("Checks whether these components and permissions can be used together.");
  std::set<std::string> unused;
  for (const cfg::Message* m : msgs) {
    const auto explanation = finding_text(*m,f.view,str);
    if (explanation.starts_with("Static revisit table settings of class ") && !unused.insert(explanation).second) continue;
    ImGui::PushID(m);
    text_colored(ui::text_color(m->error() ? ui::Tone::Error : ui::Tone::Warning), m->error() ? "Error" : "Warning");
    ImGui::SameLine();
    text_wrapped(explanation);
    for (const Rule11& fx : fixes) {
      if (fx.message != m || f.screens.run_policy) continue;
      if (ui::link("Policy permissions"))
        ctx.actions.reveal({ScreenId::POLICY,DestinationKind::FIELD,"radar_control.policy_may_change"});
    }
    ImGui::PopID();
  }
}

void PolicyPanel::draw(PanelContext& ctx) {
  ImGui::PushID("policy");
  ScreenFrame f = begin_screen(ctx);
  if (!f.ready) {
    states_.clear();
    ImGui::PopID();
    return;
  }
  if (!f.view.result && f.screens.editor->validating())
    f.view.result = f.screens.editor->displayed_validation();
  ed::PolicyModel m = loaded_policy(f.screens.editor->policy(), f.view);
  if (f.screens.run_policy && f.screens.editor->policy_override()) m.load(*f.screens.editor->policy_override());
  ImGui::SeparatorText("Components");
  slots(ctx, f, m);
  if (!f.screens.editor->validating()) verdict(ctx, f);

  auto env = f.env;
  if (f.screens.run_policy) env.editable = false;
  const auto active = m.plugins();
  auto groups = policy_groups(f.view, active);
  std::stable_partition(groups.begin(),groups.end(),[](const auto& g) { return !g.plugin.empty(); });
  for (const auto& id : active) {
    const auto name = core::registry::short_name(id);
    if (std::none_of(groups.begin(),groups.end(),[&](const auto& g) { return g.plugin == name; }))
      if (const auto* item = m.item(id)) ImGui::TextWrapped("%s has no parameters.",item_label(*item).c_str());
  }
  auto rows_for = [&](const RowGroup& g) {
    const bool inactive = !g.plugin.empty() && std::none_of(active.begin(),active.end(),[&](const auto& id) {
      return core::registry::short_name(id) == g.plugin;
    });
    if (inactive && f.screens.editor->baseline_components) return std::vector<KeyRow>{};
    std::vector<KeyRow> rows = build_rows(f.view, g);
    std::erase_if(rows,[&](const KeyRow& row) {
      return row.path.starts_with("models.ALG-") &&
             std::find(active.begin(),active.end(),row.path.substr(7)) == active.end() &&
             !(f.env.navigation && f.env.navigation->to.path == row.path);
    });
    std::erase_if(rows, [](const KeyRow& r) { return r.path == "policy.plugins"; });  // the slots above edit it
    std::erase_if(rows,[&](const KeyRow& row) {
      return row.path == "policy.admission_defer_max_us" && !m.chosen(ed::Slot::L3) && !row.highlighted() &&
             !(f.env.navigation && f.env.navigation->to.path == row.path);
    });
    return rows;
  };
  const auto hidden = [&](const KeyRow& row) {
    return row.field && row.field->layer == core::registry::Layer::kReference &&
           row.left_at_default() && !row.highlighted() && !(env.navigation && env.navigation->to.path == row.path);
  };
  ReferenceRows reference;
  std::vector<std::vector<KeyRow>> page_rows;
  for (const auto& group : groups) {
    auto& rows = page_rows.emplace_back(rows_for(group));
    for (const auto& row : rows) if (row.field && row.field->layer == core::registry::Layer::kReference)
      reference.count(hidden(row));
  }
  reference.controls(f, env.editable, show_reference_, edit_reference_);
  for (std::size_t i = 0; i < groups.size(); ++i) {
    const auto& g = groups[i];
    auto& rows = page_rows[i];
    if (!show_reference_) std::erase_if(rows,hidden);
    const bool inactive = !g.plugin.empty() && std::none_of(active.begin(),active.end(),[&](const auto& id) {
      return core::registry::short_name(id) == g.plugin;
    });
    for (auto& row : rows) {
      row.inactive_policy = inactive;
      row.locked = !edit_reference_ && row.field && row.field->layer == core::registry::Layer::kReference;
    }
    if (rows.empty()) continue;
    const std::size_t marks = group_marks(f.view, g);
    std::string title = g.title;
    if (!g.plugin.empty()) {
      std::string component;
      for (const auto& row : rows) {
        if (row.field) component = parameter_component(*row.field, m);
        if (!component.empty()) break;
      }
      if (component.empty()) component = "settings of a component that is not installed";
      else if (inactive && rows.front().field && rows.front().field->element) {
        const auto& owners = rows.front().field->element->item;
        if (owners.size() == 1 && !m.item(owners.front())) component += " (not installed)";
      }
      auto cls = g.cls;
      if (cls == "aircraft") cls = "Aircraft";
      title = std::string(inactive ? "Unused policy settings · " : "Policy parameters · ") + component +
          (cls.empty() ? "" : " · " + cls);
    }
    std::string label = title;
    if (marks > 0) label += "  " + count_text(marks,"finding","findings");
    label += "###" + g.title;
    const bool plugin_form = g.kind == GroupKind::PLUGIN || g.kind == GroupKind::PLUGIN_CLASS;
    if (plugin_form && !inactive) ImGui::SetNextItemOpen(true, ImGuiCond_Once);
    if ((f.env.navigation && f.env.navigation->pending && requested_group(f, g)) || open_.opens(g.title, marks > 0)) ImGui::SetNextItemOpen(true);
    if (!ui::disclosure(label.c_str())) continue;
    if (plugin_form && ImGui::IsItemToggledOpen()) ImGui::SetScrollHereY(0.f);
    if (inactive) text_wrapped("These settings do not affect this run.");
    if (plugin_form && f.screens.run_policy && !f.screens.protected_inputs) {
      const bool supplied = f.view.doc->standard_origin();
      text_wrapped(ctx.str.tr(supplied ? "editor_panels.status.source_parameters_copy" :
                                          "editor_panels.status.source_parameters_file"));
      const char* change = supplied ? "Save scenario copy..." : "Choose Scenario file";
      if (ui::link(change) && ctx.actions.commit_typed()) {
        if (supplied) f.screens.editor->requested_parameter_copy = rows.front().path;
        else ctx.actions.reveal({ScreenId::POLICY, DestinationKind::SECTION, "policy"});
      }
      tooltip_last_item(supplied ? "Save an editable copy of this example." : "Switch the policy editor to the scenario file.");
    }
    reveal_header(f, g);
    ImGui::PushID(g.title.c_str());
    if (plugin_form && f.screens.protected_inputs) {
      text_wrapped("Parameters are fixed in this comparison.");
      if (ImGui::Button("Edit parameters in a scenario copy...")) {
        const auto& selected = f.screens.editor->inspected_path;
        const auto match = std::find_if(rows.begin(), rows.end(), [&](const auto& row){ return row.path == selected; });
        f.screens.editor->requested_parameter_copy = match == rows.end() ? rows.front().path : match->path;
      }
    }
    if (g.plugin == "edf" && !g.cls.empty()) {
      draw_static_bands(ctx,f,g.cls,env.editable && !f.screens.protected_inputs,states_);
      std::erase_if(rows,[](const KeyRow& row) {
        return row.field && (row.field->path == "alg.edf.*.band_edges_m" ||
            row.field->path == "alg.edf.*.k" || row.field->path == "alg.edf.*.period_us");
      });
    }
    RowTableOut out;
    if (!rows.empty()) draw_row_table("##rows", rows, states_, env, out);
    if (!f.screens.run_policy && g.section == "radar_control") {
      const auto fixes = rule11_messages(f.view);
      for (const auto& fix : fixes) {
        ImGui::PushID(fix.message);
        ImGui::BeginDisabled(!env.editable);
        if (ImGui::Button("Add required permissions")) submit(ctx,*f.screens.editor,rule11_edit(*fix.message));
        ImGui::EndDisabled();
        if (env.navigation && env.navigation->pending && env.navigation->to.path == "radar_control.policy_may_change" &&
            &fix == &fixes.front())
          reveal_last_item(*env.navigation);
        tooltip_last_item("Allow the selected policy to change the settings required by this component.");
        ImGui::PopID();
      }
    }
    submit_edits(ctx, *f.screens.editor, rows, out);
    ImGui::PopID();
  }
  ImGui::PopID();
}

bool PolicyPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  return k == PanelShortcut::COPY && copy_selected_cell(ctx);
}

}  // namespace
}  // namespace editor_panels

namespace panels {

std::unique_ptr<Panel> make_policy_panel() { return std::make_unique<editor_panels::PolicyPanel>(); }

}  // namespace panels
}  // namespace sim::gui
