// SPDX-License-Identifier: MIT
// src/eval/stats/target_terms.cpp (sim_eval). CH11 11.10.10 table; the per-target terms (target_term); CH12 12.10.4.
#include "eval/stats/target_terms.hpp"

#include <algorithm>

namespace sim::eval::stats {

MetricInfo metric_info(std::int64_t e) noexcept {
  MetricInfo m;
  m.known = true;
  auto set = [&m](Form f, bool target, double p = -1.0, bool none = false) {
    m.form = f;
    m.target_level = target;
    m.p = p;
    m.no_interval = none;
  };
  if (e >= 1 && e <= 7) {
    set(Form::kRatio, true);
  } else if (e == 8) {
    set(Form::kMean, true);
  } else if (e == 9) {
    set(Form::kRatio, true);
  } else if (e >= 10 && e <= 21) {
    set(Form::kRms, true);
  } else if (e >= 22 && e <= 26) {
    set(Form::kRatio, true);
  } else if (e == 27 || e == 32 || e == 35 || e == 44 || e == 58 || (e >= 83 && e <= 89) || e == 76 || e == 79) {
    set(Form::kRatio, false);
  } else if (e >= 28 && e <= 30) {
    set(Form::kQuant, false);  // p from evaluation.rt.quantiles
  } else if (e == 31 || e == 33 || e == 77) {
    set(Form::kQuant, false, 1.0, true);
  } else if (e == 34 || e == 78) {
    set(Form::kRms, false);
  } else if ((e >= 36 && e <= 43) || (e >= 51 && e <= 54) || e == 56 || e == 59 || e == 60) {
    set(Form::kMean, false);
  } else if (e == 45 || (e >= 46 && e <= 50) || e == 55 || e == 57 || e == 63 || e == 67 || e == 73 || e == 80 ||
             e == 81) {
    set(Form::kRatio, true);
  } else if ((e >= 64 && e <= 66) || e == 82) {
    set(Form::kRms, true);
  } else if (e == 69 || e == 71) {
    set(Form::kQuant, false, 0.5);
  } else if (e == 70 || e == 72) {
    set(Form::kQuant, false, 0.95);
  } else if (e == 74 || e == 75 || (e >= 100 && e <= 109)) {
    set(Form::kKm, true);
  } else if (e >= 200 && e <= 249) {
    set(Form::kAj, true);
  } else {
    m = MetricInfo{};
  }
  return m;
}

namespace {

double ind(bool c) noexcept { return c ? 1.0 : 0.0; }
double i2d(std::int64_t v) noexcept { return static_cast<double>(v); }

std::optional<double> at(const std::vector<double>& v, std::size_t k) {
  return k < v.size() ? std::optional<double>(v[k]) : std::nullopt;
}
std::optional<std::int64_t> at(const std::vector<std::int64_t>& v, std::size_t k) {
  return k < v.size() ? std::optional<std::int64_t>(v[k]) : std::nullopt;
}

// 12 - 19: manoeuvre (man) or non-manoeuvre (!man) samples of threshold k, position or velocity.
std::optional<TargetTerm> man_term(const TargetRow& t, bool vel, std::size_t k, bool man) {
  const auto s = at(vel ? t.sse_vel_man_m2ps2 : t.sse_pos_man_m2, k);
  const auto c = at(t.n_acc_man, k);
  if (!s || !c) return std::nullopt;  // fewer thresholds: the row stays empty (11.10.10)
  if (man) return TargetTerm{*s, i2d(*c)};
  return TargetTerm{(vel ? t.sse_vel_m2ps2 : t.sse_pos_m2) - *s, i2d(t.n_acc - *c)};
}

Cause cause_of_metric(std::int64_t e) noexcept {
  switch (e) {
    case 2: return Cause::kF0;
    case 3: return Cause::kF1;
    case 4: return Cause::kF2a;
    case 5: return Cause::kF2b;
    default: return Cause::kF3;
  }
}

}  // namespace

std::optional<TargetTerm> target_term(std::int64_t e, const TargetRow& t, AccSampleSet acc, CostSampleSet cost) {
  const bool in_n = t.state != TargetState::kExcluded;
  const bool in_s = acc == AccSampleSet::kMaintained ? t.state == TargetState::kCensored : in_n;
  const bool in_c = cost == CostSampleSet::kMaintained ? t.state == TargetState::kCensored : in_n;
  const bool cens = t.state == TargetState::kCensored;
  if (e == 1 || (e >= 2 && e <= 9) || e == 45 || e == 55 || e == 57 || e == 63 || e == 73 || e == 80 || e == 81) {
    if (!in_n) return std::nullopt;
    switch (e) {
      case 1: return TargetTerm{ind(t.state == TargetState::kFailed), 1.0};
      case 7: return TargetTerm{ind(cens && t.n_dl_miss == 0), 1.0};
      case 8: return TargetTerm{t.weight * ind(cens), 1.0};
      case 9: return TargetTerm{t.tc, 1.0};
      case 45:
        return t.t_conf_us >= 0 ? TargetTerm{i2d(t.t_conf_us - t.t_ref_us), 1.0} : TargetTerm{0.0, 0.0};
      case 55: return TargetTerm{ind(t.t_mis_us >= 0 && t.t_mis_us < t.t_evt_us), ind(t.primary_track_id != 0)};
      case 57: {
        const bool c = t.cause == Cause::kF1 && t.lambda_del_us >= 0;
        return TargetTerm{c ? i2d(t.lambda_del_us) : 0.0, ind(c)};
      }
      case 63: return TargetTerm{ind(cens && t.sub == "COVEXIT_PRED"), 1.0};
      case 73: return TargetTerm{i2d(std::max<std::int64_t>(t.covexit_residual_us, 0)), i2d(t.t_out_g_us - t.t_in_us)};
      case 80: return TargetTerm{t.tc_any, 1.0};
      case 81: return TargetTerm{i2d(t.n_lowelev), i2d(t.n_grid_cov)};
      default: return TargetTerm{ind(t.cause == cause_of_metric(e)), 1.0};  // 2 - 6
    }
  }
  if ((e >= 10 && e <= 26) || (e >= 64 && e <= 67) || e == 82) {
    if (!in_s) return std::nullopt;
    switch (e) {
      case 10: return TargetTerm{t.sse_pos_m2, i2d(t.n_acc)};
      case 11: return TargetTerm{t.sse_vel_m2ps2, i2d(t.n_acc)};
      case 82: return TargetTerm{t.sse_acc_m2ps4, i2d(t.n_acc)};
      case 12: return man_term(t, false, 0, true);
      case 13: return man_term(t, false, 0, false);
      case 14: return man_term(t, false, 1, true);
      case 15: return man_term(t, false, 1, false);
      case 16: return man_term(t, true, 0, true);
      case 17: return man_term(t, true, 0, false);
      case 18: return man_term(t, true, 1, true);
      case 19: return man_term(t, true, 1, false);
      case 20: return TargetTerm{t.sse_ptr_m2, i2d(t.n_pt)};
      case 21: return TargetTerm{t.sse_ptx_m2, i2d(t.n_pt)};
      case 22: return TargetTerm{t.sum_nu, i2d(t.n_pt)};
      case 23: return TargetTerm{t.sum_ploss_db, i2d(t.n_pl)};
      case 24: return TargetTerm{t.sum_nees3, i2d(t.n_nees)};
      case 25: return TargetTerm{t.sum_nees6, i2d(t.n_nees)};
      case 26: return TargetTerm{t.sum_nis, i2d(t.n_nis)};
      case 64:
        if (t.n_grid <= 0) return std::nullopt;
        return TargetTerm{t.sse_pos_grid_m2 / i2d(t.n_grid), 1.0};
      case 65:
        if (t.n_grid <= 0) return std::nullopt;
        return TargetTerm{t.sse_vel_grid_m2ps2 / i2d(t.n_grid), 1.0};
      case 66:
        if (t.n_grid <= 0) return std::nullopt;
        return TargetTerm{t.sse_acc_grid_m2ps4 / i2d(t.n_grid), 1.0};
      default: return TargetTerm{i2d(t.sum_lambda_man_us), i2d(t.n_man_on - t.n_man_undet)};  // 67
    }
  }
  if (e >= 46 && e <= 50) {
    if (!in_c) return std::nullopt;
    switch (e) {
      case 46: return TargetTerm{t.e_bar_jps, 1.0};
      case 47: return TargetTerm{t.t_bar, 1.0};
      case 48: return TargetTerm{t.c1, 1.0};
      case 49: return TargetTerm{t.c2, 1.0};
      default:
        if (t.n_looks <= 0) return std::nullopt;
        return TargetTerm{t.t_samp_s, 1.0};
    }
  }
  return std::nullopt;
}

RunMetric class_run_metric(std::int64_t e, std::int64_t run, std::span<const TargetRow> rows, std::string_view cls,
                           AccSampleSet acc, CostSampleSet cost) {
  std::vector<const TargetRow*> sel;
  for (const TargetRow& t : rows) {
    if (cls.empty() || t.class_id == cls) sel.push_back(&t);
  }
  std::sort(sel.begin(), sel.end(), [](const TargetRow* l, const TargetRow* r) { return l->target_id < r->target_id; });
  RunMetric m;
  m.run = run;
  const MetricInfo info = metric_info(e);
  std::int64_t added = 0;
  for (const TargetRow* t : sel) {
    if (t->state != TargetState::kExcluded) ++m.n_targets;
    const auto term = target_term(e, *t, acc, cost);
    if (!term) continue;
    m.a = m.a + term->a;
    m.b = m.b + term->b;
    ++added;
  }
  if (info.form == Form::kMean) {  // metric 8: y_rho^cls = sum weight [CENSORED] over the class's evaluated rows
    m.has_y = m.n_targets > 0;
    m.y = m.a;
    m.a = 0.0;
    m.b = 0.0;
    m.n = m.has_y ? 1 : 0;
  } else if (info.form == Form::kRms) {
    m.n = static_cast<std::int64_t>(m.b);
  } else {
    m.n = added;
  }
  return m;
}

std::vector<std::string> classes_of(std::span<const TargetRow> rows) {
  std::vector<std::string> out;
  for (const TargetRow& t : rows) {
    if (t.state != TargetState::kExcluded) out.push_back(t.class_id);
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

namespace {
std::uint8_t cause_index(Cause c) noexcept {
  switch (c) {
    case Cause::kF0: return 0;
    case Cause::kF1: return 1;
    case Cause::kF2a: return 2;
    case Cause::kF2b: return 3;
    case Cause::kF3: return 4;
    case Cause::kNone: break;
  }
  return 0;
}
}  // namespace

std::vector<SurvivalSample> survival_samples(std::int64_t e, std::span<const TargetRow> rows, std::string_view cls) {
  std::vector<const TargetRow*> sel;
  for (const TargetRow& t : rows) {
    if (t.state == TargetState::kExcluded) continue;
    if (!cls.empty() && t.class_id != cls) continue;
    sel.push_back(&t);
  }
  std::sort(sel.begin(), sel.end(), [](const TargetRow* l, const TargetRow* r) { return l->target_id < r->target_id; });
  std::vector<SurvivalSample> out;
  for (const TargetRow* t : sel) {
    if (e == 74) {
      const bool ev = t->t_conf_us >= 0;
      out.push_back({ev ? t->t_conf_us - t->t_ref_us : t->t_out_g_us - t->t_ref_us, ev, 0});
    } else if (e == 75) {
      if (t->cause != Cause::kF1) continue;
      const bool ev = t->t_del_us >= 0;
      out.push_back({ev ? t->lambda_del_us : t->t_end_us - t->t_f1_us, ev, 0});
    } else {
      const bool ev = t->state == TargetState::kFailed;
      out.push_back({t->t_evt_us - t->t_in_us, ev, cause_index(t->cause)});
    }
  }
  return out;
}

}  // namespace sim::eval::stats
