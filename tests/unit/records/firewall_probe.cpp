// SPDX-License-Identifier: MIT
// CH02 2.3.1 truth firewall probe of the records unit. cmake/units/records.cmake compiles this file as a CONTROL
// (SIM_CONTROL_TU) or plugin (SIM_PLUGIN_TU) translation unit, with RECORDS_FIREWALL_PROBE selecting one
// truth-side record header; tests/unit/records/firewall_check.cmake passes only if every such compilation stops at
// the guard of the header.
#if RECORDS_FIREWALL_PROBE == 1
#include "core/records/truth_records.hpp"
#elif RECORDS_FIREWALL_PROBE == 2
#include "core/records/meas_records.hpp"
#elif RECORDS_FIREWALL_PROBE == 3
#include "core/records/eval_records.hpp"
#else
#error "RECORDS_FIREWALL_PROBE must be 1 (truth), 2 (meas) or 3 (eval)"
#endif
