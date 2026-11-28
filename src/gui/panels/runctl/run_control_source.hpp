// SPDX-License-Identifier: MIT
// Where the RUN-CONTROL screen gets its facts each frame: the view model, and the shell's facts in ViewModel::run
// (identity, H_cfg, session.out_root, status-bar speed, consumed snapshots, RunResult, RERUN_SAME memory and the open
// existing-folder question; gui/model/run_info.hpp). With a bare view model (unit tests) only the snapshot part is
// filled. The output root changes through ShellActions::set_out_root.
#pragma once

#include <string>

#include "gui/app/panel.hpp"
#include "gui/panels/runctl/run_control_model.hpp"

namespace sim::gui::runctl {

RunControlFacts gather_facts(const PanelContext& ctx);

// 13.2.4 output root: sets session.out_root in the states where it may change (13.3.1). False when refused.
bool set_out_root(const PanelContext& ctx, const std::string& root_utf8);

}  // namespace sim::gui::runctl
