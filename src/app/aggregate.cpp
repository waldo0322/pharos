// SPDX-License-Identifier: MIT
// src/app/aggregate.cpp (sim_app). See aggregate.hpp. CH12 Algorithm 12.5, 12.10.3, 12.10.4; CH11 11.10.
#include "app/aggregate.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <map>
#include <memory>
#include <set>
#include <utility>

#include "app/policy_comparison.hpp"
#include "core/serial/csv.hpp"
#include "eval/stats/bootstrap.hpp"
#include "eval/stats/decision.hpp"
#include "eval/stats/estimators.hpp"
#include "eval/stats/survival.hpp"

namespace sim::app::campaign {

namespace {

using stats::Form;
using stats::RunMetric;

constexpr std::string_view kCauseTokens[] = {"F0", "F1", "F2A", "F2B", "F3"};

std::optional<Form> form_of(std::string_view token) noexcept {
  if (token == "RATIO") return Form::kRatio;
  if (token == "RMS") return Form::kRms;
  if (token == "MEAN" || token == "COUNT") return Form::kMean;
  if (token == "QUANT") return Form::kQuant;
  return std::nullopt;
}

// Accuracy metrics a paired comparison filters by the common survival set (CH11 11.10.7, EQ-11-023).
bool accuracy_metric(std::int64_t e) noexcept { return (e >= 10 && e <= 26) || (e >= 64 && e <= 67) || e == 82; }

// The runs of one cell while its rows are made (one or two cells are held at a time).
struct CellRuns {
  const CellSetup* setup = nullptr;
  std::vector<RunData> owned;         // as loaded, then sorted by run number
  std::vector<const RunData*> runs;   // ascending run number
  std::vector<const RunData*> ok;     // status OK, ascending
  std::string_view l1_identity;       // common to all OK runs, empty if unknown or inconsistent
  bool single_target_stage1 = false;  // info.single_target over the stage-1 runs alone, the runs of the pairs
  stats::CellInfo info;
  std::vector<std::string> classes;   // classes of the evaluated targets of the OK runs, ASCII order
};

// N_rho of a run: b of the metric-1 row (the evaluated target count, CH12 12.10.4), else the evaluated target rows.
std::int64_t evaluated_targets(const RunData& r) {
  for (const SummaryRow& s : r.summary) {
    if (s.e && *s.e == 1 && s.b) return std::llround(*s.b);
  }
  return static_cast<std::int64_t>(std::count_if(r.targets.begin(), r.targets.end(), [](const stats::TargetRow& t) {
    return t.state != stats::TargetState::kExcluded;
  }));
}

const QuantSamples* quant_of(const RunData& r, std::int64_t e) {
  for (const QuantSamples& q : r.quant)
    if (q.e == e) return &q;
  return nullptr;
}

// The p of a QUANT row: metric_info(e).p, or evaluation.rt.quantiles for 28 - 30.
double quant_level(const CellSetup& c, std::int64_t e) {
  const stats::MetricInfo m = stats::metric_info(e);
  if (e >= 28 && e <= 30) {
    const auto k = static_cast<std::size_t>(e - 28);
    return k < c.rt_quantiles.size() ? c.rt_quantiles[k] : 0.0;
  }
  return m.p < 0.0 ? 0.0 : m.p;
}

// The run record of summary row k of an OK run (CH11 EQ-11-040 inputs). COUNT rows take value as y (CH12 12.10.4).
// The run's summary.csv holds the fixed row set (CH12 12.6.4); a missing or different row k is AGG_SUMMARY_ROWS.
RunMetric run_metric(const RunData& r, std::size_t k, const SummaryRow& def) {
  RunMetric m;
  m.run = r.run;
  m.n_targets = evaluated_targets(r);
  if (k >= r.summary.size()) throw stats::StatsError("AGG_SUMMARY_ROWS");
  const SummaryRow& s = r.summary[k];
  if (s.metric != def.metric || s.group != def.group || s.e != def.e) {
    throw stats::StatsError("AGG_SUMMARY_ROWS");
  }
  m.n = s.n;
  if (def.form == "COUNT") {
    m.has_y = s.value.has_value();
    m.y = s.value.value_or(0.0);
  } else if (def.form == "MEAN") {
    m.has_y = s.y.has_value();
    m.y = s.y.value_or(0.0);
  } else if (def.form == "QUANT") {
    if (s.e) {
      if (const QuantSamples* q = quant_of(r, *s.e)) m.samples = q->values;
    }
  } else {
    m.a = s.a.value_or(0.0);
    m.b = s.b.value_or(0.0);
  }
  return m;
}

void clear_interval(stats::MetricRow& row) {
  row.ci_lo.reset();
  row.ci_hi.reset();
  row.ci_level.reset();
  row.method = stats::CiMethod::kNone;
}

// The number of undefined bootstrap replicates of a row (W-BOOTUNDEF <omitted>, CH12 12.10.2); nullopt without a run
// to resample.
std::optional<std::int64_t> undefined_replicates(Form form, double p, std::span<const RunMetric> used, std::int64_t e,
                                                 stats::IndexCache& cache) {
  if (used.empty()) return std::nullopt;
  const stats::ResampleIndices& ix = cache.get(e, static_cast<std::int64_t>(used.size()));
  std::optional<stats::QuantPool> pool;
  if (form == Form::kQuant) pool.emplace(used);
  std::int64_t undef = 0;
  for (std::int64_t b = 1; b <= ix.n_boot(); ++b) {
    if (!stats::resample_estimate(form, p, used, ix.replicate(b), pool ? &*pool : nullptr)) ++undef;
  }
  return undef;
}

std::int64_t undefined_survival_replicates(const stats::SurvivalSpec& spec, std::span<const stats::RunSurvival> runs,
                                           stats::IndexCache& cache) {
  if (runs.empty()) return 0;
  const stats::ResampleIndices& ix = cache.get(spec.e, static_cast<std::int64_t>(runs.size()));
  std::int64_t undef = 0;
  std::vector<stats::SurvivalSample> rep;
  for (std::int64_t b = 1; b <= ix.n_boot(); ++b) {
    rep.clear();
    for (const std::uint32_t u : ix.replicate(b)) rep.insert(rep.end(), runs[u].samples.begin(), runs[u].samples.end());
    if (!stats::survival_value(spec, rep)) ++undef;
  }
  return undef;
}

// --- CSV text --------------------------------------------------------------------------------------------------------

// An optional real: empty cell without a value. The statistics give finite values only; a non-finite one would be
// refused by the CH12 12.2.1 writer and is written as an empty cell.
void put(serial::CsvRow& row, const std::optional<double>& v) {
  if (!v || !row.add_float(*v)) row.add_absent();
}

void put_token(serial::CsvRow& row, std::string_view s) {
  if (!row.add_token(s)) row.add_absent();
}

std::string header(std::initializer_list<std::string_view> names) {
  const std::vector<std::string_view> v(names);
  return serial::csv_header(v);
}

class Aggregator {
 public:
  explicit Aggregator(const AggregateInput& in) : in_(in), cache_(in.params) {}

