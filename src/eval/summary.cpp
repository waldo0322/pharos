// SPDX-License-Identifier: MIT
// src/eval/summary.cpp (sim_eval). RunEvalSummary rows (CH11 11.12, CH12 12.6.4) and QUANT multisets (CH12 12.6.6).

#include "eval/summary.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

#include "core/records/log_codes.hpp"

namespace sim::eval {

namespace rec = core::records;
using rec::Form;

namespace {

// The metric rows are those of CH12 12.6.4 with a run value, records::kCh11MetricRows: e, token, group and form in
// ascending e. The run values are held by metric number.
constexpr std::size_t kRunValueCount = rec::kCh11MetricRows.back().e + 1;

// The run value of one metric before it becomes a row.
struct RunValue {
  bool configured = true;      // false: the configuration has no such row (missing threshold or quantile)
  double num = 0.0, den = 0.0; // RATIO, RMS: the row's a and b
  std::int64_t terms = 0;      // RATIO: terms added to num
  bool has_y = false;          // MEAN
  double y = 0.0;
  std::vector<double> samples; // QUANT, ascending
  double p = 1.0;              // QUANT quantile
  void add(double x, double w) {
    num = num + x;
    den = den + w;
    ++terms;
  }
};

bool in_n(const TargetResult& t) { return t.state != rec::EvalState::EXCLUDED && t.state != rec::EvalState::NONE; }

double flag(bool b) { return b ? 1.0 : 0.0; }

}  // namespace

SummaryOut build_summary(std::span<const TargetResult> targets, const RtValues& rt, const RunTotals& run,
                         const EvaluatorConfig& cfg) {
  const std::size_t n_thr = std::min(cfg.maneuver_thr_mps2.size(), kMaxManeuverThresholds);
  const auto in_ns = [&](const TargetResult& t) {
    return in_n(t) && (cfg.acc_sample_set == AccSampleSet::PRE_FAILURE || t.state == rec::EvalState::CENSORED);
  };
  const auto in_nc = [&](const TargetResult& t) {
    return in_n(t) && (cfg.cost_sample_set == CostSampleSet::ALL || t.state == rec::EvalState::CENSORED);
  };

  std::array<RunValue, kRunValueCount> v{};
  v[8].has_y = true;                          // S_omega of a run without target is 0 (EQ-11-024)
  for (const TargetResult& tg : targets) {    // TargetId order: target sums in row order (CH11 11.6)
    if (!in_n(tg)) continue;
    const bool failed = tg.state == rec::EvalState::FAILED;
    const bool censored = tg.state == rec::EvalState::CENSORED;
    v[1].add(flag(failed), 1.0);
    for (int q = 0; q < 5; ++q) v[2 + q].add(flag(tg.cause == static_cast<rec::Cause>(q + 1)), 1.0);
    v[7].add(flag(censored && tg.n_dl_miss == 0), 1.0);
    v[8].y = v[8].y + tg.weight * flag(censored);
    v[9].add(tg.tc, 1.0);
    const bool conf = tg.t_conf_us >= 0;
    v[45].add(conf ? static_cast<double>(tg.t_conf_us - tg.t_ref_us) : 0.0, flag(conf));
    v[55].add(flag(tg.t_mis_us >= 0 && tg.t_mis_us < tg.t_evt_us), flag(tg.primary_track_id != 0));
    const bool del = tg.cause == rec::Cause::F1 && tg.lambda_del_us >= 0;
    v[57].add(del ? static_cast<double>(tg.lambda_del_us) : 0.0, flag(del));
    if (tg.cause == rec::Cause::F1) {   // 11.10.10: the sum over the F1 targets
      v[58].num = v[58].num + static_cast<double>(tg.waste_time_us);
      ++v[58].terms;
    }
    v[63].add(flag(censored && tg.sub == rec::Sub::COVEXIT_PRED), 1.0);
    v[73].add(static_cast<double>(std::max<Time>(tg.covexit_residual_us, 0)),
              static_cast<double>(tg.t_out_g_us - tg.t_in_us));
    v[80].add(tg.tc_any, 1.0);
    v[81].add(static_cast<double>(tg.n_lowelev), static_cast<double>(tg.n_grid_cov));
    if (in_ns(tg)) {
      const AccuracySums& s = tg.acc;
      const double n_acc = static_cast<double>(s.n_acc);
      v[10].add(s.sse_pos, n_acc);
      v[11].add(s.sse_vel, n_acc);
      v[82].add(s.sse_acc, n_acc);
      for (std::size_t k = 0; k < 2 && k < n_thr; ++k) {
        const double nm = static_cast<double>(s.n_acc_man[k]);
        v[12 + 2 * k].add(s.sse_pos_man[k], nm);
        v[13 + 2 * k].add(s.sse_pos - s.sse_pos_man[k], static_cast<double>(s.n_acc - s.n_acc_man[k]));
        v[16 + 2 * k].add(s.sse_vel_man[k], nm);
        v[17 + 2 * k].add(s.sse_vel - s.sse_vel_man[k], static_cast<double>(s.n_acc - s.n_acc_man[k]));
      }
      const double n_pt = static_cast<double>(s.n_pt);
      v[20].add(s.sse_ptr, n_pt);
      v[21].add(s.sse_ptx, n_pt);
      v[22].add(s.sum_nu, n_pt);
      v[23].add(s.sum_ploss, static_cast<double>(s.n_pl));
      v[24].add(s.sum_nees3, static_cast<double>(s.n_nees));
      v[25].add(s.sum_nees6, static_cast<double>(s.n_nees));
      v[26].add(s.sum_nis, static_cast<double>(s.n_nis));
      if (s.n_grid > 0) {
        const double ng = static_cast<double>(s.n_grid);
        v[64].add(s.sse_pos_grid / ng, 1.0);
        v[65].add(s.sse_vel_grid / ng, 1.0);
        v[66].add(s.sse_acc_grid / ng, 1.0);
      }
      v[67].add(static_cast<double>(s.sum_lambda_man), static_cast<double>(s.n_man_on - s.n_man_undet));
    }
    if (in_nc(tg)) {
      if (tg.cost.has_cost) {
        v[46].add(tg.cost.e_bar_jps, 1.0);
        v[47].add(tg.cost.t_bar, 1.0);
        v[48].add(tg.cost.c1, 1.0);
        v[49].add(tg.cost.c2, 1.0);
      }
      if (tg.cost.has_samp) v[50].add(tg.cost.t_samp_s, 1.0);
    }
  }
  v[58].den = static_cast<double>(run.t_end_us);
  // CH11 11.10.10: with one threshold, rows 14, 15, 18, 19 have a = b = 0, value empty and n = 0 (CH12 12.6.4). A
  // missing quantile empties the QUANT rows 28 - 30 (no value, n = 0).
  for (std::size_t k = n_thr; k < 2; ++k)
    for (const std::size_t e : {12 + 2 * k, 13 + 2 * k, 16 + 2 * k, 17 + 2 * k}) v[e].configured = false;

  // Primary-track metrics 32 - 35, 71, 72 and the other run totals.
  v[32].num = static_cast<double>(run.primary_intervals.sum_us());
  v[32].den = static_cast<double>(run.primary_intervals.count());
  v[32].terms = run.primary_intervals.count();
  v[33].samples = run.primary_intervals.samples();
  std::sort(v[33].samples.begin(), v[33].samples.end());
  v[34].num = run.primary_intervals.sum_jitter_sq();
  v[34].den = static_cast<double>(run.primary_intervals.count());
  v[35].num = static_cast<double>(run.primary_gap_sum);
  v[35].den = static_cast<double>(run.primary_gap_n);
  v[35].terms = run.primary_gap_n;
  if (run.primary_intervals.max_us() >= 0) {
    v[71].samples = {static_cast<double>(run.primary_intervals.max_us())};
    v[72].samples = v[71].samples;
  }
  v[71].p = 0.5;
  v[72].p = 0.95;
  if (run.gospa_defined) {
    const double g[4] = {run.gospa_mean, run.gospa_loc, run.gospa_miss, run.gospa_false};
    for (int k = 0; k < 4; ++k) {
      v[51 + k].has_y = true;
      v[51 + k].y = g[k];
    }
  }
  v[56].has_y = true;
  v[56].y = static_cast<double>(run.n_swap);
  v[59].has_y = true;
  v[59].y = static_cast<double>(run.n_false_tracks);
  v[60].has_y = true;
  v[60].y = static_cast<double>(run.n_redundant_tracks);
  // Look-level metrics 88 and 89 (CH11 11.10.10): both over the executed TRACK looks, one term per look.
  v[88].num = static_cast<double>(run.n_close_looks);
  v[88].den = static_cast<double>(run.n_track_looks);
  v[88].terms = run.n_track_looks;
  v[89].num = static_cast<double>(run.track_look_dwells);
  v[89].den = static_cast<double>(run.n_track_looks);
  v[89].terms = run.n_track_looks;

  // Values of rt_metrics (27 - 31, 36 - 44, 69, 70, 76 - 79, 83 - 87).
  for (const RtMetric& m : rt.metrics) {
    RunValue& r = v[m.e];
    switch (m.form) {
      case Form::RATIO:
      case Form::RMS:
        r.num = m.a;
        r.den = m.b;
        r.terms = static_cast<std::int64_t>(m.b);
        break;
      case Form::MEAN:
        r.has_y = m.defined;
        r.y = m.y;
        break;
      case Form::QUANT:
        r.samples = m.samples;
        break;
      default: break;
    }
  }
  for (std::size_t k = 0; k < 3; ++k) {
    if (k < cfg.rt_quantiles.size()) v[28 + k].p = cfg.rt_quantiles[k];
    else v[28 + k].configured = false;
  }
  v[69].p = 0.5;
  v[70].p = 0.95;

  SummaryOut out;
  for (const rec::SummaryRowDef& d : rec::kCh11MetricRows) {
    const RunValue& r = v[d.e];
    rec::EvalMetricRec row{d.e, d.metric, d.group, d.form, false, std::nullopt, std::nullopt, std::nullopt, 0};
    std::optional<double> value;
    switch (d.form) {
      case Form::RATIO:
      case Form::RMS:
        row.a = r.num;
        row.b = r.den;
        if (r.configured && r.den != 0.0) {
          const double q = r.num / r.den;
          value = d.form == Form::RATIO ? q : std::sqrt(q);
          row.n = d.form == Form::RATIO ? r.terms : static_cast<std::int64_t>(r.den);
        }
        break;
      case Form::MEAN:
        if (!r.has_y) break;
        row.y = r.y;
        value = r.y;
        row.n = 1;
        break;
      case Form::QUANT: {
        QuantGroup g{d.e, {}};
        if (r.configured && !r.samples.empty()) {
          value = quantile_nearest_rank(r.samples, r.p);
          row.y = value;   // the summary.csv value Q_p travels in y (CH12 12.6.4; the bus writes it as `value`)
          row.n = static_cast<std::int64_t>(r.samples.size());
          for (const double s : r.samples) {
            if (!g.pairs.empty() && g.pairs.back().value == s) ++g.pairs.back().count;
            else g.pairs.push_back(rec::QuantPair{s, 1});
          }
        }
        out.quant.push_back(std::move(g));
        break;
      }
      default: break;
    }
    row.defined = value.has_value();
    out.rows.push_back(row);
    out.value.push_back(value);
  }

  // Count rows (CH12 12.6.4 order) without WARN_COUNT.
  const auto count = [&](std::string_view token, std::string_view group, std::int64_t n) {
    out.rows.push_back(rec::EvalMetricRec{0, token, group, Form::COUNT, true, std::nullopt, std::nullopt,
                                          std::nullopt, n});
    out.value.push_back(static_cast<double>(n));
  };
  std::int64_t n_air = 0, n_eval = 0, n_nocov = 0, n_nocue = 0, n_short = 0, n_undet = 0;
  for (const TargetResult& tg : targets) {
    if (tg.cls == rec::TargetClass::AIRCRAFT) ++n_air;
    if (in_n(tg)) ++n_eval;
    if (tg.state == rec::EvalState::EXCLUDED) {
      if (tg.sub == rec::Sub::NO_COVERAGE) ++n_nocov;
      if (tg.sub == rec::Sub::NO_CUE) ++n_nocue;
      if (tg.sub == rec::Sub::SHORT) ++n_short;
    }
    if (in_ns(tg)) n_undet += tg.acc.n_man_undet;
  }
  count("N_TARGETS", "ALL", static_cast<std::int64_t>(targets.size()));
  count("N_TARGETS", "CLASS_AIRCRAFT", n_air);
  count("N_EVALUATED", "ALL", n_eval);
  count("N_EXCLUDED", "NO_COVERAGE", n_nocov);
  count("N_EXCLUDED", "NO_CUE", n_nocue);
  count("N_EXCLUDED", "SHORT", n_short);
  count("N_TRACKS", "ALL", run.n_tracks);
  for (const RtCount& c : rt.counts) count(c.name, c.group, c.value);   // N_LOOKS .. N_STOPS with their groups
  count("N_DECISIONS", "ALL", run.n_decisions);
  count("N_MAN_UNDETECTED", "ALL", n_undet);
  return out;
}

}  // namespace sim::eval
