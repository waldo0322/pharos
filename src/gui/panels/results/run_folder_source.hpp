// SPDX-License-Identifier: MIT
// Where the RESULTS, MANIFEST and MODEL-CARD screens find the run folder of the run on screen (CH13 13.2.0 table:
// their data is the run folder, not the view model), and the output root that series exports go under (13.2.12,
// <out_root> = session.out_root, 13.3.5).
//
// A screen is given a RunFolderSource when it is made. The shell's factories (panels::make_results_panel and the two
// others) use view_model_run_folder(), which reads the view-model members run_folder (FINISHED, ABORTED:
// <out_root>/h<hash12>/<run_id>; REPLAY: the folder opened) and out_root (session.out_root).
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "gui/app/panel.hpp"

namespace sim::gui::results {

struct RunFolderRef {
  std::string folder;     // UTF-8 path of the run folder shown
  std::string out_root;   // UTF-8 session.out_root ("" when unknown: export is not offered)
};

using RunFolderSource = std::function<std::optional<RunFolderRef>(const PanelContext&)>;

// The run folder of a view model through the members above, when the view-model type has them.
template <class ViewModelT>
std::optional<RunFolderRef> run_folder_of(const ViewModelT& vm) {
  if constexpr (requires { std::string_view(vm.run_folder); }) {
    const std::string_view folder(vm.run_folder);
    if (folder.empty()) return std::nullopt;
    RunFolderRef r;
    r.folder = std::string(folder);
    if constexpr (requires { std::string_view(vm.out_root); }) r.out_root = std::string(std::string_view(vm.out_root));
    return r;
  } else {
    return std::nullopt;
  }
}

// The default source of the shell's factories: run_folder_of(ctx.vm).
RunFolderSource view_model_run_folder();

// The screens show their files only in the 13.2.0 states with a finished run (FINISHED, ABORTED, REPLAY, COMPARE).
// SPEC-GAP: in COMPARE, MANIFEST and MODEL-CARD have two runs and 13.2.14 does not say which one they show; the source
// gives one folder (the shell is asked to give run A).
bool shows_run_files(GuiState s) noexcept;

}  // namespace sim::gui::results
