// SPDX-License-Identifier: MIT
// Small display helpers the shell needs: the 12 speed steps of 13.2.4 and the time strings of EQ-13-020 (status bar).
// txt_s / txt_ms are the one implementation of EQ-13-020 in the GUI: the display-rules package (gui/display/
// number_text.hpp, TV-GUI-010) names them display::txt_s / display::txt_ms, and the shell builds without that package.
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
#pragma once

#include <array>
#include <vector>
#include <cstdint>
#include <string>
#include <string_view>
#include <optional>

#include <pharos/types.hpp>

namespace sim::gui {
enum class GuiState : std::uint8_t;
class Strings;
struct RunStatic;
const char* state_label(const Strings& str, GuiState state);

// 13.2.4 speed list in list order: x0.1 .. x1000, then maximum (0).
inline constexpr std::array<std::int64_t, 12> kSpeedSteps{100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000,
                                                         100000, 1000000, 0};
// Next step up / down the list (keys + and -). A speed not in the list (a GuiParams::pacing_speed_permille value) moves to
// the nearest step in that direction.
std::int64_t speed_step_up(std::int64_t s_pm) noexcept;
std::int64_t speed_step_down(std::int64_t s_pm) noexcept;
// "\xC3\x97" "0.1", ... "\xC3\x97" "1000" (U+00D7 multiplication sign); empty for 0 (the caller shows the max word).
std::string speed_factor_text(std::int64_t s_pm);

// EQ-13-020: txt_s(t) = sgn(t) floor(|t| / 10^6) . pad_6(|t| mod 10^6); txt_ms the same with 10^3 and pad_3.
std::string txt_s(std::int64_t t_us);
std::string txt_ms(std::int64_t t_us);

// Use for simulation clocks and selected times, supplied as integer microseconds.
std::string separation_finding(std::int64_t target, std::string_view recorded);
// The sentence for a recorded setting that the selected variant of its model does not use; "" for any other finding.
// label is the name of the setting on the page.
std::string unused_setting(std::string_view label, std::string_view path, std::string_view recorded);
std::string affected_target(std::int64_t id, std::string_view name);
// The reason in a recorded finding of the input check, without the number of its rule and without references to
// chapters and equations. A reason that the record gives in symbols of an equation is put into words.
std::string plain_reason(std::string_view rule, std::string_view recorded);
// The sentence for a finding about a whole target; target is its name on the page.
std::string target_finding(std::string_view rule, std::string_view target, std::string_view recorded);
// The sentence for a check that stopped, recorded as "<check> stopped: <error class> <rule>: <reason>"; "" for any other
// finding.
std::string stopped_check(std::string_view rule, std::string_view recorded);
std::string reporting_population(std::string_view value);
std::string save_failure_headline(std::int64_t last_us);
// Why a run stopped, from the status of the run and the message and rule of its stop record; "" for an unknown status.
// For policy and resource errors, the recorded detail follows on a second line without its leading rule name.
std::string stop_reason(std::string_view status, std::string_view message, std::string_view rule);
std::string time_readout(std::int64_t microseconds);
// Use for a lateness, a slack, a beam switch and any other duration that is not a point in time: time_readout(), but
// with the microseconds of a duration shorter than a millisecond, which would read zero without them.
std::string duration_readout(std::int64_t microseconds);
// Use for a duration of the configuration: time_readout(), but with every digit of a fraction of a millisecond.
std::string setting_duration(std::int64_t microseconds);
std::string time_range(std::int64_t start, std::int64_t end);
std::string interval_duration(std::int64_t us, std::int64_t span);
std::string interval_heading(std::int64_t start, std::int64_t end);
// Use for ratios displayed as a percentage, including table cells.
std::string share_text(double fraction);
inline std::string_view gui_file_description(std::string_view file, std::string_view description) {
  return file == "README.txt" ? "A guide to the files and columns in this folder." : description;
}
// Use for editable numbers, axes and nominal durations; emits a decimal without an exponent.
std::string plain_number(double value);
// Use for counts in lists and tables. Identifiers and seeds retain their recorded digits.
std::string probability_text(double value);
std::string decimal_text(double value, int places);
std::string signed_difference(std::string formatted_value, bool positive, std::string_view unit);
std::string slack_seconds(std::int64_t us);
std::string count_text(std::int64_t count, std::string_view singular, std::string_view plural);
std::string time_tick(double seconds);
std::string target_label(std::int64_t id, std::string_view recorded_name = {});
std::string target_label(const RunStatic* source, std::int64_t id);
std::string baseline_line(bool differs, const std::vector<std::string>& fields);
std::string saved_time(const std::string& folder);
std::array<std::string, 4> rail_identity(std::string_view identity);
std::string numeric_list(std::string_view path, const std::vector<double>& values, std::string_view unit);
std::string grouped_integer(std::int64_t count);
// Use for recorded fields in details and Copy exact value. Retains the original representation.
std::string exact_value(std::string_view recorded);
std::string copy_confirmation(std::string_view label, std::string_view payload, std::string_view recorded_unit);

struct MissingReadout {
  std::string value, hint;
};
MissingReadout missing_readout(std::string_view reason, std::string_view recording_level = {});
// Use for exact integer timestamps when the recorded unit is microseconds.
std::string exact_time(std::int64_t microseconds);
// Supply a policy name resolved by display_policy_name and the configured duration.
std::string run_identity(std::string_view scenario, std::string_view policy, std::string_view seed,
                         std::string_view number, std::optional<std::int64_t> duration_us,
                         std::string_view recording, std::string_view status = {});

// CH12 12.1.1 run folder tag s<M>-r<run> with the run number padded to at least 5 digits (EQ-13-006).
std::string run_tag(std::int64_t master_seed, std::uint32_t run_index);

}  // namespace sim::gui
