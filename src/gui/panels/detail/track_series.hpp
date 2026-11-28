// SPDX-License-Identifier: MIT
// Decoded plot series of one track in one TARGET-DETAIL window (CH13 13.2.11). Built from the track's index entries
// (history_index.hpp) as rows arrive, so each record row is decoded once; points of rows the store dropped at its cap
// are removed again, so the plots never show more history than the stores keep (13.3b.6 retention start time).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>

#include <pharos/types.hpp>

#include "gui/model/record_store.hpp"
#include "gui/panels/detail/detail_plots.hpp"
#include "gui/panels/detail/history_index.hpp"

namespace sim::gui::detail {

struct Point {
  Time t_us = 0;            // row time (LOOK t_term_us, DWELL_TRUTH start_us)
  double y = 0.0;           // plotted value (after the series transform)
  std::uint64_t seq = 0;    // store sequence number of the row
  std::int16_t column = 0;  // cell behind the point (Ctrl+C), -1 for the derived look length
  std::int16_t aux = 0;     // NIS: nis_dim; DWELL_STAT: dwell index i
};

class TrackSeries {
 public:
  // target != 0: the window of that target in the analyst view; its truth-derived series take only rows bound to that
  // target (looks.csv / dwells.csv truth_target_id). target == 0: a track window; dwells.csv rows are taken when they
  // carry the track's bound target (truth_bound = 1).
  TrackSeries(TrackId track, std::int64_t target) : track_(track), target_(target) {}

  // Decodes the index entries added since the last call and removes points of rows the stores dropped.
  void extend(const RecordStores& stores, const TrackHistory& history);

  TrackId track() const noexcept { return track_; }
  std::int64_t target() const noexcept { return target_; }
  const std::deque<Point>& points(SeriesId s) const noexcept { return points_[static_cast<std::size_t>(s)]; }
  // Bit m set when a NIS point of measurement dimension m was decoded (m < 32).
  std::uint32_t nis_dims() const noexcept { return nis_dims_; }

 private:
  bool add_look(const Cell* row, std::uint64_t seq, const StringTable& strings);
  void add_dwell(const Cell* row, std::uint64_t seq);
  void push(SeriesId s, Time t, double y, std::uint64_t seq, int column, int aux = 0);
  void prune(Ring r, std::uint64_t first_kept);

  TrackId track_;
  std::int64_t target_;
  std::uint64_t looks_done_ = 0;   // index entries consumed, counted from the first entry ever (pruned included)
  std::uint64_t dwells_done_ = 0;
  std::uint32_t nis_dims_ = 0;
  std::array<std::deque<Point>, kSeriesCount> points_{};
};

}  // namespace sim::gui::detail
