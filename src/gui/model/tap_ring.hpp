// SPDX-License-Identifier: MIT
// Engine-side ring of the GUI tap (CH13 13.1.4) and the tap's string index table, with the increment rule of 13.3b.6:
// at a publication the rows with seq max(a_q, head_q - N_ring) + 1 .. head_q and the strings with index a_str + 1 ...
// go into the snapshot slot. Engine-thread objects; GuiTap (src/app/gui_tap.cpp) and the fake run source use them.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "gui/model/ring.hpp"
#include "gui/model/snapshot.hpp"

namespace sim::gui {

class TapRing {
 public:
  TapRing(Ring ring, std::size_t n_ring);
  Ring ring() const noexcept { return ring_; }
  int columns() const noexcept { return kRingColumns[ring_index(ring_)]; }
  std::size_t capacity() const noexcept { return n_; }
  std::uint64_t head() const noexcept { return head_; }  // seq of the last row, 0 when none

  // Appends one row (the oldest is overwritten when the ring is full) and returns its cells, each set to the empty
  // marker of its column format (kRingColumnTypes); the caller writes the columns that have values.
  Cell* append();
  // Fills inc with the rows after the acknowledged sequence number ack that are still in the ring.
  void copy_increment(std::uint64_t ack, RingIncrement& inc) const;

 private:
  Ring ring_;
  std::size_t n_;
  std::uint64_t head_ = 0;
  std::vector<Cell> cells_;  // n_ x columns, row seq s at slot (s - 1) mod n_
};

class TapStrings {
 public:
  // Index of s in the table (1, 2, ...); a string seen for the first time is added. The table never shrinks. A string
  // already in the table is found without allocating (heterogeneous look-up), so the tap's per-row cost stays free of
  // allocations once the tokens of a run have been seen.
  std::uint64_t intern(std::string_view s);
  std::uint64_t head() const noexcept { return static_cast<std::uint64_t>(items_.size()); }
  std::string_view at(std::uint64_t index) const { return items_[static_cast<std::size_t>(index - 1)]; }
  // Entries a_str + 1 ... as far as they fit into the string area (13.3b.4). False when one entry alone is larger
  // than the area (an observer failure, 13.1.3).
  bool copy_increment(std::uint64_t a_str, StringIncrement& inc) const;

 private:
  struct Hash {
    using is_transparent = void;
    std::size_t operator()(std::string_view s) const noexcept { return std::hash<std::string_view>{}(s); }
  };
  std::vector<std::string> items_;
  std::unordered_map<std::string, std::uint64_t, Hash, std::equal_to<>> index_;
};

}  // namespace sim::gui
