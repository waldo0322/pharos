// SPDX-License-Identifier: MIT
// The RESOURCES screen (CH13 13.2.9): status and notes, the occupancy plot (EQ-13-005 bins stacked in the 13.4.2
// order with the missed-bin marks), the U_nom plot, and the tables of ResourcesModel. Hover and click choose the value
// that Ctrl+C copies (13.4.4); Home shows the whole run, F follows the display time.
#include "gui/app/widgets.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/runctl/quantity_help.hpp"
#include "gui/panels/resources/resources_panel.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <implot.h>

#include "gui/display/colors.hpp"
#include "gui/model/display_text.hpp"
#include "gui/model/run_info.hpp"
#include "gui/display/display_labels.hpp"
#include "gui/display/draw/symbols.hpp"
#include "gui/display/draw/text_cell.hpp"
#include "gui/display/draw/theme_style.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/symbol_style.hpp"
#include "gui/panels/resources/occ_series.hpp"
#include "gui/panels/resources/resources_model.hpp"
#include "gui/panels/resources/summary_source.hpp"

namespace sim::gui {

namespace resources {

namespace {

// The run whose records the page shows; 0 without one.
std::uint64_t run_of(const ViewModel& vm) noexcept {
  return vm.stores != nullptr ? (*vm.stores)[Ring::LOOK].generation() : 0;
}

namespace dsp = display;
using dsp::Color;
using dsp::TimelineMark;

// Stacking order of the occupancy columns: the 13.4.2 timeline table order, with the OCC value each mark draws.
struct StackKind {
  TimelineMark mark;
  std::size_t value;   // index into OccBinValues::o
  const char* token;   // the 13.4.2 letter or token (never translated)
};
constexpr std::array<StackKind, 7> kStack{{
    {TimelineMark::SEARCH, app::occ_index(app::OccKind::SEARCH), "SEARCH"},
    {TimelineMark::INIT, app::occ_index(app::OccKind::INIT), "INIT"},
    {TimelineMark::CONFIRM, app::occ_index(app::OccKind::CONFIRM), "CONFIRM"},
    {TimelineMark::TRACK, app::occ_index(app::OccKind::TRACK), "TRACK"},
    {TimelineMark::STOP_DECISION, app::occ_index(app::OccKind::STOP_DECISION), "DEC"},
    {TimelineMark::RESERVED, app::occ_index(app::OccKind::RESERVED), "RSV"},
    {TimelineMark::SWITCH, app::occ_index(app::OccKind::SW), "t_sw"},
}};
const char* occupancy_name(const StackKind& kind) {
  switch (kind.mark) {
    case TimelineMark::STOP_DECISION: return "Decision holds";
    case TimelineMark::RESERVED: return "Reserved";
    case TimelineMark::SWITCH: return "Switching";
    default: return variant_text(kind.token).name;
  }
}

constexpr double kPatternAlpha = 0.35;   // hatched and dotted kinds: a faint fill under the pattern


ImU32 im(Color c, double a = 1.0) { return dsp::im_color(c, a); }

// One kind's part of a column (as the GANTT aggregated columns draw it, 13.4.2 patterns).
void draw_part(ImDrawList* dl, ImVec2 a, ImVec2 b, TimelineMark k, Theme theme, float s) {
  const dsp::TimelineStyle& st = dsp::timeline_style(k);
  const ImU32 ink = dsp::series_color(st.color, theme);
  const ImU32 fill = (ink & ~IM_COL32_A_MASK) | (static_cast<ImU32>(255 * kPatternAlpha) << IM_COL32_A_SHIFT);
  switch (st.pattern) {
    case dsp::Pattern::FILL: dl->AddRectFilled(a, b, ink); break;
    case dsp::Pattern::DOTS:
      dl->AddRectFilled(a, b, fill);
      dsp::draw_dots(dl, a, b, ink, 3.0f * s, 0.75f * s);
      break;
    default: {
      const dsp::Hatch h = st.pattern == dsp::Pattern::HATCH_FORWARD ? dsp::Hatch::FORWARD : dsp::Hatch::BACK;
      dl->AddRectFilled(a, b, fill);
      dsp::draw_hatch(dl, a, b, h, ink, 4.0f * s, 1.0f);
      break;
    }
  }
}

// The missed-bin mark in the muted line color: a dotted outline over the whole height, with a cross if the bin is at
// least 6 pixels wide at screen scale 1.
void draw_missed(ImDrawList* dl, ImVec2 a, ImVec2 b, Theme t, float s) {
  const ImU32 col = im(t == Theme::DARK ? Color::MUTED_DARK : Color::GREY_40);
  const ImVec2 c(b.x, a.y);
  const ImVec2 d(a.x, b.y);
  dsp::draw_dotted_line(dl, a, c, col, 1.0f * s);
  dsp::draw_dotted_line(dl, c, b, col, 1.0f * s);
  dsp::draw_dotted_line(dl, b, d, col, 1.0f * s);
  dsp::draw_dotted_line(dl, d, a, col, 1.0f * s);
  if (b.x - a.x >= 6.0f * s) {
    dl->AddLine(a, b, col, 1.0f * s);
    dl->AddLine(c, d, col, 1.0f * s);
  }
}

class ResourcesPanel final : public Panel {
 public:
  Restore bookmark() override {
    return remember(x_min_, x_max_, follow_, fit_, selected_copy_, selected_id_, selected_bin_,
                    selected_cutoff_, last_truth_);
  }
  ResourcesPanel(SummarySource summary, MetricsWorker::Mode mode) : model_(mode), summary_(std::move(summary)) {}

