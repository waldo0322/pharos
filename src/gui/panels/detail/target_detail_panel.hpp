// SPDX-License-Identifier: MIT
// The TARGET-DETAIL screen of CH13 13.2.11, plugged into the shell as unit gui_panel_target_detail
// (src/gui/app/panel.hpp).
//
// Inside the screen window the panel draws one framed child window per selected track (operator view) or per
// TargetId with its corresponding tracks (analyst view), side by side, each with the six operator plots or all
// eleven plots on one linked time axis. Per plot: "copy data" (the visible series as CSV) and the exact read-out of
// the record row under the mouse; Ctrl+C copies the value under the mouse; Home fits the time axis to the data, F
// follows the display time. The record history is indexed once as rows arrive (history_index.hpp).
#pragma once

#include <memory>

#include "gui/app/panel.hpp"

namespace sim::gui::panels {

std::unique_ptr<Panel> make_target_detail_panel();

}  // namespace sim::gui::panels
