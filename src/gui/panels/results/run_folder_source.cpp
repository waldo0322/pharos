// SPDX-License-Identifier: MIT
#include "gui/panels/results/run_folder_source.hpp"

namespace sim::gui::results {

RunFolderSource view_model_run_folder() {
  return [](const PanelContext& ctx) { return run_folder_of(ctx.vm); };
}

bool shows_run_files(GuiState s) noexcept {
  return s == GuiState::FINISHED || s == GuiState::ABORTED || s == GuiState::REPLAY || s == GuiState::COMPARE;
}

}  // namespace sim::gui::results
