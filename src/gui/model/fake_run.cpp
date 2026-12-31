// SPDX-License-Identifier: MIT
#include "gui/model/fake_run.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

#include <pharos/geo.hpp>

#include "core/geo/geo_internal.hpp"
#include "core/hash/sha256.hpp"
#include "gui/model/tap_ring.hpp"

namespace sim::gui {

namespace {

constexpr double kDeg = 3.14159265358979323846 / 180.0;
constexpr Time kGridUs = 50'000;  // truth grid (EVAL_TICK, CH11 MDL-EVL-SAMPLE-v1)
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

struct Target {
  std::int64_t id = 0;
  Time t_spawn = 0, t_end = 0;
  double r0 = 0, rdot = 0, b0 = 0, bdot = 0, e0 = 0;
  bool alive = false;
  bool has_row = false;
  std::array<Cell, 17> row{};  // last grid truth row
};

struct Track {
  TrackId id = 0;
  int target = 0;
  TrackStatus status = TrackStatus::INIT;
  InitPhase phase = InitPhase::ACQUIRE;
  Time t_created = 0, t_confirmed = -1;
  double p_exist = 0.5;
  std::int32_t n_looks = 0, n_hits = 0, misses = 0;
  Time t_last_look = -1, t_last_update = -1;
  std::array<double, 6> x{};
  std::array<double, 21> p{};
  bool alive = true;
  Time t_ended = -1;
  JobId job = 0;  // current (unstarted or running) job
  Time dwell = 0;  // length of its dwells
};

struct Running {
  JobRow job;
  Time end = 0;
  std::vector<DwellAim> dwells;
};

constexpr std::size_t tri(std::size_t r, std::size_t c) { return r * 6 - r * (r - 1) / 2 + (c - r); }

ObserverConfig observer_config(const FakeRunConfig& cfg, const EngineChannels& ch) {
  ObserverConfig o = cfg.observer;
  o.max_lag_us = cfg.gui.pacing_max_lag_us;
  o.snapshot_period_us = cfg.gui.snapshot_period_us;
  o.start_paused = ch.start_paused.value_or(cfg.gui.pacing_start_paused);
  o.timer_res_us = ch.timer_res_us;  // set by the session thread before the run function starts
  return o;
}

class FakeWorld final : public ISnapshotContent {
 public:
  FakeWorld(EngineChannels& ch, const FakeRunConfig& cfg)
      : ch_(ch), cfg_(cfg), obs_cfg_(observer_config(cfg, ch)), core_(ch, *this, obs_cfg_) {
    for (std::size_t q = 0; q < kRingCount; ++q) {
      const auto r = static_cast<Ring>(q);
      taps_.emplace_back(r, static_cast<std::size_t>(ring_size(cfg.gui, r)));
    }
    site_ = geo::make_site(geo::Lla{37.0 * kDeg, 127.0 * kDeg, 50.0}, 0.0, 10.0 * kDeg);
    for (int i = 0; i < cfg.n_targets; ++i) {
      Target t;
      t.id = i + 1;
      t.t_spawn = 500'000 + static_cast<Time>(i) * 1'500'000;
      t.t_end = (i == cfg.n_targets - 1 && cfg.n_targets > 1) ? std::min<Time>(45'000'000, cfg.t_end_us) : cfg.t_end_us;
      t.r0 = 25'000.0 + std::fmod(7'000.0 * i, 110'000.0);
      t.rdot = (t.r0 > 80'000.0 ? -1.0 : 1.0) * (150.0 + 10.0 * i);
      t.b0 = (-50.0 + std::fmod(37.0 * i, 100.0)) * kDeg;
      t.bdot = (i % 2 == 0 ? 0.15 : -0.15) * kDeg;
      t.e0 = (1.0 + 0.3 * (i % 5)) * kDeg;
      targets_.push_back(t);
    }
    occ_.resize(static_cast<std::size_t>((cfg.t_end_us + cfg.gui.util_bin_us - 1) / cfg.gui.util_bin_us) + 1);
    for (std::size_t j = 0; j < occ_.size(); ++j) occ_[j].j = static_cast<std::int64_t>(j);
  }

  RunOutcome run() {
    RunOutcome out;
    if (cfg_.reject_output_exists) {  // CH02 Algorithm 2.3: OUTPUT_EXISTS before any file and any observer call
      out.result.status = RunStatus::REJECTED;
      out.result.reject = RejectRule::OUTPUT_EXISTS;
      return out;
    }
    const RunStatic rs = make_run_static();
    event(0, "RUN_START", "ENGINE", 0, 0, 0, cfg_.scenario_id);  // the tap is attached before the first record
    core_.on_run_start(rs);
    RunStatus status = RunStatus::OK;
    Time t = 0;
    for (;; t += cfg_.t_d_us) {
      if (t >= cfg_.t_end_us) {  // the SCENARIO_END instant: before_instant, then the handler, no after_instant
        if (core_.before_instant(cfg_.t_end_us)) {
          status = RunStatus::ABORT_USER;
        } else {
          event(cfg_.t_end_us, "SCENARIO_END", "ENGINE", 0, live_targets(), live_tracks(), "");
        }
        break;
      }
      if (core_.before_instant(t)) {
        status = RunStatus::ABORT_USER;
        break;
      }
      if (cfg_.abort_at_us >= 0 && t >= cfg_.abort_at_us) {  // RunAbort{PLG}: no on_run_ending, no END snapshot
        event(t, "ERROR", "PLUGIN", 0, 0, 0, "on_look_complete:request_look");
        out.result.status = RunStatus::ABORT_PLUGIN;
        out.result.run_id = run_id();
        out.result.result_hash = hash(t, out.result.status);
        out.perf = core_.perf();
        return out;
      }
      if (process_instant(t)) {
        status = RunStatus::ABORT_USER;
        break;
      }
      core_.after_instant(t, t + cfg_.t_d_us);
    }
    core_.on_run_ending(status);
    out.result.status = status;
    out.result.run_id = run_id();
    out.result.result_hash = hash(t, status);
    out.perf = core_.perf();
    return out;
  }

  void fill(Snapshot& s, Boundary b, Time t_cur) override {
    const Time t_ref = b == Boundary::STEP ? t_cur : core_.t_last();
    s.tracks.clear();
    s.eval_tracks.clear();
    for (const Track& k : tracks_) {
      if (!k.alive) continue;
      s.tracks.push_back(track_row(k));
      s.eval_tracks.push_back(EvalTrackRow{k.id, targets_[static_cast<std::size_t>(k.target)].id, false, -1, false});
    }
    s.ended.clear();
    for (const Track& k : tracks_) {
      if (!k.alive && t_ref - k.t_ended <= cfg_.gui.track_ended_fade_us) {
        s.ended.push_back(EndedTrackRow{k.id, k.t_ended, strings_.intern("TRACK_DELETE"), strings_.intern("EXISTENCE"),
                                        {k.x[0], k.x[1], k.x[2]}});
      }
    }
    s.truth.clear();
    for (const Target& g : targets_) {
      if (!g.alive || !g.has_row) continue;
      TruthRow r;
      r.cells = g.row;
      r.t_in_us = g.t_spawn + 500'000;
      r.state = t_ref >= r.t_in_us ? TargetEvalState::OPEN : TargetEvalState::PRE;
      s.truth.push_back(r);
    }
    s.unstarted.clear();
    for (const JobRow& j : jobs_) {
      JobRow u = j;
      u.state = u.release_us <= std::max<Time>(t_ref, 0) ? JobStateCode::RELEASED : JobStateCode::PENDING;
      s.unstarted.push_back(u);
    }
    BeamSnapshot& beam = s.beam;
    beam.has_running = running_.has_value();
    beam.state = beam.has_running ? BeamStateCode::LOOK : BeamStateCode::FREE;
    beam.busy_until_us = beam.has_running ? running_->end : std::max<Time>(t_ref, 0);
    if (beam.has_running) {
      beam.running.job = running_->job;
      beam.running.first_dwell_us = running_->job.start_us;
      beam.running.threshold_lin = 13.0;
      beam.running.dwells = running_->dwells;
    } else {
      beam.running.dwells.clear();
    }
    beam.pending_overhead_us = 0;
    beam.next_block_start_us = kNoTimeUs;
    beam.occupancy = occupancy_;
    beam.u_nom = u_nom();
    Counters& c = s.counters;
    c.counts.clear();
    c.counts.push_back(CounterRow{strings_.intern("N_TRACKS"), static_cast<std::int64_t>(tracks_.size())});
    c.counts.push_back(CounterRow{strings_.intern("N_LOOKS"), n_looks_});
    c.deadline_misses = deadline_misses_;
    c.warnings.clear();
    c.plugin_counters.clear();
    c.plugin_counters.push_back(PluginCounterRow{0, strings_.intern("decisions"), static_cast<double>(decisions_)});
    // Occupancy bins: closed at instant-boundary publications only; all of them at END.
    if (b != Boundary::STEP) close_bins(b == Boundary::END ? std::numeric_limits<Time>::max() : core_.t_last());
    s.occ_open.clear();
    const auto top = static_cast<std::size_t>(std::max<Time>(t_ref, 0) / cfg_.gui.util_bin_us);
    for (std::size_t j = lowest_open_; j <= top && j < occ_.size(); ++j) s.occ_open.push_back(occ_[j]);
    for (std::size_t q = 0; q < kRingCount; ++q) {
      taps_[q].copy_increment(ch_.ack[q].load(std::memory_order_acquire), s.rings[q]);
      s.ring_head[q] = taps_[q].head();
    }
    if (!strings_.copy_increment(ch_.ack_str.load(std::memory_order_acquire), s.strings)) {
      throw std::length_error("string entry larger than the slot string area");  // observer failure (13.3b.4)
    }
  }

 private:
  // ---- the synthetic world -----------------------------------------------------------------------------------
  geo::Rbe rbe_at(const Target& g, Time t) const {
    const double dt = static_cast<double>(t - g.t_spawn) / 1e6;
    return geo::Rbe{g.r0 + g.rdot * dt, g.b0 + g.bdot * dt, g.e0};
  }
  Vec<3> enu_at(const Target& g, Time t) const { return geo::rbe_to_enu(site_, rbe_at(g, t)); }

  void truth_row(Target& g, Time t) {
    const Vec<3> p = enu_at(g, t);
    const Vec<3> p1 = enu_at(g, t + 1000);
    const Vec<3> pm = enu_at(g, t - 1000);
    const geo::Rbe a = rbe_at(g, t);
    Cell* c = g.row.data();
    c[0] = cell_int(cfg_.run_index);
    c[1] = cell_int(t);
    c[2] = cell_int(g.id);
    for (int i = 0; i < 3; ++i) {
      c[3 + i] = cell_float(p.v[i]);
      c[6 + i] = cell_float((p1.v[i] - pm.v[i]) / 2e-3);
      c[9 + i] = cell_float((p1.v[i] - 2.0 * p.v[i] + pm.v[i]) / 1e-6);
    }
    c[12] = cell_float(a.range_m);
    c[13] = cell_float(a.b_rad);
    c[14] = cell_float(a.e_rad);
    c[15] = cell_bool(true);
    c[16] = cell_float(1.0);
    g.has_row = true;
  }

  void event(Time t, const char* name, const char* source, std::int64_t track, std::int64_t i1, std::int64_t i2,
             const std::string& tag, const char* reason = nullptr) {
    Cell* c = tap(Ring::EVENT).append();
    c[0] = cell_int(cfg_.run_index);
    c[1] = cell_int(t);
    c[2] = cell_string(strings_.intern(name));
    c[4] = cell_string(strings_.intern(source));
    if (track > 0) c[6] = cell_int(track);
    if (reason != nullptr) c[9] = cell_string(strings_.intern(reason));
    if (i1 != 0 || i2 != 0) {
      c[11] = cell_int(i1);
      c[12] = cell_int(i2);
    }
    if (!tag.empty()) c[16] = cell_string(strings_.intern(tag));
  }

  TapRing& tap(Ring r) { return taps_[ring_index(r)]; }

  std::int64_t live_targets() const {
    return std::count_if(targets_.begin(), targets_.end(), [](const Target& g) { return g.alive; });
  }
  std::int64_t live_tracks() const {
    return std::count_if(tracks_.begin(), tracks_.end(), [](const Track& k) { return k.alive; });
  }
  double u_nom() const {
    Time used = 0;  // antenna time of one look per live track
    for (const Track& k : tracks_) used += k.alive ? cfg_.k_track * k.dwell : 0;
    return static_cast<double>(used) / static_cast<double>(cfg_.track_period_us);
  }
  // The length of the dwells of a look at g released at t.
  Time dwell_length(const Target& g, Time t) const {
    if (!cfg_.dwell_by_range) return cfg_.t_d_us;
    const double r = rbe_at(g, t).range_m;
    return (r < 50'000.0 ? 1 : r < 100'000.0 ? 2 : 3) * cfg_.t_d_us;
  }

  JobRow& new_job(JobKindCode kind, TrackId track, Time t_req, Time release, int k, Time dwell) {
    JobRow j;
    j.id = ++last_job_;
    j.kind = kind;
    j.track = track;
    j.state = JobStateCode::PENDING;
    j.release_mode = 1;
    j.request_us = t_req;
    j.release_req_us = release;
    j.release_us = release;
    j.deadline_us = release + cfg_.track_period_us;
    j.period_us = kind == JobKindCode::SEARCH ? kNoTimeUs : cfg_.track_period_us;
    j.k = static_cast<std::int8_t>(k);
    j.waveform = 8;
    j.exec_us = k * dwell;
    j.weight = 1.0;
    jobs_.push_back(j);
    return jobs_.back();
  }

  void lifecycle(Time t) {
    for (Target& g : targets_) {
      if (!g.alive && t == g.t_spawn) {
        g.alive = true;
        event(t, "TRUTH_SPAWN", "TARGET_SIM", 0, 0, 0, "aircraft");
      }
      if (g.alive && t == g.t_end && g.t_end < cfg_.t_end_us) {
        g.alive = false;
        event(t, "TRUTH_END", "TARGET_SIM", 0, 0, 0, "", "DECLARED_END");
      }
    }
    for (std::size_t i = 0; i < targets_.size(); ++i) {
      const Target& g = targets_[i];
      if (t == g.t_spawn + 1'000'000 && g.alive) {
        Track k;
        k.id = static_cast<TrackId>(tracks_.size() + 1);
        k.target = static_cast<int>(i);
        k.t_created = t;
        set_estimate(k, t);
        k.dwell = dwell_length(g, t);
        k.job = new_job(JobKindCode::INIT, k.id, t, t, 1, k.dwell).id;
        tracks_.push_back(k);
        event(t, "TRACK_INIT", "TRACK_MGMT", k.id, 0, 0, "", "SEARCH");
      }
    }
    for (Track& k : tracks_) {
      if (!k.alive) continue;
      const Target& g = targets_[static_cast<std::size_t>(k.target)];
      if (k.status == TrackStatus::INIT && k.phase == InitPhase::ACQUIRE && t == k.t_created + 1'000'000) {
        k.phase = InitPhase::CONFIRMING;
      } else if (k.status == TrackStatus::INIT && t == k.t_created + 2'000'000) {
        k.status = TrackStatus::CONFIRMED;
        k.phase = InitPhase::NONE;
        k.t_confirmed = t;
        event(t, "TRACK_CONFIRM", "TRACK_MGMT", k.id, 0, 0, "M-OF-N");
      }
      if (!g.alive && t >= g.t_end + 2'000'000 && !(running_ && running_->job.track == k.id)) {
        k.alive = false;
        k.t_ended = t;
        jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(), [&k](const JobRow& j) { return j.track == k.id; }),
                    jobs_.end());
        event(t, "TRACK_DELETE", "TRACK_MGMT", k.id, k.misses, 0, "", "EXISTENCE");
      }
    }
  }