  void draw(PanelContext& ctx) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

 private:
  void draw_contents(PanelContext& ctx);
  void x_range(const ViewModel& vm);
  void occupancy_plot(PanelContext& ctx, Theme theme, float h);
  void legend(PanelContext& ctx, Theme theme, const OccFrame& frame);
  void unom_plot(PanelContext& ctx, float h);
  void table(PanelContext& ctx, const TextTable& t, Theme theme);
  void cell(const TextCell& c, Theme theme, int id, Time cutoff);

  ResourcesModel model_;
  SummarySource summary_;
  double x_min_ = 0.0;     // shared x range of both plots (s)
  double x_max_ = 1.0;
  bool follow_ = true;
  bool fit_ = true;        // next frame: show the whole run
  std::uint64_t run_ = 0;  // the run on the page
  std::string selected_copy_;  // the value clicked last
  int selected_id_ = -1;
  std::optional<std::pair<Time,Time>> selected_bin_;
  Time selected_cutoff_ = 0;
  bool last_truth_ = false;
};

void ResourcesPanel::x_range(const ViewModel& vm) {
  const double t_end = static_cast<double>(vm.rs->t_end_us) / 1e6;
  if (const auto run = run_of(vm); run_ != run) {
    run_ = run;
    follow_ = true;
    fit_ = false;
    x_min_ = 0;
    x_max_ = std::clamp(t_end, 0.001, 10.0);
  }
  if (fit_) {
    x_min_ = 0.0;
    x_max_ = std::max(t_end, 1e-3);
    fit_ = false;
  }
  if (follow_) {
    const double w = std::max(x_max_ - x_min_, 1e-3);
    const double t = static_cast<double>(std::max<Time>(vm.t_disp_us, 0)) / 1e6;
    x_max_ = std::max(t, w);
    x_min_ = x_max_ - w;
  }
}

void ResourcesPanel::occupancy_plot(PanelContext& ctx, Theme theme, float h) {
  const ViewModel& vm = ctx.vm;
  const Strings& str = ctx.str;
  const std::string title = std::string(str.tr("panel.resources.plot.occ"));
  ImGui::TextWrapped("%s", title.c_str());
  ImGui::SetItemTooltip("%s", str.tr("panel.resources.plot.occ_tip"));
  constexpr ImPlotFlags kFlags = ImPlotFlags_NoLegend | ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect |
                                 ImPlotFlags_NoMouseText;
  const Time bin = vm.rs->gui.util_bin_us;
  const Time t_end = vm.rs->t_end_us;
  const Time show_until = vm.source == ViewSource::REPLAY ? std::max<Time>(vm.t_disp_us, 0)
                                                          : std::numeric_limits<Time>::max();
  const float width = ImGui::GetContentRegionAvail().x;
  const auto x0 = static_cast<Time>(std::floor(x_min_ * 1e6));
  const auto x1 = static_cast<Time>(std::ceil(x_max_ * 1e6));
  const OccFrame f = occ_frame(model_.occ().closed(), vm.occ_open, bin, t_end, show_until, x0, x1, width);
  legend(ctx, theme, f);
  if (!ImPlot::BeginPlot("##occupancy", ImVec2(-1.0f, h), kFlags)) return;
  ImPlot::SetupAxes(str.tr("panel.resources.plot.time"), nullptr);
  ImPlot::SetupAxisFormat(ImAxis_Y1, [](double fraction, char* buffer, int size, void*) {
    return std::snprintf(buffer, static_cast<std::size_t>(size), "%.0f %%", fraction * 100);
  });
  ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 1.0, ImPlotCond_Always);
  ImPlot::SetupAxisLinks(ImAxis_X1, &x_min_, &x_max_);
  ImPlot::PushPlotClipRect();
  ImDrawList* dl = ImPlot::GetPlotDrawList();
  const float s = ctx.scale;
  const bool hovered = ImPlot::IsPlotHovered();
  const ImPlotPoint mouse = ImPlot::GetPlotMousePos();
  const OccColumn* hit = nullptr;
  for (const OccColumn& c : f.columns) {
    const double a_s = static_cast<double>(c.t0) / 1e6;
    const double b_s = static_cast<double>(c.t1) / 1e6;
    if (selected_bin_ && c.t0 <= selected_bin_->first && selected_bin_->first < c.t1)
      dl->AddLine(ImPlot::PlotToPixels(a_s, 1.0), ImPlot::PlotToPixels(b_s, 1.0), ImGui::GetColorU32(ImGuiCol_PlotHistogram), 4 * s);
    if (hovered && mouse.x >= a_s && mouse.x < b_s) hit = &c;
    if (c.width_us == 0) {
      if (c.n_missed > 0) {
        draw_missed(dl, ImPlot::PlotToPixels(a_s, 1.0), ImPlot::PlotToPixels(b_s, 0.0), theme, s);
      }
      continue;
    }
    double y = 0.0;
    for (const StackKind& k : kStack) {
      const double fr = c.fraction(k.value);
      if (fr <= 0.0) continue;
      const ImVec2 p0 = ImPlot::PlotToPixels(a_s, y + fr);
      const ImVec2 p1 = ImPlot::PlotToPixels(b_s, y);
      draw_part(dl, ImVec2(p0.x, p0.y), ImVec2(std::max(p1.x, p0.x + 1.0f), p1.y), k.mark, theme, s);
      y += fr;
    }
    if (c.n_missed > 0) {   // a merged column with missing bins: the mark across the top
      draw_missed(dl, ImPlot::PlotToPixels(a_s, 1.0), ImPlot::PlotToPixels(b_s, 0.96), theme, s);
    }
    if (c.open) {   // an open bin: its values still grow (13.2.9); a dotted outline in the mark colour
      const ImU32 col = im(theme == Theme::DARK ? Color::WHITE : Color::BLACK);
      const ImVec2 p0 = ImPlot::PlotToPixels(a_s, 1.0);
      const ImVec2 p1 = ImPlot::PlotToPixels(b_s, 0.0);
      dsp::draw_dotted_line(dl, ImVec2(p0.x, p0.y), ImVec2(p0.x, p1.y), col, 1.0f * s);

    }
  }
  const double now = vm.t_disp_us / 1e6;
  if (now >= x_min_ && now <= x_max_)
    dsp::draw_dotted_line(dl, ImPlot::PlotToPixels(now, 1.), ImPlot::PlotToPixels(now, 0.),
                          im(dsp::body_text(theme)), s);
  ImPlot::PopPlotClipRect();
  ImPlot::EndPlot();
  if (f.columns.empty()) ImGui::TextWrapped("%s", str.tr("panel.resources.plot.no_bins"));
  if (hit != nullptr) {
    if (hit->width_us > 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      selected_copy_ = occ_copy_text(model_.occ().closed(), vm.occ_open, *hit);
      selected_bin_ = std::pair{hit->t0,hit->t1};
      selected_cutoff_ = std::min(hit->t1, vm.t_disp_us);
      selected_id_ = -1;
    }
    ImGui::BeginTooltip();
    const std::string a = time_readout(hit->t0);
    const std::string b = time_readout(hit->t1);
    if (hit->j0 == hit->j1) {
      ImGui::TextUnformatted(
          str.fmt("panel.resources.readout.bin", {{"j", std::to_string(hit->j0)}, {"a", a}, {"b", b}}).c_str());
    } else {
      ImGui::TextUnformatted(str.fmt("panel.resources.readout.bins", {{"j0", std::to_string(hit->j0)},
                                                                     {"j1", std::to_string(hit->j1)},
                                                                     {"a", a},
                                                                     {"b", b}})
                                 .c_str());
    }
    if (hit->n_missed > 0) {
      const std::string n = std::to_string(hit->n_missed);
      ImGui::TextUnformatted(str.fmt("panel.resources.readout.missed", {{"n", n}}).c_str());
    }
    if (hit->open) ImGui::TextUnformatted(str.tr("panel.resources.readout.open"));

    if (hit->width_us > 0 && ImGui::BeginTable("##occ_readout", 3, ImGuiTableFlags_SizingFixedFit)) {
      for (std::size_t k = 0; k < app::kOccValueCount; ++k) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const auto kind = std::find_if(kStack.begin(), kStack.end(), [k](const StackKind& lane) {
            return lane.value == k;
          });
          ImGui::TextUnformatted(kind == kStack.end() ? str.tr("panel.resources.legend.idle") : occupancy_name(*kind));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(duration_readout(hit->o[k]).c_str());
        ImGui::TableNextColumn();
        const std::string fr = share_text(hit->fraction(k));
        ImGui::TextColored(dsp::im_color4(dsp::muted_text(theme)), "%s", fr.c_str());
      }
      ImGui::EndTable();
    }
    ImGui::EndTooltip();
  }
}

void ResourcesPanel::legend(PanelContext& ctx, Theme theme, const OccFrame& frame) {
  std::array<bool, app::kOccValueCount> present{};
  for (const auto& column : frame.columns)
    for (std::size_t k = 0; k < present.size(); ++k) present[k] = present[k] || column.o[k] > 0;
  const float line = ImGui::GetTextLineHeight();
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  bool first = true;
  auto item = [&](const char* name, const char* tip, auto paint) {
    if (!first && ImGui::GetItemRectMax().x + 2 * ImGui::GetStyle().ItemSpacing.x + line + ImGui::CalcTextSize(name).x <= right) ImGui::SameLine();
    first = false;
    const auto a = ImGui::GetCursorScreenPos();
    ImGui::Dummy({line * .65f, line});
    paint(ImGui::GetWindowDrawList(), ImVec2(a.x, a.y + line * .2f), ImVec2(a.x + line * .65f, a.y + line * .8f));
    ImGui::SameLine(0, ctx.scale);
    ImGui::TextUnformatted(name);
    ImGui::SetItemTooltip("%s", tip);
  };
  for (const auto& lane : kStack) if (present[lane.value]) {
    const char* name = occupancy_name(lane);
    item(name, "Beam time for this job kind. Only activities present in this window are listed.", [&](auto dl, auto a, auto b) { draw_part(dl, a, b, lane.mark, theme, ctx.scale); });
  }
  if (present[app::kOccIdle])
    item("Idle", "Time when the antenna was idle.", [&](auto dl, auto a, auto b) { dl->AddRect(a, b, im(dsp::muted_text(theme))); });
  if (std::any_of(frame.columns.begin(), frame.columns.end(), [](const OccColumn& c) { return c.open; }))
    item("Current interval (incomplete)", "The last bar covers only the part of this interval simulated so far.",
         [&](auto dl, auto a, auto b) { dsp::draw_dotted_line(dl, a, b, im(dsp::body_text(theme)), ctx.scale); });
  if (ctx.vm.t_disp_us / 1e6 >= x_min_ && ctx.vm.t_disp_us / 1e6 <= x_max_)
    item("Current time", "The dotted line marks the current simulation or replay time.",
         [&](auto dl, auto a, auto b) { dsp::draw_dotted_line(dl, a, b, im(dsp::body_text(theme)), ctx.scale); });
  if (frame.n_missed)
    item("Missing", "No occupancy record arrived for this interval.", [&](auto dl, auto a, auto b) { draw_missed(dl, a, b, theme, ctx.scale); });
}

void ResourcesPanel::unom_plot(PanelContext& ctx, float h) {
  const ViewModel& vm = ctx.vm;
  const Strings& str = ctx.str;
  ImGui::TextWrapped("%s", str.tr("panel.resources.plot.unom"));
  ImGui::SetItemTooltip("%s", str.tr("panel.resources.plot.unom_tip"));
  std::vector<double> xs, ys;   // rt_metrics U_nom steps, closed at the end of the known values for the stairs
  if (const std::optional<RtResult>& r = model_.last()) {
    for (const auto& [t, u] : r->all.u_nom_steps) {
      xs.push_back(static_cast<double>(t) / 1e6);
      ys.push_back(100.0 * u);
    }
    if (!ys.empty()) {
      xs.push_back(static_cast<double>(r->unom_until) / 1e6);
      ys.push_back(ys.back());
    }
  }
  const auto x0 = static_cast<Time>(std::floor(x_min_ * 1e6));
  const auto x1 = static_cast<Time>(std::ceil(x_max_ * 1e6)) + 1;
  const double width_px = std::max(ImGui::GetContentRegionAvail().x, 1.0f);
  const std::vector<std::pair<Time, double>> pv = decimate_series(
      model_.plugin_unom(), x0, x1, width_px, vm.gui != nullptr ? vm.gui->series_max_points_per_px : 2);
  std::vector<double> px, py;
  for (const auto& [t, u] : pv) {
    px.push_back(static_cast<double>(t) / 1e6);
    py.push_back(100.0 * u);
  }
  double y_max = 105.0;
  for (const double y : ys) y_max = std::max(y_max, y * 1.1);
  for (const double y : py) y_max = std::max(y_max, y * 1.1);
  auto series_key = [&](const char* name, Color color, bool point) {
    const float line = ImGui::GetTextLineHeight();
    const auto a = ImGui::GetCursorScreenPos();
    const ImVec2 middle{a.x + line * .5f, a.y + line * .5f};
    const auto ink = dsp::series_color(color, ctx.theme);
    ImGui::Dummy({line, line});
    if (point) ImGui::GetWindowDrawList()->AddCircleFilled(middle, 2.f * ctx.scale, ink);
    else ImGui::GetWindowDrawList()->AddLine({a.x, middle.y}, {a.x + line, middle.y}, ink, 2.f * ctx.scale);
    ImGui::SameLine(0, ctx.scale);
    ImGui::TextUnformatted(name);
  };
  if (!xs.empty()) {
    series_key(str.tr("panel.resources.plot.unom_rt"), Color::SKY_BLUE, false);
    ImGui::SetItemTooltip("%s", str.tr("panel.resources.plot.unom_rt_tip"));
  }
  if (!px.empty()) {
    const auto name = std::string(str.tr("panel.resources.plot.unom_plugin")) + (px.size() == 1 ? " (one sample)" : "");
    if (!xs.empty()) ui::same_line_if_fits(("    " + name).c_str());
    series_key(name.c_str(), Color::ORANGE, true);
    ImGui::SetItemTooltip("%s", str.tr("panel.resources.plot.unom_plugin_tip"));
  }
  if (!ImPlot::BeginPlot("##unom", ImVec2(-1.0f, h), ImPlotFlags_NoLegend | ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText)) return;
  ImPlot::SetupAxes(str.tr("panel.resources.plot.time"), nullptr);
  ImPlot::SetupAxisFormat(ImAxis_Y1, "%.0f %%");
  ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, y_max, ImPlotCond_Always);
  ImPlot::SetupAxisLinks(ImAxis_X1, &x_min_, &x_max_);

