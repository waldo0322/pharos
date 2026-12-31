// SPDX-License-Identifier: MIT
// The GANTT screen (CH13 13.2.7 with the 13.4.2 timeline table): tool line (follow, row mode, queue order, zoom and
// pan) with the window and display-mode text, time axis, the lanes of the row mode and the queue lane, hover read-out
// with exact copy, selection by click, drag to move a fixed window, Ctrl+wheel to zoom. Everything that can be
// computed without a window lives in gantt_math / gantt_view / gantt_index / gantt_frame / gantt_layout /
// gantt_readout.
#include "gui/panels/gantt/gantt_panel.hpp"
#include "gui/panels/gantt/marker_legend.hpp"
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"
#include "gui/panels/gantt/run_inspection.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include <imgui.h>

#include "gui/display/colors.hpp"
#include "gui/display/display_labels.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/symbol_style.hpp"
#include "gui/panels/gantt/gantt_frame.hpp"
#include "gui/panels/gantt/gantt_index.hpp"
#include "gui/panels/gantt/gantt_layout.hpp"
#include "gui/panels/gantt/gantt_math.hpp"
#include "gui/panels/gantt/gantt_readout.hpp"
#include "gui/panels/gantt/gantt_view.hpp"

namespace sim::gui {

namespace {

using namespace gantt;
namespace dsp = display;
using dsp::Color;

// Bar kinds as named in the read-out and the BEAM bands: the 13.4.2 letters and tokens (not translated).
constexpr std::array<const char*, kBarKindCount> kKindNames{"TRACK", "INIT", "CONFIRM", "SEARCH",
                                                            "DEC", "RSV", "t_sw"};
constexpr float kMarkerRadiusPx = 4.0f;
constexpr float kHatchPx = 4.0f;          // the spacing the shared bar primitive uses

constexpr double kColumnPatternAlpha = 0.35;  // aggregated hatched / dotted kinds: faint fill under the pattern

ImU32 im(Color c, double a = 1.0) { return dsp::im_color(c, a); }
Color axis_color(Theme t) { return t == Theme::DARK ? Color::MUTED_DARK : Color::GREY_40; }
Color mark_color(Theme t) { return t == Theme::DARK ? Color::WHITE : Color::BLACK; }  // running outline, dwell edges
float fx(double x) { return static_cast<float>(x); }

InspectionField inspection_field(std::string_view name, const ReadoutRow& row, const LookRec* look, const Strings& str) {
  if (look && name == "job_state" && look->dropped())
    return {std::string(name), str.tr(dropped_job_key(*look)), {}, row.text};
  if (look && look->dropped() && look->start == kNoTimeUs && (!row.copyable || row.text.empty()) &&
      (name == "start_us" || name == "end_us" || name == "lateness_us" || name == "wf0")) {
    auto missing = missing_readout(look->state == JobStateCode::CANCELLED ? "The job was canceled before it ran." : "The job was discarded before it ran.");
    return {std::string(name), missing.value, {}, std::nullopt, false, false, {}, {}, missing.hint};
  }
  if (look && name == "end_cause" && look->executed() && (!row.copyable || row.text.empty()))
    return {std::string(name), "—", {}, std::nullopt, false, false, {}, {}, "An executed job has no cancellation or discard reason."};
  if (look && (!row.copyable || row.text.empty())) {
    const auto missing = missing_readout(name == "track_id" ? "This job has no associated track." :
                                         "This look has no value for this field.");
    return {std::string(name), missing.value, {}, std::nullopt, false, false, {}, {}, missing.hint};
  }
  if (name == "k" && row.text.empty())
    return {std::string(name), "Unavailable", {}, std::nullopt, false, false, {}, {}, str.tr("panel.gantt.count_unrecorded")};
  if (row.is_final)
    return {std::string(name), str.fmt("panel.gantt.count_final", {{"n", row.text}}), {}, row.text, false, false, {}, {},
            {}, str.tr("panel.gantt.count_final_tip")};
  return {std::string(name), row.copyable ? row.text : "—", std::string(row.unit)};
}

// The sentence below the details of a running or waiting job whose values are not those of the display time.
std::string job_note(const PanelContext& ctx, const JobRow& job) {
  if (const auto t = last_update(ctx.vm)) return ctx.str.fmt("panel.gantt.job_last_update", {{"t", time_readout(*t)}});
  if (job.k_final && ctx.vm.rs->log_level != "L3") return ctx.str.tr("panel.gantt.final_reservation");
  return {};
}

// The caption of the waiting jobs. It names the time of the number if the run ended after the last update.
std::string queue_caption(const PanelContext& ctx, bool at_end) {
  const auto count = waiting_count(ctx.vm, at_end);
  if (const auto t = last_update(ctx.vm))
    return "Jobs waiting at " + last_update_text(*t, ctx.str) + " (" + count + ")";
  return at_end ? "Jobs waiting at end (" + count + ")" : ctx.str.fmt("panel.gantt.lane.queue", {{"n", count}});
}

std::string queue_tip(const PanelContext& ctx) {
  std::string tip = ctx.str.tr("panel.gantt.lane.queue_tip");
  if (!ctx.vm.waiting_recorded)
    tip += " " + ctx.str.fmt("panel.gantt.queue_unrecorded", {{"level", ctx.vm.rs->log_level}});
  return tip;
}

std::string label(const Strings& str, const Lane& l) {
  switch (l.kind) {
    case LaneKind::BEAM: return str.tr("panel.gantt.lane.beam");
    case LaneKind::TRACK_ROW: return str.fmt("panel.gantt.lane.track", {{"id", std::to_string(l.track)}});
    case LaneKind::SEARCH: return str.tr("panel.gantt.lane.search");
    case LaneKind::INIT: return str.tr("panel.gantt.lane.init");
    case LaneKind::CONFIRM: return str.tr("panel.gantt.lane.confirm");
    case LaneKind::TRACK: return str.tr("panel.gantt.lane.tracking");
    case LaneKind::STOP: return str.tr("panel.gantt.lane.stop");
    case LaneKind::BLOCK: return str.tr("panel.gantt.lane.block");
    case LaneKind::SWITCH: return "Switching";
  }
  return {};
}

// A filled kind area of an aggregated column: solid for the look kinds, a faint fill with the 13.4.2 pattern for the
// stops, the block and the beam switch (a 1 px outline as on single bars would hide the pattern).
// Align hatching to the pixel grid so it joins across adjacent columns. Omit individual column outlines.
void draw_column_part(ImDrawList* dl, ImVec2 a, ImVec2 b, TimelineMark k, Theme theme) {
  const dsp::TimelineStyle& st = dsp::timeline_style(k);
  switch (st.pattern) {
    case dsp::Pattern::FILL:
      dl->AddRectFilled(a, b, dsp::series_color(st.color, theme));
      break;
    case dsp::Pattern::DOTS:
      dl->AddRectFilled(a, b, im(st.color, kColumnPatternAlpha));
      dsp::draw_dots(dl, a, b, im(st.color), 3.0f, 0.75f);
      break;
    default: {
      const dsp::Hatch h = st.pattern == dsp::Pattern::HATCH_FORWARD ? dsp::Hatch::FORWARD : dsp::Hatch::BACK;
      dl->AddRectFilled(a, b, im(st.color, kColumnPatternAlpha));
      dsp::draw_hatch(dl, a, b, h, im(st.color), kHatchPx, 1.0f);
      break;
    }
  }
}

class GanttPanel final : public panels::TimelinePanel {
 public:
  void draw(PanelContext& ctx) override;
  void draw_linked(PanelContext& ctx, ViewState& shared, Time pair_time, bool& queue) override {
    view_ = shared;
    queue_open_ = queue;
    linked_time_ = pair_time;
    draw(ctx);
    linked_time_.reset();
    shared = view_;
    queue = queue_open_;
  }
  Restore bookmark() override { return remember(view_, readout_, readout_title_, copy_, copy_analyst_, follow_request_, selected_job_, queue_open_, queue_window_); }
  void show_interval(Time a, Time b) {
    view_.follow = false;
    view_.fixed_t_l = a;
    view_.past_us = std::max<Time>(1, b - a);
    view_.future_us = 0;
  }
  bool plot_shortcuts_visible() const override { return !queue_open_ || full_timeline_; }
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

 private:
  std::optional<Time> linked_time_;
  struct Geometry {
    float label_w = 0.0f;
    float line_h = 0.0f;
    float s = 1.0f;
    Theme theme = Theme::DARK;
    LaneAxis axis;
    LanePlanParams plan;
    ColumnGrid grid;
    bool aggregated = false;
  };
  struct Hit {
    bool any = false;
    std::uint32_t ref = 0;           // index into frame_.refs
    std::optional<TimelineMark> mark;
    bool column = false;             // aggregated column read-out
    ColumnReadout col;

  };

