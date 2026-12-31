// SPDX-License-Identifier: MIT
#include "gui/panels/editor/settings_panel.hpp"
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

#include <imgui.h>

#include "core/config/schema.hpp"
#include "gui/app/navigation_ui.hpp"
#include "gui/panels/editor/recording_files.hpp"
#include "gui/panels/editor/panel_common.hpp"
#include "gui/panels/editor/screen_rows.hpp"
#include "gui/panels/editor/ui_util.hpp"
#include "gui/panels/editor/policy_view.hpp"

namespace sim::gui {

namespace editor_panels {
namespace {

void recording_files(const EditorView& view) {
  const auto* spec = view.form->find("logging.level");
  if (!spec) return;
  const auto row = key_row(view,*spec);
  const auto* level = effective_value(row);
  if (!level || !level->is_string()) return;
  const auto& token = level->as_string();
  if (token.size() != 2 || token[0] != 'L' || token[1] < '0' || token[1] > '3') return;
  const int number = token[1] - '0';
  text_wrapped("Recording level " + recording_description(token));
  if (!ui::disclosure("Output files")) return;
  const auto* option = view.form->find("evaluation.gospa.enable");
  const auto* gospa = option ? effective_value(key_row(view,*option)) : nullptr;
  const bool with_gospa = gospa && ((gospa->is_bool() && gospa->as_bool()) || (gospa->is_string() && gospa->as_string() == "ON"));
  struct Entry { std::string_view file, summary, columns; };
  static constexpr Entry guide[] = {
#include "log/output_guide_data.inc"
  };
  if (!ImGui::BeginTable("recorded-files",2,ImGuiTableFlags_RowBg)) return;
  ui::table_column("File",false,"config.resolved.toml"); ui::table_column("Contents",true);
  ImGui::TableHeadersRow();
  for (const auto& entry : guide) {
    if (entry.file.starts_with("batch_") || entry.file == "campaign_manifest.json") continue;
    if (entry.file.ends_with(".csv")) {
      if (!recorded_csv(entry.file,number,with_gospa)) continue;
    }
    ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
    ImGui::TextUnformatted(entry.file.data(),entry.file.data()+entry.file.size());
    ImGui::TableSetColumnIndex(1);
    text_wrapped(gui_file_description(entry.file, entry.summary));
  }
  ImGui::EndTable();
}

std::string_view setting_choice(const EditorView& view, const char* path) {
  const auto* spec = view.form->find(path);
  const auto* value = spec ? effective_value(key_row(view,*spec)) : nullptr;
  return value && value->is_string() ? std::string_view(value->as_string()) : std::string_view{};
}

class SettingsPanel final : public Panel {
 public:
  void draw(PanelContext& ctx) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

 private:
  Restore bookmark() override {
    return remember(selected_class_, new_class_, new_parent_, filter_, only_set_, reference_only_, show_all_, unlock_);
  }
  void class_tools(PanelContext& ctx, const ScreenFrame& f);

