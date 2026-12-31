// SPDX-License-Identifier: MIT
#include "gui/panels/tables/tracks_panel.hpp"
#include "gui/panels/runctl/disclosure_button.hpp"

#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "gui/display/display_labels.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/model/truth_filter.hpp"
#include "gui/panels/tables/table_draw.hpp"
#include "gui/panels/tables/track_status.hpp"

namespace sim::gui::tables {

namespace {

constexpr ImGuiTableFlags kTableFlags =
    ImGuiTableFlags_Sortable | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
    ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable |
    ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_SizingFixedFit;

constexpr auto order = [] {
  std::array<TrackCol, kTrackColCount> cols{TrackCol::ID, TrackCol::SLACK, TrackCol::STATUS, TrackCol::RANGE};
  std::size_t next = 4;
  for (std::size_t i = 0; i < kTrackColCount; ++i) {
    const auto c = static_cast<TrackCol>(i);
    if (c != TrackCol::ID && c != TrackCol::SLACK && c != TrackCol::STATUS && c != TrackCol::RANGE && c != TrackCol::NEXT_DEADLINE)
      cols[next++] = c;
  }
  cols[next] = TrackCol::NEXT_DEADLINE;
  return cols;
}();

std::string with_id(const char* text, const char* id) { return std::string(text) + "###" + id; }

std::string ended_reason(const TrackTableRow& row) {
  return track_end_reason(row.end_reason.empty() ? row.status : row.end_reason);
}

// tracks.csv of a stopped run has no rows (CH12 12.1.2), so the table can list only the ended tracks, by their events.
bool tracks_unrecorded(const ViewModel& vm) {
  return vm.source == ViewSource::REPLAY && vm.head && vm.head->stop && vm.track_finals.empty();
}

}  // namespace

const TrackTableRow* TracksPanel::find(const CellKey& k) const noexcept {
  for (const TrackTableRow& r : model_.rows()) {
    if (r.id == k.id && r.ended == k.ended) return &r;
  }
  return nullptr;
}

void TracksPanel::refresh_track(PanelContext& ctx, RunInspection& state) {
  const auto& vm = ctx.vm;
  if (state.selected && state.selected->title != "Track details") return;
  const TrackId id = state.selected ? state.selected->track :
      vm.selection && !vm.selection->tracks.empty() ? vm.selection->tracks.front() : 0;
  if (!id) return;
  model_.refresh(vm, false);
  const auto rows = model_.rows();
  const auto it = std::find_if(rows.begin(), rows.end(), [id](const auto& row) { return row.id == id; });
  if (it == rows.end()) {
    // An ended row can leave the retained snapshot. Its last measured fields still
    // belong to their original instant. Seeking before a track exists must not show them.
    if (state.selected && state.selected->outcome == "Ended" && state.selected->inspected <= vm.t_disp_us) return;
    InspectedRecord absent;
    absent.title = "Track details";
    absent.track = id;
    absent.slot = state.selected ? state.selected->slot : 2;
    absent.inspected = vm.t_disp_us;
    absent.restamped_wall_us = vm.wall_us;
    absent.outcome = "No track measurements at this time.";
    state.selected = std::move(absent);
    state.pinned_is_current = false;
    if (!state.copied_from_pin) state.detail_copy.reset();
    return;
  }
  const auto& row = *it;
  InspectedRecord record;
  record.title = "Track details";
  record.track = id;
  if (row.ended) record.outcome = "Ended";
  record.slot = state.selected ? state.selected->slot : 2;
  record.inspected = vm.t_disp_us;
  record.restamped_wall_us = vm.wall_us;
  if (vm.truth_shown) record.aircraft = row.target_id;
  const StringTable empty;
  const auto& strings = vm.stores ? vm.stores->strings : empty;
  for (const auto& column : track_columns()) {
    if (column.col == TrackCol::ID || (column.analyst && !vm.truth_shown)) continue;
    const auto exact = track_cell_copy(row, column.col, strings);
    std::string value = track_cell_text(row, column.col);
    if (column.col == TrackCol::RANGE && !row.rbe && !row.ended) value = "Pending";
    if (column.col == TrackCol::TARGET && row.target_id) value = target_label(vm.rs, *row.target_id);
    if (column.col == TrackCol::STATUS) value = ctx.str.tr(track_status_key(row.glyph));
    std::string copy_unit(column.unit);
    switch (column.col) {
      case TrackCol::RANGE: copy_unit = "m"; break;
      case TrackCol::BEARING: case TrackCol::ELEVATION: copy_unit = "rad"; break;
      case TrackCol::LAST_LOOK: case TrackCol::NEXT_DEADLINE: case TrackCol::SLACK:
      case TrackCol::REL_DEADLINE: copy_unit = "µs"; break;
      default: break;
    }
    record.fields.push_back({ctx.str.tr(column.label_key), value, std::string(column.unit), exact.text,
                             column.analyst, false, {}, std::move(copy_unit)});
  }
  if (row.ended && !row.status.empty())
    record.fields.push_back({"End reason", ended_reason(row), {}, row.end_reason.empty() ? row.status : row.end_reason});
  const auto track = std::find_if(vm.tracks.begin(), vm.tracks.end(), [id](const auto& t) { return t.id == id; });
  if (track != vm.tracks.end()) {
    constexpr std::array axes{"East position", "North position", "Up position"};
    for (std::size_t i = 0; i < axes.size(); ++i) {
      const double x = track->x_upd[i];
      if (std::isfinite(x)) record.fields.push_back({axes[i], display::shortest_text(x), "m"});
    }
  }
  if (vm.stores) {
    const auto* observation = model_.last_observation((*vm.stores)[Ring::LOOK], id, vm.t_disp_us);
    if (observation) {
      record.observation_fields_begin = record.fields.size();
      const auto columns = display::ring_columns(Ring::LOOK);
      for (std::size_t i = 0; i < columns.size(); ++i) {
        const auto& column = columns[i];
        const bool analyst = truth_column(Ring::LOOK, static_cast<int>(i));
        if ((analyst && !vm.truth_shown) || column.name == "track_id" || column.name == "run") continue;
        // The track table already supplies these quantities from this observation.
        if (column.name == "rel_deadline_us" || column.name == "p_exist" || column.name == "pd_hat_used" ||
            column.name == "next_deadline_us" || column.name == "cons_miss" || column.name == "nis") continue;
        if (track != vm.tracks.end() && (column.name == "x_e_m" || column.name == "x_n_m" || column.name == "x_u_m")) continue;
        const auto exact = display::cell_exact_text(observation[i], column.format, strings);
        if (exact.copyable && !exact.text.empty())
          record.fields.push_back({std::string(column.name), exact.text, std::string(column.unit), exact.text, analyst});
      }
    }
  }
  if (state.pinned && (record.inspected != state.pinned->inspected || record.track != state.pinned->track))
    state.pinned_is_current = false;
  if (state.detail_copy && !state.copied_from_pin) {
    const auto field = std::find_if(record.fields.begin(), record.fields.end(),
        [&](const InspectionField& f) { return f.name == state.selected_field; });
    if (field != record.fields.end() && !field->value.empty()) state.detail_copy = field->exact.value_or(field->value);
    else state.detail_copy.reset();
  }
  state.selected = std::move(record);
}

void TracksPanel::draw(PanelContext& ctx) {
  const ViewModel& vm = ctx.vm;
  if (vm.rs == nullptr) {
    if (vm.state != GuiState::STARTING) ImGui::TextDisabled("%s", ctx.str.tr("panel.tracks.info.no_run"));
    return;
  }
  // An analyst column cannot stay the sort key in the operator view (13.3.2): the order would show truth.
  if (!vm.truth_shown && track_column(model_.sort_column()).analyst) model_.set_sort(TrackCol::ID, false);
  model_.refresh(vm, false);
  draw_filters(ctx);
  if (model_.filter() != filter_) scroll_to_selection_ = true;
  model_.set_filter(filter_);
  const bool history_limited = vm.stores && ((*vm.stores)[Ring::LOOK].missed() || (*vm.stores)[Ring::LOOK].dropped());
  const bool two_lines = queue_at_end(vm) || tracks_unrecorded(vm);
  const float footer = (two_lines ? ImGui::GetFrameHeightWithSpacing() + ImGui::GetTextLineHeightWithSpacing() : ImGui::GetTextLineHeightWithSpacing()) + ImGui::GetTextLineHeightWithSpacing() *
      (static_cast<int>(history_limited) + static_cast<int>(filter_ != TrackFilter{}));
  const auto padding = ImGui::GetStyle().CellPadding;
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {padding.x, std::max(0.f, padding.y - ctx.scale)});
  draw_table(ctx, footer);
  ImGui::PopStyleVar();
  draw_footer(ctx);
  // 13.3.2: the analyst columns are truth elements; the shell draws the TRUTH badge.
  if (vm.truth_shown && !model_.visible().empty()) for (const auto& c : track_columns())
    if (c.analyst && (columns_ & (1u << static_cast<unsigned>(c.col)))) ctx.truth_drawn = true;
}