  AggregateResult run() {
    out_.runs_csv.text = header({"cell", "run", "stage", "status", "exploratory", "result_hash16", "e", "metric",
                                 "group", "form", "a", "b", "y", "value", "n"});
    for (const CellSetup& s : in_.cells) {
      if (s.excluded) continue;   // an excluded cell has no run and no row (12.10.2)
      CellRuns c = load_cell(s);
      for (const RunData* r : c.runs) run_records(*r, s);
      cell(c);
    }
    if (in_.decision && in_.capacity) capacity();
    pairs();
    return std::move(out_);
  }

 private:
  // ------------------------------------------------------------------------------------------------ input
  CellRuns load_cell(const CellSetup& s) const {
    CellRuns c;
    c.setup = &s;
    c.owned = in_.load(s.cell);
    std::stable_sort(c.owned.begin(), c.owned.end(), [](const RunData& a, const RunData& b) { return a.run < b.run; });
    stats::CellInfo& info = c.info;
    info.cell = s.cell;
    info.arm = s.arm;
    std::set<std::string> classes;
    for (const RunData& r : c.owned) {
      if (r.cell != s.cell) throw stats::StatsError("AGG_CELL_RANGE");
      c.runs.push_back(&r);
      if (r.status == log::RunStatus::OK) {
        if (c.ok.empty()) c.l1_identity = r.l1_identity;
        else if (c.l1_identity != r.l1_identity) c.l1_identity = {};
        ++info.n_ok;
        c.ok.push_back(&r);
      } else if (r.status == log::RunStatus::REJECTED) {
        ++info.n_rejected;
      } else {
        ++info.n_abort;
      }
      info.stage_max = std::max<std::int64_t>(info.stage_max, r.stage);
      info.exploratory = info.exploratory || r.exploratory;
    }
    // 11.10.1 method table: N_rho <= 1 in every OK run; a cell without any OK run is not single-target. The same rule
    // over the OK runs of stage 1 serves the pairs, which take no other runs (11.10.7).
    info.single_target = !c.ok.empty();
    c.single_target_stage1 = std::any_of(c.ok.begin(), c.ok.end(), [](const RunData* r) { return r->stage == 1; });
    for (const RunData* r : c.ok) {
      if (evaluated_targets(*r) > 1) {
        info.single_target = false;
        if (r->stage == 1) c.single_target_stage1 = false;
      }
      for (const std::string& cls : stats::classes_of(r->targets)) classes.insert(cls);
    }
    c.classes.assign(classes.begin(), classes.end());
    return c;
  }

  // The H_camp record (EQ-12-012) and the batch_runs.csv rows of one run, in (cell, run) order.
  void run_records(const RunData& r, const CellSetup& s) {
    log::CampaignRun h;
    h.cell = r.cell;
    h.run = r.run;
    h.stage = r.stage;
    h.status = r.status;
    h.result_hash = r.result_hash;
    h.exploratory_reasons = r.exploratory_reasons;
    out_.hash_runs.push_back(std::move(h));
    if (!first_identity_) first_identity_ = r.build_identity;
    else if (*first_identity_ != r.build_identity) out_.mixed_build = true;

    const bool rejected = r.status == log::RunStatus::REJECTED;
    serial::CsvRow row;
    for (const SummaryRow& sr : rejected ? s.fixed_rows : r.summary) {
      row.clear();
      row.add_int(r.cell);
      row.add_int(r.run);
      row.add_int(r.stage);
      put_token(row, status_token(r.status));
      row.add_bool(r.exploratory);
      if (rejected || r.result_hash_hex.empty()) row.add_absent();
      else put_token(row, std::string_view(r.result_hash_hex).substr(0, 16));
      if (sr.e) row.add_int(*sr.e);
      else row.add_absent();
      put_token(row, sr.metric);
      put_token(row, sr.group);
      put_token(row, sr.form);
      if (rejected) {
        for (int i = 0; i < 4; ++i) row.add_absent();
        row.add_int(0);
      } else {
        put(row, sr.a);
        put(row, sr.b);
        put(row, sr.y);
        put(row, sr.value);
        row.add_int(sr.n);
      }
      out_.runs_csv.text += row.finish();
      ++out_.runs_csv.rows;
    }
  }

