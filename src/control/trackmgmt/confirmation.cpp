// SPDX-License-Identifier: MIT
// src/control/trackmgmt/confirmation.cpp (sim_control). CH07 7.7.4 decision rules and MDL-TRK-CONFIRM-v1.
#include "control/trackmgmt/confirmation.hpp"

namespace sim::control {

InitStep acquire_step(AcquireCounters& c, bool fix_added, std::int64_t n_init, std::int64_t init_max_looks) noexcept {
  c.n_init_looks += 1;
  if (fix_added) c.n_init_fixes += 1;
  if (c.n_init_fixes >= n_init) return InitStep::ACQUIRE_DONE;
  if (c.n_init_looks >= init_max_looks) return InitStep::FAIL;
  return InitStep::CONTINUE;
}

InitStep m_of_n_step(MofNCounters& c, bool hit, std::int64_t m, std::int64_t n_max) noexcept {
  c.n += 1;
  if (hit) c.h += 1;
  if (c.h >= m) return InitStep::CONFIRM;
  if (c.n - c.h > n_max - m) return InitStep::FAIL;
  return InitStep::CONTINUE;
}

InitStep existence_confirm_step(double p, bool hit, double p_confirm, double tau_del) noexcept {
  if (hit && p >= p_confirm) return InitStep::CONFIRM;
  if (p < tau_del) return InitStep::FAIL;
  return InitStep::CONTINUE;
}

}  // namespace sim::control