void TracksPanel::draw_filters(PanelContext& ctx) {
  const Strings& s = ctx.str;
  const float w = 9.0f * ImGui::GetFontSize();
  if (disclosure_button("Columns###Columns")) ImGui::OpenPopup("track_columns");
  ImGui::SetItemTooltip("Choose the recorded quantities shown for each track.");
  if (ImGui::BeginPopup("track_columns")) {
    for (const auto col : order) {
      const auto& c = track_column(col);
      if (c.col == TrackCol::ID || (c.analyst && !ctx.vm.truth_shown)) continue;
      const auto bit = 1u << static_cast<unsigned>(c.col);
      if (ImGui::MenuItem(s.tr(c.label_key), nullptr, (columns_ & bit) != 0)) columns_ ^= bit;
      ImGui::SetItemTooltip("%s", s.tr(std::string(c.label_key) + "_tip"));
    }
    ImGui::EndPopup();
  }
  ui::same_line_if_fits("Filters (7) ▾");
  const int active = !filter_.cls.empty() + (filter_.status != StatusFilter::ALL) + filter_.late_only;
  const auto filters = (active ? "Filters (" + std::to_string(active) + ")" : std::string("Filters")) + "###Filters";
  if (disclosure_button(filters.c_str()) || focus_filter_) ImGui::OpenPopup("track_filters");
  ImGui::SetItemTooltip("Restrict the tracks shown by class, status or late jobs.");
  if (ImGui::IsPopupOpen("track_filters"))
    ImGui::SetNextWindowPos({ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y}, ImGuiCond_Appearing);
  if (!ImGui::BeginPopup("track_filters")) return;
  const float control_x = ImGui::GetCursorPosX() + ImGui::CalcTextSize(s.tr("panel.tracks.filter.class")).x + ImGui::GetStyle().ItemSpacing.x;
  const char* class_label = s.tr("panel.tracks.filter.class");
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(class_label);
  ImGui::SameLine(control_x);
  if (focus_filter_) {  // Ctrl+F (13.3.6)
    ImGui::SetKeyboardFocusHere();
    focus_filter_ = false;
  }
  choice_combo("##class", filter_.cls, model_.class_names(), s.tr("panel.tracks.filter.all"), w);
  ImGui::SetItemTooltip("%s", s.tr("panel.tracks.filter.class_tip"));
  const char* status_label = s.tr("panel.tracks.filter.status");
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(status_label);
  ImGui::SameLine(control_x);
  // Status tokens are not translated (13.5.3); "all" and "ended" are words.
  const std::array<const char*, 6> labels{s.tr("panel.tracks.filter.all"), s.tr(kTrackStatusKeys[0]), s.tr(kTrackStatusKeys[1]),
                                          s.tr(kTrackStatusKeys[2]), s.tr(kTrackStatusKeys[3]), s.tr(kTrackStatusKeys[4])};
  int status = static_cast<int>(filter_.status);
  if (index_combo("##status", status, labels, w)) filter_.status = static_cast<StatusFilter>(status);
  ImGui::SetItemTooltip("%s", s.tr("panel.tracks.filter.status_tip"));
  const std::string late = with_id(s.tr("panel.tracks.filter.late"), "late");
  sim::gui::ui::checkbox(late.c_str(), &filter_.late_only);
  ImGui::SetItemTooltip("%s", s.tr("panel.tracks.filter.late_tip"));
  ImGui::BeginDisabled(!active);
  if (ui::ordinary_action("Clear filters")) filter_ = {};
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", active ? "Show tracks of every class and status." : "All tracks are already shown.");
  ImGui::EndPopup();
}

