// SPDX-License-Identifier: MIT
#pragma once
#include "gui/editor/editor_service.hpp"
#include "gui/app/panel.hpp"

namespace sim::gui::editor_panels {
struct OverviewLine {
  std::string text;
  const char* tip;
  std::string label;
};
std::vector<OverviewLine> overview_lines(const editor::EditorService& editor);
float findings_height_limit(float available, float scale);
std::unique_ptr<Panel> make_setup_inspector();
std::unique_ptr<Panel> make_launch_options();
std::unique_ptr<Panel> make_template_chooser();
}  // namespace sim::gui::editor_panels
