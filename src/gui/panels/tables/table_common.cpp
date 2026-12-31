// SPDX-License-Identifier: MIT
#include "gui/panels/tables/table_common.hpp"

#include <cmath>

namespace sim::gui::tables {

namespace {

constexpr double kDefaultRefreshHz = 4.0;  // GuiParams::text_refresh_hz default (13.6.1)

constexpr char lower_ascii(char c) noexcept { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

}  // namespace

std::int64_t refresh_period_us(double hz) noexcept {
  const double f = (hz >= 1.0 && hz <= 60.0) ? hz : kDefaultRefreshHz;
  return static_cast<std::int64_t>(std::ceil(1e6 / f));
}

bool RefreshClock::due(std::int64_t wall_us, double hz) const noexcept {
  if (!armed_) return true;
  return wall_us - last_ >= refresh_period_us(hz) || wall_us < last_;
}

std::size_t first_row_after(const RecordStore& s, std::uint64_t seq) noexcept {
  std::size_t lo = 0;
  std::size_t hi = s.size();
  while (lo < hi) {
    const std::size_t mid = lo + (hi - lo) / 2;
    if (s.seq(mid) <= seq) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo;
}

std::optional<std::size_t> find_row(const RecordStore& s, std::uint64_t seq) noexcept {
  if (seq == 0) return std::nullopt;
  const std::size_t i = first_row_after(s, seq - 1);
  if (i < s.size() && s.seq(i) == seq) return i;
  return std::nullopt;
}

bool contains_ascii_nocase(std::string_view hay, std::string_view needle) noexcept {
  if (needle.empty()) return true;
  if (needle.size() > hay.size()) return false;
  for (std::size_t i = 0; i + needle.size() <= hay.size(); ++i) {
    std::size_t k = 0;
    while (k < needle.size() && lower_ascii(hay[i + k]) == lower_ascii(needle[k])) ++k;
    if (k == needle.size()) return true;
  }
  return false;
}

std::string column_head(std::string_view label, std::string_view unit, std::string_view display_mark) {
  std::string out(label);
  if (!unit.empty()) {
    out += " [";
    out += unit;
    out += ']';
  }
  if (!display_mark.empty()) {
    out += " (";
    out += display_mark;
    out += ')';
  }
  return out;
}

}  // namespace sim::gui::tables