  const std::string rt_label = std::string(str.tr("panel.resources.plot.unom_rt")) + "##rt";
  const std::string pv_label = std::string(str.tr("panel.resources.plot.unom_plugin")) + "##plugin";
  if (!xs.empty()) {
    ImPlotSpec spec;
    spec.LineColor = ImGui::ColorConvertU32ToFloat4(dsp::series_color(Color::SKY_BLUE, ctx.theme));
    spec.LineWeight = 2.0f * ctx.scale;
    ImPlot::PlotStairs(rt_label.c_str(), xs.data(), ys.data(), static_cast<int>(xs.size()), spec);

  }
  if (!px.empty()) {   // circles: the shape twin of the colour (REQ-GUI-016)
    ImPlotSpec spec;
    const ImVec4 col = ImGui::ColorConvertU32ToFloat4(dsp::series_color(Color::ORANGE, ctx.theme));
    spec.LineColor = col;
    spec.MarkerLineColor = col;
    spec.MarkerFillColor = col;
    spec.LineWeight = 1.0f * ctx.scale;
    spec.Marker = ImPlotMarker_Circle;
    spec.MarkerSize = 2.0f * ctx.scale;
    ImPlot::PlotLine(pv_label.c_str(), px.data(), py.data(), static_cast<int>(px.size()), spec);

  }
  ImPlot::EndPlot();
  if (xs.empty() && px.empty()) ImGui::TextWrapped("%s", str.tr("panel.resources.plot.no_load"));
}

