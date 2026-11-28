// SPDX-License-Identifier: MIT
// Read the selected run’s model card and generate missing formats from its recorded manifest.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "gui/app/panel.hpp"
#include "gui/panels/results/model_card_doc.hpp"
#include "gui/panels/results/panel_widgets.hpp"
#include "gui/panels/results/run_files.hpp"
#include "gui/panels/results/run_folder_source.hpp"

namespace sim::gui::results {

class ModelCardPanel final : public Panel {
 public:
  explicit ModelCardPanel(RunFolderSource source);
  void draw(PanelContext& ctx) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

  Restore bookmark() override { return remember(filter_, model_id_, selected_field_, selected_value_); }
  bool card_present() const noexcept { return present_; }
  const std::vector<CardBlock>& blocks() const noexcept { return blocks_; }

 private:
  void reload(const std::string& folder);
  void draw_models(const CardBlock& models, PanelContext& ctx);

  RunFolderSource source_;
  FolderWatch watch_;
  std::optional<std::string> folder_;
  bool present_ = false, tex_present_ = false, tex_readable_ = false, manifest_ready_ = false;
  bool md_exists_ = false, focus_filter_ = false;
  Qualifications qualifications_;
  int last_frame_ = -1;
  std::string policy_, policy_layers_;
  std::string feedback_, markdown_, filter_, model_id_, selected_field_, selected_value_;
  std::vector<CardBlock> blocks_;

};

std::unique_ptr<Panel> make_model_card_panel(RunFolderSource source);

}  // namespace sim::gui::results

namespace sim::gui::panels {
std::unique_ptr<Panel> make_model_card_panel();
}  // namespace sim::gui::panels
