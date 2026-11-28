// SPDX-License-Identifier: MIT
#include "gui/panels/detail/target_detail_panel.hpp"
#include "gui/app/widgets.hpp"
#include "gui/model/display_text.hpp"
#include "gui/panels/gantt/run_inspection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>
#include <implot.h>

#include "gui/display/colors.hpp"
#include "gui/display/display_labels.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/display/draw/text_cell.hpp"
#include "gui/display/draw/theme_style.hpp"
#include "gui/display/number_text.hpp"
#include "gui/panels/detail/decimate.hpp"
#include "gui/panels/detail/detail_plots.hpp"
#include "gui/panels/detail/detail_text.hpp"
#include "gui/panels/detail/detail_windows.hpp"
#include "gui/panels/detail/history_index.hpp"
#include "gui/panels/detail/track_series.hpp"

namespace sim::gui {

namespace {

using namespace detail;
using display::Color;

constexpr double kUsPerS = 1e6;
constexpr double kMinSpanS = 1.0;    // the auto-fitted time axis spans at least 1 s
constexpr double kMarginFrac = 0.02;  // margin on both sides of the auto-fitted time axis
constexpr double kHoverDxPx = 12.0;  // the read-out takes points at most this far from the mouse along the time axis

ImPlotMarker implot_marker(MarkerShape m) {
  switch (m) {
    case MarkerShape::CIRCLE: return ImPlotMarker_Circle;
    case MarkerShape::SQUARE: return ImPlotMarker_Square;
    case MarkerShape::DIAMOND: return ImPlotMarker_Diamond;
    case MarkerShape::UP: return ImPlotMarker_Up;
    case MarkerShape::DOWN: return ImPlotMarker_Down;
    case MarkerShape::CROSS: return ImPlotMarker_Cross;
  }
  return ImPlotMarker_Circle;
}

ImAxis y_axis(YAxis a) { return a == YAxis::Y2 ? ImAxis_Y2 : ImAxis_Y1; }

Color item_color(const SeriesDef& s, std::size_t track_slot, std::size_t n_tracks, Theme theme) {
  if (s.style == SeriesStyle::MISS_MARK) return kMissColor;
  if (n_tracks > 1) return series_color(static_cast<int>(track_slot), theme);  // one colour per track, shape per series
  return s.color_slot < 0 ? reference_color(theme) : series_color(s.color_slot, theme);
}

ImPlotSpec item_spec(const SeriesDef& s, Color c, float scale, Theme theme) {
  ImPlotSpec spec;
  const ImVec4 col = ImGui::ColorConvertU32ToFloat4(display::series_color(c, theme));
  spec.LineColor = col;
  spec.MarkerLineColor = col;
  spec.MarkerFillColor = s.style == SeriesStyle::SCATTER_HOLLOW ? ImVec4(0.0f, 0.0f, 0.0f, 0.0f) : col;
  spec.LineWeight = (s.style == SeriesStyle::LINE || s.style == SeriesStyle::STAIRS ? 1.5f : 1.0f) * scale;
  spec.Marker = s.style == SeriesStyle::STAIRS ? ImPlotMarker_None : implot_marker(s.marker);
  spec.MarkerSize = (s.style == SeriesStyle::LINE ? 2.0f : s.style == SeriesStyle::MISS_MARK ? 5.0f : 3.0f) * scale;
  return spec;
}

ImPlotSpec reference_spec(Theme theme, float scale) {
  ImPlotSpec spec;
  spec.LineColor = display::im_color4(reference_color(theme));
  spec.LineWeight = 1.0f * scale;
  spec.Flags = ImPlotInfLinesFlags_Horizontal;
  return spec;
}

struct XView {
  enum class Mode : std::uint8_t { AUTO, FOLLOW, MANUAL };
  Mode mode = Mode::AUTO;
  double lo = 0.0;  // s
  double hi = 1.0;
};

struct WindowState {
  std::uint64_t epoch = 0;
  XView x;
  std::map<TrackId, TrackSeries> series;
  std::string header;
  std::string notice;
  RefreshGate gate;
  bool seen = false;
};

// The run whose records the index holds; a different one (new run, replay, other stores) starts the index again.
struct RunKey {
  const RecordStores* stores = nullptr;
  const RunStatic* rs = nullptr;
  ViewSource source = ViewSource::NONE;
  std::string scenario;
  std::string policy;
  std::int64_t seed = 0;
  std::uint32_t run = 0;

