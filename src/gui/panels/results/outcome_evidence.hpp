// SPDX-License-Identifier: MIT
#pragma once

#include "gui/panels/results/csv_text.hpp"

#include <filesystem>
#include "core/serial/json.hpp"

namespace sim::gui::results {

struct OutcomeEvidence {
  std::string evaluation;
  std::vector<std::string> events;
  std::vector<std::size_t> event_records;
  bool evaluator_available = false, outcome_matched = false, events_available = false;
};

OutcomeEvidence read_outcome_evidence(const std::filesystem::path& folder, const CsvText& outcomes,
                                      std::size_t row, bool analyst, const serial::Value* manifest = nullptr);
}  // namespace sim::gui::results
