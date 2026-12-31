// SPDX-License-Identifier: MIT
#include "unit/gui_gantt/scene.hpp"

#include <algorithm>
#include <array>

#include "gui/display/ring_columns.hpp"
#include "gui/model/ring.hpp"
#include "gui/model/truth_filter.hpp"

namespace gantt_test {

namespace {

using namespace sim::gui;
using display::column_index;

constexpr std::int64_t kNone = INT64_MIN;
constexpr Time kPeriodUs = 100'000;      // track revisit
constexpr Time kInitPeriodUs = 20'000;   // INIT / CONFIRM looks

}  // namespace

Scene::Scene(Time t_d_us, Time t_sw_us, std::int64_t look_cap) {
  stores.reset(gui, false);
  if (look_cap > 0) stores[Ring::LOOK].reset(Ring::LOOK, static_cast<std::size_t>(look_cap));
  rs.scenario_id = "SCN-GANTT-TEST";
  rs.run_rel_path = "SCN-GANTT-TEST/s1-r00000";
  rs.policy_name = "EDF";
  rs.t_end_us = 10'000'000;
  rs.t_d_us = t_d_us;
  rs.t_sw_us = t_sw_us;
  rs.k_max = 6;
  rs.gui = gui;
}

Cell Scene::intern(std::string_view s) {
  for (std::size_t i = 0; i < strings_.size(); ++i) {
    if (strings_[i] == s) return cell_string(i + 1);
  }
  strings_.emplace_back(s);
  if (!hold_strings_) flush_strings();
  return cell_string(strings_.size());
}

void Scene::flush_strings() {
  StringIncrement inc;
  for (std::size_t i = merged_; i < strings_.size(); ++i) {
    inc.entries.push_back(StringEntry{i + 1, static_cast<std::uint32_t>(inc.bytes.size()),
                                      static_cast<std::uint32_t>(strings_[i].size())});
    inc.bytes += strings_[i];
  }
  inc.str_head = strings_.size();
  stores.strings.merge(inc);
  merged_ = strings_.size();
}

void Scene::new_run() {
  stores.reset(gui, true);
  strings_.clear();
  merged_ = 0;
  look_seq = 0;
  event_seq = 0;
}

void Scene::look(const LookSpec& s) {
  constexpr std::size_t n = 126;
  static_assert(kRingColumns[ring_index(Ring::LOOK)] == static_cast<int>(n));
  std::array<Cell, n> c{};
  for (std::size_t i = 0; i < n; ++i) c[i] = empty_cell_for(kRingColumnTypes[ring_index(Ring::LOOK)][i]);
  const auto at = [&c](std::string_view name) -> Cell& {
    return c[static_cast<std::size_t>(column_index(Ring::LOOK, name))];
  };
  at("run") = cell_int(0);
  at("job_id") = cell_uint(s.job);
  at("task_kind") = intern(to_token(s.kind));
  if (s.track != 0) at("track_id") = cell_int(s.track);
  at("job_state") = intern(to_token(s.state));
  if (!s.end_cause.empty()) at("end_cause") = intern(s.end_cause);
  at("t_req_us") = cell_int(s.t_req >= 0 ? s.t_req : s.release);
  at("release_req_us") = cell_int(s.release_req >= 0 ? s.release_req : s.release);
  at("release_us") = cell_int(s.release);
  at("deadline_us") = cell_int(s.deadline);
  const bool done = s.state == JobStateCode::DONE;
  if (done) {
    at("look_no") = cell_int(1);
    at("start_us") = cell_int(s.start);
    at("end_us") = cell_int(s.end);
    at("lateness_us") = cell_int(s.end - s.deadline);
    at("start_delay_us") = cell_int(s.start - s.release);
    at("wf0") = cell_int(8);
  }
  at("t_term_us") = cell_int(s.t_term >= 0 ? s.t_term : s.end);
  at("rel_deadline_us") = cell_int(s.deadline - s.release);
  at("k") = cell_int(s.k);
  at("clamped") = cell_bool(s.clamped);
  at("n_decisions") = cell_int(0);
  at("dwell_us") = cell_int(s.dwell >= 0 ? s.dwell : rs.t_d_us);
  stores[Ring::LOOK].append(++look_seq, c.data());
}

void Scene::event(Time t, std::string_view name, std::string_view reason, std::int64_t i1, std::int64_t i2,
                  std::string_view tag) {
  std::array<Cell, 17> c{};
  for (std::size_t i = 0; i < c.size(); ++i) c[i] = empty_cell_for(kRingColumnTypes[ring_index(Ring::EVENT)][i]);
  c[kEvRun] = cell_int(0);
  c[kEvTime] = cell_int(t);
  c[kEvEvent] = intern(name);
  c[kEvSource] = intern(name.starts_with("BLOCK") ? "SEARCH_MGR" : name == "DECISION_REPORT" ? "PLUGIN" : "DISPATCHER");
  if (!reason.empty()) c[kEvReason] = intern(reason);
  if (i1 != kNone) c[kEvI1] = cell_int(i1);
  if (i2 != kNone) c[kEvI2] = cell_int(i2);
  if (!tag.empty()) c[kEvTag] = intern(tag);
  stores[Ring::EVENT].append(++event_seq, c.data());
}

ViewModel Scene::view(Time t_disp) const {
  ViewModel vm;
  vm.source = ViewSource::LIVE;
  vm.state = GuiState::PAUSED;
  vm.rs = &rs;
  vm.t_disp_us = t_disp;
  vm.seq = 1;
  vm.wall_us = 0;
  vm.unstarted = unstarted;
  vm.beam = &beam;
  vm.stores = &stores;
  vm.selection = &selection;
  vm.gui = &gui;
  vm.gui_epoch = gui_epoch;
  return vm;
}

void make_demo_scene(Scene& s, Time t_end_us, Time t_disp_us) {
  const Time t_d = s.rs.t_d_us;
  const Time t_sw = s.rs.t_sw_us;
  struct Trk {
    TrackId id;
    Time next;     // next release
    int looks = 0;
  };
  // Track 4 starts shortly before t_disp, so its INIT and CONFIRM looks are near the display time.
  std::vector<Trk> tracks{{1, 20'000}, {2, 45'000}, {3, 300'000}, {4, t_disp_us - 130'000}};
  struct Block {
    Time s, len;
    std::int64_t n;
    bool done = false;
  };
  std::vector<Block> blocks{{1'000'000, 50'000, 1}, {2'500'000, 60'000, 2}};
  bool long_stop = false;
  struct Ev {
    Time t;
    std::string name, reason;
    std::int64_t i1 = kNone, i2 = kNone;
    std::string tag;
  };
  std::vector<LookSpec> looks;
  std::vector<Ev> events;
  JobId job = 0;
  int n_looks = 0;
  const Time run_start = t_disp_us - 1'200;  // the running look
  Time t = 0;
  const auto kind_of = [](const Trk& k) {
    return k.looks < 3 ? JobKindCode::INIT : k.looks < 6 ? JobKindCode::CONFIRM : JobKindCode::TRACK;
  };
  while (t < std::min(t_end_us, run_start - 2'500)) {
    bool busy = false;
    for (Block& b : blocks) {
      if (b.done || t < b.s) continue;
      events.push_back(Ev{t, "BLOCK_START", "", b.n, t + b.len, ""});
      events.push_back(Ev{t + b.len, "BLOCK_END", "", b.n, kNone, ""});
      t += b.len;
      b.done = busy = true;
      break;
    }
    if (busy) continue;
    if (!long_stop && t >= 1'500'000) {   // one long decision stop with its report
      events.push_back(Ev{t, "DECISION_REPORT", "ZERO", 1, 20'000, "select_next"});
      events.push_back(Ev{t, "STOP_START", "DECISION", t + 20'000, kNone, ""});
      events.push_back(Ev{t + 20'000, "STOP_END", "DECISION", kNone, kNone, ""});
      t += 20'000;
      long_stop = true;
      continue;
    }
    Trk* best = nullptr;
    Time best_d = 0;
    for (Trk& k : tracks) {
      if (k.next > t) continue;
      const Time d = k.next + (kind_of(k) == JobKindCode::TRACK ? kPeriodUs : kInitPeriodUs);
      if (best == nullptr || d < best_d) {
        best = &k;
        best_d = d;
      }
    }
    LookSpec ls;
    ls.job = ++job;
    if (best != nullptr) {
      Trk& k = *best;
      ls.kind = kind_of(k);
      ls.track = k.id;
      ls.k = ls.kind == JobKindCode::TRACK ? 2 : 1;
      ls.release = k.next;
      ls.deadline = best_d;
      if (k.id == 2 && k.looks % 3 == 2) ls.deadline = ls.release + 1'500;  // too tight: a late look
      if (k.id == 1 && k.looks % 2 == 0 && k.looks > 0) {                   // clamped by the minimum revisit
        ls.release_req = ls.release - 30'000;
        ls.clamped = true;
      }
      k.next += ls.kind == JobKindCode::TRACK ? kPeriodUs : kInitPeriodUs;
      ++k.looks;
    } else {
      ls.kind = JobKindCode::SEARCH;
      ls.release = t;
      ls.deadline = t + 1'000'000;
    }
    ls.start = t;
    ls.end = t + t_sw + ls.k * t_d;
    looks.push_back(ls);
    t = ls.end;
    if (++n_looks % 25 == 0) {  // a decision report and its overhead stop
      events.push_back(Ev{t, "DECISION_REPORT", "ZERO", 1, 300, "select_next"});
      events.push_back(Ev{t, "STOP_START", "DECISION", t + 300, kNone, ""});
      events.push_back(Ev{t + 300, "STOP_END", "DECISION", kNone, kNone, ""});
      t += 300;
    }
  }
  // A discarded and a cancelled job.
  LookSpec dis;
  dis.job = ++job;
  dis.kind = JobKindCode::TRACK;
  dis.track = 2;
  dis.state = JobStateCode::DISCARDED;
  dis.release = t_disp_us - 120'000;
  dis.deadline = t_disp_us - 60'000;
  dis.t_term = t_disp_us - 40'000;
  dis.k = 2;
  dis.end_cause = "EXPIRY";
  looks.push_back(dis);
  LookSpec can = dis;
  can.job = ++job;
  can.track = 1;
  can.state = JobStateCode::CANCELLED;
  can.t_term = t_disp_us - 25'000;
  can.end_cause = "TRACK_END";
  looks.push_back(can);
  // Rows arrive in termination order, events in time order.
  std::stable_sort(looks.begin(), looks.end(), [](const LookSpec& a, const LookSpec& b) {
    return (a.t_term >= 0 ? a.t_term : a.end) < (b.t_term >= 0 ? b.t_term : b.end);
  });
  std::stable_sort(events.begin(), events.end(), [](const Ev& a, const Ev& b) { return a.t < b.t; });
  for (const LookSpec& l : looks) s.look(l);
  for (const Ev& e : events) s.event(e.t, e.name, e.reason, e.i1, e.i2, e.tag);

  // The running look: track 1, two dwells, the first one finished.
  JobRow run;
  run.id = ++job;
  run.kind = JobKindCode::TRACK;
  run.track = 1;
  run.state = JobStateCode::RUNNING;
  run.release_req_us = run.release_us = run_start - 5'000;
  run.deadline_us = run.release_us + kPeriodUs;
  run.start_us = run_start;
  run.k = 2;
  run.exec_us = t_sw + run.k * t_d;
  s.beam.has_running = true;
  s.beam.state = BeamStateCode::LOOK;
  s.beam.running.job = run;
  s.beam.running.first_dwell_us = run_start + t_sw;
  s.beam.busy_until_us = run_start + t_sw + 2 * t_d;
  s.beam.running.dwells.clear();
  for (Time d = run_start + t_sw; d <= t_disp_us; d += t_d) {
    s.beam.running.dwells.push_back(DwellAim{d, 50'000.0, 0.1, 0.05});
  }

  // Unstarted jobs: the next look of each track, two search jobs, and one released job past its deadline.
  s.unstarted.clear();
  for (const Trk& k : tracks) {
    JobRow j;
    j.id = ++job;
    j.kind = kind_of(k);
    j.track = k.id;
    j.release_req_us = j.release_us = std::max(k.next, t_disp_us + 10'000 * k.id);
    j.deadline_us = j.release_us + (j.kind == JobKindCode::TRACK ? kPeriodUs : kInitPeriodUs);
    j.state = j.release_us <= t_disp_us ? JobStateCode::RELEASED : JobStateCode::PENDING;
    j.k = j.kind == JobKindCode::TRACK ? 2 : 1;
    j.exec_us = t_sw + j.k * t_d;
    s.unstarted.push_back(j);
  }
  for (int i = 0; i < 2; ++i) {
    JobRow j;
    j.id = ++job;
    j.kind = JobKindCode::SEARCH;
    j.release_req_us = j.release_us = t_disp_us + 30'000 + 25'000 * i;
    j.deadline_us = j.release_us + 200'000;
    j.state = JobStateCode::PENDING;
    j.exec_us = t_sw + j.k * t_d;
    s.unstarted.push_back(j);
  }
  JobRow late;
  late.id = ++job;
  late.kind = JobKindCode::TRACK;
  late.track = 3;
  late.release_req_us = late.release_us = t_disp_us - 80'000;
  late.deadline_us = t_disp_us - 10'000;
  late.state = JobStateCode::RELEASED;
  late.k = 2;
  late.exec_us = t_sw + late.k * t_d;
  s.unstarted.push_back(late);
  std::sort(s.unstarted.begin(), s.unstarted.end(), [](const JobRow& a, const JobRow& b) { return a.id < b.id; });
}

void make_tv_gui_001_scene(Scene& s) {
  LookSpec a;
  a.job = 1;
  a.kind = JobKindCode::TRACK;
  a.track = 1;
  a.release = 0;
  a.deadline = 100'000;
  a.start = 0;
  a.end = 2'000;
  a.k = 2;
  s.look(a);
  LookSpec b;
  b.job = 2;
  b.kind = JobKindCode::SEARCH;
  b.release = 2'000;
  b.deadline = 1'002'000;
  b.start = 2'000;
  b.end = 3'000;
  s.look(b);
  LookSpec c = a;
  c.job = 3;
  c.release = 5'000;
  c.deadline = 105'000;
  c.start = 5'000;
  c.end = 8'000;
  c.k = 3;
  s.look(c);
  s.event(8'000, "STOP_START", "DECISION", 23'000);
  s.event(23'000, "STOP_END", "DECISION");
  LookSpec d;
  d.job = 4;
  d.kind = JobKindCode::INIT;
  d.track = 2;
  d.release = 23'000;
  d.deadline = 43'000;
  d.start = 23'000;
  d.end = 24'000;
  s.look(d);
}

}  // namespace gantt_test
