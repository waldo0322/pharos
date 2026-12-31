// SPDX-License-Identifier: MIT
// Implemented in the compare panel translation unit.
#include <set>
#include "gui/panels/gantt/marker_legend.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/panels/compare/linked_observations.hpp"

namespace sim::gui::compare {
namespace {
namespace gt = gantt;
namespace gv = geoview;
namespace tt = tables;
constexpr std::array row_modes{"Job kind", "Shared antenna", "Selected track"};
constexpr std::array view_modes{"Beam timeline", "Plan view (PPI)", "Tracks"};
constexpr std::array statuses{"All", "Acquiring", "Confirming", "Confirmed", "Predicting (no detection)", "Ended"};
const char* side_name(Side side) { return side == Side::A ? "Baseline A" : "Candidate B"; }

void field_help(const char* text) {
  const bool focused = ImGui::IsItemFocused() && GImGui->NavCursorVisible && GImGui->NavInputSource == ImGuiInputSource_Keyboard;
  if (!text || !*text || (!focused && !ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))) return;
  const auto* vp = ImGui::GetWindowViewport();
  const float wrap = std::min(ImGui::GetFontSize() * (focused ? 22.f : 28.f), vp->WorkSize.x * .6f);
  if (focused) {
    const auto item = ImGui::GetItemRectMin();
    const auto size = ImGui::CalcTextSize(text, nullptr, false, wrap);
    const auto pad = ImGui::GetStyle().WindowPadding;
    const float width = std::min(ImGui::CalcTextSize(text).x, wrap) + 2 * pad.x + 2.f;
    ImGui::SetNextWindowSize({width, size.y + 2 * pad.y + 2.f});
    ImGui::SetNextWindowPos({std::clamp(item.x, vp->WorkPos.x, vp->WorkPos.x + vp->WorkSize.x - width),
                             std::min(ImGui::GetItemRectMax().y + ImGui::GetStyle().ItemSpacing.y,
                                      vp->WorkPos.y + vp->WorkSize.y - size.y - 2 * pad.y)});
  }
  if (ImGui::BeginTooltip()) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
}
void beside_if_fits(float width) {
  if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <
      ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x)
    ImGui::SameLine();
}
bool linked_button(const char* label, const char* help, bool beside = true) {
  if (beside) beside_if_fits(ImGui::CalcTextSize(label).x + 2 * ImGui::GetStyle().FramePadding.x);
  const bool pressed = ui::ordinary_action(label);
  field_help(help);
  return pressed;
}
template <std::size_t N>
int choice(const char* label, const std::array<const char*, N>& values, int current, const char* help,
           int blocked = -1, const char* id = nullptr) {
  float width = 0;
  for (auto item : values) width = std::max(width, ImGui::CalcTextSize(item).x);
  ui::label_control(label);
  ImGui::SetNextItemWidth(width + ImGui::GetFrameHeight() + 2 * ImGui::GetStyle().FramePadding.x);
  if (ui::value_combo(id ? id : ("##" + std::string(label)).c_str(), values[current])) {
    for (int i = 0; i < static_cast<int>(N); ++i) {
      ImGui::BeginDisabled(i == blocked);
      if (ImGui::Selectable(values[i], i == current)) current = i;
      ImGui::EndDisabled();
      if (i == blocked) field_help("Select a track to show its jobs.");
    }
    ImGui::EndCombo();
  }
  field_help(help);
  return current;
}
void full_span(gt::ViewState& view, Time end) {
  view.past_us = std::max<Time>(1, end);
  view.future_us = 0;
  view.fixed_t_l = 0;
  view.follow = false;
}
std::uint32_t bit(tt::TrackCol col) { return 1u << static_cast<unsigned>(col); }
std::string track_class_text(std::string name) {
  if (!name.empty() && name.front() >= 'a' && name.front() <= 'z') name.front() -= 'a' - 'A';
  return name;
}
std::string_view track_unit(std::string_view unit) {
  if (unit == "prob." || unit == "1") return {};
  return unit == "bw" ? "beamwidths" : unit;
}
const char* track_heading(const tt::TrackColumn& c, const Strings& strings) {
  switch (c.col) {
    case tt::TrackCol::TARGET: return "Target";
    case tt::TrackCol::PD_HAT: return "Estimated detection probability";
    case tt::TrackCol::NIS: return "Last normalized innovation squared (NIS)";
    case tt::TrackCol::ACCEL: return "Maneuver acceleration";
    case tt::TrackCol::CLASS: return "Track class";
    default: return strings.tr(c.label_key);
  }
}
std::optional<std::int64_t> associated_target(const LinkedRow& row, TrackId id) {
  for (const auto& track : row.tracks.rows()) if (track.id == id) return track.target_id;
  return {};
}
std::string track_text(const tt::TrackTableRow& row, tt::TrackCol col, const RunStatic* source) {
  if (col == tt::TrackCol::TARGET && row.target_id) return target_label(source, *row.target_id);
  if (col == tt::TrackCol::STATUS && !row.ended) return statuses[1 + static_cast<unsigned>(row.glyph)];
  if (col == tt::TrackCol::SLACK && !row.slack_us && row.next_deadline_us) return "Unavailable";
  if (!tt::track_cell_empty(row, col)) {
    if (col == tt::TrackCol::CLASS) return variant_text(row.cls).name;
    if (col == tt::TrackCol::F1)
      return row.f1 == tt::F1State::OK ? "No loss" : row.t_f1_us ? "Lost at " + time_readout(*row.t_f1_us) : "Lost";
  }
  const auto text = tt::track_cell_text(row, col);
  if (col == tt::TrackCol::CLASS) return track_class_text(text);
  return text.empty() ? "—" : text;
}
}  // namespace

