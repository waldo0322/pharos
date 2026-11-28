// SPDX-License-Identifier: MIT
#include "gui/panels/editor/editor_link.hpp"

namespace sim::gui::editor_panels {

EditorScreens editor_screens(PanelContext& ctx) {
  auto* link = dynamic_cast<EditorLink*>(&ctx.actions);
  return link != nullptr ? link->editor_screens() : EditorScreens{};
}

}  // namespace sim::gui::editor_panels