  // ------------------------------------------------------------------------------------------------ one cell
  void add_row(CellRuns& c, stats::MetricRow row, std::string form, std::optional<std::int64_t> undef = 0) {
    if (row.warnings.empty_cell && !empty_warned_) {
      out_.warnings.push_back(log::warn_emptycell(c.info.cell));
      empty_warned_ = true;
    }
    if (!in_.intervals && row.kind == stats::RowKind::kDesc) {
      clear_interval(row);
      row.warnings.boot_undef = false;   // an interval that nobody asked for cannot be lost
    }
    if (row.warnings.boot_undef && row.e) {
      const std::string_view kind = row.kind == stats::RowKind::kDesc ? "DESC" : "DECISION";
      out_.warnings.push_back(log::warn_bootundef(c.info.cell, *row.e, kind, row.group, undef, in_.params.n_boot));
    }
    out_.cells.push_back(CellRow{std::move(row), std::move(form)});
  }

  void cell(CellRuns& c) {
    empty_warned_ = false;
    if (c.info.n_abort > 0) out_.warnings.push_back(log::warn_aborted(c.info.cell, c.info.n_abort));
    const CellSetup& s = *c.setup;
    const std::size_t first_row = out_.cells.size();

    // DESC rows of the summary rows, in summary row order.
    for (std::size_t k = 0; k < s.fixed_rows.size(); ++k) {
      const SummaryRow& def = s.fixed_rows[k];
      const std::optional<Form> f = form_of(def.form);
      if (!f) throw stats::StatsError("AGG_FORM");
      std::vector<RunMetric> runs;
      runs.reserve(c.ok.size());
      for (const RunData* r : c.ok) runs.push_back(run_metric(*r, k, def));
      stats::RowSpec spec;
      spec.e = def.e.value_or(0);
      spec.metric = def.metric;
      spec.group = def.group;
      spec.form = *f;
      spec.p = *f == Form::kQuant ? quant_level(s, spec.e) : 0.0;
      spec.no_interval = def.form == "COUNT" || (def.e && stats::metric_info(*def.e).no_interval) || !in_.intervals;
      stats::MetricRow row = stats::desc_row(c.info, spec, runs, in_.params, cache_);
      row.e = def.e;
      std::optional<std::int64_t> undef = 0;
      if (row.warnings.boot_undef) undef = undefined_desc(spec, runs);
      add_row(c, std::move(row), def.form, undef);
    }
    // KM / AJ rows of the cell, ascending e.
    for (const std::int64_t e : s.survival_metrics) survival(c, e, std::string());
    // Target-class rows: classes in ASCII order, target-level metrics in ascending e.
    std::vector<std::int64_t> class_metrics;
    for (const SummaryRow& def : s.fixed_rows) {
      if (def.e && stats::metric_info(*def.e).target_level) class_metrics.push_back(*def.e);
    }
    class_metrics.insert(class_metrics.end(), s.survival_metrics.begin(), s.survival_metrics.end());
    std::sort(class_metrics.begin(), class_metrics.end());
    class_metrics.erase(std::unique(class_metrics.begin(), class_metrics.end()), class_metrics.end());
    for (const std::string& cls : c.classes) {
      for (const std::int64_t e : class_metrics) {
        const stats::MetricInfo m = stats::metric_info(e);
        if (m.form == Form::kKm || m.form == Form::kAj) {
          survival(c, e, cls);
          continue;
        }
        const SummaryRow* def = row_def(s, e);
        std::vector<RunMetric> runs;
        for (const RunData* r : c.ok) runs.push_back(stats::class_run_metric(e, r->run, r->targets, cls, s.acc, s.cost));
        stats::RowSpec spec;
        spec.e = e;
        spec.metric = def->metric;
        spec.group = "CLASS:" + cls;
        spec.form = m.form;
        spec.p = m.form == Form::kQuant ? quant_level(s, e) : 0.0;
        spec.no_interval = m.no_interval || !in_.intervals;
        stats::MetricRow row = stats::desc_row(c.info, spec, runs, in_.params, cache_);
        std::optional<std::int64_t> undef = 0;
        if (row.warnings.boot_undef) undef = undefined_desc(spec, runs);
        add_row(c, std::move(row), def->form, undef);
      }
    }
    if (in_.decision) decision_rows(c);
    index_rows(c, first_row);
    search_share(c, first_row);
    if (timeseries_cell(c)) timeseries(c);
  }

