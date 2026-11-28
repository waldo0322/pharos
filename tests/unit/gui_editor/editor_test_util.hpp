// SPDX-License-Identifier: MIT
// tests/unit/gui_editor/editor_test_util.hpp: shared fixtures of the editor-model tests: the embedded schema and
// registry, the test registry of TV-SCN-017 (stand-ins of the built-in ALG items marked implemented, three test
// plug-ins ALG-EXT-TL1/TL2/TL3-v1 of CH08 TV-RRM-027), a registration table, scratch folders in the build tree, and an
// editor service driven without a thread.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <pharos/plugin_api.hpp>

#include "core/config/plugin_views.hpp"
#include "core/config/resolve.hpp"
#include "core/config/schema.hpp"
#include "core/registry/registry.hpp"
#include "gui/editor/editor_service.hpp"

namespace edtest {

namespace fs = std::filesystem;
namespace cfg = sim::core::config;
namespace reg = sim::core::registry;
namespace ed = sim::gui::editor;
using sim::gui::GuiEvent;
using sim::gui::SystemEvent;
using sim::gui::UserEventArgs;

const cfg::Schema& schema();
const reg::Registry& registry();         // the embedded registry
// The embedded registry with the TV-SCN-017 fixture edits, and the S3 variants the scenario files of the tree need
// (MDL-SCN-MIXGEN-v1:BLAIR-SPEC, MDL-TGT-AIRRAND-v1:MARKOV-CT, MDL-SCN-MINSEP-v1:TWO-WAY) marked implemented.
const reg::Registry& test_registry();
const reg::Registry& multi_role_registry();
// Registration entries of the built-in ALG items (S2 stand-ins, no object; ALG-EDF-v1 computes the CH09 9.1.3 K rule
// with class_dwells) and of the three test plug-ins; ALG-EXT-TL3-v1 has a real object with a PluginMeta.
cfg::RegistrationTable test_plugins();

fs::path repo_root();
fs::path scenario_file(std::string_view name);  // scenarios/<name>.toml
// A new empty folder below the build tree.
fs::path scratch(std::string_view name);
std::string read_text(const fs::path& p);
void write_text(const fs::path& p, std::string_view text);
std::string utf8(const fs::path& p);
void replace(std::string& s, std::string_view from, std::string_view to);

// An editor over the test registry, the tree's deploy root, no thread and no debounce.
ed::EditorConfig editor_config(const reg::Registry* r = nullptr);

// Polls the editor at increasing wall times until a VALIDATION_DONE arrives (or 50 polls pass); returns every event.
std::vector<SystemEvent> settle(ed::EditorService& e, std::int64_t& wall_us);
// The attributes of the last VALIDATION_DONE in events; fails the test when there is none.
const SystemEvent& validation_done(const std::vector<SystemEvent>& events);

UserEventArgs edit_args(std::string key, std::string text);
UserEventArgs save_args(const fs::path& path, std::string new_id = {});

// The rules of a message list, in order.
std::vector<std::string> rules(const std::vector<cfg::Message>& m);
std::string lines(const std::vector<cfg::Message>& m);

inline constexpr std::string_view kVersion = "0.0.0-pilot";

}  // namespace edtest
