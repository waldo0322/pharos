// SPDX-License-Identifier: MIT
#include "gui/panels/editor/setup_inspector.hpp"
#include "gui/panels/editor/recording_files.hpp"
#include "gui/editor/output_path.hpp"
#include "gui/panels/editor/panel_common.hpp"
#include "gui/panels/editor/scenario_model.hpp"
#include "gui/panels/editor/policy_view.hpp"
#include "gui/display/policy_identity.hpp"
#include "gui/panels/editor/ui_util.hpp"

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

#include <algorithm>
#include <charconv>
#include "core/config/path.hpp"
#include <cctype>
#include <cstdio>
#include <set>
#include "gui/app/navigation_ui.hpp"
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"
#include "gui/model/run_info.hpp"
#include "gui/panels/runctl/run_folder.hpp"

namespace sim::gui::editor_panels {
namespace {
std::string seconds(Time us) { return plain_number(us / 1e6); }

std::string time_range(Time first, Time last) {
  return seconds(first) + (first == last ? "" : " – " + seconds(last)) + " s";
}

std::string allowed_range(std::string range, std::string unit) {
  const auto comma = range.find(',');
  if (range.size() < 5 || comma == range.npos || (range.front() != '(' && range.front() != '[') ||
      (range.back() != ')' && range.back() != ']')) return range + (unit.empty() ? "" : " " + unit);
  const auto trim = [](std::string value) {
    const auto start = value.find_first_not_of(' ');
    return start == value.npos ? std::string{} : value.substr(start, value.find_last_not_of(' ') - start + 1);
  };
  auto low = trim(range.substr(1,comma-1));
  auto high = trim(range.substr(comma+1,range.size()-comma-2));
  std::string result;
  if (high == "inf") result = (range.front() == '(' ? "above " : "from ") + low;
  else if (low == "-inf") result = (range.back() == ')' ? "below " : "up to ") + high;
  else if (range.front() == '[' && range.back() == ']') result = low + " – " + high;
  else result = (range.front() == '(' ? "above " : "from ") + low +
                (range.back() == ')' ? ", below " : ", up to ") + high;
  return result + (unit.empty() ? "" : " " + unit);
}

}  // namespace

std::string finding_text(const cfg::Message& message, const EditorView& view, const Strings& str, bool compact_pair) {
  if (message.rule == "SCN_MINSEP") {
    auto label = [&](std::int64_t id) {
      if (view.result && view.result->preview) for (const auto& target : view.result->preview->targets)
        if (target.target_id == id) return compact_pair && !target.label.empty() ? std::string(target.label) : target_label(id,target.label);
      return target_label(id);
    };
    constexpr std::string_view marker = "with target id ";
    const auto at = message.text.find(marker);
    std::int64_t other = -1;
    if (at != message.text.npos && std::from_chars(message.text.data()+at+marker.size(),
        message.text.data()+message.text.size(),other).ec == std::errc{}) {
      if (compact_pair) return label(message.target_id) + " and " + label(other);
      return "Target " + label(message.target_id) + " comes closer than the minimum separation to " + label(other) + ".";
    }
    return "Target " + label(message.target_id) + " violates the minimum separation.";
  }
  // Rules about several settings at once: their sentence names all of them.
  for (const std::string_view rule : {"X2:", "X3:", "X25: band_edges_m", "X30:"})
    if (message.text.starts_with(rule)) return plain_reason(message.rule, message.text);
  if (message.rule == "CFG_UNKNOWN_KEY") return "Unrecognized input “" + message.path + "”.";
  if (const auto missing = ed::missing_may_change(message)) {
    const auto id = message.text.substr(0,message.text.find(" requires "));
    std::string names;
    for (const auto& token : *missing) names += std::string(names.empty() ? "" : ", ") + variant_text(token).name;
    return display::component_label(id) + " needs permission for " + names +
        ". Fix it with Add required permissions under Scheduling policy > Policy permissions.";
  }
  // A finding about the policies names the policy and the reason, but no single setting.
  if (message.rule == "CFG_PLUGIN" || message.rule == "CFG_PLUGIN_RULE") return message.text;
  if (message.path.empty() || message.path == "-") {
    if (auto stopped = stopped_check(message.rule,message.text); !stopped.empty()) return stopped;
    return plain_reason(message.rule,message.text);
  }
  auto field = view.form->locate(message.path,*view.doc);
  // The path of a finding about a whole target or group ends with ']'. A group member is no element of the document.
  if (field && field->section && message.path.ends_with(']') && !message.text.empty()) {
    const auto open = message.path.find('[') + 1;
    const auto name = field->element ? element_label(*view.doc,*field->section,*field->element)
                                     : message.path.substr(open,message.path.size()-open-1);
    if (*field->section == ed::Section::TARGET)
      return target_finding(message.rule,message.target_id >= 0 ? target_label(message.target_id,name) : name,message.text);
    const auto text = "Target group " + name + ": " + plain_reason(message.rule,message.text);
    return text.ends_with('.') ? text : text + ".";
  }
  auto label = field && field->field ? field_label(key_row(view,*field->field,field->cls),str) : std::string("Input");
  if (field && field->section && field->element) {
    const auto name = element_label(*view.doc,*field->section,*field->element);
    label = (*field->section == ed::Section::GROUP ? "Target group " : "Target ") + name + ": " + label;
  } else if (field && !field->cls.empty()) label = "Class " + variant_cell(field->cls) + ": " + label;
  if (message.text.starts_with("X25: values")) return label + ": " + plain_reason(message.rule, message.text);
  if (auto unused = unused_setting(label,message.path,message.text); !unused.empty()) return unused;
  if (message.text.find("not in policy.plugins") != message.text.npos || message.text.find("not used by this run") != message.text.npos) {
    if (field && !field->cls.empty() && message.text.find("class " + field->cls + " is not used by this run") != message.text.npos)
      return "Class " + variant_cell(field->cls) + " is unused in this run. Its " +
          field_label(key_row(view,*field->field,field->cls),str) + " setting has no effect.";
    if (message.path.starts_with("alg.edf.") && field && !field->cls.empty() && message.text.find("not in policy.plugins") != message.text.npos)
      return "Static revisit table settings of class " + variant_cell(field->cls) +
          " (range bands, revisit periods, dwells per look) are ignored by the selected policy.";
    if (message.path == "logging.perf_probe") return label + " has no effect in this version.";
    return label + " is set but unused by the selected policy.";
  }
  if (message.rule == "CFG_LAMBDA") return label + ": " + plain_reason(message.rule,message.text) + ".";
  if (message.text.find("must be declared") != message.text.npos)
    return label + (message.path.starts_with("search.block") ? " is required for reserved search." : " is required.");
  const auto reason = plain_reason(message.rule,message.text);
  auto text = label + (message.value.empty() || message.value == "-" ? "" : " = " + message.value) +
      (message.error() ? " has an invalid value" : " needs review");
  if (!reason.empty()) text += ": " + reason;
  return text.ends_with('.') ? text : text + ".";
}

std::vector<OverviewLine> overview_lines(const ed::EditorService& e) {
  std::vector<OverviewLine> lines;
  if (!e.doc()) return lines;
  const auto& doc = *e.doc();
  const auto n = doc.element_count(ed::Section::GROUP);
  std::int64_t members = 0;
  bool counted = true;
  for (std::size_t i = 0; i < n; ++i) {
    const auto* count = doc.element(ed::Section::GROUP, i)->find("count");
    if (!count || !count->is_int() || count->as_int() < 0 || count->as_int() > INT64_MAX - members) counted = false;
    else members += count->as_int();
  }
  if (n) lines.push_back({(counted ? count_text(members, "target", "targets") + " in " : "") + grouped_integer(n) +
      (n == 1 ? " group (" + element_label(doc,ed::Section::GROUP,0) + ")" : " groups"),
      "Number of targets generated by the scenario's groups.","Targets in groups"});
  else {
    lines.push_back({"0","This scenario defines no target groups.","Targets in groups"});
    lines.push_back({"—","An appearance window applies to a generated target group.","Appearance window"});
  }
  for (std::size_t i = 0; i < n; ++i) {
    const auto* group = doc.element(ed::Section::GROUP,i);
    const auto* spawn = group->find("spawn_us");
    if (spawn && spawn->is_array() && spawn->as_array().size() == 2) {
      const auto& bounds = spawn->as_array();
      if (bounds[0].is_int() && bounds[1].is_int())
        lines.push_back({numeric_list("target_group.spawn_us", {static_cast<double>(bounds[0].as_int()),
                       static_cast<double>(bounds[1].as_int())}, "µs") + " (group " + element_label(doc,ed::Section::GROUP,i) + ")",
                        "Earliest and latest allowed appearance times for this group, in simulation seconds.","Appearance window"});
    }
  }
  lines.push_back({grouped_integer(doc.element_count(ed::Section::TARGET)),
                   "Counts targets with their own flight definition.","Individual targets"});
  const auto* result = e.displayed_validation();

  const bool current = result && result->input.revision == doc.revision();
  const bool pending = e.validating() || !current;
  if (const auto* p = !pending && result->preview ? &*result->preview : nullptr; p && !p->targets.empty()) {
    std::size_t present = 0;
    bool sampled = false;
    for (const auto& t : p->targets) if (!t.trail.empty()) {
      const auto appearance = t.trail.front().first;
      sampled = true;
      present += appearance == 0;
    }
    if (sampled) {
      lines.push_back({grouped_integer(present),
                       "Targets with a planned position at the start of the simulation.","Present at start"});
    }
  }
  if (!pending && result->config) {
    const auto& tree = result->config->tree;
    const auto* mode = tree.find_path("models.MDL-RRM-SEARCH-v1");
    const auto* frame = tree.find_path("search.frame_us");
    const auto* count = tree.find_path("search.dwells_per_frame");
    const auto* dwell = tree.find_path("radar.dwell_time_us");
    const auto* switching = tree.find_path("radar.beam_switch_us");
    if (mode && mode->is_string() && mode->as_string() == "SCHEDULED" && frame && frame->is_int() &&
        frame->as_int() > 0 && count && count->is_int() && dwell && dwell->is_int() && switching && switching->is_int()) {
      const double cost = static_cast<double>(dwell->as_int()) + static_cast<double>(switching->as_int());
      const auto share = share_text(count->as_int() * cost / frame->as_int());
      lines.push_back({grouped_integer(count->as_int()) + " search jobs (one dwell each) per " + seconds(frame->as_int()) +
                       " s search frame · " + share + " of beam time",
                       "Job: a request for beam time that the scheduler dispatches. Each search job uses one dwell.","Search"});
    } else if (mode && mode->is_string() && mode->as_string() == "NONE") {
      lines.push_back({"No search jobs","Search is disabled in this scenario.","Search"});
    } else if (mode && mode->is_string() && mode->as_string() == "RESERVED") {
      const auto* block = tree.find_path("search.block_us");
      const auto* period = tree.find_path("search.block_period_us");
      if (block && block->is_int() && period && period->is_int() && period->as_int() > 0)
        lines.push_back({seconds(block->as_int()) + " s reserved every " + seconds(period->as_int()) + " s",
                         "Search reserves periodic blocks of beam time.","Search"});
    }
  }
  if (std::none_of(lines.begin(),lines.end(),[](const auto& row){return row.label == "Present at start";}))
    lines.push_back({pending ? "Pending" : "Unavailable","A checked scenario preview is needed to count targets at the start.","Present at start"});
  if (std::none_of(lines.begin(),lines.end(),[](const auto& row){return row.label == "Search";}))
    lines.push_back({pending ? "Pending" : "Unavailable",pending ? "Checking the search settings." : "Fix the errors in Input checks to see search demand.","Search"});
  // While a check runs, only a level that this file states is known: a preset can supply another one.
  const auto* level = !pending && result->config ? result->config->tree.find_path("logging.level") : doc.find("logging.level");
  if (!level && !pending) {
    KeyRow row;
    row.path = "logging.level";
    row.field = e.form().find(row.path);
    level = inherited_value(row, result);
  }
  if (level && level->is_string()) {
    const auto& l = level->as_string();
    lines.push_back({recording_description(l),"Files recorded for the run and replay availability.","Recording"});
  } else lines.push_back({pending ? "Pending" : "Unavailable",pending ? "Checking the recording level." : "Fix the input errors to see the checked recording level.","Recording"});
  return lines;
}

float findings_height_limit(float available, float scale) {
  const float row = ui::row_height();
  const float minimum = 4 * ImGui::GetFrameHeightWithSpacing() + 4 * row + ImGui::GetStyle().WindowPadding.y;
  return std::min(std::max(minimum, available - (scale >= 1.5f ? 6.f : 12.f) * row),
                  std::max(1.f, available - 2 * row));
}

namespace {
class Inspector final : public Panel {
  Restore bookmark() override { return remember(filter_, selected_, errors_, warnings_); }
  std::string filter_, selected_;
  bool errors_ = true, warnings_ = true, focus_filter_ = false;
  std::uint64_t job_ = UINT64_MAX;
  std::set<std::string> expanded_rules_;