  // search_share_low of a cell (CH12 12.10.3 column 22): the sum of the metric-38 and metric-39 ALL DESC estimates
  // is below 0.99 rho_s; false for rho_s = 0 or an undefined estimate. Written on every row of the cell.
  void search_share(const CellRuns& c, std::size_t first) {
    auto& v = comparisons_[c.info.cell];
    v.label = "Cell " + std::to_string(c.info.cell);
    v.nominal = c.setup->rho_s;
    for (std::size_t i = first; i < out_.cells.size(); ++i) {
      const auto& r = out_.cells[i].row;
      if (r.kind != stats::RowKind::kDesc) continue;
      if (r.metric == "N_JOBS_DISCARDED" && r.group == "KIND_TRACK") v.discarded = r.estimate;
      if (r.group != "ALL") continue;
      if (r.e == 38) v.search = r.estimate;
      if (r.e == 39) v.reserved = r.estimate;
      if (r.e == 84) v.postponed = r.estimate;
      if (r.e == 85) v.canceled = r.estimate;
      if (r.e == 86) v.nonimplicit = r.estimate;
      if (r.e == 6) v.f3 = r.estimate;
    }
    const bool low = v.search_share_low();
    for (std::size_t i = first; i < out_.cells.size(); ++i) out_.cells[i].search_share_low = low;
  }

  // The ensemble time series of CH12 12.10.3 needs every OK run of the cell to have exactly one targets.csv row
  // whose state is not EXCLUDED (the statistical single-target cell of 11.10.1 is info.single_target).
  static bool timeseries_cell(const CellRuns& c) {
    return !c.ok.empty() && std::all_of(c.ok.begin(), c.ok.end(), [](const RunData* r) {
      return std::count_if(r->targets.begin(), r->targets.end(), [](const stats::TargetRow& t) {
               return t.state != stats::TargetState::kExcluded;
             }) == 1;
    });
  }

  static const SummaryRow* row_def(const CellSetup& s, std::int64_t e) {
    for (const SummaryRow& d : s.fixed_rows)
      if (d.e && *d.e == e) return &d;
    throw stats::StatsError("AGG_METRIC_ROW");
  }

  std::optional<std::int64_t> undefined_desc(const stats::RowSpec& spec, std::span<const RunMetric> runs) {
    std::vector<RunMetric> used;
    for (const RunMetric& r : runs)
      if (spec.form != Form::kMean || r.has_y) used.push_back(r);
    return undefined_replicates(spec.form, spec.p, used, spec.e, cache_);
  }

  void survival(CellRuns& c, std::int64_t e, const std::string& cls) {
    std::vector<stats::RunSurvival> runs;
    for (const RunData* r : c.ok) {
      stats::RunSurvival rs;
      rs.run = r->run;
      rs.samples = stats::survival_samples(e, r->targets, cls);
      rs.n_targets = static_cast<std::int64_t>(std::count_if(r->targets.begin(), r->targets.end(), [&](const stats::TargetRow& t) {
        return t.state != stats::TargetState::kExcluded && (cls.empty() || t.class_id == cls);
      }));
      runs.push_back(std::move(rs));
    }
    stats::SurvivalSpec spec;
    spec.e = e;
    spec.metric = survival_token(e);
    spec.group = cls.empty() ? std::string("ALL") : "CLASS:" + cls;
    if (e >= 100) {
      const auto j = static_cast<std::size_t>(e % 10);
      spec.tau_us = j < c.setup->report_times_us.size() ? c.setup->report_times_us[j] : 0;
    }
    stats::MetricRow row = stats::survival_row(c.info, spec, runs, in_.params, cache_);
    std::int64_t undef = 0;
    if (row.warnings.boot_undef) undef = undefined_survival_replicates(spec, runs, cache_);
    add_row(c, std::move(row), e >= 200 ? "AJ" : "KM", undef);
  }

  // DECISION rows of metrics 1 and 3 (CH12 12.10.3): ALL, CLASS:<class> in ASCII order, PER_CLASS_MAX.
  void decision_rows(CellRuns& c) {
    const CellSetup& s = *c.setup;
    const double a_s = stats::stage_level(in_.params);
    std::int64_t n_stopped = 0;
    for (const RunData* r : c.runs)
      if (stats::is_abort(stats_status(r->status))) ++n_stopped;
    for (const std::int64_t e : {std::int64_t{1}, std::int64_t{3}}) {
      const SummaryRow* def = row_def(s, e);
      std::vector<stats::DecisionRun> all;
      for (const RunData* r : c.runs) {
        stats::DecisionRun d;
        d.run = r->run;
        d.status = stats_status(r->status);
        d.n_max = r->n_max;
        if (r->status == log::RunStatus::OK) {
          for (const SummaryRow& row : r->summary) {
            if (row.e && *row.e == e) {
              d.x = std::llround(row.a.value_or(0.0));
              d.n = std::llround(row.b.value_or(0.0));
            }
          }
        }
        all.push_back(d);
      }
      const stats::CellDecision pooled = stats::decide_cell(e, all, a_s, in_.params.f_max, in_.params, cache_);
      std::optional<std::int64_t> undef = 0;
      if (pooled.warnings.boot_undef) undef = undefined_decision(e, all);
      add_row(c, stats::decision_row(c.info, e, def->metric, "ALL", pooled), "RATIO", undef);
      std::vector<stats::CellDecision> per_class;
      for (const std::string& cls : c.classes) {
        std::vector<stats::DecisionRun> runs;
        for (const RunData* r : c.runs) {
          stats::DecisionRun d;
          d.run = r->run;
          d.status = stats_status(r->status);
          const auto it = r->n_max_class.find(cls);
          d.n_max = it != r->n_max_class.end() ? it->second : 0;
          if (r->status == log::RunStatus::OK) {
            const RunMetric m = stats::class_run_metric(e, r->run, r->targets, cls, s.acc, s.cost);
            d.x = std::llround(m.a);
            d.n = std::llround(m.b);
          }
          runs.push_back(d);
        }
        per_class.push_back(stats::decide_cell(e, runs, a_s, in_.params.f_max, in_.params, cache_));
        std::optional<std::int64_t> cu = 0;
        if (per_class.back().warnings.boot_undef) cu = undefined_decision(e, runs);
        add_row(c, stats::decision_row(c.info, e, def->metric, "CLASS:" + cls, per_class.back()), "RATIO", cu);
      }
      const stats::PerClassMax pcm = stats::per_class_max(per_class, pooled.decision == stats::Decision::kInvalid);
      add_row(c, stats::per_class_max_row(c.info, e, def->metric, pcm, pooled), "RATIO");
      if (e == 1) {
        CellDecisionSummary sum;
        sum.cell = c.info.cell;
        sum.n_stopped = n_stopped;
        if (in_.criterion == stats::Criterion::kPooled) {
          sum.decision = pooled.decision;
          sum.lower = pooled.ci_lo;
          sum.upper = pooled.ci_hi;
        } else {
          sum.decision = pcm.decision;
        }
        out_.decisions.push_back(sum);
      }
    }
  }

