// SPDX-License-Identifier: MIT
#include "gui/model/display_text.hpp"

#include "gui/model/gui_fsm.hpp"
#include "gui/model/run_static.hpp"
#include "gui/model/strings.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <cmath>
#include <chrono>
#include <ctime>
#include <filesystem>

namespace sim::gui {

const char* state_label(const Strings& str, GuiState state) {
  constexpr std::array states{K("identity.empty"), K("identity.edit"), K("identity.ready"), K("identity.starting"),
                              K("identity.running"), K("identity.paused"), K("identity.stepping"), K("identity.finalizing"),
                              K("identity.finished"), K("identity.aborted"), K("identity.replay"), K("identity.compare")};
  return str.tr(states[static_cast<std::size_t>(state)]);
}

namespace {

constexpr std::size_t kListed = kSpeedSteps.size() - 1;  // the finite steps (maximum excluded)

std::string padded(std::uint64_t v, int width) {
  std::string s = std::to_string(v);
  if (static_cast<int>(s.size()) < width) s.insert(0, static_cast<std::size_t>(width) - s.size(), '0');
  return s;
}

std::string fixed_text(std::int64_t t, std::uint64_t unit, int width) {
  // |t| without overflow at INT64_MIN.
  const std::uint64_t a = t < 0 ? 0u - static_cast<std::uint64_t>(t) : static_cast<std::uint64_t>(t);
  std::string s = t < 0 ? "-" : "";
  s += std::to_string(a / unit);
  s += '.';
  s += padded(a % unit, width);
  return s;
}

}  // namespace

std::int64_t speed_step_up(std::int64_t s_pm) noexcept {
  if (s_pm == 0) return 0;
  for (std::size_t i = 0; i < kListed; ++i) {
    if (kSpeedSteps[i] > s_pm) return kSpeedSteps[i];
  }
  return 0;
}

std::int64_t speed_step_down(std::int64_t s_pm) noexcept {
  if (s_pm == 0) return kSpeedSteps[kListed - 1];
  for (std::size_t i = kListed; i-- > 0;) {
    if (kSpeedSteps[i] < s_pm) return kSpeedSteps[i];
  }
  return kSpeedSteps[0];
}

std::string speed_factor_text(std::int64_t s_pm) {
  if (s_pm <= 0) return {};
  std::string s = "\xC3\x97" + std::to_string(s_pm / 1000);
  std::int64_t frac = s_pm % 1000;
  if (frac != 0) {
    std::string f = padded(static_cast<std::uint64_t>(frac), 3);
    while (!f.empty() && f.back() == '0') f.pop_back();
    s += '.';
    s += f;
  }
  return s;
}

std::string txt_s(std::int64_t t_us) { return fixed_text(t_us, 1000000u, 6); }
std::string txt_ms(std::int64_t t_us) { return fixed_text(t_us, 1000u, 3); }

std::string time_readout(std::int64_t us) {
  const auto magnitude = us < 0 ? 0u - static_cast<std::uint64_t>(us) : static_cast<std::uint64_t>(us);
  const auto ms = (magnitude + 500) / 1000;
  return std::format("{}{}.{:03} s", us < 0 && ms ? "−" : "", ms / 1000, ms % 1000);
}

std::string time_range(std::int64_t start, std::int64_t end) {
  auto left = time_readout(start);
  left.resize(left.size() - 2);
  return left + " – " + time_readout(end);
}

std::string interval_duration(std::int64_t us, std::int64_t span) {
  return span < 1000000 ? txt_ms(us) + " ms" : time_readout(us);
}

std::string interval_heading(std::int64_t start, std::int64_t end) {
  const auto span = end - start;
  const auto range = span < 1000000 ? txt_s(start) + " – " + txt_s(end) + " s" : time_range(start, end);
  return "Interval " + range + " · " + interval_duration(span, span);
}

std::string share_text(double fraction) {
  return std::isfinite(fraction) ? std::format("{:.2f} %", fraction * 100) : "Unavailable";
}

std::string plain_number(double value) {
  if (!std::isfinite(value)) return "Unavailable";
  if (value == 0) return "0";
  char buffer[768];
  const auto end = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed);
  return value < 0 ? "−" + std::string(buffer + 1, end.ptr) : std::string(buffer, end.ptr);
}

