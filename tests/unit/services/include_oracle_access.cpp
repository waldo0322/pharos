// SPDX-License-Identifier: MIT
// Self-containment check: core/oracle_access.hpp compiles as the first include of a translation unit.
#include "core/oracle_access.hpp"

static_assert(sizeof(sim::core::IOracleAccess) > 0);