LinkedSettings::LinkedSettings() {
  for (auto col :
       {tt::TrackCol::ID, tt::TrackCol::STATUS, tt::TrackCol::RANGE, tt::TrackCol::NEXT_DEADLINE, tt::TrackCol::SLACK})
    columns |= bit(col);
}

void LinkedObservations::controls(PanelContext& ctx, CompareSession& pair) {
  auto& v = settings;
  const auto& a = pair.view(Side::A);
  const auto& b = pair.view(Side::B);
  if (!a.gui || !b.gui) return;
  gt::seed(v.timeline, *a.gui, pair.generation());
  const bool selected = (a.selection && !a.selection->tracks.empty()) || (b.selection && !b.selection->tracks.empty());
  if (!selected && v.timeline.rows == GanttRows::TRACK) v.timeline.rows = GanttRows::KIND;
  const int previous_view = v.view;
  v.view = choice("Show for A and B", view_modes, v.view,
                  "Select the observation shown at the same time for both recordings.", -1, "##Show in both rows");
  if (previous_view == 0 && v.view != 0) {
    for (auto& row : rows) {
      const auto& record = row.inspection.selected;
      if (record && (record->interval || record->job)) row.inspection.clear_selection();
    }
  }
  const int active_filters = !v.filter.cls.empty() + static_cast<int>(v.filter.status != tt::StatusFilter::ALL) +
                      static_cast<int>(v.filter.late_only);
  const bool filtered = active_filters != 0;
  const std::string label = v.view == 0 ? "Timeline settings" : v.view == 1 ? "Map settings" :
      (filtered ? "Track filters (" + grouped_integer(active_filters) + ")" : std::string("Track filters")) + "###track_filters";
  beside_if_fits(ImGui::CalcTextSize(label.c_str(), nullptr, true).x + 2 * ImGui::GetFrameHeight());
  if (focus_track_filters_ && v.view == 2) ImGui::SetNextItemOpen(true);
  const bool expanded = ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_NoTreePushOnOpen);
  field_help("Change the display settings for both rows.");
  const float right_buttons = ImGui::CalcTextSize("Show details").x + 2 * ImGui::GetStyle().FramePadding.x +
      (v.view == 2 ? ImGui::CalcTextSize("Columns").x + 2 * ImGui::GetStyle().FramePadding.x + ImGui::GetStyle().ItemSpacing.x : 0);
  const float right_x = ImGui::GetWindowContentRegionMax().x - right_buttons;
  if (ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + ImGui::GetStyle().ItemSpacing.x <= right_x) ImGui::SameLine(right_x);
  if (v.view == 2) {
    if (linked_button("Columns", "Choose the same track columns for both recordings.", false)) ImGui::OpenPopup("##cols");
    if (ImGui::BeginPopup("##cols")) {
      for (const auto& col : tt::track_columns()) {
        if (col.col == tt::TrackCol::ID || (col.analyst && !ctx.vm.truth_shown)) continue;
        if (ImGui::MenuItem(track_heading(col, ctx.str), nullptr, (v.columns & bit(col.col)) != 0))
          v.columns ^= bit(col.col);
        field_help(ctx.str.tr(std::string(col.label_key) + "_tip"));
      }
      ImGui::EndPopup();
    }
  }
  {
    if (v.view == 2) ImGui::SameLine();
    if (linked_button(details ? "Hide details" : "Show details",
                      "Show or hide the details column for both recordings.", false))
      details = !details;
  }
  if (v.view == 0) {
    const bool track_rows = selected && v.timeline.rows == GanttRows::TRACK;
    bool spans = false, ended = false;
    if (track_rows) for (const auto& row : rows) if (row.timeline && !row.queue) {
      spans |= row.timeline->shows_release_span;
      ended |= row.timeline->shows_track_end;
    }
    gantt::marker_legend(ctx.theme, ctx.str, spans, ended);
  }
  if (!expanded) return;
  if (v.view == 0) {
    const Time now = pair.t_disp(ctx.vm.wall_us);
    bool follow = v.timeline.follow;
    if (ImGui::Checkbox("Timeline follows current time", &follow)) {
      if (follow)
        gt::follow(v.timeline);
      else
        gt::pan(v.timeline, now, 0);
    }
    field_help("Move both time windows with the playback clock.");
    ImGui::SameLine();
    v.timeline.rows = static_cast<GanttRows>(choice("Rows by", row_modes, static_cast<int>(v.timeline.rows),
                                                    "Group observations using the same lane layout on both sides.",
                                                    selected ? -1 : 2));
    const auto window = gt::window_of(v.timeline, now);
    const auto centre = window.t_l + window.span() / 2;
    if (linked_button("Zoom out", "Widen both time windows.")) gt::zoom(v.timeline, now, centre, -1);
    if (linked_button("Zoom in", "Narrow both time windows.")) gt::zoom(v.timeline, now, centre, 1);
    if (linked_button("Earlier", "Pan both windows one quarter-window earlier."))
      gt::pan(v.timeline, now, -window.span() / 4);
    if (linked_button("Later", "Pan both windows one quarter-window later."))
      gt::pan(v.timeline, now, window.span() / 4);
    if (linked_button("Reset view", "Restore the default span and follow mode.")) gt::fit(v.timeline, *a.gui);
    if (linked_button("Fit full run", "Show the full length of both recordings."))
      full_span(v.timeline, pair.clock().t_end());
  } else if (v.view == 1) {
    const auto button = ImGui::GetCursorScreenPos();
    ImGui::SetNextWindowPos({button.x, button.y + ImGui::GetFrameHeightWithSpacing()}, ImGuiCond_Appearing);
    gv::layer_menu(v.layers, gv::GeoScreen::PPI, ctx.str, ctx.vm.truth_shown);
    if (linked_button("Fit", "Fit both maps to a common geographic scale.")) {
      v.fit = true;
      v.follow = false;
    }
    const auto* map_selection = pair.view(active).selection;
    const bool can_follow = map_selection && (!map_selection->tracks.empty() || !map_selection->targets.empty());
    ImGui::SameLine();
    ImGui::BeginDisabled(!can_follow);
    ImGui::Checkbox("Keep selection centered", &v.follow);
    ImGui::EndDisabled();
    field_help(can_follow ? "Center both maps on the selected subject of the active row."
                          : "Select a subject on one map.");
    if (!can_follow) v.follow = false;
    ImGui::SameLine();
    constexpr std::array axes{"Slant range", "Ground range"};
    const int axis = choice("Range", axes, v.axis == PpiRangeAxis::SLANT ? 0 : 1,
                            "Select the distance represented by both maps, in kilometers.");
    const auto new_axis = axis == 0 ? PpiRangeAxis::SLANT : PpiRangeAxis::GROUND;
    if (new_axis != v.axis) v.fit = true;
    v.axis = new_axis;
  } else {
    for (int i = 0; i < 2; ++i) rows[i].tracks.refresh(pair.view(static_cast<Side>(i)), false);
    ui::label_control("Track class");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    if (std::exchange(focus_track_filters_, false)) ImGui::SetKeyboardFocusHere();
    if (ImGui::BeginCombo("##Track class", v.filter.cls.empty() ? "All" : track_class_text(v.filter.cls).c_str())) {
      if (ImGui::Selectable("All", v.filter.cls.empty())) v.filter.cls.clear();
      std::set<std::string> classes;
      for (const auto& row : rows)
        for (const auto& cls : row.tracks.class_names()) classes.insert(cls);
      for (const auto& cls : classes)
        if (ImGui::Selectable(track_class_text(cls).c_str(), v.filter.cls == cls)) v.filter.cls = cls;
      ImGui::EndCombo();
    }
    field_help("Filter both track tables by recorded class.");
    ImGui::SameLine();
    v.filter.status = static_cast<tt::StatusFilter>(
        choice("Status", statuses, static_cast<int>(v.filter.status), "Filter both tables by track status."));
    ImGui::SameLine();
    ImGui::Checkbox("Has a late job", &v.filter.late_only);
    field_help("Keep tracks with an overdue job.");
    if (filtered && linked_button("Clear filters", "Show tracks of every class and status.")) v.filter = {};
  }
}