  // Undefined replicates of the D+ ratio of a multi-target decision (the bootstrap term of EQ-11-044); nullopt when
  // every run was rejected.
  std::optional<std::int64_t> undefined_decision(std::int64_t e, std::span<const stats::DecisionRun> runs) {
    std::vector<RunMetric> d;
    for (const stats::DecisionRun& r : runs) {
      if (r.status == stats::RunStatus::kRejected) continue;
      RunMetric m;
      m.run = r.run;
      m.a = static_cast<double>(r.status == stats::RunStatus::kOk ? r.x : r.n_max);
      m.b = static_cast<double>(r.status == stats::RunStatus::kOk ? r.n : r.n_max);
      d.push_back(m);
    }
    std::sort(d.begin(), d.end(), [](const RunMetric& a, const RunMetric& b) { return a.run < b.run; });
    return undefined_replicates(Form::kRatio, 0.0, d, e, cache_);
  }

  // Positions of the rows of a cell that capacity and the stage-2 decision look up.
  struct RowIndex {
    std::size_t first = 0;
    std::size_t last = 0;
  };
  void index_rows(const CellRuns& c, std::size_t first) { row_index_[c.info.cell] = RowIndex{first, out_.cells.size()}; }

  const stats::MetricRow* find_row(std::int64_t cell, stats::RowKind kind, std::int64_t e, std::string_view group) const {
    const auto it = row_index_.find(cell);
    if (it == row_index_.end()) return nullptr;
    for (std::size_t i = it->second.first; i < it->second.last; ++i) {
      const stats::MetricRow& r = out_.cells[i].row;
      if (r.kind == kind && r.e && *r.e == e && r.group == group) return &r;
    }
    return nullptr;
  }

  // batch_timeseries.csv rows of a single-target cell (CH12 12.10.3).
  void timeseries(const CellRuns& c) {
    struct Acc {
      std::int64_t n = 0;
      double pos = 0.0, vel = 0.0, acc = 0.0;
    };
    std::map<std::int64_t, Acc> rows;
    for (const RunData* r : c.ok) {
      if (!r->grid_err) continue;
      const stats::TargetRow* t = &*std::find_if(r->targets.begin(), r->targets.end(), [](const stats::TargetRow& x) {
        return x.state != stats::TargetState::kExcluded;
      });
      const bool in_s = c.setup->acc == stats::AccSampleSet::kMaintained ? t->state == stats::TargetState::kCensored
                                                                         : true;
      if (!in_s) continue;
      for (const GridErrRow& g : *r->grid_err) {
        if (g.target_id != static_cast<std::int64_t>(t->target_id)) continue;
        Acc& a = rows[g.t_rel_us];
        a.n += 1;
        a.pos = a.pos + g.e2_pos_m2;
        a.vel = a.vel + g.e2_vel_m2ps2;
        a.acc = a.acc + g.e2_acc_m2ps4;
      }
    }
    for (const auto& [t, a] : rows) {
      const double n = static_cast<double>(a.n);
      out_.timeseries.push_back(
          TimeseriesRow{c.info.cell, t, a.n, std::sqrt(a.pos / n), std::sqrt(a.vel / n), std::sqrt(a.acc / n)});
    }
  }

  // ------------------------------------------------------------------------------------------------ capacity
  std::int64_t cell_with(std::optional<std::size_t> arm, const std::vector<std::size_t>& index) const {
    std::int64_t nu = arm ? static_cast<std::int64_t>(*arm) : 0;
    for (std::size_t l = 0; l < in_.axis_sizes.size(); ++l)
      nu = nu * static_cast<std::int64_t>(in_.axis_sizes[l]) + static_cast<std::int64_t>(index[l]);
    return nu;
  }
  std::optional<std::size_t> arm_index(const std::string& name) const {
    for (std::size_t j = 0; j < in_.arms.size(); ++j)
      if (in_.arms[j] == name) return j;
    return std::nullopt;
  }

