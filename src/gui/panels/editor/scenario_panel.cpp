// SPDX-License-Identifier: MIT
#include "gui/app/widgets.hpp"
#include "gui/panels/editor/scenario_panel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <imgui.h>
#include <implot.h>
#include <implot_internal.h>

#include <pharos/geo.hpp>

#include "gui/display/coords.hpp"
#include "gui/app/navigation_ui.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/display/draw/theme_style.hpp"
#include "gui/display/number_text.hpp"
#include "gui/panels/editor/panel_common.hpp"
#include "gui/panels/editor/scenario_model.hpp"
#include "gui/panels/editor/screen_rows.hpp"
#include "gui/panels/editor/ui_util.hpp"

namespace sim::gui {

namespace editor_panels {
namespace {

constexpr const char* kReorderPopup = "Change target order?###reorder";

void east_ticks(ImPlotTicker& ticks, const ImPlotRange& range, float pixels, bool vertical,
                ImPlotFormatter format, void* data) {
  ImPlot::Locator_Default(ticks, range, pixels, vertical, format, data);
  if (ticks.TickCount() < 2 || pixels <= 0 || range.Size() <= 0) return;
  const double spacing = (ticks.Ticks.back().PlotPos - ticks.Ticks.front().PlotPos) / (ticks.TickCount() - 1);
  if (spacing <= 0) return;
  float widest = 0;
  for (const auto& tick : ticks.Ticks) widest = std::max(widest, tick.LabelSize.x);
  const double needed = (widest + ImGui::CalcTextSize("0").x) * range.Size() / pixels;
  double step = spacing;
  while (step < needed) step *= 2;
  if (step > spacing) for (auto& tick : ticks.Ticks)
    tick.ShowLabel = std::abs(std::remainder(tick.PlotPos, step)) < spacing * .01;
}

std::size_t idx(ed::Section s) { return s == ed::Section::TARGET ? 0u : 1u; }

std::string preset_value(const KeyRow& row, const TomlValue& value) {
  return display_field_value(row, value);
}

std::string_view aircraft_kind_name(std::string_view token) {
  if (token == "BLAIR-PRESET") return "Blair benchmark";
  if (token == "AIRCRAFT-SEGMENTS") return "Flight segments";
  if (token == "AIRCRAFT-RANDOM") return "Random flight";
  if (token == "AIRCRAFT-ARC") return "Constant-range arc";
  if (token == "AIRCRAFT") return "Aircraft";
  return token;
}

// Colours of the preview trails: the line colours of 13.4.3 for the theme, in palette order.
display::Color trail_color(std::size_t i, Theme t) {
  static constexpr display::Color kDark[] = {display::Color::SKY_BLUE, display::Color::ORANGE,
                                             display::Color::BLUISH_GREEN, display::Color::YELLOW,
                                             display::Color::REDDISH_PURPLE, display::Color::VERMILLION};
  static constexpr display::Color kLight[] = {display::Color::BLUE, display::Color::VERMILLION,
                                              display::Color::BLUISH_GREEN, display::Color::REDDISH_PURPLE,
                                              display::Color::ORANGE};
  return t == Theme::DARK ? kDark[i % std::size(kDark)] : kLight[i % std::size(kLight)];
}

void same_line_if_fits(float width) {
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right) ImGui::SameLine();
}

enum class Mark { Line, Circle, Loop, Square, Bar, Triangle, Cursor };

void legend_item(const char* label, Mark mark, ImU32 color, bool first = false) {
  const float h = ImGui::GetTextLineHeight();
  const float w = h + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label).x;
  if (!first) same_line_if_fits(w);
  ImGui::BeginGroup();
  const auto a = ImGui::GetCursorScreenPos();
  const ImVec2 c{a.x + h * .5f, a.y + h * .5f};
  const float r = h * .24f;
  auto* dl = ImGui::GetWindowDrawList();
  switch (mark) {
    case Mark::Line: dl->AddLine({a.x, c.y}, {a.x+h, c.y}, color, 2.f); break;
    case Mark::Circle: dl->AddCircleFilled(c, r, color); break;
    case Mark::Loop: dl->AddCircle(c,r,color); break;
    case Mark::Square: dl->AddRectFilled({c.x-r,c.y-r}, {c.x+r,c.y+r}, color); break;
    case Mark::Bar: dl->AddRectFilled({a.x,c.y-r}, {a.x+h,c.y+r}, color); break;
    case Mark::Triangle: dl->AddTriangleFilled({c.x,c.y-r},{c.x-r,c.y+r},{c.x+r,c.y+r},color); break;
    case Mark::Cursor: dl->AddLine({c.x,c.y-2*r}, {c.x,c.y+2*r},color,1.5f); break;
  }
  ImGui::Dummy({h, h});
  ImGui::SameLine(0.f, ImGui::GetStyle().ItemInnerSpacing.x);
  ImGui::TextUnformatted(label);
  ImGui::EndGroup();
}

class ScenarioPanel final : public Panel {
 public:
  void draw(PanelContext& ctx) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

 private:
  Restore bookmark() override {
    return remember(chart_, hidden_, collection_, chosen_, selected_preset_, new_preset_, selected_aircraft_,
                    preview_selection_, t_s_, show_reference_, edit_reference_, scroll_to_aircraft_);
  }
  struct Move {
    ed::Section section = ed::Section::TARGET;
    std::size_t from = 0;
    std::size_t to = 0;
  };
  struct PlaneTrail {
    std::vector<double> x_km, y_km;
  };

  void element_node(PanelContext& ctx, const ScreenFrame& f, ed::Section s, const std::vector<RowGroup>& groups);
  void presets(PanelContext& ctx, const ScreenFrame& f);
  void rows_table(PanelContext& ctx, const ScreenFrame& f, const RowGroup& g, const char* id);
  void preview(PanelContext& ctx, const ScreenFrame& f);
  void popups(PanelContext& ctx, const ScreenFrame& f);
  void plane_trails(const ScreenFrame& f, const PreviewData& p, PpiRangeAxis axis);