  void tool_line(PanelContext& ctx, const GuiParams& gui, Time t_disp);
  void header_text(PanelContext& ctx, const Geometry& g);
  void time_axis(const Geometry& g, ImVec2 top, float h);
  void lanes(PanelContext& ctx, const Geometry& g);
  std::optional<JobId> job_id(const ItemRef& ref, const ViewModel& vm) const;
  bool requested_later(const ItemRef& ref) const {
    return ref.source == ItemRef::Source::LOOK && index_.looks()[ref.index].t_req > frame_.t_disp;
  }
  std::optional<ItemRef> adjacent_job(const ViewModel& vm, bool forward) const;
  std::optional<JobId> selected_job_;
  void lane(PanelContext& ctx, const Geometry& g, ImDrawList* dl, ImVec2 o, const LaneGeom& lg, std::size_t i,
            bool hovered, ImVec2 mouse, Hit& hit);
  bool queue_open_ = false;
  bool full_timeline_ = false;
  Window queue_window_;
  void queue_toggle(const PanelContext& ctx, Time now);
  void draw_queue(PanelContext& ctx);
  void markers(PanelContext& ctx, const Geometry& g, ImDrawList* dl, const Lane& l, float y_mid, float ended_y, float half_h,
               bool hovered, ImVec2 mouse, Hit& hit);
  void readout_of(const ViewModel& vm, const Hit& hit);
  void tooltip(PanelContext& ctx, const Hit& hit);
  TrackId track_of(const ViewModel& vm, std::uint32_t ref) const;
  float label_width(const Strings& str) const;