  void capacity() {
    const CapacityAxis& cap = *in_.capacity;
    std::set<std::int64_t> done;   // smallest cell of each combination already written
    std::int64_t cap_no = 0;
    for (const CellSetup& s : in_.cells) {
      // The combination of (arm, other axis values) of this cell; visit it once, at its smallest cell number.
      std::vector<std::size_t> idx = s.axis_index;
      idx[cap.axis] = 0;
      const std::optional<std::size_t> arm = s.arm.empty() ? std::nullopt : arm_index(s.arm);
      const std::int64_t key = cell_with(arm, idx);
      if (!done.insert(key).second) continue;
      for (const std::int64_t e : {std::int64_t{1}, std::int64_t{3}}) {
        for (const stats::Criterion crit : {stats::Criterion::kPooled, stats::Criterion::kPerClassMax}) {
          std::vector<stats::CapacityPoint> axis;
          for (std::size_t i = 0; i < in_.axis_sizes[cap.axis]; ++i) {
            idx[cap.axis] = i;
            const std::int64_t nu = cell_with(arm, idx);
            stats::CapacityPoint pt;
            pt.n = cap.n[i];
            pt.cell = nu;
            const CellSetup& cs = in_.cells[static_cast<std::size_t>(nu)];
            const stats::MetricRow* est = nullptr;
            const stats::MetricRow* dec = nullptr;
            if (crit == stats::Criterion::kPooled) {
              est = find_row(nu, stats::RowKind::kDesc, e, "ALL");
              dec = find_row(nu, stats::RowKind::kDecision, e, "ALL");
            } else {
              est = dec = find_row(nu, stats::RowKind::kDecision, e, "PER_CLASS_MAX");
            }
            pt.present = !cs.excluded && est != nullptr && dec != nullptr;
            if (pt.present) {
              pt.estimate = est->estimate;
              pt.decision = dec->decision.value_or(stats::Decision::kUndecided);
              pt.stage = dec->stage_max;
              pt.search_share_low = comparisons_.at(nu).search_share_low();
            }
            axis.push_back(pt);
          }
          out_.capacity.push_back(stats::capacity_row(cap_no++, s.arm, e, crit, axis, in_.params.f_max));
        }
      }
    }
  }

  // ------------------------------------------------------------------------------------------------ pairs
  // The stage-1 runs of a cell for a pair; the metric record of a run that is not OK is not read (CellRun).
  std::vector<stats::CellRun> pair_runs(const CellRuns& c, std::size_t k, const SummaryRow& def) const {
    std::vector<stats::CellRun> out;
    for (const RunData* r : c.runs) {
      if (r->stage != 1) continue;
      stats::CellRun cr;
      cr.status = stats_status(r->status);
      cr.n_max = r->n_max;
      if (r->status == log::RunStatus::OK) cr.m = run_metric(*r, k, def);
      cr.m.run = r->run;
      out.push_back(std::move(cr));
    }
    return out;
  }

  void pairs() {
    for (const PairDecl& p : in_.pairs) {
      const std::optional<std::size_t> jb = arm_index(p.base);
      if (!jb) continue;
      for (const CellSetup& sa : in_.cells) {
        if (sa.excluded || sa.arm.empty()) continue;
        if (std::find(p.arms.begin(), p.arms.end(), sa.arm) == p.arms.end()) continue;
        const CellSetup& sb = in_.cells[static_cast<std::size_t>(cell_with(jb, sa.axis_index))];
        if (sb.excluded) continue;
        const CellRuns a = load_cell(sa);
        const CellRuns b = load_cell(sb);
        for (const std::int64_t e : p.metrics) pair(p, a, b, e);
      }
    }
  }

  void pair(const PairDecl& p, const CellRuns& a, const CellRuns& b, std::int64_t e) {
    const CellSetup& s = *a.setup;
    std::size_t k = 0;
    while (k < s.fixed_rows.size() && !(s.fixed_rows[k].e && *s.fixed_rows[k].e == e)) ++k;
    if (k == s.fixed_rows.size()) throw stats::StatsError("AGG_METRIC_ROW");
    const SummaryRow& def = s.fixed_rows[k];
    std::vector<stats::CellRun> ra = pair_runs(a, k, def);
    std::vector<stats::CellRun> rb = pair_runs(b, k, def);
    const CellSetup& sb = *b.setup;
    stats::PairSpec spec;
    spec.hypothesis = p.hypothesis;
    spec.cell_a = a.info.cell;
    spec.cell_b = b.info.cell;
    spec.e = e;
    spec.metric = def.metric;
    spec.form = form_of(def.form).value_or(Form::kRatio);
    // Each cell's estimate at its own level (theta_A and theta_B of EQ-11-047, evaluation.rt.quantiles of each cell).
    spec.p_a = spec.form == Form::kQuant ? quant_level(s, e) : 0.0;
    spec.p_b = spec.form == Form::kQuant ? quant_level(sb, e) : 0.0;
    spec.single_target = a.single_target_stage1 && b.single_target_stage1;
    spec.exploratory = a.info.exploratory || b.info.exploratory;
    if (accuracy_metric(e)) {
      // EQ-11-023: the common runs use the target rows that both cells keep, each by its own sample sets, summed again
      // in TargetId order.
      const stats::SampleSets sets_a{s.acc, s.cost};
      const stats::SampleSets sets_b{sb.acc, sb.cost};
      std::int64_t surv = 0;
      for (stats::CellRun& x : ra) {
        if (x.status != stats::RunStatus::kOk) continue;
        const RunData* run_a = find_run(a, x.m.run);
        const RunData* run_b = find_run(b, x.m.run);
        if (run_b == nullptr || run_b->status != log::RunStatus::OK) continue;
        const stats::CommonSurvival cs = stats::pair_survivors(e, run_a->targets, sets_a, run_b->targets, sets_b);
        surv += cs.surv;
        x.m = stats::class_run_metric(e, x.m.run, cs.a, "", s.acc, s.cost);
        for (stats::CellRun& y : rb) {
          if (y.m.run == x.m.run) y.m = stats::class_run_metric(e, y.m.run, cs.b, "", sb.acc, sb.cost);
        }
      }
      spec.n_surv = surv;
    }
    stats::PairRow row = stats::pair_row(spec, ra, rb, in_.params, cache_);
    if (!in_.intervals) {
      row.ci_lo.reset();
      row.ci_hi.reset();
      row.ci_level.reset();
      row.method = stats::CiMethod::kNone;
    } else if (row.warnings.boot_undef) {
      out_.warnings.push_back(
          log::warn_bootundef_pair(row.cell_a, row.cell_b, row.e, row.n_undef, in_.params.n_boot));
    }
    auto check = check_comparison(comparisons_.at(a.info.cell), comparisons_.at(b.info.cell),
                                  a.l1_identity, b.l1_identity, comparison_rule(e));
    out_.pairs.push_back(PairCsvRow{std::move(row), check.reason.empty(), std::move(check.reason)});
  }