  int chart_ = 0;
  bool scroll_to_aircraft_ = false;
  std::set<std::int64_t> hidden_;
  ed::Section collection_ = ed::Section::GROUP;
  bool fit_ = true;
  float previous_plot_width_ = 0;
  FieldStates states_;
  bool show_reference_ = false, edit_reference_ = false;
  std::array<std::optional<std::size_t>, 2> chosen_;
  std::array<std::string, 2> add_kind_;
  std::optional<Move> pending_move_;
  bool open_reorder_ = false;
  std::string new_preset_, selected_preset_;
  std::map<std::string,std::string> available_preset_titles_;
  std::optional<std::pair<std::int64_t, Time>> preview_selection_;
  std::int64_t selected_aircraft_ = -1;
  double t_s_ = 0.0;  // preview time (display only)
  std::uint64_t trails_job_ = UINT64_MAX;
  PpiRangeAxis trails_axis_ = PpiRangeAxis::SLANT;
  std::vector<PlaneTrail> trails_;
};

void ScenarioPanel::rows_table(PanelContext& ctx, const ScreenFrame& f, const RowGroup& g, const char* id) {
  auto rows = build_rows(f.view, g);
  for (auto& r : rows) if (r.field && r.field->layer == core::registry::Layer::kReference)
    r.locked = !edit_reference_;
  if (!show_reference_) std::erase_if(rows,[&](const KeyRow& r) {
    return r.field && r.field->layer == core::registry::Layer::kReference && r.left_at_default() && !r.highlighted() && !(f.env.navigation && f.env.navigation->to.path == r.path);
  });
  RowTableOut out;
  draw_row_table(id, rows, states_, f.env, out);
  submit_edits(ctx, *f.screens.editor, rows, out);
}

void ScenarioPanel::element_node(PanelContext& ctx, const ScreenFrame& f, ed::Section s,
                                 const std::vector<RowGroup>& groups) {
  const Strings& str = ctx.str;
  ed::EditorService& e = *f.screens.editor;
  const std::vector<ElementRow> rows = element_rows(f.view, s);
  const std::string key(ed::section_key(s));
  if (const auto* nav = f.env.navigation; nav && nav->pending && nav->to.kind == DestinationKind::FIELD &&
      nav->to.path.starts_with(key + "[")) {
    if (const auto loc = f.view.form->locate(nav->to.path, *f.view.doc); loc && loc->element && !loc->unknown_key) {
      chosen_[idx(s)] = loc->element;
    }
  }
  ImGui::PushID(key.c_str());
  std::optional<std::size_t>& chosen = chosen_[idx(s)];
  if (chosen && *chosen >= rows.size()) chosen.reset();
  // The form below the list shows the chosen element: the first one with a message, else the first one.
  if (!chosen && !rows.empty()) {
    const auto marked = std::find_if(rows.begin(), rows.end(), [](const ElementRow& r) { return r.marks > 0; });
    chosen = marked != rows.end() ? marked->index : 0u;
  }

  const ImGuiTableFlags tflags = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp;
  if (ImGui::BeginTable("##list", 3, tflags)) {
    ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 2.0f * ImGui::GetFontSize());
    ImGui::TableSetupColumn(s == ed::Section::TARGET ? "Target" : "Group");
    ImGui::TableSetupColumn(s == ed::Section::TARGET ? str.tr("editor_fields.target_kind") : str.tr("editor_panels.scenario.kind"));
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    const char* tips[] = {"Position in authored order.", "Identifies the authored target or group.",
                          "Selects the scenario definition used by this entry.",
                          "Shows input-check findings for this entry."};
    for (int col = 0; col < ImGui::TableGetColumnCount(); ++col) {
      ImGui::TableSetColumnIndex(col);
      ImGui::TableHeader(ImGui::TableGetColumnName(col));
      tooltip_last_item(tips[col]);
    }
    if (rows.empty()) {
      ImGui::TableNextRow(); ImGui::TableSetColumnIndex(1);
      text_wrapped(s == ed::Section::GROUP ? "No target groups." : "No individual targets.");
    }
    for (const ElementRow& r : rows) {
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      const std::string n = std::to_string(r.index + 1);
      if (ImGui::Selectable((n + "##row" + n).c_str(), chosen == r.index, ImGuiSelectableFlags_SpanAllColumns)) {
        chosen = r.index;
        e.inspected_path.clear(); e.selected_cell.reset();
      }
      ImGui::TableSetColumnIndex(1);
      text_wrapped(s == ed::Section::GROUP ? r.name : r.target_id ? target_label(*r.target_id,r.name) : r.name);
      if (s == ed::Section::TARGET && !r.target_id) tooltip_last_item("Assigned when the input checks pass.");
      ImGui::TableSetColumnIndex(2);
      text_wrapped(aircraft_kind_name(r.kind));
      tooltip_last_item(r.kind);
    }
    ImGui::EndTable();
  }

