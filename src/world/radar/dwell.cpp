// SPDX-License-Identifier: MIT
// MDL-RAD-DWELL-v1 (CH06 6.3, EQ-06-012).
#include "world/radar/dwell.hpp"

#include "core/errors.hpp"
#include "core/time.hpp"

namespace sim::world::radar {

Time look_end_us(Time t_s, int k, std::int64_t t_d_us) {
  return core::time_add_or_abort(t_s, core::time_mul_or_abort(Time{k}, t_d_us, t_s), t_s);
}

Time dwell_start_us(Time t_s, int i, std::int64_t t_d_us) {
  return core::time_add_or_abort(t_s, core::time_mul_or_abort(Time{i}, t_d_us, t_s), t_s);
}

}  // namespace sim::world::radar