  std::uint64_t follow_request_ = 0;
  TimelineIndex index_;
  ViewState view_;
  Frame frame_;
  FrameScratch scratch_;
  LanePlan plan_;
  std::vector<Time> edges_;
  std::vector<MarkerDraw> marks_;
  Readout readout_;
  std::string readout_title_;
  std::string copy_;
  bool copy_analyst_ = false;
  std::string header_;
  std::string header_key_;
  std::int64_t header_wall_ = std::numeric_limits<std::int64_t>::min();
  double drag_us_ = 0.0;   // drag remainder below 1 us
  bool dragged_ = false;
};

float GanttPanel::label_width(const Strings& str) const {
  // Fixed from the longest possible labels, so N_px (and with it q_px) does not move with the data.
  float w = 0;
  for (const auto k : {"panel.gantt.lane.search", "panel.gantt.lane.init", "panel.gantt.lane.confirm",
                       "panel.gantt.lane.tracking", "panel.gantt.lane.stop", "panel.gantt.lane.block"})
    w = std::max(w, ImGui::CalcTextSize(str.tr(k)).x);
  w = std::max(w, ImGui::CalcTextSize(str.tr("panel.gantt.lane.beam")).x);
  w = std::max(w, ImGui::CalcTextSize(str.fmt("panel.gantt.lane.track", {{"id", "999999"}}).c_str()).x);
  w = std::max(w, ImGui::CalcTextSize(str.fmt("panel.gantt.lane.queue", {{"n", "9999"}}).c_str()).x);
  for (const auto& [id, target] : lane_targets) {
    const auto name = str.fmt("panel.gantt.lane.track", {{"id", std::to_string(id)}}) + " · " + target;
    w = std::max(w, ImGui::CalcTextSize(name.c_str()).x);
  }
  return w + 2.0f * ImGui::GetStyle().ItemSpacing.x;
}

void GanttPanel::draw(PanelContext& ctx) {
  full_timeline_ = ctx.full_timeline;
  const ViewModel& vm = ctx.vm;
  const Strings& str = ctx.str;
  if (!linked_time_) ImGui::PushID(this);
  if (vm.source == ViewSource::NONE || vm.rs == nullptr || vm.stores == nullptr) {
    if (vm.state != GuiState::STARTING) ImGui::TextDisabled("%s", str.tr("panel.gantt.no_run"));
    readout_.clear();
    copy_.clear();
    if (!linked_time_) ImGui::PopID();
    return;
  }
  const GuiParams defaults;
  const GuiParams& gui = vm.gui != nullptr ? *vm.gui : defaults;
  if (!linked_time_ && seed(view_, gui, vm.gui_epoch) && (vm.example_job_detail || vm.rs->scenario_id == "SCN-LOAD-BASE") &&
      gui.gantt_window_past_us == defaults.gantt_window_past_us &&
      gui.gantt_window_future_us == defaults.gantt_window_future_us) {
    const float plot_px = ImGui::GetContentRegionAvail().x - label_width(str) -
                          ImGui::GetStyle().ScrollbarSize - ImGui::GetStyle().ItemSpacing.x;
    const auto span = static_cast<Time>(static_cast<double>(std::max(1.0f, plot_px)) * static_cast<double>(vm.rs->t_d_us) /
                                       std::max(4.0, gui.gantt_min_px_per_dwell));
    const Time width = std::clamp(span, kMinSpanUs, kMaxSpanUs);
    view_.future_us = width / 8;
    view_.past_us = width - view_.future_us;
  }
  if (vm.seek_epoch != view_.seek_epoch) {  // 13.2.10: a chosen EVENTS row moves the window to its time
    view_.seek_epoch = vm.seek_epoch;
    // In REPLAY the replay clock itself moves there and follow keeps the window around it.
    if (vm.seek_us >= 0 && vm.source != ViewSource::REPLAY) seek(view_, vm.seek_us);
  }
  index_.update(*vm.stores, vm.rs);
  const Time t_disp = std::max<Time>(0, vm.t_disp_us);
  view_.recording = vm.source == ViewSource::REPLAY;
  if (investigation) {
    if (investigation->follow_request != follow_request_) {
      follow(view_);
      follow_request_ = investigation->follow_request;
    }
    if (investigation->zoom_interval && investigation->zoom_slot == run_slot) {
      show_interval(investigation->zoom_interval->first, investigation->zoom_interval->second);
      investigation->zoom_interval.reset();
    }
  }
  if (investigation) {
    const auto& record = investigation->selected;
    if (!record || record->slot != run_slot || record->job != selected_job_) copy_.clear();
    selected_job_ = record ? record->job : std::nullopt;
  }
  if (linked_time_) queue_toggle(ctx, *linked_time_);
  else if (ctx.scale >= 2.f) {
    if (ui::ordinary_action("Timeline settings")) ImGui::OpenPopup("##timeline_settings");
    if (ImGui::BeginPopup("##timeline_settings")) {
      tool_line(ctx, gui, t_disp);
      ImGui::EndPopup();
    }
  } else tool_line(ctx, gui, t_disp);
  if (queue_open_ && !ctx.full_timeline) {
    shows_release_span = shows_track_end = false;
    draw_queue(ctx);
    if (!linked_time_) ImGui::PopID();
    return;
  }

  Geometry g;
  g.s = ctx.scale > 0.0f ? ctx.scale : 1.0f;
  g.theme = ctx.theme;
  g.line_h = ImGui::GetTextLineHeight();
  g.label_w = label_width(str);
  const float avail_w = ImGui::GetContentRegionAvail().x;
  const int n_px = std::max(1, static_cast<int>(std::floor(avail_w - g.label_w - ImGui::GetStyle().ScrollbarSize -
                                                           ImGui::GetStyle().ItemSpacing.x)));
  const Window w = window_of(view_, linked_time_.value_or(t_disp));
  g.axis = LaneAxis{ImGui::GetCursorScreenPos().x + g.label_w, n_px, w.t_l, w.t_r};
  g.plan = LanePlanParams{gui.gantt_min_px_per_dwell, std::max<Time>(1, vm.rs->t_d_us),
                          std::max(1.0, std::round(static_cast<double>(g.s)))};  // the 1 px gap, at screen scale
  g.grid = column_grid(w.t_l, w.t_r, n_px);
  g.aggregated = aggregated(w.span(), n_px, g.plan.m_px, g.plan.t_d);
  // Records needed: the window, widened to the column grid when aggregated (column 0 may start before t_L).
  const Time from = g.aggregated ? std::min(w.t_l, g.grid.edge(0)) : w.t_l;
  const Time to = g.aggregated ? std::max(w.t_r, g.grid.edge(g.grid.columns())) : w.t_r;
  build_frame(index_, vm, view_, w, t_disp, from, to, frame_, scratch_, SwitchingLayout::SeparateRow);

  // The window and mode text goes on the tool line when it fits there, else on its own line.
  const float tools_end = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x;
  header_text(ctx, g);
  const float label_x = std::max(ImGui::GetCursorScreenPos().x,
                                 float(g.axis.x0 + g.axis.n_px) - ImGui::CalcTextSize(header_.c_str()).x);
  if (tools_end <= label_x) {
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
  }
  ImGui::SetCursorScreenPos({label_x, ImGui::GetCursorScreenPos().y});
  ImGui::TextUnformatted(header_.c_str());
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    const auto window = str.fmt("panel.gantt.window", {{"t_l", time_readout(g.axis.t_l)}, {"t_r", time_readout(g.axis.t_r)}});
    if (g.aggregated)
      ImGui::SetTooltip("At this zoom each bar adds up the jobs that ran in that interval.\nInterval %s\n%s",
                        exact_time(g.grid.q).c_str(), window.c_str());
    else if (vm.source == ViewSource::REPLAY)
      ImGui::SetTooltip("Jobs after the current-time line are shown from the recording; they have not run yet at the current time.");
    else ImGui::SetTooltip("Job: a request for beam time that the scheduler dispatches.\n%s", window.c_str());
  }
  shows_release_span = shows_track_end = false;
  for (const auto& lane : frame_.lanes) if (lane.kind == LaneKind::TRACK_ROW) {
    shows_release_span |= std::any_of(lane.thin.begin(), lane.thin.end(),
        [&](const ThinBar& bar) { return bar.d >= w.t_l && bar.r < w.t_r; });
    shows_track_end |= std::any_of(vm.ended.begin(), vm.ended.end(),
        [&](const auto& track) { return track.id == lane.track && track.t_us >= w.t_l && track.t_us <= w.t_r; });
  }
  if (!linked_time_) marker_legend(ctx.theme, str, shows_release_span, shows_track_end);
  const float axis_h = g.line_h + 8.0f * g.s;
  time_axis(g, ImGui::GetCursorScreenPos(), axis_h);
  ImGui::Dummy(ImVec2(avail_w, axis_h));
  lanes(ctx, g);
  if (ctx.full_timeline) {
    ImGui::TextWrapped("%s", queue_caption(ctx, queue_at_end(vm)).c_str());
    ImGui::SetItemTooltip("%s", queue_tip(ctx).c_str());
    draw_queue(ctx);
  }
  if (!linked_time_) ImGui::PopID();
}

void GanttPanel::tool_line(PanelContext& ctx, const GuiParams& gui, Time t_disp) {
  const Strings& str = ctx.str;
  ImGui::BeginGroup();
  ImGui::BeginDisabled(queue_open_ && !ctx.full_timeline);
  bool follow_on = view_.follow && (!queue_open_ || ctx.full_timeline);
  if (!ctx.final_timeline && sim::gui::ui::checkbox((std::string(str.tr("panel.gantt.follow")) + "##follow").c_str(), &follow_on)) {
    if (follow_on) {
      follow(view_);
    } else {
      pan(view_, t_disp, 0);  // fixes the window where it is
    }
  }
  if (!ctx.final_timeline) ui::hover_reason(queue_open_ && !ctx.full_timeline ?
      "Close Queued jobs to use the timeline controls." : str.tr("panel.gantt.follow_tip"));
  const ImGuiStyle& st = ImGui::GetStyle();
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  auto beside = [&](float width) {
    if (ImGui::GetItemRectMax().x + st.ItemSpacing.x + width <= right) ImGui::SameLine();
  };
  auto choice = [&](const char* id, const char* caption, const std::array<const char*, 3>& keys, int current) {
    float width = 0.0f;
    for (const auto* key : keys) width = std::max(width, ImGui::CalcTextSize(str.tr(key)).x);
    width += ImGui::GetFrameHeight() + 2.0f * st.FramePadding.x;
    beside(ImGui::CalcTextSize(str.tr(caption)).x + st.ItemSpacing.x + width);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(str.tr(caption));
    ImGui::SetItemTooltip("%s", str.tr(std::string(caption) + "_tip"));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(width);
    if (ui::value_combo(id, str.tr(keys[current]))) {
      for (int i = 0; i < static_cast<int>(keys.size()); ++i) {
        const bool blocked = i == 2 && (!ctx.vm.selection || ctx.vm.selection->tracks.empty());
        ImGui::BeginDisabled(blocked);
        if (ImGui::Selectable(str.tr(keys[i]), i == current)) current = i;
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
          ImGui::SetTooltip("%s", blocked ? "Select a track to show its jobs." : str.tr(std::string(keys[i]) + "_tip"));
      }
      ImGui::EndCombo();
    } else ImGui::SetItemTooltip("%s", str.tr(std::string(keys[current]) + "_tip"));
    return current;
  };
  if (view_.rows == GanttRows::TRACK && (!ctx.vm.selection || ctx.vm.selection->tracks.empty())) view_.rows = GanttRows::KIND;
  view_.rows = static_cast<GanttRows>(choice("##rows", "panel.gantt.rows",
      {"panel.gantt.by_kind", "panel.gantt.by_beam", "panel.gantt.by_track"}, static_cast<int>(view_.rows)));
  const Window w = window_of(view_, t_disp);
  const Time centre = w.t_l + w.span() / 2;
  auto control = [&](const char* label, const char* key) {
    beside(ImGui::CalcTextSize(label, nullptr, true).x + 2.0f * st.FramePadding.x);
    const bool pressed = ui::ordinary_action(label);
    ImGui::SetItemTooltip("%s\n%s", str.tr(key), str.tr(std::string(key) + "_tip"));
    return pressed;
  };
  if (control("Zoom out###zoom_out", "panel.gantt.zoom_out")) zoom(view_, t_disp, centre, -1);
  if (control("Zoom in###zoom_in", "panel.gantt.zoom_in")) zoom(view_, t_disp, centre, 1);
  if (control("Earlier###earlier", "panel.gantt.earlier")) pan(view_, t_disp, -w.span() / 4);
  if (control("Later###later", "panel.gantt.later")) pan(view_, t_disp, w.span() / 4);
  if (control(str.tr("panel.gantt.fit"), "panel.gantt.fit")) fit(view_, gui);
  beside(ImGui::CalcTextSize("Fit full run").x + 2.0f * st.FramePadding.x);
  if (ui::ordinary_action("Fit full run")) show_interval(0, ctx.vm.rs->t_end_us);
  ImGui::SetItemTooltip("Show the complete simulation interval, in seconds.");
  ImGui::EndDisabled();
  ImGui::EndGroup();
  if (queue_open_ && !ctx.full_timeline) ui::hover_reason("Close the queue to use Beam timeline controls.");
  if (!ctx.full_timeline) {
    const auto caption = queue_caption(ctx, queue_at_end(ctx.vm));
    beside(ImGui::CalcTextSize(caption.c_str()).x + ImGui::GetFrameHeight() + 12 * ctx.scale);
    queue_toggle(ctx, t_disp);
  }

}

void GanttPanel::header_text(PanelContext& ctx, const Geometry& g) {
  // Number text changes at most GuiParams::text_refresh_hz (13.3b.7, REQ-GUI-017); a changed mode shows at once.
  const ViewModel& vm = ctx.vm;
  const Strings& str = ctx.str;
  const double hz = vm.gui != nullptr && vm.gui->text_refresh_hz > 0.0 ? vm.gui->text_refresh_hz : 4.0;
  const auto period = static_cast<std::int64_t>(1e6 / hz);
  std::string key = std::to_string(static_cast<int>(g.aggregated)) + ':' + std::to_string(g.grid.q) + ':' +
                    std::to_string(static_cast<int>(view_.rows)) + ':' + std::to_string(frame_.tracks_hidden) + ':' +
                    std::to_string(static_cast<int>(frame_.no_tracks));
  if (key != header_key_ || vm.wall_us - header_wall_ >= period) {
    header_key_ = std::move(key);
    header_wall_ = vm.wall_us;
    header_ = g.aggregated ? str.fmt("panel.gantt.aggregated", {{"q", plain_number(g.grid.q >= 1000 ? std::round(static_cast<double>(g.grid.q) / 1000.) : static_cast<double>(g.grid.q) / 1000.) + " ms"}})
                            : std::string(str.tr("panel.gantt.bars"));
    if (vm.source == ViewSource::REPLAY && !g.aggregated) header_ += " · whole recording";
    if (frame_.no_tracks) {
      header_ += "   ";
      header_ += str.tr("panel.gantt.no_tracks");
    } else if (frame_.tracks_hidden > 0) {
      header_ += "   ";
      header_ += str.fmt("panel.gantt.more_tracks", {{"n", std::to_string(frame_.tracks_hidden)}});
    }
  }
}

void GanttPanel::time_axis(const Geometry& g, ImVec2 top, float h) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const LaneAxis& a = g.axis;
  const float x0 = fx(a.x0);
  const float x1 = fx(a.x0 + a.n_px);
  const float base = top.y + h - 1.0f;
  const ImU32 line = im(axis_color(g.theme));
  const ImU32 text = im(dsp::muted_text(g.theme));
  dl->AddLine(ImVec2(x0, base), ImVec2(x1, base), line);
  const char* unit = "Time (s)";  // the unit of the tick labels (13.4.4: no number without its unit)
  const ImVec2 us = ImGui::CalcTextSize(unit);
  dl->AddText(ImVec2(x0 - us.x - ImGui::GetStyle().ItemSpacing.x, top.y), text, unit);
  const Ticks k = axis_ticks(a.t_l, a.t_r, a.n_px, display::time_tick_spacing * g.s);
  for (int i = 0; i < k.count; ++i) {
    const Time t = k.first + k.step * i;
    const float x = fx(x_of(a, t));
    dl->AddLine(ImVec2(x, base - 4.0f * g.s), ImVec2(x, base), line);
    const std::string s = tick_label(t, k.step);
    const ImVec2 ts = ImGui::CalcTextSize(s.c_str());
    const float lx = std::clamp(x - 0.5f * ts.x, x0, std::max(x0, x1 - ts.x));
    dl->AddText(ImVec2(lx, top.y), text, s.c_str());
  }
  const float xd = fx(x_of(a, frame_.t_disp));
  if (xd >= x0 && xd <= x1) {  // display time: a mark on the axis and a line through the lanes
    const float r = 4.0f * g.s;
    dl->AddTriangleFilled(ImVec2(xd - r, base - r), ImVec2(xd + r, base - r), ImVec2(xd, base),
                          im(dsp::body_text(g.theme)));
  }
}