  // Add (of a kind), duplicate, delete, move: the move asks first, since the order decides TargetIds (EQ-10-006).
  if (f.view.editable) {
  const std::vector<std::string> kinds = element_kinds(*f.view.form, s);
  std::string& kind = add_kind_[idx(s)];
  if (kind.empty() && !kinds.empty()) kind = kinds.front();
  if (kinds.size() > 1) {
    ImGui::TextUnformatted(s == ed::Section::GROUP ? "New group kind" : str.tr("editor_panels.scenario.new_flight"));
    same_line_if_fits(10 * ImGui::GetFontSize());
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, 12 * ImGui::GetFontSize()));
  }
  if (kinds.size() > 1 && ImGui::BeginCombo("##kind", aircraft_kind_name(kind).data())) {
    for (const std::string& k : kinds) {
      if (ImGui::Selectable(aircraft_kind_name(k).data(), k == kind)) kind = k;
      tooltip_last_item(std::string(aircraft_kind_name(k)) + ". Select this flight definition for the new target.");
    }
    ImGui::EndCombo();
  }
  if (kinds.size() > 1) tooltip_last_item("Choose the definition kind for the new entry.");
  if (ImGui::Button(s == ed::Section::GROUP ? "Add target group" : "Add target")) {
    if (submit(ctx, e, [s, k = kind](ed::ScenarioDoc& d) {
          d.add_element(s, k);
          return ed::EditResult{ed::EditError::NONE, true};
        })) {
      chosen = rows.size();
      e.inspected_path.clear(); e.selected_cell.reset();
    }
  }
  tooltip_last_item(s == ed::Section::GROUP ? "Add a target group." : "Add an individual target.");
  ImGui::BeginDisabled(!chosen);
  same_line_if_fits(ImGui::CalcTextSize(str.tr("editor_panels.scenario.duplicate")).x + 2 * ImGui::GetStyle().FramePadding.x);
  if (ImGui::Button(str.tr("editor_panels.scenario.duplicate")) && chosen) {
    if (submit(ctx, e, [s, i = *chosen](ed::ScenarioDoc& d) { return d.duplicate_element(s, i); })) { chosen = *chosen + 1; e.inspected_path.clear(); e.selected_cell.reset(); }
  }
  tooltip_last_item(!f.view.editable ? "Inputs are read-only for this run." : !chosen ? "Select an entry first." : s == ed::Section::GROUP ? "Duplicate the selected target group." : "Duplicate the selected target.");
  same_line_if_fits(ImGui::CalcTextSize(str.tr("editor_panels.scenario.delete")).x + 2 * ImGui::GetStyle().FramePadding.x);
  if (ImGui::Button(str.tr("editor_panels.scenario.delete")) && chosen) {
    if (submit(ctx, e, [s, i = *chosen](ed::ScenarioDoc& d) { return d.delete_element(s, i); })) { chosen.reset(); e.inspected_path.clear(); e.selected_cell.reset(); }
  }
  tooltip_last_item(!f.view.editable ? "Inputs are read-only for this run." : !chosen ? "Select an entry first." : s == ed::Section::GROUP ? "Delete the selected target group." : "Delete the selected target.");
  ImGui::BeginDisabled(!chosen || *chosen == 0);
  if (ImGui::Button(str.tr("editor_panels.scenario.move_up"))) {
    pending_move_ = Move{s, *chosen, *chosen - 1};
    open_reorder_ = true;
  }
  ImGui::EndDisabled();
  tooltip_last_item(!f.view.editable ? "Inputs are read-only for this run." : !chosen ? "Select an entry first." : *chosen == 0 ? "This is the first entry." : "Move this entry one place earlier. Reordering can change generated target IDs.");
  same_line_if_fits(ImGui::CalcTextSize(str.tr("editor_panels.scenario.move_down")).x + 2 * ImGui::GetStyle().FramePadding.x);
  ImGui::BeginDisabled(!chosen || *chosen + 1 >= rows.size());
  if (ImGui::Button(str.tr("editor_panels.scenario.move_down"))) {
    pending_move_ = Move{s, *chosen, *chosen + 1};
    open_reorder_ = true;
  }
  ImGui::EndDisabled();
  tooltip_last_item(!f.view.editable ? "Inputs are read-only for this run." : !chosen ? "Select an entry first." : *chosen + 1 >= rows.size() ? "This is the last entry." : "Move this entry one place later. Reordering can change generated target IDs.");
  ImGui::EndDisabled();
  }

  if (chosen) {
    for (const RowGroup& g : groups) {
      if (g.kind != GroupKind::ELEMENT || g.element_section != s || g.element != *chosen) continue;
      ImGui::SeparatorText(str.fmt("editor_panels.scenario.form_of", {{"name", g.title}, {"kind", std::string(aircraft_kind_name(g.kind_value))}}).c_str());
      tooltip_last_item("Selected entry. The form edits the named target or group using its displayed definition kind.");
      ImGui::PushID(static_cast<int>(*chosen));
      ReferenceRows reference;
      for (const auto& row : build_rows(f.view, g)) {
        if (row.field && row.field->layer == core::registry::Layer::kReference)
          reference.count(row.left_at_default() && !row.highlighted() && !(f.env.navigation && f.env.navigation->to.path == row.path));
      }
      reference.controls(f, f.view.editable, show_reference_, edit_reference_);
      rows_table(ctx, f, g, "##form");
      ImGui::PopID();
    }
  }
  ImGui::PopID();
}