  void draw(PanelContext& ctx) override {
    auto* e = editor_screens(ctx).editor;
    if (!e || !e->doc()) { ImGui::TextUnformatted("No open scenario."); return; }
    auto view = make_view(*e, ctx.vm.state);
    if (ctx.id == ScreenId::EVENTS && !view.result) view.result = e->displayed_validation();
    if (ctx.id != ScreenId::EVENTS) {
      const auto& path = e->inspected_path;
      if (path.starts_with("component:") && path.size() == 11 && path.back() >= '0' && path.back() <= '2') {
        auto model = loaded_policy(e->policy(),view);
        if (editor_screens(ctx).run_policy && e->policy_override()) model.load(*e->policy_override());
        const auto slot = static_cast<ed::Slot>(path.back() - '0');
        if (const auto* item = model.chosen(slot)) {
          ui::detail_heading("Component details ·",item_label(*item));
          ui::detail_actions();
          if (ImGui::Button("Copy component ID")) ctx.actions.copy_text(item->alg_id);
          if (ui::begin_detail_values()) {
            text_wrapped(component_description(*item));
            const auto screens = editor_screens(ctx);
            if (screens.schema) {
              auto row = component_details(model,item->alg_id,view,*screens.schema,e->validating());
              if (row) {
                auto rows = meta_table(*row,ctx.str);
                const auto exact = [](std::string_view key) {
                  return key.ends_with(".alg_id") || key.ends_with(".variant") || key.ends_with(".decisions") ||
                         key.ends_with(".deviation") || key.ends_with(".counters") || key.ends_with(".citations") || key.ends_with(".admission_release_rule");
                };
                if (ImGui::BeginTable("component-properties",2)) {
                  for (const auto& [key,value] : rows) if (!exact(key)) {
                    ui::detail_identity(ctx.str.tr(key),value);
                    if (key.ends_with(".l2_mode") && value == "—") tooltip_last_item("The component does not state it.");
                    if (key.ends_with(".basis")) tooltip_last_item("How the component's model or parameter values were established. A design value was chosen by the model designer.");
                  }
                  ImGui::EndTable();
                }
                if (ui::exact_values()) {
                  text_wrapped("Recorded short name   " + row->short_name);
                  for (const auto& [key,value] : rows)
                    if (exact(key)) text_wrapped(std::string(ctx.str.tr(key)) + "   " + (key.ends_with(".variant") ? row->variant : value));
                }
              }
            }
          }
          ImGui::EndChild();
        } else {
          const bool dispatch = slot == ed::Slot::L2;
          const auto* name = dispatch ? ctx.str.tr("editor.policy.host_dispatch") :
              slot == ed::Slot::L3 ? "No admission component" : "Observation requests (L1)";
          ui::detail_heading("Component details ·", name);
          if (dispatch) {
            ui::detail_actions();
            ImGui::BeginDisabled();
            ImGui::Button("Copy component ID");
            ImGui::EndDisabled();
            ui::hover_reason("The built-in dispatcher has no plug-in component ID.");
          }
          text_wrapped(ctx.str.tr(dispatch ? "editor_tips.empty_two" : slot == ed::Slot::L3 ? "editor_tips.empty_three" : "editor_tips.empty_one"));
          if (dispatch && ImGui::BeginTable("built-in-dispatch-properties",2)) {
            ui::detail_identity("Short name","EDF");
            ui::detail_identity("Policy layers",ctx.str.tr("editor_panels.policy.slot_l2"));
            ui::detail_identity("Required plug-in API","—");
            tooltip_last_item("EDF is built into the scheduler and uses no plug-in API.");
            ui::detail_identity("Dispatch mode",ctx.str.tr("editor_panels.policy.dispatch_edf"));
            tooltip_last_item("How the dispatcher picks the next job and whether it can interrupt a running job.");
            ui::detail_identity("Required permissions","None");
            ui::detail_identity("Uses random numbers","No");
            ui::detail_identity("Basis","Built-in scheduling rule");
            tooltip_last_item("The scheduler implements non-preemptive earliest-deadline-first dispatch directly.");
            ImGui::EndTable();
          }
        }
        return;
      }
      const auto loc = view.form->locate(path,*view.doc);
      if (!loc) { ImGui::TextWrapped("Select a setting in the editor to inspect its source and bounds."); return; }
      const auto r = !loc->field ? unknown_row(view,path) : loc->section && loc->element ?
          element_row(view,*loc->section,*loc->element,*loc->field) : key_row(view,*loc->field,loc->cls);
      auto heading = field_label(r,ctx.str);
      if (r.field) {
        const auto unit = unit_label(*r.field);
        if (!unit.empty() && r.field->path != "alg.edf.*.period_us" && r.path != "run.end_us") heading += " (" + unit + ")";
      }
      if (loc->section && loc->element)
        heading += " · " + element_label(*view.doc,*loc->section,*loc->element);
      else if (!loc->cls.empty()) heading += " · " + variant_cell(loc->cls);
      ui::detail_heading("Selected setting ·",heading);
      const auto run_value = run_override_value(*e,r.path);
      // A saved seed can be inspected while a different seed is active for this run.
      const auto& cell = e->selected_cell;
      const bool saved = cell && cell->field == path && cell->source != "This run only";
      const bool use_override = run_value.has_value() && !saved;
      const auto* value = use_override ? &*run_value : effective_value(r);
      const auto* selected_value = value;
      std::size_t band = 0;
      if (value && value->is_array() && cell && cell->field == path &&
          cell->cell.starts_with("value[") && cell->cell.ends_with("]")) {
        const char* end = cell->cell.data() + cell->cell.size() - 1;
        const auto index = std::from_chars(cell->cell.data() + 6, end, band);
        if (index.ec == std::errc{} && index.ptr == end && band < value->as_array().size())
          selected_value = &value->as_array()[band];
      }
      ui::detail_actions();
      if (!r.field && view.editable && !editor_screens(ctx).protected_inputs) {
        if (ImGui::Button("Remove input") && submit(ctx, *e, edit_of(r,FieldEdit::revert()))) {
          e->inspected_path.clear();
          e->selected_cell.reset();
          ctx.actions.reveal({ScreenId::EVENTS});
          return;
        }
        ui::same_line_if_fits("Copy exact value");
      }
      ImGui::BeginDisabled(!value);
      if (ImGui::Button("Copy exact value") && selected_value) ctx.actions.copy_text(copy_text(*selected_value));
      ImGui::EndDisabled();
      if (!value) ui::hover_reason("This setting has no value to copy.");
      ui::same_line_if_fits("Copy setting path");
      if (ImGui::Button("Copy setting path")) ctx.actions.copy_text(r.path);
      if (ui::begin_detail_values()) {
        text_wrapped(field_tip(r,ctx.str,editor_screens(ctx).registry));
        const char* supplied = view.doc->supplied_text(r.path);
        std::string shown = supplied ? supplied : value ? display_field_value(r, *value) : "";
        if (selected_value != value)
          shown = display_field_value(r, *selected_value) + " (band " + std::to_string(band + 1) + ") · all bands: " + shown;
        if (!shown.empty()) text_wrapped("Value   " + shown);
        std::string source = supplied ? "Supplied example" : use_override ? "This run only" : source_text(r,view.result,ctx.str);
        if (editor_screens(ctx).protected_inputs && r.path.starts_with("alg.")) source = "A's scenario · " + source;
        if (e->baseline_components && r.path == "run.end_us") source = "Same as A";
        text_wrapped("Source   " + source);
        if (r.origin && view.result) for (const auto& name : shadowed_presets(r,view.result->presets))
          text_wrapped("Overridden preset   " + preset_title(view.result,name));
        if (r.field) {
          const auto unit = unit_label(*r.field);
          if (r.field->path == "alg.edf.*.period_us") text_wrapped("Allowed   0.1 – 10 s");
          else if (r.path == "run.master_seed") text_wrapped("Allowed   0 – " + grouped_integer(INT64_MAX));
          else if (r.path == "run.end_us") text_wrapped("Allowed   0.000001 – 2,251,799,813.685247 s");
          else if (r.field->path == "alg.qram.*.gamma") text_wrapped("Allowed   above 0, up to 1,000,000");
          else if (r.field->path == "tracker.gate.gamma") text_wrapped("Allowed   6.25 – 21.11");
          else if (r.path == "radar.dwell_time_us") text_wrapped("Allowed   188 – 1000000 µs");
          else if (!r.field->range.empty()) text_wrapped("Allowed   " + allowed_range(r.field->range,unit));
          if (!r.field->default_text.empty()) {
            const auto parsed = cfg::parse_set("x=" + r.field->default_text);
            const auto display = parsed.has_equals && parsed.issues.empty() ? display_field_value(r,parsed.assignment.value) : r.field->default_text;
            text_wrapped("Default   " + display);
          }
          else if (r.field->declaration_required) {
            std::string requirement = effective_value(r) ? "Required   Yes" : "Required. Set this value in the scenario or a preset.";
            if (r.path.starts_with("alg.") && r.field->element) {
              auto model = loaded_policy(e->policy(),view);
              if (editor_screens(ctx).run_policy && e->policy_override()) model.load(*e->policy_override());
              const auto active = model.plugins();
              const auto& owners = r.field->element->item;
              const auto name = parameter_component(*r.field,model);
              if (!name.empty() && std::none_of(owners.begin(),owners.end(),[&](const auto& id) {
                    return std::find(active.begin(),active.end(),id) != active.end();
                  })) requirement = "Required   Only when " + name + " is selected";
            }
            text_wrapped(requirement);
          }
        }
        if (ui::exact_values()) {
          text_wrapped("Field path   " + r.path);
          if (r.path == "run.end_us" && r.field) text_wrapped("Allowed (µs)   " + r.field->range);
          text_wrapped("Value in file   " + (r.edited ? (r.file_value ? copy_text(*r.file_value) : "Not set") :
              r.doc_value ? copy_text(*r.doc_value) : "Not set"));
          if (value) text_wrapped("Effective value   " + copy_text(*value));
        }
      }
      ImGui::EndChild();
      return;
    }
    const bool checking = !view.result || e->validating() || view.result->input.revision != e->doc()->revision();
    if (checking) ImGui::TextUnformatted("Checking inputs…");
    if (!view.result) return;
    struct DisabledWhileChecking {
      explicit DisabledWhileChecking(bool disabled) { ImGui::BeginDisabled(disabled); }
      ~DisabledWhileChecking() { ImGui::EndDisabled(); }
    } disabled(checking);
    const auto& messages = view.result->messages;
    const auto errors = std::count_if(messages.begin(),messages.end(),[](const auto& m){ return m.error(); });
    const auto counts = count_text(errors, "error", "errors") + " · " + (errors ?
        std::string(errors == 1 ? "the other checks run once it is fixed" : "the other checks run once these are fixed") :
        count_text(messages.size(), "warning", "warnings"));
    text_wrapped(counts);
    if (!errors && !messages.empty() && can_edit_scenario(ctx.vm.state)) ImGui::TextWrapped("Warnings do not block Start run.");
    if (!e->inspected_path.empty()) selected_.clear();
    if (job_ != view.result->input.job) { selected_.clear(); job_ = view.result->input.job; }
    const bool requested = ctx.actions.navigation && ctx.actions.navigation->pending && ctx.actions.navigation->to.screen == ScreenId::EVENTS;
    if (requested) {
      const auto first = std::find_if(messages.begin(),messages.end(),[](const auto& m){ return m.error(); });
      if (first != messages.end()) selected_ = first->line();
      errors_ = warnings_ = true; filter_.clear();
    }
    sim::gui::ui::checkbox("Errors",&errors_);
    tooltip_last_item("Show findings that block Start.");
    const float warnings_width = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x +
                                 ImGui::CalcTextSize("Warnings").x;
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + warnings_width <=
        ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) ImGui::SameLine();
    sim::gui::ui::checkbox("Warnings",&warnings_);
    tooltip_last_item("Show findings that allow the run to proceed.");
    ImGui::TextUnformatted("Find finding or setting");
    if (focus_filter_) { ImGui::SetKeyboardFocusHere(); focus_filter_ = false; }
    const float clear_width = ImGui::CalcTextSize("Clear filters").x + 2 * ImGui::GetStyle().FramePadding.x;
    ImGui::SetNextItemWidth(-clear_width - ImGui::GetStyle().ItemSpacing.x);
    input_text("##checks","e.g. seed",filter_);
    tooltip_last_item("Find a message by text, input, rule, source or value.");
    ImGui::SameLine();
    ImGui::BeginDisabled(errors_ && warnings_ && filter_.empty());
    if (ImGui::Button("Clear filters")) {
      filter_.clear(); errors_ = warnings_ = true;
    }
    ImGui::EndDisabled();
    ui::hover_reason("Restore both severity filters and clear the search.");
    auto lower = [](std::string value) {
      std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
      return value;
    };
    const auto query = lower(filter_);
    const cfg::Message* chosen = nullptr;
    std::vector<std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < messages.size(); ++i) {
      const auto& m = messages[i];
      if (m.error() ? !errors_ : !warnings_) continue;
      if (!query.empty() && lower(m.line() + " " + finding_text(m,view,ctx.str)).find(query) == std::string::npos) continue;
      auto group = std::find_if(groups.begin(),groups.end(),[&](const auto& g) {
        return !m.error() && !messages[g.front()].error() && messages[g.front()].rule == m.rule;
      });
      if (group == groups.end()) groups.push_back({i}); else group->push_back(i);
    }
    std::stable_partition(groups.begin(),groups.end(),[&](const auto& group){ return messages[group.front()].error(); });
    int rows = 0;
    for (const auto& group : groups) {
      ++rows;
      if (group.size() > 1 && expanded_rules_.contains(messages[group.front()].rule))
        rows += static_cast<int>(group.size());
    }
    const bool short_list = rows <= 3;
    const float reserve = selected_.empty() ? 0.f : ui::row_height()*8;
    float height = ui::table_height(std::max(3, rows),1,reserve);
    const auto* window = ImGui::GetCurrentWindow();
    if (!short_list && (window->ChildFlags & ImGuiChildFlags_AutoResizeY) && window->ParentWindow) {
      const float budget = findings_height_limit(window->ParentWindow->WorkRect.Max.y - window->Pos.y, ctx.scale);
      height = std::clamp(budget - ImGui::GetCursorPosY() - reserve, ui::row_height(),
                          (rows + 1) * ui::row_height());
    }
    const bool stacked = ctx.scale >= 1.5f &&
                         ImGui::GetContentRegionAvail().x < 17.0f * ImGui::GetFontSize();
    const auto flags = ImGuiTableFlags_RowBg | (stacked ? 0 : ImGuiTableFlags_Resizable) |
                       (stacked || short_list ? 0 : ImGuiTableFlags_ScrollY);
    if (ImGui::BeginTable(stacked ? "stacked-findings" : "findings",stacked ? 1 : 3,flags,
                          {0,stacked || short_list ? 0.0f : height})) {
      if (!stacked) ImGui::TableSetupScrollFreeze(0,1);
      if (!stacked) ui::table_column("Severity",false,"Warning");
      ui::table_column("Finding",true);
      if (!stacked) ui::table_column("Time (s)",false,"145.550");
      ImGui::TableHeadersRow();
      if (groups.empty()) {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(stacked ? 0 : 1);
        text_wrapped(messages.empty() ? "No errors or warnings." : "No matching findings.");
      }
      for (const auto& group : groups) {
        const auto& first = messages[group.front()];
        ImGui::PushID(first.rule.c_str());
        if (group.size() > 1) {
          ImGui::TableNextRow();
          ImGui::TableSetColumnIndex(0);
          text_colored(ui::text_color(first.error() ? ui::Tone::Error : ui::Tone::Warning), first.error() ? "Error" : "Warning");
          if (!stacked) ImGui::TableSetColumnIndex(1);
          std::string group_name = "Input warnings";
          if (first.rule == "SCN_MINSEP") group_name = ctx.str.tr("variant.v_w_minsep.name");
          else if (first.rule == "CFG_INACTIVE_KEY") {
            const auto all_match = [&](const auto& matches) {
              return std::all_of(group.begin(), group.end(), [&](auto i) { return matches(messages[i]); });
            };
            if (all_match([](const auto& m) { return m.path.starts_with("alg."); }))
              group_name = "Policy settings set but not used by the selected policy";
            else if (all_match([](const auto& m) { return m.text.find("is not used by variant RESERVED") != m.text.npos; }))
              group_name = "Search settings unused by reserved search";
            else group_name = "Settings not used in this run";
          }
          group_name += " (" + std::to_string(group.size()) + ")";
          const bool reveal_selected = requested && std::any_of(group.begin(),group.end(),
              [&](auto i){return selected_ == messages[i].line();});
          ImGui::SetNextItemOpen(reveal_selected || expanded_rules_.contains(first.rule));
          const auto origin = ImGui::GetCursorScreenPos();
          const bool group_open = ui::disclosure(("###"+group_name).c_str());
          ImGui::SetCursorScreenPos({origin.x + ImGui::GetTreeNodeToLabelSpacing(), origin.y});
          text_wrapped(group_name);
          if (!group_open) {
            expanded_rules_.erase(first.rule);
            ImGui::PopID();
            continue;
          }
          expanded_rules_.insert(first.rule);
        }
        for (const auto i : group) {
          const auto& m = messages[i];
          const auto exact = m.line();
          ImGui::PushID(static_cast<int>(i));
          ImGui::TableNextRow();
          ImGui::TableSetColumnIndex(0);
          const auto pos = ImGui::GetCursorScreenPos();
          if (ui::selected_row("##severity",selected_ == exact)) {
            selected_ = exact;
            e->inspected_path.clear();
            e->selected_cell.reset();
            if (m.error() && m.path.ends_with("].preset")) {
              if (ctx.navigation) ctx.navigation->remember_location();
              ctx.actions.reveal_validation(i);
            }
          }
          ImGui::SetCursorScreenPos(pos);
          const bool compact_pair = stacked && group.size() > 1 && m.rule == "SCN_MINSEP";
          if (!compact_pair) text_colored(ui::text_color(m.error() ? ui::Tone::Error : ui::Tone::Warning), m.error() ? "Error" : "Warning");
          if (selected_ == exact) chosen = &m;
          if (!stacked) ImGui::TableSetColumnIndex(1);
          if (group.size() > 1) ImGui::Indent(ImGui::GetTreeNodeToLabelSpacing());
          const auto time = time_readout(m.t_us);
          auto message = finding_text(m,view,ctx.str,compact_pair);
          if (compact_pair && m.t_us >= 0) message += " · " + time;
          text_wrapped(message);
          if (compact_pair) tooltip_last_item(finding_text(m,view,ctx.str));
          if (group.size() > 1) ImGui::Unindent(ImGui::GetTreeNodeToLabelSpacing());
          if (stacked) {
            if (!compact_pair && m.t_us >= 0) ImGui::TextUnformatted(time.c_str());
          } else {
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(m.t_us < 0 ? "—" : time.substr(0,time.size()-2).c_str());
          }
          ImGui::PopID();
        }
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    if (!chosen || !e->inspected_path.empty()) return;
    const auto index = static_cast<std::size_t>(chosen - messages.data());
    const auto dest = e->validation_destination(index);
    const bool aircraft = chosen->target_id >= 0 && chosen->t_us >= 0 && e->preview();
    const bool already_shown = aircraft && e->visible_preview_subject &&
        e->visible_preview_subject->first == chosen->target_id && e->visible_preview_subject->second == chosen->t_us;
    std::string finding_heading = chosen->error() ? "Error" : "Warning";
    if (aircraft) {
      const auto& targets = e->preview()->targets;
      const auto found = std::find_if(targets.begin(),targets.end(),[&](const auto& t){return t.target_id == chosen->target_id;});
      if (found != targets.end()) finding_heading += " · " + target_label(found->target_id,found->label);
    }
    if (chosen->t_us >= 0) finding_heading += " at " + time_readout(chosen->t_us);
    ui::detail_heading("Selected finding ·", finding_heading);
    ui::detail_actions();
    ImGui::BeginDisabled(!aircraft || already_shown);
    if (ui::link("Show target and time")) {
      Destination preview{ScreenId::SCENARIO,DestinationKind::SCREEN,ed::destination(ed::SetupPage::Overview).name};
      preview.target_id = chosen->target_id; preview.time_us = chosen->t_us;
      if (ctx.navigation) ctx.navigation->remember_location();
      ctx.actions.reveal(std::move(preview));
    }
    ImGui::EndDisabled();
    if (!aircraft || already_shown) ui::hover_reason(already_shown ? "This target and time are already shown." : "This finding has no target and time.");
    const bool has_input = dest.kind == DestinationKind::FIELD || dest.kind == DestinationKind::PRESET;
    ui::same_line_if_fits("Show setting");
    ImGui::BeginDisabled(!has_input);
    if (ui::link("Show setting")) {
      if (ctx.navigation) ctx.navigation->remember_location();
      ctx.actions.reveal_validation(index);
    }
    ImGui::EndDisabled();
    if (!has_input) ui::hover_reason("This finding has no associated setting.");
    ui::same_line_if_fits("Copy finding");
    if (ImGui::Button("Copy finding")) ctx.actions.copy_text(selected_);
    text_wrapped(finding_text(*chosen,view,ctx.str));
    if (ui::exact_values()) {
      text_wrapped(chosen->text);
      text_wrapped("Source   " + chosen->source.text());
      if (chosen->path.starts_with("target[") && chosen->path.ends_with(']'))
        text_wrapped("Affected input   " + affected_target(chosen->target_id,
            std::string_view(chosen->path).substr(7, chosen->path.size()-8)));
      else if (!chosen->path.empty()) text_wrapped("Affected input   " + chosen->path);
      if (!chosen->rule.empty()) text_wrapped("Rule   " + chosen->rule);
      if (!chosen->value.empty() && chosen->value != "-") text_wrapped("Value   " + chosen->value);
    }
  }
  bool on_shortcut(PanelShortcut key, PanelContext& ctx) override {
    if (ctx.id != ScreenId::EVENTS) return false;
    if (key == PanelShortcut::FILTER) {
      const auto* e = editor_screens(ctx).editor;
      if (!e || !e->doc() || e->validating() || !e->last_validation() ||
          e->last_validation()->input.revision != e->doc()->revision()) return false;
      focus_filter_ = true;
      return true;
    }
    if (key != PanelShortcut::COPY || selected_.empty()) return false;
    ctx.actions.copy_text(selected_);
    return true;
  }
};

class LaunchOptions final : public Panel {
  struct Entry { std::string text, shown; bool editing = false; };
  Entry seed_, number_, root_;
  bool on_shortcut(PanelShortcut key, PanelContext& ctx) override {
    return key == PanelShortcut::COPY && copy_selected_cell(ctx);
  }

