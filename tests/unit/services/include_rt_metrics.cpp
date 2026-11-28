// SPDX-License-Identifier: MIT
// Self-containment check: eval/rt_metrics.hpp compiles as the first include of a translation unit.
#include "eval/rt_metrics.hpp"

static_assert(sizeof(sim::eval::RtParams) > 0);
