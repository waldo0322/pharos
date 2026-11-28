// SPDX-License-Identifier: MIT
// The MANIFEST screen (CH13 13.2.14), plugged into the shell (src/gui/app/panel.hpp): manifest.json of the run on
// screen as a tree (member names and array indices, values as in the file), path search, copy value and copy path of
// the chosen node, and the validation array (CH12 12.7.1) as the message table of 13.3.4 (class <- code, rule, path
// <- key, text <- message, source and value "-") with its class and text filters. The screen changes no file.
//
// Ctrl+C copies the value of the node (or message cell) under the mouse, else of the chosen one; Ctrl+F goes to the
// search box. The manifest is a provenance record of the run, not a display of the radar picture: it has no truth
// element in the sense of 13.3.2 and is the same in both views.
#pragma once

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "gui/panels/results/report_workspace.hpp"
#include "gui/panels/results/file_guide.hpp"
#include "gui/panels/results/json_tree.hpp"
#include "gui/panels/results/series_export.hpp"
#include "gui/panels/results/panel_widgets.hpp"
#include "gui/panels/results/run_files.hpp"
#include "gui/panels/results/run_folder_source.hpp"
#include "gui/panels/tables/validation_table.hpp"

namespace sim::gui::results {

class ManifestPanel final : public FilesWorkspace {
 public:
  explicit ManifestPanel(RunFolderSource source);
  void draw(PanelContext& ctx) override;
  bool on_shortcut(PanelShortcut k, PanelContext& ctx) override;

  Restore bookmark() override;
  const JsonTree& tree() const noexcept { return tree_; }
  std::span<const ValidationMessage> messages() const noexcept { return messages_; }
  std::optional<std::size_t> chosen() const noexcept { return chosen_; }
  // Chooses a node (a click in the tree or on a search hit): opens the tree down to it.
  void choose(std::size_t node);
  void select_file(std::string_view name);
  void open_start_checks() override { page = FilePage::Record; show_validation(true); filter_ = {}; finding_.reset(); }
  void set_query(std::string q) { query_ = std::move(q); }
  std::span<const std::size_t> hits();
  // Brings the validation tab (or the tree) to the front in the next frame.
  void show_validation(bool on) noexcept { show_validation_ = on; }

 private:
  void reload(const std::string& folder);
  void draw_inventory(PanelContext& ctx);
  void draw_inputs(PanelContext& ctx);
  void recover_inputs(const std::filesystem::path& dir, serial::Value& document);
  void draw_exports(PanelContext& ctx);
  void draw_tree(PanelContext& ctx);
  std::string caption(const JsonNode&, const Strings&) const;
  std::string display_value(std::size_t node) const;
  void draw_node(std::size_t i, PanelContext& ctx);
  void draw_hits(PanelContext& ctx);
  void draw_validation(PanelContext& ctx);

  std::vector<std::string> files_;
  std::string policy_, selected_file_, scan_error_, integrity_, hash_cell_;
  std::string input_identity_, saved_stamp_;
  std::string feedback_;
  std::optional<FilePage> feedback_page_;
  std::vector<GuideColumn> columns_;
  ExportIdentity identity_;
  int record_tab_ = 0;
  bool inputs_only_ = false, recovered_ = false, show_columns_ = false;
  int tree_rows_ = 1;
  int check_rows_ = 1;
  bool reading_readme_ = false;
  std::optional<std::string> readme_;
  std::optional<std::size_t> finding_;
  std::vector<ListedSeries> exports_;
  std::string exports_key_;
  std::int64_t exports_checked_ = -1;
  int exports_frame_ = -2;
  RunFolderSource source_;
  FolderWatch watch_;
  std::optional<std::string> folder_;
  JsonTree tree_;
  std::vector<ValidationMessage> messages_;
  std::string note_key_;      // why the tree is empty ("" when it is not)
  std::string note_detail_;
  std::string query_;
  std::string hits_query_;
  std::vector<std::size_t> hits_;
  bool hits_inputs_only_ = false;
  std::vector<std::string> captions_;
  std::optional<std::size_t> chosen_;
  std::vector<std::size_t> open_to_;   // ancestors to open in the next frame
  bool scroll_to_chosen_ = false;
  tables::ValidationFilter filter_;
  bool focus_search_ = false;
  std::optional<bool> show_validation_;
};

std::unique_ptr<Panel> make_manifest_panel(RunFolderSource source);

}  // namespace sim::gui::results

namespace sim::gui::panels {
std::unique_ptr<Panel> make_manifest_panel();
}  // namespace sim::gui::panels
