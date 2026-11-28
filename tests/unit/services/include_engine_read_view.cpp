// SPDX-License-Identifier: MIT
// Self-containment check: core/engine_read_view.hpp compiles as the first include of a translation unit.
#include "core/engine_read_view.hpp"

static_assert(sizeof(sim::core::RunningDwell) > 0);