std::optional<JobId> GanttPanel::job_id(const ItemRef& ref, const ViewModel& vm) const {
  switch (ref.source) {
    case ItemRef::Source::LOOK: return index_.looks()[ref.index].job;
    case ItemRef::Source::RUNNING: return vm.beam->running.job.id;
    case ItemRef::Source::QUEUE: return vm.unstarted[ref.index].id;
    default: return {};
  }
}

std::optional<ItemRef> GanttPanel::adjacent_job(const ViewModel& vm, bool forward) const {
  std::optional<ItemRef> next;
  std::optional<JobId> best;
  const auto consider = [&](ItemRef ref) {
    const auto id = job_id(ref, vm);
    if (!id || (selected_job_ && (forward ? *id <= *selected_job_ : *id >= *selected_job_))) return;
    // A recording also draws the looks of jobs that are requested only after the display time.
    if (requested_later(ref)) return;
    if (!best || (forward ? *id < *best : *id > *best)) {
      best = id;
      next = ref;
    }
  };
  for (const auto& ref : frame_.refs) consider(ref);
  for (const auto& row : frame_.queue) consider({ItemRef::Source::QUEUE, row.job});
  if (next) next = present_ref(vm, *best, *next);
  return next;
}

void GanttPanel::lanes(PanelContext& ctx, const Geometry& g) {
  const ViewModel& vm = ctx.vm;
  const float available = std::max(1.f, ImGui::GetContentRegionAvail().y * (ctx.full_timeline ? .55f : 1.f));
  const auto normal_height = lane_height(g.line_h, g.s);
  const float kind_height = std::clamp(std::floor(available / std::max<std::size_t>(1, frame_.lanes.size())), 14.f * g.s, ctx.full_timeline ? std::max(available, normal_height) : normal_height);
  const float row_height = normal_height + (view_.rows == GanttRows::TRACK ? std::round(9.f * g.s) : 0.f);
  float avail_h = available;
  if (view_.rows == GanttRows::TRACK)
    avail_h = std::min(available, std::max(row_height, std::floor(available / row_height) * row_height));
  else if (linked_time_ && view_.rows == GanttRows::KIND)
    avail_h = std::min(kind_height * static_cast<float>(frame_.lanes.size()), std::floor(available / kind_height) * kind_height);
  avail_h = std::max(1.f, avail_h);
  ImGui::BeginChild("##gantt_lanes", ImVec2(0.0f, avail_h), ImGuiChildFlags_None);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImVec2 o = ImGui::GetCursorScreenPos();
  Geometry gl = g;
  gl.axis.x0 = o.x + g.label_w;  // the child has no padding, so this equals the axis above
  auto lay = lay_out(view_.rows, frame_.lanes.size(), 0, false, gl.line_h, g.s, kind_height);
  if (view_.rows == GanttRows::BEAM && gl.aggregated && lay.lanes.size() == 1) {
    auto& beam = lay.lanes.front();
    beam.bar_y1 = std::min(beam.bar_y1, beam.bar_y0 + std::max(7.f * gl.line_h, avail_h - beam.bar_y0 - 2.f));
    beam.y1 = beam.bar_y1 + 2.f;
    lay.queue_y0 = beam.y1;
  }
  if (view_.rows == GanttRows::TRACK && lay.lanes.size() == 1 && !linked_time_) {
    auto& track = lay.lanes.front();
    const float spare = std::max(0.f, avail_h - track.y1);
    track.bar_y1 += spare;
    track.thin_y0 += spare;
    track.thin_y1 += spare;
    track.y1 += spare;
    lay.queue_y0 = track.y1;
  }
  lay.height = lay.queue_y0;
  const float width = g.label_w + static_cast<float>(gl.axis.n_px);
  ImGui::InvisibleButton("##gantt_plot", ImVec2(width, std::max(lay.height, 1.0f)));
  const bool hovered = ImGui::IsItemHovered();
  const ImGuiIO& io = ImGui::GetIO();
  const ImVec2 mouse = io.MousePos;
  const float x0 = fx(gl.axis.x0);
  const float x1 = x0 + static_cast<float>(gl.axis.n_px);
  const bool in_plot = hovered && mouse.x >= x0 && mouse.x < x1;
  const float my = mouse.y - o.y;
  const int hover_lane = in_plot ? lane_at(lay, my) : -1;

  // Background, lane separators and the tick grid.
  const ImU32 sep = im(axis_color(g.theme), 0.6);
  const ImU32 grid = im(axis_color(g.theme), 0.18);
  dl->AddRectFilled(ImVec2(x0, o.y), ImVec2(x1, o.y + lay.height), im(dsp::plot_background(g.theme)));
  const Ticks k = axis_ticks(gl.axis.t_l, gl.axis.t_r, gl.axis.n_px, display::time_tick_spacing * g.s);
  for (int i = 0; i < k.count; ++i) {
    const float x = fx(x_of(gl.axis, k.first + k.step * i));
    dl->AddLine(ImVec2(x, o.y), ImVec2(x, o.y + lay.height), grid);
  }
  for (const LaneGeom& lg : lay.lanes) {
    dl->AddLine(ImVec2(o.x, o.y + lg.y1 - 0.5f), ImVec2(x1, o.y + lg.y1 - 0.5f), sep);
  }

  Hit hit;
  for (std::size_t i = 0; i < frame_.lanes.size(); ++i) {
    lane(ctx, gl, dl, o, lay.lanes[i], i, static_cast<int>(i) == hover_lane, mouse, hit);
  }
  if (investigation && investigation->selected) {
    const auto& selected = *investigation->selected;
    if (selected.interval) {
      const float a = std::clamp(fx(x_of(gl.axis, selected.interval->first)), x0, x1);
      const float b = std::clamp(fx(x_of(gl.axis, selected.interval->second)), x0, x1);
      if (a < b) dl->AddRect({a,o.y}, {std::max(a+2,b),o.y+lay.height}, ImGui::GetColorU32(ImGuiCol_PlotHistogram), 0.0f, 2.0f * g.s);
    }
    if (selected.title == "Event details") {
      const float x = fx(x_of(gl.axis, selected.inspected));
      if (x >= x0 && x <= x1) {
        dsp::draw_dotted_line(dl, {x,o.y}, {x,o.y+lay.height}, ImGui::GetColorU32(ImGuiCol_TabSelectedOverline), 2*g.s);
        if (hovered && std::abs(mouse.x - x) < 3*g.s)
          ImGui::SetTooltip("Selected: %s, %s", selected.outcome.c_str(), time_readout(selected.inspected).c_str());
      }
    }
  }

  // Display time line through every lane.
  const float xd = fx(x_of(gl.axis, frame_.t_disp));
  if (xd >= x0 && xd <= x1) dl->AddLine(ImVec2(xd, o.y), ImVec2(xd, o.y + lay.height), im(dsp::body_text(g.theme)));

  // Interaction: hover read-out and copy, click to select, drag to move the window, Ctrl+wheel to zoom.
  const bool keyboard = ImGui::IsWindowFocused(linked_time_ ? ImGuiFocusedFlags_ChildWindows : ImGuiFocusedFlags_RootAndChildWindows) && !io.WantTextInput;
  const bool previous = keyboard && ImGui::IsKeyChordPressed(ImGuiKey_LeftBracket);
  const bool next = keyboard && ImGui::IsKeyChordPressed(ImGuiKey_RightBracket);
  bool key_pick = false;
  if (investigation && (previous || next) && !io.WantTextInput &&
      ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    if (auto ref = adjacent_job(vm, next)) {
      hit = {true, static_cast<std::uint32_t>(frame_.refs.size())};
      frame_.refs.push_back(*ref);
      key_pick = true;
    }
  }
  if (hit.any && hit.column) {
    // The pointer is on the sum of an interval. The job named beside it is shown as it is at the display time.
    ItemRef& ref = frame_.refs[hit.ref];
    if (requested_later(ref)) hit.any = false;  // keep the column and its totals
    else if (const auto id = job_id(ref, vm)) ref = present_ref(vm, *id, ref);
  }
  readout_of(vm, hit);
  if (hovered && (!readout_.empty() || hit.column)) tooltip(ctx, hit);
  if (ImGui::IsItemActivated()) {
    dragged_ = false;
    drag_us_ = 0.0;
  }
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f * g.s)) {
    dragged_ = true;
    drag_us_ -= static_cast<double>(io.MouseDelta.x) * static_cast<double>(gl.axis.t_r - gl.axis.t_l) /
                static_cast<double>(gl.axis.n_px);
    const auto d = static_cast<Time>(std::trunc(drag_us_));
    if (d != 0) {
      pan(view_, frame_.t_disp, d);
      drag_us_ -= static_cast<double>(d);
    }
  }
  const bool picked = key_pick || (ImGui::IsItemDeactivated() && !dragged_);
  if (picked && (hit.any || hit.column)) {
    if (ctx.navigation) ctx.navigation->remember_location();
    copy_ = hit.column ? std::string() : readout_copy_text(readout_);
    copy_analyst_ = vm.truth_shown && readout_title_ == "events.csv";
  }
  if (picked) selected_job_ = hit.any && !hit.column ? job_id(frame_.refs[hit.ref], vm) : std::nullopt;
  if (picked && investigation && (hit.any || hit.column)) {
    InspectedRecord record;
    record.inspected = frame_.t_disp;
    record.slot = run_slot;
    if (hit.any) {
      record.track = track_of(vm, hit.ref);
      const auto source = frame_.refs[hit.ref].source;
      const bool job = source == ItemRef::Source::LOOK || source == ItemRef::Source::RUNNING ||
                       source == ItemRef::Source::QUEUE;
      record.title = job ? "Job details" : "Event details";
      record.job = job_id(frame_.refs[hit.ref], vm);
      record.analyst = !job && vm.truth_shown;
      const auto index = frame_.refs[hit.ref].index;
      switch (source) {
        case ItemRef::Source::LOOK: record.record_row = std::pair{Ring::LOOK, index_.looks()[index].seq}; break;
        case ItemRef::Source::STOP: record.record_row = std::pair{Ring::EVENT, index_.stops()[index].seq}; break;
        case ItemRef::Source::BLOCK: record.record_row = std::pair{Ring::EVENT, index_.blocks()[index].seq}; break;
        case ItemRef::Source::DECISION: record.record_row = std::pair{Ring::EVENT, index_.decisions()[index].seq}; break;
        default: break;
      }
      if (source == ItemRef::Source::LOOK) {
        const auto& look = index_.looks()[index];
        record.outcome = ctx.str.tr(look.dropped() ? dropped_job_key(look) : deadline_outcome(look));
        if (look.dropped() && look.t_term != kNoTimeUs)
          record.fields.push_back({"t_term_us", std::to_string(look.t_term), "µs"});
      }
      else if (source == ItemRef::Source::QUEUE)
        record.outcome = vm.unstarted[index].release_us > record.inspected ? "Not released yet" : "Waiting";
      else if (job) record.outcome = "Running";
      if (source == ItemRef::Source::QUEUE) record.note = job_note(ctx, vm.unstarted[index]);
      else if (source == ItemRef::Source::RUNNING) record.note = job_note(ctx, vm.beam->running.job);
      for (const auto& row : readout_.rows) {
        const std::string name = row.name == "end_us" && source == ItemRef::Source::RUNNING ?
                                     "planned_end_us" : std::string(row.name);
        const auto* look = source == ItemRef::Source::LOOK ? &index_.looks()[index] : nullptr;
        record.fields.push_back(inspection_field(name, row, look, ctx.str));
      }
      if (source == ItemRef::Source::LOOK || source == ItemRef::Source::RUNNING) {
        const auto ref = frame_.refs[hit.ref].index;
        const Time start = source == ItemRef::Source::LOOK ? index_.looks()[ref].start : vm.beam->running.job.start_us;
        const Time release = source == ItemRef::Source::LOOK ? index_.looks()[ref].release : vm.beam->running.job.release_us;
        if (start >= 0 && release >= 0)
          record.fields.push_back({"wait_us", std::to_string(start - release), "µs"});
      }
    }
    if (hit.column) {
      InspectedRecord interval;
      interval.title = "Interval totals";
      interval.inspected = frame_.t_disp;
      interval.slot = run_slot;
      interval.interval = std::pair{hit.col.a, hit.col.b};
      copy_ = "[" + std::to_string(hit.col.a) + ", " + std::to_string(hit.col.b) + ") µs";
      const auto totals = interval_totals(index_, vm, {hit.col.a, hit.col.b});
      const auto span = hit.col.b - hit.col.a;
      Time cumulative = 0;
      auto add_lane = [&](std::string name, Time us) {
        // Round adjacent boundaries together so the displayed row durations sum to the heading.
        const auto before = (cumulative + 500) / 1000;
        cumulative += us;
        const auto shown = span < 1000000 || us < 1000 ? us : ((cumulative + 500) / 1000 - before) * 1000;
        interval.fields.push_back({std::move(name), interval_duration(shown, span), "", std::to_string(us), false, false, {}, "µs"});
      };
      for (std::size_t i = 0; i < kKindLanes.size(); ++i)
        add_lane(std::string(lane_token(kKindLanes[i])), totals.lanes[i]);
      if (totals.idle) add_lane("Idle", *totals.idle);
      else {
        auto missing = missing_readout(totals.beyond_record ?
            ctx.str.tr("panel.gantt.idle_unrecorded") :
            "Idle requires a fully elapsed interval with non-overlapping recorded antenna activity.");
        interval.fields.push_back({"Idle", missing.value, {}, std::nullopt, false, false, {}, {}, missing.hint});
      }
      investigation->select(std::move(interval));
      if (record.job) investigation->nearby = std::move(record);
      ctx.actions.set_selection({}, {});
    } else investigation->select(std::move(record));
  }
  if (picked && hit.any && !hit.column) {
    if (const TrackId t = track_of(vm, hit.ref); t != 0) {
      std::vector<TrackId> sel = vm.selection != nullptr ? vm.selection->tracks : std::vector<TrackId>{};
      const auto it = std::find(sel.begin(), sel.end(), t);
      // Ctrl+click toggles membership in the selection.
      if (io.KeyCtrl) {
        if (it == sel.end()) {
          sel.push_back(t);
        } else {
          sel.erase(it);
        }
      } else {
        sel.assign(1, t);
      }
      ctx.actions.set_selection(std::move(sel), {});
    } else ctx.actions.set_selection({}, {});
  }
  if (hovered && io.KeyCtrl && io.MouseWheel != 0.0f) {
    // 13.2.7: Ctrl+wheel and the - / + buttons zoom.
    ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);  // the wheel zooms instead of scrolling the lanes
    zoom(view_, frame_.t_disp, t_at(gl.axis, mouse.x), io.MouseWheel > 0.0f ? 1 : -1);
  }
  ImGui::EndChild();
}

