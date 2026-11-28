// SPDX-License-Identifier: MIT
// Native file and folder pickers (Windows common item dialogs) for open, save as, run folders and the output root.
// Paths come back as UTF-8. Never used in self-test or script mode (no dialog may block a script, 13.3b.9).
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <optional>
#include <filesystem>
#include <string>

struct HWND__;

namespace sim::gui {

class ShellCore;
enum class ShellPicker { OpenScenario, SaveScenario, SaveCopy, OutputFolder, LocateSource, LocateBaseline,
                         Candidate, Baseline, Results, Replay };
std::optional<std::string> pick_shell_path(HWND__* owner, ShellCore& core, ShellPicker purpose,
    const std::filesystem::path& directory = {}, std::string scenario_id = {});

enum class PickKind { OPEN_FILE, SAVE_FILE, FOLDER };

// filter_label: e.g. "Scenario files (*.toml)" (UTF-8, from the string table); used for the two file kinds.
std::optional<std::string> pick_path(HWND__* owner, PickKind kind, const std::string& title_utf8,
                                     const std::string& filter_label_utf8,
                                     const std::filesystem::path& initial_folder = {},
                                     const std::string& initial_name = {});

}  // namespace sim::gui
