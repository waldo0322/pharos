// SPDX-License-Identifier: MIT
// The RESOURCES screen (CH13 13.2.9), plugged into the application shell: the
// stacked occupancy of the EQ-13-005 bins with the missed-bin marks, the U_nom series (rt_metrics and the plug-in
// view), and the tables of resources_model.hpp. Dear ImGui and ImPlot drawing only; the content is ResourcesModel.
#pragma once

#include <functional>
#include <memory>

#include "gui/app/panel.hpp"
#include "gui/panels/resources/metrics_worker.hpp"
#include "gui/panels/resources/summary_table.hpp"

namespace sim::gui {

namespace resources {

// The summary.csv rows of the run the view model shows, or null. The shell's factory reads the file of
// ViewModel::run_folder (summary_source.hpp); tests give their own rows.
using SummarySource = std::function<const SummaryTable*(const ViewModel&)>;

std::unique_ptr<Panel> make_resources_panel(SummarySource summary,
                                            MetricsWorker::Mode mode = MetricsWorker::Mode::THREAD);

}  // namespace resources

namespace panels {
// The shell's factory (generated panel table): summary.csv from the view model's run folder.
std::unique_ptr<Panel> make_resources_panel();
}  // namespace panels

}  // namespace sim::gui