void ResourcesPanel::cell(const TextCell& c, Theme theme, int id, Time cutoff) {
  if (c.copy.empty()) {
    dsp::fitted_text(c.text.empty() ? "—" : c.text, c.muted ? im(dsp::muted_text(theme)) : 0);
  } else {
    ImGui::PushID(id);
    std::string caption = c.text;
    const float width = ImGui::GetContentRegionAvail().x;
    std::size_t start = 0;
    while (width > 0 && ImGui::CalcTextSize(caption.c_str() + start).x > width) {
      auto split = caption.find(' ', start);
      if (split == caption.npos) break;
      for (auto next = caption.find(' ', split + 1); next != caption.npos; next = caption.find(' ', split + 1)) {
        if (ImGui::CalcTextSize(caption.data() + start, caption.data() + next).x > width) break;
        split = next;
      }
      caption[split] = '\n';
      start = split + 1;
    }
    const std::string label = caption + "###measurement";
    if (ImGui::Selectable(label.c_str(), id == selected_id_)) {
      selected_copy_ = c.copy;
      selected_cutoff_ = cutoff;
      selected_bin_.reset();
      selected_id_ = id;
    }
    ImGui::SetItemTooltip("%s", c.text.c_str());
    ImGui::PopID();
  }
  if (id == selected_id_ && !c.copy.empty()) {
    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, im(Color::GREY_40, 0.6));
  }

}