void GanttPanel::lane(PanelContext& ctx, const Geometry& g, ImDrawList* dl, ImVec2 o, const LaneGeom& lg,
                      std::size_t i, bool hovered, ImVec2 mouse, Hit& hit) {
  const ViewModel& vm = ctx.vm;
  const Lane& l = frame_.lanes[i];
  const float x0 = fx(g.axis.x0);
  const float x1 = x0 + static_cast<float>(g.axis.n_px);
  const float by0 = o.y + lg.bar_y0;
  const float by1 = o.y + lg.bar_y1;
  const ImU32 text = im(dsp::body_text(g.theme));
  const ImU32 muted = im(dsp::muted_text(g.theme));
  const bool beam_bands = l.kind == LaneKind::BEAM && g.aggregated;
  // Label column: the lane name; in BEAM aggregated display instead the names of the eight kind bands, so the kind
  // is read by position as well as by colour (13.2.7, G6). The row mode shows that it is the beam lane.
  // The two stop categories share one visual band. Switching stays distinct from a stop.
  constexpr std::array<int, kBarKindCount> band_of{3, 1, 2, 0, 4, 5, 6};
  constexpr std::array band_names{"Search", "Start tracks", "Confirm tracks", "Track", "Decision holds", "Reserved", "Switching"};
  const float band_height = (lg.bar_y1 - lg.bar_y0) / static_cast<float>(band_names.size());
  if (beam_bands) {
    for (std::size_t band = 0; band < band_names.size(); ++band) {
      const float y = by0 + static_cast<float>(band) * band_height + .5f * (band_height - ImGui::GetTextLineHeight());
      dl->AddText({o.x + ImGui::GetStyle().ItemSpacing.x, y}, muted, band_names[band]);
      const float edge = by0 + (band + 1) * band_height;
      dl->AddLine({o.x, edge}, {x1, edge}, im(axis_color(g.theme), 0.6));
    }
  } else {
    auto name = label(ctx.str, l);
    if (l.kind == LaneKind::TRACK_ROW) {
      if (auto target = lane_targets.find(l.track); target != lane_targets.end()) name += " · " + target->second;
    }
    dl->AddText(ImVec2(o.x + ImGui::GetStyle().ItemSpacing.x, o.y + lg.y0), text, name.c_str());
    if (l.kind == LaneKind::SWITCH && ImGui::IsWindowHovered() &&
        ImGui::IsMouseHoveringRect({o.x, o.y + lg.y0}, {x0, o.y + lg.y1}))
      ImGui::SetTooltip("%s", ctx.str.tr("panel.gantt.lane.switch_tip"));
  }
  dl->PushClipRect(ImVec2(x0, o.y + lg.y0), ImVec2(x1, o.y + lg.y1), true);
  plan_lane(g.axis, l.segs, g.plan, true, plan_);
  const auto& looks = index_.looks();
  if (plan_.aggregated) {
    // Algorithm 13.2: stacked column (KIND, TRACK rows) or fixed kind bands (BEAM), heights occ[k] / q.
    const auto q = static_cast<double>(plan_.grid.q);
    for (const ColumnDraw& c : plan_.columns) {
      const float xa = fx(c.x_a);
      const float xb = fx(c.x_b);
      if (beam_bands) {
        for (std::size_t k = 0; k < kBarKindCount; ++k) {
          if (c.occ[k] == 0) continue;
          const float bh = band_height;
          const float b0 = by0 + band_of[k] * bh;
          const float h = std::min(bh, std::max(1.f * g.s, bh * fx(static_cast<double>(c.occ[k]) / q)));
          draw_column_part(dl, ImVec2(xa, b0 + bh - h), ImVec2(xb, b0 + bh), static_cast<TimelineMark>(k), g.theme);
        }
        continue;
      }
      float y = by1;
      for (std::size_t k = 0; k < kBarKindCount; ++k) {
        if (c.occ[k] == 0) continue;
        const float h = std::min(y - by0, std::max(g.s, (by1 - by0) * fx(static_cast<double>(c.occ[k]) / q)));
        draw_column_part(dl, ImVec2(xa, y - h), ImVec2(xb, y), static_cast<TimelineMark>(k), g.theme);
        y -= h;
      }
    }
  } else {
    const Selection* sel = vm.selection;
    for (const BarDraw& b : plan_.bars) {
      const Segment& sg = l.segs[b.seg];
      const ImVec2 a(fx(b.x_a), by0);
      const ImVec2 z(std::max(fx(b.x_b), a.x + 2 * g.s), by1);
      dsp::draw_timeline_bar(dl, a, z, sg.kind, g.theme);
      const dsp::TimelineStyle& st = dsp::timeline_style(sg.kind);
      dsp::draw_bar_letter(dl, a, z, st.letter, st.color);
      const ItemRef& r = frame_.refs[l.seg_ref[b.seg]];
      if (selected_job_ && job_id(r, vm) == selected_job_) {
        const auto ink = ImGui::GetColorU32(ImGuiCol_PlotHistogram);
        dl->AddRect({a.x-1, a.y-1}, {std::max(z.x, a.x+2)+1, z.y+1}, ink, 0.0f, 2.0f * g.s);
        dl->AddTriangleFilled({a.x, by0}, {a.x-3*g.s, by0-3*g.s}, {a.x+3*g.s, by0-3*g.s}, ink);
      }
      if (r.source != ItemRef::Source::LOOK || sg.kind == TimelineMark::SWITCH) continue;
      const LookRec& lr = looks[r.index];
      if (lr.late()) dsp::draw_timeline_bar(dl, a, z, TimelineMark::LATE, g.theme);  // 2 px VERMILLION outline
      // Underline selected tracks so the outline can still indicate a running look.
      if (sel != nullptr && lr.track != 0 && sel->has_track(lr.track)) {
        dl->AddRectFilled(ImVec2(a.x, by1 + 0.5f), ImVec2(z.x, by1 + 0.5f + 2.0f * g.s), im(mark_color(g.theme)));
      }
    }
  }
  // The running look: white outline over its extent and the edges of the dwells started so far.
  if (static_cast<int>(i) == frame_.running_lane && vm.beam != nullptr) {
    Time s = std::numeric_limits<Time>::max();
    Time e = std::numeric_limits<Time>::min();
    for (std::size_t k = 0; k < l.segs.size(); ++k) {
      if (frame_.refs[l.seg_ref[k]].source != ItemRef::Source::RUNNING) continue;
      s = std::min(s, l.segs[k].s);
      e = std::max(e, l.segs[k].e);
    }
    if (s < e && e > g.axis.t_l && s < g.axis.t_r) {
      float xa = fx(x_of(g.axis, std::max(s, g.axis.t_l)));
      float xb = fx(x_of(g.axis, std::min(e, g.axis.t_r)));
      if (xb - xa < 3.0f * g.s) xb = xa + 3.0f * g.s;
      dl->AddRect(ImVec2(xa, by0), ImVec2(xb, by1), im(mark_color(g.theme)), 0.0f, ImDrawFlags_None, 2.0f * g.s);
      dwell_edges(vm.beam->running, vm.rs->t_sw_us, frame_.t_disp, edges_);
      for (const Time t : edges_) {
        if (t <= g.axis.t_l || t >= g.axis.t_r) continue;
        const float x = fx(x_of(g.axis, t));
        dl->AddLine(ImVec2(x, by0), ImVec2(x, by1), im(mark_color(g.theme)));
      }
    }
  }
  // TRACK rows: release-deadline bars with r_J and d_J marks.
  if (!l.thin.empty()) {
    const float ty0 = o.y + lg.thin_y0;
    const float ty1 = o.y + lg.thin_y1;
    const float r = 0.5f * (ty1 - ty0) - 1.0f;
    for (const ThinBar& tb : l.thin) {
      if (tb.d < g.axis.t_l || tb.r >= g.axis.t_r) continue;
      const float xa = fx(x_of(g.axis, std::max(tb.r, g.axis.t_l)));
      const float xb = std::max(xa + 1.0f, fx(x_of(g.axis, std::min(tb.d, g.axis.t_r))));
      dsp::draw_release_span(dl, {xa, ty0}, {xb, ty1}, g.theme, tb.r >= g.axis.t_l, tb.d <= g.axis.t_r);
      if (hovered && !hit.any && mouse.y >= ty0 && mouse.y < ty1 && mouse.x >= xa - r && mouse.x <= xb + r) {
        hit.any = true;
        hit.ref = tb.ref;
      }
    }
  }
  const float marker_half = std::max(5.0f * g.s, 0.5f * (lg.band_y1 - lg.band_y0));
  const float marker_y = o.y + lg.band_y0 + marker_half;
  if (l.kind == LaneKind::TRACK_ROW) {
    for (const auto& track : vm.ended) {
      if (track.id != l.track || track.t_us < g.axis.t_l || track.t_us > g.axis.t_r) continue;
      const ImVec2 pos{fx(x_of(g.axis, track.t_us)), (by0 + by1) * .5f};
      dsp::draw_track_symbol(dl, pos, dsp::TrackGlyph::ENDED, {g.theme, 4.f * g.s, g.s, false}, false);
      if (hovered && std::abs(mouse.x-pos.x) <= 5*g.s && std::abs(mouse.y-pos.y) <= 5*g.s)
        ImGui::SetTooltip("Track %u ended at %s", unsigned(track.id), time_readout(track.t_us).c_str());
    }
  }
  const float ended_y = beam_bands ? by0 + 3.5f * band_height : marker_y;
  markers(ctx, g, dl, l, marker_y, ended_y, marker_half, hovered, mouse, hit);
  dl->PopClipRect();

  // Hover on the bar area: the bar under the mouse (single bars), or the look nearest the mouse time and the column
  // numerators (aggregated).
  if (!hovered || hit.any || mouse.y < o.y + lg.bar_y0 || mouse.y >= o.y + lg.bar_y1) return;
  if (plan_.aggregated) {
    const Time t = t_at(g.axis, mouse.x);
    if (const int k = pick_segment(l.segs, t, plan_.grid.q); k >= 0) {
      hit.any = true;
      hit.ref = l.seg_ref[static_cast<std::size_t>(k)];
    }
    const Time col = plan_.grid.column_of(t);
    if (col >= 0 && col < plan_.grid.columns()) {
      hit.column = true;
      hit.col = column_readout(plan_.grid, static_cast<int>(col), plan_.occ[static_cast<std::size_t>(col)]);
    }
    return;
  }
  for (const BarDraw& b : plan_.bars) {
    if (mouse.x >= b.x_a - 1.0 && mouse.x < b.x_b + 1.0) {
      hit.any = true;
      hit.ref = l.seg_ref[b.seg];
    }
  }
}