void TracksPanel::draw_table(PanelContext& ctx, float footer) {
  const ViewModel& vm = ctx.vm;
  const bool roomy = ImGui::GetContentRegionAvail().x > ImGui::GetFontSize() * 36;
  const auto room = ImGui::GetContentRegionAvail().x;
  const auto& style = ImGui::GetStyle();
  const float sort_mark = ImGui::GetFontSize() + style.ItemInnerSpacing.x;
  float default_width = style.ScrollbarSize + sort_mark;
  for (auto col : {TrackCol::ID, TrackCol::SLACK, TrackCol::STATUS, TrackCol::RANGE, TrackCol::NEXT_DEADLINE}) {
    const auto& def = track_column(col);
    std::string head = ctx.str.tr(def.label_key);
    if (!def.unit.empty()) head += " (" + std::string(def.unit) + ")";
    default_width += std::max(ImGui::CalcTextSize(head.c_str()).x,
                             col == TrackCol::STATUS ? ImGui::CalcTextSize("Confirmed").x : 0.f) +
                     2 * style.CellPadding.x + 1.f;
  }
  const bool wrap_units = default_width > room;
  std::array<std::string, kTrackColCount> headers;
  std::array<float, kTrackColCount> widths{};
  float natural_width = style.ScrollbarSize;
  auto column_visible = [&](TrackCol col) {
    return (columns_ & (1u << static_cast<unsigned>(col))) && (vm.truth_shown || !track_column(col).analyst);
  };
  for (auto col : order) {
    const auto& c = track_column(col);
    auto& head = headers[static_cast<unsigned>(col)];
    head = ctx.str.tr(c.label_key);
    if (!c.unit.empty()) head += std::string(wrap_units ? "\n(" : " (") + std::string(c.unit) + ")";
    const char* sample = c.col == TrackCol::ID ? "999" : c.col == TrackCol::STATUS ? "Confirmed" :
        c.col == TrackCol::NEXT_DEADLINE ? "180.000" : c.col == TrackCol::SLACK ? "99.999" : c.col == TrackCol::CLASS ? "Aircraft" : "999.999";
    if (roomy && c.col == TrackCol::STATUS) {
      for (const auto key : kTrackStatusKeys) {
        const char* name = ctx.str.tr(key);
        if (ImGui::CalcTextSize(name).x > ImGui::CalcTextSize(sample).x) sample = name;
      }
    }
    const float width = std::max(ImGui::CalcTextSize(head.c_str()).x, ImGui::CalcTextSize(sample).x) +
                        (model_.sort_column() == col ? sort_mark : 0.f);
    widths[static_cast<unsigned>(col)] = width;
    if (column_visible(col)) natural_width += width + 2 * style.CellPadding.x + 1.f;
  }
  const bool stretch = natural_width <= room;
  const auto flags = stretch ? (kTableFlags & ~(ImGuiTableFlags_ScrollX | ImGuiTableFlags_SizingMask_)) |
                               ImGuiTableFlags_SizingStretchProp : kTableFlags;
  // Fixed and stretch widths are independent. Restore each when its layout returns.
  const char* table_id = stretch ? "##tracks_stretch" : "##tracks";
  const float scroll = stretch ? 0.f : ui::table_scrollbar_height(table_id);
  const float height = ui::table_height(static_cast<int>(model_.visible().size()), 2, footer + scroll) + scroll;
  if (!ImGui::BeginTable(table_id, static_cast<int>(kTrackColCount), flags, ImVec2(0.f, height))) return;
  ImGui::TableSetupScrollFreeze(2, 1);
  for (auto col : order) {
    const auto i = static_cast<unsigned>(col);
    ImGuiTableColumnFlags column_flags = stretch ? ImGuiTableColumnFlags_WidthStretch : ImGuiTableColumnFlags_WidthFixed;
    if (col == TrackCol::ID) column_flags |= ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_NoHide;
    if (!column_visible(col)) column_flags |= ImGuiTableColumnFlags_Disabled;
    ImGui::TableSetupColumn(headers[i].c_str(), column_flags, widths[i], static_cast<ImGuiID>(col));
  }
  if (last_stretch_ && *last_stretch_ != stretch) {
    const auto sorted = std::find(order.begin(), order.end(), model_.sort_column());
    ImGui::TableSetColumnSortDirection(static_cast<int>(sorted - order.begin()),
        model_.sort_descending() ? ImGuiSortDirection_Descending : ImGuiSortDirection_Ascending, false);
  }
  last_stretch_ = stretch;
  if (ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs(); ss != nullptr && ss->SpecsDirty) {
    if (ss->SpecsCount > 0) {
      const ImGuiTableColumnSortSpecs& sp = ss->Specs[0];
      model_.set_sort(static_cast<TrackCol>(sp.ColumnUserID), sp.SortDirection == ImGuiSortDirection_Descending);
      scroll_to_selection_ = true;
    }
    ss->SpecsDirty = false;
  }
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (std::size_t idx = 0; idx < order.size(); ++idx) {
    const auto& column = track_column(order[idx]);
    const int c = static_cast<int>(idx);
    if (!ImGui::TableSetColumnIndex(c)) continue;
    ImGui::TableHeader(ImGui::TableGetColumnName(c));
    ImGui::SetItemTooltip("%s", ctx.str.tr(std::string(column.label_key) + "_tip"));
  }

  const std::span<const std::size_t> vis = model_.visible();
  std::optional<std::size_t> scroll_row;
  const TrackId subject = investigation && investigation->selected ? investigation->selected->track :
      vm.selection && !vm.selection->tracks.empty() ? vm.selection->tracks.front() : 0;
  const auto position = subject ? model_.visible_position(subject) : std::nullopt;
  if (scroll_to_selection_ || subject != last_revealed_) scroll_row = position;
  last_revealed_ = position ? subject : 0;
  scroll_to_selection_ = false;
  ImGuiListClipper clipper;  // 13.5.2: only the visible rows are formatted
  clipper.Begin(static_cast<int>(vis.size()));
  if (scroll_row) clipper.IncludeItemByIndex(static_cast<int>(*scroll_row));
  while (clipper.Step()) {
    for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
      const TrackTableRow& r = model_.rows()[vis[static_cast<std::size_t>(k)]];
      ImGui::TableNextRow();
      ImGui::PushID(static_cast<int>(r.id * 2u + (r.ended ? 1u : 0u)));
      if (r.ended) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));  // grey row
      const bool selected = (vm.selection && vm.selection->has_track(r.id)) ||
          (investigation && investigation->selected && investigation->selected->track == r.id);
      if (selected) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, ImGui::GetColorU32(ImGuiCol_Header));
      std::optional<TrackCol> activated;
      for (std::size_t c = 0; c < kTrackColCount; ++c) {
        if (!ImGui::TableSetColumnIndex(static_cast<int>(c))) continue;
        const auto col = order[c];
        const bool status = col == TrackCol::STATUS && !r.ended;
        const bool missing_cost = col == TrackCol::SLACK && r.next_deadline_us && !r.slack_us;
        std::string text = track_cell_text(r, col);
        if (col == TrackCol::TARGET && r.target_id) text = target_label(vm.rs, *r.target_id);
        if (status) text = ctx.str.tr(track_status_key(r.glyph));
        if (col == TrackCol::STATUS && r.ended) text = "Ended";
        if (col == TrackCol::RANGE && !r.rbe && !r.ended) text = "Pending";
        if (text.empty()) text = "—";
        if (missing_cost) text = "Unavailable";
        ImGui::PushID(static_cast<int>(c));
        const bool chosen = chosen_.valid && chosen_.id == r.id && chosen_.ended == r.ended && chosen_.col == col &&
            (!investigation || selected);
        if (ImGui::Selectable((text + "###cell").c_str(), chosen)) activated = col;
        if (col == TrackCol::RANGE && text == "Pending") ImGui::SetItemTooltip("No range estimate yet; the track appears on the map once it has one.");
        else if (missing_cost) ImGui::SetItemTooltip("The remaining execution time of this job is unavailable.");
        else if (col == TrackCol::STATUS && r.ended) ImGui::SetItemTooltip("%s", ended_reason(r).c_str());
        else if (text == "—") ImGui::SetItemTooltip("No recorded value.");
        else if (status) ImGui::SetItemTooltip("%s", ctx.str.tr(std::string(track_status_key(r.glyph)) + "_tip"));
        else ImGui::SetItemTooltip("%s", text.c_str());
        ImGui::PopID();
      }
      if (activated) {
        const auto col = *activated;
        if (ctx.navigation) ctx.navigation->remember_location();
        chosen_ = CellKey{r.id, r.ended, col, true};
        if (investigation) {
          InspectedRecord record;
          record.title = "Track details";
          record.track = r.id;
          record.slot = run_slot;
          investigation->select(std::move(record));
          refresh_track(ctx, *investigation);
          if (r.ended) ctx.actions.set_selection({}, {});
        }
        if (!r.ended) {  // 13.2.0: the row joins the cross-screen selection (Ctrl adds or removes it)
          std::vector<TrackId> tracks;
          if (ImGui::GetIO().KeyCtrl && vm.selection != nullptr) {
            tracks = vm.selection->tracks;
            const auto it = std::find(tracks.begin(), tracks.end(), r.id);
            if (it != tracks.end()) {
              tracks.erase(it);
            } else {
              tracks.push_back(r.id);
            }
          } else {
            tracks.push_back(r.id);
          }
          if (investigation && std::find(tracks.begin(), tracks.end(), r.id) == tracks.end()) investigation->clear_selection();
          if (ctx.navigation) ctx.navigation->select(ctx.navigation->source(), {std::move(tracks), {}});
          else ctx.actions.set_selection(std::move(tracks), {});
        }
      }
      if (r.ended) ImGui::PopStyleColor();
      ImGui::PopID();
      if (scroll_row && *scroll_row == static_cast<std::size_t>(k)) {
        const float row = ui::row_height();
        const int visible = std::max(1, static_cast<int>((height - 2.0f) / row) - 1);
        ImGui::SetScrollY(static_cast<float>(std::max(0, k - visible / 2)) * row);
      }
    }
  }
  ImGui::EndTable();
}