void ResourcesPanel::table(PanelContext& ctx, const TextTable& source, Theme theme) {
  // On narrow screens transpose wide records without losing the row identity or the column heading.
  TextTable compact;
  const bool counters = source.id == "engine";
  if (counters || source.id == "revisit" || source.id == "jobs" ||
      source.id == "plugins" || source.id == "summary") {
    compact.id = source.id;
    compact.title = source.title;
    compact.notes = source.notes;
    compact.heads = {"Quantity", ctx.str.tr("panel.resources.head.token"), "Value"};
    for (const auto& row : source.rows) {
      if (source.id == "plugins") {
        compact.rows.push_back({row[1], row[0], row[2]});
        continue;
      }
      const bool summary = source.id == "summary";
      for (std::size_t i = summary ? 2 : 1; i < row.size() && i < source.heads.size(); ++i) {
        const auto& value = row[i];
        if ((counters || summary) && value.text.empty()) continue;
        auto name = row.front();
        if (summary) {
          name.text += " · " + row[1].text;
          if (i == 4) name.text += " · " + source.heads[i];
        } else if (!counters) {
          name.text += " · " + source.heads[i];
        }
        const bool estimate = counters ? i == 2 : summary ? i > 2 :
                              (source.id == "revisit" && i <= 2) || value.display;
        const bool missing = value.text == "Unavailable" || value.text == "Not recorded" || value.text.empty();
        const char* recorder = missing ? "—" : estimate ? "GUI estimate" : "Engine";
        compact.rows.push_back({std::move(name), {recorder, row.front().copy}, value});
      }
    }
  }
  const TextTable& t = compact.id.empty() ? source : compact;
  const auto section_top = ImGui::GetCursorScreenPos();

  ImGui::SeparatorText(t.title.c_str());
  ImGui::SetItemTooltip("%s", ctx.str.tr("panel.resources." + t.id + ".title_tip"));
  for (const std::string& n : t.notes) {
    ImGui::PushStyleColor(ImGuiCol_Text, dsp::im_color4(dsp::muted_text(theme)));
    ImGui::TextWrapped("%s", n.c_str());
    caption_help(ctx.str, "panel.resources.", n);
    ImGui::PopStyleColor();
  }
  if (t.rows.empty()) {
    ImGui::TextUnformatted(t.id == "plugins" || t.id == "warnings" ? "None" : "No measurements available.");
    return;
  }
  if (t.heads.empty()) return;
  const int n = static_cast<int>(t.heads.size());
  const int base = static_cast<int>(std::hash<std::string>{}(t.id) & 0x7FFF) << 14;
  const auto clip_top = ImGui::GetWindowDrawList()->GetClipRectMin().y;
  const bool wide = n > 5;
  const auto sizing = wide ? ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX : ImGuiTableFlags_SizingStretchProp;
  const auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_NoSavedSettings | sizing;
  const float height = wide ? (static_cast<float>(t.rows.size()) + 1) *
      (ImGui::GetTextLineHeight() + 2 * ImGui::GetStyle().CellPadding.y) + ImGui::GetStyle().ScrollbarSize + 3 : 0;
  if (!ImGui::BeginTable(t.id.c_str(), n, flags, ImVec2(0, height))) return;
  const bool measured = n == 3 && t.heads[1] == ctx.str.tr("panel.resources.head.token");
  auto setup_columns = [&] {
    for (int i = 0; i < n; ++i) {
      const char* name = t.heads[i].c_str();
      if (t.id == "warnings" && i == 1)
        ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthFixed, std::max(ImGui::CalcTextSize(name).x, ImGui::CalcTextSize("99,999").x));
      else if (wide) ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthFixed);
      else ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthStretch,
                                   i == 0 && n == 3 ? 2.5f : 1.f);
    }
  };
  setup_columns();
  ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
  for (int col = 0; col < n; ++col) {
    if (!ImGui::TableSetColumnIndex(col)) continue;
    ImGui::TableHeader(ImGui::TableGetColumnName(col));
    if (t.id == "warnings" && col == 1) ImGui::SetItemTooltip("%s", ctx.str.tr("panel.resources.head.warning_count_tip"));
    else caption_help(ctx.str, "panel.resources.head.", t.heads[col]);
  }

  const float head_height = 2 * ui::row_height();
  const bool pinned = section_top.y < clip_top &&
      ImGui::GetCurrentTable()->RowPosY2 + t.rows.size() * ui::row_height() >= clip_top + head_height + ui::row_height();
  for (std::size_t r = 0; r < t.rows.size(); ++r) {
    ImGui::TableNextRow(ImGuiTableRowFlags_None, ui::row_height());
    if (pinned && ImGui::GetCurrentTable()->RowPosY1 < clip_top + head_height) continue;
    for (std::size_t k = 0; k < t.rows[r].size() && static_cast<int>(k) < n; ++k) {
      ImGui::TableNextColumn();
      ImGui::PushID(static_cast<int>(r * 64 + k));
      auto shown = t.rows[r][k];
      if (measured && k == 0 && compact.id.empty()) shown.copy = t.rows[r][1].copy;
      if (measured && k == 1 && compact.id.empty()) shown = {t.rows[r][2].copy.empty() ? "" : t.rows[r][2].display ? "GUI estimate" : "Engine", "", false, false};
      if (measured && k == 1 && t.id != "plugins") shown.copy.clear();
      cell(shown, theme, base + static_cast<int>(r * 64 + k), ctx.vm.t_disp_us);
      if ((shown.text == "Unavailable" || shown.text == "Not recorded") && ctx.vm.rs)
        ImGui::SetItemTooltip("%s", missing_readout({}, ctx.vm.rs->log_level).hint.c_str());
      else if (k == 0) {
        const auto& key = t.rows[r][k].copy;
        const auto variant = variant_text(key);
        const auto percentile_at = shown.text.rfind(" · P");
        if (t.id == "revisit" && percentile_at != std::string::npos) {
          const auto start = percentile_at + std::string_view(" · P").size();
          const auto percentile = shown.text.substr(start, shown.text.find(' ', start) - start);
          ImGui::SetItemTooltip("P%s: %s %% of the intervals are at most this long.", percentile.c_str(), percentile.c_str());
        } else if (t.id == "warnings" && variant.recognized) ImGui::SetItemTooltip("%s", variant.tooltip);
        else {
          caption_help(ctx.str, "panel.resources.row.", shown.text);
          caption_help(ctx.str, "panel.resources.counter.", shown.text);
          std::string tip_key = "compare.metric_tip.";
          const auto& token = measured ? t.rows[r][1].copy : key;
          for (const char ch : token) tip_key += ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
          if (token == "CLAMP_FRAC") ImGui::SetItemTooltip("%s", ctx.str.tr("panel.resources.row.clamp_frac_tip"));
          else if (token == "N_JOBS_UNSERVED" && last_update(ctx.vm))
            ImGui::SetItemTooltip("%s", ctx.str.tr("panel.resources.counter.unserved_last_tip"));
          else if (const auto* meaning = ctx.str.find(tip_key)) ImGui::SetItemTooltip("%s", meaning->en);
        }
      }
      else caption_help(ctx.str, "panel.resources.match.", t.rows[r][k].text);
      ImGui::PopID();
    }
  }
  ImGui::EndTable();
  const auto after = ImGui::GetCursorScreenPos();
  if (pinned) {
    ImGui::PushID(t.id.c_str());
    ImGui::SetCursorScreenPos({section_top.x, std::min(clip_top, after.y - head_height)});
    if (ImGui::BeginTable("##visible_head", n, flags & ~ImGuiTableFlags_ScrollX)) {
      setup_columns();
      ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
      ImGui::TableNextColumn();
      const auto* table = ImGui::GetCurrentTable();
      const auto clip = ImGui::GetCurrentWindow()->ClipRect;
      ImGui::PushClipRect(clip.Min, {table->InnerClipRect.Max.x, clip.Max.y}, false);
      ImGui::TextUnformatted(t.title.c_str());
      ImGui::PopClipRect();
      ImGui::TableHeadersRow();
      ImGui::EndTable();
    }
    ImGui::PopID();
    ImGui::SetCursorScreenPos(after);
  }
}

