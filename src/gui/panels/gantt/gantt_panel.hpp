// SPDX-License-Identifier: MIT
// The GANTT screen (CH13 13.2.7, beam timeline): plugged into the application shell by the unit gui_panel_gantt.
// The shell's generated screen table calls make_gantt_panel(); tests and the visual check
// harness create the panel the same way.
#pragma once

#include <map>
#include <memory>

#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/gantt/gantt_view.hpp"

namespace sim::gui::panels {

class TimelinePanel : public RunObservation {
 public:
  std::map<TrackId, std::string> lane_targets;
  bool shows_release_span = false;
  bool shows_track_end = false;
  virtual void draw_linked(PanelContext&, gantt::ViewState&, Time pair_time, bool& queue) = 0;
};
std::unique_ptr<TimelinePanel> make_linked_timeline();
std::unique_ptr<Panel> make_gantt_panel();

}  // namespace sim::gui::panels
