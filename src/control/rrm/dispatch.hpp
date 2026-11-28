// SPDX-License-Identifier: MIT
// src/control/rrm/dispatch.hpp (sim_control, internal). MDL-RRM-DISPATCH-v1 (CH08 8.4): the host NP-EDF order
// EQ-08-012 and the L2 key order EQ-08-013. Pure comparisons; Algorithm 8.4 itself is ResourceManager::dispatch.
#pragma once

#include <cmath>

#include <pharos/plugin_api.hpp>

#include "control/rrm/job.hpp"

namespace sim::control::rrm {

// EQ-08-012: (d_J, r_J, id_J) lexicographic; JobIds are unique, so there are no ties [D].
[[nodiscard]] constexpr bool npedf_before(const JobRecord& a, const JobRecord& b) noexcept {
  if (a.deadline_us != b.deadline_us) return a.deadline_us < b.deadline_us;
  if (a.release_us != b.release_us) return a.release_us < b.release_us;
  return a.id < b.id;
}

// EQ-08-013: (k0, k1, d, r, id). Keys are finite (checked by the caller); -0.0 and +0.0 compare equal (IEEE ==).
[[nodiscard]] inline bool key_before(const plugin::DispatchKey& ka, const JobRecord& a, const plugin::DispatchKey& kb,
                                     const JobRecord& b) noexcept {
  if (ka.k0 < kb.k0) return true;
  if (kb.k0 < ka.k0) return false;
  if (ka.k1 < kb.k1) return true;
  if (kb.k1 < ka.k1) return false;
  return npedf_before(a, b);
}

[[nodiscard]] inline bool key_finite(const plugin::DispatchKey& k) noexcept {
  return std::isfinite(k.k0) && std::isfinite(k.k1);
}

}  // namespace sim::control::rrm
