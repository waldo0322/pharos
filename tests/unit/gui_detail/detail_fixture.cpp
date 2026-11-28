// SPDX-License-Identifier: MIT
#include "detail_fixture.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

#include "gui/display/ring_columns.hpp"

namespace detail_fixture {

using namespace sim::gui;

Row::Row(Ring r) : ring_(r), cells_(static_cast<std::size_t>(kRingColumns[ring_index(r)])) {
  const std::string_view f = kRingColumnTypes[ring_index(r)];
  for (std::size_t i = 0; i < cells_.size(); ++i) cells_[i] = empty_cell_for(f[i]);
}

int Row::col(std::string_view column) const {
  const int c = display::column_index(ring_, column);
  if (c < 0) throw std::invalid_argument("no column " + std::string(column));
  return c;
}

Row& Row::i(std::string_view column, std::int64_t v) {
  cells_[static_cast<std::size_t>(col(column))] = cell_int(v);
  return *this;
}
Row& Row::u(std::string_view column, std::uint64_t v) {
  cells_[static_cast<std::size_t>(col(column))] = cell_uint(v);
  return *this;
}
Row& Row::f(std::string_view column, double v) {
  cells_[static_cast<std::size_t>(col(column))] = cell_float(v);
  return *this;
}
Row& Row::b(std::string_view column, bool v) {
  cells_[static_cast<std::size_t>(col(column))] = cell_bool(v);
  return *this;
}
Row& Row::s(std::string_view column, Cell string_index) {
  cells_[static_cast<std::size_t>(col(column))] = cell_string(string_index);
  return *this;
}
Cell Row::cell(std::string_view column) const { return cells_[static_cast<std::size_t>(col(column))]; }

Records::Records(std::size_t look_cap, std::size_t dwell_cap) {
  for (std::size_t q = 0; q < kRingCount; ++q) {
    const auto r = static_cast<Ring>(q);
    stores.rings[q].reset(r, r == Ring::LOOK ? look_cap : r == Ring::DWELL_TRUTH ? dwell_cap : 0);
  }
  stores.strings.clear();
}

void Records::publish(std::uint64_t index) {
  if (index != stores.strings.acked() + 1) return;
  const std::string& t = tokens_[static_cast<std::size_t>(index - 1)];
  StringIncrement inc;
  inc.entries.push_back(StringEntry{index, 0, static_cast<std::uint32_t>(t.size())});
  inc.bytes = t;
  inc.str_head = index;
  stores.strings.merge(inc);
}

Cell Records::token(std::string_view text) {
  for (std::size_t i = 0; i < tokens_.size(); ++i) {
    if (tokens_[i] == text) return cell_string(i + 1);
  }
  tokens_.emplace_back(text);
  const std::uint64_t index = tokens_.size();
  if (hold_from_ == 0 || index < hold_from_) publish(index);
  return cell_string(index);
}

void Records::release_strings() {
  hold_from_ = 0;
  for (std::uint64_t i = stores.strings.acked() + 1; i <= tokens_.size(); ++i) publish(i);
}

void Records::add(const Row& r) {
  const std::size_t q = ring_index(r.ring());
  RingIncrement inc;
  inc.first_seq = ++next_seq_[q];
  inc.n_rows = 1;
  inc.cells.assign(r.cells(), r.cells() + kRingColumns[q]);
  stores.rings[q].merge(inc);
}

void Records::skip(Ring r, std::uint64_t n) { next_seq_[ring_index(r)] += n; }

Row look_row(Records& rec, const Look& l) {
  Row r(Ring::LOOK);
  const bool done = l.state == "DONE";
  r.i("run", 0).u("job_id", l.job).s("task_kind", rec.token(l.kind));
  if (l.track != 0) r.i("track_id", l.track);
  r.s("job_state", rec.token(l.state));
  if (!done) r.s("end_cause", rec.token("EXPIRY"));
  r.i("t_req_us", l.release).i("release_req_us", l.release).i("release_us", l.release).i("deadline_us", l.deadline);
  if (l.start >= 0) r.i("start_us", l.start).i("start_delay_us", l.start - l.release);
  if (l.end >= 0) r.i("end_us", l.end).i("lateness_us", l.end - l.deadline);
  r.i("t_term_us", l.term);
  if (l.interval >= 0) r.i("interval_us", l.interval);
  r.i("rel_deadline_us", l.deadline - l.release).i("k", l.k).b("clamped", false).i("n_decisions", 0);
  r.s("combine", rec.token(l.combine));
  if (done) {
    r.i("aim_t_us", l.start + 50).f("aim_r_m", 60'000.0).f("aim_b_rad", 0.1).f("aim_e_rad", 0.05);
    r.f("threshold_lin", l.threshold);
    if (l.detected >= 0) r.b("detected", l.detected == 1).i("n_det_assigned", l.detected == 1 ? 1 : 0);
  }
  static constexpr std::array<std::string_view, 6> kY{"y0_lin", "y1_lin", "y2_lin", "y3_lin", "y4_lin", "y5_lin"};
  for (std::size_t i = 0; i < 6; ++i) r.f(kY[i], l.y[i]);
  r.f("snr_lin", l.snr).f("nis", l.nis);
  if (l.nis_dim >= 0) r.i("nis_dim", l.nis_dim);
  r.f("p_exist", l.p_exist).f("pd_hat_used", l.pd_hat);
  if (l.cons_miss >= 0) r.i("cons_miss", l.cons_miss);
  if (l.target != 0) {
    r.i("truth_target_id", l.target);
    r.f("aim_err_b_bw", l.aim_b_bw).f("aim_err_e_bw", l.aim_e_bw).f("aim_err_r_m", l.aim_r_m);
    r.f("est_err_pos_m", l.est_pos).f("est_err_vel_mps", l.est_vel).f("nees3", l.nees3).f("nees6", l.nees6);
    r.f("truth_a_mps2", l.truth_a);
    static constexpr std::array<std::string_view, 4> kMan{"man0", "man1", "man2", "man3"};
    for (std::size_t i = 0; i < 4; ++i) {
      if (l.man[i] >= 0) r.b(kMan[i], l.man[i] == 1);
    }
  }
  return r;
}

Row dwell_row(Records& rec, const DwellTruth& d) {
  Row r(Ring::DWELL_TRUTH);
  r.i("run", 0).i("start_us", d.start).i("end_us", d.start + 1000).i("idx", d.idx).i("k", d.k);
  r.i("look_start_us", d.start - d.idx * 1000).s("task_kind", rec.token(d.track != 0 ? "TRACK" : "SEARCH"));
  if (d.track != 0) r.i("track_id", d.track);
  r.u("job_id", d.job).i("waveform", 8).s("combine", rec.token("BLAIR-OR"));
  r.f("b_hat_rad", 0.1).f("e_hat_rad", 0.05).f("r_hat_m", 60'000.0).f("gate_half_m", 1500.0).f("threshold_lin", 13.0);
  r.f("energy_j", 0.5).i("n_bins_gate", 20).i("n_bins_computed", 20).i("n_det", d.bin_det ? 1 : 0);
  r.i("n_rows", d.target != 0 ? 1 : 0).i("row", 0);
  if (d.target != 0) {
    r.i("truth_target_id", d.target).b("truth_bound", d.bound).b("truth_in_gate", true).i("truth_t_us", d.start + 500);
    r.f("truth_range_m", 60'010.0).f("truth_b_rad", 0.1001).f("truth_e_rad", 0.0502).f("truth_vr_mps", -150.0);
    r.f("truth_obs_snr_lin", d.obs_snr).b("truth_bin_det", d.bin_det);
  }
  return r;
}

namespace {

class Rng {  // xorshift64*: fixed sequence per seed
 public:
  explicit Rng(std::uint64_t seed) : s_(seed * 0x9E3779B97F4A7C15ull + 1) {}
  double uniform() {
    s_ ^= s_ >> 12;
    s_ ^= s_ << 25;
    s_ ^= s_ >> 27;
    return static_cast<double>((s_ * 0x2545F4914F6CDD1Dull) >> 11) * 0x1.0p-53;
  }
  double normal() {  // sum of 12 uniforms - 6
    double v = -6.0;
    for (int i = 0; i < 12; ++i) v += uniform();
    return v;
  }
  double chi2(int dof) {
    double v = 0.0;
    for (int i = 0; i < dof; ++i) {
      const double z = normal();
      v += z * z;
    }
    return v;
  }

 private:
  std::uint64_t s_;
};

struct Entry {
  Time t;
  Look look;
};

}  // namespace

void synth_run(Records& rec, const std::vector<SynthTrack>& tracks, Time t_end) {
  std::vector<Entry> looks;
  std::vector<DwellTruth> dwells;
  std::uint64_t job = 0;
  for (Time t = 0; t + 1050 <= t_end; t += 100'000) {  // search looks (no track, no truth rows here)
    Look s;
    s.track = 0;
    s.job = ++job;
    s.kind = "SEARCH";
    s.release = t;
    s.deadline = t + 100'000;
    s.start = t + 3'000;
    s.end = s.start + 1050;
    s.term = s.end;
    s.detected = -1;
    looks.push_back(Entry{s.term, s});
  }
  for (const SynthTrack& st : tracks) {
    Rng rng(st.seed);
    double p = 0.5;
    std::int64_t misses = 0;
    Time prev_start = -1;
    const double eta = st.nci ? 20.3 : 13.0;
    for (int j = 0; j < st.n; ++j) {
      Look l;
      l.track = st.track;
      l.job = ++job;
      l.kind = j < 3 ? "INIT" : j < 6 ? "CONFIRM" : "TRACK";
      l.combine = st.nci ? "NCI" : "BLAIR-OR";
      l.release = st.t0 + static_cast<Time>(j) * st.period_us;
      l.deadline = l.release + st.period_us;
      if (l.release + 1100 + st.k * 1000 > t_end) break;
      if (j == st.n / 3) {  // a discarded job: expired before it ran
        l.state = "DISCARDED";
        l.term = l.deadline;
        l.k = st.k;
        l.detected = -1;
        l.threshold = kNaN;
        looks.push_back(Entry{l.term, l});
        continue;
      }
      l.start = l.release + static_cast<Time>(std::floor(rng.uniform() * 20.0)) * 1000;
      l.k = st.k;
      l.end = l.start + 50 + st.k * 1000;
      l.term = l.end;
      l.threshold = eta;
      if (prev_start >= 0) l.interval = l.start - prev_start;
      prev_start = l.start;
      const bool miss = j % 7 == 3;
      l.detected = miss ? 0 : 1;
      const double snr_db = 18.0 + 4.0 * std::sin(static_cast<double>(j) / 9.0);
      for (std::int64_t i = 0; i < st.k; ++i) {
        const double dwell_db = snr_db + 3.0 * (2.0 * rng.uniform() - 1.0);
        const bool det_here = !miss && (st.nci || dwell_db > 10.0 * std::log10(eta));
        if (!st.nci && det_here) l.y[static_cast<std::size_t>(i)] = std::pow(10.0, dwell_db / 10.0);
        DwellTruth d;
        d.track = st.track;
        d.job = l.job;
        d.start = l.start + 50 + i * 1000;
        d.idx = i;
        d.k = st.k;
        d.target = st.target;
        d.bound = st.target != 0;
        d.obs_snr = std::pow(10.0, (miss ? dwell_db - 8.0 : dwell_db) / 10.0);
        d.bin_det = st.nci ? !miss : det_here;
        dwells.push_back(d);
      }
      if (st.nci && !miss) l.snr = std::pow(10.0, (snr_db + 3.0 + rng.normal()) / 10.0);
      if (!miss) {
        l.nis = rng.chi2(3);
        l.nis_dim = 3;
      }
      p = miss ? std::max(0.06, p * 0.4) : p + 0.5 * (1.0 - p);
      misses = miss ? misses + 1 : 0;
      l.p_exist = p;
      l.pd_hat = 0.86 + 0.05 * std::sin(static_cast<double>(j) / 13.0);
      l.cons_miss = misses;
      if (st.target != 0) {
        l.target = st.target;
        l.aim_b_bw = 0.15 * (2.0 * rng.uniform() - 1.0);
        l.aim_e_bw = 0.12 * (2.0 * rng.uniform() - 1.0);
        l.aim_r_m = 40.0 * (2.0 * rng.uniform() - 1.0);
        l.est_pos = 20.0 + 30.0 * rng.uniform();
        l.est_vel = 2.0 + 6.0 * rng.uniform();
        if (!miss) {
          l.nees3 = rng.chi2(3);
          l.nees6 = rng.chi2(6);
        }
        const bool manoeuvre = j >= st.n * 2 / 5 && j <= st.n * 3 / 5;
        l.truth_a = manoeuvre ? 29.4 + 2.0 * rng.normal() : 0.3 + 0.4 * rng.uniform();
        l.man = {l.truth_a > 5.0 ? 1 : 0, l.truth_a > 1.0 ? 1 : 0, -1, -1};
      }
      looks.push_back(Entry{l.term, l});
    }
  }
  std::stable_sort(looks.begin(), looks.end(), [](const Entry& a, const Entry& b) { return a.t < b.t; });
  for (const Entry& e : looks) rec.add(look_row(rec, e.look));
  std::stable_sort(dwells.begin(), dwells.end(), [](const DwellTruth& a, const DwellTruth& b) { return a.start < b.start; });
  for (const DwellTruth& d : dwells) rec.add(dwell_row(rec, d));
}

RunStatic run_static(const std::vector<SynthTrack>& tracks, Time t_end) {
  RunStatic rs;
  rs.scenario_id = "SCN-DETAIL-FIXTURE";
  rs.master_seed = 20261111;
  rs.run_index = 0;
  rs.run_rel_path = "SCN-DETAIL-FIXTURE/s20261111-r00000";
  rs.policy_name = "EDF";
  rs.log_level = "L3";
  rs.t_end_us = t_end;
  rs.t_d_us = 1000;
  rs.k_max = 6;
  rs.t_min_us = 100'000;
  rs.t_sw_us = 50;
  rs.radar.eta = {13.0, 20.3, 26.0, 31.4, 36.6, 41.7};
  rs.tau_del = 0.05;
  rs.maneuver_thr_mps2 = {5.0, 1.0};
  rs.rt_quantiles = {0.5, 0.95, 0.99};
  rs.classes.push_back(ClassStatic{"aircraft", 1.0, 2});
  for (const SynthTrack& s : tracks) {
    if (s.target == 0) continue;
    if (std::any_of(rs.targets.begin(), rs.targets.end(), [&s](const TargetStatic& t) { return t.target_id == s.target; })) {
      continue;
    }
    rs.targets.push_back(TargetStatic{s.target, "aircraft", "T" + std::to_string(s.target), 0, t_end});
  }
  std::sort(rs.targets.begin(), rs.targets.end(),
            [](const TargetStatic& a, const TargetStatic& b) { return a.target_id < b.target_id; });
  return rs;
}

TrackRow track_row(TrackId id, sim::TrackStatus status, std::string_view cls) {
  TrackRow r;
  r.id = id;
  r.status = status;
  r.init_phase = status == sim::TrackStatus::INIT ? InitPhase::CONFIRMING : InitPhase::NONE;
  std::memset(r.cls.name, 0, sizeof r.cls.name);
  std::copy_n(cls.data(), std::min<std::size_t>(cls.size(), 32), r.cls.name);
  return r;
}

}  // namespace detail_fixture