void GanttPanel::markers(PanelContext& ctx, const Geometry& g, ImDrawList* dl, const Lane& l, float y_mid,
                         float ended_y, float half_h, bool hovered, ImVec2 mouse, Hit& hit) {
  const ViewModel& vm = ctx.vm;
  bin_markers(g.axis, l.markers, marks_);
  const float r = std::max(2.0f, std::min(kMarkerRadiusPx * g.s, half_h - 1.0f));  // markers fit the band
  const ImU32 text = im(dsp::body_text(g.theme));
  const auto& looks = index_.looks();
  const bool track_rows = view_.rows == GanttRows::TRACK;
  float label_end = -std::numeric_limits<float>::infinity();
  for (const MarkerDraw& m : marks_) {
    const ItemRef& ref = frame_.refs[m.ref];
    const bool track_end = m.mark == TimelineMark::DISCARD && ref.source == ItemRef::Source::LOOK &&
                           vm.stores && vm.stores->strings.text(looks[ref.index].end_cause) == "TRACK_END";
    const ImVec2 c(fx(m.x), track_end ? ended_y : y_mid);
    float right = c.x + r;
    std::string lbl;
    switch (m.mark) {
      case TimelineMark::LATE: {  // "!" in a 2 px VERMILLION box (the letter in a text colour, 13.4.3 rule 1)
        // Draw the late marker above the bar so it remains visible even on a narrow bar.
        dsp::draw_timeline_marker(dl, c, m.mark, r, g.theme);
        right = c.x + r;
        if (track_rows && m.count == 1 && ref.source == ItemRef::Source::LOOK) {  // lateness L_J in ms (TRACK rows)
          lbl = dsp::txt_ms(looks[ref.index].lateness) + " ms";
        }
        break;
      }
      case TimelineMark::CLAMP: {
        // Dotted line from r^req_J to r_J.
        Time requested = kNoTimeUs;
        Time release = kNoTimeUs;
        if (ref.source == ItemRef::Source::LOOK) {
          requested = looks[ref.index].release_req;
          release = looks[ref.index].release;
        } else if (ref.source == ItemRef::Source::QUEUE || ref.source == ItemRef::Source::RUNNING) {
          const JobRow& job = ref.source == ItemRef::Source::QUEUE ? vm.unstarted[ref.index] : vm.beam->running.job;
          requested = job.release_req_us;
          release = job.release_us;
        }
        if (requested != kNoTimeUs && requested != release) {
          const ImVec2 from(fx(x_of(g.axis, requested)), c.y);
          dsp::draw_dotted_line(dl, from, c, im(Color::REDDISH_PURPLE), 1.0f);
        }
        dsp::draw_timeline_marker(dl, c, m.mark, r, g.theme);
        break;
      }
      case TimelineMark::DISCARD: {
        dsp::draw_timeline_marker(dl, c, m.mark, r, g.theme);
        if (ref.source == ItemRef::Source::LOOK && vm.stores != nullptr) {  // Display the recorded job-end reason.
          const Cell cause = looks[ref.index].end_cause;
          if (!cell_empty(cause)) {
            const auto token = vm.stores->strings.text(cause);
            const auto described = outcome_text(token);
            if (token != "TRACK_END") lbl = described.recognized ? described.name : readable_token(token);
          }
        }
        break;
      }
      default:
        dsp::draw_timeline_marker(dl, c, m.mark, r, g.theme);
        break;
    }
    if (m.count > 1) {
      if (!lbl.empty()) lbl += ' ';
      lbl += "\xC3\x97" + std::to_string(m.count);  // "×n": markers in this pixel column (13.5.2)
    }
    if (!lbl.empty()) {
      const ImVec2 ts = ImGui::CalcTextSize(lbl.c_str());
      const float lx = right + 2.0f * g.s;
      if (lx > label_end) {  // labels never overlap; a covered one is left out
        dl->AddText(ImVec2(lx, c.y - 0.5f * ts.y), text, lbl.c_str());
        label_end = lx + ts.x + 2.0f * g.s;
      }
    }
    if (hovered && !hit.any && std::fabs(mouse.y - c.y) <= half_h + 1.0f &&
        std::fabs(mouse.x - c.x) <= right - c.x + 1.0f) {
      hit.any = true;
      hit.ref = m.ref;
      hit.mark = m.mark;

    }
  }
}

