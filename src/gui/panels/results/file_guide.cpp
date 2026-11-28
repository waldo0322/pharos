// SPDX-License-Identifier: MIT
#include "gui/panels/results/file_guide.hpp"

#include "gui/model/display_text.hpp"
#include <algorithm>
#include <fstream>
#include "gui/panels/results/csv_text.hpp"
#include "gui/replay/run_files.hpp"

namespace sim::gui::results {
namespace {
struct GuideEntry {
  std::string_view file, role, body;
};
// The generated inventory and column descriptions used by log::output_guide.
constexpr GuideEntry entries[] = {
#include "log/output_guide_data.inc"
};
const GuideEntry* entry(std::string_view file) {
  for (const auto& e : entries) if (file == e.file) return &e;
  return nullptr;
}
}  // namespace

std::string_view file_role(std::string_view file) {
  const auto* e = entry(file);
  if (e) return gui_file_description(file, e->role);
  if (file == "model_card.tex") return "The same account in LaTeX, ready for a paper appendix.";
  return "Unrecognized file.";
}

GuideColumn guide_column(std::string_view file, std::string_view name) {
  const auto* e = entry(file);
  auto body = e ? e->body : std::string_view{};
  while (body.starts_with("  ")) {
    const auto end = body.find('\n');
    auto line = body.substr(2, end == body.npos ? body.npos : end - 2);
    const auto unit = line.find(" [");
    const auto meaning = line.find("] ");
    if (unit != line.npos && meaning != line.npos && line.substr(0, unit) == name) {
      auto unit_name = line.substr(unit + 2, meaning - unit - 2);
      if (unit_name == "square metres") unit_name = "square meters";
      auto description = line.substr(meaning + 2);
      if (file == "targets.csv" && name == "state")
        description = "Final outcome. FAILED = Failed, CENSORED = Ended without scored failure, EXCLUDED = Excluded.";
      return {std::string(name), unit_name, description};
    }
    if (end == body.npos) break;
    body.remove_prefix(end + 1);
  }
  return {std::string(name), {}, {}};
}

std::vector<GuideColumn> read_csv_header(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  std::string line;
  if (!std::getline(input, line)) return {};
  auto header = CsvText::parse(line);
  if (!header) return {};
  std::vector<GuideColumn> columns;
  const auto name = replay::path_to_utf8(path.filename());
  for (std::size_t i = 0; i < header->columns(); ++i) {
    const auto key = header->header(i);
    if (key.empty() || key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != key.npos ||
        std::any_of(columns.begin(), columns.end(), [&](const auto& col) { return col.name == key; })) return {};
    columns.push_back(guide_column(name, key));
  }
  // A damaged data row invalidates the reader even when the header survived.
  while (std::getline(input, line))
    if (static_cast<std::size_t>(std::count(line.begin(), line.end(), ',')) + 1 != columns.size()) return {};
  if (input.bad()) return {};
  return columns;
}
}  // namespace sim::gui::results