void LinkedObservations::tracks(PanelContext& ctx, CompareSession& pair, Side side) {
  auto& row = rows[side_index(side)];
  const auto& vm = ctx.vm;
  auto& v = settings;
  if (!vm.truth_shown && tt::track_column(v.sort).analyst) v.sort = tt::TrackCol::ID;
  auto& model = row.tracks;
  model.refresh(vm, true);
  model.set_filter(v.filter);
  model.set_sort(v.sort, v.descending);
  std::vector<const tt::TrackColumn*> columns;
  const std::array first{tt::TrackCol::ID, tt::TrackCol::SLACK, tt::TrackCol::STATUS, tt::TrackCol::RANGE, tt::TrackCol::NEXT_DEADLINE};
  for (auto c : first) if (v.columns & bit(c)) columns.push_back(&tt::track_column(c));
  for (const auto& c : tt::track_columns())
    if (std::find(first.begin(), first.end(), c.col) == first.end() && (v.columns & bit(c.col)) && (!c.analyst || vm.truth_shown)) columns.push_back(&c);
  if (!ImGui::BeginTable("##linked_tracks", static_cast<int>(columns.size()),
                         ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                             ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Sortable,
                         {0, ui::table_height(static_cast<int>(model.visible().size()))}))
    return;
  ImGui::TableSetupScrollFreeze(0, 1);
  for (auto* c : columns) {
    auto name = std::string(track_heading(*c, ctx.str));
    if (const auto unit = track_unit(c->unit); !unit.empty()) name += " (" + std::string(unit) + ")";
    ImGui::TableSetupColumn(name.c_str(), ImGuiTableColumnFlags_WidthStretch, 0, static_cast<unsigned>(c->col));
  }
  const auto sort = std::find_if(columns.begin(), columns.end(), [&](auto* c) { return c->col == v.sort; });
  if (sort != columns.end()) ImGui::TableSetColumnSortDirection(static_cast<int>(sort - columns.begin()),
      v.descending ? ImGuiSortDirection_Descending : ImGuiSortDirection_Ascending, false);
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (auto* c : columns) {
    ImGui::TableNextColumn();
    ImGui::TableHeader(ImGui::TableGetColumnName());
    field_help(ctx.str.tr(std::string(c->label_key) + "_tip"));
  }
  if (auto* spec = ImGui::TableGetSortSpecs(); spec && spec->SpecsCount && spec->SpecsDirty) {
    v.sort = static_cast<tt::TrackCol>(spec->Specs[0].ColumnUserID);
    v.descending = spec->Specs[0].SortDirection == ImGuiSortDirection_Descending;
    spec->SpecsDirty = false;
  }
  for (auto index : model.visible()) {
    const auto& tr = model.rows()[index];
    const auto id = std::to_string(tr.id);
    ImGui::TableNextColumn();
    const bool selected = vm.selection && std::find(vm.selection->tracks.begin(), vm.selection->tracks.end(), tr.id) !=
                                              vm.selection->tracks.end();
    if (ImGui::Selectable(id.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns)) {
      auto ids = ImGui::GetIO().KeyCtrl && vm.selection ? vm.selection->tracks : std::vector<TrackId>{};
      const auto it = std::find(ids.begin(), ids.end(), tr.id);
      const bool adding = it == ids.end();
      if (adding)
        ids.push_back(tr.id);
      else
        ids.erase(it);
      pair.select(side, std::move(ids), {});
      active = side;
      if (adding) {
        InspectedRecord rec;
        rec.title = "Track details";
        rec.track = tr.id;
        rec.inspected = vm.t_disp_us;
        constexpr std::array identity{tt::TrackCol::ID, tt::TrackCol::TARGET, tt::TrackCol::STATUS, tt::TrackCol::CLASS};
        auto add_field = [&](const tt::TrackColumn& c) {
          if (c.analyst && !vm.truth_shown) return;
          const auto exact = tt::track_cell_copy(tr, c.col, vm.stores->strings);
          rec.fields.push_back({track_heading(c, ctx.str), track_text(tr, c.col, vm.rs), std::string(track_unit(c.unit)),
                                exact.copyable ? exact.text : std::string{}, c.analyst});
          if (!exact.copyable) {
            auto& field = rec.fields.back();
            const char* reason = "This track has no recorded value for this field at the selected time.";
            if (c.col == tt::TrackCol::SLACK)
              reason = tr.next_deadline_us ? "The remaining execution time of this job was not recorded." :
                                            "No job has a pending deadline for this track.";
            else if (c.col == tt::TrackCol::TARGET) reason = "No target association was recorded for this track at this time.";
            const auto missing = missing_readout(reason);
            field.value = missing.value;
            field.missing_hint = missing.hint;
          }
        };
        for (auto col : identity) add_field(tt::track_column(col));
        for (const auto& c : tt::track_columns())
          if (std::find(identity.begin(), identity.end(), c.col) == identity.end()) add_field(c);
        row.inspection.select(std::move(rec));
      } else if (row.inspection.selected && row.inspection.selected->track == tr.id) {
        row.inspection.clear_selection();
      }

    }
    if (selected) ui::fill_selected_row();
    for (std::size_t i = 1; i < columns.size(); ++i) {
      ImGui::TableNextColumn();
      ImGui::TextWrapped("%s", track_text(tr, columns[i]->col, vm.rs).c_str());
      if (columns[i]->col == tt::TrackCol::STATUS && tr.glyph == display::TrackGlyph::COASTING)
        field_help("The last look did not detect the target; the track continues on its prediction.");
    }
  }
  ImGui::EndTable();
}
void LinkedObservations::map(PanelContext& ctx, CompareSession& pair, Side side, RunObservation& owner) {
  auto& row = rows[side_index(side)];
  auto& st = row.map;
  auto& v = settings;
  const auto& vm = ctx.vm;
  const auto& rs = *vm.rs;
  const auto& g = *vm.gui;
  const auto ranges = gv::map_ranges(rs, g);
  st.sync(vm);
  st.layers = v.layers;
  gv::build_scene(vm, {gv::GeoScreen::PPI, v.axis, v.layers}, st.bw, st.scene);
  const auto p = ImGui::GetCursorScreenPos();
  const auto avail = ImGui::GetContentRegionAvail();
  const ImVec2 size{std::max(20.f, avail.x), std::max(40.f, avail.y - ImGui::GetTextLineHeightWithSpacing() -
                                            gv::legend_height(avail.x, ctx.scale, gv::GeoScreen::PPI, ctx.str))};
  const gv::Canvas canvas{p.x, p.y, size.x, size.y};
  if (v.fit && side == Side::A) {
    // Both rows use the union of the two complete coverage sectors, including the radar.
    const auto coverage = [&](Side source) {
      const auto& run = pair.view(source);
      const auto& radar = run.rs->radar;
      const auto camera = gv::fit_camera(canvas, radar.alpha_f_rad, radar.b_max_rad,
                                         gv::map_ranges(*run.rs, *run.gui).fit_m);
      const double dx = canvas.w / (2 * camera.kappa), dy = canvas.h / (2 * camera.kappa);
      return gv::Box{camera.xc_m - dx, camera.yc_m - dy, camera.xc_m + dx, camera.yc_m + dy};
    };
    const auto a = coverage(Side::A), b = coverage(Side::B);
    const double left = std::min(a.x0, b.x0), right = std::max(a.x1, b.x1);
    const double bottom = std::min(a.y0, b.y0), top = std::max(a.y1, b.y1);
    v.camera = {(left + right) / 2, (bottom + top) / 2,
                std::min(canvas.w / (right - left), canvas.h / (top - bottom))};
  }
  if (v.follow && side == Side::A) {
    v.fit = false;
    const auto& focus = pair.view(active);
    auto& map = rows[side_index(active)].map;
    if (active != side) {
      map.sync(focus);
      gv::build_scene(focus, {gv::GeoScreen::PPI, v.axis, v.layers}, map.bw, map.scene);
    }
    if (focus.selection) {
      if (auto point = gv::follow_point(map.scene, *focus.selection)) v.camera = gv::centre_camera(v.camera, *point);
    }
  }
  ImGui::InvisibleButton("##paired_map", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
  const auto& io = ImGui::GetIO();
  const gv::Vec2d mouse{io.MousePos.x, io.MousePos.y};
  const bool hovered = ImGui::IsItemHovered();
  ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
  if (hovered && io.MouseWheel) {
    v.camera = gv::zoom_camera(v.camera, canvas, mouse, std::pow(1.2, io.MouseWheel));
    v.fit = false;
  }
  if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(0) || ImGui::IsMouseDragging(1))) {
    v.camera = gv::pan_camera(v.camera, {io.MouseDelta.x, io.MouseDelta.y});
    v.fit = false;
    v.follow = false;
  }
  const auto projector = gv::ppi_view(v.camera, canvas);
  auto* dl = ImGui::GetWindowDrawList();
  const gv::DrawStyle style{ctx.theme, ctx.scale};
  const gv::Box box{p.x, p.y, p.x + size.x, p.y + size.y};
  const auto layer = [&](gv::Layer l) { return gv::layer_drawn(v.layers, l, gv::GeoScreen::PPI, vm.truth_shown); };
  dl->PushClipRect(p, {p.x + size.x, p.y + size.y}, true);
  dl->AddRectFilled(p, {p.x + size.x, p.y + size.y}, display::im_color(display::plot_background(ctx.theme)));
  gv::PpiMap pixels(projector);
  std::vector<gv::LabelItem> labels;
  if (layer(gv::Layer::FOV))
    for (double sign : {-1., 1.})
      dl->AddLine(pixels.im({0, 0}),
                  pixels.im(display::ppi_polar(ranges.fit_m, rs.radar.alpha_f_rad + sign * rs.radar.b_max_rad)),
                  ImGui::GetColorU32(ImGuiCol_TextDisabled));
  if (layer(gv::Layer::RANGE_RINGS))
    for (const auto r : gv::ring_radii(v.camera, canvas, g.ppi_ring_step_m, 16 * ctx.scale)) {
      display::draw_ppi_ring(dl, projector, r, false, ctx.theme, ctx.scale);
      auto pos = pixels.px(display::ppi_polar(r, rs.radar.alpha_f_rad));
      if (pos.x >= box.x0 && pos.x < box.x1 && pos.y >= box.y0 && pos.y < box.y1)
        labels.push_back({pos, display::general_text(r / 1000, 4) + " km", display::muted_text(ctx.theme)});
    }
  if (layer(gv::Layer::RECEIVE_WINDOW))
    for (double r : {rs.radar.r_min_m, ranges.window_m})
      if (r > 0) display::draw_ppi_ring(dl, projector, r, true, ctx.theme, ctx.scale);
  if (layer(gv::Layer::WEDGES)) gv::draw_ppi_wedges(dl, st.scene, projector, ranges.beam_m, style);
  if (layer(gv::Layer::GATE) && st.scene.gate) gv::draw_ppi_gate(dl, *st.scene.gate, projector, style);
  std::vector<gv::Box> occupied;
  st.picks.clear();
  // Reserve space for selected labels before the ordinary marks claim it.
  gv::draw_marks(dl, st.scene, pixels, v.layers, gv::GeoScreen::PPI, vm.truth_shown, style, box,
                 occupied, st.picks, labels);
  const auto lo = display::from_screen(projector, {canvas.x0, canvas.y0 + canvas.h});
  const auto hi = display::from_screen(projector, {canvas.x0 + canvas.w, canvas.y0});
  const gv::Box bounds{std::min(lo.x, hi.x), std::min(lo.y, hi.y), std::max(lo.x, hi.x), std::max(lo.y, hi.y)};
  auto label = std::string(side_name(side)) + " · " + pair.report()->runs[side_index(side)].policy_name;
  if (vm.t_disp_us < pair.t_disp(vm.wall_us)) label += " · Held at " + time_readout(vm.t_disp_us);
  dl->AddText(p, ImGui::GetColorU32(ImGuiCol_Text), label.c_str());
  dl->PopClipRect();
  std::optional<gv::PickTarget> hit;
  if (hovered) {
    hit = gv::nearest_pick(st.picks, mouse, style.pick_px());
    if (!hit && layer(gv::Layer::WEDGES))
      hit = gv::wedge_pick(gv::GeoScreen::PPI, st.scene, display::from_screen(projector, mouse), mouse,
                           ranges.beam_m);
  }
  const bool clicked = hovered && ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(0) &&
                       io.MouseDragMaxDistanceSqr[0] < 16 * ctx.scale * ctx.scale;
  owner.investigation = &row.inspection;
  st.interact(ctx, hit, clicked, io.KeyCtrl, owner);
  owner.investigation = nullptr;
  if (clicked) active = side;
  ctx.truth_drawn = ctx.truth_drawn || st.scene.truth_drawn;
  ImGui::TextDisabled("%s · North up · %s km across · %s",
                      v.axis == PpiRangeAxis::SLANT ? "Slant range" : "Ground range",
                      grouped_integer(static_cast<std::int64_t>(std::round(size.x / v.camera.kappa / 1000.))).c_str(),
                      vm.truth_shown ? "Analyst view" : "Radar observations");
  gv::draw_legend(st.scene, v.layers, gv::GeoScreen::PPI, vm.truth_shown, style, ctx.str, bounds, ranges, rs.radar);
}

