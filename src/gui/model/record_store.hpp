// SPDX-License-Identifier: MIT
// Render-side record stores of CH13 13.3b.6: one store per GUI tap ring, filled from the ring increments of the
// snapshots in sequence order, with the render-side missed-record count, the GuiParams history cap ("store start time"
// once the cap drops rows) and the string table with its acknowledged index a_str. Replay (13.2.15) loads run-folder
// CSV rows into the same store type without a cap, so that row-based drawing code is shared.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gui/model/gui_params.hpp"
#include "gui/model/ring.hpp"
#include "gui/model/snapshot.hpp"

namespace sim::gui {

class RecordStore {
 public:
  RecordStore() = default;
  void reset(Ring ring, std::size_t cap_rows);  // cap 0 = no cap (OCC, replay)

  Ring ring() const noexcept { return ring_; }
  int columns() const noexcept { return kRingColumns[ring_index(ring_)]; }
  std::size_t size() const noexcept { return size_; }        // rows kept, oldest first
  const Cell* row(std::size_t i) const noexcept {
    const std::size_t s = slot(i);
    return pages_[s / kPageRows].cells.data() + (s % kPageRows) * static_cast<std::size_t>(columns());
  }
  std::uint64_t seq(std::size_t i) const noexcept {
    const std::size_t s = slot(i);
    return pages_[s / kPageRows].seqs[s % kPageRows];
  }
  // Time column (kRingTimeColumn) of the oldest kept row: the "store start time" of 13.3b.6 (OCC: the bin number).
  std::optional<std::int64_t> first_time() const noexcept;

  std::uint64_t last_seq() const noexcept { return last_seq_; }  // the acknowledged sequence number a_q
  std::uint64_t received() const noexcept { return received_; }
  std::uint64_t missed() const noexcept { return missed_; }      // lost to ring overflow before the render got them
  std::uint64_t dropped() const noexcept { return dropped_; }    // dropped by the cap (oldest first)
  // Identifies the run whose rows the store holds: every reset gives a number that no store had before. An index over
  // the rows starts again when it changes.
  std::uint64_t generation() const noexcept { return generation_; }

  // Adds the rows of inc that are newer than last_seq(). Rows already kept are skipped; a gap between last_seq() and
  // the first new row is counted as missed (13.3b.6). Returns the number of rows added.
  std::size_t merge(const RingIncrement& inc);
  // One row with an explicit sequence number (replay loading, tests).
  void append(std::uint64_t seq, const Cell* cells);

 private:
  // Rows are kept in pages that never move, so a store that grows copies nothing it already holds.
  static constexpr std::size_t kPageRows = 1024;
  struct Page {
    std::vector<Cell> cells;          // kPageRows rows; fewer in the last page of a capped store
    std::vector<std::uint64_t> seqs;  // one sequence number per row
  };
  std::size_t slot(std::size_t i) const noexcept { return (start_ + i) % capacity_; }
  void grow();
  static std::uint64_t next_generation() noexcept;

  Ring ring_ = Ring::DWELL;
  std::uint64_t generation_ = next_generation();
  std::size_t cap_ = 0;
  std::vector<Page> pages_;
  std::size_t capacity_ = 0;  // rows the pages hold
  std::size_t start_ = 0;
  std::size_t size_ = 0;
  std::uint64_t last_seq_ = 0;
  std::uint64_t received_ = 0;
  std::uint64_t missed_ = 0;
  std::uint64_t dropped_ = 0;
};

class StringTable {
 public:
  void clear() {
    items_.clear();
    closed_ = false;
  }
  // Once the last publication has been read, a missing name cannot arrive in a later frame.
  void close() noexcept { closed_ = true; }
  bool closed() const noexcept { return closed_; }
  // Adds entries in index order; returns false if an entry would leave a gap (never happens with 13.3b.6 increments).
  bool merge(const StringIncrement& inc);
  std::uint64_t acked() const noexcept { return static_cast<std::uint64_t>(items_.size()); }  // a_str
  bool has(Cell index) const noexcept { return index >= 1 && index <= items_.size(); }
  // The string of a cell, or "?" if its index is missing (13.3b.6; such a cell cannot be copied).
  std::string_view text(Cell index) const noexcept;

 private:
  std::vector<std::string> items_;
  bool closed_ = false;
};

struct RecordStores {
  std::array<RecordStore, kRingCount> rings;
  StringTable strings;
  // Replay of a stopped run: the finished look that the stop left without a looks.csv row (CH12 12.5.1), as one row of
  // LOOK cells. The cells that its events and dwells do not give are empty. No cells: there is no such look.
  std::vector<Cell> ended_look;

  void reset(const GuiParams& p, bool capped);  // capped = live (GuiParams history), false = replay
  const RecordStore& operator[](Ring r) const noexcept { return rings[ring_index(r)]; }
  RecordStore& operator[](Ring r) noexcept { return rings[ring_index(r)]; }
  std::uint64_t missed_total() const noexcept;  // missing records summed over all rings (13.3b.6)
};

}  // namespace sim::gui
