// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// Exact nearest-rank quantiles (CH11 EQ-11-041) of non-negative integer microsecond samples, for the pacing lag
// entries of env.perf (CH13 13.3b.2): one 1 us bin per value below exact_us, a sorted list above it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sim::gui {

class SampleHistogram {
 public:
  explicit SampleHistogram(std::int64_t exact_us);
  void add(std::int64_t v);                 // a negative sample counts as 0
  std::int64_t quantile(double p) const;    // Q_p: element ceil(p n) of the sorted samples (1-based); 0 when empty
  std::int64_t max() const noexcept { return max_; }

 private:
  static constexpr std::size_t kBlock = 256;
  std::int64_t exact_us_;
  std::vector<std::uint32_t> bins_;
  std::vector<std::uint32_t> blocks_;
  std::vector<std::int64_t> over_;  // sorted
  std::uint64_t n_ = 0;
  std::int64_t max_ = 0;
};

}  // namespace sim::gui
