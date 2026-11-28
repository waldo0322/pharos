// SPDX-License-Identifier: MIT
// The records unit headers that control software uses compile in a CONTROL translation unit (CH02 2.3.1):
// cmake/units/records.cmake builds this file with SIM_CONTROL_TU as part of every build of the unit. Control code
// writes the timeline and track streams; the truth, meas and eval record headers are refused (firewall_probe.cpp).
#ifndef SIM_CONTROL_TU
#error "compile this file with SIM_CONTROL_TU"
#endif
#include "core/hash/record_hasher.hpp"
#include "core/records/codes.hpp"
#include "core/records/record_writer.hpp"
#include "core/records/stream_id.hpp"
#include "core/records/timeline_records.hpp"
#include "core/records/track_records.hpp"
