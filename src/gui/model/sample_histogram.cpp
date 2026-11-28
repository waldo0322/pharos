// SPDX-License-Identifier: MIT
#include "gui/model/sample_histogram.hpp"

#include <algorithm>

namespace sim::gui {

namespace {

// Rank k = ceil(p n), 1-based, clamped to [1, n] (CH11 EQ-11-041 nearest rank).
std::uint64_t nearest_rank(double p, std::uint64_t n) {
  const double pn = p * static_cast<double>(n);
  auto k = static_cast<std::uint64_t>(pn);
  if (static_cast<double>(k) < pn) ++k;
  return std::clamp<std::uint64_t>(k, 1, n);
}

}  // namespace

SampleHistogram::SampleHistogram(std::int64_t exact_us)
    : exact_us_(std::max<std::int64_t>(static_cast<std::int64_t>(kBlock),
                                       (exact_us + static_cast<std::int64_t>(kBlock) - 1) /
                                           static_cast<std::int64_t>(kBlock) * static_cast<std::int64_t>(kBlock))),
      bins_(static_cast<std::size_t>(exact_us_), 0u),
      blocks_(static_cast<std::size_t>(exact_us_) / kBlock, 0u) {}

void SampleHistogram::add(std::int64_t v) {
  if (v < 0) v = 0;
  if (v < exact_us_) {
    ++bins_[static_cast<std::size_t>(v)];
    ++blocks_[static_cast<std::size_t>(v) / kBlock];
  } else {
    over_.insert(std::upper_bound(over_.begin(), over_.end(), v), v);
  }
  ++n_;
  max_ = std::max(max_, v);
}

std::int64_t SampleHistogram::quantile(double p) const {
  if (n_ == 0) return 0;
  std::uint64_t k = nearest_rank(p, n_);
  for (std::size_t b = 0; b < blocks_.size(); ++b) {
    if (k > blocks_[b]) {
      k -= blocks_[b];
      continue;
    }
    for (std::size_t i = b * kBlock;; ++i) {
      if (k <= bins_[i]) return static_cast<std::int64_t>(i);
      k -= bins_[i];
    }
  }
  return over_[static_cast<std::size_t>(k - 1)];
}

}  // namespace sim::gui
