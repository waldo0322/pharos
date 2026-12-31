// SPDX-License-Identifier: MIT
#include "unit/gui_resources/scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "core/records/codes.hpp"
#include "core/records/log_codes.hpp"
#include "core/serial/number.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/panels/resources/summary_table.hpp"

namespace res_test {

namespace {

namespace gui = sim::gui;
namespace app = sim::app;
namespace eval = sim::eval;
namespace rec = sim::core::records;
using gui::cell_bool;
using gui::cell_int;
using gui::cell_string;
using gui::cell_uint;
using gui::Ring;

constexpr int col(Ring r, std::string_view name) { return sim::gui::display::column_index(r, name); }

std::string_view kind_token(sim::plugin::JobKind k) {
  switch (k) {
    case sim::plugin::JobKind::TRACK: return "TRACK";
    case sim::plugin::JobKind::INIT: return "INIT";
    case sim::plugin::JobKind::CONFIRM: return "CONFIRM";
    case sim::plugin::JobKind::SEARCH: return "SEARCH";
  }
  return "";
}
std::string_view state_token(sim::plugin::JobState s) {
  switch (s) {
    case sim::plugin::JobState::DONE: return "DONE";
    case sim::plugin::JobState::DISCARDED: return "DISCARDED";
    case sim::plugin::JobState::CANCELLED: return "CANCELLED";
    case sim::plugin::JobState::PENDING: return "PENDING";
    case sim::plugin::JobState::RELEASED: return "RELEASED";
    case sim::plugin::JobState::RUNNING: return "RUNNING";
  }
  return "";
}

}  // namespace

// ---- Scene ---------------------------------------------------------------------------------------------------

Scene::Scene(Time t_end_us, Time bin_us, Time t_d_us, Time t_sw_us) {
  gui.util_bin_us = bin_us;
  gui.console_level = gui::ConsoleLevel::L3;
  rs.scenario_id = "SCN-RES-DEMO";
  rs.master_seed = 7;
  rs.run_index = 1;
  rs.run_rel_path = "SCN-RES-DEMO/s7-r00001";
  rs.policy_name = "EDF";
  rs.log_level = "L3";
  rs.t_end_us = t_end_us;
  rs.t_d_us = t_d_us;
  rs.t_sw_us = t_sw_us;
  rs.k_max = 6;
  rs.search.variant = "RASTER";
  rs.search.rho_s = 0.25;
  rs.classes = {gui::ClassStatic{"aircraft", 1.0, 2}, gui::ClassStatic{"fighter", 2.0, 3}};
  rs.plugins.push_back(gui::PluginStatic{"ALG-EDF-v1", "STANDARD", "EDF", 1, {"decisions", "skipped"}});
  rs.rt_quantiles = {0.5, 0.95, 0.99};
  rs.gui = gui;
  stores.reset(gui, true);
  head.run_static = &rs;
  head.t_us = -1;
}

Cell Scene::intern(std::string_view s) {
  for (std::size_t i = 0; i < strings_.size(); ++i) {
    if (strings_[i] == s) return i + 1;
  }
  strings_.emplace_back(s);
  if (!hold_strings_) flush_strings();
  return strings_.size();
}

void Scene::flush_strings() {
  gui::StringIncrement inc;
  for (std::size_t i = merged_; i < strings_.size(); ++i) {
    inc.entries.push_back(gui::StringEntry{i + 1, static_cast<std::uint32_t>(inc.bytes.size()),
                                           static_cast<std::uint32_t>(strings_[i].size())});
    inc.bytes += strings_[i];
  }
  inc.str_head = strings_.size();
  stores.strings.merge(inc);
  merged_ = strings_.size();
}

void Scene::look_row(const sim::core::JobRecordView& j) {
  std::array<Cell, 126> c{};
  const std::string_view types = gui::kRingColumnTypes[gui::ring_index(Ring::LOOK)];
  for (std::size_t i = 0; i < c.size(); ++i) c[i] = gui::empty_cell_for(types[i]);
  c[col(Ring::LOOK, "run")] = cell_int(rs.run_index);
  c[col(Ring::LOOK, "job_id")] = cell_uint(j.job_id);
  c[col(Ring::LOOK, "task_kind")] = cell_string(intern(kind_token(j.kind)));
  if (j.track_id != 0) c[col(Ring::LOOK, "track_id")] = cell_int(j.track_id);
  c[col(Ring::LOOK, "job_state")] = cell_string(intern(state_token(j.state)));
  if (j.end_cause != rec::JobEndCause::NONE) {
    c[col(Ring::LOOK, "end_cause")] = cell_string(intern(rec::token(j.end_cause)));
  }
  c[col(Ring::LOOK, "t_req_us")] = cell_int(j.request_us);
  c[col(Ring::LOOK, "release_req_us")] = cell_int(j.release_req_us);
  c[col(Ring::LOOK, "release_us")] = cell_int(j.release_us);
  c[col(Ring::LOOK, "deadline_us")] = cell_int(j.deadline_us);
  if (j.start_us != sim::plugin::kNoTime) c[col(Ring::LOOK, "start_us")] = cell_int(j.start_us);
  if (j.end_us != sim::plugin::kNoTime) {
    c[col(Ring::LOOK, "end_us")] = cell_int(j.end_us);
    c[col(Ring::LOOK, "lateness_us")] = cell_int(j.end_us - j.deadline_us);
  }
  c[col(Ring::LOOK, "t_term_us")] = cell_int(j.t_state_us);
  c[col(Ring::LOOK, "k")] = cell_int(j.k);
  c[col(Ring::LOOK, "clamped")] = cell_bool(j.clamped);
  for (int q = 0; q < 6; ++q) {
    if (q < j.k) c[static_cast<std::size_t>(col(Ring::LOOK, "wf0") + q)] = cell_int(j.waveform[q]);
  }
  c[col(Ring::LOOK, "dwell_us")] = cell_int(j.dwell_us);
  stores[Ring::LOOK].append(++seq_[gui::ring_index(Ring::LOOK)], c.data());
}

void Scene::event_row(Time t, std::string_view name, std::string_view reason, TrackId track, JobId job,
                      std::int64_t i1, std::int64_t i2, std::string_view src) {
  std::array<Cell, 17> c{};
  const std::string_view types = gui::kRingColumnTypes[gui::ring_index(Ring::EVENT)];
  for (std::size_t i = 0; i < c.size(); ++i) c[i] = gui::empty_cell_for(types[i]);
  c[0] = cell_int(rs.run_index);
  c[1] = cell_int(t);
  c[2] = cell_string(intern(name));
  c[4] = cell_string(intern(src));
  if (track != 0) c[6] = cell_int(track);
  if (job != 0) c[7] = cell_uint(job);
  if (!reason.empty()) c[9] = cell_string(intern(reason));
  if (i1 != INT64_MIN) c[11] = cell_int(i1);
  if (i2 != INT64_MIN) c[12] = cell_int(i2);
  stores[Ring::EVENT].append(++seq_[gui::ring_index(Ring::EVENT)], c.data());
}

void Scene::occ_row(const app::OccBinValues& b) {
  std::array<Cell, app::kOccValueCount + 1> c{};
  c[0] = cell_int(b.j);
  for (std::size_t k = 0; k < app::kOccValueCount; ++k) c[k + 1] = cell_int(b.o[k]);
  stores[Ring::OCC].append(++seq_[gui::ring_index(Ring::OCC)], c.data());
}

void Scene::new_run() {
  stores.reset(gui, true);
  strings_.clear();
  merged_ = 0;
  for (std::uint64_t& s : seq_) s = 0;
  counters = gui::Counters{};
  occ_open.clear();
  unstarted.clear();
  tracks.clear();
  head.seq = 0;
  head.t_us = -1;
  head.run_state = gui::RunState::RUNNING;
  head.stop.reset();
}

gui::ViewModel Scene::view(Time t_disp, gui::GuiState state) const {
  gui::ViewModel vm;
  vm.source = source;
  vm.state = state;
  vm.rs = &rs;
  vm.head = &head;
  vm.t_disp_us = t_disp;
  vm.seq = head.seq;
  vm.wall_us = t_disp;   // tests drive the wall clock with the display time
  vm.tracks = tracks;
  vm.unstarted = unstarted;
  vm.beam = &beam;
  vm.counters = &counters;
  vm.occ_open = occ_open;
  vm.stores = &stores;
  vm.selection = &selection;
  vm.truth_shown = truth_shown;
  vm.gui = &gui;
  vm.gui_epoch = 1;
  return vm;
}

// ---- DemoRun -------------------------------------------------------------------------------------------------

DemoRun::DemoRun(Options o) : scene(o.t_end_us, o.bin_us, o.t_d_us, o.t_sw_us), opt(o) {
  scene.gui.console_level = o.l3_events ? gui::ConsoleLevel::L3 : gui::ConsoleLevel::L2;
  scene.rs.gui = scene.gui;
  scene.rs.log_level = o.l3_events ? "L3" : "L2";
  bins_.reset(o.bin_us, o.t_end_us, o.t_sw_us);
  build();
}

eval::RtParams DemoRun::params() const {
  return eval::RtParams{opt.t_sw_us, scene.rs.search.rho_s, quantiles};
}

void DemoRun::build() {
  using sim::plugin::JobKind;
  using sim::plugin::JobState;
  using sim::plugin::ReleaseMode;
  const Time T = opt.t_end_us;
  const Time td = opt.t_d_us;
  const Time tsw = opt.t_sw_us;
  std::uint64_t order = 0;
  JobId next_job = 1;
  auto push = [&](Item it) {
    it.order = ++order;
    items_.push_back(std::move(it));
  };
  auto event = [&](Time t, std::string name, std::string reason, TrackId track, JobId job, std::int64_t i1,
                   std::int64_t i2, bool l3, std::string source) {
    Item it;
    it.type = Item::Type::EVENT;
    it.t = t;
    it.name = std::move(name);
    it.reason = std::move(reason);
    it.track = track;
    it.job_id = job;
    it.i1 = i1;
    it.i2 = i2;
    it.l3 = l3;
    it.source = std::move(source);
    push(std::move(it));
  };
  std::vector<sim::core::JobRecordView> all_jobs;
  auto job_row = [&](const sim::core::JobRecordView& j) {
    Item it;
    it.type = Item::Type::LOOK;
    it.t = j.t_state_us;
    it.job = j;
    push(std::move(it));
    all_jobs.push_back(j);
  };
  auto new_job = [&](JobKind kind, TrackId track, Time req, Time rel_req, Time rel, Time deadline, int k,
                     ReleaseMode mode, bool clamped) {
    sim::core::JobRecordView j{};
    j.job_id = next_job++;
    j.kind = kind;
    j.track_id = track;
    j.request_us = req;
    j.release_req_us = rel_req;
    j.release_us = rel;
    j.deadline_req_us = deadline;
    j.deadline_us = deadline;
    j.start_us = sim::plugin::kNoTime;
    j.end_us = sim::plugin::kNoTime;
    j.k = static_cast<std::int8_t>(k);
    j.dwell_us = td;
    for (int q = 0; q < k; ++q) j.waveform[q] = 8;
    j.state = JobState::PENDING;
    j.end_cause = rec::JobEndCause::NONE;
    j.clamped = clamped;
    j.mode = mode;
    return j;
  };

  struct Trk {
    TrackId id;
    Time created, period, rel_dl, end_at;
    int k;
    ReleaseMode mode;
    bool coverage_exit;
    int phase = 0;   // 0 INIT pending, 1 CONFIRM pending, 2 TRACK
    bool alive = false, done = false, confirmed = false;
    Time t_conf = 0;
    std::optional<Time> end;
    std::vector<Time> posts;
    std::optional<sim::core::JobRecordView> job;   // the pending job
    int n_track_jobs = 0;
    bool discard_next = false;
  };
  std::vector<Trk> trk = {
      {1, 300'000, 200'000, 200'000, -1, 2, ReleaseMode::EXPLICIT, false},
      {2, 800'000, 300'000, 25'000, 8'000'000, 2, ReleaseMode::EXPLICIT, true},
      {3, 1'200'000, 250'000, 250'000, 6'000'000, 3, ReleaseMode::PERIODIC, false},
  };
  int n_looks = 0;
  std::int64_t block_no = 0;
  Time next_block = 1'500'000;
  Time t = 0;
  auto request_track_job = [&](Trk& k, Time now, Time s_prev) {
    const Time rel_req = s_prev + k.period;
    const bool clamp = k.id == 1 && (k.n_track_jobs % 5) == 4;
    const Time rel = clamp ? rel_req + 7'000 : rel_req;
    const Time dl = rel_req + k.rel_dl;
    k.job = new_job(JobKind::TRACK, k.id, now, rel_req, rel, dl, k.k, k.mode, clamp);
    ++k.n_track_jobs;
    if (k.id == 1 && k.n_track_jobs == 12) k.discard_next = true;
    const char* mode = k.mode == ReleaseMode::EXPLICIT ? "EXPLICIT" : "PERIODIC";
    event(now, "JOB_REQUEST", mode, k.id, k.job->job_id, rel, dl, true, "DISPATCHER");
    if (clamp) event(now, "CLAMP_MIN_REVISIT", "", k.id, k.job->job_id, rel_req, rel, false, "DISPATCHER");
  };
  auto end_track = [&](Trk& k, Time now, const char* name, const char* reason) {
    event(now, name, reason, k.id, 0, INT64_MIN, INT64_MIN, false, "TRACK_MGMT");
    k.end = now;
    k.alive = false;
    k.done = true;
    if (k.job) {   // the pending job ends with the track
      sim::core::JobRecordView j = *k.job;
      j.state = JobState::CANCELLED;
      j.end_cause = rec::JobEndCause::TRACK_END;
      j.t_state_us = now;
      event(now, "JOB_CANCEL", "TRACK_END", k.id, j.job_id, INT64_MIN, INT64_MIN, false, "DISPATCHER");
      job_row(j);
      k.job.reset();
    }
  };
  while (t < T) {
    for (Trk& k : trk) {   // track creation: the INIT host job
      if (!k.alive && !k.done && t >= k.created) {
        k.alive = true;
        k.job = new_job(JobKind::INIT, k.id, t, t, t, t + 100'000, 1, ReleaseMode::PERIODIC, false);
        event(t, "TRACK_INIT", "SEARCH", k.id, 0, INT64_MIN, INT64_MIN, false, "TRACK_MGMT");
      }
      if (k.alive && k.job && k.discard_next && k.job->kind == JobKind::TRACK && k.job->deadline_us <= t) {
        sim::core::JobRecordView j = *k.job;   // expired before it could start (latest_start_us)
        j.state = JobState::DISCARDED;
        j.end_cause = rec::JobEndCause::EXPIRY;
        j.t_state_us = j.deadline_us;
        event(j.deadline_us, "JOB_DISCARD", "EXPIRY", k.id, j.job_id, j.deadline_us, INT64_MIN, false,
              "DISPATCHER");
        job_row(j);
        k.discard_next = false;
        k.job.reset();
        request_track_job(k, j.deadline_us, j.deadline_us - k.period + 1'000);
      }
    }
    if (t >= next_block) {   // reserved block (CH08 Algorithm 8.10)
      const Time e = std::min(t + 20'000, T);
      Item it;
      it.type = Item::Type::BLOCK;
      it.t = t;
      it.s = t;
      it.e = e;
      push(it);
      event(t, "BLOCK_START", "", 0, 0, block_no, e, false, "SEARCH_MGR");
      beam_.push_back(Activity{app::OccKind::RESERVED, t, e, false});
      ++block_no;
      next_block += 2'000'000;
      t = e;
      continue;
    }
    // EDF among the released track jobs; else search inside the first 0.7 s of each second; else wait.
    Trk* best = nullptr;
    for (Trk& k : trk) {
      if (!k.alive || !k.job || k.job->release_us > t || k.discard_next) continue;
      const Time len = tsw + static_cast<Time>(k.job->k) * td;
      if (t + len > T) continue;
      if (best == nullptr || k.job->deadline_us < best->job->deadline_us) best = &k;
    }
    sim::core::JobRecordView j{};
    if (best != nullptr) {
      j = *best->job;
      best->job.reset();
    } else if (t % 1'000'000 < 700'000 && t + tsw + td <= T) {
      j = new_job(JobKind::SEARCH, 0, t, t, t, t + 200'000, 1, ReleaseMode::PERIODIC, false);
    } else {
      Time next = std::min(T, std::min(next_block, (t / 1'000'000 + 1) * 1'000'000));
      for (const Trk& k : trk) {
        if (!k.alive && !k.done) next = std::min(next, k.created);
        if (k.alive && k.job && !k.discard_next) next = std::min(next, std::max(k.job->release_us, t + 1));
        if (k.alive && k.job && k.discard_next) next = std::min(next, std::max(k.job->deadline_us, t + 1));
      }
      t = std::max(next, t + 1);
      continue;
    }
    const Time s = t;
    const Time e = s + tsw + static_cast<Time>(j.k) * td;
    j.start_us = s;
    j.end_us = e;
    j.state = JobState::DONE;
    j.t_state_us = e;
    beam_.push_back(Activity{app::occ_kind_of(j.kind), s, e, true});
    job_row(j);
    ++n_looks;
    if (j.kind != JobKind::SEARCH) {
      Trk& k = trk[j.track_id - 1];
      if (j.kind == JobKind::INIT) {
        k.job = new_job(JobKind::CONFIRM, k.id, e, e + 50'000, e + 50'000, e + 150'000, 1, ReleaseMode::PERIODIC,
                        false);
      } else if (j.kind == JobKind::CONFIRM) {
        event(e, "TRACK_UPDATE", "", k.id, 0, 0, e - td / 2, true, "TRACKER");   // before the confirmation: not kept
        event(e, "TRACK_CONFIRM", "", k.id, 0, INT64_MIN, INT64_MIN, false, "TRACK_MGMT");
        k.confirmed = true;
        k.t_conf = e;
        request_track_job(k, e, s);
      } else {
        event(e, "TRACK_UPDATE", "", k.id, 0, 0, e - td / 2, true, "TRACKER");
        event(e, "TRACK_UPDATE", "", k.id, 0, 0, e - td / 2, true, "TRACKER");   // a second detection, same update
        if (k.posts.empty() || k.posts.back() < e - td / 2) k.posts.push_back(e - td / 2);
        if (k.end_at >= 0 && e >= k.end_at) {
          request_track_job(k, e, s);
          if (k.coverage_exit) end_track(k, e, "COVERAGE_EXIT", "FOV_ANGLE");
          else end_track(k, e, "TRACK_DELETE", "EXISTENCE");
        } else {
          request_track_job(k, e, s);
        }
      }
    }
    t = e;
    if (n_looks % 30 == 0 || n_looks % 70 == 0) {   // decision-overhead stops after a look, two lengths
      const Time len = n_looks % 70 == 0 ? 5'000 : 2'000;
      const Time se = std::min(t + len, T);
      Item it;
      it.type = Item::Type::STOP;
      it.t = t;
      it.s = t;
      it.e = se;
      push(it);
      event(t, "STOP_START", "DECISION", 0, 0, se, INT64_MIN, false, "DISPATCHER");
      eval_stops.push_back(eval::StopSpan{sim::core::StopKind::DECISION, t, se});
      beam_.push_back(Activity{app::OccKind::STOP_DECISION, t, se, false});
      t = se;
    }
  }
  // SCENARIO_END: unserved jobs (JOB_UNSERVED rows) and the live tracks' SCENARIO_END deletes.
  for (Trk& k : trk) {
    if (!k.alive) continue;
    if (k.job) {
      sim::core::JobRecordView j = *k.job;
      j.state = j.release_us <= T ? JobState::RELEASED : JobState::PENDING;
      j.end_cause = rec::JobEndCause::SCENARIO_END;
      j.t_state_us = T;
      event(T, "JOB_UNSERVED", state_token(j.state).data(), k.id, j.job_id, INT64_MIN, INT64_MIN, false,
            "DISPATCHER");
      job_row(j);
      k.job.reset();
    }
    event(T, "TRACK_DELETE", "SCENARIO_END", k.id, 0, INT64_MIN, INT64_MIN, false, "TRACK_MGMT");
  }
  std::stable_sort(items_.begin(), items_.end(), [](const Item& a, const Item& b) {
    return a.t != b.t ? a.t < b.t : a.order < b.order;
  });

  // The evaluator's view of the same run.
  eval_jobs = all_jobs;
  std::sort(eval_jobs.begin(), eval_jobs.end(),
            [](const sim::core::JobRecordView& a, const sim::core::JobRecordView& b) { return a.job_id < b.job_id; });
  std::stable_sort(eval_stops.begin(), eval_stops.end(),
                   [](const eval::StopSpan& a, const eval::StopSpan& b) { return a.start_us < b.start_us; });
  for (const Item& it : items_) {
    if (it.type == Item::Type::BLOCK) eval_blocks.push_back(eval::BlockSpan{0, it.s, it.e});
    if (it.type == Item::Type::EVENT && it.name == "CLAMP_MIN_REVISIT") {
      eval_clamps.push_back(eval::ClampRec{it.job_id, it.i1, it.i2});
    }
  }
  for (std::size_t b = 0; b < eval_blocks.size(); ++b) eval_blocks[b].block = b;
  eval_posts.reserve(trk.size());
  for (const Trk& k : trk) {
    if (k.confirmed) eval_posts.push_back(k.posts);
  }
  std::size_t p = 0;
  for (const Trk& k : trk) {
    if (!k.confirmed) continue;
    const std::optional<Time> end = k.end && *k.end < T ? k.end : std::nullopt;
    eval_tracks.push_back(eval::TrackSpan{k.id, k.t_conf, false, end, eval_posts[p++]});
  }
}

std::optional<app::OccRunningLook> DemoRun::running_at(Time t) const {
  for (const Activity& a : beam_) {
    if (a.look && a.s <= t && t < a.e) return app::OccRunningLook{a.kind, a.s};
  }
  return std::nullopt;
}

void DemoRun::deliver(const Item& it) {
  switch (it.type) {
    case Item::Type::LOOK: {
      scene.look_row(it.job);
      if (it.job.state == sim::plugin::JobState::DONE) {
        const app::OccKind k = app::occ_kind_of(it.job.kind);
        bins_.insert_look(k, it.job.start_us, it.job.end_us);
        const Time sw_end = std::min(it.job.start_us + opt.t_sw_us, it.job.end_us);
        interval_sums[app::occ_index(app::OccKind::SW)] += sw_end - it.job.start_us;
        interval_sums[app::occ_index(k)] += it.job.end_us - sw_end;
      }
      break;
    }
    case Item::Type::EVENT:
      if (it.l3 && !opt.l3_events) break;
      scene.event_row(it.t, it.name, it.reason, it.track, it.job_id, it.i1, it.i2, it.source);
      break;
    case Item::Type::STOP:
      bins_.insert_stop(it.s, it.e);
      interval_sums[app::occ_index(app::OccKind::STOP_DECISION)] += it.e - it.s;
      break;
    case Item::Type::BLOCK:
      bins_.insert_block(it.s, it.e);
      interval_sums[app::occ_index(app::OccKind::RESERVED)] += it.e - it.s;
      break;
  }
}

void DemoRun::publish(Time t_last) {
  std::vector<app::OccBinValues> closed;
  bins_.close_ready(t_last, running_at(t_last), closed);
  for (const app::OccBinValues& b : closed) {
    scene.occ_row(b);
    closed_bins.push_back(b);
  }
}

void DemoRun::advance(Time t) {
  const Time T = opt.t_end_us;
  t = std::min(t, T);
  while (next_ < items_.size() && items_[next_].t <= t) {
    const Time instant = items_[next_].t;
    while (next_ < items_.size() && items_[next_].t == instant) deliver(items_[next_++]);
    if (instant < T) publish(instant);   // the instant-boundary publication (INSTANT)
    t_last_ = instant;
  }
  // The snapshot at t: the state tables of t (13.2.15 rules over the generated jobs), the open bins.
  scene.unstarted.clear();
  for (const sim::core::JobRecordView& j : eval_jobs) {
    const bool started_after = j.start_us != sim::plugin::kNoTime && j.start_us > t;
    const bool unstarted_now = j.start_us == sim::plugin::kNoTime && j.t_state_us > t;
    if (j.request_us > t || !(started_after || unstarted_now)) continue;
    if (t >= T) continue;
    gui::JobRow r;
    r.id = j.job_id;
    r.kind = static_cast<gui::JobKindCode>(j.kind);
    r.track = j.track_id;
    r.state = j.release_us <= t ? gui::JobStateCode::RELEASED : gui::JobStateCode::PENDING;
    r.release_mode = j.mode == sim::plugin::ReleaseMode::EXPLICIT ? 0 : 1;
    r.request_us = j.request_us;
    r.release_req_us = j.release_req_us;
    r.release_us = j.release_us;
    r.deadline_us = j.deadline_us;
    r.k = j.k;
    r.exec_us = opt.t_sw_us + j.k * j.dwell_us;
    r.waveform = 8;
    r.clamped = j.clamped;
    scene.unstarted.push_back(r);
  }
  scene.tracks.clear();
  const char* classes[] = {"aircraft", "aircraft", "fighter"};
  const Time created[] = {300'000, 800'000, 1'200'000};
  for (TrackId id = 1; id <= 3; ++id) {
    std::optional<Time> end;
    for (const eval::TrackSpan& s : eval_tracks) {
      if (s.track == id) end = s.end_us;
    }
    if (t < created[id - 1] || (end && t >= *end)) continue;
    gui::TrackRow r;
    r.id = id;
    std::copy_n(classes[id - 1], std::char_traits<char>::length(classes[id - 1]), r.cls.name);
    scene.tracks.push_back(r);
  }
  ++scene.head.seq;
  scene.head.t_us = t;
  scene.head.boundary = gui::Boundary::INSTANT;
  scene.head.run_state = gui::RunState::RUNNING;
  scene.beam.u_nom = 0.25 + 0.04 * static_cast<double>(scene.tracks.size()) +
                     0.01 * static_cast<double>((t / 500'000) % 3);
  scene.counters.counts.clear();
  scene.counters.counts.push_back(gui::CounterRow{scene.intern("N_TRACKS"), static_cast<std::int64_t>(3)});
  scene.counters.counts.push_back(gui::CounterRow{scene.intern("N_DECISIONS"), t / 100'000});
  scene.counters.counts.push_back(gui::CounterRow{scene.intern("N_TARGETS"), static_cast<std::int64_t>(2)});
  scene.counters.deadline_misses = 0;
  scene.counters.warnings = {gui::CounterRow{scene.intern("W-PDEST"), 1},
                             gui::CounterRow{scene.intern("W-SAMEBIN"), 4}};
  scene.counters.plugin_counters = {
      gui::PluginCounterRow{0, scene.intern("decisions"), static_cast<double>(t / 100'000)},
      gui::PluginCounterRow{0, scene.intern("skipped"), 0.0}};
  if (t >= T) {   // the END publication after SCENARIO_END
    std::vector<app::OccBinValues> closed;
    bins_.close_all(T, std::nullopt, closed);
    for (const app::OccBinValues& b : closed) {
      scene.occ_row(b);
      closed_bins.push_back(b);
    }
    scene.occ_open.clear();
    scene.head.boundary = gui::Boundary::END;
    scene.head.run_state = gui::RunState::FINALIZING;
    return;
  }
  publish(t);
  std::vector<app::OccBinValues> open;
  bins_.open_bins(t, running_at(t), open);
  scene.occ_open.clear();
  for (const app::OccBinValues& b : open) {
    gui::OccBin o;
    o.j = b.j;
    o.o = gui::Occupancy{b.o[0], b.o[1], b.o[2], b.o[3], b.o[4], b.o[5], b.o[6], b.o[7]};
    scene.occ_open.push_back(o);
  }
}

void DemoRun::stop_at(Time t_last) {
  advance(t_last);
  std::vector<app::OccBinValues> closed;
  bins_.close_all(t_last, running_at(t_last), closed);
  for (const app::OccBinValues& b : closed) {
    scene.occ_row(b);
    closed_bins.push_back(b);
  }
  scene.occ_open.clear();
  scene.head.boundary = gui::Boundary::END;
  scene.head.run_state = gui::RunState::FINALIZING;
  scene.head.stop = gui::StopInfo{t_last, std::nullopt, "STOP_USER", "step=-1"};
}

std::string summary_csv(const eval::RtValues& v, std::span<const double> quantiles) {
  std::string out = "run,status,result_hash16,e,metric,group,form,a,b,y,value,n\n";
  auto num = [](double x) { return std::string(sim::serial::format_txt(x).view()); };
  auto line = [&out](std::string e, std::string_view metric, std::string_view group, std::string_view form,
                     std::string a, std::string b, std::string y, std::string value, std::int64_t n) {
    out += "1,OK,0123456789abcdef," + e + "," + std::string(metric) + "," + std::string(group) + "," +
           std::string(form) + "," + a + "," + b + "," + y + "," + value + "," + std::to_string(n) + "\n";
  };
  line("1", "FAIL_FRAC", "ALL", "RATIO", "1", "4", "", "0.25", 4);   // a truth-based row (operator view hides it)
  for (const eval::RtMetric& m : v.metrics) {
    std::string_view token;
    for (const rec::SummaryRowDef& d : rec::kCh11MetricRows) {
      if (d.e == m.e) token = d.metric;
    }
    const std::optional<double> val = sim::gui::resources::metric_value(m, quantiles);
    const std::string vt = val ? num(*val) : "";
    switch (m.form) {
      case rec::Form::RATIO:
        line(std::to_string(m.e), token, "ALL", "RATIO", num(m.a), num(m.b), "", vt,
             static_cast<std::int64_t>(m.b));
        break;
      case rec::Form::RMS:
        line(std::to_string(m.e), token, "ALL", "RMS", num(m.a), num(m.b), "", vt, static_cast<std::int64_t>(m.b));
        break;
      case rec::Form::MEAN: line(std::to_string(m.e), token, "ALL", "MEAN", "", "", num(m.y), vt, 1); break;
      default:
        line(std::to_string(m.e), token, "ALL", "QUANT", "", "", "", vt,
             val ? static_cast<std::int64_t>(m.samples.size()) : 0);
        break;
    }
  }
  line("", "N_TARGETS", "ALL", "COUNT", "", "", "", "2", 2);
  for (std::size_t i = 0; i < v.counts.size(); ++i) {
    line("", v.counts[i].name, sim::gui::resources::count_group(i), "COUNT", "", "", "",
         std::to_string(v.counts[i].value), v.counts[i].value);
  }
  line("", "WARN_COUNT", "W-SAMEBIN", "COUNT", "", "", "", "4", 4);
  return out;
}

}  // namespace res_test