void ScenarioPanel::presets(PanelContext& ctx, const ScreenFrame& f) {
  const Strings& str = ctx.str;
  const std::vector<std::string> list = f.view.doc->presets();
  std::string label = str.fmt("editor_panels.presets.title", {{"n", std::to_string(list.size())}}) + "###presets";
  auto* nav = f.env.navigation;
  if (nav && nav->pending && nav->to.kind == DestinationKind::PRESET) ImGui::SetNextItemOpen(true);
  const bool open = ui::disclosure(label.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
  tooltip_last_item("Ordered input presets. Later presets take precedence when several presets supply the same setting.");
  if (!open) return;
  if (ImGui::IsItemClicked() || (nav && nav->pending && nav->to.path == "meta.presets"))
    f.screens.editor->inspected_path = "meta.presets";
  if (nav && nav->pending && nav->to.path == "meta.presets") reveal_last_item(*nav);
  ImGui::PushID("presets");
  text_muted(f.env.theme, str.tr("editor_panels.presets.note"));
  if (const auto* spec = f.view.form->find("meta.presets")) {
    const auto row = key_row(f.view,*spec);
    text_muted(f.env.theme,"Source   " + source_text(row,f.view.result,str));
    if (row.doc_value && f.view.editable && ImGui::Button(row.edited ? "Restore saved presets" : "Use the default preset list"))
      submit(ctx,*f.screens.editor,edit_of(row,row.edited && row.file_value ? FieldEdit::set(*row.file_value) : FieldEdit::revert()));
  }
  if (nav && nav->pending && nav->to.kind == DestinationKind::PRESET) selected_preset_ = nav->to.path;
  else if (std::find(list.begin(),list.end(),selected_preset_) == list.end())
    selected_preset_ = list.empty() ? std::string{} : list.front();
  const std::vector<PresetMark> marks = preset_marks(f.view);
  std::optional<std::vector<std::string>> changed;
  const char* up = str.tr("editor_panels.scenario.move_up");
  const char* down = str.tr("editor_panels.scenario.move_down");
  const char* remove = "Remove preset";
  const float width = ImGui::GetContentRegionAvail().x;
  for (std::size_t k = 0; k < list.size(); ++k) {
    ImGui::PushID(static_cast<int>(k));
    if (ImGui::Selectable((preset_title(f.view.result,list[k]) + "###" + list[k]).c_str(), selected_preset_ == list[k], 0,
            ImVec2(width, 0.0f))) {
      selected_preset_ = list[k];
      f.screens.editor->inspected_path = "meta.presets";
    }
    tooltip_last_item(list[k].starts_with("std_edf_cal_ladder") ? "Sets Aircraft revisit periods and dwells per look in range bands from 0 to 120 km." : "Select this preset to see the settings it supplies.");
    if (nav && nav->to.kind == DestinationKind::PRESET && nav->to.path == list[k]) reveal_last_item(*nav);
    // REQ-GUI-037: a message about the preset's own content frames its row.
    const auto mark = std::find_if(marks.begin(), marks.end(), [&](const PresetMark& m) { return m.preset == list[k]; });
    std::string tokens;
    if (mark != marks.end()) {
      for (const std::string& r : mark->rules) tokens += (tokens.empty() ? "" : " ") + r;
      ui::severity_mark(false);
    }
    ImGui::PopID();
  }
  if (f.view.editable && !list.empty()) {
    const auto it = std::find(list.begin(),list.end(),selected_preset_);
    const auto k = static_cast<std::size_t>(it-list.begin());
    ImGui::BeginDisabled(it == list.end());
    ImGui::BeginDisabled(k == 0);
    if (ImGui::Button(up)) changed = moved(list, k, k - 1);
    ImGui::EndDisabled();
    tooltip_last_item(k == 0 ? "This is the first preset." : "Move up. Later presets take precedence.");
    same_line_if_fits(ImGui::CalcTextSize(down).x + 2 * ImGui::GetStyle().FramePadding.x);
    ImGui::BeginDisabled(k + 1 == list.size());
    if (ImGui::Button(down)) changed = moved(list, k, k + 1);
    ImGui::EndDisabled();
    tooltip_last_item(k + 1 == list.size() ? "This is the last preset." : "Move down. Later presets take precedence.");
    same_line_if_fits(ImGui::CalcTextSize(remove).x + 2 * ImGui::GetStyle().FramePadding.x);
    if (ImGui::Button(remove)) {
      std::vector<std::string> fewer = list;
      fewer.erase(fewer.begin() + static_cast<std::ptrdiff_t>(k));
      changed = std::move(fewer);
    }
    ImGui::EndDisabled();
    tooltip_last_item(f.view.editable ? "Remove this preset from the scenario." : "The scenario is read-only.");
  }
  if (f.view.editable) {
    if (std::find(list.begin(),list.end(),new_preset_) != list.end()) new_preset_.clear();
    ui::label_control("Add preset");
    const auto found = available_preset_titles_.find(new_preset_);
    const char* title = found == available_preset_titles_.end() ? "Choose preset" : found->second.c_str();
    ImGui::SetNextItemWidth(-ImGui::CalcTextSize("Add").x - 2*ImGui::GetStyle().FramePadding.x - ImGui::GetStyle().ItemSpacing.x);
    if (ImGui::BeginCombo("##available_presets",title)) {
      if (ImGui::IsWindowAppearing()) {
        available_preset_titles_.clear();
        for (const auto& dir : {f.view.doc->base_path().parent_path() / "presets",f.screens.template_folder.parent_path() / "presets"}) {
          std::error_code ec;
          for (std::filesystem::directory_iterator it(dir,ec),end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec) || it->path().extension() != ".toml") continue;
            const auto stem = it->path().stem().u8string();
            const std::string id(stem.begin(),stem.end());
            if (available_preset_titles_.contains(id)) continue;
            const auto bytes = cfg::DiskFileSource{}.read(it->path());
            if (!bytes) continue;
            const auto parsed = serial::parse_toml(*bytes);
            const auto* name = parsed.root.find_path("meta.title");
            const auto known = preset_title(nullptr,id);
            available_preset_titles_[id] = known != id ? known : parsed.ok() && name && name->is_string() ? name->as_string() : id;
          }
        }
      }
      for (const auto& [id,name] : available_preset_titles_) if (std::find(list.begin(),list.end(),id) == list.end()) {
        if (ImGui::Selectable((name+"###"+id).c_str(),id == new_preset_)) new_preset_ = id;
        tooltip_last_item("Add the settings supplied by this preset.");
      }
      ImGui::EndCombo();
    }
    tooltip_last_item("Choose a preset from the scenario or installed preset library.");
    ImGui::SameLine();
    ImGui::BeginDisabled(new_preset_.empty());
    if (ImGui::Button("Add")) {
      auto more = list;
      more.push_back(new_preset_);
      selected_preset_ = new_preset_;
      changed = std::move(more);
      new_preset_.clear();
    }
    ImGui::EndDisabled();
    tooltip_last_item("Append the selected preset at the highest preset precedence.");
  }
  if (!selected_preset_.empty() && f.view.result) {
    for (const auto& p : f.view.result->presets) if (p.name == selected_preset_) {
      ui::subheading(preset_title(f.view.result,p.name).c_str());
      const auto show = [&](const auto& self, const TomlValue& node, const std::string& path) -> void {
        if (path == "meta") return;
        const auto match = f.view.form->match(path);
        if (match.field) {
          const auto row = key_row(f.view,*match.field,match.cls);
          auto label = field_label(row,str);
          if (!match.cls.empty()) label += " · " + variant_cell(match.cls);
          ImGui::Separator();
          ImGui::TextWrapped("%s",label.c_str());
          tooltip_last_item(field_tip(row,str,f.screens.registry));
          ImGui::TextWrapped("Preset value   %s",preset_value(row,node).c_str());
          const auto* effective = effective_value(row);
          ImGui::TextWrapped("Effective value   %s",effective ? preset_value(row,*effective).c_str() : "Unavailable");
          ImGui::TextWrapped("Winning source   %s",source_text(row,f.view.result,str).c_str());
          ImGui::PushID(path.c_str());
          if (ImGui::TreeNode("Exact values")) {
            text_wrapped(path);
            const auto raw = copy_text(node);
            text_wrapped("Preset   " + raw);
            if (ImGui::Button("Copy preset value")) ctx.actions.copy_text(raw);
            if (effective) {
              const auto exact = copy_text(*effective);
              text_wrapped("Effective   " + exact);
              if (ImGui::Button("Copy effective value")) ctx.actions.copy_text(exact);
            }
            ImGui::TreePop();
          }
          ImGui::PopID();
        } else if (node.is_table()) {
          for (const auto& member : node.as_table())
            self(self,member.value,path.empty() ? member.key : path + "." + member.key);
        }
      };
      show(show,p.tree,{});
    }
  }
  if (changed) {
    // 13.2.1: the order changes the resolution (CH10 10.1.4), so the change revalidates like any edit.
    submit(ctx, *f.screens.editor, [names = std::move(*changed)](ed::ScenarioDoc& d) { return d.set_presets(names); });
  }
  ImGui::PopID();
}

void ScenarioPanel::plane_trails(const ScreenFrame& f, const PreviewData& p, PpiRangeAxis axis) {
  const std::uint64_t job = f.view.result != nullptr ? f.view.result->input.job : UINT64_MAX;
  if (job == trails_job_ && axis == trails_axis_ && trails_.size() == p.targets.size()) return;
  trails_job_ = job;
  trails_axis_ = axis;
  const TomlValue* c = f.view.resolved_tree();
  const TomlValue* face = c != nullptr ? c->find_path("site.face_azimuth_deg") : nullptr;
  const double alpha_f = face != nullptr && (face->is_float() || face->is_int())
                             ? geo::deg_to_rad(face->is_float() ? face->as_float() : static_cast<double>(face->as_int()))
                             : 0.0;
  trails_.assign(p.targets.size(), {});
  for (std::size_t i = 0; i < p.targets.size(); ++i) {
    for (const auto& [t, pos] : p.targets[i].trail) {
      const std::optional<display::Vec2d> q = display::ppi_plane(Vec<3>{{pos[0], pos[1], pos[2]}}, axis, alpha_f);
      trails_[i].x_km.push_back(q ? q->x / 1000.0 : std::nan(""));
      trails_[i].y_km.push_back(q ? q->y / 1000.0 : std::nan(""));
    }
  }
}

