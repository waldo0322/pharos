// SPDX-License-Identifier: MIT
#include "twin_run.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/hash/sha256.hpp"
#include "core/records/log_codes.hpp"
#include "core/records/row_builder.hpp"
#include "core/serial/toml_tree.hpp"
#include "gui/model/tap_ring.hpp"
#include "gui/replay/run_static_build.hpp"
#include "replay_test_util.hpp"

namespace replay_test {

namespace {

using namespace sim::gui;
using sim::JobId;
using sim::Time;
using sim::TrackId;
using sim::TrackStatus;
namespace rec = sim::core::records;
namespace fid = sim::core::file_id;
using CoreCell = sim::core::Cell;

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr Time kGridUs = 50'000;
constexpr std::uint32_t kRun = 3;
constexpr std::int64_t kSeed = 20261111;
constexpr std::string_view kScenario = "SCN-TWIN";

constexpr std::size_t tri(std::size_t r, std::size_t c) { return r * 6 - r * (r - 1) / 2 + (c - r); }

struct Target {
  std::int64_t id = 0;
  Time spawn = 0, end = 0;
  std::array<double, 3> p0{}, v{};
  bool alive = false, ended = false, has_row = false;
  std::array<Cell, 17> last{};
};

struct Track {
  TrackId id = 0;
  std::size_t target = 0;
  TrackStatus status = TrackStatus::INIT;
  InitPhase phase = InitPhase::ACQUIRE;
  Time created = 0, confirmed = -1, ended = -1;
  bool alive = true;
  std::string_view end_reason;
  double p_exist = 0.5;
  std::int32_t misses = 0, max_miss = 0, n_looks = 0, n_hits = 0, init_looks = 0, confirm_looks = 0;
  std::int32_t n_cancelled = 0, n_discarded = 0;
  Time last_look = -1, last_update = -1, last_release = -1;
  std::array<double, 6> x{};
  std::array<double, 21> p{};
  bool has_post = false;
};

struct Job {
  JobRow row;
  Time expiry = 0;
  Time dwell = 0;  // length of each dwell
};

struct Running {
  Job job;
  Time end = 0;
  std::vector<DwellAim> dwells;
};

class Twin final : public ISnapshotContent {
 public:
  Twin(EngineChannels& ch, const TwinConfig& cfg)
      : ch_(ch), cfg_(cfg), obs_(observer(cfg, ch)), core_(ch, *this, obs_), folder_(cfg.folder) {
    for (std::size_t q = 0; q < kRingCount; ++q) {
      const auto r = static_cast<Ring>(q);
      taps_.emplace_back(r, static_cast<std::size_t>(ring_size(cfg.gui, r)));
    }
    for (int i = 0; i < 5; ++i) {
      Target g;
      g.id = i + 1;
      g.spawn = 200'000 + static_cast<Time>(i) * 700'000;
      g.end = i == 4 ? 9'000'000 : cfg.t_end_us;
      g.p0 = {20'000.0 + 5'000.0 * i, 10'000.0 - 3'000.0 * i, 3'000.0 + 500.0 * i};
      g.v = {-150.0 + 20.0 * i, 80.0, 0.0};
      targets_.push_back(g);
    }
  }

  RunOutcome run() {
    const sim::serial::TomlParseResult c = sim::serial::parse_toml(twin_config_toml(cfg_));
    const sim::serial::TomlParseResult s = sim::serial::parse_toml(twin_scenario_toml());
    replay::RunIdentity id;
    id.scenario_id = std::string(kScenario);
    id.master_seed = kSeed;
    id.run_index = kRun;
    id.run_rel_path = "SCN-TWIN/s20261111-r00003";
    id.policy_name = "EDF";
    id.log_level = "L3";
    id.exploratory_reasons = {"ORACLE"};
    const RunStatic rs = replay::run_static_without_models(id, c.root, s.root);  // the same function replay calls (13.2.15)
    for (const sim::core::FileId f : {fid::kDetections, fid::kUpdates, fid::kSummary, fid::kQuant, fid::kEvalEvents,
                                      fid::kGridErr}) {
      folder_.touch(f);
    }
    event(rec::Event::RUN_START, rec::EventRow(rec::Event::RUN_START, 0).tag(kScenario));
    core_.on_run_start(rs);
    Time t = 0;
    for (;; t += cfg_.t_d_us) {
      if (t >= cfg_.t_end_us) {
        if (!core_.before_instant(cfg_.t_end_us)) scenario_end();
        break;
      }
      if (core_.before_instant(t)) break;
      if (process_instant(t)) break;
      core_.after_instant(t, t + cfg_.t_d_us);
    }
    core_.on_run_ending(RunStatus::OK);
    run_end_rows();
    FinishSpec spec;
    spec.scenario_id = std::string(kScenario);
    spec.master_seed = kSeed;
    spec.run_index = kRun;
    spec.config_toml = twin_config_toml(cfg_);
    spec.scenario_toml = twin_scenario_toml();
    folder_.finish(spec);
    RunOutcome out;
    out.result.status = RunStatus::OK;
    out.result.run_id = id.run_rel_path;
    out.result.result_hash = sim::hash::sha256(id.run_rel_path);
    out.perf = core_.perf();
    return out;
  }

  void fill(Snapshot& s, Boundary b, Time t_cur) override {
    // The END snapshot shows the state after the SCENARIO_END handler, i.e. at T_end.
    const Time t_ref = b == Boundary::STEP ? t_cur : b == Boundary::END ? cfg_.t_end_us : core_.t_last();
    const Time t0 = std::max<Time>(t_ref, 0);
    s.unstarted.clear();
    for (const Job& j : jobs_) {
      JobRow u = j.row;
      u.state = u.release_us <= t0 ? JobStateCode::RELEASED : JobStateCode::PENDING;
      s.unstarted.push_back(u);
    }
    std::sort(s.unstarted.begin(), s.unstarted.end(), [](const JobRow& a, const JobRow& c) { return a.id < c.id; });
    s.tracks.clear();
    s.eval_tracks.clear();
    s.ended.clear();
    for (const Track& k : tracks_) {
      if (!k.alive) {
        if (k.ended >= 0 && t_ref - k.ended <= cfg_.gui.track_ended_fade_us) {
          s.ended.push_back(EndedTrackRow{k.id, k.ended, strings_.intern("TRACK_DELETE"), strings_.intern(k.end_reason)});
        }
        continue;
      }
      TrackRow r;
      r.id = k.id;
      r.status = k.status;
      r.init_phase = k.status == TrackStatus::INIT ? k.phase : InitPhase::NONE;
      r.t_created_us = k.created;
      r.t_confirmed_us = k.confirmed;
      r.p_exist = k.p_exist;
      r.consecutive_misses = k.misses;
      r.n_looks = k.n_looks;
      r.n_hits = k.n_hits;
      r.t_last_look_us = k.last_look;
      r.t_last_update_us = k.last_update;
      r.x_upd = k.x;
      r.p_upd = k.p;
      r.mu = {kNaN, kNaN, kNaN};
      r.k_decl = 2;
      for (const JobRow& u : s.unstarted) {
        if (u.track != k.id) continue;
        r.has_pending = true;
        r.pending = PendingRow{u.release_us, u.deadline_us, u.k};
        break;
      }
      std::memcpy(r.cls.name, "aircraft", 9);
      s.tracks.push_back(r);
      s.eval_tracks.push_back(EvalTrackRow{k.id, targets_[k.target].id, false, kNoTimeUs, false});
    }
    s.truth.clear();
    for (const Target& g : targets_) {
      if (!g.alive || !g.has_row) continue;
      TruthRow r;
      r.cells = g.last;
      r.t_in_us = g.spawn + 500'000;
      r.state = t_ref >= r.t_in_us ? TargetEvalState::OPEN : TargetEvalState::PRE;
      s.truth.push_back(r);
    }
    BeamSnapshot& beam = s.beam;
    beam = BeamSnapshot{};
    if (running_) {
      beam.state = BeamStateCode::LOOK;
      beam.busy_until_us = running_->end;
      beam.has_running = true;
      beam.running.job = running_->job.row;
      beam.running.first_dwell_us = running_->job.row.start_us;
      beam.running.threshold_lin = 13.5;
      beam.running.dwells = running_->dwells;
    } else if (stop_ && stop_->first <= t_ref && t_ref < stop_->second) {
      beam.state = BeamStateCode::OVERHEAD;
      beam.busy_until_us = stop_->second;
    } else if (block_ && block_->first <= t_ref && t_ref < block_->second) {
      beam.state = BeamStateCode::RESERVED;
      beam.busy_until_us = block_->second;
    } else {
      beam.state = BeamStateCode::FREE;
      beam.busy_until_us = t0;
    }
    s.counters = Counters{};
    s.counters.deadline_misses = deadline_misses_;
    s.occ_open.clear();
    for (std::size_t q = 0; q < kRingCount; ++q) {
      taps_[q].copy_increment(ch_.ack[q].load(std::memory_order_acquire), s.rings[q]);
      s.ring_head[q] = taps_[q].head();
    }
    if (!strings_.copy_increment(ch_.ack_str.load(std::memory_order_acquire), s.strings)) {
      throw std::length_error("string entry larger than the slot string area");  // observer failure (13.3b.4)
    }
  }

 private:
  static ObserverConfig observer(const TwinConfig& cfg, const EngineChannels& ch) {
    ObserverConfig o = cfg.observer;
    o.max_lag_us = cfg.gui.pacing_max_lag_us;
    o.snapshot_period_us = cfg.gui.snapshot_period_us;
    o.start_paused = false;
    o.timer_res_us = ch.timer_res_us;
    return o;
  }

  // ---- rows: the file and the GUI tap (13.1.4 encoding) -------------------------------------------------------
  Cell encode(const CoreCell& c, rec::ColType t) {
    if (std::holds_alternative<std::monostate>(c)) return t == rec::ColType::FLOAT64 ? kEmptyFloatCell : kEmptyCell;
    if (const auto* v = std::get_if<std::int64_t>(&c)) return cell_int(*v);
    if (const auto* v = std::get_if<std::uint64_t>(&c)) return cell_uint(*v);
    if (const auto* v = std::get_if<double>(&c)) return cell_float(*v);
    if (const auto* v = std::get_if<bool>(&c)) return cell_bool(*v);
    return cell_string(strings_.intern(std::get<std::string_view>(c)));
  }

  void tap(Ring r, std::span<const CoreCell> cells, const rec::FileSchema& s) {
    Cell* out = taps_[ring_index(r)].append();
    const auto n = static_cast<std::size_t>(kRingColumns[ring_index(r)]);
    for (std::size_t i = 0; i < n; ++i) out[i] = encode(cells[i], s.columns[i].type);
  }

  void emit(sim::core::FileId f, std::span<const CoreCell> cells) {
    folder_.row(f, cells);
    const rec::FileSchema& s = *rec::log_schema(f);
    switch (f) {
      case fid::kLooks: tap(Ring::LOOK, cells, s); break;
      case fid::kDwells:
        if (std::get<std::int64_t>(cells[21]) == 0) tap(Ring::DWELL, cells, s);
        if (std::get<std::int64_t>(cells[20]) >= 1) tap(Ring::DWELL_TRUTH, cells, s);
        break;
      case fid::kTruth: {
        const Time t = std::get<std::int64_t>(cells[1]);
        if ((t / kGridUs) % cfg_.gui.truth_trail_every == 0) tap(Ring::TRUTH, cells, s);
        break;
      }
      default: break;
    }
  }

  void event(rec::Event e, rec::EventRow row) {
    const sim::core::RowView v = row.view();
    std::vector<CoreCell> c(v.cells.begin(), v.cells.end());
    c[0] = std::int64_t{kRun};
    folder_.row(fid::kEvents, c);
    // EVENT ring filter of 13.1.4: min level <= max(L2, GuiParams::console_level); the console level is L2 here.
    if (rec::event_info(e).min_level <= 2) tap(Ring::EVENT, c, *rec::log_schema(fid::kEvents));
  }

  // ---- the world ---------------------------------------------------------------------------------------------
  std::array<double, 3> pos(const Target& g, Time t) const {
    const double dt = static_cast<double>(t - g.spawn) / 1e6;
    return {g.p0[0] + g.v[0] * dt, g.p0[1] + g.v[1] * dt, g.p0[2] + g.v[2] * dt};
  }
  DwellAim aim_at(const Job& j, Time t) const {
    if (j.row.kind == JobKindCode::SEARCH) {
      return DwellAim{t, 75'000.0, -0.7 + 0.03 * static_cast<double>(j.row.search_cell), 0.035};
    }
    const Track& k = tracks_[j.row.track - 1];
    const std::array<double, 3> p = pos(targets_[k.target], t);
    const double r = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    return DwellAim{t, r, std::atan2(p[0], p[1]), std::asin(p[2] / r)};
  }

  // The length of the dwells of a job, by the range of its target at the release.
  Time dwell_length(JobKindCode kind, TrackId track, Time release) const {
    if (!cfg_.dwell_by_range || kind == JobKindCode::SEARCH) return cfg_.t_d_us;
    const std::array<double, 3> p = pos(targets_[tracks_[track - 1].target], release);
    const double r = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
    return (r < 25'000.0 ? 1 : r < 35'000.0 ? 2 : 3) * cfg_.t_d_us;
  }

  JobId request(JobKindCode kind, TrackId track, Time t, Time release, Time deadline, int k) {
    Job j;
    j.row.id = ++last_job_;
    j.row.kind = kind;
    j.row.track = track;
    j.row.state = JobStateCode::PENDING;
    j.row.request_us = t;
    j.row.release_req_us = release;
    j.row.release_us = release;
    j.row.deadline_us = deadline;
    j.row.k = static_cast<std::int8_t>(k);
    j.row.waveform = 8;
    j.dwell = dwell_length(kind, track, release);
    j.row.exec_us = k * j.dwell;
    j.expiry = deadline + 50'000;
    jobs_.push_back(j);
    event(rec::Event::JOB_REQUEST, rec::EventRow(rec::Event::JOB_REQUEST, t)
                                       .job(j.row.id)
                                       .track(track)
                                       .tag(to_token(kind))
                                       .reason("EXPLICIT")
                                       .i1(release)
                                       .i2(deadline)
                                       .f1(static_cast<double>(j.dwell)));
    return j.row.id;
  }

  void request_next(Track& k, Time t) {
    if (k.status == TrackStatus::CONFIRMED) {
      Time r = k.last_release < 0 ? t + 100'000 : k.last_release + cfg_.period_us;
      while (r <= t) r += cfg_.period_us;
      k.last_release = r;
      request(JobKindCode::TRACK, k.id, t, r, r + cfg_.period_us, 2);
    } else {
      const bool acquire = k.phase == InitPhase::ACQUIRE;
      const Time release = t + (acquire ? 400'000 : 100'000);  // a long ACQUIRE phase: more ACQUIRE samples
      request(acquire ? JobKindCode::INIT : JobKindCode::CONFIRM, k.id, t, release, release + 200'000, 1);
    }
  }

  void set_posterior(Track& k, Time t_post) {
    const Target& g = targets_[k.target];
    const std::array<double, 3> p = pos(g, t_post);
    const double off = 10.0 * std::sin(0.7 * static_cast<double>(k.n_looks));
    for (std::size_t i = 0; i < 3; ++i) {
      k.x[i] = p[i] + off;
      k.x[3 + i] = g.v[i] - 0.1 * off;
    }
    k.p.fill(0.0);
    const double shrink = std::pow(0.8, k.n_looks) + 0.1;
    for (std::size_t d = 0; d < 6; ++d) k.p[tri(d, d)] = (d < 3 ? 900.0 : 36.0) * shrink;
    k.p[tri(0, 1)] = 0.25 * k.p[tri(0, 0)];
    k.has_post = true;
    k.last_update = t_post;
  }

  void lifecycle(Time t) {
    for (Target& g : targets_) {
      if (!g.alive && !g.ended && t == g.spawn) {
        g.alive = true;
        event(rec::Event::TRUTH_SPAWN, rec::EventRow(rec::Event::TRUTH_SPAWN, t).target(static_cast<std::uint32_t>(g.id)).tag("AIRCRAFT"));
      }
      if (g.alive && t == g.end && g.end < cfg_.t_end_us) {
        g.alive = false;
        g.ended = true;
        event(rec::Event::TRUTH_END,
              rec::EventRow(rec::Event::TRUTH_END, t).target(static_cast<std::uint32_t>(g.id)).reason("DECLARED_END"));
      }
    }
  }

  void dwell_rows(const Running& r) {
    for (std::size_t i = 0; i < r.dwells.size(); ++i) {
      const DwellAim& d = r.dwells[i];
      SchemaRow row(fid::kDwells);
      row.set("run", std::int64_t{kRun}).set("start_us", d.start_us).set("end_us", d.start_us + r.job.dwell);
      row.set("idx", static_cast<std::int64_t>(i)).set("k", std::int64_t{r.job.row.k}).set("look_start_us", r.job.row.start_us);
      row.set("task_kind", to_token(r.job.row.kind)).set("job_id", r.job.row.id).set("waveform", std::int64_t{8});
      if (r.job.row.track != 0) row.set("track_id", std::int64_t{r.job.row.track});
      row.set("combine", "BLAIR-OR").set("b_hat_rad", d.b_hat_rad).set("e_hat_rad", d.e_hat_rad).set("r_hat_m", d.r_hat_m);
      row.set("gate_half_m", 775.0).set("threshold_lin", 13.5).set("energy_j", 93.6).set("n_bins_gate", std::int64_t{19});
      row.set("n_bins_computed", std::int64_t{19});
      emit(fid::kDwells, row.cells());
    }
  }

  void look_row(const Running& r, const Track* k, bool posterior, bool hit, bool deleted, const Job* next) {
    const JobRow& j = r.job.row;
    SchemaRow row(fid::kLooks);
    row.set("run", std::int64_t{kRun}).set("job_id", j.id).set("task_kind", to_token(j.kind)).set("job_state", "DONE");
    if (j.track != 0) row.set("track_id", std::int64_t{j.track});
    row.set("t_req_us", j.request_us).set("release_req_us", j.release_req_us).set("release_us", j.release_us);
    row.set("deadline_us", j.deadline_us).set("start_us", j.start_us).set("end_us", r.end).set("t_term_us", r.end);
    row.set("lateness_us", r.end - j.deadline_us).set("start_delay_us", j.start_us - j.release_us);
    row.set("rel_deadline_us", j.deadline_us - j.release_us).set("k", std::int64_t{j.k}).set("combine", "BLAIR-OR");
    for (int i = 0; i < j.k; ++i) row.set("wf" + std::to_string(i), std::int64_t{8});
    const DwellAim& a = r.dwells.front();
    row.set("aim_t_us", a.start_us).set("aim_r_m", a.r_hat_m).set("aim_b_rad", a.b_hat_rad).set("aim_e_rad", a.e_hat_rad);
    row.set("threshold_lin", 13.5);
    if (next != nullptr) {
      row.set("next_release_us", next->row.release_us).set("next_deadline_us", next->row.deadline_us);
      row.set("next_k", std::int64_t{next->row.k}).set("next_waveform", std::int64_t{8});
    }
    if (k != nullptr) {
      row.set("look_no", std::int64_t{k->n_looks}).set("detected", hit).set("n_det_assigned", std::int64_t{hit ? 1 : 0});
      if (posterior) {
        row.set("t_post_us", k->last_update);
        const char* xs[] = {"x_e_m", "x_n_m", "x_u_m", "v_e_mps", "v_n_mps", "v_u_mps"};
        for (std::size_t i = 0; i < 6; ++i) row.set(xs[i], k->x[i]);
        std::size_t n = 0;
        for (std::size_t r0 = 0; r0 < 6; ++r0) {
          for (std::size_t c0 = r0; c0 < 6; ++c0) row.set("cov_" + std::to_string(r0) + std::to_string(c0), k->p[n++]);
        }
      }
      row.set("p_exist", k->p_exist).set("cons_miss", std::int64_t{k->misses}).set("n_opp_updates", std::int64_t{0});
      if (k->status == TrackStatus::CONFIRMED) row.set("pd_hat_used", 0.9);
      row.set("deleted", deleted);
      if (deleted) row.set("delete_reason", "EXISTENCE");
      row.set("truth_target_id", targets_[k->target].id);
    }
    row.set("dwell_us", r.job.dwell);
    emit(fid::kLooks, row.cells());
  }

  void job_end_row(const Job& j, std::string_view state, std::string_view cause, Time t_term) {
    SchemaRow row(fid::kLooks);
    row.set("run", std::int64_t{kRun}).set("job_id", j.row.id).set("task_kind", to_token(j.row.kind)).set("job_state", state);
    if (j.row.track != 0) row.set("track_id", std::int64_t{j.row.track});
    row.set("end_cause", cause).set("t_req_us", j.row.request_us).set("release_req_us", j.row.release_req_us);
    row.set("release_us", j.row.release_us).set("deadline_us", j.row.deadline_us).set("t_term_us", t_term);
    row.set("rel_deadline_us", j.row.deadline_us - j.row.release_us).set("k", std::int64_t{j.row.k}).set("combine", "BLAIR-OR");
    row.set("dwell_us", j.dwell);
    emit(fid::kLooks, row.cells());
  }

  std::optional<FinishedLook> look_end(Time t) {
    if (!running_ || running_->end != t) return std::nullopt;
    const Running r = *running_;
    running_.reset();
    dwell_rows(r);
    const JobRow& j = r.job.row;
    if (j.kind == JobKindCode::SEARCH) {
      look_row(r, nullptr, false, false, false, nullptr);
      return FinishedLook{j.kind, 0};
    }
    Track& k = tracks_[j.track - 1];
    const bool hit = targets_[k.target].alive;
    ++k.n_looks;
    k.last_look = j.start_us;
    bool posterior = false;
    if (hit) {
      ++k.n_hits;
      k.misses = 0;
      k.p_exist = std::min(0.999, k.p_exist + 0.5 * (1.0 - k.p_exist));
      if (k.phase == InitPhase::ACQUIRE && k.status == TrackStatus::INIT) {
        ++k.init_looks;
        if (k.init_looks >= 2) {  // filter initialisation: posterior columns from now on, CONFIRMING
          set_posterior(k, t - 500);
          posterior = true;
          k.phase = InitPhase::CONFIRMING;
        } else {
          const std::array<double, 3> p = pos(targets_[k.target], t);  // least-squares fix only: no posterior columns
          for (std::size_t i = 0; i < 3; ++i) k.x[i] = p[i] + 50.0;
        }
      } else {
        set_posterior(k, t - 500);
        posterior = true;
        if (k.status == TrackStatus::INIT && ++k.confirm_looks >= 2) {
          k.status = TrackStatus::CONFIRMED;
          k.phase = InitPhase::NONE;
          k.confirmed = t;
          event(rec::Event::TRACK_CONFIRM, rec::EventRow(rec::Event::TRACK_CONFIRM, t).track(k.id).tag("M-OF-N"));
        }
      }
    } else {
      ++k.misses;
      k.max_miss = std::max(k.max_miss, k.misses);
      k.p_exist *= 0.6;
    }
    if (t > j.deadline_us) {
      ++deadline_misses_;
      event(rec::Event::DEADLINE_MISS, rec::EventRow(rec::Event::DEADLINE_MISS, t)
                                           .job(j.id)
                                           .track(k.id)
                                           .i1(t - j.deadline_us)
                                           .i2(j.deadline_us));
    }
    const bool deleted = k.misses >= 3;
    const Job* next = nullptr;
    if (deleted) {
      k.alive = false;
      k.ended = t;
      k.end_reason = "EXISTENCE";
      event(rec::Event::TRACK_DELETE, rec::EventRow(rec::Event::TRACK_DELETE, t).track(k.id).reason("EXISTENCE").i1(k.misses));
    } else {
      request_next(k, t);
      next = &jobs_.back();
    }
    look_row(r, &k, posterior, hit, deleted, next);
    return FinishedLook{j.kind, k.id};
  }

  void create_tracks(Time t) {
    for (std::size_t i = 0; i < targets_.size(); ++i) {
      if (!targets_[i].alive || t != targets_[i].spawn + 400'000) continue;
      Track k;
      k.id = static_cast<TrackId>(tracks_.size() + 1);
      k.target = i;
      k.created = t;
      const std::array<double, 3> p = pos(targets_[i], t);
      for (std::size_t d = 0; d < 3; ++d) k.x[d] = p[d] + 50.0;
      tracks_.push_back(k);
      event(rec::Event::TRACK_INIT, rec::EventRow(rec::Event::TRACK_INIT, t).track(k.id).reason("CUE"));
      request(JobKindCode::INIT, k.id, t, t, t + 200'000, 1);
    }
  }

  void expire(Time t) {
    for (std::size_t i = 0; i < jobs_.size();) {
      if (jobs_[i].expiry != t) {
        ++i;
        continue;
      }
      const Job j = jobs_[i];
      jobs_.erase(jobs_.begin() + static_cast<std::ptrdiff_t>(i));
      job_end_row(j, "DISCARDED", "EXPIRY", t);
      event(rec::Event::JOB_DISCARD, rec::EventRow(rec::Event::JOB_DISCARD, t).job(j.row.id).track(j.row.track).reason("EXPIRY"));
      if (j.row.track != 0) {
        Track& k = tracks_[j.row.track - 1];
        ++k.n_discarded;
        if (k.alive) request_next(k, t);
      }
    }
  }

  void stops(Time t) {
    if (!stop_ && t >= 5'000'000 && !running_) {
      stop_ = std::pair<Time, Time>{t, t + 700'000};
      event(rec::Event::STOP_START, rec::EventRow(rec::Event::STOP_START, t).reason("DECISION").i1(stop_->second));
    }
    if (stop_ && t == stop_->second) event(rec::Event::STOP_END, rec::EventRow(rec::Event::STOP_END, t).reason("DECISION"));
    if (!block_ && t >= 12'000'000 && !running_) {
      block_ = std::pair<Time, Time>{t, t + 300'000};
      event(rec::Event::BLOCK_START, rec::EventRow(rec::Event::BLOCK_START, t).i1(1).i2(block_->second));
    }
    if (block_ && t == block_->second) event(rec::Event::BLOCK_END, rec::EventRow(rec::Event::BLOCK_END, t).i1(1));
  }

  bool dispatch(Time t) {
    if (running_) return false;
    if ((stop_ && stop_->first <= t && t < stop_->second) || (block_ && block_->first <= t && t < block_->second)) return false;
    std::size_t best = jobs_.size();
    for (std::size_t i = 0; i < jobs_.size(); ++i) {
      const JobRow& j = jobs_[i].row;
      if (j.release_us > t || t + j.exec_us >= cfg_.t_end_us) continue;  // no look ends at T_end
      if (best == jobs_.size() || j.deadline_us < jobs_[best].row.deadline_us ||
          (j.deadline_us == jobs_[best].row.deadline_us && j.id < jobs_[best].row.id)) {
        best = i;
      }
    }
    Job job;
    if (best < jobs_.size()) {
      job = jobs_[best];
      jobs_.erase(jobs_.begin() + static_cast<std::ptrdiff_t>(best));
    } else {
      if (t % 20'000 != 0 || t + cfg_.t_d_us >= cfg_.t_end_us) return false;
      request(JobKindCode::SEARCH, 0, t, t, t + 1'000'000, 1);
      job = jobs_.back();
      jobs_.pop_back();
      job.row.search_cell = static_cast<std::int32_t>(search_cell_++ % 46);
    }
    job.row.state = JobStateCode::RUNNING;
    job.row.start_us = t;
    job.row.end_us = t + job.row.exec_us;
    Running r;
    r.job = job;
    r.end = job.row.end_us;
    r.dwells.push_back(aim_at(job, t));
    running_ = r;
    return true;
  }

  void dwell_starts(Time t) {
    if (!running_ || t <= running_->job.row.start_us || t >= running_->end) return;
    if ((t - running_->job.row.start_us) % running_->job.dwell == 0)
      running_->dwells.push_back(aim_at(running_->job, t));
  }

  void grid(Time t) {
    if (t % kGridUs != 0) return;
    for (Target& g : targets_) {
      if (!g.alive) continue;
      const std::array<double, 3> p = pos(g, t);
      const double r = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
      SchemaRow row(fid::kTruth);
      row.set("run", std::int64_t{kRun}).set("t_us", t).set("target_id", g.id);
      row.set("p_e_m", p[0]).set("p_n_m", p[1]).set("p_u_m", p[2]);
      row.set("v_e_mps", g.v[0]).set("v_n_mps", g.v[1]).set("v_u_mps", g.v[2]);
      row.set("range_m", r).set("b_rad", std::atan2(p[0], p[1])).set("e_rad", std::asin(p[2] / r));
      row.set("in_cov", true).set("rcs_mean_m2", 1.0);
      const rec::FileSchema& s = row.schema();
      for (std::size_t i = 0; i < g.last.size(); ++i) g.last[i] = encode(row.cells()[i], s.columns[i].type);
      g.has_row = true;
      emit(fid::kTruth, row.cells());
    }
  }

  bool process_instant(Time t) {
    lifecycle(t);
    const std::optional<FinishedLook> ended = look_end(t);
    create_tracks(t);
    expire(t);
    stops(t);
    dwell_starts(t);
    if (core_.at_step(true, t, 1, ended ? &*ended : nullptr)) return true;
    if (dispatch(t) && core_.at_step(false, t, 2, nullptr)) return true;
    grid(t);
    return false;
  }

  void scenario_end() {
    const Time t = cfg_.t_end_us;
    const auto live_targets = std::count_if(targets_.begin(), targets_.end(), [](const Target& g) { return g.alive; });
    const auto live_tracks = std::count_if(tracks_.begin(), tracks_.end(), [](const Track& k) { return k.alive; });
    event(rec::Event::SCENARIO_END, rec::EventRow(rec::Event::SCENARIO_END, t).i1(live_targets).i2(live_tracks));
    for (Track& k : tracks_) {
      if (!k.alive) continue;
      k.alive = false;
      k.ended = t;
      k.end_reason = "SCENARIO_END";
      event(rec::Event::TRACK_DELETE, rec::EventRow(rec::Event::TRACK_DELETE, t).track(k.id).reason("SCENARIO_END").i1(k.misses));
    }
    std::sort(jobs_.begin(), jobs_.end(), [](const Job& a, const Job& b) { return a.row.id < b.row.id; });
    for (const Job& j : jobs_) {  // left in the host job table with their state (CH12 12.5.1)
      event(rec::Event::JOB_UNSERVED, rec::EventRow(rec::Event::JOB_UNSERVED, t).job(j.row.id).track(j.row.track));
      job_end_row(j, j.row.release_us <= t ? "RELEASED" : "PENDING", "SCENARIO_END", t);
    }
  }

  void run_end_rows() {
    for (const Track& k : tracks_) {
      SchemaRow r(fid::kTracks);
      r.set("run", std::int64_t{kRun}).set("track_id", std::int64_t{k.id}).set("init_cause", "CUE").set("t_create_us", k.created);
      if (k.confirmed >= 0) r.set("t_confirm_us", k.confirmed);
      r.set("t_end_us", k.ended).set("end_reason", k.end_reason).set("end_status", k.status == TrackStatus::CONFIRMED ? "CONFIRMED" : "INIT");
      r.set("n_looks", std::int64_t{k.n_looks}).set("n_hits", std::int64_t{k.n_hits}).set("n_misses", std::int64_t{k.n_looks - k.n_hits});
      r.set("n_discarded", std::int64_t{k.n_discarded}).set("max_cons_miss", std::int64_t{k.max_miss});
      r.set("p_exist_end", k.p_exist).set("bind_target_id", targets_[k.target].id);
      r.set("track_role", k.status == TrackStatus::CONFIRMED ? "PRIMARY" : "UNCONFIRMED").set("class_id", "aircraft");
      emit(fid::kTracks, r.cells());
    }
    for (const Target& g : targets_) {
      SchemaRow r(fid::kTargets);
      r.set("run", std::int64_t{kRun}).set("target_id", g.id).set("class", "AIRCRAFT").set("class_id", "aircraft");
      r.set("weight", 1.0).set("decl_waveform", std::int64_t{8}).set("rcs_mean_m2", 1.0).set("t_spawn_us", g.spawn);
      r.set("t_end_us", g.end).set("end_reason", g.end < cfg_.t_end_us ? "DECLARED_END" : "SCENARIO_END");
      r.set("t_in_us", g.spawn + 500'000).set("state", "CENSORED").set("cause", "NONE");
      emit(fid::kTargets, r.cells());
    }
    event(rec::Event::RUN_END, rec::EventRow(rec::Event::RUN_END, cfg_.t_end_us).reason("OK"));
  }

  EngineChannels& ch_;
  TwinConfig cfg_;
  ObserverConfig obs_;
  ObserverCore core_;
  FolderWriter folder_;
  std::vector<TapRing> taps_;
  TapStrings strings_;
  std::vector<Target> targets_;
  std::vector<Track> tracks_;     // TrackId = index + 1
  std::vector<Job> jobs_;         // unstarted
  std::optional<Running> running_;
  std::optional<std::pair<Time, Time>> stop_, block_;
  JobId last_job_ = 0;
  std::int64_t search_cell_ = 0;
  std::int64_t deadline_misses_ = 0;
};

}  // namespace

std::string twin_config_toml(const TwinConfig& cfg) {
  std::string s;
  s += "[gui]\ntruth_trail_every = " + std::to_string(cfg.gui.truth_trail_every) + "\n";
  s += "\n[gui.ppi]\nwedge_count = " + std::to_string(cfg.gui.ppi_wedge_count) + "\n";
  s += "\n[gui.track]\nended_fade_us = " + std::to_string(cfg.gui.track_ended_fade_us) + "\n";
  s += "\n[models]\nALG-EDF-v1 = \"STATIC\"\n";
  if (cfg.dwell_by_range) s += "MDL-RAD-DWELL-v1 = \"BY-RANGE\"\n";
  s += "MDL-RRM-SEARCH-v1 = \"SCHEDULED\"\n";
  s += "\n[policy]\nplugins = [\"ALG-EDF-v1\"]\n";
  s += "\n[radar]\nbeam_switch_us = 0\n";
  if (cfg.dwell_by_range) {
    s += "dwell_max_us = " + std::to_string(3 * cfg.t_d_us) + "\ndwell_step_us = " + std::to_string(cfg.t_d_us) + "\n";
  }
  s += "dwell_time_us = " + std::to_string(cfg.t_d_us) + "\n";
  s += "\n[run]\nend_us = " + std::to_string(cfg.t_end_us) + "\nindex = 3\nmaster_seed = 20261111\n";
  s += "\n[track_class.aircraft]\ndwells = 2\nweight = 1.0\n";
  s += "\n[tracker.assoc]\nopportunistic = \"OFF\"\n";
  return s;
}

std::string twin_scenario_toml() {
  std::string s;
  for (int i = 0; i < 5; ++i) {
    s += "[[target]]\nid = " + std::to_string(i + 1) + "\nname = \"t" + std::to_string(i + 1) + "\"\nspawn_us = " +
         std::to_string(200'000 + i * 700'000) + "\ntrack_class = \"aircraft\"\n\n";
  }
  return s;
}

RunOutcome run_twin(EngineChannels& ch, const TwinConfig& cfg) {
  auto twin = std::make_unique<Twin>(ch, cfg);
  return twin->run();
}

}  // namespace replay_test
