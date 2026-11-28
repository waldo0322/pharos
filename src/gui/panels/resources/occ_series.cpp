// SPDX-License-Identifier: MIT
#include "gui/panels/resources/occ_series.hpp"

#include <algorithm>
#include <cmath>

#include "gui/display/ring_columns.hpp"

namespace sim::gui::resources {

namespace {

app::OccBinValues from_open(const OccBin& b) noexcept {
  const Occupancy& o = b.o;
  return app::OccBinValues{b.j,
                           {o.track_us, o.init_us, o.confirm_us, o.search_us, o.sw_us, o.stop_decision_us,
                            o.reserved_us, o.idle_us}};
}

// Bins present at or below `limit`, indexed by bin number (nullptr: absent); open bins after closed ones.
struct BinIndex {
  std::vector<const app::OccBinValues*> by_j;
  std::vector<app::OccBinValues> open;
  std::vector<bool> is_open;
};

BinIndex index_bins(std::span<const app::OccBinValues> closed, std::span<const OccBin> open, Time bin_us,
                    Time t_end_us, Time t_show_until_us) {
  BinIndex x;
  x.open.reserve(open.size());
  for (const OccBin& b : open) x.open.push_back(from_open(b));
  std::int64_t top = -1;
  auto shown = [&](std::int64_t j) { return j >= 0 && j * bin_us < t_end_us && j * bin_us < t_show_until_us; };
  for (const app::OccBinValues& b : closed) {
    if (shown(b.j)) top = std::max(top, b.j);
  }
  for (const app::OccBinValues& b : x.open) {
    if (shown(b.j)) top = std::max(top, b.j);
  }
  x.by_j.assign(static_cast<std::size_t>(top + 1), nullptr);
  x.is_open.assign(static_cast<std::size_t>(top + 1), false);
  for (const app::OccBinValues& b : closed) {
    if (shown(b.j)) x.by_j[static_cast<std::size_t>(b.j)] = &b;
  }
  for (const app::OccBinValues& b : x.open) {
    if (!shown(b.j) || x.by_j[static_cast<std::size_t>(b.j)] != nullptr) continue;   // a closed bin wins
    x.by_j[static_cast<std::size_t>(b.j)] = &b;
    x.is_open[static_cast<std::size_t>(b.j)] = true;
  }
  return x;
}

}  // namespace

app::OccBinValues occ_bin_of_cells(const Cell* cells) noexcept {
  app::OccBinValues b;
  b.j = cell_as_int(cells[0]);
  for (std::size_t k = 0; k < app::kOccValueCount; ++k) b.o[k] = cell_as_int(cells[k + 1]);
  return b;
}

void OccHistory::reset() {
  closed_.clear();
  last_seq_ = 0;
}

bool OccHistory::ingest(const RecordStore& occ) {
  bool added = false;
  for (std::size_t i = 0; i < occ.size(); ++i) {   // the OCC store has no cap; rows are few (one per Delta_u)
    if (occ.seq(i) <= last_seq_) continue;
    const app::OccBinValues b = occ_bin_of_cells(occ.row(i));
    if (closed_.empty() || closed_.back().j < b.j) {
      closed_.push_back(b);
      added = true;
    }
    last_seq_ = occ.seq(i);
  }
  return added;
}

std::string_view occ_value_name(std::size_t k) noexcept {
  return display::ring_columns(Ring::OCC)[k + 1].name;
}

OccFrame occ_frame(std::span<const app::OccBinValues> closed, std::span<const OccBin> open, Time bin_us, Time t_end_us,
                   Time t_show_until_us, Time x0_us, Time x1_us, double n_px) {
  OccFrame f;
  f.bin_us = bin_us > 0 ? bin_us : 1;
  f.t_end_us = t_end_us;
  const BinIndex x = index_bins(closed, open, f.bin_us, t_end_us, t_show_until_us);
  const auto n = static_cast<std::int64_t>(x.by_j.size());
  for (std::int64_t j = 0; j < n; ++j) {
    if (x.by_j[static_cast<std::size_t>(j)] != nullptr) ++f.n_bins; else ++f.n_missed;
  }
  if (n == 0 || x1_us <= x0_us) return f;
  const double bins_in_view = static_cast<double>(x1_us - x0_us) / static_cast<double>(f.bin_us);
  const auto group = static_cast<std::int64_t>(std::max(1.0, std::ceil(bins_in_view / std::max(n_px, 1.0))));
  const std::int64_t j_lo = std::max<std::int64_t>(0, x0_us / f.bin_us);
  const std::int64_t j_hi = std::min<std::int64_t>(n - 1, x1_us / f.bin_us);
  for (std::int64_t g = j_lo / group; g * group <= j_hi; ++g) {
    OccColumn c;
    c.j0 = g * group;
    c.j1 = std::min(c.j0 + group - 1, n - 1);
    c.t0 = c.j0 * f.bin_us;
    c.t1 = std::min((c.j1 + 1) * f.bin_us, t_end_us);
    for (std::int64_t j = c.j0; j <= c.j1; ++j) {
      const app::OccBinValues* b = x.by_j[static_cast<std::size_t>(j)];
      if (b == nullptr) {
        ++c.n_missed;
        continue;
      }
      for (std::size_t k = 0; k < app::kOccValueCount; ++k) c.o[k] += b->o[k];
      c.width_us += b->width_us();
      if (x.is_open[static_cast<std::size_t>(j)]) {
        c.open = true;
        if (j == c.j1) c.t1 = j * f.bin_us + b->width_us();   // an open bin ends at t_c (13.2.9)
      }
    }
    f.columns.push_back(c);
  }
  return f;
}

std::string occ_copy_text(std::span<const app::OccBinValues> closed, std::span<const OccBin> open,
                          const OccColumn& c) {
  std::string out = "j";
  for (std::size_t k = 0; k < app::kOccValueCount; ++k) {
    out += '\t';
    out += occ_value_name(k);
  }
  auto line = [&out](const app::OccBinValues& b) {
    out += '\n';
    out += std::to_string(b.j);
    for (const Time v : b.o) {
      out += '\t';
      out += std::to_string(v);
    }
  };
  for (std::int64_t j = c.j0; j <= c.j1; ++j) {
    const auto it = std::lower_bound(closed.begin(), closed.end(), j,
                                     [](const app::OccBinValues& b, std::int64_t v) { return b.j < v; });
    if (it != closed.end() && it->j == j) {
      line(*it);
      continue;
    }
    for (const OccBin& b : open) {
      if (b.j == j) line(from_open(b));
    }
  }
  return out;
}

}  // namespace sim::gui::resources