void TracksPanel::draw_footer(PanelContext& ctx) {
  const Strings& s = ctx.str;
  std::string counts = s.fmt("panel.tracks.info.count", {{"live", grouped_integer(model_.live_count())},
                                                         {"ended", grouped_integer(model_.ended_count())},
                                                         {"shown", grouped_integer(model_.visible().size())}});
  const auto& vm = ctx.vm;
  if (const auto t = last_update(vm)) counts += " at " + last_update_text(*t, s);
  std::int64_t total = 0;
  if (vm.source == ViewSource::REPLAY && queue_at_end(vm))
    total = static_cast<std::int64_t>(vm.track_finals.size());
  else if ((vm.state == GuiState::FINALIZING || vm.state == GuiState::FINISHED || vm.state == GuiState::ABORTED) &&
           vm.counters && vm.stores) {
    for (const auto& count : vm.counters->counts)
      if (vm.stores->strings.text(count.name) == "N_TRACKS") { total = count.value; break; }
  }
  const auto expired = total - static_cast<std::int64_t>(model_.rows().size());
  if (tracks_unrecorded(vm)) {
    const auto stopped = s.fmt("panel.tracks.info.count_stopped", {{"ended", grouped_integer(model_.ended_count())},
                                                                   {"shown", grouped_integer(model_.visible().size())}});
    ImGui::TextWrapped("%s", stopped.c_str());
  } else if (expired > 0 || (vm.source == ViewSource::REPLAY && queue_at_end(vm))) {
    const auto fade = vm.gui ? vm.gui->track_ended_fade_us : GuiParams{}.track_ended_fade_us;
    const auto note = "Ended tracks stay listed for " + duration_readout(fade);
    const char* link = "Results > Recorded tracks";
    const auto full = counts + " · " + note;
    const float space = ImGui::CalcTextSize(" ").x;
    const float width = ImGui::GetContentRegionAvail().x;
    if (!open_recorded_tracks) {
      ImGui::TextWrapped("%s", full.c_str());
    } else if (ImGui::CalcTextSize((full + " · " + link).c_str()).x <= width) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted((full + " ·").c_str());
    } else if (ImGui::CalcTextSize((note + " · " + link).c_str()).x <= width) {
      ImGui::TextWrapped("%s", counts.c_str());
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted((note + " ·").c_str());
    } else {
      ImGui::TextWrapped("%s", full.c_str());
    }
    ImGui::SetItemTooltip("%s", full.c_str());
    if (open_recorded_tracks) {
      if (ImGui::GetItemRectMax().x + space + ImGui::CalcTextSize(link).x <=
          ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) ImGui::SameLine(0, space);
      if (ui::link(link)) open_recorded_tracks();
      ImGui::SetItemTooltip("Open all %s recorded tracks for this run.", grouped_integer(total).c_str());
    }
  } else {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", counts.c_str());
    ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s", s.tr("panel.tracks.info.count_tip"));
  }
  const TrackId subject = investigation && investigation->selected ? investigation->selected->track :
      ctx.vm.selection && !ctx.vm.selection->tracks.empty() ? ctx.vm.selection->tracks.front() : 0;
  if (subject && !last_revealed_ && !(filter_ == TrackFilter{})) {
    for (const auto& row : model_.rows()) if (row.id == subject) {
      const char* reason = !filter_.cls.empty() && row.cls != filter_.cls ? "Track class" :
          filter_.late_only && !row.late ? "Has a late job" : "Status";
      ImGui::TextWrapped("Track %u hidden by filter: %s", static_cast<unsigned>(row.id), reason);
      ui::same_line_if_fits("Clear filters");
      if (ui::link("Clear filters")) filter_ = {};
      break;
    }
  }
  if (ctx.vm.stores == nullptr) return;
  // 13.3b.6 / REQ-GUI-027: the look-based columns come from the LOOK store; say when it lost or dropped rows.
  const RecordStore& looks = (*ctx.vm.stores)[Ring::LOOK];
  if (looks.missed() == 0 && looks.dropped() == 0) return;
  const std::optional<std::int64_t> t0 = looks.first_time();
  const std::string kept = s.fmt("panel.tracks.info.looks_kept",
                                 {{"missed", std::to_string(looks.missed())}, {"t", t0 ? display::txt_s(*t0) : "-"}});
  ui::same_line_if_fits(kept.c_str());
  ImGui::PushTextWrapPos(0.0f);
  ImGui::TextDisabled("%s", kept.c_str());
  ImGui::PopTextWrapPos();
  ImGui::SetItemTooltip("%s", s.tr("panel.tracks.info.looks_kept_tip"));
}

