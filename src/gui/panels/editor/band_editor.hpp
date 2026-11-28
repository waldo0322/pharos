// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include "gui/app/navigation_ui.hpp"
#include <cmath>
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"
#include "gui/display/input_parse.hpp"
#include "gui/panels/editor/panel_common.hpp"
#include "gui/panels/editor/ui_util.hpp"

namespace sim::gui::editor_panels {

// A Static band is one row in the editor and three parallel arrays in the file.
inline ed::DocEditFn band_edit(std::array<std::string,3> paths, std::array<TomlValue,3> values) {
  return [paths = std::move(paths), values = std::move(values)](ed::ScenarioDoc& doc) {
    auto next = doc;
    for (std::size_t col = 0; col < paths.size(); ++col) {
      auto result = next.set(paths[col],values[col]);
      if (!result.ok()) return result;
    }
    const bool changed = next.revision() != doc.revision();
    doc = std::move(next);
    return ed::EditResult{ed::EditError::NONE,changed};
  };
}

inline CellInput parse_band_number(const ed::Column& column, std::string text) {
  const auto first = text.find(',');
  if (first != text.npos) {
    const auto start = text.starts_with('-') ? 1u : 0u;
    const auto decimal = text.find_first_of(".eE");
    const auto end = decimal == text.npos ? text.size() : decimal;
    if (first <= start || first - start > 3 || first >= end) return {};
    for (auto comma = first; comma < end; comma += 4) {
      if (text[comma] != ',' || comma + 4 > end ||
          text.find_first_not_of("0123456789", comma + 1) < comma + 4) return {};
    }
    if (text.find(',',end) != text.npos) return {};
    std::erase(text,',');
  }
  return parse_cell(column,text);
}

inline void draw_static_bands(PanelContext& ctx, const ScreenFrame& f, std::string_view cls,
                              bool editable, FieldStates& states) {
  auto& editor = *f.screens.editor;
  constexpr std::array fields{"alg.edf.*.band_edges_m","alg.edf.*.k","alg.edf.*.period_us"};
  std::array<KeyRow,3> rows;
  std::array<std::string,3> paths;
  std::array<TomlValue,3> arrays;
  std::size_t count = 0;
  for (std::size_t c = 0; c < fields.size(); ++c) {
    const auto* spec = f.view.form->find(fields[c]);
    if (!spec || !spec->item) return;
    rows[c] = key_row(f.view,*spec,cls);
    paths[c] = rows[c].path;
    const auto* value = effective_value(rows[c]);
    arrays[c] = value && value->is_array() ? *value : TomlValue::array();
    count = std::max(count,arrays[c].as_array().size());
  }
  const auto number = [](const TomlValue& value) {
    return value.is_float() ? value.as_float() : value.is_int() ? static_cast<double>(value.as_int()) : 0.0;
  };
  const auto number_label = [&](const TomlValue& value) {
    if (value.is_int()) return grouped_integer(value.as_int());
    if (!value.is_float()) return copy_text(value);
    const auto v = value.as_float();
    if (std::abs(v) < 9e18 && std::trunc(v) == v) return grouped_integer(static_cast<std::int64_t>(v));
    return plain_number(v);
  };
  auto& selection = states.at(paths[0]).selected_entry;
  selection = count ? std::min(selection,count-1) : 0;
  {
  WholeTableRows whole("##bands", !editable);
  if (ImGui::BeginTable("##bands",4,ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("Band",ImGuiTableColumnFlags_WidthFixed,ImGui::CalcTextSize("Band").x);
    ImGui::TableSetupColumn("Range from–to (m)",ImGuiTableColumnFlags_WidthStretch,1.5f);
    ui::table_column("Dwells per look",false);
    ImGui::TableSetupColumn("Revisit period (s)",ImGuiTableColumnFlags_WidthStretch,1.45f);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (int column = 0; column < 4; ++column) {
      ImGui::TableSetColumnIndex(column);
      ImGui::TableHeader(ImGui::TableGetColumnName(column));
      if (column == 2) ImGui::SetItemTooltip("%s", ctx.str.tr("detail.series.k_tip"));
    }
    for (std::size_t i=0; i<std::max<std::size_t>(1,count); ++i) {
      ImGui::PushID(static_cast<int>(i));
      ImGui::TableNextRow();
      whole.row();
      ImGui::TableSetColumnIndex(0);
      if (editable && count > 1) {
        if (ui::selected_row(std::to_string(i+1).c_str(),i==selection)) selection=i;
      } else ImGui::TextUnformatted(std::to_string(i+1).c_str());
      for (std::size_t c=0; c<fields.size(); ++c) {
        ImGui::TableSetColumnIndex(static_cast<int>(c+1));
        ImGui::PushID(paths[c].c_str());
        const auto& values = arrays[c].as_array();
        const auto* value = i<values.size() ? &values[i] : nullptr;
        const std::string exact = value ? copy_text(*value) : "";
        auto& state = states.at(paths[c] + "[" + std::to_string(i) + "]");
        const std::string displayed = value ? (c == 2 ? plain_number(number(*value)/1e6) : number_label(*value)) : "";
        const ImGuiID widget = ImGui::GetID("##value");
        const bool pending = ctx.actions.typed_edit && ctx.actions.typed_edit->owner.widget == widget;
        if (!state.active && !pending && (state.synced != exact || state.text != displayed)) {
          state.text = displayed;
          state.synced = exact;
        }
        const std::string cell = "value[" + std::to_string(i) + "]";
        auto* nav = f.env.navigation;
        const bool jump = nav && nav->pending && nav->to.path==paths[c] &&
            (nav->to.subfield=="["+std::to_string(i)+"]" || (nav->to.subfield.empty() && i==0));
        if (editable) {
          ImGui::SetNextItemWidth(-FLT_MIN);
          if (input_text("##value","Enter value",state.text)) {
            if (!ctx.actions.typed_edit || ctx.actions.typed_edit->owner.widget == widget || ctx.actions.commit_typed()) {
              TypedEdit draft{{ScreenId::POLICY,DestinationKind::FIELD,paths[c]}};
              draft.owner.widget = widget;
              CellInput parsed;
              if (c == 2) {
                const auto us = display::parse_us_input(state.text + " s");
                if (us.ok) parsed = {true, TomlValue::integer(us.value), {}};
              } else parsed = parse_band_number(item_column(*rows[c].field->item),state.text);
              if (parsed.ok && i <= values.size()) {
                auto updated = arrays[c];
                if (i==values.size()) updated.as_array().push_back(parsed.value);
                else updated.as_array()[i] = parsed.value;
                draft.apply = [&editor,&actions=ctx.actions,path=paths[c],updated] {
                  editor.queue_edit([path,updated](ed::ScenarioDoc& doc){ return doc.set(path,updated); });
                  actions.raise(GuiEvent::EDIT_VALUE,{});
                };
              }
              ctx.actions.typed_edit = std::move(draft);
            }
          }
          state.active = ImGui::IsItemActive();
          if (pending && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ctx.actions.typed_edit.reset();
            state.text = displayed;
          } else if (pending && ImGui::IsItemDeactivatedAfterEdit()) ctx.actions.commit_typed();
        } else {
          const auto range = c == 0 && value ? displayed + (i+1 < values.size() ? " – " + number_label(values[i+1]) : " and above") : displayed;
          selectable_wrapped("##value",range.empty() ? "—" : range,false);
          if (editor.selected_cell && editor.selected_cell->field==paths[c] && editor.selected_cell->cell==cell)
            ui::fill_selected_row();
        }
        if (jump) {
          reveal_last_item(*nav);
          if (!editable) ImGui::SetNavCursorVisible(false);
        }
        if (jump || ImGui::IsItemClicked() || ImGui::IsItemFocused()) {
          selection=i;
          editor.inspected_path=paths[c];
          editor.selected_cell=ed::SelectedSetupCell{paths[c],cell,source_text(rows[c],f.view.result,ctx.str),exact};
        }
        auto tip = field_tip(rows[c],ctx.str,f.env.registry);
        if (!editable) {
          const auto source = source_text(rows[c],f.view.result,ctx.str);
          tip += f.screens.protected_inputs ? "\nA's scenario · " + source : "\nSource: " + source;
        }
        tooltip_last_item(tip);
        if (pending && ctx.actions.typed_edit && !ctx.actions.typed_edit->apply) {
          text_wrapped("Enter a valid number.");
          if (ui::link("Discard change")) { ctx.actions.typed_edit.reset(); state.text = displayed; }
        }
        if (editable && !c) {
          const auto& edges=arrays[0].as_array();
          text_muted(f.env.theme,i+1<edges.size() ? "to " + number_label(edges[i+1]) : "and above");
        }
        ImGui::PopID();
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  }
  if (!editable) return;
  const bool aligned = std::all_of(arrays.begin(),arrays.end(),[count](const auto& a){return a.as_array().size()==count;});
  if (!aligned) text_wrapped("Complete the missing cells to align the range bands.");
  ImGui::BeginDisabled(!aligned || count>=16);
  const bool add = ImGui::Button("Add band");
  ImGui::EndDisabled();
  tooltip_last_item(count>=16 ? "The table holds up to 16 bands." : "Append a range band with its dwells and revisit period.");
  ui::same_line_if_fits("Delete band");
  ImGui::BeginDisabled(!aligned || count<=1);
  const bool remove = ImGui::Button("Delete band");
  ImGui::EndDisabled();
  tooltip_last_item(count<=1 ? "Keep at least one band." : "Remove the selected band and its values.");
  if ((add || remove) && ctx.actions.commit_typed()) {
    for (std::size_t c=0;c<arrays.size();++c) {
      if (const auto* latest = editor.doc()->find(paths[c]); latest && latest->is_array()) arrays[c] = *latest;
      if (arrays[c].as_array().size() != count) return;
      auto& values=arrays[c].as_array();
      if (remove) {
        values.erase(values.begin()+selection);
        if (c == 0 && selection == 0) values.front() = TomlValue::real(0.);
      }
      else if (c==0) values.push_back(TomlValue::real(count ? number(values.back())+1.0 : 0.0));
      else values.push_back(count ? TomlValue(values.back()) : TomlValue::integer(c==1 ? 1 : 1000000));
    }
    if (submit(ctx,editor,band_edit(paths,arrays)) && add) selection=count;
  }
}
} // namespace sim::gui::editor_panels
