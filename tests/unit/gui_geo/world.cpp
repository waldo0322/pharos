// SPDX-License-Identifier: MIT
#include "unit/gui_geo/world.hpp"

#include <algorithm>
#include <cmath>

#include <pharos/geo.hpp>

#include "core/num/bw_table.hpp"
#include "gui/display/predict.hpp"
#include "gui/display/ring_columns.hpp"

#if defined(GUI_GEO_HAVE_RADAR)
#include "world/radar/pattern.hpp"
#endif

namespace geo_test {

using namespace sim::gui;
namespace dsp = sim::gui::display;

Cell intern(RecordStores& stores, std::string_view s) {
  for (Cell i = 1; i <= stores.strings.acked(); ++i) {
    if (stores.strings.text(i) == s) return i;
  }
  StringIncrement inc;
  inc.entries.push_back(StringEntry{stores.strings.acked() + 1, 0, static_cast<std::uint32_t>(s.size())});
  inc.bytes.assign(s);
  inc.str_head = stores.strings.acked() + 1;
  stores.strings.merge(inc);
  return stores.strings.acked();
}

std::vector<Cell> empty_row(Ring r) {
  const std::string_view f = kRingColumnTypes[ring_index(r)];
  std::vector<Cell> row(f.size());
  for (std::size_t i = 0; i < f.size(); ++i) row[i] = empty_cell_for(f[i]);
  return row;
}

World::World() {
  rs.scenario_id = "SCN-GEO-TEST";
  rs.t_end_us = 120'000'000;
  rs.t_d_us = 1000;
  rs.radar.r_min_m = 1500.0;
  rs.radar.r_max_m = 149896.2;
  rs.radar.b_max_rad = sim::geo::deg_to_rad(60.0);
  rs.radar.e_max_rad = sim::geo::deg_to_rad(60.0);
  rs.radar.e_b_rad = sim::geo::deg_to_rad(15.0);
  rs.radar.alpha_f_rad = 0.0;
  rs.radar.gate_half_m = 775.0;
  ds.gui = rs.gui;
  ds.gui_epoch = 1;
  stores.reset(rs.gui, false);
}

void World::append(Ring r, const std::vector<Cell>& row) {
  stores[r].append(++seq_[ring_index(r)], row.data());
}

void World::add_dwell(Time start, std::string_view kind, TrackId track, double r_hat_m, double b_hat_rad,
                      double e_hat_rad, double gate_half_m, std::int64_t waveform) {
  std::vector<Cell> c = empty_row(Ring::DWELL);
  c[0] = cell_int(0);
  c[1] = cell_int(start);
  c[2] = cell_int(start + rs.t_d_us);
  c[6] = cell_string(token(kind));
  if (track != 0) c[7] = cell_int(track);
  c[9] = cell_int(waveform);
  c[11] = cell_float(b_hat_rad);
  c[12] = cell_float(e_hat_rad);
  c[13] = cell_float(r_hat_m);
  c[14] = cell_float(gate_half_m);
  append(Ring::DWELL, c);
}

void World::add_look(TrackId id, Time t_term, Time t_post, const Vec<3>& p, bool posterior) {
  constexpr int kTerm = dsp::column_index(Ring::LOOK, "t_term_us");
  constexpr int kKind = dsp::column_index(Ring::LOOK, "task_kind");
  constexpr int kTrack = dsp::column_index(Ring::LOOK, "track_id");
  constexpr int kPost = dsp::column_index(Ring::LOOK, "t_post_us");
  constexpr int kX = dsp::column_index(Ring::LOOK, "x_e_m");
  constexpr int kTruthTarget = dsp::column_index(Ring::LOOK, "truth_target_id");
  std::vector<Cell> c = empty_row(Ring::LOOK);
  c[0] = cell_int(0);
  c[kKind] = cell_string(token("TRACK"));
  c[kTrack] = cell_int(id);
  c[kTerm] = cell_int(t_term);
  c[kTruthTarget] = cell_int(100 + id);
  if (posterior) {
    c[kPost] = cell_int(t_post);
    for (int i = 0; i < 3; ++i) c[kX + i] = cell_float(p.v[i]);
  }
  append(Ring::LOOK, c);
}

void World::add_det(Time start, double b_rad, double e_rad, double sigma_b_rad, double sigma_e_rad,
                    std::string_view assoc, std::string_view kind, TrackId assoc_track, bool truth_false_alarm) {
  std::vector<Cell> c = empty_row(Ring::DET);
  c[0] = cell_int(0);
  c[1] = cell_uint(seq_[ring_index(Ring::DET)] + 1);
  c[2] = cell_int(start);
  c[6] = cell_string(token(kind));
  c[10] = cell_float(60000.0);
  c[14] = cell_float(e_rad);
  c[15] = cell_float(b_rad);
  c[16] = cell_float(sigma_e_rad);
  c[17] = cell_float(sigma_b_rad);
  c[23] = cell_string(token(assoc));
  if (assoc_track != 0) c[24] = cell_int(assoc_track);
  c[25] = cell_int(7);
  c[26] = cell_bool(false);
  c[27] = cell_bool(truth_false_alarm);
  c[28] = cell_int(1);
  append(Ring::DET, c);
}

void World::add_truth_record(Time t, std::int64_t target, const Vec<3>& p) {
  std::vector<Cell> c = empty_row(Ring::TRUTH);
  c[0] = cell_int(0);
  c[1] = cell_int(t);
  c[2] = cell_int(target);
  for (int i = 0; i < 3; ++i) c[3 + i] = cell_float(p.v[i]);
  for (int i = 0; i < 3; ++i) c[6 + i] = cell_float(0.0);
  append(Ring::TRUTH, c);
}

TrackRow& World::add_track(TrackId id, sim::TrackStatus status, InitPhase phase, const Vec<3>& p, const Vec<3>& v,
                           Time t_post, std::int32_t misses) {
  TrackRow t;
  t.id = id;
  t.status = status;
  t.init_phase = phase;
  t.consecutive_misses = misses;
  t.t_last_update_us = t_post;
  for (int i = 0; i < 3; ++i) {
    t.x_upd[static_cast<std::size_t>(i)] = p.v[i];
    t.x_upd[static_cast<std::size_t>(3 + i)] = v.v[i];
  }
  t.p_upd.fill(0.0);
  for (int i = 0; i < 6; ++i) t.p_upd[static_cast<std::size_t>(dsp::cov_index(i, i))] = i < 3 ? 400.0 : 25.0;
  tracks.push_back(t);
  return tracks.back();
}

TruthRow& World::add_truth(std::int64_t id, Time t, const Vec<3>& p, const Vec<3>& v) {
  TruthRow r;
  const std::vector<Cell> c = empty_row(Ring::TRUTH);
  std::copy(c.begin(), c.end(), r.cells.begin());
  r.cells[0] = cell_int(0);
  r.cells[1] = cell_int(t);
  r.cells[2] = cell_int(id);
  for (int i = 0; i < 3; ++i) {
    r.cells[static_cast<std::size_t>(3 + i)] = cell_float(p.v[i]);
    r.cells[static_cast<std::size_t>(6 + i)] = cell_float(v.v[i]);
  }
  r.state = TargetEvalState::OPEN;
  truth.push_back(r);
  return truth.back();
}

void World::set_running(JobKindCode kind, TrackId track, Time start, double r_hat_m, double b_hat_rad,
                        double e_hat_rad) {
  beam.has_running = true;
  beam.state = BeamStateCode::LOOK;
  beam.running.job.kind = kind;
  beam.running.job.track = track;
  beam.running.job.waveform = 8;
  beam.running.job.start_us = start;
  beam.running.dwells = {DwellAim{start, r_hat_m, b_hat_rad, e_hat_rad}};
  wedges.push_back(Wedge{start, r_hat_m, b_hat_rad, e_hat_rad, true});
}

ViewModel World::view(Time t_disp_us) const {
  ViewModel vm;
  vm.source = ViewSource::LIVE;
  vm.state = GuiState::RUNNING;
  vm.rs = &rs;
  vm.t_disp_us = t_disp_us;
  vm.tracks = tracks;
  vm.ended = ended;
  vm.eval_tracks = eval;
  vm.truth = truth;
  vm.unstarted = unstarted;
  vm.beam = &beam;
  vm.wedges = wedges;
  vm.stores = &stores;
  vm.selection = &ds.selection;
  vm.truth_shown = ds.truth_shown;
  vm.gui = &ds.gui;
  vm.gui_epoch = ds.gui_epoch;
  return vm;
}

std::array<double, 601> beamwidth_table() {
#if defined(GUI_GEO_HAVE_RADAR)
  using namespace sim::world::radar;
  return build_beamwidth_table(pattern_kappa(PatternVariant::BLAIR_PI), 4, 0);
#else
  std::array<double, 601> t{};
  const double theta0 = sim::geo::deg_to_rad(1.5937);
  for (std::size_t i = 0; i < t.size(); ++i) t[i] = theta0 / std::cos(static_cast<double>(i) * sim::num::kBwTableStep);
  return t;
#endif
}

bool beamwidth_is_blair() noexcept {
#if defined(GUI_GEO_HAVE_RADAR)
  return true;
#else
  return false;
#endif
}

}  // namespace geo_test
