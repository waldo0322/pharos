// SPDX-License-Identifier: MIT
#include "gui/model/view_model.hpp"

#include <algorithm>

#include "gui/model/pacing.hpp"

namespace sim::gui {

bool Selection::has_track(TrackId id) const noexcept {
  return std::find(tracks.begin(), tracks.end(), id) != tracks.end();
}

bool Selection::has_target(std::int64_t id) const noexcept {
  return std::find(targets.begin(), targets.end(), id) != targets.end();
}

void DisplayState::apply_gui(const GuiParams& p) {
  gui = p;
  speed_pm = p.pacing_speed_permille;
  truth_shown = p.truth_show;
  ++gui_epoch;
}

void DisplayState::into(ViewModel& vm) const {
  vm.selection = &selection;
  vm.truth_shown = truth_shown;
  vm.gui = &gui;
  vm.gui_epoch = gui_epoch;
  vm.seek_us = seek_us;
  vm.seek_epoch = seek_epoch;
}

Time display_time(const SnapshotHeader& h, std::int64_t w, Time t_end) {
  const Time t_n = h.t_next_us >= 0 ? h.t_next_us : t_end;
  switch (h.run_state) {
    case RunState::RUNNING: {
      if (h.speed_pm <= 0) return h.t_us;
      pacing::Anchor a{h.anchor_t_us, h.anchor_w_us};
      pacing::rebase(a, h.speed_pm, w);
      return pacing::t_disp_running(pacing::horizon(a, h.speed_pm, w), h.t_us, t_n);
    }
    case RunState::PAUSED: return h.t_hold_us;
    case RunState::STEPPING: return std::max(h.t_hold_us, h.t_us);
    case RunState::FINALIZING:
      // 13.3b.2: the END snapshot of a run that reached SCENARIO_END holds the tables after the SCENARIO_END handler
      // while its t_us is t_last; it is shown at T_end, where replay shows the same tables. A stopped run (stop set)
      // stays at t_last.
      return h.boundary == Boundary::END && !h.stop ? t_end : h.t_us;
  }
  return h.t_us;
}

void LiveViewBuilder::build_wedges(const Snapshot& snap, const RecordStores& stores, std::int64_t n_w) {
  wedges_.clear();
  const RecordStore& dw = stores[Ring::DWELL];
  // 13.2.5: the last N_w dwells by start, the running look's started dwells included. The kept list is N_w long
  // whatever the store holds (a store shorter than N_w must not push a stored dwell out for a started one).
  const auto keep = static_cast<std::size_t>(std::max<std::int64_t>(n_w, 0));
  const std::size_t n = std::min(dw.size(), keep);
  Time last_start = -1;
  for (std::size_t i = dw.size() - n; i < dw.size(); ++i) {
    const Cell* r = dw.row(i);
    Wedge w;
    w.t_us = cell_as_int(r[kDwellColStart]);
    w.b_hat_rad = cell_as_float(r[kDwellColBHat]);
    w.e_hat_rad = cell_as_float(r[kDwellColEHat]);
    w.r_hat_m = cell_as_float(r[kDwellColRHat]);
    if (const Cell end = r[kDwellColEnd]; !cell_empty(end)) w.dwell_us = cell_as_int(end) - w.t_us;
    last_start = std::max(last_start, w.t_us);
    wedges_.push_back(w);
  }
  if (snap.beam.has_running) {  // started dwells whose rows have not arrived yet (13.2.5)
    const Time dwell_us = job_dwell_us(snap.beam.running.job, snap.head.run_static->t_sw_us);
    for (const DwellAim& d : snap.beam.running.dwells) {
      if (d.start_us <= last_start) continue;
      wedges_.push_back(Wedge{d.start_us, d.r_hat_m, d.b_hat_rad, d.e_hat_rad, true, {}, dwell_us});
    }
  }
  std::stable_sort(wedges_.begin(), wedges_.end(), [](const Wedge& a, const Wedge& b) { return a.t_us < b.t_us; });
  if (wedges_.size() > keep) wedges_.erase(wedges_.begin(), wedges_.end() - static_cast<std::ptrdiff_t>(keep));
}

void LiveViewBuilder::build(ViewModel& vm, const Snapshot* snap, const RecordStores& stores, bool display_failed,
                            std::int64_t w, const DisplayState& ds, GuiState state) {
  vm = ViewModel{};
  vm.state = state;
  vm.wall_us = w;
  ds.into(vm);
  vm.display_failed = display_failed;
  vm.stores = &stores;
  if (snap == nullptr || snap->head.run_static == nullptr) return;
  vm.source = ViewSource::LIVE;
  vm.rs = snap->head.run_static;
  vm.head = &snap->head;
  vm.seq = snap->head.seq;
  // A run that failed can lack the END snapshot. Its view stays at the time of the last one.
  const bool over = state == GuiState::FINISHED || state == GuiState::ABORTED;
  vm.t_disp_us = over && snap->head.boundary != Boundary::END ? snap->head.t_us
                                                              : display_time(snap->head, w, vm.rs->t_end_us);
  vm.tracks = snap->tracks;
  vm.ended = snap->ended;
  vm.eval_tracks = snap->eval_tracks;
  vm.truth = snap->truth;
  vm.unstarted = snap->unstarted;
  vm.beam = &snap->beam;
  vm.counters = &snap->counters;
  vm.occ_open = snap->occ_open;
  build_wedges(*snap, stores, ds.gui.ppi_wedge_count);
  vm.wedges = wedges_;
}

}  // namespace sim::gui