void LinkedObservations::timeline(PanelContext& ctx, CompareSession& pair, Side side) {
  auto& row = rows[side_index(side)];
  if (!row.timeline) row.timeline = panels::make_linked_timeline();
  row.timeline->lane_targets.clear();
  if (settings.timeline.rows == GanttRows::TRACK && ctx.vm.truth_shown && ctx.vm.selection) {
    row.tracks.refresh(ctx.vm, true);
    for (const auto track : ctx.vm.selection->tracks) {
      if (auto target = associated_target(row, track))
        row.timeline->lane_targets.emplace(track, target_label(ctx.vm.rs, *target));
    }
    if (ctx.vm.selection->tracks.empty() && pair.report()->verdict.crn) {
      const auto other = side == Side::A ? Side::B : Side::A;
      const auto& peer = pair.view(other);
      auto& other_row = rows[side_index(other)];
      other_row.tracks.refresh(peer, true);
      if (peer.selection) for (const auto track : peer.selection->tracks)
        if (auto target = associated_target(other_row, track))
          ImGui::Text("%s: no track follows %s", side == Side::A ? "A" : "B", target_label(peer.rs, *target).c_str());
    }
  }
  row.timeline->investigation = &row.inspection;
  row.timeline->run_slot = 0;
  const auto revision = row.inspection.selection_revision;
  row.timeline->draw_linked(ctx, settings.timeline, pair.t_disp(ctx.vm.wall_us), row.queue);
  if (row.inspection.selection_revision == revision) return;
  active = side;
}
void LinkedObservations::draw(PanelContext& ctx, CompareSession& pair, Side side, RunObservation& owner) {
  if (!ctx.vm.truth_shown) rows[side_index(side)].inspection.restrict_viewpoint();
  switch (settings.view) {
    case 0:
      timeline(ctx, pair, side);
      break;
    case 1:
      map(ctx, pair, side, owner);
      break;
    case 2:
      tracks(ctx, pair, side);
      break;
  }
}