void ResourcesPanel::draw(PanelContext& ctx) {
  // Keep the workspace tabs above the scrolling charts and measurement tables.
  if (ImGui::BeginChild("##resource_measurements", ImVec2(0, 0))) draw_contents(ctx);
  ImGui::EndChild();
}

void ResourcesPanel::draw_contents(PanelContext& ctx) {
  const ViewModel& vm = ctx.vm;
  if (last_truth_ != vm.truth_shown || run_ != run_of(vm) ||
      (vm.source == ViewSource::REPLAY && selected_cutoff_ > vm.t_disp_us)) {
    selected_copy_.clear();
    selected_bin_.reset();
    selected_id_ = -1;
    selected_cutoff_ = 0;
  }
  last_truth_ = vm.truth_shown;
  model_.update(vm, ctx.str, summary_ ? summary_(vm) : nullptr);
  const ResourcesView& v = model_.view();
  ctx.truth_drawn = ctx.truth_drawn || v.truth_drawn;
  const Theme theme = ctx.theme;
  if (vm.rs == nullptr || vm.stores == nullptr || vm.source == ViewSource::NONE) {
    if (vm.state != GuiState::STARTING)
      ImGui::TextColored(dsp::im_color4(dsp::muted_text(theme)), "%s", v.source.c_str());
    return;
  }
  if (v.from_summary) {
    ImGui::TextUnformatted(v.source.c_str());
    ImGui::SetItemTooltip("%s", ctx.str.tr("panel.resources.source.summary_tip"));
  } else {
    const bool replay = vm.source == ViewSource::REPLAY;
    const char* stream = ctx.str.tr(replay ? "panel.resources.source.recorded" : "panel.resources.source.live");
    if (!replay && vm.state == GuiState::FINISHED) stream = ctx.str.tr("identity.finished");
    if (!replay && vm.state == GuiState::ABORTED)
      stream = vm.run && vm.run->outcome && vm.run->outcome->result.status == RunStatus::ABORT_USER ? ctx.str.tr("scene.stopped") :
               vm.run && vm.run->outcome && vm.run->outcome->result.status == RunStatus::ABORT_IO ? ctx.str.tr("recovery.not_saved") : ctx.str.tr("scene.failed");
    const auto time = time_readout(vm.t_disp_us);
    const char* source_tip = ctx.str.tr(replay ? "panel.resources.source.recorded_tip" : "panel.resources.source.live_tip");
    if (!model_.last())
      ImGui::TextWrapped("%s", v.source.c_str());
    else if (!replay && (vm.state == GuiState::PAUSED || vm.state == GuiState::RUNNING))
      ImGui::TextWrapped("%s · %s · The final queue count is available when the run ends.", stream, v.source.c_str());
    else ImGui::TextWrapped("%s · %s", stream, v.source.c_str());
    if (vm.state == GuiState::RUNNING) {
      const double hz = vm.gui ? vm.gui->text_refresh_hz : vm.rs->gui.text_refresh_hz;
      ImGui::SetItemTooltip("%s Updated every %s wall seconds, last at %s.", source_tip,
                            plain_number(1.0 / std::max(1.0, hz)).c_str(), time.c_str());
    } else if (vm.state == GuiState::PAUSED) {
      ImGui::SetItemTooltip("%s Paused at %s.", source_tip, time.c_str());
    } else ImGui::SetItemTooltip("%s", source_tip);
  }
  for (const std::string& n : v.notes) {
    if (n == ctx.str.tr("panel.resources.note.no_l3")) {
      if (ui::link("Recording level L3"))
        ctx.actions.reveal({ScreenId::SETTINGS, DestinationKind::SCREEN, "Recording"});
      ImGui::SetItemTooltip("%s", ctx.str.tr("panel.resources.note.no_l3_tip"));
      ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
      ImGui::AlignTextToFramePadding();
      ImGui::TextWrapped("adds deadline and gap details.");
    } else {
      ImGui::TextWrapped("%s", n.c_str());
      caption_help(ctx.str, "panel.resources.note.", n);
    }
  }
  x_range(vm);
  sim::gui::ui::checkbox(ctx.str.tr("panel.resources.follow"), &follow_);
  ImGui::SetItemTooltip("%s", ctx.str.tr("panel.resources.follow_tip"));
  ui::same_line_if_fits(ctx.str.tr("panel.resources.fit"));
  if (ui::ordinary_action(ctx.str.tr("panel.resources.fit"))) {
    fit_ = true;
    follow_ = false;
  }
  ImGui::SetItemTooltip("%s", ctx.str.tr("panel.resources.fit_tip"));
  ui::same_line_if_fits("Copy exact value");
  ImGui::BeginDisabled(selected_copy_.empty());
  if (ui::ordinary_action("Copy exact value")) ctx.actions.copy_text(selected_copy_);
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", selected_copy_.empty() ? "Select a measured cell or occupancy interval." : "Copy the selected measurement at its recorded precision.");
  if (selected_bin_) ImGui::Text("Selected interval  %s", time_range(selected_bin_->first, selected_bin_->second).c_str());
  const float avail = ImGui::GetContentRegionAvail().y;
  const float plot_h = std::max(11.0f * ImGui::GetTextLineHeight(), avail * 0.24f);
  occupancy_plot(ctx, theme, plot_h);
  ImGui::Spacing();
  unom_plot(ctx, plot_h + ImGui::GetFrameHeightWithSpacing());
  for (const TextTable& t : v.tables) table(ctx, t, theme);
}

