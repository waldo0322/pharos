// SPDX-License-Identifier: MIT
#include "gui/panels/runctl/quantity_help.hpp"
#include "gui/panels/runctl/disclosure_button.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/panels/tables/events_panel.hpp"

#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"
#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>

#include "gui/display/display_labels.hpp"
#include "gui/display/input_parse.hpp"
#include "gui/display/number_text.hpp"
#include "gui/panels/tables/table_draw.hpp"

namespace sim::gui::tables {

namespace {

constexpr ImGuiTableFlags kTableFlags =
    ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter |
    ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable |
    ImGuiTableFlags_Hideable | ImGuiTableFlags_SizingFixedFit;

// events.csv `source` enumeration (CH12 12.3.3).
constexpr std::array<std::string_view, 10> kSources{"ENGINE",    "TARGET_SIM", "SENSOR",     "TRACKER", "TRACK_MGMT",
                                                    "HOST_JOB",  "DISPATCHER", "SEARCH_MGR", "PLUGIN",  "EVALUATOR"};

std::string with_id(const char* text, const char* id) { return std::string(text) + "###" + id; }


// A typical widest cell of each events.csv column, and of each 10.5.3 message column, for the first column widths.
constexpr std::array<std::string_view, kEventColumns> kEventSamples{
    "0", "1000.000000", "HOOK_TRACK_CONFIRMED", "9", "TARGET_SIM", "99999", "99999", "999999", "999999",
    "DECLARED_END", "W-MONODOMAIN", "1000.000000 s", "1000.000000 s", "150.000 km", "-60.000 deg", "-60.000 deg",
    "MDL-RAD-MONOPULSE-v1"};
constexpr std::array<std::string_view, kValidationColCount> kValidationSamples{
    "W-HIGHLOAD", "CFG_TARGET_LATE_CUE", "scenario_file.toml:123:45", "target[ac1].cue.t_us", "1500000", ""};

std::string_view string_at(const Cell* row, int c, const StringTable& s) noexcept {
  return cell_empty(row[c]) ? std::string_view() : s.text(row[c]);
}

std::string event_title(const Cell* row, const EventRowView& view, const ViewModel& vm,
                        std::size_t event_row, const RunObservation::SeparationPartner& partner, const Strings& labels) {
  const auto& strings = vm.stores->strings;
  const auto kind = string_at(row, kEvEvent, strings);
  const auto code = string_at(row, kEvCode, strings);
  if ((kind == "WARNING" || kind == "CFG_WARNING") && !view.blanked(kEvCode)) {
    if (code == "W-MINSEP") {
      const std::string title = labels.tr("finding.separation_event");
      if (partner && kind == "CFG_WARNING" && !cell_empty(row[kEvTarget])) {
        if (const auto other = partner(vm, event_row))
          return title + ": " + target_label(vm.rs, cell_as_int(row[kEvTarget])) + " and " +
                 target_label(vm.rs, *other);
      }
      return !view.blanked(kEvTarget) && !cell_empty(row[kEvTarget]) ?
          title + ": " + target_label(vm.rs, cell_as_int(row[kEvTarget])) : title;
    }
    const auto warning = variant_text(code);
    if (warning.recognized) return warning.name;
    if (kind == "CFG_WARNING") {
      static constexpr std::pair<std::string_view, std::string_view> causes[]{
          {"W-LAMBDA", "the run duration differs from the 180 s reference for the false-deletion bound"},
          {"W-CFGUNKNOWN", "an unrecognized setting was ignored"}, {"W-CFGINACTIVE", "a setting is inactive"},
          {"W-QRAMK", "the Q-RAM model has multiple dwell counts with little effect on signal-to-noise ratio"},
          {"W-PLGRULE", "a policy component reported a configuration warning"},
          {"W-CAMPDUP", "two campaign entries have the same configuration"},
          {"W-SPAWNOUT", "a target appears outside coverage"}, {"W-NOCUE", "a target has no cue"},
          {"W-CUECLAMP", "the cue range was limited"}, {"W-BLAIRGEO", "the Blair preset uses a curved Earth model"},
          {"W-HIGHLOAD", "estimated beam demand reaches or exceeds capacity"}};
      for (const auto& [key, message] : causes)
        if (key == code) return "Input warning · " + std::string(message);
    }
  }
  return event_display_name(kind);
}


// 13.3.2: in the analyst view a row is a truth element when the operator view would hide it or blank a filled cell.
bool truth_row(const Cell* row, const StringTable& s) noexcept {
  const EventRowView op =
      operator_view_event(string_at(row, kEvEvent, s), string_at(row, kEvSource, s), string_at(row, kEvCode, s));
  if (!op.visible) return true;
  for (int c = 0; c < kEventColumns; ++c) {
    if (op.blanked(c) && !cell_empty(row[c])) return true;
  }
  return false;
}

}  // namespace

// ---- validation messages ----------------------------------------------------------------------------------------

void ValidationMessagesView::draw(PanelContext& ctx, std::span<const ValidationMessage> messages) {
  const Strings& s = ctx.str;
  hovered_.reset();
  hovered_col_ = -1;
  const ValidationCounts n = count_messages(messages);
  ImGui::TextUnformatted(s.tr("panel.events.validation.title"));
  ImGui::SameLine();
  ImGui::TextDisabled("%s", s.fmt("panel.events.validation.counts", {{"errors", count_text(n.errors, "error", "errors")},
                                                                     {"warnings", count_text(n.warnings, "warning", "warnings")}})
                                .c_str());
  const float w = 9.0f * ImGui::GetFontSize();
  const std::array<const char*, 3> classes{s.tr("panel.events.filter.all"), s.tr("panel.events.validation.errors"),
                                           s.tr("panel.events.validation.warnings")};
  int cls = static_cast<int>(filter_.cls);
  FlowRow row(0.0f);
  const char* class_label = s.tr("panel.events.filter.class");
  row.next(FlowRow::labelled(class_label, w));
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(class_label);
  ImGui::SameLine();
  if (index_combo("##vclass", cls, classes, w)) filter_.cls = static_cast<ValidationFilter::Class>(cls);
  const char* search_label = "Find finding or setting";
  row.next(FlowRow::labelled(search_label, 2.0f * w));
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(search_label);
  ImGui::SameLine();
  if (focus_filter_) {
    ImGui::SetKeyboardFocusHere();
    focus_filter_ = false;
  }
  text_box("##vsearch", filter_.text, s.tr("panel.events.validation.search_hint"), 2.0f * w);
  if (messages.empty()) {
    ImGui::TextDisabled("%s", s.tr("panel.events.validation.none"));
    return;
  }
  const std::vector<std::size_t> vis = visible_messages(messages, filter_);
  if (!ImGui::BeginTable("##validation", kValidationColCount, kTableFlags, ImVec2(0.0f, ImGui::GetContentRegionAvail().y))) {
    return;
  }
  ImGui::TableSetupScrollFreeze(0, 1);
  for (int c = 0; c < kValidationColCount; ++c) {
    const std::string head(validation_column_name(static_cast<ValidationCol>(c)));
    const bool text = static_cast<ValidationCol>(c) == ValidationCol::TEXT;  // the sentence takes the rest
    const ImGuiTableColumnFlags f = (c == 0 ? ImGuiTableColumnFlags_NoHide : ImGuiTableColumnFlags_None) |
                                    (text ? ImGuiTableColumnFlags_WidthStretch : ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn(head.c_str(), f, text ? 1.0f : column_width(head, kValidationSamples[static_cast<std::size_t>(c)]));
  }
  ImGui::TableHeadersRow();
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int>(vis.size()));
  while (clipper.Step()) {
    for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
      const std::size_t i = vis[static_cast<std::size_t>(k)];
      const ValidationMessage& m = messages[i];
      ImGui::TableNextRow();
      ImGui::PushID(static_cast<int>(i));
      ImGui::TableSetColumnIndex(0);
      const std::string cls_text(validation_cell(m, ValidationCol::CLASS));
      const bool clicked = ImGui::Selectable(cls_text.c_str(), chosen_ == i,
                                             ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap);
      const bool row_hovered = ImGui::IsItemHovered();
      for (int c = 1; c < kValidationColCount; ++c) {
        if (ImGui::TableSetColumnIndex(c)) cell_text(validation_cell(m, static_cast<ValidationCol>(c)));
      }
      const int hc = ImGui::TableGetHoveredColumn();
      const int col = hc >= 0 && hc < kValidationColCount ? hc : -1;
      if (row_hovered) {
        hovered_ = i;
        hovered_col_ = col;
      }
      if (clicked) {
        ctx.actions.reveal_validation(i);
        chosen_ = i;
        if (clicked) chosen_col_ = col;
      }
      ImGui::PopID();
    }
  }
  ImGui::EndTable();
}