  bool matches(const ViewModel& vm) const {
    return stores == vm.stores && rs == vm.rs && source == vm.source && vm.rs != nullptr &&
           scenario == vm.rs->scenario_id && policy == vm.rs->policy_name && seed == vm.rs->master_seed &&
           run == vm.rs->run_index;
  }
  static RunKey of(const ViewModel& vm) {
    return RunKey{vm.stores, vm.rs, vm.source, vm.rs->scenario_id, vm.rs->policy_name, vm.rs->master_seed,
                  vm.rs->run_index};
  }
};

// The point the read-out shows and Ctrl+C copies (13.4.4).
struct Readout {
  bool valid = false;
  std::string window;
  PlotId plot = PlotId::DET_STAT;
  SeriesId series = SeriesId::DWELL_STAT;
  Point point;
  std::string title;
  std::vector<ReadoutCell> cells;
};

class TargetDetailPanel final : public RunObservation {
 public:
  Restore bookmark() override {
    std::map<std::string, XView> axes;
    for (const auto& [id, window] : windows_) axes.emplace(id, window.x);
    return [this, axes = std::move(axes), restore = remember(readout_)] {
      restore();
      for (const auto& [id, axis] : axes) windows_[id].x = axis;
    };
  }
  void draw(PanelContext& ctx) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

 private:
  void sync(const ViewModel& vm);
  void draw_window(PanelContext& ctx, const WindowKey& key, WindowState& ws, Theme theme, ImVec2 size);
  void fit_time_axis(const ViewModel& vm, std::span<const PlotId> plots, WindowState& ws) const;
  void draw_plot(PanelContext& ctx, const WindowKey& key, WindowState& ws, PlotId plot, Theme theme, float height);
  void reference_lines(PanelContext& ctx, const WindowState& ws, PlotId plot, Theme theme);
  void hover(PanelContext& ctx, const WindowKey& key, PlotId plot, std::span<const ShownSeries> shown, Theme theme);
  void set_readout(PanelContext& ctx, const std::string& window, PlotId plot, SeriesId s, const Point& p);
  void readout_tooltip(const Strings& str, const RunStatic* run) const;

