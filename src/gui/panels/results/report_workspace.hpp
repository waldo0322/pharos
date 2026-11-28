// SPDX-License-Identifier: MIT
#pragma once

#include "gui/app/panel.hpp"

#include <filesystem>
#include <functional>
#include <fstream>
#include "core/serial/json.hpp"
#include "core/serial/toml_tree.hpp"

namespace sim::gui::results {

// Optional workspace surfaces. A shell built without the domain panels keeps its placeholder.
class ReportWorkspace : public Panel {
 public:
  std::function<bool(std::string_view)> folder_opener;
  const char* source_label = "Run";
  bool has_saved_folder = true;
  std::function<void()> open_exports, open_start_checks;
  std::string last_export_recovery;
  bool earlier_export_unchanged = false;
  std::function<void(bool selection_only)> retained_evidence;
  float timeline_height = 0;
  std::optional<std::uint64_t> fitted_terminal;
  virtual void prepare_source(PanelContext& ctx) = 0;
  virtual std::string identity_text() const = 0;
  virtual void draw_tabs(const Strings& strings, bool analyst = true, WorkspaceNavigation* nav = nullptr) = 0;
  virtual const char* viewpoint_reason() const { return nullptr; }
  virtual bool comparable() const = 0;
};

enum class FilePage { Contents, Record, Card, Exports };

class FilesWorkspace : public Panel {
 public:
  std::function<bool(std::string_view)> folder_opener;
  virtual void open_start_checks() { page = FilePage::Record; }
  FilePage page = FilePage::Contents;
  bool in_files = false;
  std::string last_export_recovery;
  bool earlier_export_unchanged = false;
};

inline bool has_partial_files(const std::filesystem::path& folder) {
  std::error_code ec;
  for (auto name : {"manifest.json", "summary.csv", "events.csv", "config.resolved.toml"})
    if (std::filesystem::is_regular_file(folder / name, ec)) return true;
  return false;
}

inline bool has_report_files(const std::filesystem::path& folder) {
  std::string line;
  std::ifstream marker(folder / "DONE");
  if (std::getline(marker, line) && line.starts_with("status=")) return true;
  // Ordinary folders may also contain a manifest.json or a summary.csv.
  for (auto [file, token] : {std::pair{"summary.csv", "metric"}, {"targets.csv", "target_id"}, {"tracks.csv", "track_id"}}) {
    std::ifstream csv(folder / file);
    if (!std::getline(csv, line)) continue;
    if (line.ends_with('\r')) line.pop_back();
    const auto header = "," + line + ",";
    if (header.find(",run,") != header.npos && header.find("," + std::string(token) + ",") != header.npos) return true;
  }
  std::ifstream manifest(folder / "manifest.json", std::ios::binary);
  if (manifest) {
    const std::string bytes{std::istreambuf_iterator<char>(manifest), std::istreambuf_iterator<char>()};
    auto json = serial::parse_json(bytes);
    if (json.ok && json.value.is_object() && json.value.find("run") &&
        (json.value.find("config") || json.value.find("log") || json.value.find("results"))) return true;
  }
  std::ifstream config(folder / "config.resolved.toml", std::ios::binary);
  if (!config) return false;
  const std::string bytes{std::istreambuf_iterator<char>(config), std::istreambuf_iterator<char>()};
  const auto parsed = serial::parse_toml(bytes);
  if (!parsed.ok()) return false;
  const auto tree = serial::to_json(parsed.root);
  const auto* meta = tree.find("meta");
  const auto* kind = meta ? meta->find("kind") : nullptr;
  return kind && kind->is_string() && kind->as_string() == "SCENARIO" && tree.find("run");
}

}  // namespace sim::gui::results