std::string grouped_integer(std::int64_t count) {
  auto text = std::to_string(count);
  const std::size_t first = count < 0 ? 1 : 0;
  for (auto i = text.size(); i > first + 3; i -= 3) text.insert(i - 3, 1, ',');
  if (first) text.replace(0, 1, "−");
  return text;
}

std::string exact_value(std::string_view recorded) { return std::string(recorded); }

std::string copy_confirmation(std::string_view label, std::string_view payload, std::string_view recorded_unit) {
  const auto value = payload.substr(0, payload.find('\t'));
  std::string result = "Copied exact value of " + std::string(label) + ": " + std::string(value);
  if (!recorded_unit.empty() && !value.ends_with(" " + std::string(recorded_unit)))
    result += " " + std::string(recorded_unit);
  return result;
}

MissingReadout missing_readout(std::string_view reason, std::string_view recording_level) {
  if (!recording_level.empty())
    return {"Unavailable", "Not recorded at Recording level " + std::string(recording_level) + "."};
  return {"—", std::string(reason)};
}
std::string exact_time(std::int64_t microseconds) { return std::to_string(microseconds) + " µs"; }

std::string separation_finding(std::int64_t target, std::string_view recorded) {
  constexpr std::string_view marker = "with target id ";
  const auto at = recorded.find(marker);
  std::int64_t other = 0;
  if (at == recorded.npos || std::from_chars(recorded.data()+at+marker.size(),
      recorded.data()+recorded.size(), other).ec != std::errc{})
    return std::format("Target {} violated the configured minimum separation.", target);
  const auto check = recorded.find("ONE-WAY") != recorded.npos ? " (one-way check)" :
                     recorded.find("TWO-WAY") != recorded.npos ? " (two-way check)" : "";
  return std::format("Target {} comes closer than the minimum separation to target {}{}.", target, other, check);
}

std::string target_label(std::int64_t id, std::string_view recorded_name) {
  if (recorded_name.empty() || recorded_name == std::to_string(id)) return std::to_string(id);
  return std::format("{} ({})", recorded_name, id);
}
std::string target_label(const RunStatic* source, std::int64_t id) {
  if (source) for (const auto& target : source->targets)
    if (target.target_id == id) return target_label(id, target.label);
  return target_label(id);
}

std::string affected_target(std::int64_t id, std::string_view name) { return target_label(id, name); }

std::string decimal_text(double value, int places) {
  if (!std::isfinite(value)) return "Unavailable";
  auto text = std::format("{:.{}f}", value, std::clamp(places, 0, 15));
  const auto point = text.find('.');
  const auto first = text.front() == '-' ? 1u : 0u;
  for (auto i = point == text.npos ? text.size() : point; i > first + 3; i -= 3) text.insert(i - 3, 1, ',');
  if (first) text.replace(0, 1, "−");
  return text;
}
std::string probability_text(double value) {
  if (!std::isfinite(value) || value < 0 || value > 1) return "Unavailable";
  return value > .9999 ? "> 0.9999" : decimal_text(value, 4);
}
std::string signed_difference(std::string text, bool positive, std::string_view unit) {
  if (positive) text.insert(0, 1, '+');
  if (!unit.empty()) text += " " + std::string(unit);
  return text;
}
std::string slack_seconds(std::int64_t us) { return decimal_text(us / 1e6, 3); }
std::string time_tick(double seconds) { return plain_number(seconds); }
std::string count_text(std::int64_t count, std::string_view singular, std::string_view plural) {
  return std::format("{} {}", grouped_integer(count), count == 1 ? singular : plural);
}
std::array<std::string, 4> rail_identity(std::string_view identity) {
  std::array<std::string,4> lines;
  constexpr std::string_view sep = " · ";
  // The scenario and policy can both be absent in a damaged folder. Labeled
  // fields must keep their meaning even when an earlier field is unavailable.
  bool scenario = false;
  while (!identity.empty()) {
    const auto at = identity.find(sep);
    const auto part = identity.substr(0, at);
    const bool state = !scenario && (part == "Completed" || part == "Stopped by user" ||
        part == "Failed" || part == "Not saved" || part == "Paused" || part == "Running");
    if (!state) {
      const auto line = part.starts_with("Recording level ") ? 3 : part.starts_with("Run number ") ||
          part.ends_with(" s") ? 2 : part.starts_with("Seed ") || scenario ? 1 : 0;
      if (!lines[line].empty()) lines[line] += sep;
      lines[line] += part;
      scenario = true;
    }
    if (at == identity.npos) break;
    identity.remove_prefix(at + sep.size());
  }
  return lines;
}

