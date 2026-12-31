// SPDX-License-Identifier: MIT
// src/eval/realtime.cpp (sim_eval). MDL-EVL-RT-v1 (CH11 11.8): EQ-11-029 - EQ-11-032, EQ-11-057 and the pure function
// rt_metrics with the normative operation order of CH11 11.8 ("real-time metric function").

#include "eval/realtime.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <utility>

#include "core/time.hpp"
#include "eval/rt_metrics.hpp"

namespace sim::eval {

namespace rec = core::records;
using plugin::JobKind;
using plugin::JobState;

DeadlineTest deadline_test(const core::JobRecordView& j, Time deadline, Time t_cut) noexcept {
  if (j.state == JobState::DONE) return {true, j.end_us > deadline};
  const Time vs = j.t_state_us < t_cut ? j.t_state_us : t_cut;   // min(varsigma_j, T_end)
  const bool late = vs > deadline;
  return {late, late};
}

void IntervalAccum::add_track(std::span<const LookTime> looks, Time lo, Time hi) {
  for (std::size_t k = 0; k + 1 < looks.size(); ++k) {
    if (looks[k].start_us < lo || looks[k].start_us >= hi) continue;
    const std::int64_t ds = looks[k + 1].start_us - looks[k].start_us;
    const std::int64_t dr = looks[k + 1].release_us - looks[k].release_us;
    const double xi = static_cast<double>(ds - dr);
    ++count_;
    sum_us_ += ds;
    sum_xi2_ = sum_xi2_ + xi * xi;
    if (ds > max_us_) max_us_ = ds;
    ds_.push_back(static_cast<double>(ds));
  }
}

std::int64_t max_update_gap(Time first, std::span<const Time> posts, Time last) noexcept {
  Time prev = first;
  std::int64_t best = 0;
  for (const Time post : posts) {
    if (post <= first || post >= last) continue;
    if (post - prev > best) best = post - prev;
    prev = post;
  }
  if (last - prev > best) best = last - prev;
  return best;
}

double quantile_nearest_rank(std::span<const double> ascending, double p) {
  const std::size_t n = ascending.size();
  if (n == 0) return std::numeric_limits<double>::quiet_NaN();
  if (!(p > 0.0)) return ascending[0];
  const double r = std::ceil(p * static_cast<double>(n));   // EQ-11-041: std::ceil(p * n) in binary64
  std::size_t k = r < 1.0 ? 1 : static_cast<std::size_t>(r);
  if (k > n) k = n;
  return ascending[k - 1];
}

namespace {

RtMetric ratio(std::uint32_t e, std::int64_t a, std::int64_t b) {
  return RtMetric{e, rec::Form::RATIO, static_cast<double>(a), static_cast<double>(b), 0.0, b != 0, {}};
}

RtMetric quant(std::uint32_t e, const std::vector<double>& sorted, bool p_defined) {
  return RtMetric{e, rec::Form::QUANT, 0.0, 0.0, 0.0, p_defined && !sorted.empty(), sorted};
}

RtMetric mean(std::uint32_t e, double y) { return RtMetric{e, rec::Form::MEAN, 0.0, 0.0, y, true, {}}; }

std::int64_t clipped(Time a, Time b, Time t_cut) {   // |[a, b) n [0, t_cut)|
  const Time lo = a < 0 ? 0 : a;
  const Time hi = b > t_cut ? t_cut : b;
  return hi > lo ? hi - lo : 0;
}

// C_J = k_J t_d,J + t_sw of one look (CH03 EQ-03-010) through the sim_base helpers. rt_metrics is pure and has no
// engine time to end a run with; a result outside [0, 2^62) is core::kTimeOverflow.
Time look_time_us(const core::JobRecordView& j, const RtParams& prm) noexcept {
  return core::time_add(core::time_mul(j.k, j.dwell_us), prm.t_sw_us);
}

int kind_index(JobKind k) {   // N_LOOKS ... group order KIND_TRACK, KIND_INIT, KIND_CONFIRM, KIND_SEARCH
  switch (k) {
    case JobKind::TRACK: return 0;
    case JobKind::INIT: return 1;
    case JobKind::CONFIRM: return 2;
    case JobKind::SEARCH: return 3;
  }
  return 3;
}

const core::JobRecordView* find_job(std::span<const core::JobRecordView> jobs, JobId id) {
  const auto it = std::lower_bound(jobs.begin(), jobs.end(), id,
                                   [](const core::JobRecordView& j, JobId v) { return j.job_id < v; });
  return it != jobs.end() && it->job_id == id ? &*it : nullptr;
}

using JobsByTrack = std::map<TrackId, std::vector<const core::JobRecordView*>>;   // JobId ascending per track

// EQ-11-032 reconstructed from the job records (CH11 11.8 reconstruction rule), U_nom change points on [0, t_cut).
struct UnomResult {
  std::vector<std::pair<Time, double>> steps;
  double mean;
  double end;
};

UnomResult nominal_utilization(const JobsByTrack& by_track, std::span<const TrackSpan> tracks, const RtParams& prm,
                               Time t_cut) {
  struct TrackJobs {
    const TrackSpan* span;
    std::vector<const core::JobRecordView*> jobs;   // TRACK jobs of the track, JobId ascending
    std::size_t requested = 0;                      // jobs with request_us <= t
  };
  std::vector<TrackJobs> tj;
  tj.reserve(tracks.size());
  std::vector<Time> points{0};
  for (const TrackSpan& s : tracks) {
    if (s.l3_rejected) continue;                    // never admitted (CH08 8.6.4)
    TrackJobs t{&s, {}, 0};
    if (const auto it = by_track.find(s.track); it != by_track.end()) {
      for (const core::JobRecordView* j : it->second) {
        if (j->kind != JobKind::TRACK) continue;
        t.jobs.push_back(j);
        points.push_back(j->request_us);
        if (j->state == JobState::CANCELLED) points.push_back(j->t_state_us);
      }
    }
    points.push_back(s.confirm_us);
    if (s.end_us) points.push_back(*s.end_us);
    tj.push_back(std::move(t));
  }
  std::sort(points.begin(), points.end());
  points.erase(std::unique(points.begin(), points.end()), points.end());

  UnomResult out{{}, 0.0, prm.rho_s};
  for (const Time t : points) {
    if (t < 0 || t >= t_cut) continue;
    double u = prm.rho_s;                           // rebuilt at each point, tracks in TrackId order (11.8)
    for (TrackJobs& c : tj) {
      while (c.requested < c.jobs.size() && c.jobs[c.requested]->request_us <= t) ++c.requested;
      const bool visible = c.span->confirm_us <= t && !(c.span->end_us && *c.span->end_us <= t);
      if (!visible) continue;
      for (std::size_t k = c.requested; k-- > 0;) {   // highest JobId requested at or before t, not cancelled at t
        const core::JobRecordView& j = *c.jobs[k];
        if (j.state == JobState::CANCELLED && j.t_state_us <= t) continue;
        const Time cj = look_time_us(j, prm);
        const std::int64_t rel = j.deadline_us - j.release_req_us;
        u = u + static_cast<double>(cj) / static_cast<double>(rel > cj ? rel : cj);
        break;
      }
    }
    if (out.steps.empty() || out.steps.back().second != u) out.steps.emplace_back(t, u);
  }
  // 11.8 operation order: neighbouring intervals with equal values are merged first (steps holds change points only),
  // one product per interval, added in time order, one division.
  double integral = 0.0;
  for (std::size_t k = 0; k < out.steps.size(); ++k) {
    const Time next = k + 1 < out.steps.size() ? out.steps[k + 1].first : t_cut;
    integral = integral + out.steps[k].second * static_cast<double>(next - out.steps[k].first);
  }
  out.mean = integral / static_cast<double>(t_cut);
  if (!out.steps.empty()) out.end = out.steps.back().second;
  return out;
}

}  // namespace

RtValues rt_metrics(std::span<const core::JobRecordView> jobs, std::span<const StopSpan> stops,
                    std::span<const BlockSpan> blocks, std::span<const ClampRec> clamps,
                    std::span<const TrackSpan> tracks, const RtParams& params, Time t_cut) {
  RtValues out;
  std::int64_t n_looks[4] = {}, n_disc[4] = {}, n_cxl[4] = {}, n_unserved[4] = {};
  std::int64_t occ[4] = {};   // look time per kind (CH11 EQ-11-031)
  std::int64_t dl_a = 0, dl_b = 0, dl_late_exec = 0, dl_unexec = 0;
  std::int64_t search_a = 0, search_b = 0;
  std::int64_t req_a = 0, req_b = 0;
  std::int64_t n_trk = 0, n_post = 0, n_cxl_plugin = 0, n_imp = 0, n_explicit = 0;
  std::vector<double> lateness;

  JobsByTrack by_track;
  for (const core::JobRecordView& j : jobs)
    if (j.track_id != 0) by_track[j.track_id].push_back(&j);

  for (const core::JobRecordView& j : jobs) {
    const int ki = kind_index(j.kind);
    switch (j.state) {
      case JobState::DONE: {
        ++n_looks[ki];
        occ[ki] += clipped(j.start_us, core::time_add(j.start_us, look_time_us(j, params)), t_cut);
        break;
      }
      case JobState::DISCARDED: ++n_disc[ki]; break;
      case JobState::CANCELLED: ++n_cxl[ki]; break;
      case JobState::PENDING:
      case JobState::RELEASED: ++n_unserved[ki]; break;
      case JobState::RUNNING: break;
    }
    if (j.kind == JobKind::SEARCH) {   // EQ-11-029 over the SEARCH jobs (metric 87)
      const DeadlineTest ds = deadline_test(j, j.deadline_us, t_cut);
      if (ds.in_dl) {
        ++search_b;
        if (ds.miss) ++search_a;
      }
    }
    if (j.kind != JobKind::TRACK) continue;
    ++n_trk;
    const DeadlineTest d = deadline_test(j, j.deadline_us, t_cut);       // EQ-11-029
    if (d.in_dl) {
      ++dl_b;
      if (d.miss) {
        ++dl_a;
        if (j.state == JobState::DONE) ++dl_late_exec; else ++dl_unexec;
      }
    }
    if (j.state == JobState::DONE) lateness.push_back(static_cast<double>(j.end_us - j.deadline_us));
    const DeadlineTest dr = deadline_test(j, j.deadline_req_us, t_cut);  // EQ-11-057
    if (dr.in_dl) {
      ++req_b;
      if (dr.miss) ++req_a;
    }
    if (j.deadline_us > j.deadline_req_us) ++n_post;
    if (j.state == JobState::CANCELLED && j.end_cause == rec::JobEndCause::PLUGIN && j.t_state_us <= j.deadline_us)
      ++n_cxl_plugin;
    if (j.mode == plugin::ReleaseMode::EXPLICIT) {
      ++n_explicit;
      // s^prev: latest start of an executed look of the same track strictly before request_us (EQ-11-057).
      Time s_prev = -1;
      for (const core::JobRecordView* o : by_track[j.track_id])
        if (o->state == JobState::DONE && o->start_us < j.request_us && o->start_us > s_prev) s_prev = o->start_us;
      // EQ-11-057: an implicit deadline lies one interval after the release. The interval counts from the start of the
      // track's last executed look or, for a release after it, from its first dwell, one beam switch later. An EXPLICIT
      // job without an earlier executed look of its track is not counted in 86.
      const std::int64_t window = j.deadline_req_us - j.release_req_us;
      const std::int64_t from_start = j.release_req_us - s_prev;
      const std::int64_t from_dwell = from_start - params.t_sw_us;
      if (s_prev >= 0 && window != from_start && (from_dwell <= 0 || window != from_dwell)) ++n_imp;
    }
  }
  std::sort(lateness.begin(), lateness.end());

  // Revisit intervals and update gaps of every confirmed track, its whole life (metrics 76 - 79).
  IntervalAccum all;
  std::int64_t gap_sum = 0, gap_n = 0;
  std::vector<LookTime> looks;
  for (const TrackSpan& s : tracks) {
    // EQ-11-030: a track refused by L3 at its confirmation is not one of the tracks of 76 - 79.
    if (s.l3_rejected) continue;
    looks.clear();
    if (const auto it = by_track.find(s.track); it != by_track.end())
      for (const core::JobRecordView* j : it->second)
        if (j->kind == JobKind::TRACK && j->state == JobState::DONE) looks.push_back(LookTime{j->start_us, j->release_us});
    std::stable_sort(looks.begin(), looks.end(),
                     [](const LookTime& lhs, const LookTime& rhs) { return lhs.start_us < rhs.start_us; });
    all.add_track(looks, std::numeric_limits<Time>::min(), std::numeric_limits<Time>::max());
    const Time last = s.end_us && *s.end_us < t_cut ? *s.end_us : t_cut;
    const std::int64_t gap = max_update_gap(s.confirm_us, s.post_us, last);
    gap_sum += gap;
    ++gap_n;
  }
  std::vector<double> ds_all = all.samples();
  std::sort(ds_all.begin(), ds_all.end());

  // EQ-11-031: OVERHEAD is every stop fragment; the stops are those of the decision-time variant (kind DECISION).
  std::int64_t occ_stop = 0, stop_dec_us = 0, n_stop_dec = 0, occ_block = 0;
  for (const StopSpan& s : stops) {
    const std::int64_t span_us = clipped(s.start_us, s.end_us, t_cut);
    occ_stop += span_us;
    if (s.kind == core::StopKind::DECISION) {
      ++n_stop_dec;
      stop_dec_us += span_us;
    }
  }
  for (const BlockSpan& b : blocks) occ_block += clipped(b.start_us, b.end_us, t_cut);

  std::int64_t clamp_track = 0;
  for (const ClampRec& c : clamps) {
    const core::JobRecordView* j = find_job(jobs, c.job);
    if (j != nullptr && j->kind == JobKind::TRACK) ++clamp_track;
  }

  const UnomResult un = nominal_utilization(by_track, tracks, params, t_cut);
  out.u_nom_steps = un.steps;

  const double tc = static_cast<double>(t_cut);
  const std::size_t nq = params.quantiles.size();
  std::vector<double> runmax;
  if (!lateness.empty()) runmax.push_back(lateness.back());

  out.metrics.push_back(ratio(27, dl_a, dl_b));
  out.metrics.push_back(quant(28, lateness, nq > 0));
  out.metrics.push_back(quant(29, lateness, nq > 1));
  out.metrics.push_back(quant(30, lateness, nq > 2));
  out.metrics.push_back(quant(31, lateness, true));
  out.metrics.push_back(mean(36, static_cast<double>(occ[0]) / tc));
  out.metrics.push_back(mean(37, static_cast<double>(occ[1] + occ[2]) / tc));
  out.metrics.push_back(mean(38, static_cast<double>(occ[3]) / tc));
  out.metrics.push_back(mean(39, static_cast<double>(occ_block) / tc));
  out.metrics.push_back(mean(40, static_cast<double>(occ_stop) / tc));
  // EQ-11-031: rho_idle = (t_cut - sum of all lengths) / t_cut, the lengths summed exactly in int64, one division.
  const std::int64_t busy = occ[0] + occ[1] + occ[2] + occ[3] + occ_block + occ_stop;
  out.metrics.push_back(mean(41, static_cast<double>(t_cut - busy) / tc));
  out.metrics.push_back(mean(42, un.mean));
  out.metrics.push_back(mean(43, un.end));
  out.metrics.push_back(ratio(44, clamp_track, n_trk));
  out.metrics.push_back(quant(69, runmax, true));
  out.metrics.push_back(quant(70, runmax, true));
  out.metrics.push_back(ratio(76, all.sum_us(), all.count()));
  out.metrics.push_back(quant(77, ds_all, true));
  out.metrics.push_back(RtMetric{78, rec::Form::RMS, all.sum_jitter_sq(), static_cast<double>(all.count()), 0.0,
                                 all.count() != 0, {}});
  out.metrics.push_back(ratio(79, gap_sum, gap_n));
  out.metrics.push_back(ratio(83, req_a, req_b));
  out.metrics.push_back(ratio(84, n_post, n_trk));
  out.metrics.push_back(ratio(85, n_cxl_plugin, n_trk));
  out.metrics.push_back(ratio(86, n_imp, n_trk));
  out.metrics.push_back(ratio(87, search_a, search_b));

  // The 18 count rows in the CH12 12.6.4 row order, each with its group: the task kinds in kind_index order, N_CLAMP
  // (ALL), N_STOPS (DECISION).
  static constexpr std::string_view kKindGroup[4] = {"KIND_TRACK", "KIND_INIT", "KIND_CONFIRM", "KIND_SEARCH"};
  const auto by_kind = [&out](std::string_view name, const std::int64_t (&per_kind)[4]) {
    for (std::size_t i = 0; i < 4; ++i) out.counts.push_back(RtCount{name, kKindGroup[i], per_kind[i]});
  };
  by_kind("N_LOOKS", n_looks);
  by_kind("N_JOBS_DISCARDED", n_disc);
  by_kind("N_JOBS_CANCELLED", n_cxl);
  by_kind("N_JOBS_UNSERVED", n_unserved);
  out.counts.push_back(RtCount{"N_CLAMP", "ALL", static_cast<std::int64_t>(clamps.size())});
  out.counts.push_back(RtCount{"N_STOPS", "DECISION", n_stop_dec});

  out.side.push_back(RtCount{"DEADLINE_MISS_EXECUTED", "ALL", dl_late_exec});
  out.side.push_back(RtCount{"DEADLINE_MISS_UNEXECUTED", "ALL", dl_unexec});
  out.side.push_back(RtCount{"N_TRACK_JOBS_EXPLICIT", "ALL", n_explicit});
  out.side.push_back(RtCount{"STOP_TIME_DECISION_US", "ALL", stop_dec_us});
  return out;
}

}  // namespace sim::eval