  void input(PanelContext& ctx, const char* label, const char* path, Entry& entry,
             const std::string& value, bool enabled, const char* tip, UserEventArgs::RunField kind) {
    auto& actions = ctx.actions;
    if (!entry.editing && entry.shown != value) { entry.shown = entry.text = value; }
    if (*label) ui::label_control(label);
    ImGui::BeginDisabled(!enabled);
    bool shortened = false;
    if (kind == UserEventArgs::RunField::NONE && !entry.editing) {
      const float width = ImGui::CalcItemWidth() - 2 * ImGui::GetStyle().FramePadding.x;
      entry.text = value;
      const auto first = value.find_first_of("/\\\\");
      if (first != value.npos && ImGui::CalcTextSize(value.c_str()).x > width) {
        for (auto sep = value.find_first_of("/\\\\",first+1); sep != value.npos; sep = value.find_first_of("/\\\\",sep+1)) {
          entry.text = value.substr(0,first+1) + "…" + value.substr(sep);
          shortened = true;
          if (ImGui::CalcTextSize(entry.text.c_str()).x <= width) break;
        }
      }
    }
    const bool changed = input_text(path, "", entry.text);
    if (shortened && ImGui::IsItemActivated()) {
      entry.text = value;
      if (auto* state = ImGui::GetInputTextState(ImGui::GetItemID())) state->ReloadUserBufAndSelectAll();
    }
    const unsigned widget = ImGui::GetItemID();
    entry.editing = ImGui::IsItemActive();
    const auto field = kind == UserEventArgs::RunField::SEED ? "run.master_seed" : "run.index";
    auto* editor = editor_screens(ctx).editor;
    if (kind != UserEventArgs::RunField::NONE && editor) {
      auto& selected = editor->selected_cell;
      if (ImGui::IsItemFocused() || ImGui::IsItemClicked() || entry.editing) {
        editor->inspected_path = field;
        selected = ed::SelectedSetupCell{field, "run/value", "This run only", entry.text};
      }
      if (selected && selected->field == field && selected->cell == "run/value" && editor->inspected_path == field) {
        selected->exact = entry.text;

      }
    }
    const bool left = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::EndDisabled();
    tooltip_last_item(enabled ? tip : "This value is read-only in the current run state.");
    if (actions.navigation && actions.navigation->pending) {
      const auto& to = actions.navigation->to;
      const bool random_setting = kind != UserEventArgs::RunField::NONE && to.screen == ScreenId::SETTINGS && to.path == field;
      if (random_setting || (to.screen == ctx.id && (to.widget == widget || to.path == path)))
        reveal_last_item(*actions.navigation);
    }
    if (changed && (!actions.typed_edit || actions.typed_edit->owner.widget == widget || actions.commit_typed())) {
      TypedEdit draft{{ScreenId::RUN_CONTROL,DestinationKind::FIELD,path}};
      draft.owner.widget = widget;
      if (kind == UserEventArgs::RunField::NONE && !entry.text.empty()) {
        draft.apply = [&actions,root=entry.text] { actions.set_out_root(root); };
      } else if (kind != UserEventArgs::RunField::NONE) {
        std::int64_t n;
        const char* end = entry.text.data() + entry.text.size();
        const auto parsed = std::from_chars(entry.text.data(),end,n);
        if (parsed.ec == std::errc{} && parsed.ptr == end && n >= 0 &&
            (kind != UserEventArgs::RunField::RUN_INDEX || n <= UINT32_MAX)) {
          draft.apply = [&actions,kind,n] { UserEventArgs args; args.field = kind; args.value = n; actions.raise(GuiEvent::EDIT_VALUE,args); };
        }
      }
      actions.typed_edit = std::move(draft);
    }
    if (editor && ImGui::IsItemVisible()) {
      if (kind == UserEventArgs::RunField::SEED) editor->seed_visible = true;
      if (kind == UserEventArgs::RunField::RUN_INDEX) editor->index_visible = true;
    }
    if (left && actions.typed_edit && actions.typed_edit->owner.widget == widget) actions.commit_typed();
    if (actions.typed_edit && actions.typed_edit->owner.widget == widget && !actions.typed_edit->apply) {
      ImGui::TextUnformatted("Correct value");
      if (ImGui::Button("Discard typed change")) { actions.typed_edit.reset(); entry.text = value; }
    }
  }