void ScenarioPanel::preview(PanelContext& ctx, const ScreenFrame& f) {
  const Strings& str = ctx.str;
  const PreviewData* p = f.screens.editor->preview();
  f.screens.editor->visible_preview_subject.reset();
  if (p == nullptr) {
    text_muted(f.env.theme, str.tr(f.view.result == nullptr ? K("editor_panels.status.not_validated") : K("editor_panels.preview.none")));
    return;
  }
  ImGui::PushID("preview");
  if (const auto* nav = f.env.navigation; nav && nav->to.target_id >= 0 && nav->to.time_us >= 0) {
    const std::pair selection{nav->to.target_id, nav->to.time_us};
    if (nav->pending || preview_selection_ != selection) {
      scroll_to_aircraft_ = true;
      selected_aircraft_ = nav->to.target_id;
      t_s_ = static_cast<double>(nav->to.time_us) / 1e6;
      preview_selection_ = selection;
      hidden_.erase(selected_aircraft_);
      if (chart_ == 2) chart_ = 0;
    }
  } else preview_selection_.reset();
  const std::array charts{"Flight paths","Coverage and cues",str.tr("editor_panels.scenario.utilization")};
  constexpr std::array descriptions{"Review planned positions on the map.", "Inspect coverage intervals and initial cues.",
                                    "Compare estimated demand with the time available on the beam."};
  ui::label_control("Show");
  if (ui::value_combo("##preview_plot", charts[chart_], std::min(ImGui::GetContentRegionAvail().x,
      ui::tab_width(charts[2]) + ImGui::GetFrameHeight()))) {
    for (int i = 0; i < static_cast<int>(charts.size()); ++i) {
      if (ImGui::Selectable(charts[i], chart_ == i) && i != chart_) {
        if (ctx.navigation) ctx.navigation->remember_location();
        scroll_to_aircraft_ = true;
        chart_ = i;
      }
      tooltip_last_item(descriptions[i]);
    }
    ImGui::EndCombo();
  }
  const TomlValue* c = f.view.resolved_tree();
  const Time t_end = std::max<Time>(preview_end(*p, c), 1);
  const Time grid = preview_grid();
  const double hi = static_cast<double>(t_end) / 1e6;
  t_s_ = std::clamp(t_s_, 0.0, hi);
  if ((chart_ == 2 && (!p->load_estimated || p->u_scn.empty())) ||
      (chart_ != 2 && p->targets.empty())) {
    text_muted(f.env.theme, chart_ == 2 ? str.tr("editor.preview.no_load") : "No planned targets.");
    ImGui::PopID();
    return;
  }
  const double lo = 0.0;
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Preview time (s)");
  same_line_if_fits(7 * ImGui::GetFontSize());
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::SliderScalar("##t", ImGuiDataType_Double, &t_s_, &lo, &hi, "%.3f",
                      ImGuiSliderFlags_NoRoundToFormat | ImGuiSliderFlags_AlwaysClamp);
  if (!std::isfinite(t_s_)) t_s_ = lo;
  tooltip_last_item("Preview time in seconds. Drag to scrub or Ctrl-click to type an exact time. With keyboard focus, press Enter to type.");
  const Time t_us = static_cast<Time>(std::llround(t_s_ * 1e6));
  const PpiRangeAxis axis = ctx.vm.gui != nullptr ? ctx.vm.gui->ppi_range_axis : PpiRangeAxis::SLANT;
  if (chart_ == 0) plane_trails(f, *p, axis);
  const Theme th = f.env.theme;
  const float w = ImGui::GetContentRegionAvail().x;

  auto selected = std::find_if(p->targets.begin(), p->targets.end(),
      [&](const auto& aircraft) { return aircraft.target_id == selected_aircraft_; });
  if (chart_ != 2) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Target");
    same_line_if_fits(7 * ImGui::GetFontSize());
    const auto subject = selected == p->targets.end() ? std::string("All targets") :
        target_label(selected->target_id,selected->label);
    const float subject_width = ImGui::GetFontSize()*10;
    ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x, subject_width));
    if (ui::value_combo("##aircraft",subject.c_str())) {
      if (ImGui::Selectable("All targets", selected_aircraft_ < 0)) selected_aircraft_ = -1;
      for (const auto& t : p->targets) {
        ImGui::PushID(static_cast<int>(t.target_id));
        const auto label = target_label(t.target_id,t.label);
        if (ImGui::Selectable(label.c_str(),selected_aircraft_ == t.target_id)) {
          selected_aircraft_ = t.target_id;
          hidden_.erase(selected_aircraft_);
          scroll_to_aircraft_ = true;
        }
        ImGui::PopID();
      }
      ImGui::EndCombo();
      selected = std::find_if(p->targets.begin(),p->targets.end(),[&](const auto& t){ return t.target_id == selected_aircraft_; });
    }
    tooltip_last_item(subject + ". Select the target shown in both preview charts.");
  }
  const bool actions_below = chart_ == 0 && ctx.scale >= 2.f;
  auto source_action = [&] {
    if (chart_ == 2) return;
    if (selected == p->targets.end()) {
      ui::same_line_if_fits("Edit source group"); ImGui::BeginDisabled(); ImGui::Button("Edit source group"); ImGui::EndDisabled();
      ui::hover_reason("Select a target first.");
    }
    if (selected != p->targets.end()) {
      f.screens.editor->visible_preview_subject = std::pair{selected->target_id, t_us};
      const auto& origins = f.view.result->source_groups;
      const auto source = origins.find(selected->target_id);
      std::optional<std::size_t> index;
      ed::Section section = ed::Section::TARGET;
      if (source != origins.end()) {
        section = ed::Section::GROUP;
        index = f.view.doc->element_by_name(section,source->second);
      } else for (const auto& r : element_rows(f.view,section)) if (r.target_id == selected->target_id) index = r.index;
      if (index) {
        const char* action = section == ed::Section::GROUP ? (f.view.editable ? "Edit source group" : "Show source group") :
                                                             (f.view.editable ? "Edit target" : "Show source target");
        same_line_if_fits(ImGui::CalcTextSize(action).x + 2 * ImGui::GetStyle().FramePadding.x);
        if (ImGui::Button(action) && ctx.actions.commit_typed()) {
          if (ctx.navigation) ctx.navigation->remember_location();
          auto path = f.view.doc->element_path(section,*index,"name");
          if (path.empty()) path = std::string(ed::section_key(section)) + "[" + std::to_string(*index) + "].name";
          Destination to{ScreenId::SCENARIO,DestinationKind::FIELD,path};
          to.time_us = t_us; to.target_id = selected->target_id;
          ctx.actions.reveal(std::move(to));
        }
        if (source != origins.end()) tooltip_last_item("Source group " + source->second + ". Open its authored settings.");
        else tooltip_last_item("Open the selected target's authored settings.");
      } else ImGui::TextWrapped("No authored source is available for this target.");
    }
  };
  auto path_actions = [&] {
    if (chart_ != 0) return;
    same_line_if_fits(ImGui::CalcTextSize("Visible paths...").x + 2 * ImGui::GetStyle().FramePadding.x);
    if (ImGui::Button("Visible paths...")) ImGui::OpenPopup("paths");
    tooltip_last_item("Choose the planned paths drawn on the map.");
    if (ImGui::BeginPopup("paths")) {
      ImGui::BeginDisabled(selected == p->targets.end());
      if (ImGui::Button("Show selected only") && selected != p->targets.end()) {
        hidden_.clear();
        for (const auto& t : p->targets) if (t.target_id != selected_aircraft_) hidden_.insert(t.target_id);
        fit_ = true;
      }
      ImGui::EndDisabled();
      tooltip_last_item(selected == p->targets.end() ? "Select a target first." : "Display only the selected target's path.");
      same_line_if_fits(ImGui::CalcTextSize("Show all").x + 2 * ImGui::GetStyle().FramePadding.x);
      ImGui::BeginDisabled(hidden_.empty());
      if (ImGui::Button("Show all")) { hidden_.clear(); fit_ = true; }
      ImGui::EndDisabled();
      tooltip_last_item(hidden_.empty() ? "All planned paths are visible." : "Display every planned path.");
      const auto visible_count = std::count_if(p->targets.begin(),p->targets.end(),
          [&](const auto& target) { return !hidden_.contains(target.target_id); });
      ImGui::Text("%zu of %zu paths visible",static_cast<std::size_t>(visible_count),p->targets.size());
      ImGui::Separator();
      for (const auto& t : p->targets) {
        bool visible = !hidden_.contains(t.target_id);
        ImGui::PushID(static_cast<int>(t.target_id));
        if (sim::gui::ui::checkbox((target_label(t.target_id,t.label)).c_str(),&visible)) {
          if (visible) hidden_.erase(t.target_id); else hidden_.insert(t.target_id);
        }
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    same_line_if_fits(ImGui::CalcTextSize("Fit paths").x + 2 * ImGui::GetStyle().FramePadding.x);
    if (ImGui::Button("Fit paths")) fit_ = true;
    tooltip_last_item("Fit all visible planned paths into the drawing.");
  };
  if (!actions_below) { source_action(); path_actions(); }
  // Fit all visible trails in the PPI plane, including the radar at the origin.
  if (chart_ == 0) {
    const float width = ImGui::GetContentRegionAvail().x;
    if (fit_ || std::abs(previous_plot_width_ - width) > ImGui::GetFontSize()) {
      // Include the radar at the origin, even when every path is hidden or on the same side.
      double xmin = 0, xmax = 0, ymin = 0, ymax = 0;
      for (std::size_t i = 0; i < trails_.size(); ++i) {
        if (hidden_.contains(p->targets[i].target_id)) continue;
        for (double x : trails_[i].x_km) { xmin = std::min(xmin,x); xmax = std::max(xmax,x); }
        for (double y : trails_[i].y_km) { ymin = std::min(ymin,y); ymax = std::max(ymax,y); }
      }
      const double dx = .05 * std::max(1.,xmax-xmin), dy = .05 * std::max(1.,ymax-ymin);
      ImPlot::SetNextAxesLimits(xmin-dx,xmax+dx,ymin-dy,ymax+dy,ImPlotCond_Always);
    }
    previous_plot_width_ = width;
    fit_ = false;
  }
  if (chart_ == 0) {
    const auto color = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    legend_item("Planned path",Mark::Line,color,true);
    legend_item("Position",Mark::Circle,color);
    tooltip_last_item("Color identifies the target.");
    legend_item("Radar",Mark::Square,display::im_color(display::body_text(th)));
    bool has_loop = false;
    for (std::size_t i = 0; !has_loop && i < f.view.doc->element_count(ed::Section::TARGET); ++i) {
      const auto* entry = f.view.doc->element(ed::Section::TARGET,i);
      const auto* turns = entry ? entry->find_path("arc.turns") : nullptr;
      if (turns && turns->is_array()) for (const auto& turn : turns->as_array()) {
        const auto* angle = turn.find("angle_deg");
        if (angle && ((angle->is_float() && std::abs(angle->as_float()) >= 360.) ||
                      (angle->is_int() && (angle->as_int() >= 360 || angle->as_int() <= -360)))) has_loop = true;
      }
    }
    if (has_loop) {
      legend_item("Planned turn",Mark::Loop,color);
      tooltip_last_item("A loop in a planned path shows the target making a complete turn.");
    }
  }
  if (chart_ == 0 && ImPlot::BeginPlot("##trails", ImVec2(-1.0f, std::clamp(ImGui::GetContentRegionAvail().y, 6.f * ImGui::GetFontSize(), ImGui::GetMainViewport()->WorkSize.y * .62f)), ImPlotFlags_Equal | ImPlotFlags_NoLegend)) {
    ImPlot::SetupAxes("East (km)", "North (km)");
    ImPlot::GetCurrentPlot()->Axes[ImAxis_X1].Locator = east_ticks;
    const double origin[1] = {0.0};
    ImPlot::PlotScatter("radar", origin, origin, 1,
                        ImPlotSpec(ImPlotProp_Marker, ImPlotMarker_Square, ImPlotProp_MarkerSize, 4.0f * f.env.scale,
                                   ImPlotProp_LineColor, display::im_color(display::body_text(th))));
    const auto draw_path = [&](std::size_t i) {
      const PreviewTarget& tg = p->targets[i];
      if (hidden_.contains(tg.target_id)) return;
      const ImU32 col = display::series_color(selected_aircraft_ == tg.target_id ? display::Color::ORANGE : trail_color(i, th),th);
      const std::string name = tg.label + "##" + std::to_string(tg.target_id);
      ImPlot::PlotLine(name.c_str(), trails_[i].x_km.data(), trails_[i].y_km.data(),
                       static_cast<int>(trails_[i].x_km.size()), ImPlotSpec(ImPlotProp_LineColor, col, ImPlotProp_LineWeight, selected_aircraft_ == tg.target_id ? 3.5f : 1.f));
      const auto j = trail_index_at(tg, t_us, grid);
      if (j) {
        ImPlot::PlotScatter(name.c_str(), &trails_[i].x_km[*j], &trails_[i].y_km[*j], 1,
                            ImPlotSpec(ImPlotProp_Marker, ImPlotMarker_Circle, ImPlotProp_MarkerSize,
                                       4.0f * f.env.scale, ImPlotProp_LineColor, col, ImPlotProp_MarkerFillColor, col));
      }
      if (tg.target_id == selected_aircraft_ && !trails_[i].x_km.empty()) {
        const auto label_index = j.value_or(t_us < tg.trail.front().first ? 0u : trails_[i].x_km.size()-1u);
        ImPlot::Annotation(trails_[i].x_km[label_index],trails_[i].y_km[label_index],ImGui::ColorConvertU32ToFloat4(col),
                           {8,-8},true,"%s",target_label(tg.target_id,tg.label).c_str());
      }
    };
    for (std::size_t i = 0; i < trails_.size(); ++i) {
      if (p->targets[i].target_id != selected_aircraft_) draw_path(i);
    }
    if (selected != p->targets.end()) draw_path(static_cast<std::size_t>(selected - p->targets.begin()));
    if (ImPlot::IsPlotHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      const auto point = ImGui::GetMousePos();
      double best = std::pow(8.f * f.env.scale,2);
      const PreviewTarget* nearest = nullptr;
      Time when = 0;
      for (std::size_t i = 0; i < std::min(trails_.size(),p->targets.size()); ++i) {
        const auto& target = p->targets[i];
        if (hidden_.contains(target.target_id)) continue;
        const auto& plan = trails_[i];
        const auto count = std::min(plan.x_km.size(),target.trail.size());
        for (std::size_t j = 0; j < count; ++j) {
          const auto b = ImPlot::PlotToPixels(plan.x_km[j],plan.y_km[j]);
          const auto a = j ? ImPlot::PlotToPixels(plan.x_km[j-1],plan.y_km[j-1]) : b;
          const double dx = b.x-a.x, dy = b.y-a.y;
          const double length = dx*dx+dy*dy;
          const double u = length > 0 ? std::clamp(((point.x-a.x)*dx+(point.y-a.y)*dy)/length,0.,1.) : 0.;
          const double x = a.x+u*dx-point.x, y = a.y+u*dy-point.y;
          if (x*x+y*y > best) continue;
          best = x*x+y*y;
          nearest = &target;
          const Time previous = target.trail[j ? j-1 : j].first;
          when = previous + static_cast<Time>(std::llround((target.trail[j].first-previous)*u));
        }
      }
      if (nearest) {
        if (ctx.navigation) ctx.navigation->remember_location();
        selected_aircraft_ = nearest->target_id;
        t_s_ = when / 1.e6;
        scroll_to_aircraft_ = true;
      }
    }
    ImPlot::EndPlot();
  }

  // Coverage intervals and cue times per target, with the time cursor.
  const std::size_t n = p->targets.size();
  if (chart_ == 1 && n > 0) {
    const ImU32 cover = display::im_color(th == Theme::DARK ? display::Color::SKY_BLUE : display::Color::BLUE, 0.6);
    const ImU32 cue = display::im_color(th == Theme::DARK ? display::Color::YELLOW : display::Color::BLACK);
    const ImU32 cursor = display::im_color(display::muted_text(th));
    legend_item("Coverage",Mark::Bar,cover,true);
    legend_item("Initial cues",Mark::Triangle,cue);
    legend_item("Preview time",Mark::Cursor,cursor);
    const float label_w = std::min(w * .28f, 7 * ImGui::GetFontSize());
    const float bars_w = std::max(1.f, w - label_w - ImGui::GetStyle().ScrollbarSize - ImGui::GetFontSize());
    const auto start = ImGui::GetCursorScreenPos();
    auto* axis_draw = ImGui::GetWindowDrawList();
    const float line_h = ImGui::GetTextLineHeight();
    const int divisions = bars_w >= 10 * ImGui::GetFontSize() ? 4 : 2;
    ImGui::TextUnformatted("Time (s)");
    for (int i = 0; i <= divisions; ++i) {
      const float x = start.x + label_w + bars_w * i / divisions;
      const auto value = display::general_text(hi*i/divisions,4);
      axis_draw->AddText({x - ImGui::CalcTextSize(value.c_str()).x*.5f,start.y},cursor,value.c_str());
      axis_draw->AddLine({x,start.y+line_h}, {x,start.y+line_h+2},cursor);
    }
    ImGui::BeginChild("coverage-rows",{0,std::max(90.f,ImGui::GetContentRegionAvail().y)});

    const float row_h = ImGui::GetTextLineHeightWithSpacing();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const TimeAxis ax{0, t_end, origin.x + label_w, origin.x + label_w + bars_w};
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (std::size_t i = 0; i < n; ++i) {
      const PreviewTarget& tg = p->targets[i];
      const float y0 = origin.y + static_cast<float>(i) * row_h;
      if (selected_aircraft_ == tg.target_id) {
        dl->AddRect(ImVec2(origin.x, y0), ImVec2(origin.x + w, y0 + row_h), highlight_border_color(th));
      }
      const auto label = target_label(tg.target_id,tg.label);
      const auto shown_label = fit_label(label,label_w);
      dl->AddText(ImVec2(origin.x, y0), display::im_color(display::body_text(th)), shown_label.c_str());
      for (const auto& [a, b] : tg.coverage) {
        dl->AddRectFilled(ImVec2(ax.x(a), y0 + 0.2f * row_h), ImVec2(std::max(ax.x(b), ax.x(a) + 1.0f), y0 + 0.8f * row_h), cover);
      }
      if (tg.t_cue_us) {
        const float x = ax.x(*tg.t_cue_us);
        dl->AddTriangleFilled(ImVec2(x, y0 + 0.1f * row_h), ImVec2(x - 0.3f * row_h, y0 + 0.9f * row_h),
                              ImVec2(x + 0.3f * row_h, y0 + 0.9f * row_h), cue);
      }
    }
    dl->AddLine(ImVec2(ax.x(t_us), origin.y), ImVec2(ax.x(t_us), origin.y + static_cast<float>(n) * row_h), cursor,
                1.5f * f.env.scale);
    for (const auto& target : p->targets) {
      ImGui::PushID(static_cast<int>(target.target_id));
      if (ImGui::InvisibleButton("##interval",{w,row_h},ImGuiButtonFlags_EnableNav)) {
        if (ctx.navigation) ctx.navigation->remember_location();
        selected_aircraft_ = target.target_id;
        hidden_.erase(selected_aircraft_);
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
          const float x = ImGui::GetIO().MousePos.x;
          t_s_ = x < origin.x + label_w && !target.trail.empty() ? target.trail.front().first / 1.e6 :
                  std::clamp((x-origin.x-label_w)/bars_w,0.f,1.f)*hi;
          if (target.t_cue_us && std::abs(x-ax.x(*target.t_cue_us)) <= row_h*.4f) t_s_ = *target.t_cue_us / 1.e6;
        } else if (target.t_cue_us) {
          t_s_ = *target.t_cue_us / 1.e6;
        } else if (!target.coverage.empty()) {
          t_s_ = target.coverage.front().first / 1.e6;
        }
      }
      tooltip_last_item(target_label(target.target_id,target.label));
      if (scroll_to_aircraft_ && selected_aircraft_ == target.target_id)
        ImGui::SetScrollHereY(.5f);
      ImGui::SetCursorPosY(ImGui::GetCursorPosY()-ImGui::GetStyle().ItemSpacing.y);
      ImGui::PopID();
    }
    scroll_to_aircraft_ = false;
    ImGui::EndChild();
    tooltip_last_item("Scenario coverage preview in seconds. Bars mark coverage, triangles mark cues, and the line marks the selected preview time.");
  }

  // Scenario load estimate U_scn(t) of CH10 EQ-10-019 with the 1.0 line.
  if (chart_ == 2) ImGui::TextWrapped("%s", str.tr("editor_panels.scenario.utilization_title"));
  if (chart_ == 2 && ImPlot::BeginPlot("##load", ImVec2(-1.f,std::clamp(ImGui::GetContentRegionAvail().y, 6.f * ImGui::GetFontSize(), ImGui::GetMainViewport()->WorkSize.y * .62f)), ImPlotFlags_NoLegend)) {
    std::vector<double> ts, us;
    ts.reserve(p->u_scn.size());
    us.reserve(p->u_scn.size());
    double u_max = 0.0;
    for (const auto& [t, u] : p->u_scn) {
      ts.push_back(static_cast<double>(t) / 1e6);
      us.push_back(100 * u);
      u_max = std::max(u_max, 100 * u);
    }
    // The axis holds the 1.0 line and the series whatever their sizes.
    ImPlot::SetupAxes("Time (s)", str.tr("editor_panels.scenario.utilization_axis"));
    ImPlot::SetupAxisFormat(ImAxis_Y1,"%.0f %%");
    ImPlot::SetupAxisLimits(ImAxis_X1, 0.0, hi, ImPlotCond_Always);
    ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, std::max(125., 1.1 * u_max), ImPlotCond_Always);
    const ImU32 line = display::im_color(th == Theme::DARK ? display::Color::SKY_BLUE : display::Color::BLUE);
    ImPlot::PlotLine(str.tr("editor_panels.scenario.utilization_series"), ts.data(), us.data(), static_cast<int>(ts.size()), ImPlotSpec(ImPlotProp_LineColor, line));
    const double capacity = 100.;
    const std::string label = std::string(str.tr("editor.preview.load_line")) + "##one";
    ImPlot::PlotInfLines(label.c_str(), &capacity, 1,
                         ImPlotSpec(ImPlotProp_LineColor, display::im_color(display::muted_text(th)), ImPlotProp_Flags,
                                    ImPlotInfLinesFlags_Horizontal));
    ImPlot::PlotInfLines("##cursor", &t_s_, 1, ImPlotSpec(ImPlotProp_LineColor, display::im_color(display::muted_text(th))));
    ImPlot::EndPlot();
    tooltip_last_item(str.tr("editor_panels.scenario.utilization_tip"));
  }

  if (actions_below) { source_action(); path_actions(); }
  if (auto* nav = f.env.navigation; nav && nav->pending && nav->to.target_id >= 0 &&
      nav->to.kind == DestinationKind::SCREEN) { nav->pending = false; nav->seen = true; }
  ImGui::PopID();
}

