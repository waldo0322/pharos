// SPDX-License-Identifier: MIT
// Per-track index of the LOOK record store (looks.csv rows, 13.1.4): the DONE rows of every track in record order with
// their end_us. TRACKS reads p_exist, the P_D estimate, the policy relative deadline, the aim errors and the manoeuvre
// acceleration from "the last look" of a track (13.2.8); the replay source of the same columns is "the last DONE row
// with end_us <= t" (13.2.15 table). One rule serves both: last_done(id, t_disp). Live, every kept row ended at or
// before t_last <= t_disp, so the rule gives the last row that arrived.
//
// The index is built once per row (13.5.2: never scan a store per frame) and keeps sequence numbers, not positions,
// so rows the store drops at its cap simply stop being found.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <pharos/types.hpp>

#include "gui/display/ring_columns.hpp"
#include "gui/model/record_store.hpp"

namespace sim::gui::tables {

// looks.csv columns (CH12 12.5.2) the table screens read, as cell indices of the LOOK ring element.
namespace look_col {
using display::column_index;
inline constexpr int kTrack = column_index(Ring::LOOK, "track_id");
inline constexpr int kJobState = column_index(Ring::LOOK, "job_state");
inline constexpr int kStart = column_index(Ring::LOOK, "start_us");
inline constexpr int kEnd = column_index(Ring::LOOK, "end_us");
inline constexpr int kRelDeadline = column_index(Ring::LOOK, "rel_deadline_us");
inline constexpr int kNis = column_index(Ring::LOOK, "nis");
inline constexpr int kXe = column_index(Ring::LOOK, "x_e_m");
inline constexpr int kXn = column_index(Ring::LOOK, "x_n_m");
inline constexpr int kXu = column_index(Ring::LOOK, "x_u_m");
inline constexpr int kVe = column_index(Ring::LOOK, "v_e_mps");
inline constexpr int kVn = column_index(Ring::LOOK, "v_n_mps");
inline constexpr int kVu = column_index(Ring::LOOK, "v_u_mps");
inline constexpr int kPExist = column_index(Ring::LOOK, "p_exist");
inline constexpr int kPdHat = column_index(Ring::LOOK, "pd_hat_used");
inline constexpr int kConsMiss = column_index(Ring::LOOK, "cons_miss");
inline constexpr int kTruthTarget = column_index(Ring::LOOK, "truth_target_id");
inline constexpr int kAimErrBBw = column_index(Ring::LOOK, "aim_err_b_bw");
inline constexpr int kAimErrEBw = column_index(Ring::LOOK, "aim_err_e_bw");
inline constexpr int kTruthAccel = column_index(Ring::LOOK, "truth_a_mps2");
inline constexpr int kF1Lost = column_index(Ring::LOOK, "f1_lost");
static_assert(kTrack >= 0 && kJobState >= 0 && kEnd >= 0 && kRelDeadline >= 0 && kPExist >= 0 && kPdHat >= 0 &&
              kAimErrBBw >= 0 && kAimErrEBw >= 0 && kTruthAccel >= 0 && kF1Lost >= 0 && kVu >= 0);
}  // namespace look_col

class LookIndex {
 public:
  void clear();
  // Indexes the rows of looks that arrived since the last call. A different store object, or a store whose received
  // count, last sequence number or oldest kept sequence number went back (a new run, a replay load), restarts the
  // index. A row whose job_state string has not arrived yet (13.3b.6 "?") is not a DONE row.
  void update(const RecordStore& looks, const StringTable& strings);
  // The last DONE row of track id with end_us <= t that looks still keeps, or nullptr.
  const Cell* last_done(const RecordStore& looks, TrackId id, Time t) const;
  std::size_t indexed_rows() const noexcept { return n_indexed_; }

 private:
  struct Entry {
    Time end_us;
    std::uint64_t seq;
  };
  std::vector<std::vector<Entry>> by_track_;  // index: TrackId (1, 2, ...); entries in record order
  const RecordStore* store_ = nullptr;
  std::uint64_t last_seq_ = 0;
  std::uint64_t received_ = 0;
  std::uint64_t first_seq_ = 0;
  std::size_t n_indexed_ = 0;
};

}  // namespace sim::gui::tables
