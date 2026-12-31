// SPDX-License-Identifier: MIT
#include "unit/gui_tables/table_fixtures.hpp"

#include <algorithm>

#include "gui/display/ring_columns.hpp"
#include "gui/model/truth_filter.hpp"

namespace tt {

using namespace sim::gui;

namespace {

std::vector<Cell> empty_row(Ring r) {
  const std::string_view types = kRingColumnTypes[ring_index(r)];
  std::vector<Cell> row(types.size());
  for (std::size_t i = 0; i < types.size(); ++i) row[i] = empty_cell_for(types[i]);
  return row;
}

int col(Ring r, std::string_view name) { return display::column_index(r, name); }

}  // namespace

Fixture::Fixture() {
  stores.reset(gui, false);
  rs.scenario_id = "SCN-TABLES-TEST";
  rs.t_end_us = 120'000'000;
  rs.radar.alpha_f_rad = 0.0;
  rs.classes.push_back(ClassStatic{"aircraft", 1.0, 2});
  rs.classes.push_back(ClassStatic{"fighter", 2.0, 4});
  rs.gui = gui;
  head.seq = 1;
  head.run_static = &rs;
}

Cell Fixture::str(std::string_view s) {
  const auto it = std::find(interned_.begin(), interned_.end(), s);
  if (it != interned_.end()) return static_cast<Cell>(it - interned_.begin()) + 1;
  interned_.emplace_back(s);
  StringIncrement inc;
  inc.entries.push_back(StringEntry{interned_.size(), 0, static_cast<std::uint32_t>(s.size())});
  inc.bytes.assign(s);
  inc.str_head = interned_.size();
  stores.strings.merge(inc);
  return static_cast<Cell>(interned_.size());
}

std::uint64_t Fixture::add_look(const LookSpec& l) {
  std::vector<Cell> c = empty_row(Ring::LOOK);
  const auto set_i = [&](std::string_view name, std::int64_t v) { c[static_cast<std::size_t>(col(Ring::LOOK, name))] = cell_int(v); };
  const auto set_f = [&](std::string_view name, double v) { c[static_cast<std::size_t>(col(Ring::LOOK, name))] = cell_float(v); };
  set_i("run", 0);
  if (l.job != 0) c[static_cast<std::size_t>(col(Ring::LOOK, "job_id"))] = cell_uint(l.job);
  c[static_cast<std::size_t>(col(Ring::LOOK, "task_kind"))] = cell_string(str(l.kind));
  if (l.track != 0) set_i("track_id", l.track);
  c[static_cast<std::size_t>(col(Ring::LOOK, "job_state"))] = cell_string(str(l.state));
  if (l.start_us >= 0) set_i("start_us", l.start_us);
  if (l.end_us >= 0) {
    set_i("end_us", l.end_us);
    set_i("t_term_us", l.end_us);
  }
  if (l.rel_deadline_us) set_i("rel_deadline_us", *l.rel_deadline_us);
  if (l.lateness_us) set_i("lateness_us", *l.lateness_us);
  set_f("x_e_m", l.x[0]);
  set_f("x_n_m", l.x[1]);
  set_f("x_u_m", l.x[2]);
  set_f("v_e_mps", l.v[0]);
  set_f("v_n_mps", l.v[1]);
  set_f("v_u_mps", l.v[2]);
  set_f("nis", l.nis);
  set_f("p_exist", l.p_exist);
  set_f("pd_hat_used", l.pd_hat);
  if (l.cons_miss) set_i("cons_miss", *l.cons_miss);
  if (l.truth_target) set_i("truth_target_id", *l.truth_target);
  set_f("aim_err_b_bw", l.aim_b_bw);
  set_f("aim_err_e_bw", l.aim_e_bw);
  set_f("truth_a_mps2", l.accel);
  if (l.f1_lost) c[static_cast<std::size_t>(col(Ring::LOOK, "f1_lost"))] = cell_bool(*l.f1_lost);
  const std::uint64_t seq = ++next_seq_[ring_index(Ring::LOOK)];
  stores[Ring::LOOK].append(seq, c.data());
  return seq;
}

std::uint64_t Fixture::add_event(const EventSpec& e) {
  std::vector<Cell> c = empty_row(Ring::EVENT);
  c[kEvRun] = cell_int(0);
  c[kEvTime] = cell_int(e.t_us);
  c[kEvEvent] = cell_string(str(e.event));
  if (e.qclass) c[kEvQclass] = cell_int(*e.qclass);
  c[kEvSource] = cell_string(str(e.source));
  if (e.target) c[kEvTarget] = cell_int(*e.target);
  if (e.track) c[kEvTrack] = cell_int(*e.track);
  if (e.job) c[kEvJob] = cell_uint(*e.job);
  if (e.det) c[kEvDet] = cell_uint(*e.det);
  if (!e.reason.empty()) c[kEvReason] = cell_string(str(e.reason));
  if (!e.code.empty()) c[kEvCode] = cell_string(str(e.code));
  if (e.i1) c[kEvI1] = cell_int(*e.i1);
  if (e.i2) c[kEvI2] = cell_int(*e.i2);
  c[kEvF1] = cell_float(e.f1);
  c[kEvF2] = cell_float(e.f2);
  c[kEvF3] = cell_float(e.f3);
  if (!e.tag.empty()) c[kEvTag] = cell_string(str(e.tag));
  const std::uint64_t seq = ++next_seq_[ring_index(Ring::EVENT)];
  stores[Ring::EVENT].append(seq, c.data());
  return seq;
}

TrackRow& Fixture::add_track(TrackId id, sim::TrackStatus status, InitPhase phase, std::int32_t misses,
                             std::array<double, 3> p, std::array<double, 3> v, std::string_view cls) {
  TrackRow r;
  r.id = id;
  r.status = status;
  r.init_phase = phase;
  r.consecutive_misses = misses;
  r.n_looks = 10 + static_cast<std::int32_t>(id);
  r.n_hits = 9 + static_cast<std::int32_t>(id);
  r.t_last_look_us = 1'000'000 * static_cast<Time>(id);
  r.x_upd = {p[0], p[1], p[2], v[0], v[1], v[2]};
  r.nis_last = 1.25;
  r.nis_dim = 3;
  std::copy(cls.begin(), cls.end(), r.cls.name);
  tracks.push_back(r);
  std::sort(tracks.begin(), tracks.end(), [](const TrackRow& a, const TrackRow& b) { return a.id < b.id; });
  return *std::find_if(tracks.begin(), tracks.end(), [id](const TrackRow& t) { return t.id == id; });
}

void Fixture::add_ended(TrackId id, Time t_us, std::string_view event, std::string_view reason) {
  ended.push_back(EndedTrackRow{id, t_us, cell_string(str(event)), cell_string(str(reason))});
}

void Fixture::add_eval(TrackId id, std::int64_t target, bool f1_lost, Time t_f1_us) {
  eval.push_back(EvalTrackRow{id, target, f1_lost, t_f1_us, false});
  std::sort(eval.begin(), eval.end(), [](const EvalTrackRow& a, const EvalTrackRow& b) { return a.id < b.id; });
}

void Fixture::add_ended_eval(TrackId id, std::int64_t target, bool f1_lost, Time t_f1_us) {
  ended_eval.push_back(EvalTrackRow{id, target, f1_lost, t_f1_us, false});
  std::sort(ended_eval.begin(), ended_eval.end(), [](const EvalTrackRow& a, const EvalTrackRow& b) { return a.id < b.id; });
}

void Fixture::add_unstarted(TrackId track, std::uint64_t job, Time release_us, Time deadline_us, Time exec_us) {
  JobRow j;
  j.id = job;
  j.kind = JobKindCode::TRACK;
  j.track = track;
  j.release_us = release_us;
  j.deadline_us = deadline_us;
  j.exec_us = exec_us;
  unstarted.push_back(j);
  std::sort(unstarted.begin(), unstarted.end(), [](const JobRow& a, const JobRow& b) { return a.id < b.id; });
}

ViewModel Fixture::view(Time t_disp_us, bool truth_shown, GuiState state, std::int64_t wall_us, ViewSource source) const {
  ViewModel vm;
  vm.source = source;
  vm.state = state;
  vm.rs = &rs;
  vm.head = &head;
  vm.t_disp_us = t_disp_us;
  vm.seq = head.seq;
  vm.wall_us = wall_us;
  vm.tracks = tracks;
  vm.ended = ended;
  vm.eval_tracks = eval;
  vm.ended_eval = ended_eval;
  vm.unstarted = unstarted;
  vm.beam = &beam;
  vm.stores = &stores;
  vm.selection = &selection;
  vm.truth_shown = truth_shown;
  vm.gui = &gui;
  return vm;
}

}  // namespace tt
