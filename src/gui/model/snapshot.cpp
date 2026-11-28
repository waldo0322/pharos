// SPDX-License-Identifier: MIT
#include "gui/model/snapshot.hpp"

#include <bit>
#include <cstring>

namespace sim::gui {

namespace {

class Fnv {
 public:
  void u64(std::uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
      h_ ^= (v >> (8 * i)) & 0xFFu;
      h_ *= kPrime;
    }
  }
  void i64(std::int64_t v) noexcept { u64(static_cast<std::uint64_t>(v)); }
  void f64(double v) noexcept { u64(std::bit_cast<std::uint64_t>(v)); }
  void bytes(std::string_view s) noexcept {
    u64(s.size());
    for (unsigned char c : s) {
      h_ ^= c;
      h_ *= kPrime;
    }
  }
  std::uint64_t value() const noexcept { return h_; }

 private:
  static constexpr std::uint64_t kPrime = 1099511628211ull;
  std::uint64_t h_ = 14695981039346656037ull;
};

void hash_occ(Fnv& f, const Occupancy& o) noexcept {
  f.i64(o.track_us);
  f.i64(o.init_us);
  f.i64(o.confirm_us);
  f.i64(o.search_us);
  f.i64(o.sw_us);
  f.i64(o.stop_decision_us);
  f.i64(o.reserved_us);
  f.i64(o.idle_us);
}

void hash_job(Fnv& f, const JobRow& j) noexcept {
  f.u64(j.id);
  f.u64(static_cast<std::uint64_t>(j.kind));
  f.u64(j.track);
  f.u64(static_cast<std::uint64_t>(j.state));
  f.u64(j.release_mode);
  for (Time t : {j.request_us, j.release_req_us, j.release_us, j.deadline_us, j.expiry_us, j.latest_start_us,
                 j.period_us, j.fixed_start_us, j.start_us, j.end_us}) {
    f.i64(t);
  }
  f.i64(j.k);
  f.i64(j.waveform);
  f.i64(j.exec_us);
  f.u64(j.clamped ? 1u : 0u);
  f.f64(j.weight);
  f.i64(j.search_cell);
}

void hash_header(Fnv& f, const SnapshotHeader& h) noexcept {
  f.u64(h.seq);
  f.u64(static_cast<std::uint64_t>(h.boundary));
  f.i64(h.t_us);
  f.i64(h.step_in_instant);
  f.i64(h.t_next_us);
  f.u64(static_cast<std::uint64_t>(h.run_state));
  f.u64(h.step_done_seq);
  f.u64(h.step_interrupt_seq);
  f.i64(h.speed_pm);
  f.i64(h.anchor_t_us);
  f.i64(h.anchor_w_us);
  f.i64(h.t_hold_us);
  f.i64(h.lag_w_us);
  f.i64(h.drop_us);
  f.i64(h.wall_us);
  f.u64(h.n_instants);
  f.u64(h.n_steps);
  f.u64(h.stop.has_value() ? 1u : 0u);
  if (h.stop) {
    f.i64(h.stop->t_us);
    f.u64(h.stop->code.has_value() ? 1u : 0u);
    if (h.stop->code) f.bytes(*h.stop->code);
    f.bytes(h.stop->rule);
    f.bytes(h.stop->message);
  }
}

template <class T, class Fn>
void hash_vec(Fnv& f, const std::vector<T>& v, Fn&& fn) {
  f.u64(v.size());
  for (const T& x : v) fn(x);
}

}  // namespace

std::string_view to_token(Ring r) noexcept {
  switch (r) {
    case Ring::DWELL: return "DWELL";
    case Ring::DWELL_TRUTH: return "DWELL_TRUTH";
    case Ring::DET: return "DET";
    case Ring::LOOK: return "LOOK";
    case Ring::EVENT: return "EVENT";
    case Ring::EVAL: return "EVAL";
    case Ring::TRUTH: return "TRUTH";
    case Ring::OCC: return "OCC";
  }
  return "?";
}