void LinkedObservations::draw_detail(PanelContext& ctx) {
  auto& row = rows[side_index(active)];
  if (!ctx.vm.truth_shown) row.inspection.restrict_viewpoint();
  if (!row.inspection.selected) {
    ImGui::TextDisabled("Select a job, interval or track to see its details.");
    return;
  }
  const auto& rec = *row.inspection.selected;
  ImGui::AlignTextToFramePadding();
  const auto subject = rec.interval ? interval_heading(rec.interval->first, rec.interval->second) : rec.job ? "Job " + std::to_string(*rec.job) :
      rec.track ? "Track " + std::to_string(rec.track) : rec.aircraft ? "Target " + target_label(ctx.vm.rs, *rec.aircraft) : rec.title;
  const auto context = rec.outcome.empty() ? std::string(side_name(active)) : std::string(side_name(active)) + " · " + rec.outcome;
  ui::detail_heading(subject, {}, context, time_readout(rec.inspected),
                     rec.title == "Track details" ? "track state at" : "inspected at");
  ui::detail_actions();
  {
    const bool available = row.inspection.detail_copy && !row.inspection.detail_copy->empty();
    ImGui::BeginDisabled(!available);
    if (ui::ordinary_action("Copy exact value") && available) ctx.actions.copy_text(*row.inspection.detail_copy);
    ImGui::EndDisabled();
    field_help(available ? "Copy the selected recorded value." : "This field has no recorded value to copy.");
  }
  if (rec.interval && linked_button("Zoom to interval",
                                    "Zoom both timelines to the jobs in the selected interval.")) {
    auto& v = settings.timeline;
    full_span(v, rec.interval->second - rec.interval->first);
    v.fixed_t_l = rec.interval->first;
  }
  const float row_height = ui::row_height();
  const float available = ImGui::GetContentRegionAvail().y;
  const float height = std::max(1.f, std::floor(available / row_height) * row_height);
  if (!ui::begin_detail_values(height)) { ImGui::EndChild(); return; }
  const auto has_field = [&](std::string_view name) {
    return std::any_of(rec.fields.begin(), rec.fields.end(), [&](const auto& field) { return field.name == name; });
  };
  if (ImGui::BeginTable("##record_identity", 2)) {
    if (rec.job && !has_field("Job ID")) ui::detail_identity("Job ID", std::to_string(*rec.job));
    if (rec.track && !has_field("Track ID")) ui::detail_identity("Track ID", std::to_string(rec.track));
    if (ctx.vm.truth_shown && rec.aircraft)
      ui::detail_identity("Target", target_label(ctx.vm.rs, *rec.aircraft));
    ImGui::EndTable();
  }
  if (ImGui::BeginTable("##record", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
    ImGui::TableSetupColumn("Field", ImGuiTableColumnFlags_WidthFixed,
                            std::min(20 * ImGui::GetFontSize(), ImGui::GetContentRegionAvail().x * .45f));
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
    for (const auto& field : rec.fields) {
      if (field.exact_only || (field.analyst && !ctx.vm.truth_shown)) continue;
      ImGui::TableNextColumn();
      const auto label = record_label(field.name, ctx.vm.rs, rec.title == "Look details" || rec.title == "Detection details",
                                      rec.record_row && rec.record_row->first == Ring::EVAL);
      ImGui::TextWrapped("%.*s", static_cast<int>(label.label.size()), label.label.data());
      if (rec.interval && field.name == "Idle") field_help("Time in the elapsed interval with no job, stop, reservation or switching.");
      if (rec.title == "Track details") for (const auto& col : tt::track_columns())
        if (field.name == track_heading(col, ctx.str)) {
          field_help(col.col == tt::TrackCol::ACCEL ? "Recorded target acceleration used to identify a maneuver." :
                     ctx.str.tr(std::string(col.label_key) + "_tip"));
          break;
        }
      ImGui::TableNextColumn();
      const auto& exact = field.exact ? *field.exact : field.value;
      const bool present = !exact.empty() && exact != "—" && exact != "Unavailable";
      auto text = present ? inspected_value(field.name, field.value, field.unit) :
          field.value == "Unavailable" && !field.missing_hint.empty() ? "Unavailable" : "—";
      if (field.name == "idx" && present) {
        const auto count = std::find_if(rec.fields.begin(), rec.fields.end(), [](const auto& f) { return f.name == "k"; });
        if (count != rec.fields.end() && !count->value.empty()) text += " of " + count->value;
      }
      ImGui::PushID(field.name.c_str());
      if (ImGui::Selectable(text.c_str(), row.inspection.selected_field == field.name)) {
        row.inspection.detail_copy = present ? std::optional{exact} : std::nullopt;
        row.inspection.selected_field = field.name;
        row.inspection.copy_analyst = rec.analyst || field.analyst;
      }
      if (row.inspection.selected_field == field.name) ui::fill_selected_row();
      if (present && !field.explanation.empty()) field_help(field.explanation.c_str());
      if (!present && !field.missing_hint.empty()) field_help(field.missing_hint.c_str());
      else if (field.name == "Idle" && !present)
        field_help("Idle requires a fully elapsed interval with non-overlapping recorded antenna activity.");
      else if (!present) field_help("This field has no recorded value for the selected record.");
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (!rec.note.empty()) ImGui::TextWrapped("%s", rec.note.c_str());
  if (ui::exact_values() && ImGui::BeginTable("##exact_record", 2)) {
    ui::detail_identity("Inspection time", exact_time(rec.inspected));
    for (const auto& field : rec.fields) if (field.exact) ui::detail_identity(field.name.c_str(), *field.exact);
    ImGui::EndTable();
  }
  ImGui::EndChild();
}

bool LinkedObservations::shortcut(PanelShortcut key, PanelContext& ctx, CompareSession& pair) {
  if (key == PanelShortcut::FILTER && settings.view == 2) {
    focus_track_filters_ = true;
    return true;
  }
  auto& row = rows[side_index(active)];
  if (key == PanelShortcut::COPY && details && row.inspection.detail_copy && !row.inspection.detail_copy->empty() &&
      (!row.inspection.copy_analyst || ctx.vm.truth_shown)) {
    ctx.actions.copy_text(*row.inspection.detail_copy);
    return true;
  }
  if (key == PanelShortcut::FIT && settings.view != 2) {
    if (settings.view == 0)
      full_span(settings.timeline, pair.clock().t_end());
    else
      settings.fit = true;
    return true;
  }
  if (key == PanelShortcut::FOLLOW && settings.view != 2) {
    if (settings.view == 0) {
      if (settings.timeline.follow)
        gt::pan(settings.timeline, pair.t_disp(ctx.vm.wall_us), 0);
      else
        gt::follow(settings.timeline);
    } else {
      const auto* selection = pair.view(active).selection;
      if (!selection || (selection->tracks.empty() && selection->targets.empty())) return false;
      settings.follow = !settings.follow;
    }
    return true;
  }
  return false;
}

}  // namespace sim::gui::compare
