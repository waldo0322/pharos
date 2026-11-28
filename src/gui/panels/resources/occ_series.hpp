// SPDX-License-Identifier: MIT
// The occupancy area of the RESOURCES screen (CH13 13.2.9): the bins of EQ-13-005 as the render side receives them
// (closed bins in the OCC record store, open bins in the snapshot's occ_open[]), the bins that never arrived ("missed
// bins", 13.3b.6), the columns the plot draws at the current zoom, and the read-out of a column. The render side never
// computes a bin (13.2.9); it only sums whole bins when several fall into one pixel column.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <pharos/types.hpp>

#include "app/occupancy.hpp"
#include "gui/model/view_model.hpp"

namespace sim::gui::resources {

app::OccBinValues occ_bin_of_cells(const Cell* cells) noexcept;   // OCC ring element (13.1.4 order)

// Closed bins of one run, collected incrementally from the OCC store (rows arrive in bin-number order).
class OccHistory {
 public:
  void reset();
  // Appends the OCC rows that arrived since the last call; returns true when a bin was added.
  bool ingest(const RecordStore& occ);
  const std::vector<app::OccBinValues>& closed() const noexcept { return closed_; }   // ascending j

 private:
  std::vector<app::OccBinValues> closed_;
  std::uint64_t last_seq_ = 0;
};

// One drawn column: one bin, or the whole bins of an absolute group of `group` bins when bins are narrower than a
// pixel (the group boundaries stay on multiples of `group`, so columns do not change while the view pans).
struct OccColumn {
  std::int64_t j0 = 0, j1 = 0;              // bins j0 .. j1
  Time t0 = 0, t1 = 0;                      // [j0 Delta_u, min((j1 + 1) Delta_u, T_end)); open last bin: to t_c
  std::array<Time, app::kOccValueCount> o{};  // sums over the bins present (us)
  Time width_us = 0;                        // sum of |B_j| of the bins present
  bool open = false;                        // holds an open bin (its values still grow)
  std::size_t n_missed = 0;                 // bins of the column that never arrived
  double fraction(std::size_t k) const noexcept {   // O_k / |B| of the column (display only, EQ-13-005)
    return width_us > 0 ? static_cast<double>(o[k]) / static_cast<double>(width_us) : 0.0;
  }
};

struct OccFrame {
  Time bin_us = 0;
  Time t_end_us = 0;
  std::vector<OccColumn> columns;            // ascending time; missed bins included as columns without values
  std::size_t n_bins = 0;                    // bins present
  std::size_t n_missed = 0;                  // bins missing before the last bin present
};

// The columns of [x0_us, x1_us) for a plot n_px pixels wide. closed: ascending j; open: vm.occ_open (live).
// SPEC-GAP: 13.2.15 has no row for the bins; replay shows the bins that start before t_disp (live: every bin).
// A bin is missed when a higher bin arrived and it did not, or when the open bins start above the next closed bin.
OccFrame occ_frame(std::span<const app::OccBinValues> closed, std::span<const OccBin> open, Time bin_us, Time t_end_us,
                   Time t_show_until_us, Time x0_us, Time x1_us, double n_px);

// Read-out of a column: one line of OCC column names and one line per bin of exact integers, tab separated (the
// copy layout of the GANTT read-out). Missed bins are not listed.
std::string occ_copy_text(std::span<const app::OccBinValues> closed, std::span<const OccBin> open,
                          const OccColumn& c);

// The nine OCC value names of the read-out (13.1.4 order; the names of display/ring_columns.hpp).
std::string_view occ_value_name(std::size_t k) noexcept;

}  // namespace sim::gui::resources
