// SPDX-License-Identifier: MIT
// Shared report messages and run-folder actions.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <imgui.h>

#include "gui/app/panel.hpp"
#include "gui/model/session.hpp"
#include "gui/panels/results/results_model.hpp"

namespace sim::gui::results {

// Why there is nothing to show: no finished run in this state, or the run folder is not known to the screen. Returns
// true when the caller should stop drawing.
bool draw_no_folder(const PanelContext& ctx, bool have_folder);

// The notes of a folder that is missing DONE or manifest.json (MANIFEST and MODEL-CARD use the same lines as RESULTS).
void draw_file_note(const Strings& str, std::string_view key, std::string_view file, std::string_view detail);

void draw_qualifications(const Qualifications& rows);

// Called inside the scrolling table or child, before drawing rows.
bool reveal_selection(int selected_row);

// Opens the folder in Windows Explorer ("Open run folder", 13.2.12). False when the shell refused.
bool open_in_explorer(std::string_view folder_utf8);

}  // namespace sim::gui::results
