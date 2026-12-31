// SPDX-License-Identifier: MIT
#include "gui/panels/resources/resources_model.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <functional>
#include "gui/model/display_text.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include <string_view>

#include "core/records/codes.hpp"
#include "core/records/log_codes.hpp"
#include "gui/display/display_labels.hpp"
#include "gui/display/number_text.hpp"
#include "gui/model/truth_filter.hpp"

namespace sim::gui::resources {

namespace {

namespace rec = core::records;
namespace dsp = display;

// ceil(10^6 / hz) us for GuiParams::text_refresh_hz ([1, 60], 13.6.1); outside the range the default 4 Hz.
std::int64_t period_us(double hz) noexcept {
  if (!(hz >= 1.0 && hz <= 60.0)) hz = 4.0;
  return static_cast<std::int64_t>(std::ceil(1e6 / hz));
}

std::uint64_t mix(std::uint64_t h, std::uint64_t v) noexcept {
  return (h ^ v) * 0x100000001B3ull + 0x9E3779B97F4A7C15ull;
}

std::string_view form_token(rec::Form f) noexcept {
  switch (f) {
    case rec::Form::RATIO: return "RATIO";
    case rec::Form::RMS: return "RMS";
    case rec::Form::MEAN: return "MEAN";
    case rec::Form::QUANT: return "QUANT";
    case rec::Form::COUNT: return "COUNT";
    default: return "";
  }
}

std::string_view metric_token(std::uint32_t e) noexcept {
  for (const rec::SummaryRowDef& d : rec::kCh11MetricRows) {
    if (d.e == e) return d.metric;
  }
  return {};
}

// The CH11 equation of a running RT value: the EQ ID of its display copy (13.4.4).
std::string_view eq_of(std::uint32_t e) noexcept {
  if (e >= 36 && e <= 41) return "EQ-11-031";
  if (e == 42 || e == 43) return "EQ-11-032";
  if (e >= 76 && e <= 79) return "EQ-11-030";
  if (e >= 83 && e <= 86) return "EQ-11-057";
  return "EQ-11-029";   // 27 - 31, 44, 69, 70
}

const eval::RtMetric* find_metric(const eval::RtValues& v, std::uint32_t e) noexcept {
  for (const eval::RtMetric& m : v.metrics) {
    if (m.e == e) return &m;
  }
  return nullptr;
}

std::string with_unit(std::string text, std::string_view unit) {
  if (!text.empty() && !unit.empty()) {
    text += ' ';
    text += unit;
  }
  return text;
}

// A summary.csv-style value (token suffix decides the unit and digits, 13.4.4) from a binary64 value.
std::string value_text(std::string_view token, std::string_view form, double v) {
  if (token.ends_with("_FRAC")) return share_text(v);
  if (token.ends_with("_US")) return with_unit(decimal_text(v / 1000., 3), "ms");
  return with_unit(dsp::summary_value_text(token, form, dsp::shortest_text(v)), dsp::summary_unit(token));
}

struct Ctx {
  const Strings& str;
  const RtResult* last;          // null: no calculation yet
  const SummaryTable* summary;   // non-null: FINISHED values come from summary.csv
  bool l3;
};

// The number behind metric_cell: the summary.csv value, or v_r of the last calculation.
std::optional<double> metric_number(const Ctx& c, std::uint32_t e) {
  if (c.summary != nullptr) {
    if (const SummaryRow* row = c.summary->metric_row(e)) {
      double d = 0.0;
      const auto [p, ec] = std::from_chars(row->value.data(), row->value.data() + row->value.size(), d);
      if (ec == std::errc{} && p == row->value.data() + row->value.size() && !row->value.empty()) return d;
      return std::nullopt;
    }
  }
  if (c.last == nullptr || (!c.l3 && needs_l3_rows(e))) return std::nullopt;
  const eval::RtMetric* m = find_metric(c.last->all, e);
  return m != nullptr ? metric_value(*m, c.last->quantiles) : std::nullopt;
}

// One metric value of rt_metrics, or of summary.csv when the screen shows the run-end file.
TextCell metric_cell(const Ctx& c, std::uint32_t e) {
  const std::string_view token = metric_token(e);
  if (c.summary != nullptr) {
    if (const SummaryRow* row = c.summary->metric_row(e)) {
      return TextCell{value_text(token, row->form, metric_number(c, e).value_or(std::numeric_limits<double>::quiet_NaN())),
                      row->value, false, false};
    }
  }
  if (!c.l3 && needs_l3_rows(e)) return {"Unavailable", "", true, false};
  if (c.last == nullptr) return {};
  const eval::RtMetric* m = find_metric(c.last->all, e);
  if (m == nullptr) return {};
  const std::optional<double> v = metric_value(*m, c.last->quantiles);
  if (!v) return {};
  return TextCell{value_text(token, form_token(m->form), *v), dsp::display_copy_text(*v, eq_of(e)), false, true};
}

// A count of rt_metrics (counts or side values), or the summary.csv count row of the same name and group.
TextCell rt_count_cell(const Ctx& c, std::string_view name, std::string_view group, std::optional<std::int64_t> v,
                       std::string_view eq, bool duration) {
  if (c.summary != nullptr && !group.empty()) {
    if (const SummaryRow* row = c.summary->count_row(name, group)) {
      std::int64_t count = 0;
      const auto [end, error] = std::from_chars(row->value.data(), row->value.data() + row->value.size(), count);
      if (error == std::errc{} && end == row->value.data() + row->value.size())
        return TextCell{duration ? duration_readout(count) : grouped_integer(count), row->value, false, false};
      return {};
    }
  }
  if (!v) return {};
  if (duration) {
    return TextCell{duration_readout(*v),
                    dsp::display_copy_text(static_cast<double>(*v), eq), false, true};
  }
  return TextCell{grouped_integer(*v), dsp::display_copy_text(static_cast<double>(*v), eq), false, true};
}

std::optional<std::int64_t> rt_count(const RtResult* last, std::size_t i) {
  if (last == nullptr || i >= last->all.counts.size()) return std::nullopt;
  return last->all.counts[i].value;
}
std::optional<std::int64_t> rt_side(const RtResult* last, std::string_view name) {
  if (last == nullptr) return std::nullopt;
  for (const eval::RtCount& s : last->all.side) {
    if (s.name == name) return s.value;
  }
  return std::nullopt;
}

TextCell label(std::string text) { return TextCell{std::move(text), "", false, false}; }
TextCell token_cell(std::string_view t) { return TextCell{std::string(t), std::string(t), true, false}; }
TextCell exact_int(std::int64_t v) { return TextCell{grouped_integer(v), std::to_string(v), false, false}; }
// The number of jobs that waited at the end of the run.
TextCell waiting_cell(const ViewModel& vm, std::int64_t v) {
  return vm.waiting_recorded ? exact_int(v) : TextCell{"Not recorded", "", true, false};
}

std::string counter_name(std::string_view code, const Strings& str) {
  for (const auto& [token, key] : {std::pair{"N_TRACKS", "tracks"}, {"N_LOOKS", "looks"},
           {"N_JOBS_DISCARDED", "discarded"}, {"N_JOBS_CANCELLED", "cancelled"}, {"N_JOBS_UNSERVED", "unserved"},
           {"N_CLAMP", "clamps"}, {"N_STOPS", "stops"}, {"N_DECISIONS", "decisions"}})
    if (code == token) return str.tr(std::string("panel.resources.counter.") + key);
  std::string key = "compare.metric.";
  for (const char ch : code) key += ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
  if (const auto* name = str.find(key)) return name->en;
  const auto entry = variant_text(code);
  if (entry.recognized) return entry.name;
  if (code.starts_with("W-")) return "Recorded warning";
  return readable_token(code);
}

TextTable occupancy_table(const Ctx& c, const ViewModel& vm) {
  TextTable t;
  t.id = "occupancy";
  t.title = c.str.tr("panel.resources.occupancy.title");
  t.heads = {c.str.tr("panel.resources.head.quantity"), c.str.tr("panel.resources.head.token"),
             c.str.tr("panel.resources.head.value")};
  constexpr std::pair<std::uint32_t, const char*> lanes[]{
      {38, "occ_search_frac"}, {37, "occ_init_confirm_frac"}, {36, "occ_track_frac"},
      {40, "occ_overhead_frac"}, {39, "occ_reserved_frac"}, {41, "occ_idle_frac"}};
  for (const auto& [metric, name] : lanes)
    t.rows.push_back({label(c.str.tr(std::string("compare.metric.") + name)), token_cell(metric_token(metric)), metric_cell(c, metric)});
  if (vm.rs != nullptr) {
    const double rho = vm.rs->search.rho_s;
    t.rows.push_back({label(c.str.tr("panel.resources.row.search_declared")), token_cell("search.rho_s"),
                      TextCell{share_text(rho), dsp::shortest_text(rho), false, false}});
  }
  return t;
}

TextTable unom_table(const Ctx& c, const ViewModel& vm) {
  TextTable t;
  t.id = "unom";
  t.title = c.str.tr("panel.resources.unom.title");
  t.heads = {c.str.tr("panel.resources.head.quantity"), c.str.tr("panel.resources.head.token"),
             c.str.tr("panel.resources.head.value")};
  t.rows.push_back(
      {label(c.str.tr("compare.metric.u_nom_mean_frac")), token_cell(metric_token(42)), metric_cell(c, 42)});
  t.rows.push_back(
      {label(c.str.tr("compare.metric.u_nom_end_frac")), token_cell(metric_token(43)), metric_cell(c, 43)});
  // Show the number of explicit requests (N_TRACK_JOBS_EXPLICIT) when L3 rows are available.
  const std::optional<std::int64_t> n_explicit = c.l3 ? rt_side(c.last, "N_TRACK_JOBS_EXPLICIT") : std::nullopt;
  t.rows.push_back({label(c.str.tr("panel.resources.row.explicit")), token_cell("N_TRACK_JOBS_EXPLICIT"),
                    c.l3 ? rt_count_cell(c, "N_TRACK_JOBS_EXPLICIT", "", n_explicit, "EQ-11-032", false)
                         : TextCell{"Unavailable", "", true, false}});
  if (vm.source == ViewSource::LIVE && vm.beam != nullptr) {
    const double u = vm.beam->u_nom;
    t.rows.push_back({label(c.str.tr("panel.resources.row.unom_plugin")), token_cell("u_nom"),
                      TextCell{share_text(u), dsp::shortest_text(u), false, false}});
  }
  return t;
}

TextTable revisit_table(const Ctx& c) {
  TextTable t;
  t.id = "revisit";
  t.title = c.str.tr("panel.resources.revisit.title");
  const std::vector<double> q = c.last != nullptr ? c.last->quantiles : std::vector<double>{};
  t.heads = {c.str.tr("panel.resources.head.class"), c.str.tr("panel.resources.head.tracks"),
             c.str.tr("panel.resources.head.intervals"), c.str.tr("panel.resources.head.mean")};
  for (const double p : q) t.heads.push_back(p == 0.5 ? "P50 (median)" : "P" + plain_number(100 * p));
  t.heads.push_back(c.str.tr("panel.resources.head.max"));
  t.heads.push_back(c.str.tr("panel.resources.head.gap"));
  if (c.last == nullptr) return t;
  auto row_of = [&](std::string name, std::size_t n_tracks, const eval::RtValues& rt, bool from_summary) {
    std::vector<TextCell> r;
    r.push_back(label(std::move(name)));
    r.push_back(TextCell{grouped_integer(n_tracks), std::to_string(n_tracks), false, false});
    const eval::RtMetric* m76 = find_metric(rt, 76);
    const eval::RtMetric* m77 = find_metric(rt, 77);
    const eval::RtMetric* m79 = find_metric(rt, 79);
    const auto n = m76 != nullptr ? static_cast<std::int64_t>(m76->b) : 0;
    r.push_back(TextCell{grouped_integer(n), dsp::display_copy_text(static_cast<double>(n), "EQ-11-030"), false, true});
    const Ctx own{c.str, nullptr, from_summary ? c.summary : nullptr, c.l3};
    auto value = [&](const eval::RtMetric* m, std::uint32_t e) {
      if (from_summary) {
        if (TextCell s = metric_cell(own, e); !s.copy.empty()) return s;
      }
      if (!c.l3 && needs_l3_rows(e)) return TextCell{"Unavailable", "", true, false};
      if (m == nullptr) return TextCell{};
      const std::optional<double> v = metric_value(*m, q);
      if (!v) return TextCell{};
      return TextCell{value_text(metric_token(e), form_token(m->form), *v), dsp::display_copy_text(*v, "EQ-11-030"),
                      false, true};
    };
    r.push_back(value(m76, 76));
    for (const double p : q) {   // quantiles of the metric-77 multiset by EQ-11-041
      if (m77 == nullptr || m77->samples.empty()) {
        r.emplace_back();
        continue;
      }
      const double v = eval::quantile_nearest_rank(m77->samples, p);
      r.push_back(TextCell{value_text(metric_token(77), "QUANT", v), dsp::display_copy_text(v, "EQ-11-041"), false,
                           true});
    }
    r.push_back(value(m77, 77));
    r.push_back(value(m79, 79));
    return r;
  };
  t.rows.push_back(row_of(c.str.tr("panel.resources.all_classes"), c.last->n_tracks, c.last->all, true));
  for (const ClassValues& v : c.last->classes) t.rows.push_back(row_of(variant_cell(v.cls), v.n_tracks, v.rt, false));
  if (c.last->n_unclassified > 0) {
    t.notes.push_back(count_text(c.last->n_unclassified, "confirmed track has", "confirmed tracks have") + " no known class. Counted only under All classes.");
  }
  // Put the unit on the measurement label in both the wide and the transposed table.
  for (std::size_t column = 3; column < t.heads.size(); ++column) {
    const auto metric = column + 1 == t.heads.size() ? 79u : column == 3 ? 76u : 77u;
    const auto token = metric_token(metric);
    const auto unit = token.ends_with("_FRAC") ? std::string("%") : std::string(dsp::summary_unit(token));
    if (unit.empty()) continue;
    t.heads[column] += " (" + unit + ")";
    const auto suffix = " " + unit;
    for (auto& row : t.rows) if (row[column].text.ends_with(suffix))
      row[column].text.resize(row[column].text.size() - suffix.size());
  }
  return t;
}

std::string measurement_name(const Ctx& c, const ViewModel& vm, std::int64_t e, std::string_view token) {
  if (e >= 28 && e <= 30) {
    const auto* quantiles = c.last ? &c.last->quantiles : vm.rs ? &vm.rs->rt_quantiles : nullptr;
    if (quantiles) {
      const auto percentile = quant_p(static_cast<std::uint32_t>(e), *quantiles);
      if (percentile)
        return "Tracking lateness · P" + plain_number(100 * *percentile) +
               (*percentile == .5 ? " (median)" : "");
    }
  }
  return counter_name(token, c.str);
}

TextTable deadlines_table(const Ctx& c, const ViewModel& vm) {
  TextTable t;
  t.id = "deadlines";
  t.title = c.str.tr("panel.resources.deadlines.title");
  t.heads = {c.str.tr("panel.resources.head.quantity"), c.str.tr("panel.resources.head.token"),
             c.str.tr("panel.resources.head.value")};
  auto metric = [&](std::uint32_t e) {
    const auto token = metric_token(e);
    t.rows.push_back({label(measurement_name(c, vm, e, token)), token_cell(token), metric_cell(c, e)});
  };
  metric(27);
  t.rows.push_back({label(c.str.tr("panel.resources.row.dl_exec")), token_cell("DEADLINE_MISS_EXECUTED"),
                    rt_count_cell(c, "DEADLINE_MISS_EXECUTED", "", rt_side(c.last, "DEADLINE_MISS_EXECUTED"),
                                  "EQ-11-029", false)});
  t.rows.push_back({label(c.str.tr("panel.resources.row.dl_unexec")), token_cell("DEADLINE_MISS_UNEXECUTED"),
                    rt_count_cell(c, "DEADLINE_MISS_UNEXECUTED", "", rt_side(c.last, "DEADLINE_MISS_UNEXECUTED"),
                                  "EQ-11-029", false)});
  if (vm.counters != nullptr) {
    t.rows.push_back({label(c.str.tr("panel.resources.row.dl_engine")), token_cell("DEADLINE_MISS"),
                      exact_int(vm.counters->deadline_misses)});
  }
  for (const auto e : {28u, 29u, 30u, 31u, 83u, 84u, 85u, 86u, 87u}) metric(e);
  return t;
}

// The name of the number of waiting jobs. It carries the time of the number if the run ended after the last update.
std::string waiting_name(const ViewModel& vm, const Strings& str) {
  const auto t = last_update(vm);
  return t ? str.fmt("panel.resources.counter.unserved_last", {{"t", time_readout(*t)}}) :
             counter_name("N_JOBS_UNSERVED", str);
}

TextTable jobs_table(const Ctx& c, const ViewModel& vm, bool ended) {
  TextTable t;
  t.id = "jobs";
  t.title = c.str.tr("panel.resources.jobs.title");
  t.heads = {c.str.tr("panel.resources.head.count"), "Search", "Start tracks", "Confirm tracks", "Track"};
  constexpr std::string_view kNames[] = {"N_LOOKS", "N_JOBS_DISCARDED", "N_JOBS_CANCELLED", "N_JOBS_UNSERVED"};
  for (std::size_t r = 0; r < (ended ? 4u : 3u); ++r) {
    auto label = token_cell(kNames[r]);
    label.text = r == 3 ? waiting_name(vm, c.str) : counter_name(kNames[r], c.str);
    std::vector<TextCell> row{std::move(label)};
    for (const std::size_t k : {3u, 1u, 2u, 0u}) {
      if (r == 3) {
        const auto count = std::count_if(vm.unstarted.begin(), vm.unstarted.end(),
            [k](const JobRow& job) { return static_cast<unsigned>(job.kind) == k + 1; });
        row.push_back(waiting_cell(vm, count));
      } else {
        row.push_back(rt_count_cell(c, kNames[r], count_group(r * 4 + k), rt_count(c.last, r * 4 + k),
                                    "EQ-11-029", false));
      }
    }
    t.rows.push_back(std::move(row));
  }
  return t;
}

TextTable counters_table(const Ctx& c) {
  TextTable t;
  t.id = "counters";
  t.title = c.str.tr("panel.resources.counters.title");
  t.heads = {c.str.tr("panel.resources.head.quantity"), c.str.tr("panel.resources.head.token"),
             c.str.tr("panel.resources.head.value")};
  t.rows.push_back({label(c.str.tr("panel.resources.row.clamps")), token_cell("N_CLAMP"),
                    rt_count_cell(c, "N_CLAMP", "ALL", rt_count(c.last, 16), "EQ-11-029", false)});
  t.rows.push_back({label(c.str.tr("panel.resources.row.clamp_frac")), token_cell(metric_token(44)),
                    metric_cell(c, 44)});
  constexpr std::string_view kKind = "DECISION";   // the one stop kind (CH12 12.6.4 N_STOPS)
  t.rows.push_back({label(c.str.tr("panel.resources.row.stops")), token_cell("N_STOPS"),
                    rt_count_cell(c, "N_STOPS", kKind, rt_count(c.last, 17), "EQ-11-031", false)});
  const std::string side = "STOP_TIME_" + std::string(kKind) + "_US";
  t.rows.push_back({label(c.str.tr("panel.resources.row.stop_time")), token_cell(side),
                    rt_count_cell(c, side, "", rt_side(c.last, side), "EQ-11-031", true)});
  return t;
}

// Counters of the snapshot (13.3b.4): engine values; the operator view hides the 13.3.2 closed list.
TextTable engine_table(const Ctx& c, const ViewModel& vm, bool& truth_drawn) {
  TextTable t;
  t.id = "engine";
  t.title = c.str.tr("panel.resources.engine.title");
  t.heads = {c.str.tr("panel.resources.head.quantity"), c.str.tr("panel.resources.head.value")};
  if (vm.counters == nullptr || vm.stores == nullptr) return t;
  for (const CounterRow& r : vm.counters->counts) {
    const std::string_view name = vm.stores->strings.text(r.name);
    if (operator_view_hides_count(name)) {
      if (!vm.truth_shown) continue;
      truth_drawn = true;
    }
    t.rows.push_back({TextCell{counter_name(name, c.str), vm.stores->strings.has(r.name) ? std::string(name) : "", true, false},
                      exact_int(r.value)});
  }
  return t;
}

TextTable warnings_table(const Ctx& c, const ViewModel& vm, bool& truth_drawn) {
  TextTable t;
  t.id = "warnings";
  t.title = c.str.tr("panel.resources.warnings.title");
  t.heads = {c.str.tr("panel.resources.head.warning"), c.str.tr("panel.resources.head.count")};
  if (vm.counters == nullptr || vm.stores == nullptr) return t;
  for (const CounterRow& r : vm.counters->warnings) {
    const std::string_view name = vm.stores->strings.text(r.name);
    if (operator_view_hides_warning_class(name)) {
      if (!vm.truth_shown) continue;
      truth_drawn = true;
    }
    t.rows.push_back({TextCell{counter_name(name, c.str), vm.stores->strings.has(r.name) ? std::string(name) : "", true, false},
                      exact_int(r.value)});
  }
  return t;
}

TextTable plugins_table(const Ctx& c, const ViewModel& vm) {
  TextTable t;
  t.id = "plugins";
  t.title = c.str.tr("panel.resources.plugins.title");
  t.heads = {c.str.tr("panel.resources.head.plugin"), c.str.tr("panel.resources.head.counter"),
             c.str.tr("panel.resources.head.sum")};
  if (vm.counters == nullptr || vm.stores == nullptr) return t;
  for (const PluginCounterRow& r : vm.counters->plugin_counters) {
    std::string plugin = "Policy component " + std::to_string(r.plugin);
    std::string component_id = std::to_string(r.plugin);
    if (vm.rs != nullptr && r.plugin >= 0 && static_cast<std::size_t>(r.plugin) < vm.rs->plugins.size()) {
      const PluginStatic& p = vm.rs->plugins[static_cast<std::size_t>(r.plugin)];
      component_id = p.alg_id;
      if (!p.short_name.empty()) plugin = p.short_name;
    }
    const std::string_view name = vm.stores->strings.text(r.name);
    t.rows.push_back({TextCell{plugin, component_id, false, false},
                      TextCell{std::string(name), vm.stores->strings.has(r.name) ? std::string(name) : "", true, false},
                      TextCell{dsp::shortest_text(r.sum), dsp::shortest_text(r.sum), false, false}});
  }
  return t;
}

// FINISHED: every summary.csv row the view may show, with the last calculation and the REQ-GUI-015 comparison.
TextTable summary_table(const Ctx& c, const ViewModel& vm, const SummaryTable& s, const FinalCheck* check,
                        bool& truth_drawn) {
  TextTable t;
  t.id = "summary";
  t.title = c.str.tr("panel.resources.summary.title");
  t.heads = {c.str.tr("panel.resources.head.quantity"),
             c.str.tr("panel.resources.head.group"), c.str.tr("panel.resources.head.value"),
             c.str.tr("panel.resources.head.last_calc"), c.str.tr("panel.resources.head.match")};
  const Ctx calc{c.str, c.last, nullptr, c.l3};
  for (const SummaryRow& r : s.rows) {
    bool hidden = false;
    if (r.e) hidden = !operator_view_shows_metric(static_cast<int>(*r.e));
    else if (r.metric == rec::kWarnCountMetric) hidden = operator_view_hides_warning_class(r.group);
    else hidden = operator_view_hides_count(r.metric);
    if (hidden) {
      if (!vm.truth_shown) continue;
      truth_drawn = true;
    }
    std::vector<TextCell> row;
    row.push_back({measurement_name(c, vm, r.e.value_or(0), r.metric), r.metric, false, false});
    auto group = std::string_view(r.group);
    if (group.starts_with("KIND_")) group.remove_prefix(5);
    row.push_back({counter_name(group, c.str), r.group, false, false});
    row.push_back(TextCell{with_unit(dsp::summary_value_text(r.metric, r.form, r.value), dsp::summary_unit(r.metric)),
                           r.value, false, false});
    TextCell last;
    TextCell match;
    if (check != nullptr) {
      for (const FinalCheckRow& f : check->rows) {
        const bool same = r.e ? f.e == static_cast<std::uint32_t>(*r.e) : (f.e == 0 && f.metric == r.metric &&
                                                                           f.group == r.group);
        if (!same) continue;
        if (r.e) {
          last = metric_cell(calc, f.e);
        } else {
          for (std::size_t i = 0; i < c.last->all.counts.size(); ++i) {
            if (c.last->all.counts[i].name == r.metric && count_group(i) == r.group) {
              last = rt_count_cell(calc, r.metric, "", c.last->all.counts[i].value, "EQ-11-029", false);
            }
          }
        }
        std::string_view key = K("panel.resources.match.equal");
        switch (f.match) {
          case FinalMatch::EQUAL: break;
          case FinalMatch::DIFFERENT: key = K("panel.resources.match.different"); break;
          case FinalMatch::EXCLUDED: key = K("panel.resources.match.excluded"); break;
          case FinalMatch::NO_ROW: key = K("panel.resources.match.no_row"); break;
        }
        match = label(c.str.tr(key));
      }
    }
    row.push_back(std::move(last));
    row.push_back(std::move(match));
    t.rows.push_back(std::move(row));
  }
  if (check != nullptr) {
    const std::size_t total = check->equal + check->different + check->no_row;
    t.notes.push_back(c.str.fmt("panel.resources.final.summary_line",
                                {{"equal", std::to_string(check->equal)},
                                 {"total", std::to_string(total)},
                                 {"different", std::to_string(check->different + check->no_row)},
                                 {"excluded", std::to_string(check->excluded)}}));
  }
  return t;
}

// summary.csv replaces the running values in FINISHED, and in a replay shown at T_end.
bool summary_shown(const ViewModel& vm, const SummaryTable* summary) noexcept {
  if (summary == nullptr || vm.rs == nullptr) return false;
  if (vm.source == ViewSource::REPLAY) return vm.t_disp_us >= vm.rs->t_end_us;
  return vm.state == GuiState::FINISHED;
}

}  // namespace

const TextTable* ResourcesView::table(std::string_view id) const noexcept {
  for (const TextTable& t : tables) {
    if (t.id == id) return &t;
  }
  return nullptr;
}

std::vector<std::pair<Time, double>> decimate_series(std::span<const std::pair<Time, double>> pts, Time x0, Time x1,
                                                     double n_px, std::int64_t max_points_per_px) {
  std::vector<std::pair<Time, double>> out;
  if (pts.empty() || x1 <= x0) return out;
  const double px_per_us = std::max(n_px, 1.0) / static_cast<double>(x1 - x0);
  auto column = [&](Time t) { return static_cast<std::int64_t>(std::floor(static_cast<double>(t - x0) * px_per_us)); };
  std::size_t i = 0;
  while (i < pts.size()) {
    const std::int64_t col = column(pts[i].first);
    std::size_t j = i;
    std::size_t lo = i, hi = i;
    while (j < pts.size() && column(pts[j].first) == col) {
      if (pts[j].second < pts[lo].second) lo = j;
      if (pts[j].second > pts[hi].second) hi = j;
      ++j;
    }
    std::vector<std::size_t> keep;
    if (max_points_per_px >= 2) keep = {i, lo, hi, j - 1};
    else keep = {lo, hi};
    std::sort(keep.begin(), keep.end());
    keep.erase(std::unique(keep.begin(), keep.end()), keep.end());
    for (const std::size_t k : keep) out.push_back(pts[k]);
    i = j;
  }
  return out;
}

void ResourcesModel::new_run(std::uint64_t key) {
  run_key_ = key;
  log_.reset();
  occ_.reset();
  last_.reset();
  final_check_.reset();
  checked_against_ = nullptr;
  plugin_unom_.clear();
  sampled_seq_ = 0;
  submitted_version_ = ~std::uint64_t{0};
  submitted_t_cut_ = -1;
  submitted_running_.reset();
  final_submitted_ = false;
  failed_ = false;
  submit_armed_ = false;
  text_armed_ = false;
}

void ResourcesModel::submit_if_due(const ViewModel& vm) {
  const RunStatic& rs = *vm.rs;
  const bool live = vm.source == ViewSource::LIVE;
  Time t_cut = 0;
  bool final = false;
  if (live && vm.head != nullptr && vm.head->run_state == RunState::FINALIZING) {
    // 13.2.9: once more after the FINALIZING snapshot; t_cut = T_end after SCENARIO_END, t_last after Stop.
    final = true;
    t_cut = vm.head->stop ? vm.head->t_us : rs.t_end_us;
  } else {
    t_cut = std::min(vm.t_disp_us, rs.t_end_us);   // the display time when the calculation is handed over
    final = !live && t_cut >= rs.t_end_us;
  }
  if (in_flight_ || t_cut <= 0 || (live && final_submitted_)) return;
  // The look on the beam when the run is over: no row of it follows.
  const JobRow* running = (final || queue_at_end(vm)) && vm.beam != nullptr && vm.beam->has_running
                              ? &vm.beam->running.job : nullptr;
  const auto running_id = running != nullptr ? std::optional(running->id) : std::nullopt;
  const double hz = vm.gui != nullptr ? vm.gui->text_refresh_hz : rs.gui.text_refresh_hz;
  const bool due = !submit_armed_ || vm.wall_us - last_submit_wall_ >= period_us(hz);
  const bool changed = log_.version() != submitted_version_ || t_cut != submitted_t_cut_ ||
                       running_id != submitted_running_ || (live && final);
  if (!due || !changed || !worker_.idle()) return;
  RtRequest request = make_request(log_, rs, vm.unstarted, t_cut, final, run_key_);
  request.waiting_recorded = vm.waiting_recorded;
  if (running != nullptr) request.running = running_job_record(*running, rs.t_sw_us, t_cut);
  if (!worker_.submit(std::move(request))) return;
  in_flight_ = true;
  ++submissions_;
  submitted_version_ = log_.version();
  submitted_t_cut_ = t_cut;
  submitted_running_ = running_id;
  last_submit_wall_ = vm.wall_us;
  submit_armed_ = true;
  if (live && final) final_submitted_ = true;
}

void ResourcesModel::update(const ViewModel& vm, const Strings& str, const SummaryTable* summary) {
  if (std::optional<RtResult> r = worker_.take()) {   // a result of an earlier run is dropped
    in_flight_ = false;
    if (r->run_key == run_key_ && run_key_ != 0) {
      failed_ = r->failed;
      if (!r->failed) last_ = std::move(*r);
      text_armed_ = false;
    }
  }
  if (vm.rs == nullptr || vm.stores == nullptr || vm.source == ViewSource::NONE) {
    if (run_key_ != 0) new_run(0);
    view_ = ResourcesView{};
    view_.source = str.tr("panel.resources.no_run");
    return;
  }
  const RunStatic& rs = *vm.rs;
  const RecordStores& st = *vm.stores;
  if (vm.source == ViewSource::REPLAY && last_ && last_->t_cut > vm.t_disp_us) {
    // After a backward seek, a completed worker can still deliver the later cutoff.
    last_.reset();
    final_check_.reset();
    checked_against_ = nullptr;
    text_armed_ = false;
    submit_armed_ = false;
    submitted_t_cut_ = -1;
  }
  // A new run: another RunStatic, or the rows of another run in the same stores.
  std::uint64_t key = 0xCBF29CE484222325ull;
  key = mix(key, reinterpret_cast<std::uintptr_t>(&rs));
  key = mix(key, std::hash<std::string>{}(rs.scenario_id));
  key = mix(key, static_cast<std::uint64_t>(rs.master_seed));
  key = mix(key, rs.run_index);
  key = mix(key, static_cast<std::uint64_t>(rs.t_end_us));
  key = mix(key, static_cast<std::uint64_t>(vm.source));
  for (const Ring r : {Ring::LOOK, Ring::EVENT, Ring::OCC}) key = mix(key, st[r].generation());
  if (key == 0) key = 1;
  if (key != run_key_) new_run(key);

  log_.observe_classes(vm.tracks);
  // 13.2.9: class from live TrackRow::cls or replay tracks.csv class_id (every track of the folder, so a track the
  // replay clock skipped past keeps its class).
  for (const TrackFinal& f : vm.track_finals) {
    if (!f.cls.empty()) log_.set_class(f.id, f.cls);
  }
  log_.ingest(st);
  occ_.ingest(st[Ring::OCC]);
  // 13.2.9: the EVENT store holds events up to max(L2, GuiParams::console_level) of the run (live); a replay reads the files.
  l3_rows_ = vm.source == ViewSource::REPLAY ? rs.log_level == "L3" : rs.gui.console_level == ConsoleLevel::L3;

  if (vm.source == ViewSource::LIVE && vm.head != nullptr && vm.beam != nullptr && vm.head->seq != sampled_seq_) {
    sampled_seq_ = vm.head->seq;
    // Use the snapshot time for the plug-in sample, with zero before the first instant.
    const Time t = std::max<Time>(vm.head->t_us, 0);
    if (!plugin_unom_.empty() && plugin_unom_.back().first == t) plugin_unom_.back().second = vm.beam->u_nom;
    else if (plugin_unom_.empty() || plugin_unom_.back().first < t) plugin_unom_.emplace_back(t, vm.beam->u_nom);
  }

  submit_if_due(vm);

  if (summary != nullptr && last_ && last_->final && checked_against_ != summary) {
    final_check_ = compare_with_summary(last_->all, last_->quantiles, *summary, l3_rows_);
    checked_against_ = summary;
  }

  const double hz = vm.gui != nullptr ? vm.gui->text_refresh_hz : rs.gui.text_refresh_hz;
  const bool due = !text_armed_ || vm.wall_us - last_text_wall_ >= period_us(hz);
  const bool choice = vm.truth_shown != built_truth_ || vm.state != built_state_ ||
                      summary != built_summary_ || summary_shown(vm, summary) != view_.from_summary;
  if (due || choice) {
    build_view(vm, str, summary);
    last_text_wall_ = vm.wall_us;
    text_armed_ = true;
    built_truth_ = vm.truth_shown;
    built_state_ = vm.state;
    built_summary_ = summary;
  }
}

void ResourcesModel::build_view(const ViewModel& vm, const Strings& str, const SummaryTable* summary) {
  ResourcesView v;
  const bool from_summary = summary_shown(vm, summary);
  v.from_summary = from_summary;
  const Ctx c{str, last_ ? &*last_ : nullptr, from_summary ? summary : nullptr, l3_rows_};
  if (from_summary) {
    v.source = str.tr("panel.resources.source.summary");
  } else if (last_) {
    v.source = str.fmt(last_->final ? K("panel.resources.source.final") : K("panel.resources.source.calc"),
                       {{"t", time_readout(last_->t_cut)}});
  } else {
    v.source = str.tr(in_flight_ && occ_.closed().empty() && vm.occ_open.empty() ?
        K("panel.resources.source.computing") : K("panel.resources.source.none"));
  }
  if (!l3_rows_ && !from_summary) {
    const bool run_ended = vm.state == GuiState::FINISHED || vm.state == GuiState::ABORTED;
    v.notes.push_back(str.tr(vm.source != ViewSource::LIVE ? K("panel.resources.note.no_l3") :
                             run_ended ? K("panel.resources.note.live_ended") : K("panel.resources.note.live")));
  }
  const RecordStores& st = *vm.stores;
  const std::uint64_t lost = st[Ring::LOOK].missed() + st[Ring::LOOK].dropped() + st[Ring::EVENT].missed() +
                             st[Ring::EVENT].dropped();
  if (lost > 0) v.notes.push_back(str.fmt("panel.resources.note.lost", {{"n", std::to_string(lost)}}));
  if (const auto t = last_update(vm))
    v.notes.push_back(str.fmt("panel.resources.note.last_update", {{"t", time_readout(*t)}}));
  if (!vm.waiting_recorded)
    v.notes.push_back(str.fmt("panel.resources.note.waiting", {{"level", vm.rs->log_level}}));
  if (last_ && last_->unom_until < last_->t_cut)
    v.notes.push_back(str.fmt(vm.waiting_recorded ? K("panel.resources.note.dwell_count")
                                                  : K("panel.resources.note.waiting_unom"),
                              {{"t", time_readout(last_->unom_until)}}));
  if (failed_) v.notes.push_back(str.tr("panel.resources.note.failed"));
  if (vm.state == GuiState::FINISHED && summary == nullptr && last_ && last_->final) {
    v.notes.push_back(str.tr("panel.resources.note.no_summary"));
  }
  v.tables.push_back(occupancy_table(c, vm));
  v.tables.push_back(unom_table(c, vm));
  v.tables.push_back(revisit_table(c));
  v.tables.push_back(deadlines_table(c, vm));
  const bool ended = queue_at_end(vm);
  v.tables.push_back(jobs_table(c, vm, ended));
  auto counters = engine_table(c, vm, v.truth_drawn);
  counters.heads = {"Quantity", "Engine value", "GUI estimate"};
  // Use the same snapshot queue as the Beam timeline, including after an interrupted save.
  if (std::none_of(counters.rows.begin(), counters.rows.end(), [](const auto& row) {
        return row.front().copy == "N_JOBS_UNSERVED";
      }))
    counters.rows.push_back({{counter_name("N_JOBS_UNSERVED", str), "N_JOBS_UNSERVED"}, {}});
  for (auto& row : counters.rows) {
    if (row.front().copy == "N_JOBS_UNSERVED") {
      row.front().text = waiting_name(vm, str);
      row[1] = ended ? waiting_cell(vm, static_cast<std::int64_t>(vm.unstarted.size())) : TextCell{"Pending", "", true, false};
    }
    row.emplace_back();
  }
  auto merge_counts = [&](const Ctx& source, std::size_t column) {
    for (auto& detail : counters_table(source).rows) {
      const auto& key = detail[1].copy;
      auto row = std::find_if(counters.rows.begin(), counters.rows.end(),
                              [&](const auto& cells) { return cells.front().copy == key; });
      if (row == counters.rows.end()) {
        detail[0].copy = key;
        counters.rows.push_back({std::move(detail[0]), {}, {}});
        row = std::prev(counters.rows.end());
      }
      if ((*row)[column].copy.empty() && !detail[2].copy.empty()) (*row)[column] = std::move(detail[2]);
    }
  };
  merge_counts({str, c.last, nullptr, c.l3}, 2);
  if (from_summary) merge_counts({str, nullptr, summary, c.l3}, 1);
  v.tables.push_back(std::move(counters));
  v.tables.push_back(warnings_table(c, vm, v.truth_drawn));
  v.tables.push_back(plugins_table(c, vm));
  if (from_summary) {
    v.tables.push_back(summary_table(c, vm, *summary, final_check_ ? &*final_check_ : nullptr, v.truth_drawn));
  }
  view_ = std::move(v);
}

}  // namespace sim::gui::resources