  void set_estimate(Track& k, Time t) {
    const Target& g = targets_[static_cast<std::size_t>(k.target)];
    const Vec<3> p = enu_at(g, t);
    const Vec<3> p1 = enu_at(g, t + 1000);
    const double wobble = 30.0 * std::sin(0.7 * static_cast<double>(k.n_looks + 1));
    for (int i = 0; i < 3; ++i) {
      k.x[static_cast<std::size_t>(i)] = p.v[i] + wobble;
      k.x[static_cast<std::size_t>(3 + i)] = (p1.v[i] - p.v[i]) / 1e-3;
    }
    k.p.fill(0.0);
    const double shrink = std::pow(0.9, k.n_looks) + 0.1;
    for (std::size_t d = 0; d < 6; ++d) k.p[tri(d, d)] = (d < 3 ? 120.0 * 120.0 : 25.0 * 25.0) * shrink;
    k.p[tri(0, 1)] = 0.2 * k.p[tri(0, 0)];
    k.t_last_update = t;
  }

  JobKindCode look_kind(const Track& k) const {
    if (k.status == TrackStatus::CONFIRMED) return JobKindCode::TRACK;
    return k.phase == InitPhase::ACQUIRE ? JobKindCode::INIT : JobKindCode::CONFIRM;
  }