std::string_view to_token(Boundary b) noexcept {
  switch (b) {
    case Boundary::START: return "START";
    case Boundary::INSTANT: return "INSTANT";
    case Boundary::STEP: return "STEP";
    case Boundary::END: return "END";
  }
  return "?";
}

std::string_view to_token(RunState s) noexcept {
  switch (s) {
    case RunState::RUNNING: return "RUNNING";
    case RunState::PAUSED: return "PAUSED";
    case RunState::STEPPING: return "STEPPING";
    case RunState::FINALIZING: return "FINALIZING";
  }
  return "?";
}

std::string_view to_token(JobKindCode k) noexcept {
  switch (k) {
    case JobKindCode::TRACK: return "TRACK";
    case JobKindCode::INIT: return "INIT";
    case JobKindCode::CONFIRM: return "CONFIRM";
    case JobKindCode::SEARCH: return "SEARCH";
  }
  return "?";
}

std::string_view to_token(JobStateCode s) noexcept {
  switch (s) {
    case JobStateCode::DONE: return "DONE";
    case JobStateCode::DISCARDED: return "DISCARDED";
    case JobStateCode::CANCELLED: return "CANCELLED";
    case JobStateCode::PENDING: return "PENDING";
    case JobStateCode::RELEASED: return "RELEASED";
    case JobStateCode::RUNNING: return "RUNNING";
  }
  return "?";
}

std::string_view to_token(BeamStateCode s) noexcept {
  switch (s) {
    case BeamStateCode::FREE: return "FREE";
    case BeamStateCode::LOOK: return "LOOK";
    case BeamStateCode::OVERHEAD: return "OVERHEAD";
    case BeamStateCode::RESERVED: return "RESERVED";
  }
  return "?";
}

std::array<Cell, 9> occ_cells(const OccBin& b) noexcept {
  const Occupancy& o = b.o;
  return {cell_int(b.j),          cell_int(o.track_us),  cell_int(o.init_us),
          cell_int(o.confirm_us), cell_int(o.search_us), cell_int(o.sw_us),
          cell_int(o.stop_decision_us), cell_int(o.reserved_us), cell_int(o.idle_us)};
}

OccBin occ_from_cells(const Cell* c) noexcept {
  OccBin b;
  b.j = cell_as_int(c[0]);
  b.o.track_us = cell_as_int(c[1]);
  b.o.init_us = cell_as_int(c[2]);
  b.o.confirm_us = cell_as_int(c[3]);
  b.o.search_us = cell_as_int(c[4]);
  b.o.sw_us = cell_as_int(c[5]);
  b.o.stop_decision_us = cell_as_int(c[6]);
  b.o.reserved_us = cell_as_int(c[7]);
  b.o.idle_us = cell_as_int(c[8]);
  return b;
}