  static const RunData* find_run(const CellRuns& c, std::int64_t run) {
    for (const RunData* r : c.runs)
      if (r->run == run) return r;
    return nullptr;
  }

  const AggregateInput& in_;
  stats::IndexCache cache_;
  std::optional<std::string> first_identity_;
  std::map<std::int64_t, RowIndex> row_index_;
  std::map<std::int64_t, ComparisonValues> comparisons_;
  bool empty_warned_ = false;
  AggregateResult out_;
};

}  // namespace

AggregateResult aggregate(const AggregateInput& in) { return Aggregator(in).run(); }

std::string_view status_token(log::RunStatus s) noexcept {
  switch (s) {
    case log::RunStatus::OK: return "OK";
    case log::RunStatus::REJECTED: return "REJECTED";
    case log::RunStatus::ABORT_PLUGIN: return "ABORT_PLUGIN";
    case log::RunStatus::ABORT_NUMERIC: return "ABORT_NUMERIC";
    case log::RunStatus::ABORT_RESOURCE: return "ABORT_RESOURCE";
    case log::RunStatus::ABORT_IO: return "ABORT_IO";
    case log::RunStatus::ABORT_USER: return "ABORT_USER";
  }
  return "ABORT_RESOURCE";
}

std::optional<log::RunStatus> parse_status(std::string_view t) noexcept {
  for (const log::RunStatus s :
       {log::RunStatus::OK, log::RunStatus::REJECTED, log::RunStatus::ABORT_PLUGIN, log::RunStatus::ABORT_NUMERIC,
        log::RunStatus::ABORT_RESOURCE, log::RunStatus::ABORT_IO, log::RunStatus::ABORT_USER}) {
    if (status_token(s) == t) return s;
  }
  return std::nullopt;
}

stats::RunStatus stats_status(log::RunStatus s) noexcept {
  switch (s) {
    case log::RunStatus::OK: return stats::RunStatus::kOk;
    case log::RunStatus::REJECTED: return stats::RunStatus::kRejected;
    case log::RunStatus::ABORT_PLUGIN: return stats::RunStatus::kAbortPlugin;
    case log::RunStatus::ABORT_NUMERIC: return stats::RunStatus::kAbortNumeric;
    case log::RunStatus::ABORT_RESOURCE: return stats::RunStatus::kAbortResource;
    case log::RunStatus::ABORT_IO: return stats::RunStatus::kAbortIo;
    case log::RunStatus::ABORT_USER: return stats::RunStatus::kAbortUser;
  }
  return stats::RunStatus::kAbortResource;
}

bool environment_stop(log::RunStatus s, std::string_view rule) noexcept {
  if (s == log::RunStatus::ABORT_IO || s == log::RunStatus::ABORT_USER) return true;
  if (s != log::RunStatus::ABORT_RESOURCE) return false;
  return rule == "MEMORY" || rule == "INTERNAL" || rule == "MXCSR_START" || rule == "MXCSR_ENGINE" ||
         rule == "MXCSR_END";
}

std::vector<std::int64_t> survival_metric_list(std::size_t report_times) {
  std::vector<std::int64_t> out{74, 75};
  const auto j_max = static_cast<std::int64_t>(std::min<std::size_t>(report_times, 10));
  for (std::int64_t j = 0; j < j_max; ++j) out.push_back(100 + j);
  for (std::int64_t q = 0; q < 5; ++q)
    for (std::int64_t j = 0; j < j_max; ++j) out.push_back(200 + 10 * q + j);
  return out;
}

std::string survival_token(std::int64_t e) {
  if (e == 74) return "ACQ_DELAY_KM_MEDIAN_US";
  if (e == 75) return "DEL_DELAY_KM_MEDIAN_US";
  if (e >= 100 && e <= 109) return "KM_S_" + std::to_string(e - 100);
  const std::int64_t q = (e - 200) / 10;
  return "AJ_CIF_" + std::string(kCauseTokens[static_cast<std::size_t>(q)]) + "_" + std::to_string((e - 200) % 10);
}

std::function<std::vector<RunData>(std::int64_t cell)> in_memory(std::vector<RunData> runs) {
  auto all = std::make_shared<const std::vector<RunData>>(std::move(runs));
  return [all](std::int64_t cell) {
    std::vector<RunData> out;
    for (const RunData& r : *all)
      if (r.cell == cell) out.push_back(r);
    return out;
  };
}

BatchText batch_cells_csv(std::span<const CellRow> rows) {
  BatchText out;
  out.text = header({"cell", "arm", "row_kind", "e", "metric", "group", "form", "estimate", "ci_lo", "ci_hi",
                     "ci_method", "ci_level", "n_runs", "n_targets", "n_samples", "n_ok", "n_abort", "n_rejected",
                     "stage_max", "decision", "exploratory", "search_share_low"});
  serial::CsvRow row;
  for (const CellRow& cr : rows) {
    const stats::MetricRow& r = cr.row;
    row.clear();
    row.add_int(r.cell);
    if (r.arm.empty()) row.add_absent();
    else put_token(row, r.arm);
    put_token(row, r.kind == stats::RowKind::kDesc ? "DESC" : "DECISION");
    if (r.e && cr.form != "COUNT") row.add_int(*r.e);
    else row.add_absent();
    put_token(row, r.metric);
    put_token(row, r.group);
    put_token(row, cr.form);
    put(row, r.estimate);
    put(row, r.ci_lo);
    put(row, r.ci_hi);
    put_token(row, stats::token(r.method));
    put(row, r.ci_level);
    row.add_int(r.n_runs);
    row.add_int(r.n_targets);
    row.add_int(r.n_samples);
    row.add_int(r.n_ok);
    row.add_int(r.n_abort);
    row.add_int(r.n_rejected);
    row.add_int(r.stage_max);
    if (r.decision) put_token(row, stats::token(*r.decision));
    else row.add_absent();
    row.add_bool(r.exploratory);
    row.add_bool(cr.search_share_low);
    out.text += row.finish();
    ++out.rows;
  }
  return out;
}

BatchText batch_pairs_csv(std::span<const PairCsvRow> rows) {
  BatchText out;
  out.text = header({"hypothesis", "cell_a", "cell_b", "e", "metric", "form", "n_common", "n_surv", "diff", "ci_lo",
                     "ci_hi", "ci_method", "ci_level", "p", "exploratory", "r_ab", "n_abort", "comparable"});
  serial::CsvRow row;
  for (const PairCsvRow& pr : rows) {
    const stats::PairRow& r = pr.row;
    row.clear();
    put_token(row, r.hypothesis);
    row.add_int(r.cell_a);
    row.add_int(r.cell_b);
    row.add_int(r.e);
    put_token(row, r.metric);
    put_token(row, stats::token(r.form));
    row.add_int(r.n_common);
    if (r.n_surv) row.add_int(*r.n_surv);
    else row.add_absent();
    put(row, r.diff);
    put(row, r.ci_lo);
    put(row, r.ci_hi);
    put_token(row, stats::token(r.method));
    put(row, r.ci_level);
    put(row, r.p);
    row.add_bool(r.exploratory);
    put(row, r.r_ab);
    row.add_int(r.n_abort);
    row.add_bool(pr.comparable);
    out.text += row.finish();
    ++out.rows;
  }
  return out;
}

BatchText batch_capacity_csv(std::span<const stats::CapacityRow> rows) {
  BatchText out;
  out.text = header({"cap", "arm", "e", "criterion", "n", "cell", "estimate", "decision", "stage", "n_star_pt",
                     "n_star_cons", "below_grid_pt", "below_grid_cons", "above_grid_pt", "above_grid_cons",
                     "search_share_low"});
  serial::CsvRow row;
  for (const stats::CapacityRow& c : rows) {
    std::vector<stats::CapacityPoint> pts = c.points;
    std::stable_sort(pts.begin(), pts.end(), [](const auto& a, const auto& b) { return a.n < b.n; });
    for (const stats::CapacityPoint& p : pts) {
      if (!p.present) continue;
      row.clear();
      row.add_int(c.cap);
      if (c.arm.empty()) row.add_absent();
      else put_token(row, c.arm);
      row.add_int(c.e);
      put_token(row, stats::token(c.criterion));
      row.add_int(p.n);
      row.add_int(p.cell);
      put(row, p.estimate);
      put_token(row, stats::token(p.decision));
      row.add_int(p.stage);
      row.add_int(c.value.n_star_pt);
      row.add_int(c.value.n_star_cons);
      row.add_bool(c.value.below_grid_pt);
      row.add_bool(c.value.below_grid_cons);
      row.add_bool(c.value.above_grid_pt);
      row.add_bool(c.value.above_grid_cons);
      row.add_bool(p.search_share_low);
      out.text += row.finish();
      ++out.rows;
    }
  }
  return out;
}

BatchText batch_timeseries_csv(std::span<const TimeseriesRow> rows) {
  BatchText out;
  out.text = header({"cell", "t_rel_us", "n_runs", "rmse_pos_m", "rmse_vel_mps", "rmse_acc_mps2"});
  serial::CsvRow row;
  for (const TimeseriesRow& t : rows) {
    row.clear();
    row.add_int(t.cell);
    row.add_int(t.t_rel_us);
    row.add_int(t.n_runs);
    put(row, t.rmse_pos_m);
    put(row, t.rmse_vel_mps);
    put(row, t.rmse_acc_mps2);
    out.text += row.finish();
    ++out.rows;
  }
  return out;
}

}  // namespace sim::app::campaign
