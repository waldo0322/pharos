// SPDX-License-Identifier: MIT
// tests/unit/gui_engine/run_static_compare.hpp: what the replay RunStatic must share with the live one (CH13 13.2.15:
// one build_run_static for both), member by member.
#pragma once

#include <string>
#include <vector>

#include "gui/model/run_static.hpp"

namespace gtest {

// The names of the members that differ. exploratory_reasons included: the live run's reasons are the ones its
// manifest records (CH13 13.2.0, 13.3b.4), which the replay reads.
std::vector<std::string> run_static_differences(const sim::gui::RunStatic& live, const sim::gui::RunStatic& replay);

}  // namespace gtest