// SPDX-License-Identifier: MIT
#include "gui/panels/results/outcome_evidence.hpp"
#include "gui/model/display_text.hpp"

#include "gui/model/truth_filter.hpp"
#include "gui/replay/run_files.hpp"

#include <algorithm>
#include <format>
#include <tuple>
#include "gui/panels/results/results_model.hpp"
#include "gui/panels/tables/event_table.hpp"

namespace sim::gui::results {
namespace {
std::optional<CsvText> read_csv(const std::filesystem::path& file) {
  auto bytes = replay::read_whole_file(file);
  return bytes ? CsvText::parse(std::move(*bytes)) : std::nullopt;
}
}

OutcomeEvidence read_outcome_evidence(const std::filesystem::path& folder, const CsvText& outcomes,
                                      std::size_t row, bool analyst, const serial::Value* manifest) {
  OutcomeEvidence out;
  const auto target = outcomes.at(row, "target_id");
  const auto recorded_time = outcomes.at(row, "t_evt_us");
  const auto instant = cell_int(recorded_time);
  const auto target_id = cell_int(target);
  if (!target_id || *target_id < 0 || outcomes.at(row, "run").empty()) return out;
  const auto state = outcomes.at(row, "state");
  if (state != "FAILED" && state != "CENSORED" && state != "EXCLUDED") return out;
  const auto kind = state == "FAILED" ? "EVAL_FAIL" : state == "CENSORED" ? "EVAL_CENSOR" : "EVAL_EXCLUDE";
  if (const auto eval = read_csv(folder / "eval_events.csv")) {
    out.evaluator_available = true;
    for (std::size_t i = 0; i < eval->rows(); ++i) {
      if (eval->at(i, "run") != outcomes.at(row, "run") || eval->at(i, "kind") != kind ||
          eval->at(i, "target_id") != target || cell_int(eval->at(i, "t_evt_us")) != instant ||
          (!instant && (!recorded_time.empty() || !eval->at(i, "t_evt_us").empty())) ||
          (state == "FAILED" && eval->at(i, "cause") != outcomes.at(row, "cause")) ||
          eval->at(i, "sub") != outcomes.at(row, "sub")) continue;
      out.outcome_matched = true;
      if (!analyst) break;  // The scored outcome is public. Exact evaluator fields require Analyst view.
      for (std::size_t c = 0; c < eval->columns(); ++c) {
        if (eval->cell(i, c).empty()) continue;
        out.evaluation += std::string(eval->header(c)) + " = " + std::string(eval->cell(i, c)) + "\n";
      }
      break;
    }
  }
  if (!instant || *instant < 0) return out;
  if (const auto events = read_csv(folder / "events.csv")) {
    out.events_available = true;
    // Keep the six closest visible events within one simulation second of the endpoint.
    using Match = std::pair<std::int64_t, std::size_t>;
    std::vector<Match> nearest;
    const auto primary = cell_int(outcomes.at(row, "primary_track_id"));
    for (std::size_t i = 0; i < events->rows(); ++i) {
      const auto time = cell_int(events->at(i, "t_us"));
      if (!time || *time < 0 || events->at(i, "run") != outcomes.at(row, "run")) continue;
      const auto distance = std::max(*instant, *time) - std::min(*instant, *time);
      if (distance > 1'000'000 || (!analyst && !operator_view_event(events->at(i, "event"), events->at(i, "source"),
                                                                    events->at(i, "code")).visible)) continue;
      const auto visible = operator_view_event(events->at(i, "event"), events->at(i, "source"), events->at(i, "code"));
      const bool same_target = analyst && cell_int(events->at(i, "target_id")) == target_id;
      const bool same_track = primary && *primary >= 0 && (analyst || !visible.blanked(kEvTrack)) &&
                              cell_int(events->at(i, "track_id")) == primary;
      if (!same_target && !same_track) continue;
      const auto event_target = cell_int(events->at(i, "target_id"));
      if (event_target && *event_target >= 0 && *event_target != *target_id) continue;
      const auto item = Match{distance, i};
      nearest.insert(std::lower_bound(nearest.begin(), nearest.end(), item), item);
      if (nearest.size() > 6) nearest.pop_back();
    }
    std::sort(nearest.begin(), nearest.end(), [](const auto& a, const auto& b) {
      return a.second < b.second;
    });
    for (const auto& match : nearest) {
      const auto i = match.second;
      const auto time = *cell_int(events->at(i, "t_us"));
      auto line = std::format("{} · {}", time_readout(time), tables::event_display_name(events->at(i, "event")));

      const auto visible = operator_view_event(events->at(i, "event"), events->at(i, "source"), events->at(i, "code"));
      auto subject = [&](const char* field, const char* label, int column) {
        const auto value = cell_int(events->at(i, field));
        if (value && *value >= 0 && (analyst || !visible.blanked(column)))
          line += std::format(" · {} {}", label, *value);
      };
      subject("track_id", "Track", kEvTrack);
      subject("job_id", "Job", kEvJob);
      line += (analyst && cell_int(events->at(i, "target_id")) == target_id ? " · Target " : " · Primary track of target ") +
              recorded_target(manifest, *target_id);
      out.event_records.push_back(i + 1);
      out.events.push_back(std::move(line));
    }
  }
  return out;
}
}  // namespace sim::gui::results
