// SPDX-License-Identifier: MIT
// Self-containment check: core/services.hpp compiles as the first include of a translation unit.
#include "core/services.hpp"

static_assert(sizeof(sim::core::RowKey) > 0);
