// SPDX-License-Identifier: MIT
// tests/harness/bindings/bindings.hpp. The binding tables per TV family, or per family and answering unit, and their
// union. Each table lives in the bind_*.cpp file named beside it; all_bindings() is what the Catch2 front end
// registers and what the coverage test compares with the TV files in tests/vectors.
#pragma once

#include <span>

#include "tv/binding.hpp"

namespace sim::test::tv {

std::span<const Binding> arc_bindings();  // CH02 TV-ARC (bind_arc.cpp)
std::span<const Binding> exe_bindings();  // CH03 TV-EXE (bind_exe.cpp)
std::span<const Binding> geo_bindings();  // CH04 TV-GEO (bind_geo.cpp)
std::span<const Binding> scn_bindings();  // CH10 TV-SCN of the configuration unit (bind_scn.cpp)
std::span<const Binding> scn_world_bindings();  // CH10 TV-SCN of the scenario and target units (bind_scn_world.cpp)
std::span<const Binding> campaign_bindings();   // CH10 TV-SCN and CH12 TV-LOG of the campaign unit (bind_campaign.cpp)
std::span<const Binding> log_bindings();  // CH12 TV-LOG (bind_log.cpp)
std::span<const Binding> log_run_bindings();  // CH12 TV-LOG of the log and manifest units (bind_log_run.cpp)
std::span<const Binding> vv_bindings();   // CH14 TV-VV (bind_vv.cpp)
std::span<const Binding> all_bindings();

}  // namespace sim::test::tv