bool ResourcesPanel::on_shortcut(PanelShortcut k, PanelContext& ctx) {
  switch (k) {
    case PanelShortcut::COPY: {
      if (last_truth_ != ctx.vm.truth_shown || run_ != run_of(ctx.vm) ||
          (ctx.vm.source == ViewSource::REPLAY && selected_cutoff_ > ctx.vm.t_disp_us)) return false;
      const std::string& text = selected_copy_;
      if (text.empty()) return false;
      ctx.actions.copy_text(text);
      return true;
    }
    case PanelShortcut::FIT:
      fit_ = true;
      follow_ = false;
      return true;
    case PanelShortcut::FOLLOW:
      follow_ = !follow_;
      return true;
    case PanelShortcut::FILTER: return false;
  }
  return false;
}

}  // namespace

std::unique_ptr<Panel> make_resources_panel(SummarySource summary, MetricsWorker::Mode mode) {
  return std::make_unique<ResourcesPanel>(std::move(summary), mode);
}

}  // namespace resources

namespace panels {
std::unique_ptr<Panel> make_resources_panel() {
  // summary.csv of the view model's run folder (FINISHED, ABORTED, REPLAY, COMPARE run A).
  auto source = std::make_shared<resources::RunFolderSummary>();
  return resources::make_resources_panel([source](const ViewModel& vm) { return source->get(vm); });
}
}  // namespace panels

}  // namespace sim::gui