  FieldStates states_;
  AutoOpen open_;
  std::string filter_;
  bool audit_visible_ = false;
  bool audit_copyable_ = false;
  void audit(PanelContext& ctx, const ScreenFrame& frame);
  bool reference_only_ = false;
  bool unlock_ = false;
  bool only_set_ = false;
  bool show_all_ = false;     // 13.2.2 Show all: every element, REFERENCE fields unlocked
  bool focus_filter_ = false;
  std::string selected_class_;
  std::string new_class_;
  std::string new_parent_;
};

void SettingsPanel::class_tools(PanelContext& ctx, const ScreenFrame& f) {
  const Strings& str = ctx.str;
  if (!f.view.editable || !ui::disclosure("New class")) return;
  ui::label_control("Class name");
  ImGui::SetNextItemWidth(9.0f * ImGui::GetFontSize());
  input_text("##new_class", str.tr("editor_panels.class.name_hint"), new_class_);
  tooltip_last_item(f.view.editable ? "Enter a name for the new track class." : "Inputs are read-only for this run.");
  ui::label_control("Parent class");
  ImGui::SetNextItemWidth(9.0f * ImGui::GetFontSize());
  const std::string none = str.tr("editor_panels.class.no_parent");
  if (ImGui::BeginCombo("##parent", new_parent_.empty() ? none.c_str() : new_parent_.c_str())) {
    if (ImGui::Selectable(none.c_str(), new_parent_.empty())) new_parent_.clear();
    for (const std::string& c : track_classes(f.view)) {
      if (ImGui::Selectable(c.c_str(), c == new_parent_)) new_parent_ = c;
    }
    ImGui::EndCombo();
  }
  tooltip_last_item(!f.view.editable ? "Inputs are read-only for this run." : new_parent_.empty() ? "This class has no named parent class." : str.tr("editor_panels.class.parent_tip"));
  const auto declared = declared_classes(*f.view.doc);
  const bool exists = std::find(declared.begin(),declared.end(),new_class_) != declared.end();
  const bool valid_name = cfg::is_class_name(new_class_);
  ImGui::BeginDisabled(!valid_name || exists);
  if (ImGui::Button(str.tr("editor_panels.class.add"))) {
    if (submit(ctx, *f.screens.editor, [name = new_class_, parent = new_parent_](ed::ScenarioDoc& d) {
      return ed::add_class(d, name, parent);
    })) {
      selected_class_ = new_class_;
      new_class_.clear();
    }
  }
  ImGui::EndDisabled();
  tooltip_last_item(!f.view.editable ? "Inputs are read-only for this run." : !valid_name ? str.tr("editor_panels.class.bad_name") :
                    exists ? "This class is already defined in the scenario." : "Add a class with the selected parent.");
}

void SettingsPanel::draw(PanelContext& ctx) {
  ImGui::PushID("settings");
  ScreenFrame f = begin_screen(ctx);
  audit_visible_ = false;
  if (!f.ready) {
    states_.clear();
    ImGui::PopID();
    return;
  }
  const Strings& str = ctx.str;
  ed::EditorService& e = *f.screens.editor;

  const auto page = e.page_for(ctx.id, ctx.actions.navigation);
  if (page == ed::SetupPage::Audit) {
    audit_visible_ = true;
    audit(ctx, f);
    ImGui::PopID();
    return;
  }
  if (page == ed::SetupPage::Run && can_edit_scenario(ctx.vm.state)) {
    if (auto* nav = f.env.navigation; nav && nav->pending && !nav->to.widget && nav->to.kind == DestinationKind::FIELD)
      e.random_run_only = false;
    if (e.baseline_components || f.view.doc->standard_origin()) e.random_run_only = true;
  }
  const auto random_scope = [&] {
    if (!can_edit_scenario(ctx.vm.state)) return;
    if (e.baseline_components) return;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Random inputs apply to");
    ui::begin_radio_options({"Scenario file", "This run only"});
    ImGui::BeginDisabled(f.view.doc->standard_origin());
    if (ImGui::RadioButton("Scenario file", !e.random_run_only) && ctx.actions.commit_typed()) e.random_run_only = false;
    ImGui::EndDisabled();
    tooltip_last_item(f.view.doc->standard_origin() ? supplied_read_only : "Edit the random inputs saved in this scenario.");
    if (ui::wrapping_radio("This run only", e.random_run_only) && ctx.actions.commit_typed()) e.random_run_only = true;
    tooltip_last_item("Override the random inputs for this run.");
  };
  EditorView view = f.view;
  const auto* nav = f.env.navigation;
  const auto search_method = page == ed::SetupPage::Search ? setting_choice(view,"models.MDL-RRM-SEARCH-v1") : std::string_view{};
  const auto cue_spacing = page == ed::SetupPage::Search ? setting_choice(view,"cue.beam_spacing_mode") : std::string_view{};
  const auto dwell_rule =
      page == ed::SetupPage::Radar ? setting_choice(view,"models.MDL-RAD-DWELL-v1") : std::string_view{};
  const auto inactive = [&](std::string_view key) {
    if (page == ed::SetupPage::Radar)
      return dwell_rule == "BLAIR" &&
             (key == "radar.dwell_step_us" || key == "radar.dwell_max_us" || key == "radar.dwell_margin_m");
    if (page != ed::SetupPage::Search) return false;
    if (key == "search.block_us" || key == "search.block_period_us") return search_method != "RESERVED";
    if (key == "search.dwells_per_frame" || key == "search.frame_us") return search_method != "SCHEDULED";
    return key == "cue.beam_spacing_rad" && cue_spacing != "DECLARED";
  };
  const auto location = nav && nav->to.kind == DestinationKind::FIELD ?
      view.form->locate(nav->to.path,*view.doc) : std::nullopt;
  view.show_all = true;
  auto groups = settings_groups(view);
  if (page == ed::SetupPage::Run)
    std::stable_partition(groups.begin(),groups.end(),[](const auto& group){ return group.title == "Duration"; });
  const auto is_reference = [](const KeyRow& row) {
    return row.field && row.field->layer == core::registry::Layer::kReference &&
           row.path != "logging.level" && row.path != "run.master_seed" &&
           row.path != "run.index" && row.path != "run.end_us";
  };
  ReferenceRows reference;
  const auto classes = track_classes(view);
  const auto active_class = selected_class_.empty() && !classes.empty() ? classes.front() : selected_class_;
  for (const auto& group : groups) {
    if (group.page != page || (group.kind == GroupKind::CLASS && group.cls != active_class)) continue;
    for (const auto& row : build_rows(view,group)) {
      if (is_reference(row) && !inactive(row.path))
        reference.count(!default_view_field(view,*row.field,row.cls) && !(location && nav->to.path == row.path));
    }
  }
  reference.controls(f, f.view.editable, show_all_, unlock_);
  view.show_all = show_all_;
  const std::vector<std::string> declared = declared_classes(*f.view.doc);
  if (e.inspected_path.starts_with("models.") && ed::field_owner(e.inspected_path).page == page && f.env.registry) {
    if (const auto* model = f.env.registry->find(e.inspected_path.substr(7))) {
      model_information(*model, str);
    }
  }
  if (page == ed::SetupPage::Classes) {
    const auto all = track_classes(view);
    if (nav && nav->pending && location && !location->cls.empty())
      selected_class_ = location->cls;
    if (std::find(all.begin(),all.end(),selected_class_) == all.end()) selected_class_ = all.empty() ? "" : all.front();
    ImGui::TextUnformatted("Class name");
    for (const auto& name : all) {
      if (ImGui::Selectable(variant_cell(name).c_str(),name == selected_class_) && ctx.actions.commit_typed()) {
        selected_class_ = name; e.inspected_path.clear(); e.selected_cell.reset();
      }
      tooltip_last_item("Inspect settings for this track class.");
    }
    if (!selected_class_.empty()) {
      const auto decl = "track_class." + selected_class_;
      std::string origin = "Default";
      if (view.result) for (const auto& preset : view.result->presets)
        if (preset.tree.find_path(decl)) origin = "Preset · " + preset.name;
      if (view.doc->find(decl)) origin = "Defined in this scenario";
      text_wrapped(origin);
      const auto* spec = view.form->find("track_class.*.inherit");
      const auto* parent = spec ? effective_value(key_row(view,*spec,selected_class_)) : nullptr;
      if ((!parent || !parent->is_string()) && (!spec || (!view.show_all && !default_view_field(view,*spec,selected_class_))))
        ImGui::TextUnformatted("Parent class   None");
    }
  }
  for (const RowGroup& g : groups) {
    if (g.page != page) continue;
    auto rows = build_rows(view, g);
    const bool target = nav && requested_group(f, g);
    for (auto& row : rows)
      row.locked = !unlock_ && is_reference(row);
    if (!view.show_all) std::erase_if(rows, [&](const KeyRow& r) {
      return !(target && nav->to.path == r.path) && !default_view_field(view, *r.field, r.cls);
    });
    if (g.kind == GroupKind::CLASS && g.cls != selected_class_) continue;
    std::erase_if(rows,[&](const KeyRow& row) {
      return inactive(row.path) && !(target && nav->to.path == row.path);
    });
    for (auto& row : rows) if (inactive(row.path)) row.locked = row.inactive = true;
    if (rows.empty()) continue;
    const auto marks = group_marks(view, g);
    std::string label = g.title;
    if (marks) label += " · " + count_text(marks, "finding", "findings");
    label += "###" + g.title;
    if ((target && nav->pending) || open_.opens(g.title, marks > 0)) ImGui::SetNextItemOpen(true);
    const bool redundant = rows.size() == 1 && g.title == field_label(rows.front(),str) && !marks;
    if (g.kind != GroupKind::CLASS && g.title != "Duration" && !redundant && g.title != ed::destination(page).name) {
      const bool collapse_random = page == ed::SetupPage::Run && g.title == "Random inputs" && ctx.scale >= 1.5f;
      const bool open = ui::disclosure(label.c_str(), collapse_random ? 0 : ImGuiTreeNodeFlags_DefaultOpen);
      if (page == ed::SetupPage::Run && g.title == "Random inputs") e.random_inputs_open = open;
      if (!open) continue;
      reveal_header(f, g);
    }
    if (page == ed::SetupPage::Run && g.title == "Random inputs") {
      random_scope();
      if (e.random_run_only && can_edit_scenario(ctx.vm.state)) continue;
    }
    ImGui::PushID(g.title.c_str());
    if (g.title == "Source details") {
      const auto file = view.doc->base_path().filename().u8string();
      text_wrapped("Source file   " + std::string(file.begin(),file.end()));
      tooltip_last_item(e.file_path());
    }
    if (g.title == "Beam timing and pointing") text_wrapped(str.tr("editor_panels.settings.dwell_rule"));
    if (g.kind == GroupKind::CLASS && f.view.editable && std::find(declared.begin(), declared.end(), g.cls) != declared.end()) {
      ImGui::BeginDisabled(!f.view.editable);
      if (ImGui::Button(str.tr("editor_panels.class.delete"))) {
        submit(ctx, e, [cls = g.cls](ed::ScenarioDoc& d) { return ed::delete_class(d, cls); });
      }
      ImGui::EndDisabled();
      tooltip_last_item(f.view.editable ? "Remove this scenario’s settings for the class." : "Inputs are read-only for this run.");
    }
    RowTableOut out;
    draw_row_table("##rows", rows, states_, f.env, out);
    submit_edits(ctx, e, rows, out);
    ImGui::PopID();
  }
  if (page == ed::SetupPage::Classes) class_tools(ctx,f);
  if (page == ed::SetupPage::Recording) recording_files(view);
  ImGui::PopID();
}

void SettingsPanel::audit(PanelContext& ctx, const ScreenFrame& f) {
  audit_copyable_ = false;
  if (focus_filter_) { ImGui::SetKeyboardFocusHere(); focus_filter_ = false; }
  const float clear_width = ImGui::CalcTextSize("Clear filters").x + 2 * ImGui::GetStyle().FramePadding.x;
  ImGui::SetNextItemWidth(-clear_width - ImGui::GetStyle().ItemSpacing.x);
  input_text("##filter", "Find setting or value", filter_);
  tooltip_last_item("Find a setting by name, value, owner or source.");
  ImGui::SameLine();
  ImGui::BeginDisabled(filter_.empty() && !only_set_ && !reference_only_);
  if (ImGui::Button("Clear filters")) {
    filter_.clear(); only_set_ = reference_only_ = false;
  }
  ImGui::EndDisabled();
  ui::hover_reason("Clear the search and restore the default filters.");
  sim::gui::ui::checkbox(ctx.str.tr("editor_panels.settings.only_set"), &only_set_);
  tooltip_last_item("Show settings declared by this scenario.");
  const auto reveal = ctx.str.tr("editor_panels.settings.show_all");
  ui::same_line_if_fits(reveal);
  sim::gui::ui::checkbox(reveal, &reference_only_);
  tooltip_last_item(ctx.str.tr("editor_panels.settings.reference_tip"));
  auto view = f.view;
  view.show_all = true;
  auto groups = settings_groups(view);
  const auto policy = loaded_policy(f.screens.editor->policy(), view);
  auto plugins = policy.plugins();
  if (const auto& override = f.screens.editor->policy_override()) plugins.insert(plugins.end(),override->begin(),override->end());
  for (auto& g : policy_groups(view, plugins)) groups.push_back(std::move(g));
  for (auto& g : scenario_groups(view)) groups.push_back(std::move(g));

  const auto lower = [](std::string text) {
    std::transform(text.begin(),text.end(),text.begin(),[](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
  };
  const std::string query = lower(filter_);
  auto* nav = f.env.navigation;
  bool temporarily_revealed = false;
  std::size_t matches = 0;
  std::optional<Destination> selected_owner;
  std::stable_sort(groups.begin(),groups.end(),[](const auto& a,const auto& b){ return a.page < b.page; });
  std::string previous_owner;
  if (ImGui::BeginTable("##audit", 3, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                        {0,ui::table_height(10000,1,ImGui::GetFrameHeightWithSpacing())})) {
    ImGui::TableSetupScrollFreeze(0,1);
    ImGui::TableSetupColumn("Setting",ImGuiTableColumnFlags_WidthStretch,1.35f);
    ImGui::TableSetupColumn("Value",ImGuiTableColumnFlags_WidthStretch,1.35f);
    ImGui::TableSetupColumn("Source",ImGuiTableColumnFlags_WidthStretch,.85f);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    const char* tips[] = {"Identifies the exact configuration setting.", "Shows the value for the selected setting and scope.",
                          "Identifies the configuration layer that supplied the effective value."};
    for (int col = 0; col < 3; ++col) {
      ImGui::TableSetColumnIndex(col);
      ImGui::TableHeader(ImGui::TableGetColumnName(col));
      tooltip_last_item(tips[col]);
    }
    for (const auto& group : groups) for (const auto& r : build_rows(view, group)) {
      const bool target = group.page == ed::SetupPage::Audit && nav && nav->to.kind == DestinationKind::FIELD &&
                          nav->to.path == r.path;
      const auto label = r.path == "evaluation.cap.f_max" ? std::string("Maximum failure share") : field_label(r, ctx.str);
      const auto run_value = run_override_value(*f.screens.editor,r.path);
      const auto* value = run_value ? &*run_value : effective_value(r);
      auto shown = value ? display_field_value(r, *value) : std::string("—");
      const char* supplied = view.doc->supplied_text(r.path);
      if (supplied) shown = supplied;
      if (shown.empty()) shown = "—";
      if (r.path == "evaluation.cap.f_max" && value && value->is_float()) shown = share_text(value->as_float());
      const auto source = supplied ? "Supplied example" : run_value ? "This run only" : source_text(r, view.result, ctx.str);
      const auto owner = ed::destination(group.page);
      const std::string owner_name = group.page == ed::SetupPage::Audit ? group.title : owner.name;
      const bool excluded = (only_set_ && !r.doc_value) ||
          (!reference_only_ && (!r.doc_value && (r.path == "logging.detail_runs_per_cell" || (r.field && r.field->layer == core::registry::Layer::kReference)))) ||
          (!query.empty() && lower(label + " " + (value ? copy_text(*value) : "") + " " + r.path + " " + shown + " " + source + " " + owner_name).find(query) == std::string::npos);
      if (excluded && !target) continue;
      temporarily_revealed |= excluded && target;
      if (previous_owner != owner_name) {
        ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
        table_group_heading(owner_name,false);
        previous_owner = owner_name;
      }
      ++matches;
      ImGui::TableNextRow();
      ImGui::PushID(r.path.c_str());
      const std::string cells[] = {label,shown,source};
      constexpr const char* cell_names[] = {"audit/field", "audit/value", "audit/source"};
      auto& selected = f.screens.editor->selected_cell;
      bool row_selected = false;
      for (int column = 0; column < 3; ++column) {
        ImGui::TableSetColumnIndex(column);
        ImGui::PushID(column);
        const bool marked = selected && selected->field == r.path && selected->cell == cell_names[column];
        bool activated = selectable_wrapped("##cell",cells[column],marked);
        if (column == 0 && target && nav->pending) {
          ImGui::FocusWindow(ImGui::GetCurrentWindow());
          reveal_last_item(*nav);
          activated = true;
        }
        if (activated && !marked) {
          if (!target && ctx.navigation) ctx.navigation->remember_location();
          f.screens.editor->inspected_path = r.path;
        }
        if (activated || marked) {
          const auto exact = column == 0 ? r.path : column == 1 ? (value ? copy_text(*value) : std::string{}) : cells[column];
          selected = ed::SelectedSetupCell{r.path,cell_names[column],source,exact};
          row_selected = true;
          audit_copyable_ = ImGui::IsItemVisible() && (column != 1 || value != nullptr);
        }
        const auto variant = value && value->is_string() ? variant_text(value->as_string(), variant_owner(r)) : VariantText{};
        if (column == 1 && supplied)
          tooltip_last_item(r.doc_value ? "Stored text: " + copy_text(*r.doc_value) : "The example file has no stored text for this field.");
        else tooltip_last_item(column == 2 ? source : column == 1 && shown == "—" ? "This setting has no applicable value." : column == 1 && variant.recognized ? variant.tooltip : field_tip(r,ctx.str,f.env.registry));
        ImGui::PopID();
      }
      if (row_selected) ui::fill_selected_row();
      if (row_selected && group.page != ed::SetupPage::Audit) {
        if (run_value && (r.path == "run.master_seed" || r.path == "run.index"))
          selected_owner = Destination{ScreenId::RUN_CONTROL,DestinationKind::FIELD,
                                      r.path == "run.master_seed" ? "###runctl_seed" : "###runctl_run_index"};
        else {
          selected_owner = Destination{owner.screen,DestinationKind::FIELD,r.path};
          if (run_value && r.path == "policy.plugins") selected_owner->subfield = "run-only";
        }
      }
      ImGui::PopID();
    }
    if (!matches) {
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      text_wrapped("No matching inputs.");
    }
    ImGui::EndTable();
  }
  if (selected_owner && ImGui::Button("Show setting")) ctx.actions.reveal(*selected_owner);
  if (temporarily_revealed && ImGui::Button(ctx.str.tr("navigation.restore_filter")))
    ctx.actions.navigation.reset();
}

bool SettingsPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  if (k == PanelShortcut::COPY) {
    if (audit_visible_ && !audit_copyable_) return false;
    return copy_selected_cell(ctx);
  }
  if (k == PanelShortcut::FILTER && audit_visible_) {
    focus_filter_ = true;
    return true;
  }
  return false;
}

}  // namespace
}  // namespace editor_panels

namespace panels {

std::unique_ptr<Panel> make_settings_panel() { return std::make_unique<editor_panels::SettingsPanel>(); }

}  // namespace panels
}  // namespace sim::gui