  void draw(PanelContext& ctx) override {
    auto* e = editor_screens(ctx).editor;
    if (!e) return;
    if (ctx.portion == PanelContext::Portion::RunSettings) {
      const std::string root(ctx.vm.out_root);
      ui::label_control("Output destination");
      tooltip_last_item("PHAROS saves this folder in the session file.");
      const auto full_root = ed::full_output_path(root);
      const auto browse_width = ImGui::CalcTextSize("Browse...").x + ImGui::CalcTextSize("Copy path").x
          + 4 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemSpacing.x;
      ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 4,
          ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x - browse_width));
      input(ctx,"","###runctl_out_root",root_,root,can_edit_out_root(ctx.vm.state),
            e->destination_protects_baseline ? ("This destination holds Baseline A, which run B may not replace.\n" + full_root).c_str() : full_root.c_str(),UserEventArgs::RunField::NONE);
      return;
    }
    const auto id = e->identity();
    if (e->doc() && e->random_run_only && e->random_inputs_open && ImGui::BeginTable("run-random-inputs",3,ImGuiTableFlags_SizingStretchProp)) {
      run_form_columns();
      ImGui::TableHeadersRow();

      for (bool seed : {true,false}) {
        const char* path = seed ? "run.master_seed" : "run.index";
        ImGui::PushID(path);
        const auto kind = seed ? UserEventArgs::RunField::SEED : UserEventArgs::RunField::RUN_INDEX;
        ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
        ImGui::TextUnformatted(seed ? "Seed" : "Run number");
        ImGui::TableSetColumnIndex(1); ImGui::SetNextItemWidth(-FLT_MIN);
        if (e->baseline_random_inputs) {
          const auto text = seed ? std::to_string(id.master_seed) : std::to_string(id.run_index);
          const bool jump = ctx.actions.navigation && ctx.actions.navigation->pending && ctx.actions.navigation->to.path == path;
          if (selectable_wrapped("##fixed-value",text,e->inspected_path == path) || jump) {
            e->inspected_path = path;
            e->selected_cell = ed::SelectedSetupCell{path,"run/value","Baseline A",text};
          }
          if (jump) reveal_last_item(*ctx.actions.navigation);
          tooltip_last_item("B uses A's seed and run number so that both runs see the same targets.");
          ImGui::TableSetColumnIndex(2);
          const auto [baseline_seed,baseline_number] = *e->baseline_random_inputs;
          const bool matches = seed ? id.master_seed == baseline_seed : id.run_index == baseline_number;
          text_wrapped(matches ? "Same as A" : "Differs from A");
          ImGui::PopID();
          continue;
        }
        input(ctx,"",seed ? "###runctl_seed" : "###runctl_run_index",
              seed ? seed_ : number_, seed ? (id.master_seed < 0 ? "" : std::to_string(id.master_seed)) : std::to_string(id.run_index),
              can_edit_scenario(ctx.vm.state),seed ? "Seed: every random stream of the run is derived from it and from the run number." : "Selects the realization under that seed.",kind);
        const auto* declared = e->doc()->find(path);
        const auto* field = e->form().find(path);
        std::string saved = field && !field->default_text.empty() ? field->default_text + " (default)" : "Not set";
        if (const auto* checked = e->displayed_validation()) {
          for (const auto& preset : checked->presets)
            if (const auto* value = preset.tree.find_path(path)) saved = copy_text(*value) + " (preset · " + preset.name + ")";
        }
        if (declared) saved = copy_text(*declared);
        ImGui::TableSetColumnIndex(2);
        const bool overridden = seed ? e->seed_overridden() : e->index_overridden();
        text_wrapped(overridden ? "This run only" : "Scenario");
        tooltip_last_item("Scenario value: " + saved);
        if (overridden) ui::same_line_if_fits("Revert to saved");
        if (overridden && can_edit_scenario(ctx.vm.state) && ui::link("Revert to saved") && ctx.actions.commit_typed()) {
          UserEventArgs args; args.field = kind; args.value = -1; ctx.actions.raise(GuiEvent::EDIT_VALUE,args);
        }
        if (overridden) tooltip_last_item("Saved: " + saved);
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
  }
};

class TemplateChooser final : public Panel {
  struct Choice { std::filesystem::path file; std::string name, title, description, error, reason; };
  std::vector<Choice> choices_;
  std::size_t selected_ = 0;
  std::string id_, folder_error_;

