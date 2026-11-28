// SPDX-License-Identifier: MIT
// Self-containment check: log/log_api.hpp compiles as the first include of a translation unit.
#include "log/log_api.hpp"

static_assert(sizeof(sim::log::FinalResult) > 0);