std::optional<std::string> ValidationMessagesView::copy_text(std::span<const ValidationMessage> messages) const {
  const std::optional<std::size_t> row = hovered_ ? hovered_ : chosen_;
  const int col = hovered_ ? hovered_col_ : chosen_col_;
  if (!row || *row >= messages.size()) return std::nullopt;
  const ValidationMessage& m = messages[*row];
  if (col < 0) return validation_line(m);
  return std::string(validation_cell(m, static_cast<ValidationCol>(col)));
}

// ---- events ------------------------------------------------------------------------------------------------------

void EventsPanel::draw(PanelContext& ctx) {
  const int frame = ImGui::GetFrameCount();
  if (last_draw_frame_ >= 0 && frame - last_draw_frame_ > 1) goto_error_.clear();
  last_draw_frame_ = frame;
  const ViewModel& vm = ctx.vm;
  if (can_edit_scenario(vm.state)) {  // 13.2.10: the validation messages of 13.3.4
    validation_.draw(ctx, validation_messages(vm));
    return;
  }
  if (vm.stores == nullptr || vm.rs == nullptr) {
    if (vm.state != GuiState::STARTING) ImGui::TextDisabled("%s", ctx.str.tr("panel.events.info.no_run"));
    return;
  }
  const auto previous_filter = filter_;
  const bool go = draw_filters(ctx);
  if (!(previous_filter == filter_)) goto_error_.clear();
  const EventView view = event_view_of(vm);
  const double hz = vm.gui != nullptr ? vm.gui->text_refresh_hz : 0.0;
  // New rows join at gui.text_refresh_hz (13.3b.7); a filter or view change rebuilds at once.
  if (!index_.built_for(view, filter_) || clock_.due(vm.wall_us, hz)) {
    index_.update((*vm.stores)[Ring::EVENT], vm.stores->strings, view, filter_);
    clock_.mark(vm.wall_us);
  }
  if (go) go_to_time(ctx);
  if (view.replay && !replay_positioned_ && index_.size()) {
    if (!chosen_seq_) {
      const auto k = index_.first_at_or_after((*vm.stores)[Ring::EVENT], std::max<Time>(0, vm.t_disp_us));
      if (k < index_.size()) scroll_to_ = k;
    } else scroll_to_ = index_.position_of(chosen_seq_);
    replay_positioned_ = true;
  }
  draw_footer(ctx);
  const auto padding = ImGui::GetStyle().CellPadding;
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {padding.x, std::max(0.f, padding.y - ctx.scale)});
  const float scroll = ui::table_scrollbar_height("##events");
  draw_table(ctx, ui::table_height(static_cast<int>(index_.size()), 1, scroll) + scroll);
  ImGui::PopStyleVar();
}