  HistoryIndex index_;
  RunKey run_;
  std::map<std::string, WindowState> windows_;
  Readout readout_;
  RefreshGate readout_gate_;
  bool hovered_ = false;
  Time cut_ = 0;  // display time of this frame: rows after it are not drawn (replay)
  std::vector<std::size_t> idx_;
  std::vector<double> xs_;
  std::vector<double> ys_;
};

void TargetDetailPanel::sync(const ViewModel& vm) {
  if (!run_.matches(vm)) {
    index_.clear();
    windows_.clear();
    readout_ = Readout{};
    run_ = RunKey::of(vm);
  }
  index_.update(*vm.stores);
}

void TargetDetailPanel::draw(PanelContext& ctx) {
  if (investigation && run_slot == 3 && !investigation->history_selection) { readout_.valid = false; return; }
  const ViewModel& vm = ctx.vm;
  hovered_ = false;
  if (vm.rs == nullptr || vm.stores == nullptr || vm.selection == nullptr) {
    ImGui::TextDisabled("%s", ctx.str.tr("detail.no_run"));
    readout_.valid = false;
    return;
  }
  sync(vm);
  cut_ = vm.t_disp_us;
  const auto& selection = investigation && investigation->history_selection
                              ? *investigation->history_selection : *vm.selection;
  const std::vector<WindowKey> keys = detail_windows(selection, vm.truth_shown, vm.eval_tracks, index_);
  if (keys.empty()) {
    windows_.clear();
    readout_.valid = false;
    ImGui::TextWrapped("%s", ctx.str.tr("detail.no_selection"));
    return;
  }
  // Analyst windows draw truth-derived plots and TargetIds (13.3.2): the shell adds the TRUTH badge.
  if (vm.truth_shown) ctx.truth_drawn = true;
  const Theme theme = ctx.theme;
  for (auto& [id, ws] : windows_) ws.seen = false;

  if (ImGui::BeginChild("##detail_strip", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const auto n = static_cast<float>(keys.size());
    const float min_w = keys.size() == 1 ? avail.x : std::min(avail.x, 380.0f * ctx.scale);
    const float w = std::max(min_w, (avail.x - gap * (n - 1.0f)) / n);
    const bool overflow = w * n + gap * (n - 1.0f) > avail.x + 0.5f;
    const float h = std::max(100.0f * ctx.scale, avail.y - (overflow ? ImGui::GetStyle().ScrollbarSize : 0.0f));
    for (std::size_t i = 0; i < keys.size(); ++i) {
      if (i > 0) ImGui::SameLine();
      WindowState& ws = windows_[keys[i].child_id()];
      ws.seen = true;
      draw_window(ctx, keys[i], ws, theme, ImVec2(w, h));
    }
  }
  ImGui::EndChild();
  std::erase_if(windows_, [](const auto& kv) { return !kv.second.seen; });
  if (!hovered_) readout_.valid = false;
}

void TargetDetailPanel::fit_time_axis(const ViewModel& vm, std::span<const PlotId> plots, WindowState& ws) const {
  const double t_disp_s = static_cast<double>(std::max<Time>(vm.t_disp_us, 0)) / kUsPerS;
  XView& x = ws.x;
  if (x.mode == XView::Mode::MANUAL) return;
  if (x.mode == XView::Mode::FOLLOW) {
    const double width = std::max(x.hi - x.lo, kMinSpanS);
    x.hi = t_disp_s + kMarginFrac * width;
    x.lo = x.hi - width;
    return;
  }
  Time first = std::numeric_limits<Time>::max();
  Time last = std::numeric_limits<Time>::min();
  for (const auto& [k, ts] : ws.series) {
    for (PlotId p : plots) {
      for (const SeriesDef& s : plot_series(p)) {
        const std::deque<Point>& pts = ts.points(s.id);
        if (const std::optional<Extent> e = extent(pts, cut_index(pts, cut_))) {
          first = std::min(first, e->t_first);
          last = std::max(last, e->t_last);
        }
      }
    }
  }
  double lo = 0.0;
  double hi = t_disp_s;
  if (first <= last) {
    lo = static_cast<double>(first) / kUsPerS;
    hi = std::max(static_cast<double>(last) / kUsPerS, t_disp_s);
  } else {
    lo = hi - 10.0 * kMinSpanS;
  }
  if (hi - lo < kMinSpanS) lo = hi - kMinSpanS;
  const double pad = kMarginFrac * (hi - lo);
  x.lo = lo - pad;
  x.hi = hi + pad;
}

void TargetDetailPanel::draw_window(PanelContext& ctx, const WindowKey& key, WindowState& ws, Theme theme, ImVec2 size) {
  const ViewModel& vm = ctx.vm;
  const std::string id = key.child_id();
  // The header stays on top; the plots scroll below it (so the first line, where the shell draws the TRUTH badge,
  // never carries plot content).
  const ImGuiWindowFlags fixed = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
  if (ImGui::BeginChild(id.c_str(), size, ImGuiChildFlags_None, fixed)) {
    // Decoded series: new rows only (the index says which rows belong to each track).
    if (ws.epoch != index_.epoch()) {
      ws.series.clear();
      ws.epoch = index_.epoch();
    }
    std::erase_if(ws.series, [&key](const auto& kv) {
      return std::find(key.tracks.begin(), key.tracks.end(), kv.first) == key.tracks.end();
    });
    for (TrackId k : key.tracks) {
      auto it = ws.series.try_emplace(k, k, key.target ? key.id : 0).first;
      if (const TrackHistory* h = index_.track(k)) it->second.extend(*vm.stores, *h);
    }
    // Header and notices: numeric strings change at most at gui.text_refresh_hz (13.3b.7).
    const double hz = vm.gui != nullptr ? vm.gui->text_refresh_hz : 4.0;
    if (ws.gate.due(vm.wall_us, hz)) {
      ws.header = window_header(key, vm, ctx.str, index_);
      ws.notice = history_notice(*vm.stores, vm.truth_shown, ctx.str);
    }
    display::fitted_text(ws.header);
    if (!ws.notice.empty()) display::fitted_text(ws.notice, ImGui::GetColorU32(ImGuiCol_TextDisabled));

    const std::span<const PlotId> plots = plots_for_view(vm.truth_shown);
    fit_time_axis(vm, plots, ws);
    const double set_lo = ws.x.lo;
    const double set_hi = ws.x.hi;
    const bool look_table = !key.target && investigation && investigation->history_selection;
    auto padding = ImGui::GetStyle().CellPadding;
    if (look_table && ImGui::GetContentRegionAvail().y < 6 * ui::row_height())
      padding.y = std::clamp(std::floor((ImGui::GetContentRegionAvail().y / 6 - ImGui::GetTextLineHeight()) * .5f), 0.f, padding.y);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, padding);
    const float rows_height = look_table ?
        std::max(1.f, std::floor(ImGui::GetContentRegionAvail().y / ui::row_height()) * ui::row_height()) : 0.f;
    if (ImGui::BeginChild("##plots", ImVec2(0.0f, rows_height))) {
      if (look_table) {
        const auto* history = index_.track(static_cast<TrackId>(key.id));
        if (history && !history->looks.empty() && ImGui::BeginTable("##look_records", 3, ImGuiTableFlags_RowBg)) {
          ImGui::TableSetupColumn("Look ended (s)");
          ImGui::TableSetupColumn("Job ID");
          ImGui::TableSetupColumn("Status");
          ImGui::TableHeadersRow();
          const auto end = std::upper_bound(history->looks.begin(), history->looks.end(), cut_,
              [](Time t, const RowRef& ref) { return t < ref.t_us; });
          const auto& store = (*vm.stores)[Ring::LOOK];
          ImGuiListClipper records;
          records.Begin(static_cast<int>(end - history->looks.begin()));
          while (records.Step()) for (int i = records.DisplayStart; i < records.DisplayEnd; ++i) {
            const auto& ref = *(end - 1 - i);
            const auto at = position_of(store, ref.seq);
            if (!at) continue;
            const auto* row = store.row(*at);
            ImGui::TableNextRow();
            const auto time = time_readout(ref.t_us);
            ImGui::TableNextColumn(); ImGui::TextUnformatted(time.data(), time.data() + time.size() - 2);
            ImGui::SetItemTooltip("%s", exact_time(ref.t_us).c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(std::to_string(cell_as_int(row[look_col::kJob])).c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(inspected_value("job_state", vm.stores->strings.text(row[look_col::kState]), {}).c_str());
          }
          ImGui::EndTable();
        }
      }
      // Reserve the title before sizing a chart against the actual history viewport.
      // At larger text sizes the region scrolls once the axes reach their readable minimum.
      const float line = ImGui::GetTextLineHeight();
      const float available = ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing();
      const float plot_h = std::max(198.f * ctx.scale, std::clamp(available, 6.0f * line, 10.0f * line));
      for (PlotId p : plots) draw_plot(ctx, key, ws, p, theme, plot_h);
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    // A pan or zoom in any plot moved the linked time axis: keep the user's range until Home or F.
    const double tol = 1e-9 * std::max(1.0, std::abs(set_hi));
    if (std::abs(ws.x.lo - set_lo) > tol || std::abs(ws.x.hi - set_hi) > tol) ws.x.mode = XView::Mode::MANUAL;
  }
  ImGui::EndChild();
}

void TargetDetailPanel::reference_lines(PanelContext& ctx, const WindowState& ws, PlotId plot, Theme theme) {
  const ImPlotSpec spec = reference_spec(theme, ctx.scale);
  const auto line_pair = [&](const Chi2Interval& c) {
    const std::array<double, 2> v{c.lo, c.hi};
    const std::string label = ctx.str.fmt("detail.series.interval95", {{"m", std::to_string(c.dof)}}) + "###chi2_" +
                              std::to_string(c.dof);
    ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
    ImPlot::PlotInfLines(label.c_str(), v.data(), 2, spec);
    if (ImPlot::IsLegendEntryHovered(label.c_str()))
      ImGui::SetTooltip("%s", ctx.str.fmt("detail.series.interval95_tip", {{"m", std::to_string(c.dof)}}).c_str());
  };
  if (plot == PlotId::NIS) {
    std::uint32_t dims = 0;
    for (const auto& [k, ts] : ws.series) dims |= ts.nis_dims();
    for (const Chi2Interval& c : chi2_intervals95()) {
      if (c.dof < 32 && (dims >> c.dof & 1u) != 0) line_pair(c);
    }
  } else if (plot == PlotId::NEES) {
    bool n3 = false;
    bool n6 = false;
    for (const auto& [k, ts] : ws.series) {
      n3 = n3 || !ts.points(SeriesId::NEES3).empty();
      n6 = n6 || !ts.points(SeriesId::NEES6).empty();
    }
    if (n3) line_pair(*chi2_interval95(3));
    if (n6) line_pair(*chi2_interval95(6));
  } else if (plot == PlotId::EXISTENCE && ctx.vm.rs != nullptr) {
    const double v = ctx.vm.rs->tau_del;  // RunStatic track-management row (13.2.11)
    const std::string label = std::string(ctx.str.tr("detail.series.tau_del")) + "###tau_del";
    ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
    ImPlot::PlotInfLines(label.c_str(), &v, 1, spec);
    if (ImPlot::IsLegendEntryHovered(label.c_str())) ImGui::SetTooltip("%s", ctx.str.tr("detail.series.tau_del_tip"));
  } else if (plot == PlotId::MANEUVER && ctx.vm.rs != nullptr) {
    const std::vector<double>& thr = ctx.vm.rs->maneuver_thr_mps2;  // evaluation.acc.maneuver_thr_mps2 (man0 .. man3)
    for (std::size_t i = 0; i < thr.size() && i < 4; ++i) {
      const std::string label = ctx.str.fmt("detail.series.man_threshold", {{"a", display::general_text(thr[i], 4)}}) +
                                "###man_thr_" + std::to_string(i);
      ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
      ImPlot::PlotInfLines(label.c_str(), &thr[i], 1, spec);
      if (ImPlot::IsLegendEntryHovered(label.c_str())) ImGui::SetTooltip("%s", ctx.str.tr("detail.series.man_threshold_tip"));
    }
  }
}

void TargetDetailPanel::set_readout(PanelContext& ctx, const std::string& window, PlotId plot, SeriesId s,
                                    const Point& p) {
  const SeriesDef& d = series_def(s);
  readout_.valid = true;
  readout_.window = window;
  readout_.plot = plot;
  readout_.series = s;
  readout_.point = p;
  readout_.cells.clear();
  readout_.title.clear();
  const Cell* row = row_by_seq((*ctx.vm.stores)[d.ring], p.seq);
  if (row == nullptr) return;
  readout_.cells = readout_cells(d.ring, row, ctx.vm.stores->strings, ctx.vm.truth_shown);
  const auto text = [row](int c) { return std::to_string(cell_as_int(row[c])); };
  if (d.ring == Ring::LOOK) {
    readout_.title = ctx.str.fmt("detail.readout.look", {{"job", std::to_string(row[look_col::kJob])},
                                                          {"track", text(look_col::kTrack)},
                                                          {"t", time_readout(cell_as_int(row[look_col::kTerm]))}});
  } else {
    readout_.title = ctx.str.fmt("detail.readout.dwell", {{"job", std::to_string(row[dwell_col::kJob])},
                                                           {"idx", text(dwell_col::kIdx)},
                                                           {"t", time_readout(cell_as_int(row[dwell_col::kStart]))}});
  }
}

void TargetDetailPanel::readout_tooltip(const Strings& str, const RunStatic* run) const {
  if (!ImGui::BeginTooltip()) return;
  ImGui::TextUnformatted(readout_.title.c_str());
  const auto& series = series_def(readout_.series);
  const auto& plot = plot_def(readout_.plot);
  std::string_view unit = series.axis == YAxis::Y1 ? plot.y1_unit : plot.y2_unit;
  if (unit.empty() && !plot.y1_key.empty()) unit = str.tr(plot.y1_key);
  if (plot.id == PlotId::NIS || plot.id == PlotId::NEES) unit = "1";
  ImGui::Text("%s  %.6g %.*s", str.tr(series.label_key), readout_.point.y, static_cast<int>(unit.size()), unit.data());
  constexpr int kPairs = 3;
  if (ImGui::BeginTable("##readout", kPairs * 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_RowBg)) {
    for (std::size_t i = 0; i < readout_.cells.size(); ++i) {
      if (i % kPairs == 0) ImGui::TableNextRow();
      ImGui::TableNextColumn();
      const auto label = record_label(readout_.cells[i].name, run);
      ImGui::TextDisabled("%.*s", static_cast<int>(label.label.size()), label.label.data());
      ImGui::TableNextColumn();
      const auto& cell = readout_.cells[i];
      ImGui::Text("%s %.*s", cell.text.c_str(), static_cast<int>(cell.unit.size()), cell.unit.empty() ? "" : cell.unit.data());
    }
    ImGui::EndTable();
  }
  ImGui::EndTooltip();
}

void TargetDetailPanel::hover(PanelContext& ctx, const WindowKey& key, PlotId plot, std::span<const ShownSeries> shown,
                              Theme theme) {
  const ImVec2 size = ImPlot::GetPlotSize();
  std::optional<Nearest> best;
  const ShownSeries* best_series = nullptr;
  for (const ShownSeries& s : shown) {
    const ImAxis ya = y_axis(series_def(s.series).axis);
    const ImPlotRect lim = ImPlot::GetPlotLimits(ImAxis_X1, ya);
    const ImPlotPoint mouse = ImPlot::GetPlotMousePos(ImAxis_X1, ya);
    const PixelMap map{lim.X.Min * kUsPerS, lim.X.Max * kUsPerS, lim.Y.Min, lim.Y.Max, size.x, size.y};
    const std::deque<Point>& pts = s.track->points(s.series);
    const std::optional<Nearest> n =
        nearest_point(pts, cut_index(pts, cut_), mouse.x * kUsPerS, mouse.y, map, kHoverDxPx * ctx.scale);
    if (n && (!best || n->dist2_px < best->dist2_px)) {
      best = n;
      best_series = &s;
    }
  }
  if (!best) return;
  hovered_ = true;
  const std::string window = key.child_id();
  const Point& p = best_series->track->points(best_series->series)[best->index];
  // 13.3b.7: the read-out moves to another row at most at gui.text_refresh_hz, unless the mouse entered another plot.
  const bool same_plot = readout_.valid && readout_.window == window && readout_.plot == plot;
  const bool other_row = !same_plot || readout_.point.seq != p.seq || readout_.series != best_series->series;
  const double hz = ctx.vm.gui != nullptr ? ctx.vm.gui->text_refresh_hz : 4.0;
  if (!same_plot) readout_gate_.reset();
  if (other_row && readout_gate_.due(ctx.vm.wall_us, hz)) set_readout(ctx, window, plot, best_series->series, p);
  if (!readout_.valid || readout_.window != window || readout_.plot != plot) return;
  const SeriesDef& d = series_def(readout_.series);
  const ImVec2 c = ImPlot::PlotToPixels(static_cast<double>(readout_.point.t_us) / kUsPerS, readout_.point.y, ImAxis_X1,
                                        y_axis(d.axis));
  ImPlot::PushPlotClipRect();
  ImPlot::GetPlotDrawList()->AddCircle(c, 6.0f * ctx.scale, display::im_color(display::body_text(theme)), 0,
                                       1.5f * ctx.scale);
  ImPlot::PopPlotClipRect();
  readout_tooltip(ctx.str, ctx.vm.rs);
}

void TargetDetailPanel::draw_plot(PanelContext& ctx, const WindowKey& key, WindowState& ws, PlotId plot, Theme theme,
                                  float height) {
  const ViewModel& vm = ctx.vm;
  const PlotDef& pd = plot_def(plot);
  ImGui::PushID(pd.token.data(), pd.token.data() + pd.token.size());
  ImGui::TextWrapped("%s", ctx.str.tr(pd.title_key));
  ImGui::SetItemTooltip("%s", ctx.str.tr(std::string(pd.title_key) + "_tip"));
  std::vector<ShownSeries> shown;
  const ImPlotFlags flags = ImPlotFlags_NoTitle | ImPlotFlags_NoMouseText;
  // Auto-fitted value axes keep a margin, so threshold lines and miss marks at the extremes stay off the border.
  ImPlot::PushStyleVar(ImPlotStyleVar_FitPadding, ImVec2(0.0f, 0.12f));
  // The outside legend and both axes share the lower-right viewport with the data.
  const float gap = 0.16f * ImGui::GetTextLineHeight();
  ImPlot::PushStyleVar(ImPlotStyleVar_PlotPadding, ImVec2(2.0f * gap, gap));
  ImPlot::PushStyleVar(ImPlotStyleVar_LabelPadding, ImVec2(gap, gap));
  ImPlot::PushStyleVar(ImPlotStyleVar_LegendPadding, ImVec2(gap, gap));
  ImPlot::PushStyleVar(ImPlotStyleVar_LegendInnerPadding, ImVec2(2.0f * gap, gap));
  if (ImPlot::BeginPlot("##plot", ImVec2(-1.0f, height), flags)) {
    const std::string x_label = ctx.str.tr("detail.axis.time");
    const std::string y1_label = pd.y1_key.empty() ? std::string(pd.y1_unit) : std::string(ctx.str.tr(pd.y1_key));
    const ImPlotAxisFlags fit = ImPlotAxisFlags_AutoFit | ImPlotAxisFlags_RangeFit;
    ImPlot::SetupAxis(ImAxis_X1, x_label.c_str(), ImPlotAxisFlags_None);
    if (plot == PlotId::EXISTENCE) {  // probabilities: the fixed range [0, 1]
      ImPlot::SetupAxis(ImAxis_Y1, y1_label.c_str(), ImPlotAxisFlags_None);
      ImPlot::SetupAxisLimits(ImAxis_Y1, -0.02, 1.02, ImPlotCond_Once);
    } else {
      ImPlot::SetupAxis(ImAxis_Y1, y1_label.c_str(), fit);
    }
    if (!pd.y2_unit.empty()) {
      const std::string y2_label(pd.y2_unit);
      ImPlot::SetupAxis(ImAxis_Y2, y2_label.c_str(), ImPlotAxisFlags_AuxDefault | fit);
    }
    ImPlot::SetupAxisLinks(ImAxis_X1, &ws.x.lo, &ws.x.hi);
    ImPlot::SetupLegend(ImPlotLocation_North, ImPlotLegendFlags_Horizontal | ImPlotLegendFlags_Outside);
    ImPlot::SetupFinish();
    if (ImPlot::IsAxisHovered(ImAxis_X1)) ImGui::SetTooltip("%s", ctx.str.tr("detail.axis.time_tip"));
    if (!pd.y1_key.empty() && ImPlot::IsAxisHovered(ImAxis_Y1))
      ImGui::SetTooltip("%s", ctx.str.tr(std::string(pd.y1_key) + "_tip"));

    const ImPlotRect lim = ImPlot::GetPlotLimits(ImAxis_X1, ImAxis_Y1);
    const int n_px = std::max(1, static_cast<int>(ImPlot::GetPlotSize().x));
    const int mode = vm.gui != nullptr ? static_cast<int>(vm.gui->series_max_points_per_px) : 2;
    const bool multi = key.tracks.size() > 1;
    bool any = false;
    std::size_t slot = 0;
    for (TrackId k : key.tracks) {
      const auto it = ws.series.find(k);
      if (it == ws.series.end()) continue;
      const TrackSeries& ts = it->second;
      for (const SeriesDef& s : plot_series(plot)) {
        const std::deque<Point>& pts = ts.points(s.id);
        const std::size_t n = cut_index(pts, cut_);
        if (n == 0) continue;  // a series without any record so far gets no legend entry
        any = true;
        decimate(pts, n, lim.X.Min * kUsPerS, lim.X.Max * kUsPerS, n_px, mode, idx_);
        xs_.resize(idx_.size());
        ys_.resize(idx_.size());
        for (std::size_t j = 0; j < idx_.size(); ++j) {
          xs_[j] = static_cast<double>(pts[idx_[j]].t_us) / kUsPerS;
          ys_[j] = pts[idx_[j]].y;
        }
        std::string label = ctx.str.tr(s.label_key);
        if (s.id == SeriesId::LOOK_LEN) label += " (" + display::display_mark(ctx.str) + ")";  // display-only (13.4.4)
        if (multi) label += " #" + std::to_string(k);
        label += "###" + std::string(s.token) + "_" + std::to_string(k);
        const ImPlotSpec spec = item_spec(s, item_color(s, slot, key.tracks.size(), theme), ctx.scale, theme);
        const int count = static_cast<int>(idx_.size());
        ImPlot::SetAxes(ImAxis_X1, y_axis(s.axis));
        switch (s.style) {
          case SeriesStyle::LINE: ImPlot::PlotLine(label.c_str(), xs_.data(), ys_.data(), count, spec); break;
          case SeriesStyle::STAIRS: ImPlot::PlotStairs(label.c_str(), xs_.data(), ys_.data(), count, spec); break;
          case SeriesStyle::SCATTER:
          case SeriesStyle::SCATTER_HOLLOW:
          case SeriesStyle::MISS_MARK: ImPlot::PlotScatter(label.c_str(), xs_.data(), ys_.data(), count, spec); break;
        }
        if (ImPlot::IsLegendEntryHovered(label.c_str()))
          ImGui::SetTooltip("%s", ctx.str.tr(std::string(s.label_key) + "_tip"));
        if (!ImPlot::IsLastItemHidden()) shown.push_back(ShownSeries{&ts, s.id});
      }
      ++slot;
    }
    reference_lines(ctx, ws, plot, theme);
    if (!any) {
      ImPlot::SetAxes(ImAxis_X1, ImAxis_Y1);
      const ImPlotRect r = ImPlot::GetPlotLimits(ImAxis_X1, ImAxis_Y1);
      ImPlot::PlotText(ctx.str.tr("detail.no_data"), 0.5 * (r.X.Min + r.X.Max), 0.5 * (r.Y.Min + r.Y.Max));
    }
    if (ImPlot::IsPlotHovered()) hover(ctx, key, plot, shown, theme);
    ImPlot::EndPlot();
  }
  ImPlot::PopStyleVar(5);
  const auto t_lo = static_cast<Time>(std::ceil(ws.x.lo * kUsPerS));
  const auto t_hi = std::min(cut_, static_cast<Time>(std::floor(ws.x.hi * kUsPerS)));
  const bool populated = std::any_of(shown.begin(), shown.end(), [&](const ShownSeries& series) {
    const auto& points = series.track->points(series.series);
    const auto first = std::lower_bound(points.begin(), points.end(), t_lo,
        [](const Point& point, Time t) { return point.t_us < t; });
    return first != points.end() && first->t_us <= t_hi;
  });
  ImGui::BeginDisabled(!populated);
  if (ui::ordinary_action(ctx.str.tr("detail.copy_data"))) {
    ctx.actions.copy_text(copy_data_csv(plot, shown, t_lo, t_hi, cut_, *vm.stores));
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", populated ? ctx.str.tr("detail.copy_data_hint") : "No visible series has points in this interval.");
  ImGui::PopID();
}

bool TargetDetailPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  switch (k) {
    case PanelShortcut::COPY: {
      if (investigation && run_slot == 3) {
        if (investigation->history_selection || !investigation->detail_copy || (investigation->copy_analyst && !ctx.vm.truth_shown)) return false;
        ctx.actions.copy_text(*investigation->detail_copy);
        return true;
      }
      if (!readout_.valid || ctx.vm.stores == nullptr ||
          (!ctx.vm.truth_shown && plot_def(readout_.plot).analyst)) return false;
      const std::optional<std::string> text = point_copy_text(readout_.series, readout_.point, *ctx.vm.stores);
      if (!text) return false;
      ctx.actions.copy_text(*text);
      return true;
    }
    case PanelShortcut::FIT:
      for (auto& [id, ws] : windows_) ws.x.mode = XView::Mode::AUTO;
      return true;
    case PanelShortcut::FOLLOW:
      for (auto& [id, ws] : windows_) ws.x.mode = XView::Mode::FOLLOW;
      return true;
    case PanelShortcut::FILTER: break;
  }
  return false;
}

}  // namespace

namespace panels {

std::unique_ptr<Panel> make_target_detail_panel() { return std::make_unique<TargetDetailPanel>(); }

}  // namespace panels

}  // namespace sim::gui