bool TracksPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  switch (k) {
    case PanelShortcut::COPY: {
      const CellKey& key = chosen_;
      if (investigation && (!investigation->selected || investigation->selected->title != "Track details" ||
          investigation->selected->track != key.id || investigation->selected->slot != run_slot)) return false;
      if (!key.valid || !model_.visible_position(key.id) || !(columns_ & (1u << static_cast<unsigned>(key.col))) || (track_column(key.col).analyst && !ctx.vm.truth_shown)) return false;
      const TrackTableRow* r = find(key);
      if (r == nullptr) return false;
      const StringTable none;
      const display::CellText t = track_cell_copy(*r, key.col, ctx.vm.stores != nullptr ? ctx.vm.stores->strings : none);
      if (!t.copyable) return false;
      ctx.actions.copy_text(t.text);
      return true;
    }
    case PanelShortcut::FILTER:
      focus_filter_ = true;
      return true;
    case PanelShortcut::FOLLOW:
      scroll_to_selection_ = true;
      return true;
    case PanelShortcut::FIT:
      return false;
  }
  return false;
}

}  // namespace sim::gui::tables

namespace sim::gui::panels {

std::unique_ptr<Panel> make_tracks_panel() { return std::make_unique<tables::TracksPanel>(); }

}  // namespace sim::gui::panels