bool EventsPanel::draw_filters(PanelContext& ctx) {
  const Strings& s = ctx.str;
  const float w = 9.0f * ImGui::GetFontSize();
  const char* all = s.tr("panel.events.filter.all");
  if (disclosure_button("Columns###Columns")) ImGui::OpenPopup("event_columns");
  ImGui::SetItemTooltip("Choose the recorded fields shown for each event.");
  if (ImGui::BeginPopup("event_columns")) {
    for (int c = 0; c <= kEventColumns; ++c) {
      if (c == 0 || c == kEvSource || c == kEvQclass || (c > kEvCode && c < kEventColumns) || c == kEvTime || (c == kEvTarget && !ctx.vm.truth_shown)) continue;
      const auto bit = 1u << c;
      if (ImGui::MenuItem(event_column_head(c, filter_.event).c_str(), nullptr, (columns_ & bit) != 0)) columns_ ^= bit;
    }
    ImGui::EndPopup();
  }
  ui::same_line_if_fits("Filters (7) ▾");
  const int active = !filter_.event.empty() + !filter_.source.empty() + !filter_.code.empty() +
      (filter_.cls != EventFilter::Class::ALL) + filter_.track.has_value() + filter_.job.has_value() + !filter_.text.empty();
  const auto caption = (active ? "Filters (" + std::to_string(active) + ")" : std::string("Filters")) + "###Filters";
  if (disclosure_button(caption.c_str())) ImGui::OpenPopup("event_filters");
  ImGui::SetItemTooltip("Filter by event type, reporting component, severity, issue, track or job.");
  if (ImGui::IsPopupOpen("event_filters"))
    ImGui::SetNextWindowPos({ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y}, ImGuiCond_Appearing);
  if (ImGui::BeginPopup("event_filters")) {
    const float input_width = w * 1.6f;
    const float column = ImGui::GetCursorPosX() + ImGui::CalcTextSize("Reported by").x + ImGui::GetStyle().ItemSpacing.x;
    auto field_label = [column](const char* name) {
      ui::label_control(name);
      ImGui::SetCursorPosX(column);
    };
    if (!filter_.text.empty()) {
      field_label("Search");
      ImGui::TextUnformatted(filter_.text.c_str());
      ImGui::SameLine();
      if (ui::ordinary_action("Clear search")) filter_.text.clear();
    }
    field_label("Event type");
    ImGui::SetNextItemWidth(input_width);
    const auto selected = event_display_name(filter_.event);
    if (ui::value_combo("##event", selected.empty() ? all : selected.c_str())) {
      if (ImGui::Selectable(all, filter_.event.empty())) filter_.event.clear();
      for (const auto& token : index_.event_names())
        if (ImGui::Selectable(event_display_name(token).c_str(), token == filter_.event)) filter_.event = token;
      ImGui::EndCombo();
    }
    field_label(ctx.str.tr("panel.events.filter.source"));
    ImGui::SetNextItemWidth(input_width);
    if (ui::value_combo("##source", filter_.source.empty() ? all : event_display_name(filter_.source).c_str())) {
      if (ImGui::Selectable(all, filter_.source.empty())) filter_.source.clear();
      for (auto src : kSources)
        if (ImGui::Selectable(event_display_name(src).c_str(), filter_.source == src)) filter_.source = src;
      ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("Filter by the part of the simulator that reported the event.");
    field_label("Severity");
    const std::array severity{all, "Warning", "Error"};
    int cls = static_cast<int>(filter_.cls);
    if (index_combo("##severity", cls, severity, input_width)) filter_.cls = static_cast<EventFilter::Class>(cls);
    field_label("Issue code");
    ImGui::SetNextItemWidth(input_width);
    const auto issue = event_display_name(filter_.code);
    if (ui::value_combo("##code", filter_.code.empty() ? all : issue.c_str())) {
      if (ImGui::Selectable(all, filter_.code.empty())) filter_.code.clear();
      for (const auto& code : index_.codes())
        if (ImGui::Selectable(event_display_name(code).c_str(), filter_.code == code)) filter_.code = code;
      ImGui::EndCombo();
    }
    auto id_box = [&](const char* label, std::string& value) {
      field_label(label);
      text_box((std::string("##") + label).c_str(), value, "", input_width);
      const auto number = display::parse_int_field(value);
      if (!value.empty() && (!number.ok || number.value < 0)) ImGui::TextUnformatted("Enter a nonnegative integer ID.");
      return number;
    };
    const auto track = id_box("Track ID", track_text_), job = id_box("Job ID", job_text_);
    filter_.track = track_text_.empty() ? std::nullopt : std::optional<std::int64_t>(track.ok ? track.value : -1);
    filter_.job = job_text_.empty() ? std::nullopt : std::optional<std::uint64_t>(job.ok ? job.value : -1);
    ImGui::BeginDisabled(filter_.empty());
    if (ui::ordinary_action("Clear filters")) { filter_ = {}; track_text_.clear(); job_text_.clear(); }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", filter_.empty() ? "No filters are active." : "Show all events in this viewpoint.");
    ImGui::EndPopup();
  }
  ui::same_line_if_fits("Find event                 ");
  ui::label_control(s.tr("panel.events.filter.search"));
  if (focus_filter_) { ImGui::SetKeyboardFocusHere(); focus_filter_ = false; }
  text_box("##search", filter_.text, s.tr("panel.events.filter.search_hint"), std::max(w, ImGui::GetContentRegionAvail().x));
  ImGui::SetItemTooltip("Search event names, original codes, reporting components, reasons and tags.");
  const std::string go = with_id(s.tr("panel.events.filter.go"), "go");
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(s.tr("panel.events.filter.go_to"));
  ImGui::SameLine();
  bool entered = false;
  if (text_box("##goto", goto_text_, s.tr("panel.events.filter.go_to_hint"), 0.8f * w, &entered)) goto_error_.clear();
  ImGui::SameLine();
  const bool ready = goto_text_.find_first_not_of(" \t") != std::string::npos;
  ImGui::BeginDisabled(!ready);
  const bool pressed = ui::ordinary_action(go.c_str());
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", ready ? s.tr("panel.events.filter.go_tip") : "Enter a simulation time in seconds.");
  return ready && (entered || pressed);
}

void EventsPanel::go_to_time(PanelContext& ctx) {
  // Go to time: the first shown row at or after the entered time (EQ-13-023 unit input: "12.5 s", "250 ms", µs).
  std::string input = goto_text_;
  const auto end = input.find_last_not_of(" \t");
  if (end != std::string::npos) {
    input.resize(end + 1);
    if (input.back() >= '0' && input.back() <= '9') input += " s";
  }
  const display::IntInput t = display::parse_us_input(input);
  if (!t.ok) {
    goto_error_ = display::input_error_text(ctx.str, t.error);
    return;
  }
  find_event(ctx, t.value);
}

bool EventsPanel::find_event(PanelContext& ctx, Time time) {
  goto_error_.clear();
  if (!ctx.vm.stores) return false;
  const auto k = index_.first_at_or_after((*ctx.vm.stores)[Ring::EVENT], time);
  if (k >= index_.size()) {
    goto_error_ = "No matching event at or after " + time_readout(time);
    if (ctx.vm.rs && time > ctx.vm.rs->t_end_us) goto_error_ += " (run ends at " + time_readout(ctx.vm.rs->t_end_us) + ")";
    else if (ctx.vm.source == ViewSource::LIVE && time > ctx.vm.t_disp_us)
      goto_error_ += " (current time " + time_readout(ctx.vm.t_disp_us) + ")";
    goto_error_ += ".";
    return false;
  }
  scroll_to_ = k;
  select_event(ctx, k, kEvTime);
  return true;
}

bool EventsPanel::includes_event(const ViewModel& vm, std::size_t row) const {
  if (!vm.stores || row >= (*vm.stores)[Ring::EVENT].size()) return false;
  const auto* cells = (*vm.stores)[Ring::EVENT].row(row);
  const auto& strings = vm.stores->strings;
  return event_passes(cells, event_row_view(cells, strings, event_view_of(vm)), strings, filter_);
}

bool EventsPanel::reveal_event(PanelContext& ctx, std::uint64_t sequence) {
  if (!ctx.vm.stores) return false;
  index_.update((*ctx.vm.stores)[Ring::EVENT], ctx.vm.stores->strings, event_view_of(ctx.vm), filter_);
  const auto position = index_.position_of(sequence);
  if (!position) return false;
  scroll_to_ = position;
  select_event(ctx, *position, kEvEvent, false);
  return true;
}

void EventsPanel::select_event(PanelContext& ctx, std::size_t k, int col, bool seek) {
  const auto& vm = ctx.vm;
  const auto& store = (*vm.stores)[Ring::EVENT];
  const auto& strings = vm.stores->strings;
  const auto& e = index_.entry(k);
  const auto at = find_row(store, e.seq);
  if (!at) return;
  const auto* row = store.row(*at);
  const auto rv = index_.view_of(k);
  if (seek && ctx.navigation) ctx.navigation->remember_location();
  if (investigation) {
    InspectedRecord record;
    record.title = "Event details";
    record.inspected = cell_empty(row[kEvTime]) ? vm.t_disp_us : cell_as_int(row[kEvTime]);
    record.slot = run_slot;
    record.record_row = std::pair{Ring::EVENT, e.seq};
    auto radar_view = event_view_of(vm);
    radar_view.truth_shown = false;
    const auto radar = event_row_view(row, strings, radar_view);
    record.outcome = event_title(row, rv, vm, *at, separation_partner, ctx.str);
    record.analyst = !radar.visible || record.outcome != event_title(row, radar, vm, *at, separation_partner, ctx.str);
    if (!rv.blanked(kEvTrack) && !cell_empty(row[kEvTrack]))
      record.track = static_cast<TrackId>(cell_as_int(row[kEvTrack]));
    if (vm.truth_shown && !rv.blanked(kEvTarget) && !cell_empty(row[kEvTarget]))
      record.aircraft = cell_as_int(row[kEvTarget]);
    const auto event = strings.text(row[kEvEvent]);
    constexpr auto field_order = [] {
      std::array<int, kEventColumns> fields{kEvTarget, kEvTime, kEvTrack, kEvJob, kEvSource, kEvTag};
      std::size_t next = 6;
      for (int col = 0; col < kEventColumns; ++col)
        if (std::find(fields.begin(), fields.begin() + 6, col) == fields.begin() + 6) fields[next++] = col;
      return fields;
    }();
    for (const int c : field_order) {
      if (rv.blanked(c)) continue;
      if (cell_empty(row[c])) {
        if (c == kEvTarget && vm.truth_shown && !cell_empty(row[kEvTrack]))
          record.fields.push_back({"Target", "—", {}, std::nullopt, true, false, {}, {}, "This event does not record the target."});
        if (c == kEvTrack || c == kEvJob)
          record.fields.push_back({event_column_head(c, event), "—", {}, std::nullopt, false, false, {}, {},
                                   c == kEvTrack ? "This event has no associated track." : "This event has no associated job."});
        continue;
      }
      const auto raw = event_cell_copy(row, c, rv, strings).text;
      auto value = event_cell_text(row, c, rv, strings);
      const auto heading = c == kEvTime ? std::string("Time") : event_column_head(c, event, string_at(row, kEvCode, strings));
      bool exact_only = c == 0 || c == kEvQclass || c == kEvEvent || heading == "Tag" ||
                        heading.starts_with("Integer ") || heading.starts_with("Value ");
      if (c == kEvTime) value = time_readout(record.inspected);
      if (c == kEvSource) value = event_display_name(raw);
      if (c == kEvTarget) value = target_label(vm.rs, cell_as_int(row[c]));
      if (c == kEvTag && event != "RUN_START") value = event_display_name(raw);
      if (c == kEvReason || c == kEvCode) {
        const auto display = variant_text(raw);
        if (display.recognized) value = display.name;
        else exact_only = true;
      }
      if (event == "TRACK_CONFIRM" && raw == "IMMEDIATE") {
        value = "Confirmed as soon as acquisition finished";
        exact_only = false;
      }
      record.fields.push_back({heading, value, {}, raw, radar.blanked(c), exact_only,
                               std::string(display::ring_columns(Ring::EVENT)[c].name)});
    }
    record.fields.push_back({"Event number", std::to_string(e.seq), {}, std::nullopt, false, false, "sequence"});
    investigation->select(std::move(record));
  }
  goto_error_.clear();
  chosen_seq_ = e.seq;
  chosen_col_ = col;
  // 13.2.10: a row with a track selects that track; every row moves the beam timeline and, in REPLAY, the replay
  // clock to the row's time (ShellActions::seek_time).
  std::vector<TrackId> tracks;
  std::vector<std::int64_t> targets;
  if (!rv.blanked(kEvTrack) && !cell_empty(row[kEvTrack]) && cell_as_int(row[kEvTrack]) > 0)
    tracks.push_back(static_cast<TrackId>(cell_as_int(row[kEvTrack])));
  if (vm.truth_shown && !rv.blanked(kEvTarget) && !cell_empty(row[kEvTarget]) && cell_as_int(row[kEvTarget]) >= 0)
    targets.push_back(cell_as_int(row[kEvTarget]));
  ctx.actions.set_selection(std::move(tracks), std::move(targets));
  if (seek && seek_recorded_event && vm.source == ViewSource::REPLAY) seek_recorded_event(*at);
  else if (seek && !cell_empty(row[kEvTime])) ctx.actions.seek_time(cell_as_int(row[kEvTime]));
}

void EventsPanel::draw_table(PanelContext& ctx, float height) {
  const ViewModel& vm = ctx.vm;
  const RecordStore& store = (*vm.stores)[Ring::EVENT];
  const StringTable& strings = vm.stores->strings;
  constexpr auto defaults = (1u << kEvTime) | (1u << kEvEvent) | (1u << kEvTrack) | (1u << kEvTarget);
  const bool compact = (columns_ & ~defaults) == 0;
  const auto previous_widths = std::exchange(visible_widths_, {});
  auto initial_width = [&](int field, const std::string& heading) {
    const auto sample = field == kEvTime ? std::string_view("180.000") :
                        field == kEvTarget ? std::string_view("ac-99 (65635)") :
                        field == kEvEvent || field == kEvTrack ? std::string_view("0") :
                        field == kEventColumns ? std::string_view("999999") : kEventSamples[field];
    const float content = ImGui::CalcTextSize(sample.data(), sample.data() + sample.size()).x;
    return std::max({ImGui::CalcTextSize(heading.c_str()).x, content,
                     field < kEventColumns ? previous_widths[field] : 0.f});
  };
  auto flags = (kTableFlags & ~(ImGuiTableFlags_Hideable | ImGuiTableFlags_Reorderable)) | ImGuiTableFlags_NoSavedSettings;
  if (compact) flags &= ~(ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX);
  if (!ImGui::BeginTable("##events", kEventColumns + 1, flags, ImVec2(0.f, height))) return;
  const auto slot = [](int c) { return c == kEvTrack ? kEvSource : c == kEvSource ? kEvTrack : c; };
  ImGui::TableSetupScrollFreeze(0, 1);
  for (int c = 0; c <= kEventColumns; ++c) {
    const int field = slot(c);
    const std::string head = event_column_head(field, filter_.event);
    ImGuiTableColumnFlags f = compact && field == kEvEvent ? ImGuiTableColumnFlags_WidthStretch : ImGuiTableColumnFlags_WidthFixed;
    if (!(columns_ & (1u << field)) || (field == kEvTarget && !vm.truth_shown)) f |= ImGuiTableColumnFlags_Disabled;
    const float width = compact && field == kEvEvent ? 1.f : initial_width(field, head);
    ImGui::TableSetupColumn(head.c_str(), f, width);
  }
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (int c = 0; c <= kEventColumns; ++c) {
    if (!ImGui::TableSetColumnIndex(slot(c))) continue;
    ImGui::TableHeader(ImGui::TableGetColumnName(slot(c)));
    const auto heading = event_column_head(c, filter_.event);
    ImGui::SetItemTooltip("%s", c == kEvTime ? "Simulation time in seconds." : c == kEvTarget ? "Target identified by this event, when recorded." :
                          c == kEvSource ? "Part of the simulator that reported the event." : heading.c_str());
  }
  const bool at_bottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;  // console: follow the newest rows
  const std::optional<std::size_t> scroll = std::exchange(scroll_to_, std::nullopt);
  const auto present = vm.source == ViewSource::REPLAY ? index_.first_at_or_after(store, vm.t_disp_us) : index_.size();
  ImGuiListClipper clipper;  // 13.5.2: only the visible rows are formatted
  clipper.Begin(static_cast<int>(index_.size()));
  if (scroll) clipper.IncludeItemByIndex(static_cast<int>(*scroll));
  while (clipper.Step()) {
    for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
      const EventIndex::Entry& e = index_.entry(static_cast<std::size_t>(k));
      ImGui::TableNextRow();
      const std::optional<std::size_t> at = find_row(store, e.seq);
      if (!at) continue;  // dropped since the last refresh
      const Cell* row = store.row(*at);
      const EventRowView rv = index_.view_of(static_cast<std::size_t>(k));
      ImGui::PushID(static_cast<int>(e.seq & 0x7FFFFFFFu));
      const bool selected = investigation ? investigation->selected &&
          investigation->selected->record_row == std::optional(std::pair{Ring::EVENT,e.seq}) : chosen_seq_ == e.seq;
      const bool future = vm.source == ViewSource::REPLAY && !cell_empty(row[kEvTime]) &&
                          cell_as_int(row[kEvTime]) > vm.t_disp_us;
      if (future) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      if (selected) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, ImGui::GetColorU32(ImGuiCol_Header));
      for (int c = 0; c <= kEventColumns; ++c) {
        if (!ImGui::TableSetColumnIndex(slot(c))) continue;
        const auto raw = c == kEventColumns ? std::to_string(e.seq) : event_cell_text(row, c, rv, strings);
        std::string value = raw;
        if (c == kEvEvent) value = event_title(row, rv, vm, *at, separation_partner, ctx.str);
        else if (c == kEvTarget && !rv.blanked(c) && !cell_empty(row[c])) value = target_label(vm.rs, cell_as_int(row[c]));
        else if (c == kEvSource || c == kEvReason || c == kEvCode || (c == kEvTag && variant_text(raw).recognized))
          value = event_display_name(raw);
        const bool target_missing = c == kEvTarget && !rv.blanked(c) && cell_empty(row[c]) && !cell_empty(row[kEvTrack]);
        if (target_missing) value = "Unavailable";
        else if (value.empty()) value = "—";
        ImGui::PushID(c);
        const auto fitted = c == kEvEvent ? display::fit_text(value, ImGui::GetContentRegionAvail().x,
            [](std::string_view s) { return ImGui::CalcTextSize(s.data(), s.data() + s.size()).x; }) :
            display::FittedText{value, false};
        if (ImGui::Selectable((fitted.text + "###cell").c_str(), selected && chosen_col_ == c))
          select_event(ctx, static_cast<std::size_t>(k), c);
        if (ImGui::IsItemVisible() && (c == kEvTime || c == kEvEvent || c == kEvTrack || c == kEvTarget)) {
          visible_widths_[c] = std::max(visible_widths_[c], ImGui::CalcTextSize(value.c_str()).x);
        }
        if (c == kEvEvent && string_at(row, kEvCode, strings) == "W-MINSEP")
          ImGui::SetItemTooltip("%s\nInput warning: these targets start closer than the minimum separation.", value.c_str());
        else if (fitted.truncated) ImGui::SetItemTooltip("%s", value.c_str());
        else if (target_missing) ImGui::SetItemTooltip("This event does not record the target.");
        else if (c == kEvEvent && value == "Initial cue")
          ImGui::SetItemTooltip("Cue: a report of a new target's position lets the radar begin tracking it.");
        else if (c == kEvEvent && variant_text(string_at(row, c, strings)).recognized)
          ImGui::SetItemTooltip("%s", variant_text(string_at(row, c, strings)).tooltip);
        else ImGui::SetItemTooltip("%s", value.c_str());
        ImGui::PopID();
      }
      if (vm.truth_shown && truth_row(row, strings)) ctx.truth_drawn = true;
      if (static_cast<std::size_t>(k) == present) {
        const auto top = ImGui::GetItemRectMin();
        const auto left = ImGui::GetWindowPos().x;
        ImGui::GetWindowDrawList()->AddLine({left, top.y}, {left + ImGui::GetWindowWidth(), top.y},
                                            ImGui::GetColorU32(ImGuiCol_TabSelectedOverline), 2 * ctx.scale);
      }
      if (future) ImGui::PopStyleColor();
      ImGui::PopID();
      if (scroll && *scroll == static_cast<std::size_t>(k)) {
        const float row_height = ui::row_height();
        const int visible = std::max(1, static_cast<int>((height - 2.0f) / row_height) - 1);
        ImGui::SetScrollY(static_cast<float>(std::max(0, k - visible / 2)) * row_height);
      }
    }
  }
  if (vm.source != ViewSource::REPLAY && !scroll && at_bottom && (!investigation || !investigation->selected || investigation->selected->title != "Event details")) ImGui::SetScrollHereY(1.0f);
  ImGui::EndTable();
}