void ScenarioPanel::popups(PanelContext& ctx, const ScreenFrame& f) {
  const Strings& str = ctx.str;
  ed::EditorService& e = *f.screens.editor;
  if (open_reorder_) ImGui::OpenPopup(kReorderPopup);
  open_reorder_ = false;

  // 13.3.7: the default button is the reversible one (cancel); Esc cancels.
  if (ui::begin_dialog(kReorderPopup)) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(32.f * ImGui::GetFontSize(),ImGui::GetMainViewport()->WorkSize.x * .75f));
    ImGui::TextUnformatted(str.tr("editor.target.reorder_question"));
    ImGui::PopTextWrapPos();
    const auto choice = ui::dialog_actions({{str.tr("editor_panels.dialog.reorder"), true, nullptr, true},
                                             {str.tr("editor_panels.dialog.cancel")}});
    const bool cancel = choice == 1 || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (choice == 0 && pending_move_) {
      const Move m = *pending_move_;
      if (submit(ctx, e, [m](ed::ScenarioDoc& d) { return d.move_element(m.section, m.from, m.to); })) {
        chosen_[idx(m.section)] = m.to;
      }
      pending_move_.reset();
      ImGui::CloseCurrentPopup();
    }
    if (cancel) {
      pending_move_.reset();
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }

}