std::uint64_t snapshot_checksum(const Snapshot& s) noexcept {
  Fnv f;
  hash_header(f, s.head);
  // beam and jobs
  const BeamSnapshot& b = s.beam;
  f.u64(static_cast<std::uint64_t>(b.state));
  f.i64(b.busy_until_us);
  f.u64(b.has_running ? 1u : 0u);
  if (b.has_running) {
    hash_job(f, b.running.job);
    f.i64(b.running.first_dwell_us);
    f.f64(b.running.threshold_lin);
    hash_vec(f, b.running.dwells, [&f](const DwellAim& d) {
      f.i64(d.start_us);
      f.f64(d.r_hat_m);
      f.f64(d.b_hat_rad);
      f.f64(d.e_hat_rad);
    });
  }
  f.i64(b.pending_overhead_us);
  f.i64(b.next_block_start_us);
  hash_occ(f, b.occupancy);
  f.f64(b.u_nom);
  hash_vec(f, s.unstarted, [&f](const JobRow& j) { hash_job(f, j); });
  // tracks and truth
  hash_vec(f, s.tracks, [&f](const TrackRow& t) {
    f.u64(t.id);
    f.u64(static_cast<std::uint64_t>(t.status));
    f.u64(static_cast<std::uint64_t>(t.init_phase));
    f.i64(t.t_created_us);
    f.i64(t.t_confirmed_us);
    f.f64(t.p_exist);
    f.i64(t.consecutive_misses);
    f.i64(t.n_looks);
    f.i64(t.n_hits);
    f.i64(t.n_opp);
    f.i64(t.t_last_look_us);
    f.i64(t.t_last_update_us);
    for (double x : t.x_upd) f.f64(x);
    for (double x : t.p_upd) f.f64(x);
    for (double x : t.mu) f.f64(x);
    f.f64(t.nis_last);
    f.i64(t.nis_dim);
    f.i64(t.k_decl);
    f.u64(t.has_pending ? 1u : 0u);
    f.i64(t.pending.release_us);
    f.i64(t.pending.deadline_us);
    f.i64(t.pending.k);
    f.bytes(std::string_view(t.cls.name, std::strlen(t.cls.name)));
  });
  hash_vec(f, s.ended, [&f](const EndedTrackRow& e) {
    f.u64(e.id);
    f.i64(e.t_us);
    f.u64(e.event);
    f.u64(e.reason);
    for (double x : e.p_last) f.f64(x);
  });
  hash_vec(f, s.eval_tracks, [&f](const EvalTrackRow& e) {
    f.u64(e.id);
    f.i64(e.target_id);
    f.u64(e.f1_lost ? 1u : 0u);
    f.i64(e.t_f1_us);
    f.u64(e.misassoc ? 1u : 0u);
  });
  hash_vec(f, s.truth, [&f](const TruthRow& t) {
    for (Cell c : t.cells) f.u64(c);
    f.u64(static_cast<std::uint64_t>(t.state));
    f.u64(t.cause);
    f.i64(t.t_in_us);
  });
  const Counters& c = s.counters;
  hash_vec(f, c.counts, [&f](const CounterRow& r) {
    f.u64(r.name);
    f.i64(r.value);
  });
  f.i64(c.deadline_misses);
  hash_vec(f, c.warnings, [&f](const CounterRow& r) {
    f.u64(r.name);
    f.i64(r.value);
  });
  hash_vec(f, c.plugin_counters, [&f](const PluginCounterRow& r) {
    f.i64(r.plugin);
    f.u64(r.name);
    f.f64(r.sum);
  });
  // ring increments
  for (std::size_t q = 0; q < kRingCount; ++q) {
    const RingIncrement& r = s.rings[q];
    f.u64(r.first_seq);
    f.u64(r.n_rows);
    const std::size_t n = static_cast<std::size_t>(r.n_rows) * static_cast<std::size_t>(kRingColumns[q]);
    for (std::size_t i = 0; i < n && i < r.cells.size(); ++i) f.u64(r.cells[i]);
    f.u64(s.ring_head[q]);
  }
  // strings
  f.u64(s.strings.entries.size());
  for (const StringEntry& e : s.strings.entries) {
    f.u64(e.index);
    f.bytes(std::string_view(s.strings.bytes).substr(e.offset, e.size));
  }
  f.u64(s.strings.str_head);
  // open occupancy bins
  hash_vec(f, s.occ_open, [&f](const OccBin& o) {
    f.i64(o.j);
    hash_occ(f, o.o);
  });
  return f.value();
}

void reserve_slot(Snapshot& s, const GuiParams& p) {
  for (std::size_t q = 0; q < kRingCount; ++q) {
    const auto n = static_cast<std::size_t>(ring_size(p, static_cast<Ring>(q)));
    s.rings[q].cells.reserve(n * static_cast<std::size_t>(kRingColumns[q]));
    s.rings[q].first_seq = 0;
    s.rings[q].n_rows = 0;
    s.rings[q].cells.clear();
  }
  s.strings.bytes.reserve(kStringAreaBytes);
  s.strings.entries.reserve(kStringAreaBytes / 64);
}