  // Returns the look that ended at t, if any.
  std::optional<FinishedLook> advance_look(Time t) {
    if (!running_) return std::nullopt;
    Running& r = *running_;
    const Time dwell = job_dwell_us(r.job, 0);
    // the dwell that ended at t gets its dwells.csv row now
    for (std::size_t i = 0; i < r.dwells.size(); ++i) {
      if (r.dwells[i].start_us + dwell == t) dwell_row(r, i);
    }
    if (t < r.end) {
      const Time next = r.job.start_us + static_cast<Time>(r.dwells.size()) * dwell;
      if (next == t) r.dwells.push_back(aim(r.job, t));
      return std::nullopt;
    }
    FinishedLook f{r.job.kind, r.job.track};
    look_row(r, t);
    ++n_looks_;
    ++decisions_;
    if (r.job.kind != JobKindCode::SEARCH) {
      for (Track& k : tracks_) {
        if (k.id != r.job.track || !k.alive) continue;
        ++k.n_looks;
        ++k.n_hits;
        k.t_last_look = r.job.start_us;
        k.p_exist = std::min(0.999, k.p_exist + 0.5 * (1.0 - k.p_exist));
        set_estimate(k, t);
        if (t > r.job.deadline_us) {
          ++deadline_misses_;
          event(t, "DEADLINE_MISS", "DISPATCHER", k.id, t - r.job.deadline_us, r.job.deadline_us, "");
        }
        const Time release = r.job.release_us + cfg_.track_period_us;
        k.dwell = dwell_length(targets_[static_cast<std::size_t>(k.target)], release);
        const int n_dwells = look_kind(k) == JobKindCode::TRACK ? cfg_.k_track : 1;
        k.job = new_job(look_kind(k), k.id, t, release, n_dwells, k.dwell).id;
      }
    }
    running_.reset();
    return f;
  }