void GanttPanel::queue_toggle(const PanelContext& ctx, Time now) {
  const auto caption = queue_caption(ctx, ctx.final_timeline || queue_at_end(ctx.vm)) + "###queue";
  const bool was_open = queue_open_;
  ImGui::SetNextItemOpen(was_open, ImGuiCond_Always);
  queue_open_ = ImGui::TreeNodeEx(caption.c_str(), ImGuiTreeNodeFlags_NoTreePushOnOpen);
  ImGui::SetItemTooltip("%s", queue_tip(ctx).c_str());
  if (queue_open_ && !was_open) {
    queue_window_ = window_of(view_, now);
    copy_.clear();
  }
  if (was_open && !queue_open_ && window_of(view_, now).t_l != queue_window_.t_l)
    show_interval(queue_window_.t_l, queue_window_.t_r);
}

void GanttPanel::draw_queue(PanelContext& ctx) {
  const auto& vm = ctx.vm;
  const std::array keys{"panel.gantt.order.release", "panel.gantt.order.deadline", "panel.gantt.order.job_id"};
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted("Display order");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(ImGui::CalcTextSize("Release time").x + 2 * ImGui::GetFrameHeight());
  if (ui::value_combo("##display_order", ctx.str.tr(keys[static_cast<int>(view_.order)]))) {
    for (int i = 0; i < 3; ++i) {
      if (ImGui::Selectable(ctx.str.tr(keys[i]), i == static_cast<int>(view_.order))) view_.order = static_cast<QueueOrder>(i);
      ImGui::SetItemTooltip("%s", ctx.str.tr(std::string(keys[i]) + "_tip"));
    }
    ImGui::EndCombo();
  }
  ImGui::SetItemTooltip("Choose how waiting jobs are listed. Display order does not affect dispatch.");
  sort_queue(vm.unstarted, view_.order, scratch_.order);
  const auto available = scratch_.order.size();
  if (!vm.waiting_recorded)
    ImGui::TextWrapped("%s", ctx.str.fmt("panel.gantt.queue_unrecorded", {{"level", vm.rs->log_level}}).c_str());
  if (!available) {
    if (vm.waiting_recorded) ImGui::TextUnformatted("None");
    return;
  }
  if (!ImGui::BeginTable("queue_jobs", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY,
                         {0, ui::table_height(static_cast<int>(available))})) return;
  ImGui::TableSetupScrollFreeze(0,1);
  for (const char* name : {"Job ID", "Job kind", "Track ID", ctx.str.tr("panel.gantt.queue_release"), "Deadline (s)"})
    ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthFixed);
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (int column = 0; column < 5; ++column) {
    ImGui::TableSetColumnIndex(column);
    ImGui::TableHeader(ImGui::TableGetColumnName(column));
    if (column == 3) ImGui::SetItemTooltip("%s %s", ctx.str.tr("panel.gantt.release_tip"), ctx.str.tr("panel.gantt.lane.queue_tip"));
  }
  ImGuiListClipper clip; clip.Begin(static_cast<int>(available));
  while (clip.Step()) for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
    const auto& job = vm.unstarted[scratch_.order[i]];
    ImGui::TableNextColumn();
    const auto id = std::to_string(job.id);

    if (ImGui::Selectable(id.c_str(), selected_job_ == job.id, ImGuiSelectableFlags_SpanAllColumns)) {
      if (ctx.navigation) ctx.navigation->remember_location();
      selected_job_ = job.id;
      job_readout(job, vm.rs->t_sw_us, readout_);
      copy_ = readout_copy_text(readout_);
      copy_analyst_ = false;
      if (investigation) {
        InspectedRecord record;
        record.title = "Job details"; record.job = job.id; record.track = job.track;
        record.slot = run_slot; record.inspected = vm.t_disp_us;
        record.outcome = job.release_us > record.inspected ? "Not released yet" : "Waiting";
        record.note = job_note(ctx, job);
        for (const auto& row : readout_.rows) record.fields.push_back(inspection_field(row.name, row, nullptr, ctx.str));
        investigation->select(std::move(record));
      }
      ctx.actions.set_selection(job.track ? std::vector<TrackId>{job.track} : std::vector<TrackId>{}, {});
    }
    ImGui::TableNextColumn();
    const auto kind = variant_text(to_token(job.kind));
    ImGui::TextUnformatted(kind.name);
    ImGui::SetItemTooltip("%s", kind.tooltip);
    ImGui::TableNextColumn();
    const auto track = job.track ? std::to_string(job.track) : "—";

    ImGui::TextUnformatted(track.c_str());
    for (Time time : {job.release_us, job.deadline_us}) {
      ImGui::TableNextColumn();
      auto value = time == kNoTimeUs ? std::string("—") : time_readout(time);
      if (time != kNoTimeUs) value.resize(value.size() - 2);

      ImGui::TextUnformatted(value.c_str());
    }
  }
  ImGui::EndTable();
}

