// SPDX-License-Identifier: MIT
// What the three editor screens (CH13 13.2.1 - 13.2.3) need besides the view model: the editor service of the window
// and the schema, registry and template folder it was built with. The shell (ShellCore) implements EditorLink; the
// program gives it the screens' data once it built the editor service (app::GuiEngineServices::attach).
//
// SPEC-GAP: the 13.2.0 table names the scenario file, the validation result, the embedded schema and the embedded
// registry as the data of SCENARIO, SETTINGS and POLICY, but neither ViewModel nor ShellActions
// carries them. Header-only, forward declarations only.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <filesystem>

namespace sim::core::registry {
class Registry;
}  // namespace sim::core::registry

namespace sim::core::config {
class Schema;
}  // namespace sim::core::config

namespace sim::gui::editor {
class EditorService;
}  // namespace sim::gui::editor

namespace sim::gui::editor_panels {

struct EditorScreens {
  editor::EditorService* editor = nullptr;
  // The embedded registry and schema the editor was built with ([models] variant lists and the registry "info" window
  // of 13.2.2; the requires_may_change value of the PluginMeta table of 13.2.3, Algorithm 2.6 on C).
  const core::registry::Registry* registry = nullptr;
  const core::config::Schema* schema = nullptr;
  std::filesystem::path template_folder;  // holds the standard scenarios of CH10 10.6.1 ("new from template", 13.2.1)
  bool run_policy = false;
  bool protected_inputs = false;
};

class EditorLink {
 public:
  virtual ~EditorLink() = default;
  virtual EditorScreens editor_screens() = 0;
};

}  // namespace sim::gui::editor_panels