void ScenarioPanel::draw(PanelContext& ctx) {
  ImGui::PushID("scenario");
  const ScreenFrame f = begin_screen(ctx);
  if (!f.ready) {
    states_.clear();
    ImGui::PopID();
    return;
  }
  if (ctx.portion == PanelContext::Portion::Preview) {
    preview(ctx, f);
    ctx.truth_drawn = ctx.vm.truth_shown && f.screens.editor->preview() != nullptr;
    ImGui::PopID();
    return;
  }
  const auto page = f.screens.editor->page_for(ctx.id, ctx.actions.navigation);
  if (page == ed::SetupPage::Presets) presets(ctx, f);
  else {
    const auto groups = scenario_groups(f.view);
    if (page == ed::SetupPage::Repair) {
      for (const auto& g : groups) if (g.kind == GroupKind::UNKNOWN) rows_table(ctx, f, g, "##unknown");
    } else {
      if (f.env.navigation && f.env.navigation->pending) {
        if (auto loc = f.view.form->locate(f.env.navigation->to.path,*f.view.doc); loc && loc->section) collection_ = *loc->section;
      }
      for (auto section : {ed::Section::GROUP,ed::Section::TARGET}) {
        const bool first = section == ed::Section::GROUP;
        if (ui::tab(first ? "Target groups" : "Individual targets", collection_ == section, first, ui::TabLevel::Nested)
            && section != collection_ && ctx.actions.commit_typed()) {
          if (ctx.navigation) ctx.navigation->remember_location();
          f.screens.editor->inspected_path.clear();
          f.screens.editor->selected_cell.reset();
          collection_ = section;
        }
      }
      element_node(ctx, f, collection_, groups);
    }
  }
  if (ctx.portion != PanelContext::Portion::ScenarioEditor) preview(ctx, f);
  // 13.3.2: the preview shows the scenario's truth whatever the truth display; the TRUTH badge marks it while the
  // truth display is on.
  ctx.truth_drawn = ctx.vm.truth_shown && f.screens.editor->preview() != nullptr;
  popups(ctx, f);
  ImGui::PopID();
}

bool ScenarioPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  if (k == PanelShortcut::COPY) return copy_selected_cell(ctx);
  return false;
}

}  // namespace
}  // namespace editor_panels

namespace panels {

std::unique_ptr<Panel> make_scenario_panel() { return std::make_unique<editor_panels::ScenarioPanel>(); }

}  // namespace panels
}  // namespace sim::gui
