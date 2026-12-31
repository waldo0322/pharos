// SPDX-License-Identifier: MIT
#include "gui/panels/editor/field_widgets.hpp"
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <cfloat>
#include <cctype>
#include <utility>

#include <imgui.h>

#include "core/config/path.hpp"
#include "gui/app/navigation_ui.hpp"
#include "core/config/values.hpp"
#include "gui/display/input_parse.hpp"
#include "gui/panels/editor/ui_util.hpp"

namespace sim::gui::editor_panels {
namespace {

constexpr const char* kUp = "Move up";
constexpr const char* kDown = "Move down";
constexpr const char* kDelete = "Delete";

const Strings& S(const WidgetEnv& env) { return *env.str; }

// The text of a box read by the field's input rule (13.2.2); one TOML value for unknown keys.
ed::FieldInput read_text(const KeyRow& r, std::string_view text) {
  if (r.field && r.rel == "track_class" && text == variant_cell("aircraft")) text = "aircraft";
  std::optional<std::string> plain;
  if (r.field && (r.field->kind == ed::FieldKind::INT || r.field->kind == ed::FieldKind::FLOAT) && text.find(',') != text.npos) {
    plain = ungroup_number(text);
    if (!plain) return {};
    text = *plain;
  }
  if (r.field && r.path == "run.end_us" && text.find_first_not_of("0123456789+-.eE") == std::string_view::npos)
    return ed::parse_field_text(*r.field, std::string(text) + " s");
  if (r.field != nullptr) return ed::parse_field_text(*r.field, text);
  ed::FieldInput in;
  cfg::ParsedSet ps = cfg::parse_set("x=" + std::string(text));
  if (!ps.issues.empty() || !ps.has_equals) {
    in.error_key = K("editor.input.toml");
    return in;
  }
  in.ok = true;
  in.value = std::move(ps.assignment.value);
  return in;
}

bool out_of_range(const KeyRow& r, const TomlValue* v) {
  return r.field != nullptr && v != nullptr && ed::range_mark(*r.field, *v, r.cls).out_of_range;
}

float text_width(std::string_view s) { return ImGui::CalcTextSize(s.data(), s.data() + s.size()).x; }

bool cell_activated() {
  return ImGui::IsItemClicked() || ImGui::IsItemActivated() ||
         (ImGui::GetIO().NavVisible && ImGui::IsItemFocused());
}

void mark_cell(const WidgetEnv& env, const KeyRow& row, std::string_view column,
               std::string_view exact, bool activated) {
  if (!env.editor) return;
  auto& selected = env.editor->selected_cell;
  if (activated) {
    env.editor->inspected_path = row.path;
    selected = ed::SelectedSetupCell{row.path, std::string(column), std::string(env.source), std::string(exact)};
  }
  if (!selected || selected->field != row.path || selected->cell != column ||
      env.editor->inspected_path != row.path) return;
  selected->source = env.source;
  selected->exact = exact;
  if (ImGui::GetCurrentTable()) ui::fill_selected_row();
}

std::string choice_name(std::string_view token, std::string_view owner = {}) {
  if (token.size() == 2 && token[0] == 'L' && token[1] >= '0' && token[1] <= '3') return std::string(token);
  const auto choice = variant_text(token, owner);
  return choice.recognized ? choice.name : std::string(token);
}

bool small_button(const char* label, bool enabled) {
  ImGui::BeginDisabled(!enabled);
  const bool pressed = ImGui::Button(label);
  ImGui::EndDisabled();
  return pressed;
}

void same_line_if_fits(std::string_view label) {
  const auto& style = ImGui::GetStyle();
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + text_width(label) + 2 * style.FramePadding.x <= right)
    ImGui::SameLine();
}

// The move and delete buttons of a list row; returns the new array or nothing.
std::optional<TomlValue> row_buttons(const TomlValue& base, std::size_t j, bool same_line) {
  const std::size_t n = base.as_array().size();
  if (same_line) ImGui::SameLine();
  if (small_button(kUp, j > 0)) return swapped(base, j, j - 1);
  tooltip_last_item(j == 0 ? "This is the first entry." : "Move this entry up.");
  same_line_if_fits(kDown);
  if (small_button(kDown, j + 1 < n)) return swapped(base, j, j + 1);
  tooltip_last_item(j + 1 == n ? "This is the last entry." : "Move this entry down.");
  same_line_if_fits(kDelete);
  if (small_button(kDelete, true)) return without_element(base, j);
  tooltip_last_item("Remove this entry.");
  return std::nullopt;
}

float row_buttons_width() {
  const ImGuiStyle& st = ImGui::GetStyle();
  return text_width(kUp) + text_width(kDown) + text_width(kDelete) + 6.0f * st.FramePadding.x + 3.0f * st.ItemSpacing.x;
}

// A list of choices (enum values, or an empty choice for an absent table cell).
std::optional<std::string> choice_combo(const char* id, std::string_view current, const std::vector<std::string>& options,
                                        std::optional<std::size_t>, bool with_empty,
                                        std::string_view owner) {
  const std::string preview = choice_name(current, owner);
  std::optional<std::string> chosen;
  if (ui::value_combo(id, preview.c_str())) {
    if (with_empty && ImGui::Selectable("\xE2\x80\x94", current.empty())) chosen = std::string();
    for (std::size_t i = 0; i < options.size(); ++i) {
      std::string label = choice_name(options[i], owner);
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::Selectable(label.c_str(), options[i] == current)) chosen = options[i];
      tooltip_last_item(variant_text(options[i], owner).tooltip);
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  return chosen;
}

struct Drawn {
  FieldEdit edit;
  unsigned typed_id = 0;
  const TomlValue* judged = nullptr;  // the value the range mark is judged on
  std::optional<TomlValue> typed;     // a typed value that reads but is not committed yet
  std::string_view error_key;
};

void focus_input(const WidgetEnv& env, const char* label, std::string_view address = {}, bool first = true) {
  auto* nav = env.navigation;
  if (!nav || !nav->pending) return;
  const auto id = ImGui::GetID(label);
  if (nav->to.widget ? nav->to.widget != id : !(nav->to.subfield.empty() ? first : nav->to.subfield == address)) return;
  if (ImGui::GetItemID() == id) {
    reveal_last_item(*nav);
  } else {
    // A clipped table column skips ItemAdd. The previous item's rectangle belongs to a different control.
    nav->seen = true;
    const auto pos = ImGui::GetCursorScreenPos();
    ImGui::ScrollToRectEx(ImGui::GetCurrentWindow(), ImRect(pos, ImVec2(pos.x + 1, pos.y + ImGui::GetFrameHeight())));
  }
}

void text_box(const KeyRow& r, FieldState& st, const WidgetEnv& env, float width, Drawn& d) {
  const auto* eff = effective_value(r);
  const std::string doc_text = !eff ? std::string() : r.path == "run.end_us" && eff->is_int() ?
      plain_number(eff->as_int() / 1e6) : r.rel == "track_class" && eff->is_string() ? variant_cell(eff->as_string()) :
      eff->is_int() && r.field && r.field->unit == "us" ? grouped_integer(eff->as_int()) : value_text(r, *eff);
  if (!st.active && st.synced != doc_text) {  // the document changed while the box was not being edited
    st.text = doc_text;
    st.synced = doc_text;
    st.error_key = {};
  }
  const char* hint = r.field && !r.inactive_policy && (r.field->declaration_required || r.error) ? "Required" : "Not set";
  ImGui::SetNextItemWidth(width);
  const bool changed = r.path == "meta.title" ? input_wrapped("##v",st.text,width) : input_text("##v",eff ? "" : hint,st.text);
  if (env.navigation && env.navigation->pending && !env.navigation->to.widget &&
      env.navigation->to.subfield.empty()) env.navigation->to.widget = ImGui::GetID("##v");
  focus_input(env, "##v");
  st.active = ImGui::IsItemActive();
  mark_cell(env,r,"value",st.text,cell_activated());
  if (changed) {
    d.typed_id = ImGui::GetItemID();
    if (st.text == doc_text) {
      if (env.actions && env.actions->typed_edit && env.actions->typed_edit->owner.widget == d.typed_id)
        env.actions->typed_edit.reset();
      d.typed_id = 0;
      st.error_key = {};
    } else if (st.text.empty()) {
      if (r.doc_value != nullptr && r.field != nullptr && r.field->kind == ed::FieldKind::STRING) {
        d.edit = FieldEdit::set(TomlValue::string({}));
      } else {
        st.error_key = K("editor.input.toml");
      }
    } else if (ed::FieldInput in = read_text(r, st.text); in.ok) {
      d.edit = FieldEdit::set(std::move(in.value));
      st.error_key = {};
    } else {
      st.error_key = in.error_key;
    }
  }
  d.error_key = st.error_key;
  if (!st.text.empty() && st.text != doc_text) {
    if (ed::FieldInput in = read_text(r, st.text); in.ok) d.typed = std::move(in.value);
  }
  d.judged = d.typed ? &*d.typed : r.doc_value;
}

// Cells of a structured editor: refilled from the value when it changed while no cell was being edited, and when
// the element count no longer matches (an element added, moved or deleted).
void sync_cells(FieldState& st, const std::string& canon, std::vector<std::string> fresh, bool count_changed) {
  if (!st.active && (st.cells_synced != canon || count_changed)) {
    st.cells = std::move(fresh);
    st.cells_synced = canon;
    st.cell_error_key = {};
  }
}

// Parse the draft as it changes, including an edit to a cell that disappears next frame.
bool cell_box(const char* id, std::string& text, float width, bool& any_active, Drawn& d) {
  ImGui::SetNextItemWidth(width);
  const bool changed = input_text(id, nullptr, text);
  if (changed) d.typed_id = ImGui::GetItemID();
  any_active = any_active || ImGui::IsItemActive();
  return changed;
}

void list_editor(const KeyRow& r, FieldState& st, const WidgetEnv& env, Drawn& d) {
  const TomlValue* eff = effective_value(r);
  TomlValue base = eff != nullptr && eff->is_array() ? *eff : TomlValue::array();
  const ed::Column col = r.field != nullptr && r.field->item ? item_column(*r.field->item) : ed::Column{};
  if (r.field->path == "evaluation.survival.report_times_s") {
    const auto& times = base.as_array();
    for (std::size_t i = 0; i < times.size(); ++i) {
      const std::string label = cell_text(col,times[i]) + (times.size() > 1 ? " s ×" : " s");
      if (i) ui::same_line_if_fits(label.c_str());
      ImGui::PushID(static_cast<int>(i));
      ImGui::BeginDisabled(times.size() == 1);
      if (ImGui::Button(label.c_str())) d.edit = FieldEdit::set(without_element(base,i));
      ImGui::EndDisabled();
      tooltip_last_item(times.size() == 1 ? "Keep at least one report time." : "Remove this report time.");
      ImGui::PopID();
    }
    ImGui::TextUnformatted("New time (s)");
    ImGui::SetNextItemWidth(-FLT_MIN);
    input_text("##report-time","Seconds",st.text);
    focus_input(env,"##report-time");
    const auto parsed = parse_cell(col,st.text);
    const auto number = [](const TomlValue& v) { return v.is_float() ? v.as_float() : v.is_int() ? double(v.as_int()) : 0.; };
    const auto value = parsed.ok ? number(parsed.value) : 0.;
    const bool duplicate = std::any_of(times.begin(),times.end(),[&](const auto& v){return number(v) == value;});
    const char* reason = times.size() >= 10 ? "Up to ten report times are allowed." :
        value <= 0 || value > 3600 ? "Enter a time above zero and at most 3600 seconds." :
        duplicate ? "This report time already exists." : nullptr;
    ImGui::BeginDisabled(reason != nullptr);
    if (ImGui::Button("Add time")) {
      auto updated = appended(base,parsed.value);
      std::stable_sort(updated.as_array().begin(),updated.as_array().end(),[&](const auto& a,const auto& b){return number(a)<number(b);});
      d.edit = FieldEdit::set(std::move(updated));
      st.text.clear();
    }
    ImGui::EndDisabled();
    tooltip_last_item(reason ? reason : "Insert this time in ascending order.");
    if (reason && !st.text.empty()) text_wrapped(reason);
    return;
  }
  std::vector<std::string> fresh;
  if (r.path == "radar_control.policy_may_change" && base.as_array().empty()) {
    ImGui::TextUnformatted("None");
    const auto* result = env.editor ? env.editor->last_validation() : nullptr;
    if (result && std::any_of(result->messages.begin(),result->messages.end(),[](const auto& m){
        return ed::missing_may_change(m).has_value();
    })) return;
  }
  const bool appearance = r.field->path == "target_group.spawn_us";
  const bool endpoints = appearance || r.field->path == "target_group.slant_range_m";
  if (!base.as_array().empty()) st.selected_entry = std::min(st.selected_entry,base.as_array().size()-1);
  if (endpoints && base.as_array().size() != 2) {
    // Only publish a complete pair. Existing malformed entries stay available in Field details.
    base = TomlValue::array();
    base.as_array().push_back(new_element(col,nullptr));
    base.as_array().push_back(new_element(col,nullptr));
  }
  for (const TomlValue& x : base.as_array())
    fresh.push_back(appearance && x.is_int() ? grouped_integer(x.as_int()) : cell_text(col,x));
  sync_cells(st, cfg::value_text(base), std::move(fresh), st.cells.size() != base.as_array().size());
  bool any_active = false;
  const float w = std::max(1.f, ImGui::GetContentRegionAvail().x);
  const auto& style = ImGui::GetStyle();
  const float inset = 2 * style.FramePadding.x + 1.f;
  const char* pair_unit = appearance ? "µs" : "m";
  const float pair_space = text_width("–") + text_width(pair_unit) + 3 * style.ItemSpacing.x;
  const float half = (w - pair_space) / 2;
  const bool stacked_pair = endpoints && std::any_of(st.cells.begin(), st.cells.end(),
      [&](const auto& text) { return text_width(text) + inset > half; });
  for (std::size_t j = 0; j < base.as_array().size() && j < st.cells.size(); ++j) {
    ImGui::PushID(static_cast<int>(j));
    const TomlValue& el = base.as_array()[j];
    if (endpoints && j && !stacked_pair) { ImGui::SameLine(); ui::label_control("–"); }
    bool actions_below = false;
    if (col.kind == ed::FieldKind::BOOL) {
      bool b = el.is_bool() && el.as_bool();
      if (sim::gui::ui::checkbox("##e", &b)) d.edit = FieldEdit::set(with_element(base, j, TomlValue::boolean(b)));
    } else if (col.kind == ed::FieldKind::ENUM) {
      const float buttons = (base.as_array().size() > 1 ? 3.f : 1.f) * (ImGui::GetFrameHeight()+ImGui::GetStyle().ItemSpacing.x);
      actions_below = r.path.ends_with(".wcet_source") && el.is_string() &&
          text_width(choice_name(el.as_string(), variant_owner(r))) + ImGui::GetFrameHeight() + inset > w - buttons;
      ImGui::SetNextItemWidth(actions_below ? w : std::max(ImGui::GetFrameHeight(),w-buttons));
      if (auto c = choice_combo("##e", el.is_string() ? el.as_string() : std::string(), col.options, std::nullopt,
                                false, variant_owner(r))) {
        d.edit = FieldEdit::set(with_element(base, j, TomlValue::string(*c)));
      }
    } else if (cell_box("##e", st.cells[j], endpoints && !stacked_pair ? half : w, any_active, d)) {
      const auto in = parse_cell(col,st.cells[j]);
      if (in.ok) {
        d.edit = FieldEdit::set(with_element(base, j, std::move(in.value)));
        st.cell_error_key = {};
      } else {
        st.cell_error_key = in.error_key;
      }
    }
    focus_input(env, "##e", "[" + std::to_string(j) + "]", j == 0);
    if (cell_activated()) st.selected_entry = j;
    mark_cell(env,r,"value[" + std::to_string(j) + "]",st.cells[j],cell_activated());
    if (endpoints) {
      tooltip_last_item(std::string(j ? "Maximum: " : "Minimum: ") + st.cells[j] + " " + pair_unit);
      if (stacked_pair && text_width(st.cells[j]) + inset > w) {
        ImGui::TextUnformatted("…");
        tooltip_last_item(st.cells[j] + " " + pair_unit);
      }
    }
    if (!endpoints && col.kind == ed::FieldKind::ENUM) {
      if (base.as_array().size() > 1) {
        if (!actions_below) ImGui::SameLine();
        if (small_button("↑",j > 0)) d.edit = FieldEdit::set(swapped(base,j,j-1));
        tooltip_last_item("Move this item up.");
        ImGui::SameLine();
        if (small_button("↓",j+1 < base.as_array().size())) d.edit = FieldEdit::set(swapped(base,j,j+1));
        tooltip_last_item("Move this item down.");
      }
      if (!actions_below || base.as_array().size() > 1) ImGui::SameLine();
      if (ImGui::Button("×")) d.edit = FieldEdit::set(without_element(base,j));
      tooltip_last_item("Remove this item.");
    } else if (!endpoints) {
      if (auto changed = row_buttons(base,j,false)) d.edit = FieldEdit::set(std::move(*changed));
    }
    ImGui::PopID();
  }
  if (!endpoints && col.kind == ed::FieldKind::ENUM) {
    std::vector<std::string> available;
    for (const auto& option : col.options)
      if (std::none_of(base.as_array().begin(),base.as_array().end(),[&](const auto& v){
          return v.is_string() && v.as_string() == option;
      })) available.push_back(option);
    ImGui::BeginDisabled(available.empty());
    if (ImGui::Button("Add...")) ImGui::OpenPopup("New list item");
    ImGui::EndDisabled();
    focus_input(env,"Add...",{},base.as_array().empty());
    tooltip_last_item(available.empty() ? "All choices are present." : "Choose another item to add.");
    if (ImGui::BeginPopup("New list item")) {
      for (const auto& option : available)
        if (ImGui::Selectable(choice_name(option, variant_owner(r)).c_str()))
          d.edit = FieldEdit::set(appended(base,TomlValue::string(option)));
      ImGui::EndPopup();
    }
  } else if (!endpoints && ImGui::Button(S(env).tr("editor_panels.list.add"))) {
    const TomlValue* last = base.as_array().empty() ? nullptr : &base.as_array().back();
    d.edit = FieldEdit::set(appended(base, new_element(col, last)));
  }
  focus_input(env, S(env).tr("editor_panels.list.add"), {}, base.as_array().empty());
  st.active = any_active;
  d.error_key = st.cell_error_key;
  d.judged = r.doc_value;
}

void field_editor(const KeyRow& r, FieldState& st, const WidgetEnv& env, Drawn& d) {
  const TomlValue* eff = effective_value(r);
  const TomlValue base = eff != nullptr && eff->is_table() ? *eff : TomlValue::table();
  std::vector<std::string> fresh;
  for (const serial::TomlMember& m : base.as_table()) {
    fresh.push_back(m.key);
    fresh.push_back(cfg::value_text(m.value));
  }
  sync_cells(st, cfg::value_text(base), std::move(fresh), false);
  bool any_active = false;
  bool commit = false;
  std::optional<std::size_t> remove;
  const float avail = ImGui::GetContentRegionAvail().x - text_width(kDelete) - 3.0f * ImGui::GetStyle().ItemSpacing.x;
  for (std::size_t k = 0; k + 1 < st.cells.size(); k += 2) {
    ImGui::PushID(static_cast<int>(k));
    commit = cell_box("##n", st.cells[k], std::max(30.0f, 0.35f * avail), any_active, d) || commit;
    focus_input(env, "##n", {}, k == 0);
    mark_cell(env,r,"key[" + std::to_string(k/2) + "]",st.cells[k],cell_activated());
    ImGui::SameLine();
    commit = cell_box("##t", st.cells[k + 1], std::max(30.0f, 0.65f * avail), any_active, d) || commit;
    focus_input(env, "##t", "." + st.cells[k], false);
    mark_cell(env,r,"value[" + std::to_string(k/2) + "]",st.cells[k+1],cell_activated());
    same_line_if_fits(kDelete);
    if (ImGui::Button(kDelete)) remove = k;
    tooltip_last_item("Remove this entry from the list.");
    ImGui::PopID();
  }
  if (remove) {
    st.cells.erase(st.cells.begin() + static_cast<std::ptrdiff_t>(*remove), st.cells.begin() + static_cast<std::ptrdiff_t>(*remove) + 2);
    commit = true;
  }
  if (ImGui::Button(S(env).tr("editor_panels.list.add_field"))) {
    st.cells.emplace_back();
    st.cells.emplace_back();
  }
  focus_input(env, S(env).tr("editor_panels.list.add_field"), {}, st.cells.empty());
  if (commit) {
    std::vector<std::pair<std::string, std::string>> rows;
    for (std::size_t k = 0; k + 1 < st.cells.size(); k += 2) rows.emplace_back(st.cells[k], st.cells[k + 1]);
    if (ed::FieldInput in = ed::build_table(rows); in.ok) {
      d.edit = FieldEdit::set(std::move(in.value));
      st.cell_error_key = {};
    } else {
      st.cell_error_key = in.error_key;
    }
  }
  st.active = any_active;
  d.error_key = st.cell_error_key;
  d.judged = r.doc_value;
}

struct ColumnCaption { std::string_view key; const char* name; const char* tip; };
ColumnCaption column_caption(const ed::Column& col) {
  static constexpr ColumnCaption captions[]{
      {"t_us", "Time (µs)", "Time of this breakpoint, in microseconds."},
      {"value", "Value", "Value assigned at this entry."},
      {"key", "Setting", "The configuration path assigned by this entry."},
      {"t_on_us", "Start (µs)", "Time when this maneuver starts, in microseconds."},
      {"t_off_us", "End (µs)", "Time when this maneuver ends, in microseconds."},
      {"n_g", "Load factor (g)", "Normal acceleration expressed in multiples of gravity."},
      {"a_pl_mps2", "In-plane accel. (m/s²)", "Acceleration in the maneuver plane, in meters per second squared."},
      {"angle_deg", "Angle (°)", "Turn angle, in degrees."},
      {"side", "Side", "Selects the side of the turn."},
      {"type", "Type", "Selects the kind of maneuver."},
      {"dir", "Direction", "Selects the direction of the maneuver."},
      {"a_pk_mps2", "Peak accel. (m/s²)", "Peak acceleration, in meters per second squared."},
      {"dgamma_deg", "Pitch change (°)", "Change in flight-path angle, in degrees."},
      {"level", "Level flight", "Selects level flight for this maneuver."},
      {"t0_us", "t0 (µs)", "Maneuver time t0, in microseconds."},
      {"t1_us", "t1 (µs)", "Maneuver time t1, in microseconds."},
      {"t2_us", "t2 (µs)", "Maneuver time t2, in microseconds."},
      {"t3_us", "t3 (µs)", "Maneuver time t3, in microseconds."},
      {"tp_us", "tp (µs)", "Maneuver time tp, in microseconds."},
  };
  for (const auto& caption : captions) if (caption.key == col.name) return caption;
  return {col.name,col.name.c_str(),"Field of this entry."};
}

// Breakpoints and the macro, turn and set lists: one table row per element, the columns of the field.
void column_table(const KeyRow& r, FieldState& st, const WidgetEnv& env, Drawn& d) {
  const bool breakpoints = r.field->kind == ed::FieldKind::BREAKPOINTS;
  const std::vector<ed::Column>& cols = r.field->columns;
  const std::size_t nc = cols.size();
  const TomlValue* eff = effective_value(r);
  const TomlValue base = eff != nullptr && eff->is_array() ? *eff : TomlValue::array();
  const auto cell_of = [&](const TomlValue& el, std::size_t c) -> const TomlValue* {
    if (breakpoints) return el.is_array() && c < el.as_array().size() ? &el.as_array()[c] : nullptr;
    return el.is_table() ? el.find(cols[c].name) : nullptr;
  };
  std::vector<std::string> fresh;
  for (const TomlValue& el : base.as_array()) {
    for (std::size_t c = 0; c < nc; ++c) {
      const TomlValue* x = cell_of(el, c);
      fresh.push_back(x != nullptr ? cell_text(cols[c], *x) : std::string());
    }
  }
  sync_cells(st, cfg::value_text(base), std::move(fresh), st.cells.size() != base.as_array().size() * nc);
  bool any_active = false;
  const std::size_t n = base.as_array().size();
  const float line = ImGui::GetFrameHeightWithSpacing();
  const float height = (static_cast<float>(n) + 1.6f) * line + ImGui::GetStyle().ScrollbarSize;
  const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollX | ImGuiTableFlags_SizingFixedFit;
  if (ImGui::BeginTable("##cols", static_cast<int>(nc + 1), flags, ImVec2(0.0f, height))) {
    for (const ed::Column& c : cols) ImGui::TableSetupColumn(column_caption(c).name, ImGuiTableColumnFlags_WidthFixed, 7.5f * ImGui::GetFontSize());
    ImGui::TableSetupColumn("##buttons", ImGuiTableColumnFlags_WidthFixed, row_buttons_width());
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (std::size_t col = 0; col < nc; ++col) {
      ImGui::TableSetColumnIndex(static_cast<int>(col));
      ImGui::TableHeader(ImGui::TableGetColumnName(static_cast<int>(col)));
      tooltip_last_item(column_caption(cols[col]).tip);
    }
    for (std::size_t j = 0; j < n && (j + 1) * nc <= st.cells.size(); ++j) {
      ImGui::TableNextRow();
      ImGui::PushID(static_cast<int>(j));
      bool commit = false;
      TomlValue el = base.as_array()[j];
      for (std::size_t c = 0; c < nc; ++c) {
        ImGui::TableSetColumnIndex(static_cast<int>(c));
        ImGui::PushID(static_cast<int>(c));
        std::string& text = st.cells[j * nc + c];
        if (cols[c].kind == ed::FieldKind::BOOL || cols[c].kind == ed::FieldKind::ENUM) {
          const std::vector<std::string> opts =
              cols[c].kind == ed::FieldKind::BOOL ? std::vector<std::string>{"true", "false"} : cols[c].options;
          ImGui::SetNextItemWidth(-FLT_MIN);
          if (auto ch = choice_combo("##c", text, opts, std::nullopt, !breakpoints, variant_owner(r))) {
            text = *ch;
            commit = true;
          }
        } else {
          commit = cell_box("##c", text, -FLT_MIN, any_active, d) || commit;
        }
        const std::string row = "[" + std::to_string(j) + "]";
        mark_cell(env,r,row + "." + cols[c].name,text,cell_activated());
        const auto* nav = env.navigation;
        if (nav && nav->pending) {
          const bool row_only = nav->to.subfield == row;
          if (!row_only || c == 0) focus_input(env, "##c", row_only ? row : row +
              (breakpoints ? "[" + std::to_string(c) + "]" : "." + cols[c].name), j == 0 && c == 0);
        }
        if (cols[c].unit_input && !text.empty()) {
          auto time = parse_cell(cols[c],text);
          if (time.ok && time.value.is_int()) text_muted(env.theme,"= " + plain_number(time.value.as_int()/1e6) + " s");
        }
        ImGui::PopID();
      }
      if (commit) {
        TomlValue rebuilt = breakpoints ? TomlValue::array() : TomlValue::table();
        bool ok = true;
        for (std::size_t c = 0; c < nc && ok; ++c) {
          const std::string& text = st.cells[j * nc + c];
          if (text.empty() && !breakpoints) continue;  // an empty cell leaves the field out of the element
          CellInput in = parse_cell(cols[c], text);
          if (!in.ok) {
            st.cell_error_key = in.error_key;
            ok = false;
          } else if (breakpoints) {
            rebuilt.as_array().push_back(std::move(in.value));
          } else {
            rebuilt.set(cols[c].name, std::move(in.value));
          }
        }
        if (ok) {
          // Fields of the element that are not columns stay as they were.
          if (!breakpoints && el.is_table()) {
            for (const serial::TomlMember& m : el.as_table()) {
              if (std::none_of(cols.begin(), cols.end(), [&](const ed::Column& c) { return c.name == m.key; })) {
                rebuilt.set(m.key, m.value);
              }
            }
          }
          st.cell_error_key = {};
          d.edit = FieldEdit::set(with_element(base, j, std::move(rebuilt)));
        }
      }
      ImGui::TableSetColumnIndex(static_cast<int>(nc));
      if (auto changed = row_buttons(base, j, false)) d.edit = FieldEdit::set(std::move(*changed));
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (ImGui::Button(S(env).tr("editor_panels.list.add"))) {
    const TomlValue* last = n > 0 ? &base.as_array().back() : nullptr;
    d.edit = FieldEdit::set(appended(base, breakpoints ? new_breakpoint(last) : (last != nullptr ? *last : TomlValue::table())));
  }
  focus_input(env, S(env).tr("editor_panels.list.add"), {}, n == 0);
  st.active = any_active;
  d.error_key = st.cell_error_key;
  d.judged = r.doc_value;
}

void variant_list(const KeyRow& r, const WidgetEnv& env, float width, Drawn& d) {
  const core::registry::Entry* e = env.registry != nullptr ? env.registry->find(models_item(r)) : nullptr;
  const TomlValue* eff = effective_value(r);
  const std::string current = eff != nullptr && eff->is_string() ? eff->as_string() : std::string();
  if (e == nullptr) {  // an item this build's registry does not have: the schema's value list
    ImGui::SetNextItemWidth(width);
    if (auto c = choice_combo("##v", current, r.field->options, r.field->default_option, false, variant_owner(r))) {
      d.edit = FieldEdit::set(TomlValue::string(*c));
    }
    d.judged = r.doc_value;
    return;
  }
  auto mf = ed::model_field(*e);
  std::erase_if(mf.choices, [](const auto& c) { return !c.selectable; });
  if (mf.choices.size() <= 1 && (current.empty() || mf.choices.empty() || current == mf.choices.front().name)) {
    if (selectable_wrapped("##v",choice_name(current.empty() && !mf.choices.empty() ? mf.choices.front().name : current, e->id),false) && env.editor)
      env.editor->inspected_path = r.path;
    if (env.navigation && env.navigation->pending) reveal_last_item(*env.navigation);
    return;
  }
  const std::string preview = current.empty() ? "—" : choice_name(current,e->id);
  ImGui::SetNextItemWidth(width);
  if (ui::value_combo("##v", preview.c_str())) {
    for (std::size_t i = 0; i < mf.choices.size(); ++i) {
      const ed::VariantChoice& c = mf.choices[i];
      const std::string label = choice_name(c.name,e->id);
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::Selectable(label.c_str(), c.name == current, c.selectable ? 0 : ImGuiSelectableFlags_Disabled)) {
        d.edit = FieldEdit::set(TomlValue::string(c.name));
      }
      tooltip_last_item(variant_text(c.name,e->id).tooltip);
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  d.judged = r.doc_value;
}

void draw_marks(const KeyRow&, const Drawn& d, bool range, const WidgetEnv& env) {
  const ImVec4 att = attention_color(env.theme);
  if (!d.error_key.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, att);
    text_wrapped(S(env).tr(d.error_key));
    ImGui::PopStyleColor();
  }
  if (range) tooltip_last_item("This value is outside the allowed range.");
}

}  // namespace

FieldEdit draw_value(const KeyRow& r, FieldState& st, const WidgetEnv& env) {
  Drawn d;
  const Widget w = widget_of(r);
  const std::string unit = r.path == "run.end_us" ? "s" : r.field ? unit_label(*r.field) : std::string();
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  const float avail = ImGui::GetContentRegionAvail().x;
  const float scalar_w = std::max(40.0f, avail - (unit.empty() ? 0.0f : text_width(unit) + spacing));
  ImGui::BeginGroup();
  switch (w) {
    case Widget::INT_BOX:
    case Widget::UNIT_BOX:
    case Widget::FLOAT_BOX:
    case Widget::TEXT_BOX:
    case Widget::TOML_BOX: text_box(r, st, env, w == Widget::TOML_BOX ? avail : scalar_w, d); break;
    case Widget::CHECK_BOX: {
      const TomlValue* eff = effective_value(r);
      bool b = eff != nullptr && eff->is_bool() && eff->as_bool();
      if (sim::gui::ui::checkbox("##v", &b)) d.edit = FieldEdit::set(TomlValue::boolean(b));
      focus_input(env, "##v");

      d.judged = r.doc_value;
      break;
    }
    case Widget::LIST: {
      const TomlValue* eff = effective_value(r);
      const auto& options = r.field->options;
      if (r.path == "logging.level") {
        static const std::vector<std::string> levels{"L0","L1","L2","L3"};
        ImGui::SetNextItemWidth(scalar_w);
        if (auto choice = choice_combo("##v",eff && eff->is_string() ? eff->as_string() : "",levels,1,false,variant_owner(r)))
          d.edit = FieldEdit::set(TomlValue::string(*choice));
        break;
      }
      if (options.size() == 2 && std::count(options.begin(),options.end(),"ON") && std::count(options.begin(),options.end(),"OFF")) {
        bool checked = eff && eff->is_string() && eff->as_string() == "ON";
        if (sim::gui::ui::checkbox("##v",&checked)) d.edit = FieldEdit::set(TomlValue::string(checked ? "ON" : "OFF"));
        break;
      }
      if (options.size() == 1) {
        if (selectable_wrapped("##v",eff ? value_text(r,*eff) : options.front(),false) && env.editor)
          env.editor->inspected_path = r.path;
        if (env.navigation && env.navigation->pending) reveal_last_item(*env.navigation);
        break;
      }
      ImGui::SetNextItemWidth(scalar_w);
      if (auto c = choice_combo("##v", eff != nullptr && eff->is_string() ? eff->as_string() : std::string(),
                                r.field->options, r.field->default_option, false, variant_owner(r))) {
        d.edit = FieldEdit::set(TomlValue::string(*c));
      }
      d.judged = r.doc_value;
      break;
    }
    case Widget::VARIANT_LIST: variant_list(r, env, avail, d); focus_input(env, "##v"); break;
    case Widget::LIST_EDITOR: list_editor(r, st, env, d); break;
    case Widget::FIELD_EDITOR: field_editor(r, st, env, d); break;
    case Widget::TWO_COLUMN_TABLE:
    case Widget::COLUMN_TABLE: column_table(r, st, env, d); break;
  }
  if (w == Widget::LIST) focus_input(env, "##v");
  if (w == Widget::LIST || w == Widget::CHECK_BOX || w == Widget::VARIANT_LIST) {
    if (const auto* value = effective_value(r)) mark_cell(env,r,"value",copy_text(*value),cell_activated());
  }
  if (d.typed_id && env.actions && env.editor) {
    auto& actions = *env.actions;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      if (actions.typed_edit && actions.typed_edit->owner.widget == d.typed_id) actions.typed_edit.reset();
      st = {};
      d.error_key = {};
    } else if (!actions.typed_edit || actions.typed_edit->owner.widget == d.typed_id || actions.commit_typed()) {
      TypedEdit draft{{env.screen, DestinationKind::FIELD, r.path}};
      draft.owner.widget = d.typed_id;
      if (d.edit.op != FieldEdit::Op::NONE) {
        draft.apply = [editor = env.editor, &actions, fn = edit_of(r, std::move(d.edit))] {
          editor->queue_edit(fn);
          actions.raise(GuiEvent::EDIT_VALUE, {});
        };
      }
      actions.typed_edit = std::move(draft);
    }
    d.edit = {};
  }
  if (r.field && (r.field->path == "target_group.spawn_us" || r.field->path == "target_group.slant_range_m")) {
    const char* pair_unit = r.field->path.ends_with("spawn_us") ? "µs" : "m";
    ui::same_line_if_fits(pair_unit);
    ImGui::TextUnformatted(pair_unit);
  }
  if (r.field && r.field->path == "target_group.spawn_us") {
    const auto* pair = effective_value(r);
    if (pair && pair->is_array() && pair->as_array().size()==2 &&
        pair->as_array()[0].is_int() && pair->as_array()[1].is_int())
      text_muted(env.theme,"= " + plain_number(pair->as_array()[0].as_int()/1e6) + " – " +
          plain_number(pair->as_array()[1].as_int()/1e6) + " s");
  }
  if (!unit.empty() && w != Widget::LIST_EDITOR) {
    ImGui::SameLine();
    text_muted(env.theme, unit);
  }
  if (r.field && r.field->unit == "us" && r.path != "run.end_us") {  // 13.2.2: the integer as it is, its seconds (EQ-13-020) next to it
    const TomlValue* v = d.typed ? &*d.typed : effective_value(r);
    if (v && v->is_int()) text_muted(env.theme, "= " + plain_number(v->as_int() / 1e6) + " s");
  }
  ImGui::EndGroup();
  const bool range = out_of_range(r, d.judged);
  if (range || r.highlighted()) ui::severity_mark(range || r.error);
  draw_marks(r, d, range, env);
  if (!d.error_key.empty() && env.actions && env.actions->typed_edit &&
      env.actions->typed_edit->owner.path == r.path && env.actions->typed_edit->owner.screen == env.screen &&
      (ImGui::Button(S(env).tr("navigation.discard")) || (st.active && ImGui::IsKeyPressed(ImGuiKey_Escape)))) {
    ImGui::ClearActiveID();
    env.actions->typed_edit.reset();
    st = {};
  }
  return std::move(d.edit);
}

void model_information(const core::registry::Entry& model, const Strings& str) {
  const bool search = model.id == "MDL-RRM-SEARCH-v1";
  const std::string title = (search ? "Search workload model" : model.title) + std::string("###model-info");
  if (ImGui::Button("Model information")) ImGui::OpenPopup(title.c_str());
  tooltip_last_item(search ? "Show what the search workload model covers and what it leaves out." :
                             "Inspect this model's assumptions and sources.");
  ImGui::SetNextWindowSize({std::min(ImGui::GetMainViewport()->WorkSize.x, std::max(480.f, 32 * ImGui::GetFontSize())), 0}, ImGuiCond_Appearing);
  if (!ui::begin_dialog(title.c_str())) return;
  draw_registry_info(model, str);
  if (ui::dialog_actions({{"Close"}}) == 0 || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

void draw_registry_info(const core::registry::Entry& e, const Strings& str) {
  const auto join = [](const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : ", ") + x;
    return s.empty() ? std::string("\xE2\x80\x94") : s;
  };
  if (ImGui::BeginTable("model-properties", 2, ImGuiTableFlags_SizingStretchProp)) {
    ui::table_column("Property", false, "Simplification");
    ui::table_column("Description", true);
    const bool search = e.id == "MDL-RRM-SEARCH-v1";
    ui::detail_identity("What it models", search ? "Search jobs that share the antenna with tracking." : e.title);
    if (!e.approx.empty()) {
      std::string description = e.approx;
      for (auto pos = description.find("(MDL-"); pos != description.npos; pos = description.find("(MDL-")) {
        const auto end = description.find(')',pos);
        if (end == description.npos) break;
        description.erase(pos,end-pos+1);
      }
      if (search) description = "Search consumes beam time. Initial cues represent detections. The model omits the search detection delay before track initiation.";
      if (e.id == "MDL-RAD-DWELL-v1")
        description = "By range, a job takes its dwell length from the range predicted when the job is created or its release changes. A target that is farther away at the look than this range and the range margin allow gives no echo.";
      ui::detail_identity("Simplification", description);
    }
    ui::detail_identity("Affects results", e.result_impact == core::registry::ResultImpact::kNone ? "No" : "Yes");
    auto sources = e.citations;
    for (auto& citation : sources) {
      if (citation.starts_with("blair1996tr")) citation.replace(0,11,"Blair et al. (1996)");
      else if (citation == "ghosh2004integrated") citation = "Ghosh et al. (2004)";
      else if (citation == "mw-mpar-sat-example") citation = "MathWorks multifunction radar example";
      else if (citation == "mw-multibeam-example") citation = "MathWorks multibeam example";
    }
    ui::detail_identity("Sources", sources.empty() ? "None listed" : join(sources));
    ImGui::EndTable();
  }
  if (!ui::exact_values()) return;
  std::vector<std::pair<std::string_view, std::string>> rows = {
      {K("editor_panels.info.id"), e.id},
      {K("editor_panels.info.title"), e.title},
      {K("editor_panels.info.role"), variant_text(ed::to_token(e.role)).name},
      {K("editor_panels.info.result_impact"), variant_text(ed::to_token(e.result_impact)).name},
      {K("editor_panels.info.basis"), variant_text(ed::to_token(e.basis)).name},
      {K("editor_panels.info.deviation"), join(e.deviation)},
      {K("editor_panels.info.citations"), join(e.citations)},
      {K("editor_panels.info.approx"), e.approx.empty() ? std::string("\xE2\x80\x94") : e.approx},
  };
  if (ImGui::BeginTable("##info_rows", 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
    for (const auto& [key, value] : rows) {
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      ImGui::TextUnformatted(str.tr(key));
      if (const auto* tip = str.find(std::string("editor_info_tips.") + std::string(key.substr(key.rfind('.') + 1)))) tooltip_last_item(tip->en);
      ImGui::TableSetColumnIndex(1);
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 30.0f * ImGui::GetFontSize());
      ImGui::TextUnformatted(value.c_str());
      ImGui::PopTextWrapPos();
    }
    ImGui::EndTable();
  }
  if (ImGui::Button("Copy model ID")) ImGui::SetClipboardText(e.id.c_str());
}

void draw_row_table(const char* id, std::span<const KeyRow> rows, FieldStates& states, const WidgetEnv& env,
                    RowTableOut& out, std::string_view filter) {
  const Strings& str = S(env);
  const ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp;
  const bool stacked = ImGui::GetContentRegionAvail().x < 12.f * ImGui::GetFontSize();
  ImGui::PushID(stacked ? 1 : 0);  // Keep the ordinary form's saved column widths.
  WholeTableRows whole(id);
  if (!ImGui::BeginTable(id, stacked ? 1 : 3, flags)) {
    ImGui::PopID();
    return;
  }
  if (!stacked) {
    ImGui::TableSetupColumn(!rows.empty() && !rows.front().field ? "Input name" : str.tr("editor_panels.row.key"), ImGuiTableColumnFlags_WidthStretch, rows.empty() || rows.front().field ? 1.2f : 1.85f);
    ImGui::TableSetupColumn(str.tr("editor_panels.row.value"), ImGuiTableColumnFlags_WidthStretch, 1.65f);
    ImGui::TableSetupColumn(str.tr("editor_panels.row.resolved"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    const char* tips[] = {"Identifies the exact configuration setting.", "Shows the value for the selected setting and scope.",
        "Shows the value PHAROS will use and the configuration layer that supplied it."};
    for (int col = 0; col < 3; ++col) {
      ImGui::TableSetColumnIndex(col); ImGui::TableHeader(ImGui::TableGetColumnName(col)); tooltip_last_item(tips[col]);
    }
  }
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const KeyRow& r = rows[i];
    if (!row_passes(r, filter)) continue;
    ImGui::TableNextRow();
    whole.row();
    ImGui::PushID(r.path.c_str());

    ImGui::TableSetColumnIndex(0);
    const auto label = field_label(r, str);
    const auto* doc = env.editor ? env.editor->doc() : nullptr;
    const char* title = doc ? doc->supplied_text(r.path) : nullptr;
    const bool paired_duration = env.editor && env.editor->baseline_components && r.path == "run.end_us";
    const bool fixed = title || paired_duration || !env.editable || r.locked || !r.field || r.path == "meta.kind" || r.path == "meta.format_version";
    const auto run_value = fixed && env.editor ? run_override_value(*env.editor,r.path) : std::nullopt;
    const auto source = paired_duration ? "Same as A" : title ? "Supplied example" : run_value ? "This run only" : doc && doc->file().empty() && r.doc_value && !r.edited ? "Template" : source_text(r,env.editor ? env.editor->last_validation() : nullptr,str);
    WidgetEnv field = env;
    field.source = source;
    const auto selected = [&](std::string_view cell) {
      return env.editor && env.editor->selected_cell && env.editor->inspected_path == r.path &&
             env.editor->selected_cell->field == r.path && env.editor->selected_cell->cell == cell;
    };
    const auto unit = r.field ? unit_label(*r.field) : std::string();
    const bool list_unit = r.field && widget_of(r) == Widget::LIST_EDITOR && !unit.empty() &&
                           r.field->path != "target_group.spawn_us" && r.field->path != "target_group.slant_range_m";
    const bool picked_name = selectable_wrapped("##name",list_unit ? label + " (" + unit + ")" : label,selected("name"));
    mark_cell(field,r,"name",r.path,picked_name || cell_activated());
    if (fixed && env.navigation && env.navigation->pending && env.navigation->to.path == r.path)
      reveal_last_item(*env.navigation);
    if (env.navigation && env.navigation->to.path == r.path && env.navigation->pending && env.editor)
      env.editor->inspected_path = r.path;
    tooltip_last_item(field_tip(r, str, env.registry));
    // 13.2.2: the registry "info" window of a [models] item (also while the form is read only).
    if (const core::registry::Entry* e = env.registry && env.screen != ScreenId::SETTINGS ? env.registry->find(models_item(r)) : nullptr) {
      model_information(*e, str);
    }

    if (stacked) ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(stacked ? 0 : 1);
    if (!field.navigation || field.navigation->to.kind != DestinationKind::FIELD ||
        field.navigation->to.path != r.path) field.navigation = nullptr;
    if (field.navigation && field.navigation->pending && !ImGui::IsRectVisible(ImVec2(1, ImGui::GetFrameHeight()))) {
      ImGui::SetScrollHereY(0.5f);
      field.navigation->seen = true;
    }
    FieldEdit e;
    if (fixed) {
      const auto* value = run_value ? &*run_value : effective_value(r);
      const bool seconds = r.path == "run.end_us" && value && value->is_int();
      const auto exact = seconds ? display::us_field_seconds(value->as_int()) : value ? copy_text(*value) : std::string{};
      const std::string shown = title ? title : seconds ? plain_number(value->as_int() / 1e6) + " s"
          : value ? display_field_value(r, *value) : "—";
      const bool picked = selectable_wrapped("##shown",shown,selected("value"));
      if (value) mark_cell(field,r,"value",exact,picked || cell_activated());
    } else e = draw_value(r,states.at(r.path),field);
    const auto* shown = effective_value(r);
    const auto variant = shown && shown->is_string() && r.field &&
      (r.field->kind == ed::FieldKind::ENUM || !models_item(r).empty()) ?
          variant_text(shown->as_string(), variant_owner(r)) : VariantText{};
    if (paired_duration) tooltip_last_item("B uses A's duration so that both runs cover the same time.");
    else if (title) tooltip_last_item(r.doc_value ? "Stored text: " + copy_text(*r.doc_value) : "The example file has no stored text for this field.");
    else if (r.inactive && env.editable) tooltip_last_item("The current selection does not use this setting.");
    else if (r.locked && env.editable) tooltip_last_item(env.editor && env.editor->doc()->standard_origin() ?
        "Supplied examples are read-only. Use Save scenario copy... to keep changes in a file." :
        "Reference value. Tick Edit reference values to change it.");
    else if (fixed && env.editor && env.editor->baseline_components && r.path.starts_with("alg."))
      tooltip_last_item("Fixed by Baseline A's scenario.");
    else tooltip_last_item(variant.recognized ? variant.tooltip : field_tip(r,str,env.registry));
    if (field.navigation && field.navigation->pending && !field.navigation->seen &&
        !field.navigation->to.subfield.empty()) {
      // The diagnostic names an absent cell. Reveal the enclosing editor on the next frame.
      field.navigation->to.subfield.clear();
      field.navigation->seen = true;
    }
    if (env.editor && ImGui::IsItemVisible()) {
      if (r.path == "run.master_seed") env.editor->seed_visible = true;
      if (r.path == "run.index") env.editor->index_visible = true;
      if (r.path == "run.end_us") env.editor->duration_visible = true;
    }
    if (e.op != FieldEdit::Op::NONE) out.edits.emplace_back(i, std::move(e));

    if (stacked) ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(stacked ? 0 : 2);
    const bool can_revert = env.editable && !paired_duration && (r.doc_value || r.edited) && !r.locked && r.path != "meta.kind" && r.path != "meta.format_version";
    const auto* inherited = can_revert ? inherited_value(r,env.editor ? env.editor->last_validation() : nullptr) : nullptr;
    const bool picked_source = selectable_wrapped("##source", stacked ? "Source: " + source : source, selected("source"));
    mark_cell(field, r, "source", source, picked_source || cell_activated());
    if (source == "Not set" && r.field && !r.inactive_policy && (r.error || r.field->declaration_required))
      tooltip_last_item("Required: enter a value; there is no default.");
    else tooltip_last_item(paired_duration ? "B uses A's duration so that both runs cover the same time." : source);
    if (can_revert && !fixed && inherited && r.doc_value && source != "Template") {
      if (ui::link("Use default")) out.edits.emplace_back(i, FieldEdit::revert());
      tooltip_last_item("Default: " + display_field_value(r, *inherited));
    }
    const bool from_template = doc && doc->file().empty();
    if (can_revert && !fixed && r.edited && !r.new_entry && (r.file_value || !from_template)) {
      if (ui::link(from_template ? "Revert to template" : "Revert to saved"))
        out.edits.emplace_back(i, r.file_value ? FieldEdit::set(*r.file_value) : FieldEdit::revert());
      tooltip_last_item(std::string(from_template ? "Template: " : "Saved: ") +
                        (r.file_value ? display_field_value(r, *r.file_value) : "Not set"));
    }
    if (((can_revert && !r.field) || (r.inactive && env.editable)) && r.doc_value) {
      if (ui::link("Remove input")) out.edits.emplace_back(i, FieldEdit::revert());
      tooltip_last_item(r.inactive ? "Remove this unused setting from the scenario." : "Remove this unrecognized input.");
    }
    ImGui::PopID();
  }
  ImGui::EndTable();
  ImGui::PopID();
}

}  // namespace sim::gui::editor_panels
