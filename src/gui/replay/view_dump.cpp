// SPDX-License-Identifier: MIT
#include "gui/replay/view_dump.hpp"

#include <bit>
#include <cmath>
#include <limits>
#include <unordered_map>

#include "core/records/log_columns.hpp"

namespace sim::gui::replay {

namespace cols = core::records::cols;

namespace {

template <class C>
constexpr std::size_t ix(C c) noexcept {
  return static_cast<std::size_t>(c.no) - 1;
}

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

double real_or_nan(Cell c) noexcept { return cell_empty(c) ? kNaN : cell_as_float(c); }

}  // namespace

bool same_real(double a, double b) noexcept {
  if (std::isnan(a) || std::isnan(b)) return std::isnan(a) && std::isnan(b);
  return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b) || (a == 0.0 && b == 0.0);
}

ViewDump dump_view(const ViewModel& vm) {
  ViewDump d;
  d.t_disp_us = vm.t_disp_us;
  const Time t = vm.t_disp_us;

  // Last own DONE look row per live track, newest first through the LOOK store.
  std::unordered_map<TrackId, const Cell*> last_row;
  for (const TrackRow& r : vm.tracks) last_row.emplace(r.id, nullptr);
  if (vm.stores != nullptr && !last_row.empty()) {
    const RecordStore& looks = (*vm.stores)[Ring::LOOK];
    const StringTable& s = vm.stores->strings;
    std::size_t open = last_row.size();
    for (std::size_t i = looks.size(); i > 0 && open > 0; --i) {
      const Cell* c = looks.row(i - 1);
      const Cell tr = c[ix(cols::looks::track_id)];
      const Cell end = c[ix(cols::looks::end_us)];
      if (cell_empty(tr) || cell_empty(end) || cell_as_int(end) > t) continue;
      const auto it = last_row.find(static_cast<TrackId>(cell_as_int(tr)));
      if (it == last_row.end() || it->second != nullptr) continue;
      if (s.text(c[ix(cols::looks::job_state)]) != "DONE" || s.text(c[ix(cols::looks::task_kind)]) == "SEARCH") continue;
      it->second = c;
      --open;
    }
  }
  for (const TrackRow& r : vm.tracks) {
    DumpTrack k;
    k.id = r.id;
    k.status = r.status;
    k.x_upd = r.x_upd;
    k.p_upd = r.p_upd;
    k.p_exist = kNaN;
    k.pd_hat = kNaN;
    if (const Cell* c = last_row[r.id]; c != nullptr) {
      k.p_exist = real_or_nan(c[ix(cols::looks::p_exist)]);
      k.pd_hat = real_or_nan(c[ix(cols::looks::pd_hat_used)]);
      if (const Cell m = c[ix(cols::looks::cons_miss)]; !cell_empty(m)) k.cons_miss = cell_as_int(m);
    }
    d.tracks.push_back(k);
  }
  for (const JobRow& j : vm.unstarted) d.jobs.push_back(DumpJob{j.id, j.release_us, j.deadline_us, j.k, j.state});
  if (vm.beam != nullptr) {
    d.beam.state = vm.beam->state;
    if (vm.beam->has_running) d.beam.running_job_id = vm.beam->running.job.id;
  }
  for (const Wedge& w : vm.wedges) d.wedges.push_back(DumpWedge{w.t_us, w.r_hat_m, w.b_hat_rad, w.e_hat_rad});
  if (vm.truth_shown) {
    for (const TruthRow& g : vm.truth) {
      d.truth.push_back(DumpTruth{cell_as_int(g.cells[ix(cols::truth::target_id)]), cell_as_int(g.cells[ix(cols::truth::t_us)]),
                                  {cell_as_float(g.cells[ix(cols::truth::p_e_m)]), cell_as_float(g.cells[ix(cols::truth::p_e_m) + 1]),
                                   cell_as_float(g.cells[ix(cols::truth::p_e_m) + 2])}});
    }
  }
  return d;
}

}  // namespace sim::gui::replay
