// SPDX-License-Identifier: MIT
// src/control/trackmgmt/confirmation.hpp (sim_control, internal). The decision rules of INIT_CONFIRM_STEP and
// CONFIRM_LOGIC (CH07 7.7.4) for the ACQUIRE phase and MDL-TRK-CONFIRM-v1 (IMMEDIATE, M-OF-N EQ-07-040, EXISTENCE),
// separated from their effects (the track manager applies them).
#pragma once

#include <cstdint>

#include "control/tracker/tracker_config.hpp"

namespace sim::control {

enum class InitStep : std::uint8_t {
  CONTINUE = 0,         // request the next INIT (ACQUIRE) or CONFIRM look
  ACQUIRE_DONE = 1,     // n_init fixes reached: IMM_INITIALISE, then IMMEDIATE confirms or CONFIRMING starts
  CONFIRM = 2,          // confirmed in this look
  FAIL = 3              // INIT_FAIL
};

// ACQUIRE part of INIT_CONFIRM_STEP: n_init_looks += 1, n_init_fixes += fix_added; done at n_init fixes, fail at
// init_max_looks looks.
struct AcquireCounters {
  std::int64_t n_init_looks = 0;
  std::int64_t n_init_fixes = 0;
};
[[nodiscard]] InitStep acquire_step(AcquireCounters& c, bool fix_added, std::int64_t n_init,
                                    std::int64_t init_max_looks) noexcept;

// EQ-07-040 (M-OF-N): n += 1, h += hit; confirm at h >= M, fail at n - h > N - M.
struct MofNCounters {
  std::int64_t n = 0;
  std::int64_t h = 0;
};
[[nodiscard]] InitStep m_of_n_step(MofNCounters& c, bool hit, std::int64_t m, std::int64_t n_max) noexcept;

// EXISTENCE: confirm on a detection look with p >= p_confirm; fail when p < tau_del (p already updated).
[[nodiscard]] InitStep existence_confirm_step(double p, bool hit, double p_confirm, double tau_del) noexcept;

}  // namespace sim::control
