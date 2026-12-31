// SPDX-License-Identifier: MIT
#include "gui/model/display_text.hpp"

#include "core/utf8_path.hpp"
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
#include <utility>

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

namespace {

// The seconds of a duration shorter than a millisecond, to the microsecond. Empty for zero and for a longer one.
std::string short_seconds(std::int64_t us) {
  return us != 0 && us > -1000 && us < 1000 ? plain_number(static_cast<double>(us) / 1e6) : std::string();
}

}  // namespace

std::string duration_readout(std::int64_t us) {
  const auto seconds = short_seconds(us);
  return seconds.empty() ? time_readout(us) : seconds + " s";
}

std::string setting_duration(std::int64_t us) {
  return us % 1000 == 0 ? time_readout(us) : plain_number(static_cast<double>(us) / 1e6) + " s";
}

std::string time_range(std::int64_t start, std::int64_t end) {
  auto left = time_readout(start);
  left.resize(left.size() - 2);
  return left + " – " + time_readout(end);
}

std::string interval_duration(std::int64_t us, std::int64_t span) {
  return span < 1000000 ? txt_ms(us) + " ms" : duration_readout(us);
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

std::string unused_setting(std::string_view label, std::string_view path, std::string_view recorded) {
  constexpr std::string_view marker = "is not used by variant ";
  const auto at = recorded.find(marker);
  if (at == recorded.npos) return {};
  if (path.starts_with("radar.dwell_")) return std::string(label) + " is not used with one length for all dwells.";
  const auto start = at + marker.size();
  const auto choice = variant_text(recorded.substr(start, recorded.find(' ', start) - start));
  return std::string(label) + " is not used by " + (choice.recognized ? choice.name : "the selected method") + ".";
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

namespace {

// "CH10 10.4.2", "CH05 EQ-05-060", "EQ-10-008" or a section number of three parts.
bool is_reference(std::string_view part) {
  constexpr std::string_view digits = "0123456789";
  if (part.starts_with("EQ-")) return true;
  if (part.starts_with("CH")) return part.size() >= 4 && part.substr(2, 2).find_first_not_of(digits) == part.npos;
  return std::ranges::count(part, '.') == 2 && part.find_first_not_of("0123456789.") == part.npos;
}

std::string with_period(std::string sentence) {
  if (!sentence.ends_with('.')) sentence += '.';
  return sentence;
}

// The recorded length after name, in meters; empty without one.
std::optional<double> recorded_length(std::string_view recorded, std::string_view name) {
  const auto at = recorded.find(name);
  double value = 0;
  if (at == recorded.npos ||
      std::from_chars(recorded.data() + at + name.size(), recorded.data() + recorded.size(), value).ec != std::errc{})
    return std::nullopt;
  return value;
}

// The reason for a rule whose recorded text states the condition or the settings instead of what is wrong; "" for any
// other rule.
std::string_view rule_reason(std::string_view recorded) {
  constexpr std::pair<std::string_view, std::string_view> kReasons[] = {
      {"X2:", "A band requests more dwells than the radar allows in one look."},
      {"X3:", "Every range band needs a lower edge, a dwell count and a revisit period."},
      {"X25: band_edges_m", "The first range band must start at zero. The other lower edges must increase."},
      {"X25: periods_us", "the periods must increase, and each must be a multiple of the previous one"},
      {"X25: values", "the values must be in ascending order. Equal values are allowed."},
      {"X30:",
       "The shortest dwell is longer than the longest dwell. Raise the longest dwell, or select one length for all "
       "dwells."}};
  for (const auto& [rule, reason] : kReasons)
    if (recorded.starts_with(rule)) return reason;
  return {};
}

// The sentence for "the nominal utilization estimate reaches <share> at <time> us"; "" for a text of another form.
std::string peak_load(std::string_view recorded) {
  constexpr std::string_view kReaches = " estimate reaches ", kAt = " at ";
  const auto from = recorded.find(kReaches);
  if (from == recorded.npos) return {};
  recorded.remove_prefix(from + kReaches.size());
  const char* const end = recorded.data() + recorded.size();
  double share = 0;
  std::int64_t t_us = 0;
  const auto number = std::from_chars(recorded.data(), end, share);
  const std::string_view rest(number.ptr, end);
  if (number.ec != std::errc{} || !rest.starts_with(kAt) ||
      std::from_chars(rest.data() + kAt.size(), end, t_us).ec != std::errc{})
    return {};
  return "The estimated requested utilization reaches " + share_text(share) + " at " + time_readout(t_us) +
         ". The estimate counts search and the tracking jobs of the static revisit table of each track class, "
         "whatever the selected policy requests. At 100 %, these jobs would occupy one antenna continuously.";
}

}  // namespace

std::string plain_reason(std::string_view rule, std::string_view recorded) {
  if (rule == "CFG_LAMBDA") return "the run duration is outside the reference range for the false-deletion bound";
  if (rule == "SCN_HIGHLOAD")
    if (auto sentence = peak_load(recorded); !sentence.empty()) return sentence;
  if (rule == "CFG_SEARCH_GRID") {
    constexpr std::pair<std::string_view, std::string_view> kReasons[] = {
        {"B_s is not shorter", "it must be shorter than the reservation period"},
        {"s is not a multiple of t_d", "it must be a multiple of the shortest dwell"},
        {"T_f / n_s is not an integer", "it must be a multiple of the number of dwells per frame"},
        {"is not longer than C_s",
         "the time for each dwell of the frame must be longer than the shortest dwell and the beam switch time together"}};
    for (const auto& [part, reason] : kReasons)
      if (recorded.find(part) != recorded.npos) return std::string(reason);
  }
  if (const auto reason = rule_reason(recorded); !reason.empty()) return std::string(reason);
  // "X28: ..."
  if (recorded.size() > 1 && recorded[0] == 'X' && recorded[1] >= '0' && recorded[1] <= '9')
    if (const auto end = recorded.find(": "); end != recorded.npos) recorded.remove_prefix(end + 2);
  std::string out;
  while (!recorded.empty()) {
    const auto open = recorded.find('(');
    const auto close = recorded.find(')', open == recorded.npos ? open : open + 1);
    if (open == recorded.npos || close == recorded.npos) break;
    out += recorded.substr(0, open);
    std::string kept;
    for (auto rest = recorded.substr(open + 1, close - open - 1); !rest.empty();) {
      const auto comma = rest.find(", ");
      const auto part = rest.substr(0, comma);
      if (!is_reference(part)) kept += std::string(kept.empty() ? "" : ", ") + std::string(part);
      rest.remove_prefix(comma == rest.npos ? rest.size() : comma + 2);
    }
    recorded.remove_prefix(close + 1);
    if (!kept.empty()) out += "(" + kept + ")";
    else if (out.ends_with(' ')) out.pop_back();
  }
  out += recorded;
  // A reference in the sentence itself: "... of CH05 EQ-05-063 ..."
  if (const auto at = out.find(" of CH"); at != out.npos && is_reference(std::string_view(out).substr(at + 4))) {
    const auto chapter = out.find(' ', at + 4);
    out.erase(at, chapter == out.npos ? out.npos : out.find(' ', chapter + 1) - at);
  }
  return out;
}

std::string target_finding(std::string_view rule, std::string_view target, std::string_view recorded) {
  const std::string subject = "Target " + std::string(target);
  if (rule == "SCN_NEVER_COVERED") return subject + " was outside radar coverage at every check.";
  if (rule == "SCN_SPAWN_COVERAGE") {
    constexpr std::pair<std::string_view, std::string_view> kCauses[] = {
        {"(FOV_ANGLE)", "its direction is outside the radar field of view"},
        {"(RANGE_WINDOW)", "its range is outside the receiver's range window"},
        {"(EARTH_BLOCK)", "the Earth obstructs the line of sight"}};
    for (const auto& [token, cause] : kCauses)
      if (recorded.find(token) != recorded.npos)
        return subject + " appears outside radar coverage: " + std::string(cause) + ".";
  }
  if (rule == "SCN_NOCUE") {
    if (const auto range = recorded_length(recorded, "cue_range_m = "))
      return subject + " gets no cue. It is never inside radar coverage within its cue range of " +
             decimal_text(*range, 0) + " m.";
  }
  if (rule == "SCN_TEMPLATE") {
    const auto reached = recorded_length(recorded, "the AWAY turn takes the slant range to ");
    const auto limit = recorded_length(recorded, "receive window upper limit ");
    if (reached && limit) {
      int places = 0;  // as many as the two lengths need to differ
      while (places < 3 && decimal_text(*reached, places) == decimal_text(*limit, places)) ++places;
      return subject + ": a turn away from the radar takes it to a slant range of " + decimal_text(*reached, places) +
             " m, beyond the maximum receiving range of " + decimal_text(*limit, places) + " m.";
    }
  }
  return with_period(subject + ": " + plain_reason(rule, recorded));
}

std::string stopped_check(std::string_view rule, std::string_view recorded) {
  const auto code = recorded.find(" stopped: E-");
  if (code == recorded.npos || rule.empty()) return {};
  std::string sentence(recorded.substr(0, code + std::string_view(" stopped").size()));
  const auto at = recorded.find(rule, code);
  const auto reason = at == recorded.npos ? std::string_view() : recorded.substr(at + rule.size());
  if (reason.starts_with(": ")) return with_period(sentence + ": " + plain_reason(rule, reason.substr(2)));
  return sentence + (rule == "MEMORY"                                   ? " because the memory was not sufficient."
                     : recorded.find("E-NUM", code) != recorded.npos ? " because a numerical calculation failed."
                                                                        : " because of an internal error.");
}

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
std::string slack_seconds(std::int64_t us) {
  auto seconds = short_seconds(us);
  return seconds.empty() ? decimal_text(us / 1e6, 3) : seconds;
}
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
      {"ALL", "All"}, {"KIND_TRACK", "Track"}, {"KIND_INIT", "Start tracks"}, {"DECISION", "Decision holds"},
      {"KIND_CONFIRM", "Confirm tracks"}, {"KIND_SEARCH", "Search"}, {"WORST", "Worst class"},
      {"CLASS_AIRCRAFT", "Aircraft"}, {"NO_COVERAGE", "Outside coverage"}, {"NO_CUE", "No initial cue"},
      {"SHORT", "Insufficient observation time"}};
  for (const auto& [code, name] : names) if (code == value) return std::string(name);
  const auto label = variant_text(value);
  return label.recognized ? label.name : "Other group";
}

std::string stop_reason(std::string_view status, std::string_view message, std::string_view rule) {
  const auto known = variant_text(status);
  std::string reason = known.recognized ? known.tooltip : "";
  if (status == "ABORT_RESOURCE") {
    if (rule == "PLUGIN_META") reason = "The scheduling policy could not be created.";
    else if (rule == "TIME_OVERFLOW") reason = "A time of this run is outside the range that PHAROS supports.";
  }
  if (status == "ABORT_PLUGIN" || status == "ABORT_RESOURCE") {
    if (message.starts_with(rule) && message.substr(rule.size()).starts_with(": ")) message.remove_prefix(rule.size() + 2);
    if (!message.empty()) reason += "\n" + std::string(message);
  }
  return reason;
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
  const auto path = core::path_from_utf8(folder);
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
