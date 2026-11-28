// SPDX-License-Identifier: MIT
#include "gui/display/number_text.hpp"
#include "gui/model/display_text.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>

#include <pharos/geo.hpp>

#include "core/serial/number.hpp"

namespace sim::gui::display {

namespace {

// Large enough for fixed(x, p) of every finite binary64 with the precisions used on screen (309 integer digits).
constexpr std::size_t kBuf = 768;

std::string to_chars_text(double x, std::chars_format f, int p) {
  if (!std::isfinite(x)) return {};
  std::array<char, kBuf> buf{};
  const std::to_chars_result r = std::to_chars(buf.data(), buf.data() + buf.size(), x, f, p);
  if (r.ec != std::errc{}) return {};
  std::string s(buf.data(), r.ptr);
  // 13.4.4 negative-zero rule: drop the sign when every digit of the rounded text (before an exponent) is 0.
  if (!s.empty() && s.front() == '-') {
    bool all_zero = true;
    for (char c : s) {
      if (c == 'e' || c == 'E') break;
      if (c >= '1' && c <= '9') {
        all_zero = false;
        break;
      }
    }
    if (all_zero) s.erase(0, 1);
  }
  return s;
}

std::uint64_t magnitude(std::int64_t t) noexcept {
  return t < 0 ? 0u - static_cast<std::uint64_t>(t) : static_cast<std::uint64_t>(t);
}

void append_padded(std::string& s, std::uint64_t v, int width) {
  const std::string d = std::to_string(v);
  if (static_cast<int>(d.size()) < width) s.append(static_cast<std::size_t>(width) - d.size(), '0');
  s += d;
}

// True when x is an integer that int64 holds exactly; the integer goes to *out.
bool as_int64(double x, std::int64_t* out) noexcept {
  if (!std::isfinite(x) || x != std::trunc(x)) return false;
  if (!(x >= -0x1p63 && x < 0x1p63)) return false;
  *out = static_cast<std::int64_t>(x);
  return true;
}

bool ends_with(std::string_view s, std::string_view suffix) noexcept {
  return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

enum class SummaryRule : std::uint8_t { DEC2, US_MS3, DEC4, DEC3, GENERAL4 };

struct SummarySuffix {
  std::string_view suffix;
  SummaryRule rule;
  std::string_view unit;
};

// Suffixes of the CH12 12.6.4 token table. Every suffix starts with '_', so at most one of them matches a token.
constexpr std::array<SummarySuffix, 8> kSummarySuffixes{{
    {"_MPS2", SummaryRule::DEC2, "m/s\xC2\xB2"},
    {"_MPS", SummaryRule::DEC2, "m/s"},
    {"_M", SummaryRule::DEC2, "m"},
    {"_US", SummaryRule::US_MS3, "ms"},
    {"_DB", SummaryRule::DEC2, "dB"},
    {"_FRAC", SummaryRule::DEC4, ""},
    {"_S", SummaryRule::DEC3, "s"},
    {"_JPS", SummaryRule::GENERAL4, "J/s"},
}};

const SummarySuffix* summary_suffix(std::string_view metric) noexcept {
  for (const SummarySuffix& s : kSummarySuffixes) {
    if (ends_with(metric, s.suffix)) return &s;
  }
  return nullptr;
}

// Shift the decimal point in the rounded digits. Scaling a double before formatting
// can collapse two adjacent recorded values to the same percentage or millisecond.
std::string scaled_decimal(double value, int places, int shift) {
  auto digits = fixed_text(std::abs(value), places + shift);
  const auto point = digits.find('.');
  if (point != digits.npos) digits.erase(point, 1);
  if (digits.size() <= static_cast<std::size_t>(places))
    digits.insert(0, places + 1 - digits.size(), '0');
  if (places) digits.insert(digits.size() - places, 1, '.');
  const auto first = digits.find_first_not_of('0');
  if (first == digits.npos) digits = "0";
  else if (first) digits.erase(0, first - (digits[first] == '.'));
  for (auto pos = std::min(digits.size(), digits.find('.')); pos > 3; pos -= 3)
    digits.insert(pos - 3, 1, ',');
  if (value < 0 && digits.find_first_of("123456789") != digits.npos) digits.insert(0, "−");
  return digits;
}

}  // namespace

std::string fixed_text(double x, int decimals) { return to_chars_text(x, std::chars_format::fixed, decimals); }
std::string scientific_text(double x, int decimals) { return to_chars_text(x, std::chars_format::scientific, decimals); }
std::string general_text(double x, int precision) { return to_chars_text(x, std::chars_format::general, precision); }

std::string clock_text(std::int64_t t_us) {
  const std::uint64_t a = magnitude(t_us);
  std::string s = t_us < 0 ? "-" : "";
  s += std::to_string(a / 3600000000u);
  s += ':';
  append_padded(s, (a / 60000000u) % 60u, 2);
  s += ':';
  append_padded(s, (a / 1000000u) % 60u, 2);
  s += '.';
  append_padded(s, a % 1000000u, 6);
  return s;
}

std::string txt_p(double p) {
  if (std::isnan(p)) return {};
  if (p == 0.0) return "0";
  if (p == 1.0) return "1";
  constexpr double kLo = 1e-4;
  constexpr double kHi = 1.0 - 1e-4;  // the binary64 value of 0.9999
  if (p > 0.0 && p < kLo) return scientific_text(p, 2);
  if (p >= kLo && p <= kHi) return fixed_text(p, 4);
  if (p > kHi && p < 1.0) return "1-" + scientific_text(1.0 - p, 2);
  return fixed_text(p, 4);
}

std::string txt_db(double y) {
  if (std::isnan(y)) return {};
  if (y > 1e-10) return fixed_text(10.0 * std::log10(y), 2);
  return "<=-100.00";
}

std::string shortest_text(double x) {
  const serial::NumberText t = serial::format_txt(x);
  return t.ok ? std::string(t.view()) : std::string();
}

std::string display_copy_text(double x, std::string_view eq_id) {
  std::string s = shortest_text(x);
  if (s.empty()) return s;
  s += '\t';
  s += eq_id;
  return s;
}

std::string quantity_text(double x, Quantity q) {
  if (!std::isfinite(x)) return {};
  std::int64_t i = 0;
  switch (q) {
    case Quantity::TIME: return as_int64(x, &i) ? txt_s(i) : fixed_text(x / 1e6, 6);
    case Quantity::DURATION: return as_int64(x, &i) ? txt_ms(i) : fixed_text(x / 1e3, 3);
    case Quantity::RANGE: return fixed_text(x / 1000.0, 3);
    case Quantity::POSITION: return fixed_text(x, 1);
    case Quantity::ANGLE: return fixed_text(geo::rad_to_deg(x), 3);
    case Quantity::BEAMWIDTHS: return fixed_text(x, 3);
    case Quantity::SPEED: return fixed_text(x, 1);
    case Quantity::ACCEL: return fixed_text(x, 2);
    case Quantity::DETSTAT: return txt_db(x);
    case Quantity::DECIBEL: return fixed_text(x, 2);
    case Quantity::PROBABILITY: return txt_p(x);
    case Quantity::RATIO: return fixed_text(x, 4);
    case Quantity::COVARIANCE: return scientific_text(x, 2);
    case Quantity::COUNT: return as_int64(x, &i) ? std::to_string(i) : general_text(x, 4);
    case Quantity::FLAG: return x != 0.0 ? "1" : "0";
    case Quantity::TOKEN:
    case Quantity::PLAIN: return general_text(x, 4);
  }
  return general_text(x, 4);
}

std::string quantity_text(std::int64_t v, Quantity q) {
  switch (q) {
    case Quantity::TIME: return txt_s(v);
    case Quantity::DURATION: return txt_ms(v);
    case Quantity::COUNT:
    case Quantity::TOKEN:
    case Quantity::PLAIN: return std::to_string(v);
    case Quantity::FLAG: return v != 0 ? "1" : "0";
    default: return quantity_text(static_cast<double>(v), q);
  }
}

std::string summary_value_text(std::string_view metric, std::string_view form, std::string_view value) {
  if (value.empty()) return {};
  double x = 0.0;
  const std::from_chars_result r = std::from_chars(value.data(), value.data() + value.size(), x);
  if (r.ec != std::errc{} || r.ptr != value.data() + value.size() || !std::isfinite(x)) return std::string(value);
  std::int64_t i = 0;
  if (form == "COUNT") return as_int64(x, &i) ? std::to_string(i) : std::string(value);
  const SummarySuffix* s = summary_suffix(metric);
  const SummaryRule rule = s != nullptr ? s->rule : SummaryRule::GENERAL4;
  switch (rule) {
    case SummaryRule::DEC2: return fixed_text(x, 2);
    case SummaryRule::US_MS3: return scaled_decimal(x, 3, -3);
    case SummaryRule::DEC4: return fixed_text(x, 4);
    case SummaryRule::DEC3: return fixed_text(x, 3);
    case SummaryRule::GENERAL4: return general_text(x, 4);
  }
  return general_text(x, 4);
}

std::array<std::string, 3> summary_comparison(std::string_view metric, std::string_view form,
    std::string_view a, std::string_view b, std::string_view delta, std::string_view unit, bool percent) {
  std::array<std::string_view, 3> raw{a, b, delta};
  std::array<std::string, 3> shown{"Unavailable", "Unavailable", "Unavailable"};
  if (form == "COUNT") {
    for (std::size_t i = 0; i < raw.size(); ++i) {
      auto field = raw[i];
      if (field.starts_with('+')) field.remove_prefix(1);
      if (field.empty()) continue;
      std::int64_t count{};
      const auto end = field.data() + field.size();
      const auto parsed = std::from_chars(field.data(), end, count);
      if (parsed.ec != std::errc{} || parsed.ptr != end) continue;
      shown[i] = grouped_integer(count);
      if (i == 2) shown[i] = signed_difference(std::move(shown[i]), count > 0, unit);
    }
    return shown;
  }
  const auto* suffix = summary_suffix(metric);
  const auto rule = suffix ? suffix->rule : SummaryRule::GENERAL4;
  int places = percent || rule == SummaryRule::DEC2 ? 2 :
               rule == SummaryRule::DEC4 ? 4 : rule == SummaryRule::GENERAL4 ? 0 : 3;
  std::array<std::optional<double>, 3> values{};
  for (std::size_t i = 0; i < raw.size(); ++i) {
    auto field = raw[i];
    if (field.starts_with('+')) field.remove_prefix(1);
    if (field.empty()) continue;
    double value{};
    const auto end = field.data() + field.size();
    const auto parsed = std::from_chars(field.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value)) continue;
    values[i] = value;
    if (!percent && rule == SummaryRule::GENERAL4 && i < 2 && value != 0.) {
      // GENERAL4 has four significant digits. Compute decimal places before formatting an exponent.
      places = std::max(places, std::clamp(3 - static_cast<int>(std::floor(std::log10(std::abs(value)))), 0, 15));
    }
  }
  const int shift = percent ? 2 : rule == SummaryRule::US_MS3 ? -3 : 0;
  // 327 fractional places suffice even for the smallest binary64 expressed in ms.
  for (;; ++places) {
    for (std::size_t i = 0; i < values.size(); ++i)
      if (values[i]) shown[i] = scaled_decimal(*values[i], places, shift);
    const bool same_cells = values[0] && values[1] && *values[0] != *values[1] && shown[0] == shown[1];
    const bool zero_delta = values[2] && *values[2] != 0 && shown[2].find_first_of("123456789") == shown[2].npos;
    if ((!same_cells && !zero_delta) || places == 327) break;
  }
  if (values[2]) shown[2] = signed_difference(std::move(shown[2]), *values[2] > 0, percent ? "pp" : unit);
  return shown;
}

std::string_view summary_unit(std::string_view metric) noexcept {
  const SummarySuffix* s = summary_suffix(metric);
  return s != nullptr ? s->unit : std::string_view();
}

std::string_view hash_text(std::string_view hex) noexcept { return hex.substr(0, 16); }

std::string_view to_token(Quantity q) noexcept {
  switch (q) {
    case Quantity::TIME: return "TIME";
    case Quantity::DURATION: return "DURATION";
    case Quantity::RANGE: return "RANGE";
    case Quantity::POSITION: return "POSITION";
    case Quantity::ANGLE: return "ANGLE";
    case Quantity::BEAMWIDTHS: return "BEAMWIDTHS";
    case Quantity::SPEED: return "SPEED";
    case Quantity::ACCEL: return "ACCEL";
    case Quantity::DETSTAT: return "DETSTAT";
    case Quantity::DECIBEL: return "DECIBEL";
    case Quantity::PROBABILITY: return "PROBABILITY";
    case Quantity::RATIO: return "RATIO";
    case Quantity::COVARIANCE: return "COVARIANCE";
    case Quantity::COUNT: return "COUNT";
    case Quantity::FLAG: return "FLAG";
    case Quantity::TOKEN: return "TOKEN";
    case Quantity::PLAIN: return "PLAIN";
  }
  return "PLAIN";
}

std::string_view display_unit(Quantity q, std::string_view record_unit) noexcept {
  switch (q) {
    case Quantity::TIME: return "s";
    case Quantity::DURATION: return "ms";
    case Quantity::RANGE: return "km";
    case Quantity::POSITION: return "m";
    case Quantity::ANGLE: return "deg";
    case Quantity::SPEED: return "m/s";
    case Quantity::ACCEL: return "m/s\xC2\xB2";
    case Quantity::DETSTAT:
    case Quantity::DECIBEL: return "dB";
    default: return record_unit;
  }
}

}  // namespace sim::gui::display
