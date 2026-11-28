// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/app/occupancy.hpp (sim_app). The occupancy bins of CH13 13.2.9 (EQ-13-005): the beam time of each kind of the
// CH08 EQ-08-038 partition counted exactly, in integer us, per simulation-time bin B_j = [j Delta_u, (j + 1) Delta_u).
// One function set serves both producers named by the spec: the engine-side GUI tap (13.1.4 table (2): insert at
// every row, close at publication, open bins in every snapshot) and the replay, which builds the bins of a run folder
// from its rows (13.2.15). The render thread draws the bins it receives and never computes them.
//
// Protocol (13.2.9): bins close only at instant-boundary publications; a STEP publication right after LOOK_END would
// close a bin before the look's row arrives:
//   insert_look / insert_stop / insert_block   when the looks.csv row, STOP_START row, BLOCK_START row arrives
//   close_ready(t_last, running, out)          at an instant-boundary publication (START, INSTANT); never at STEP
//   open_bins(t_c, running, out)               at every publication, after close_ready
//   close_all(t_c, running, out)               at the END publication: t_c = T_end after SCENARIO_END, t_last
//                                              after Stop; a running look is cut at t_c
// t_last and t_c never decrease between calls. Replay: reset, insert every row, close_all(T_end or run.stop t_last).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>
#include <pharos/types.hpp>

namespace sim::app {

// The kinds of CH08 EQ-08-038 in the order of the OCC element (CH13 13.1.4: bin number, then O_track, O_init,
// O_confirm, O_search, O_sw, O_stop_decision, O_reserved, O_idle).
enum class OccKind : std::uint8_t { TRACK, INIT, CONFIRM, SEARCH, SW, STOP_DECISION, RESERVED };
inline constexpr std::size_t kOccKindCount = 7;
inline constexpr std::size_t kOccIdle = 7;        // index of O_idle in OccBinValues::o
inline constexpr std::size_t kOccValueCount = 8;  // the seven kinds and idle

constexpr std::size_t occ_index(OccKind k) noexcept { return static_cast<std::size_t>(k); }

struct OccBinValues {
  std::int64_t j = 0;                          // bin number
  std::array<Time, kOccValueCount> o{};        // us of each kind, then O_idle = |B_j| - sum of the kinds
  // |B_j|: the bin width after the cut at min(T_end, t_c); the eight values always add up to it.
  Time width_us() const noexcept;
  friend bool operator==(const OccBinValues&, const OccBinValues&) = default;
};

// Look kinds of the record codes (CH12 task_kind).
constexpr OccKind occ_kind_of(plugin::JobKind k) noexcept {
  switch (k) {
    case plugin::JobKind::TRACK: return OccKind::TRACK;
    case plugin::JobKind::INIT: return OccKind::INIT;
    case plugin::JobKind::CONFIRM: return OccKind::CONFIRM;
    case plugin::JobKind::SEARCH: return OccKind::SEARCH;
  }
  return OccKind::TRACK;
}
// From the CSV token task_kind TRACK, INIT, CONFIRM, SEARCH (looks.csv); nullopt for any other token.
std::optional<OccKind> occ_look_kind_of_token(std::string_view task_kind) noexcept;
// True for the STOP_START reason of the one stop kind, DECISION (events.csv, CH12 12.3.2).
bool occ_decision_stop_token(std::string_view stop_reason) noexcept;

// The look that is running at a publication (EngineReadView::timeline().running(); replay: the LOOK_START of a look
// that has no looks.csv row).
struct OccRunningLook {
  OccKind kind = OccKind::TRACK;  // TRACK, INIT, CONFIRM or SEARCH
  Time start_us = 0;              // s_J; its first t_sw goes to sw
};

class OccupancyBins {
 public:
  OccupancyBins() = default;
  OccupancyBins(Time bin_us, Time t_end_us, Time t_sw_us) { reset(bin_us, t_end_us, t_sw_us); }
  // bin_us = gui.util_bin_us (> 0), t_end_us = T_end, t_sw_us = t_sw of the run.
  void reset(Time bin_us, Time t_end_us, Time t_sw_us);

  // [s, e) as kind k, cut to [0, T_end). A part that falls in a bin that is already closed is not counted (closed bins
  // never change) and is added to late_us(); with the protocol above this never happens.
  void insert(OccKind k, Time s_us, Time e_us);
  // A looks.csv row (13.2.9 interval insertion): [start, start + t_sw) as sw, [start + t_sw, end) as the look kind.
  void insert_look(OccKind look_kind, Time start_us, Time end_us);
  // The STOP_START row of a DECISION stop (end = i1) and the BLOCK_START row (end = i2), inserted when it arrives.
  void insert_stop(Time start_us, Time end_us) { insert(OccKind::STOP_DECISION, start_us, end_us); }
  void insert_block(Time start_us, Time end_us) { insert(OccKind::RESERVED, start_us, end_us); }

  // Closes the bins j, in number order, with t_last >= (j + 1) Delta_u that no running look overlaps, and appends them
  // to out (the OCC ring elements of this publication). Returns the number closed.
  std::size_t close_ready(Time t_last, const std::optional<OccRunningLook>& running, std::vector<OccBinValues>& out);
  // The open bins of a snapshot: from the lowest bin not closed to bin floor(t_c / Delta_u), with B_j cut at t_c and
  // the running look's part [s, t_c) added to these copies only (its row adds the whole interval later). out is
  // cleared first. SPEC-GAP: 13.2.9 says "up to bin floor(t_c / Delta_u)"; a bin starting at or after T_end is empty
  // and never closes, so it is left out.
  void open_bins(Time t_c, const std::optional<OccRunningLook>& running, std::vector<OccBinValues>& out);
  // Run end: closes every remaining bin with B_j cut at min(T_end, t_c); a running look's interval is inserted up to
  // t_c because its row never comes. Further inserts and closes do nothing. Returns the number closed.
  std::size_t close_all(Time t_c, const std::optional<OccRunningLook>& running, std::vector<OccBinValues>& out);

  Time bin_us() const noexcept { return bin_us_; }
  Time t_end_us() const noexcept { return t_end_us_; }
  std::int64_t lowest_open() const noexcept { return low_; }  // number of the lowest bin not closed
  bool finished() const noexcept { return finished_; }
  Time late_us() const noexcept { return late_us_; }

 private:
  struct Piece {
    OccKind kind;
    Time s, e;
  };
  using Sums = std::array<Time, kOccKindCount>;

  void advance(Time t_c);                      // raises the horizon and drops the pieces that end before it
  Sums& sums_of(std::int64_t j);               // full-bin sums of bin j >= low_ (grows the deque)
  OccBinValues values(std::int64_t j, Time t_c) const;   // bin j cut at t_c, without a running look
  static void add_running(OccBinValues& b, Time lo, Time hi, const OccRunningLook& r, Time t_sw, Time t_c);

  Time bin_us_ = 1;
  Time t_end_us_ = 0;
  Time t_sw_us_ = 0;
  std::int64_t low_ = 0;          // bins below are closed
  std::deque<Sums> sums_;         // bins low_, low_ + 1, ...: every inserted part inside the bin (cut at T_end)
  std::vector<Piece> tail_;       // inserted intervals that end after the horizon: their parts beyond t_c are taken
                                  // off an open bin (B_j is cut at t_c)
  Time horizon_ = 0;              // largest t_c (t_last) seen
  Time late_us_ = 0;
  bool finished_ = false;
};

}  // namespace sim::app
