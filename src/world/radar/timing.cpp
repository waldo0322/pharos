// SPDX-License-Identifier: MIT
// MDL-RAD-DWELLTIMING-v1 (CH06 6.3, EQ-06-013, EQ-06-014).
#include "world/radar/timing.hpp"

#include "core/errors.hpp"
#include "core/time.hpp"

namespace sim::world::radar {

Time meas_time_nci_us(Time t_s, int k, std::int64_t t_d_us) {
  Time sum = 0;
  for (int i = 0; i < k; ++i) sum = core::time_add_or_abort(sum, dwell_start_us(t_s, i, t_d_us), t_s);
  // SPEC-GAP: 6.3 shows the mean t_s + (k - 1) t_d / 2 is a whole microsecond for t_d = 1000 us. With another
  // radar.dwell_time_us it is not when t_d (k - 1) is odd; the integer division of the sum by k then truncates (the
  // times are not negative, so it rounds down).
  return sum / Time{k};
}

}  // namespace sim::world::radar
