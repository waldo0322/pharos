// SPDX-License-Identifier: MIT
// Self-containment check: eval/evaluator_api.hpp compiles as the first include of a translation unit.
#include "eval/evaluator_api.hpp"

static_assert(sizeof(sim::eval::TrackEval) > 0);