void EventsPanel::draw_footer(PanelContext& ctx) {
  const ViewModel& vm = ctx.vm;
  const Strings& s = ctx.str;
  std::string line = s.fmt(filter_.empty() ? "panel.events.info.count" : "panel.events.info.count_filtered",
                           {{"shown", grouped_integer(index_.size())}});
  if (index_.size() == 1) line = filter_.empty() ? "1 event" : "1 event (filtered)";
  const RecordStore& store = (*vm.stores)[Ring::EVENT];
  if (store.missed() > 0 || store.dropped() > 0) {  // 13.3b.6 / REQ-GUI-027
    const std::optional<std::int64_t> t0 = store.first_time();
    line += "  ·  ";
    line += s.fmt("panel.events.info.kept", {{"missed", std::to_string(store.missed())}, {"t", t0 ? display::txt_s(*t0) : "-"}});
  }
  if (goto_error_.empty()) {
    ui::same_line_if_fits(line.c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", line.c_str());
    ImGui::SetItemTooltip("Events matching the current viewpoint and filters.");
  } else {
    ui::status_slot(goto_error_);
    ImGui::SetItemTooltip("%s", goto_error_.c_str());
  }
}

bool EventsPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  const ViewModel& vm = ctx.vm;
  switch (k) {
    case PanelShortcut::COPY: {
      if (can_edit_scenario(vm.state)) {
        const std::optional<std::string> t = validation_.copy_text(validation_messages(vm));
        if (!t) return false;
        ctx.actions.copy_text(*t);
        return true;
      }
      if (!vm.stores || chosen_col_ < 0 || !(columns_ & (1u << chosen_col_)) ||
          (investigation && (!investigation->selected || investigation->selected->record_row != std::optional(std::pair{Ring::EVENT,chosen_seq_})))) return false;
      const std::uint64_t seq = chosen_seq_;
      const int col = chosen_col_;
      const std::optional<std::size_t> pos = seq != 0 ? index_.position_of(seq) : std::nullopt;
      const RecordStore& store = (*vm.stores)[Ring::EVENT];
      const std::optional<std::size_t> at = pos ? find_row(store, seq) : std::nullopt;
      if (!at) return false;
      const Cell* row = store.row(*at);
      const EventRowView rv = index_.view_of(*pos);
      // A cell copies its events.csv text; the row (no column) copies every cell of the row, blanked ones empty.
      std::string text;
      if (col == kEventColumns) text = std::to_string(seq);
      else if (col >= 0) {
        const display::CellText t = event_cell_copy(row, col, rv, vm.stores->strings);
        if (!t.copyable) return false;
        text = t.text;
      } else {
        for (int c = 0; c < kEventColumns; ++c) {
          const display::CellText t = event_cell_copy(row, c, rv, vm.stores->strings);
          if (!t.copyable) return false;
          if (c > 0) text += ',';
          text += t.text;
        }
      }
      ctx.actions.copy_text(std::move(text));
      return true;
    }
    case PanelShortcut::FILTER:
      if (can_edit_scenario(vm.state)) {
        validation_.focus_filter();
      } else {
        focus_filter_ = true;
      }
      return true;
    case PanelShortcut::FOLLOW:
    case PanelShortcut::FIT:
      return false;
  }
  return false;
}

}  // namespace sim::gui::tables

namespace sim::gui::panels {

std::unique_ptr<Panel> make_events_panel() { return std::make_unique<tables::EventsPanel>(); }

}  // namespace sim::gui::panels