std::string check_snapshot(const Snapshot& s) {
  const SnapshotHeader& h = s.head;
  if (h.seq == 0) return "header: seq 0";
  if (h.boundary == Boundary::END && h.run_state != RunState::FINALIZING) return "header: END without FINALIZING";
  if (h.boundary != Boundary::END && h.run_state == RunState::FINALIZING) return "header: FINALIZING before END";
  if (h.boundary == Boundary::STEP && h.t_us < 0) return "header: STEP without an instant";
  if (h.t_next_us >= 0 && h.t_us >= 0 && h.boundary != Boundary::STEP && h.t_next_us <= h.t_us) {
    return "header: t_next_us not after t_us";
  }
  if (h.speed_pm < 0) return "header: negative speed";
  if (h.run_static == nullptr) return "header: no RunStatic";
  for (std::size_t i = 1; i < s.tracks.size(); ++i) {
    if (s.tracks[i - 1].id >= s.tracks[i].id) return "tracks: not in ascending TrackId order";
  }
  for (std::size_t i = 1; i < s.unstarted.size(); ++i) {
    if (s.unstarted[i - 1].id >= s.unstarted[i].id) return "unstarted: not in ascending JobId order";
  }
  for (const JobRow& j : s.unstarted) {
    if (j.state != JobStateCode::PENDING && j.state != JobStateCode::RELEASED) return "unstarted: job not PENDING or RELEASED";
  }
  if (s.beam.has_running && s.beam.running.job.state != JobStateCode::RUNNING) return "beam: running job not RUNNING";
  for (std::size_t i = 1; i < s.eval_tracks.size(); ++i) {
    if (s.eval_tracks[i - 1].id >= s.eval_tracks[i].id) return "eval_tracks: not in ascending TrackId order";
  }
  for (std::size_t i = 1; i < s.truth.size(); ++i) {
    if (cell_as_int(s.truth[i - 1].cells[2]) >= cell_as_int(s.truth[i].cells[2])) return "truth: not in TargetId order";
  }
  for (std::size_t i = 1; i < s.occ_open.size(); ++i) {
    if (s.occ_open[i - 1].j + 1 != s.occ_open[i].j) return "occ_open: bins not consecutive";
  }
  for (std::size_t q = 0; q < kRingCount; ++q) {
    const RingIncrement& r = s.rings[q];
    const std::size_t want = static_cast<std::size_t>(r.n_rows) * static_cast<std::size_t>(kRingColumns[q]);
    if (r.cells.size() != want) return std::string("ring ") + std::string(to_token(static_cast<Ring>(q))) + ": cell count";
    if (r.n_rows == 0) continue;
    if (r.first_seq == 0) return std::string("ring ") + std::string(to_token(static_cast<Ring>(q))) + ": first_seq 0";
    if (r.first_seq + r.n_rows - 1 != s.ring_head[q]) {
      return std::string("ring ") + std::string(to_token(static_cast<Ring>(q))) + ": increment does not end at head";
    }
  }
  std::uint64_t bytes = 0;
  for (std::size_t i = 0; i < s.strings.entries.size(); ++i) {
    const StringEntry& e = s.strings.entries[i];
    if (i > 0 && e.index != s.strings.entries[i - 1].index + 1) return "strings: indices not consecutive";
    if (static_cast<std::size_t>(e.offset) + e.size > s.strings.bytes.size()) return "strings: entry out of range";
    if (e.index > s.strings.str_head) return "strings: index above str_head";
    bytes += kStringEntryOverheadBytes + e.size;
  }
  if (bytes > kStringAreaBytes) return "strings: area overflow";
  return {};
}

SlotBudget slot_budget(const GuiParams& p, std::uint64_t n_tracks, std::uint64_t n_truth, std::uint64_t n_jobs,
                       std::uint64_t header_b, std::uint64_t track_b, std::uint64_t truth_b, std::uint64_t job_b) {
  SlotBudget b;
  for (std::size_t q = 0; q < kRingCount; ++q) {
    b.ring_bytes += static_cast<std::uint64_t>(ring_size(p, static_cast<Ring>(q))) *
                    static_cast<std::uint64_t>(kRingColumns[q]) * sizeof(Cell);
  }
  b.string_bytes = kStringAreaBytes;
  b.static_bytes = header_b + n_tracks * track_b + n_truth * truth_b + n_jobs * job_b;
  b.slot_bytes = b.static_bytes + b.ring_bytes + b.string_bytes;
  return b;
}

}  // namespace sim::gui