TrackId GanttPanel::track_of(const ViewModel& vm, std::uint32_t ref) const {
  if (ref >= frame_.refs.size()) return 0;
  const ItemRef& r = frame_.refs[ref];
  switch (r.source) {
    case ItemRef::Source::LOOK: return index_.looks()[r.index].track;
    case ItemRef::Source::RUNNING: return vm.beam != nullptr ? vm.beam->running.job.track : 0;
    case ItemRef::Source::QUEUE: return r.index < vm.unstarted.size() ? vm.unstarted[r.index].track : 0;
    default: return 0;
  }
}

void GanttPanel::readout_of(const ViewModel& vm, const Hit& hit) {
  readout_.clear();
  readout_title_.clear();
  if (!hit.any || hit.ref >= frame_.refs.size() || vm.stores == nullptr) return;
  const ItemRef& r = frame_.refs[hit.ref];
  const StringTable& strings = vm.stores->strings;
  switch (r.source) {
    case ItemRef::Source::LOOK:
      look_readout(index_.looks()[r.index], strings, readout_);
      readout_title_ = "looks.csv";
      break;
    case ItemRef::Source::RUNNING:
      if (vm.beam != nullptr) job_readout(vm.beam->running.job, vm.rs->t_sw_us, readout_);
      break;
    case ItemRef::Source::QUEUE:
      if (r.index < vm.unstarted.size()) job_readout(vm.unstarted[r.index], vm.rs->t_sw_us, readout_);
      break;
    case ItemRef::Source::STOP:
      event_readout(index_.stops()[r.index].row, strings,
                    event_blank_mask(index_.stops()[r.index].row, strings, vm.truth_shown), readout_);
      readout_title_ = "events.csv";
      break;
    case ItemRef::Source::BLOCK:
      event_readout(index_.blocks()[r.index].row, strings,
                    event_blank_mask(index_.blocks()[r.index].row, strings, vm.truth_shown), readout_);
      readout_title_ = "events.csv";
      break;
    case ItemRef::Source::DECISION:
      event_readout(index_.decisions()[r.index].row, strings,
                    event_blank_mask(index_.decisions()[r.index].row, strings, vm.truth_shown), readout_);
      readout_title_ = "events.csv";
      break;
  }
}

void GanttPanel::tooltip(PanelContext& ctx, const Hit& hit) {
  const Strings& str = ctx.str;
  ImGui::BeginTooltip();
  if (hit.any && hit.ref < frame_.refs.size()) {
    if (hit.mark) {
      const float r = ImGui::GetTextLineHeight() * .28f;
      const auto pos = ImGui::GetCursorScreenPos();
      dsp::draw_timeline_marker(ImGui::GetWindowDrawList(), {pos.x + r, pos.y + ImGui::GetTextLineHeight() * .5f}, *hit.mark, r, ctx.theme);
      ImGui::Dummy({2*r, ImGui::GetTextLineHeight()});
      ImGui::SameLine();
    }
    const ItemRef ref = frame_.refs[hit.ref];
    const ItemRef::Source src = ref.source;
    if (src == ItemRef::Source::LOOK) {
      const auto& look = index_.looks()[ref.index];
      ImGui::TextUnformatted(str.tr(look.dropped() ? dropped_job_key(look) : deadline_outcome(look)));
      if (look.dropped() && !cell_empty(look.end_cause))
        ImGui::TextUnformatted(outcome_cell(ctx.vm.stores->strings.text(look.end_cause)).c_str());
    } else if (src == ItemRef::Source::RUNNING || src == ItemRef::Source::QUEUE) {
      ImGui::TextUnformatted(str.tr("panel.gantt.pending"));
    }
    if (src == ItemRef::Source::RUNNING) {
      ImGui::TextUnformatted(str.tr("panel.gantt.running"));
    } else if (src == ItemRef::Source::QUEUE) {
      ImGui::TextUnformatted(str.tr("panel.gantt.unstarted"));
    } else {
      ImGui::TextUnformatted(src == ItemRef::Source::LOOK ? "Recorded look" : "Run event");
      ImGui::SetItemTooltip("Inspect the recorded fields of this item.");
    }
  }
  if (!readout_.empty() && ImGui::BeginTable("##readout", 2, ImGuiTableFlags_SizingFixedFit)) {
    for (const ReadoutRow& row : readout_.rows) {
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      const bool planned = row.name == "end_us" && hit.any && frame_.refs[hit.ref].source == ItemRef::Source::RUNNING;
      const auto label = record_label(planned ? std::string_view("planned_end_us") : row.name);
      ImGui::TextDisabled("%.*s", static_cast<int>(label.label.size()), label.label.data());
      ImGui::SetItemTooltip("%.*s", static_cast<int>(label.description.size()), label.description.data());
      ImGui::TableSetColumnIndex(1);
      const auto* look = hit.any && frame_.refs[hit.ref].source == ItemRef::Source::LOOK ?
          &index_.looks()[frame_.refs[hit.ref].index] : nullptr;
      const auto field = inspection_field(row.name, row, look, str);
      ImGui::TextUnformatted(inspected_value(field.name, field.value, field.unit).c_str());
    }
    ImGui::EndTable();
  }
  if (hit.column) {  // EQ-13-003 numerators (exact, integer us) and the display-only fractions
    ImGui::Separator();
    ImGui::TextUnformatted(
        str.fmt("panel.gantt.column", {{"a", time_readout(hit.col.a)}, {"b", time_readout(hit.col.b)}}).c_str());
    if (ImGui::BeginTable("##column", 3, ImGuiTableFlags_SizingFixedFit)) {
      for (std::size_t k = 0; k < kBarKindCount; ++k) {
        if (hit.col.occ[k] == 0) continue;
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::TextDisabled("%s", record_label(kKindNames[k]).label.data());
        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted(duration_readout(hit.col.occ[k]).c_str());
        ImGui::TableSetColumnIndex(2);
        ImGui::TextUnformatted(share_text(static_cast<double>(hit.col.occ[k]) / hit.col.q).c_str());
      }
      ImGui::EndTable();
    }
  }
  ImGui::EndTooltip();
}

bool GanttPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  if (!plot_shortcuts_visible() && k != PanelShortcut::COPY) return false;
  switch (k) {
    case PanelShortcut::FOLLOW:
      if (ctx.final_timeline) return false;
      if (view_.follow) pan(view_, std::max<Time>(0, ctx.vm.t_disp_us), 0);
      else follow(view_);
      return true;
    case PanelShortcut::FIT: {
      if (!ctx.vm.rs) return false;
      show_interval(0, ctx.vm.rs->t_end_us);
      return true;
    }
    case PanelShortcut::COPY:  // Keep the selected record available when the pointer leaves.
      if (copy_.empty() || (copy_analyst_ && !ctx.vm.truth_shown)) return false;
      if (!plot_shortcuts_visible()) {
        sort_queue(ctx.vm.unstarted, view_.order, scratch_.order);
        const auto end = scratch_.order.end();
        if (std::none_of(scratch_.order.begin(), end, [&](auto i) { return ctx.vm.unstarted[i].id == selected_job_; }))
          return false;
      }
      ctx.actions.copy_text(copy_);
      return true;
    case PanelShortcut::FILTER:
      return false;
  }
  return false;
}

}  // namespace

namespace panels {

std::unique_ptr<TimelinePanel> make_linked_timeline() { return std::make_unique<GanttPanel>(); }
std::unique_ptr<Panel> make_gantt_panel() { return std::make_unique<GanttPanel>(); }

}  // namespace panels

}  // namespace sim::gui
