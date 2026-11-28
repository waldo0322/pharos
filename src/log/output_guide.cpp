// SPDX-License-Identifier: MIT
#include "log/output_guide.hpp"

#include <algorithm>
#include <stdexcept>

namespace sim::log {
namespace {

struct GuideEntry {
  std::string_view file, row, body;
};

constexpr GuideEntry entries[] = {
#include "log/output_guide_data.inc"
};

}  // namespace

std::string output_guide(std::span<const std::string_view> files) {
  std::string inventory = "File                     Contents / one row\n";
  std::string sections;
  std::size_t found = 0;
  for (const GuideEntry& entry : entries) {
    if (entry.file != "README.txt") {
      if (std::find(files.begin(), files.end(), entry.file) == files.end()) continue;
      ++found;
    }
    inventory += entry.file;
    inventory.append(entry.file.size() < 25 ? 25 - entry.file.size() : 1, ' ');
    inventory += entry.row;
    inventory += '\n';
    if (!entry.body.empty()) {
      sections += '\n';
      sections += entry.file;
      sections += '\n';
      sections += entry.body;
    }
  }
  if (found != files.size()) throw std::logic_error("output guide has a missing or duplicate file definition");
  inventory += "\nColumns follow the CSV header from left to right. Units are in brackets.\n"
               "[none] means the field has no physical unit, as with an ID or a count.\n"
               "Simulation times start at zero. One second is 1,000,000 microseconds.\n"
               "An empty field is a missing or inapplicable value. A zero is a recorded value.\n"
               "Boolean flags use 1 for yes and 0 for no. A header alone means there are no data rows.\n";
  return inventory + sections;
}

}  // namespace sim::log
