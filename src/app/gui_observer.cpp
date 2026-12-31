// SPDX-License-Identifier: MIT
// src/app/gui_observer.cpp -- see gui_observer.hpp. CH13 13.1.3, Algorithm 13.5, 13.3b.4.
#include "app/gui_observer.hpp"

#include <limits>
#include <stdexcept>
#include <string_view>

#include "core/event_queue.hpp"
#include "core/records/codes.hpp"
#include "eval/evaluator_api.hpp"
#include "gui/editor/gui_params_read.hpp"

namespace sim::app {

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr std::string_view kDeadlineMiss = "DEADLINE_MISS";

gui::ObserverConfig observer_config(const GuiObserverConfig& c, const gui::GuiParams& p, std::int64_t timer_res_us) {
  gui::ObserverConfig o;
  o.speed_pm = c.speed_pm;
  o.max_lag_us = p.pacing_max_lag_us;           // L_max
  o.snapshot_period_us = p.snapshot_period_us;  // P_snap
  o.start_paused = p.pacing_start_paused;
  o.compute_checksum = c.compute_checksum;
  o.timer_res_us = timer_res_us;                // what the engine thread achieved
  return o;
}

gui::JobRow job_row(const plugin::JobView& j) {
  gui::JobRow r;
  r.id = j.id;
  r.kind = j.kind;
  r.track = j.track;
  r.state = j.state;
  r.release_mode = static_cast<std::uint8_t>(j.mode);
  r.request_us = j.request_us;
  r.release_req_us = j.release_req_us;
  r.release_us = j.release_us;
  r.deadline_us = j.deadline_us;
  r.expiry_us = j.expiry_us;
  r.latest_start_us = j.latest_start_us;
  r.period_us = j.period_us;
  r.fixed_start_us = j.fixed_start_us;
  r.start_us = j.start_us;
  r.end_us = j.end_us;
  r.k = j.k;
  r.waveform = j.waveform;
  r.exec_us = j.exec_us;
  r.clamped = j.clamped;
  r.weight = j.weight;
  r.search_cell = j.search_cell;
  return r;
}

gui::TrackRow track_row(const TrackView& v, std::uint8_t phase) {
  gui::TrackRow r;
  r.id = v.id;
  r.status = v.status;
  // EngineReadView::init_phase gives 0 ACQUIRE, 1 CONFIRMING (control::InitPhase); the display form adds NONE.
  r.init_phase = v.status != TrackStatus::INIT ? gui::InitPhase::NONE
                 : phase == 0                  ? gui::InitPhase::ACQUIRE
                                               : gui::InitPhase::CONFIRMING;
  r.t_created_us = v.t_created_us;
  r.t_confirmed_us = v.t_confirmed_us;
  r.p_exist = v.p_exist;
  r.consecutive_misses = v.consecutive_misses;
  r.n_looks = v.n_looks;
  r.n_hits = v.n_hits;
  r.n_opp = v.n_opp;
  r.t_last_look_us = v.t_last_look_us;
  r.t_last_update_us = v.t_last_update_us;
  for (std::size_t i = 0; i < 6; ++i) r.x_upd[i] = v.x_upd.v[i];
  std::size_t k = 0;
  for (std::size_t a = 0; a < 6; ++a) {     // upper triangle of the 6 x 6 covariance, row by row (13.3b.4)
    for (std::size_t b = a; b < 6; ++b) r.p_upd[k++] = v.p_upd.m[a][b];
  }
  for (std::size_t j = 0; j < 3; ++j) r.mu[j] = v.mu[j];
  r.nis_last = v.nis_last;
  r.nis_dim = v.nis_dim;
  r.k_decl = v.k_decl;
  r.has_pending = v.pending.has_value();
  r.pending = v.pending ? gui::PendingRow{v.pending->release_us, v.pending->deadline_us, v.pending->k} : gui::PendingRow{};
  r.cls = v.cls.id;
  return r;
}

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// The run constants

gui::GuiParams gui_params_of_table(const serial::TomlValue& gui_table) {
  // The editor reads from the root of the tree. RunStatic carries only the display table.
  serial::TomlValue root;
  if (gui_table.is_table()) root.set("gui", gui_table);
  return gui::editor::gui_params_of(root);
}

gui::RunStatic gui_run_static(const RunStatic& rs) {
  gui::RunStatic g;
  g.scenario_id = rs.scenario_id;
  g.master_seed = rs.master_seed;
  g.run_index = rs.run_index;
  g.run_rel_path = rs.run_rel_path;
  g.policy_name = rs.policy_name;
  g.log_level = rs.log_level;
  g.exploratory_reasons = rs.exploratory_reasons;
  g.t_end_us = rs.t_end_us;
  g.t_d_us = rs.t_d_us;
  g.k_max = rs.k_max;
  g.t_min_us = rs.t_min_us;
  g.t_sw_us = rs.t_sw_us;
  g.radar.tau_e_us = rs.radar.tau_e_us;
  g.radar.r_min_m = rs.radar.r_min_m;
  g.radar.r_max_m = rs.radar.r_max_m;
  g.radar.r_max_long_m = rs.radar.r_max_long_m;
  g.radar.eta = rs.radar.eta;
  g.radar.b_max_rad = rs.radar.b_max_rad;
  g.radar.e_max_rad = rs.radar.e_max_rad;
  g.radar.e_b_rad = rs.radar.e_b_rad;
  g.radar.alpha_f_rad = rs.radar.alpha_f_rad;
  g.radar.gate_half_m = rs.radar.gate_half_m;
  g.radar.bw_x = rs.radar.bw_x;
  g.radar.bw_one_way_b = rs.radar.bw_one_way_b;
  g.radar.bw_two_way_b = rs.radar.bw_two_way_b;
  g.radar.bw_one_way_e = rs.radar.bw_one_way_e;
  g.radar.bw_two_way_e = rs.radar.bw_two_way_e;
  g.site = gui::SiteStatic{rs.site.lat_rad, rs.site.lon_rad, rs.site.h_m};
  g.search.variant = rs.search.variant;
  g.search.rho_s = rs.search.rho_s;
  for (const ClassStatic& c : rs.classes) g.classes.push_back(gui::ClassStatic{c.name, c.weight, c.k_decl});
  g.tau_del = rs.tau_del;
  for (const TargetStatic& t : rs.targets) {
    g.targets.push_back(gui::TargetStatic{t.target_id, t.cls, t.label, t.t_spawn_us, t.t_end_us});
  }
  g.target_range_max_m = rs.target_range_max_m;
  for (const PluginStatic& p : rs.plugins) {
    g.plugins.push_back(gui::PluginStatic{p.alg_id, p.variant, p.short_name, p.layers, p.counter_names});
  }
  for (const ModelStatic& m : rs.models) g.models.push_back(gui::ModelStatic{m.id, m.variant});
  g.rt_quantiles = rs.rt_quantiles;
  g.maneuver_thr_mps2 = rs.maneuver_thr_mps2;
  g.gui = gui_params_of_table(rs.gui);
  return g;
}

// ---------------------------------------------------------------------------------------------------------------------
// IRunObserver

GuiObserver::GuiObserver(gui::EngineChannels& ch, GuiObserverConfig cfg) : ch_(ch), cfg_(cfg) {}

gui::ObserverCore& GuiObserver::core_or_default() {
  // Normally made in on_run_start. A run that never reached it (REJECTED, or on_run_start failed) still answers
  // perf() and, after a failure, the call points, with the 13.6.1 defaults.
  if (!core_) {
    gui::ISnapshotContent& content = *this;
    core_.emplace(ch_, content, observer_config(cfg_, gui::GuiParams{}, ch_.timer_res_us));
  }
  return *core_;
}

bool GuiObserver::failed() const noexcept {
  return tap_.failed() || (core_ && core_->failed()) || ch_.display_failed.load(std::memory_order_acquire);
}

void GuiObserver::fail() noexcept {
  tap_.stop();
  ch_.display_failed.store(true, std::memory_order_release);
}

void GuiObserver::after_call() noexcept {
  // 13.1.3: an observer that failed by itself stops publishing and tap copying; commands and pacing go on.
  if (tap_.failed() || (core_ && core_->failed())) fail();
}

void GuiObserver::on_run_start(const RunStatic& rs) {
  try {
    const gui::RunStatic g = gui_run_static(rs);
    tap_.configure(g.gui, g.t_end_us, g.t_sw_us);
    gui::ISnapshotContent& content = *this;
    auto pacing = observer_config(cfg_, g.gui, ch_.timer_res_us);
    pacing.start_paused = ch_.start_paused.value_or(pacing.start_paused);
    core_.emplace(ch_, content, pacing);
    view_ = nullptr;   // the START snapshot: header, RunStatic and empty tables (no view exists yet)
    core_->on_run_start(g);
  } catch (...) {
    fail();
  }
  after_call();
}

Control GuiObserver::before_instant(Time t_next, const EngineReadView& view) {
  Control r = Control::CONTINUE;
  try {
    view_ = &view;   // pause and pacing-wait publications read this view
    r = core_or_default().before_instant(t_next) ? Control::STOP_USER : Control::CONTINUE;
  } catch (...) {
    fail();
  }
  view_ = nullptr;
  after_call();
  return r;
}

Control GuiObserver::at_step(StepKind kind, Time t, std::int64_t step_in_instant, const EngineReadView& view) {
  Control r = Control::CONTINUE;
  try {
    view_ = &view;
    gui::FinishedLook look;
    const gui::FinishedLook* look_end = nullptr;
    if (kind == StepKind::QUEUE_ITEM &&
        view.last_queue_item_kind() == static_cast<std::uint16_t>(core::EventKind::LOOK_END)) {
      if (const std::optional<core::FinishedLook> f = view.last_finished_look()) {
        look = gui::FinishedLook{f->kind, f->track};
        look_end = &look;
      }
    }
    r = core_or_default().at_step(kind == StepKind::QUEUE_ITEM, t, step_in_instant, look_end) ? Control::STOP_USER
                                                                                               : Control::CONTINUE;
  } catch (...) {
    fail();
  }
  view_ = nullptr;
  after_call();
  return r;
}

void GuiObserver::after_instant(Time t, Time t_next_or_minus1, const EngineReadView& view) {
  try {
    view_ = &view;
    core_or_default().after_instant(t, t_next_or_minus1);
  } catch (...) {
    fail();
  }
  view_ = nullptr;
  after_call();
}

void GuiObserver::on_run_ending(log::RunStatus status, const EngineReadView& view) {
  try {
    end_status_ = status;
    view_ = &view;
    core_or_default().on_run_ending(status);   // END snapshot, run_state FINALIZING; the tap closes every bin
  } catch (...) {
    fail();
  }
  view_ = nullptr;
  after_call();
}

std::vector<std::pair<std::string, double>> GuiObserver::perf() {
  try {
    perf_ = core_or_default().perf();
  } catch (...) {
    perf_.clear();   // run_one is in FINAL: an empty list is written, the run's status is not touched
  }
  return perf_;
}

// ---------------------------------------------------------------------------------------------------------------------
// ISnapshotContent (13.3b.4)

void GuiObserver::fill(gui::Snapshot& s, gui::Boundary b, Time t_cur) {
  if (tap_.stopped()) throw std::runtime_error("GUI tap stopped");   // ObserverCore: display_failed, no publication
  const gui::ObserverCore& core = *core_;
  const Time t_last = core.t_last();
  const Time t_ref = b == gui::Boundary::STEP ? t_cur : t_last;
  const gui::RunStatic* rs = ch_.run_static.get();

  s.unstarted.clear();
  s.tracks.clear();
  s.eval_tracks.clear();
  s.beam.has_running = false;
  s.beam.running.dwells.clear();
  s.counters.counts.clear();
  s.counters.deadline_misses = 0;
  s.counters.plugin_counters.clear();
  std::optional<OccRunningLook> running;
  if (view_ != nullptr && rs != nullptr) {
    fill_beam(s, *rs, *view_);
    fill_tracks(s, *view_);
    fill_counters(s, *rs, *view_);
    if (const std::optional<plugin::JobView> j = view_->timeline().running()) {
      running = OccRunningLook{occ_kind_of(j->kind), j->start_us};
    }
  } else {   // START: no instant has been processed and no view exists
    s.beam = gui::BeamSnapshot{};
  }
  fill_truth(s, view_);
  tap_.ended_rows(t_ref, s.ended);
  tap_.warning_rows(s.counters.warnings);
  tap_.publish_bins(b, t_last, running, end_status_ == log::RunStatus::ABORT_USER, s.occ_open);
  tap_.copy_increments(s, ch_.ack, ch_.ack_str);   // last: the strings interned above go with this publication
}

void GuiObserver::fill_beam(gui::Snapshot& s, const gui::RunStatic& rs, const EngineReadView& v) const {
  const plugin::TimelineView& tl = v.timeline();
  gui::BeamSnapshot& beam = s.beam;
  beam.state = tl.beam_state();
  beam.busy_until_us = tl.busy_until_us();
  beam.pending_overhead_us = tl.pending_overhead_us();
  beam.next_block_start_us = tl.next_block_start_us();
  const plugin::OccupancyUs o = tl.occupancy();
  beam.occupancy = gui::Occupancy{o.track_us, o.init_us, o.confirm_us, o.search_us, o.sw_us, o.stop_decision_us,
                                  o.reserved_us, o.idle_us};
  beam.u_nom = tl.nominal_utilization();
  // running and unstarted[] come from the host jobs (real TrackId), not from TimelineView (13.3b.4).
  for (const plugin::JobView& j : v.host_jobs()) {
    if (j.state == plugin::JobState::RUNNING) {
      beam.has_running = true;
      gui::RunningLook& r = beam.running;
      r.job = job_row(j);
      r.first_dwell_us = j.start_us == plugin::kNoTime ? gui::kNoTimeUs : j.start_us + rs.t_sw_us;
      // radar.threshold_lin(job.k), the eta_k table of RunStatic (13.3b.4 "Radar" row).
      const std::size_t k = static_cast<std::size_t>(j.k);
      r.threshold_lin = k >= 1 && k <= rs.radar.eta.size() ? rs.radar.eta[k - 1] : kNaN;
    } else if (j.state == plugin::JobState::PENDING || j.state == plugin::JobState::RELEASED) {
      s.unstarted.push_back(job_row(j));
    }
  }
  if (beam.has_running) {
    for (const core::RunningDwell& d : v.running_dwells()) {
      beam.running.dwells.push_back(gui::DwellAim{d.start_us, d.r_hat_m, d.b_hat_rad, d.e_hat_rad});
    }
  }
}

void GuiObserver::fill_tracks(gui::Snapshot& s, const EngineReadView& v) const {
  const eval::IEvalReadView* ev = v.eval();
  for (const TrackId id : v.tracks()) {
    const TrackView* tv = v.track(id);   // one copy per track and publication (the view rebuilds it)
    if (tv == nullptr) continue;
    s.tracks.push_back(track_row(*tv, v.init_phase(id)));
    if (ev != nullptr) {
      const eval::TrackEval e = ev->track_eval(id);
      const std::int64_t target = e.target != world::kNoTarget ? static_cast<std::int64_t>(e.target) : gui::kNoTargetId;
      s.eval_tracks.push_back(gui::EvalTrackRow{id, target, e.f1_lost, e.t_f1_us, e.misassoc});
    }
  }
}

void GuiObserver::fill_truth(gui::Snapshot& s, const EngineReadView* v) {
  s.truth.clear();
  const eval::IEvalReadView* ev = v != nullptr ? v->eval() : nullptr;
  for (const auto& [id, cells] : tap_.truth()) {
    gui::TruthRow r;
    r.cells = cells;
    if (ev != nullptr) {
      const eval::TargetEval te = ev->target_eval(static_cast<world::TargetId>(id));
      r.state = te.state;
      r.cause = te.cause == core::records::Cause::NONE ? gui::kEmptyCell : tap_.intern(core::records::token(te.cause));
      r.t_in_us = te.t_in_us;
    }
    s.truth.push_back(r);
  }
}

void GuiObserver::fill_counters(gui::Snapshot& s, const gui::RunStatic& rs, const EngineReadView& v) {
  // counts: the summary.csv count rows known during the run; DEADLINE_MISS is the separate member (13.3b.4).
  for (const core::CounterValue& c : v.counters()) {
    if (c.name == kDeadlineMiss) {
      s.counters.deadline_misses = c.value;
    } else {
      s.counters.counts.push_back(gui::CounterRow{tap_.intern(c.name), c.value});
    }
  }
  for (const core::PluginCounterValue& c : v.plugin_counters()) {
    std::string_view name = "?";
    if (c.plugin_index < rs.plugins.size() && c.counter < rs.plugins[c.plugin_index].counter_names.size()) {
      name = rs.plugins[c.plugin_index].counter_names[c.counter];
    }
    s.counters.plugin_counters.push_back(gui::PluginCounterRow{c.plugin_index, tap_.intern(name), c.sum});
  }
}

}  // namespace sim::app
