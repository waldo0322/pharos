// SPDX-License-Identifier: MIT
// Self-containment check: control/control_api.hpp compiles as the first include of a translation unit, with the truth firewall armed.
#define SIM_CONTROL_TU   // as every sim_control translation unit (CH02 2.3.1): the header must not reach WORLD or EVAL
#include "control/control_api.hpp"

static_assert(sizeof(sim::control::LookExec) > 0);