  static void read(Choice& choice) {
    const auto filename = choice.file.filename().string();
    auto parsed = ed::open_scenario(cfg::DiskFileSource{}.read(choice.file), choice.file, filename);
    choice.title.clear();
    choice.error.clear();
    choice.reason.clear();
    if (!parsed.doc) {
      for (const auto& msg : parsed.log.messages()) {
        choice.error += msg.line() + "\n";
        if (!choice.reason.empty()) continue;
        if (msg.source.line >= 0)
          choice.reason = "Line " + std::to_string(msg.source.line) + ", column " + std::to_string(msg.source.column) + ". ";
        choice.reason += msg.text;
      }
      if (choice.error.empty()) choice.error = "Cannot read " + filename;
      return;
    }
    if (const auto* title = parsed.doc->find("meta.title"); title && title->is_string())
      choice.title = title->as_string();
  }

  void load_choices(const std::filesystem::path& folder) {
    choices_.clear();
    selected_ = 0;
    for (const auto& file : available_templates(folder)) {
      Choice choice{file, std::string(template_name(file)), {}, std::string(template_description(file)), {}};
      choices_.push_back(std::move(choice));
    }
    if (!choices_.empty()) read(choices_.front());
  }

  void draw(PanelContext& ctx) override {
    const float width = std::min(510.f * ctx.scale, ImGui::GetMainViewport()->Size.x * .9f);
    ImGui::SetNextWindowSize({width, 0}, ImGuiCond_Always);
    if (!ui::begin_dialog("Create scenario from template")) return;
    const auto screens = editor_screens(ctx);
    if (ImGui::IsWindowAppearing()) {
      id_.clear();
      load_choices(screens.template_folder);
    }
    Choice* selected = choices_.empty() ? nullptr : &choices_[selected_];
    ui::label_control("Template");
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (selected && ImGui::BeginCombo("###Template", selected->name.c_str(),
                          ImGuiComboFlags_HeightLargest)) {
      for (std::size_t i = 0; i < choices_.size(); ++i) {
        if (ImGui::Selectable(choices_[i].name.c_str(), i == selected_)) {
          selected_ = i;
          selected = &choices_[i];
          read(*selected);
        }

      }
      ImGui::EndCombo();
    }
    if (selected) {

      if (!selected->error.empty()) {
        text_wrapped(selected->name + " could not be opened. Choose another template or repair " +
                     selected->file.filename().string() + " and retry.");
        if (ImGui::Button("Retry")) read(*selected);
        if (!selected->error.empty() && ui::disclosure("Parser details")) {
          text_wrapped(selected->reason);
          const auto bytes = selected->file.u8string();
          const std::string path(bytes.begin(),bytes.end());
          ui::path_text(path);
          if (ImGui::Button("Copy path")) ctx.actions.copy_text(path);
#if defined(_WIN32)
          ui::same_line_if_fits("Open folder");
          if (ImGui::Button("Open folder")) {
            const auto folder = selected->file.parent_path();
            if (reinterpret_cast<std::intptr_t>(ShellExecuteW(nullptr,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL)) <= 32)
              folder_error_ = "Explorer could not open the template folder.";
            else folder_error_.clear();
          }
          if (!folder_error_.empty()) text_wrapped(folder_error_);
#endif
          ui::same_line_if_fits("Copy exact value");
          if (ImGui::Button("Copy exact value")) ctx.actions.copy_text(selected->error);
        }
      }
      if (selected->error.empty()) {
        text_wrapped(selected->description);
        if (!selected->title.empty()) tooltip_last_item(selected->title);
        ImGui::TextDisabled("File   %s",selected->file.filename().string().c_str());
      }
    } else {
      text_wrapped("No templates were found. Restore a template in the scenarios folder and retry.");
      if (ImGui::Button("Retry")) {
        load_choices(screens.template_folder);
        selected = choices_.empty() ? nullptr : &choices_[selected_];
      }
    }
    ui::label_control("New scenario ID");
    ImGui::SetNextItemWidth(-FLT_MIN);
    input_text("##new-id", "Enter a new scenario ID", id_);
    tooltip_last_item("Scenario identifier. Give the new scenario its own identifier.");
    const auto reason = screens.editor ? ed::new_id_error(screens.editor->form(),id_) : std::string_view{};
    if (!id_.empty() && !reason.empty()) text_wrapped(ctx.str.tr(reason));
    if (selected && selected->error.empty()) text_wrapped("Creates an unsaved scenario. Recording level " + recording_description("L3") + ".");
    const bool invalid_file = !screens.editor || !selected || !selected->error.empty();
    const int choice = ui::dialog_actions({{"Create", !invalid_file && reason.empty(),
        invalid_file ? "Choose a readable template." : ctx.str.tr(reason)}, {"Cancel"}}, -1, false, 0);
    if (choice == 0 && selected && screens.editor) {
      const auto path = selected->file.u8string();
      UserEventArgs args;
      args.path.assign(path.begin(), path.end());
      args.text = id_;
      if (screens.editor->prepare_template(args)) {
        ctx.actions.raise(GuiEvent::NEW, args);
        ImGui::CloseCurrentPopup();
      } else {
        read(*selected);
        if (selected->error.empty()) selected->error = "The selected template could not be loaded.";
      }
    }
    if (choice == 1 || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
};
}  // namespace
std::unique_ptr<Panel> make_launch_options() { return std::make_unique<LaunchOptions>(); }
std::unique_ptr<Panel> make_setup_inspector() { return std::make_unique<Inspector>(); }
std::unique_ptr<Panel> make_template_chooser() { return std::make_unique<TemplateChooser>(); }
}  // namespace sim::gui::editor_panels