  DwellAim aim(const JobRow& j, Time t) const {
    if (j.kind == JobKindCode::SEARCH) {
      const int c = j.search_cell;
      return DwellAim{t, 75'000.0, (-45.0 + 2.0 * (c % 46)) * kDeg, 2.0 * kDeg};
    }
    for (const Track& k : tracks_) {
      if (k.id != j.track) continue;
      const geo::Rbe a = rbe_at(targets_[static_cast<std::size_t>(k.target)], t);
      return DwellAim{t, a.range_m, a.b_rad, a.e_rad};
    }
    return DwellAim{t, 0.0, 0.0, 0.0};
  }

  bool dispatch(Time t) {
    if (running_) return false;
    std::size_t best = jobs_.size();
    for (std::size_t i = 0; i < jobs_.size(); ++i) {
      const JobRow& j = jobs_[i];
      if (j.release_us > t) continue;
      if (best == jobs_.size() || j.deadline_us < jobs_[best].deadline_us ||
          (j.deadline_us == jobs_[best].deadline_us && j.id < jobs_[best].id)) {
        best = i;
      }
    }
    JobRow job;
    if (best < jobs_.size()) {
      job = jobs_[best];
      jobs_.erase(jobs_.begin() + static_cast<std::ptrdiff_t>(best));
    } else {
      JobRow& s = new_job(JobKindCode::SEARCH, 0, t, t, 1, cfg_.t_d_us);
      s.search_cell = static_cast<std::int32_t>(search_cell_++ % 46);
      job = s;
      jobs_.pop_back();
    }
    job.state = JobStateCode::RUNNING;
    job.start_us = t;
    Running r;
    r.job = job;
    r.end = t + job.exec_us;
    r.dwells.push_back(aim(job, t));
    running_ = r;
    return true;
  }

  void dwell_row(const Running& r, std::size_t i) {
    const DwellAim& d = r.dwells[i];
    Cell* c = tap(Ring::DWELL).append();
    c[0] = cell_int(cfg_.run_index);
    c[1] = cell_int(d.start_us);
    c[2] = cell_int(d.start_us + job_dwell_us(r.job, 0));
    c[3] = cell_int(static_cast<std::int64_t>(i));
    c[4] = cell_int(r.job.k);
    c[5] = cell_int(r.job.start_us);
    c[6] = cell_string(strings_.intern(to_token(r.job.kind)));
    if (r.job.track != 0) c[7] = cell_int(r.job.track);
    c[8] = cell_uint(r.job.id);
    c[9] = cell_int(8);
    c[10] = cell_string(strings_.intern("BLAIR-OR"));
    c[11] = cell_float(d.b_hat_rad);
    c[12] = cell_float(d.e_hat_rad);
    c[13] = cell_float(d.r_hat_m);
    c[14] = cell_float(1500.0);
    c[15] = cell_float(13.0);
    c[16] = cell_float(0.5);
    c[17] = cell_int(20);
    c[18] = cell_int(20);
    c[19] = cell_int(r.job.kind == JobKindCode::SEARCH ? 0 : 1);
    c[20] = cell_int(0);
    c[21] = cell_int(0);
  }

  void look_row(const Running& r, Time t_end) {
    const JobRow& j = r.job;
    Cell* c = tap(Ring::LOOK).append();
    c[0] = cell_int(cfg_.run_index);
    c[1] = cell_uint(j.id);
    c[2] = cell_string(strings_.intern(to_token(j.kind)));
    if (j.track != 0) c[3] = cell_int(j.track);
    c[5] = cell_string(strings_.intern("DONE"));
    c[7] = cell_int(j.request_us);
    c[8] = cell_int(j.release_req_us);
    c[9] = cell_int(j.release_us);
    c[10] = cell_int(j.deadline_us);
    c[11] = cell_int(j.start_us);
    c[12] = cell_int(t_end);
    c[13] = cell_int(t_end);
    c[14] = cell_int(t_end - j.deadline_us);
    c[15] = cell_int(j.start_us - j.release_us);
    c[17] = cell_int(j.deadline_us - j.release_us);
    c[18] = cell_int(j.k);
    c[19] = cell_bool(false);
    c[125] = cell_int(job_dwell_us(j, 0));
  }

  void add_occupancy(Time t) {
    const Time d = cfg_.t_d_us;
    Time* cum = &occupancy_.idle_us;
    OccBin& bin = occ_[static_cast<std::size_t>(t / cfg_.gui.util_bin_us)];
    Time* per = &bin.o.idle_us;
    if (running_) {
      switch (running_->job.kind) {
        case JobKindCode::TRACK: cum = &occupancy_.track_us; per = &bin.o.track_us; break;
        case JobKindCode::INIT: cum = &occupancy_.init_us; per = &bin.o.init_us; break;
        case JobKindCode::CONFIRM: cum = &occupancy_.confirm_us; per = &bin.o.confirm_us; break;
        case JobKindCode::SEARCH: cum = &occupancy_.search_us; per = &bin.o.search_us; break;
      }
    }
    *cum += d;
    *per += d;
  }

  void close_bins(Time t_last) {
    // bin j is complete once the intervals [t, t + t_d) up to (j + 1) Delta_u are counted
    while (lowest_open_ < occ_.size()) {
      const Time end = (static_cast<Time>(lowest_open_) + 1) * cfg_.gui.util_bin_us;
      const bool done = t_last == std::numeric_limits<Time>::max() || end <= t_last + cfg_.t_d_us;
      if (!done) break;
      if (static_cast<Time>(lowest_open_) * cfg_.gui.util_bin_us >= cfg_.t_end_us) break;
      const std::array<Cell, 9> cells = occ_cells(occ_[lowest_open_]);
      std::copy(cells.begin(), cells.end(), tap(Ring::OCC).append());
      ++lowest_open_;
    }
  }

  void grid(Time t) {
    if (t % kGridUs != 0) return;
    const std::int64_t m = t / kGridUs;
    for (Target& g : targets_) {
      if (!g.alive) continue;
      truth_row(g, t);
      if (m % cfg_.gui.truth_trail_every == 0) std::copy(g.row.begin(), g.row.end(), tap(Ring::TRUTH).append());
    }
  }

  bool process_instant(Time t) {
    lifecycle(t);
    const std::optional<FinishedLook> ended = advance_look(t);
    if (core_.at_step(true, t, 1, ended ? &*ended : nullptr)) return true;  // the queue item of this instant
    if (dispatch(t) && core_.at_step(false, t, 2, nullptr)) return true;   // DISPATCH with r != BEAM_BUSY
    add_occupancy(t);
    grid(t);
    return false;
  }

  TrackRow track_row(const Track& k) const {
    TrackRow r;
    r.id = k.id;
    r.status = k.status;
    r.init_phase = k.status == TrackStatus::INIT ? k.phase : InitPhase::NONE;
    r.t_created_us = k.t_created;
    r.t_confirmed_us = k.t_confirmed;
    r.p_exist = k.p_exist;
    r.consecutive_misses = k.misses;
    r.n_looks = k.n_looks;
    r.n_hits = k.n_hits;
    r.n_opp = 0;
    r.t_last_look_us = k.t_last_look;
    r.t_last_update_us = k.t_last_update;
    r.x_upd = k.x;
    r.p_upd = k.p;
    r.mu = {1.0, kNaN, kNaN};
    r.nis_last = 2.0;
    r.nis_dim = 3;
    r.k_decl = static_cast<std::int8_t>(cfg_.k_track);
    for (const JobRow& j : jobs_) {
      if (j.track != k.id) continue;
      r.has_pending = true;
      r.pending = PendingRow{j.release_us, j.deadline_us, j.k};
    }
    constexpr std::string_view kClass = "aircraft";
    std::copy(kClass.begin(), kClass.end(), r.cls.name);
    return r;
  }

  RunStatic make_run_static() const {
    RunStatic rs;
    rs.scenario_id = cfg_.scenario_id;
    rs.master_seed = cfg_.master_seed;
    rs.run_index = cfg_.run_index;
    rs.run_rel_path = run_id();
    rs.policy_name = "EDF";
    rs.log_level = "L2";
    rs.t_end_us = cfg_.t_end_us;
    rs.t_d_us = cfg_.t_d_us;
    rs.k_max = 6;
    rs.t_min_us = cfg_.track_period_us / 4;
    rs.t_sw_us = 0;
    rs.radar.r_min_m = 1'500.0;
    rs.radar.r_max_m = 149'896.2;
    rs.radar.r_max_long_m = (cfg_.dwell_by_range ? 3 : 1) * rs.radar.r_max_m;
    rs.radar.b_max_rad = 60.0 * kDeg;
    rs.radar.e_max_rad = 60.0 * kDeg;
    rs.radar.e_b_rad = 10.0 * kDeg;
    rs.radar.gate_half_m = 1500.0;
    rs.radar.eta = {13.0, 9.0, 7.5, 6.6, 6.0, 5.6};
    rs.site = SiteStatic{37.0 * kDeg, 127.0 * kDeg, 50.0};
    rs.search.variant = "RASTER";
    rs.classes.push_back(ClassStatic{"aircraft", 1.0, cfg_.k_track});
    rs.tau_del = 0.05;
    for (const Target& g : targets_) {
      rs.targets.push_back(TargetStatic{g.id, "aircraft", "T" + std::to_string(g.id), g.t_spawn, g.t_end});
    }
    rs.plugins.push_back(PluginStatic{"ALG-EDF-v1", "STANDARD", "EDF", 1, {"decisions"}});
    rs.models.push_back(ModelStatic{"INF-GUI-v1", "STANDARD"});
    rs.rt_quantiles = {0.5, 0.95, 0.99};
    rs.gui = cfg_.gui;
    return rs;
  }

  std::string run_id() const {
    std::string r = std::to_string(cfg_.run_index);
    if (r.size() < 5) r.insert(0, 5 - r.size(), '0');
    return cfg_.scenario_id + "/s" + std::to_string(cfg_.master_seed) + "-r" + r;
  }

  std::array<std::uint8_t, 32> hash(Time t, RunStatus st) const {
    const std::string text = "fake:" + run_id() + ":" + std::to_string(t) + ":" + std::string(to_token(st));
    return hash::sha256(text);
  }

  EngineChannels& ch_;
  FakeRunConfig cfg_;
  ObserverConfig obs_cfg_;
  ObserverCore core_;
  std::vector<TapRing> taps_;
  TapStrings strings_;
  geo::Site site_{};
  std::vector<Target> targets_;
  std::vector<Track> tracks_;
  std::vector<JobRow> jobs_;  // unstarted jobs, JobId ascending
  std::optional<Running> running_;
  JobId last_job_ = 0;
  std::int64_t search_cell_ = 0;
  std::int64_t n_looks_ = 0;
  std::int64_t deadline_misses_ = 0;
  std::int64_t decisions_ = 0;
  Occupancy occupancy_;
  std::vector<OccBin> occ_;
  std::size_t lowest_open_ = 0;
};

}  // namespace

RunOutcome run_fake(EngineChannels& ch, const FakeRunConfig& cfg) {
  auto world = std::make_unique<FakeWorld>(ch, cfg);
  return world->run();
}

}  // namespace sim::gui