std::string reporting_population(std::string_view value) {
  constexpr std::pair<std::string_view, std::string_view> names[] = {
      {"ALL", "All"}, {"KIND_TRACK", "Track"}, {"KIND_INIT", "Start tracks"}, {"DECISION", "Beam stops"},
      {"KIND_CONFIRM", "Confirm tracks"}, {"KIND_SEARCH", "Search"}, {"WORST", "Worst class"},
      {"CLASS_AIRCRAFT", "Aircraft"}, {"NO_COVERAGE", "Outside coverage"}, {"NO_CUE", "No initial cue"},
      {"SHORT", "Insufficient observation time"}};
  for (const auto& [code, name] : names) if (code == value) return std::string(name);
  const auto label = variant_text(value);
  return label.recognized ? label.name : "Other group";
}

std::string save_failure_headline(std::int64_t last_us) {
  return last_us >= 0 ? "Results not saved at " + time_readout(last_us) + " · The run folder could not be completed." :
      "Results not saved before start · PHAROS could not create the run folder.";
}

std::string run_identity(std::string_view scenario, std::string_view policy, std::string_view seed,
                         std::string_view number, std::optional<std::int64_t> duration_us,
                         std::string_view recording, std::string_view status) {
  std::string identity;
  const auto add = [&](std::string_view label, std::string_view value) {
    if (value.empty()) return;
    if (!identity.empty()) identity += " · ";
    identity.append(label).append(value);
  };
  if (status == "OK") status = "Completed";
  else if (status == "ABORT_USER") status = "Stopped by user";
  else if (status == "ABORT_IO") status = "Not saved";
  else if (status.starts_with("ABORT")) status = "Failed";
  add("", status);
  add("", scenario);
  add("", policy);
  add("Seed ", seed);
  add("Run number ", number);
  if (duration_us) add("", plain_number(*duration_us / 1e6) + " s");
  add("Recording level ", recording);
  return identity;
}

std::string baseline_line(bool differs, const std::vector<std::string>& fields) {
  if (fields.empty()) return differs ? "No changes from Baseline A." : "";
  std::string line = differs ? "Differs from A: " : "Same as A: ";
  bool first = true;
  for (const auto& field : fields) {
    if (!first) line += " · ";
    line += field;
    first = false;
  }
  return line;
}

std::string numeric_list(std::string_view path, const std::vector<double>& values, std::string_view unit) {
  if (values.empty()) return "None";
  const bool pair = values.size() == 2 && path.find("target_group") != path.npos &&
      (path.ends_with(".alt_m") || path.ends_with(".slant_range_m") || path.ends_with(".spawn_us") ||
       path.ends_with(".speed_mps") || path.ends_with(".bearing_deg") || path.ends_with(".altitude_m"));
  const bool seconds = unit == "us" || unit == "µs" || unit == "μs";
  std::string out;
  for (const auto v : values) {
    auto number = plain_number(seconds ? v / 1e6 : v);
    const auto start = number.starts_with('-') ? 1u : 0u;
    for (auto pos = std::min(number.size(), number.find('.')); pos > start + 3; pos -= 3)
      number.insert(pos - 3, 1, ',');
    if (!out.empty()) out += pair ? " – " : ", ";
    out += number;
  }
  if (!unit.empty()) { out += ' '; out += seconds ? "s" : unit; }
  return out;
}

std::string saved_time(const std::string& folder) {
  std::error_code ec;
  const auto path = std::filesystem::u8path(folder);
  auto stamp = std::filesystem::last_write_time(path / "DONE", ec);
  if (ec) stamp = std::filesystem::last_write_time(path / "manifest.json", ec);
  if (ec) return "Save time unavailable";
  const auto utc = std::chrono::clock_cast<std::chrono::system_clock>(stamp);
  const auto seconds = std::chrono::system_clock::to_time_t(utc);
  std::tm local{};
  char date[32]{};
  if (localtime_s(&local, &seconds) || !std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M", &local))
    return "Save time unavailable";
  return std::string("saved ") + date;
}

std::string run_tag(std::int64_t master_seed, std::uint32_t run_index) {
  return "s" + (master_seed >= 0 ? std::to_string(master_seed) : "?") + "-r" + padded(run_index, 5);
}

}  // namespace sim::gui
