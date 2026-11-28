// SPDX-License-Identifier: MIT
#include "gui/panels/resources/summary_table.hpp"

#include <array>
#include <bit>
#include <charconv>
#include <cmath>

#include "core/records/codes.hpp"
#include "core/records/log_codes.hpp"

namespace sim::gui::resources {

namespace {

namespace rec = core::records;

constexpr std::array<std::string_view, 12> kColumns{"run", "status", "result_hash16", "e", "metric", "group",
                                                   "form", "a", "b", "y", "value", "n"};

std::vector<std::string_view> split(std::string_view line, char sep) {
  std::vector<std::string_view> out;
  std::size_t start = 0;
  for (;;) {
    const std::size_t p = line.find(sep, start);
    out.push_back(line.substr(start, p == std::string_view::npos ? std::string_view::npos : p - start));
    if (p == std::string_view::npos) break;
    start = p + 1;
  }
  return out;
}

std::optional<std::int64_t> parse_int(std::string_view s) {
  std::int64_t v = 0;
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || p != s.data() + s.size() || s.empty()) return std::nullopt;
  return v;
}

std::optional<double> parse_real(std::string_view s) {
  double v = 0.0;
  const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || p != s.data() + s.size() || s.empty()) return std::nullopt;
  return v;
}

// The same binary64 value as written by EQ-12-001 (which writes -0.0 as "0").
bool same_bits(std::optional<double> written, std::optional<double> expected) {
  if (!written || !expected) return written.has_value() == expected.has_value();
  if (*written == 0.0 && *expected == 0.0) return true;
  return std::bit_cast<std::uint64_t>(*written) == std::bit_cast<std::uint64_t>(*expected);
}

std::string_view metric_token(std::uint32_t e) {
  for (const rec::SummaryRowDef& d : rec::kCh11MetricRows) {
    if (d.e == e) return d.metric;
  }
  return {};
}

}  // namespace

const SummaryRow* SummaryTable::metric_row(std::uint32_t e) const noexcept {
  for (const SummaryRow& r : rows) {
    if (r.e && *r.e == static_cast<std::int64_t>(e)) return &r;
  }
  return nullptr;
}

const SummaryRow* SummaryTable::count_row(std::string_view metric, std::string_view group) const noexcept {
  for (const SummaryRow& r : rows) {
    if (!r.e && r.metric == metric && r.group == group) return &r;
  }
  return nullptr;
}

SummaryParse parse_summary_csv(std::string_view bytes) {
  SummaryParse out;
  std::vector<std::string_view> lines = split(bytes, '\n');
  if (!lines.empty() && lines.back().empty()) lines.pop_back();   // the LF after the last row
  for (std::string_view& l : lines) {
    if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
  }
  if (lines.empty()) {
    out.error = "empty file";
    return out;
  }
  const std::vector<std::string_view> head = split(lines[0], ',');
  std::array<std::size_t, kColumns.size()> col{};
  for (std::size_t c = 0; c < kColumns.size(); ++c) {
    std::size_t k = 0;
    while (k < head.size() && head[k] != kColumns[c]) ++k;
    if (k == head.size()) {
      out.error = "no column " + std::string(kColumns[c]);
      return out;
    }
    col[c] = k;
  }
  SummaryTable t;
  for (std::size_t i = 1; i < lines.size(); ++i) {
    const std::vector<std::string_view> cells = split(lines[i], ',');
    if (cells.size() != head.size()) {
      out.error = "row " + std::to_string(i + 1) + ": " + std::to_string(cells.size()) + " cells";
      return out;
    }
    SummaryRow r;
    r.status = cells[col[1]];
    r.hash16 = cells[col[2]];
    if (!cells[col[3]].empty()) {
      r.e = parse_int(cells[col[3]]);
      if (!r.e) {
        out.error = "row " + std::to_string(i + 1) + ": e is not an integer";
        return out;
      }
    }
    r.metric = cells[col[4]];
    r.group = cells[col[5]];
    r.form = cells[col[6]];
    r.a = cells[col[7]];
    r.b = cells[col[8]];
    r.y = cells[col[9]];
    r.value = cells[col[10]];
    const std::optional<std::int64_t> n = parse_int(cells[col[11]]);
    if (!n) {
      out.error = "row " + std::to_string(i + 1) + ": n is not an integer";
      return out;
    }
    r.n = *n;
    t.rows.push_back(std::move(r));
  }
  out.table = std::move(t);
  return out;
}

std::optional<double> quant_p(std::uint32_t e, std::span<const double> quantiles) noexcept {
  switch (e) {
    case 28:
    case 29:
    case 30: {
      const std::size_t k = e - 28;
      if (k < quantiles.size()) return quantiles[k];
      return std::nullopt;
    }
    case 69: return 0.5;
    case 70: return 0.95;
    default: return 1.0;   // 31, 77: the maximum
  }
}

std::optional<double> metric_value(const eval::RtMetric& m, std::span<const double> quantiles) {
  if (!m.defined) return std::nullopt;
  switch (m.form) {
    case rec::Form::RATIO: return m.b != 0.0 ? std::optional<double>(m.a / m.b) : std::nullopt;
    case rec::Form::RMS: return m.b != 0.0 ? std::optional<double>(std::sqrt(m.a / m.b)) : std::nullopt;
    case rec::Form::MEAN: return m.y;
    case rec::Form::QUANT: {
      const std::optional<double> p = quant_p(m.e, quantiles);
      if (!p || m.samples.empty()) return std::nullopt;
      return eval::quantile_nearest_rank(m.samples, *p);
    }
    default: return std::nullopt;
  }
}

std::string_view count_group(std::size_t i) noexcept {
  constexpr std::array<std::string_view, 4> kKinds{"KIND_TRACK", "KIND_INIT", "KIND_CONFIRM", "KIND_SEARCH"};
  if (i < 16) return kKinds[i % 4];
  if (i == 16) return "ALL";
  if (i == 17) return "DECISION";
  return {};
}

FinalCheck compare_with_summary(const eval::RtValues& rt, std::span<const double> quantiles, const SummaryTable& s,
                                bool l3_rows) {
  FinalCheck out;
  auto add = [&out](FinalCheckRow r) {
    switch (r.match) {
      case FinalMatch::EQUAL: ++out.equal; break;
      case FinalMatch::DIFFERENT: ++out.different; break;
      case FinalMatch::EXCLUDED: ++out.excluded; break;
      case FinalMatch::NO_ROW: ++out.no_row; break;
    }
    out.rows.push_back(r);
  };
  for (const eval::RtMetric& m : rt.metrics) {
    FinalCheckRow r{m.e, metric_token(m.e), "ALL", FinalMatch::EQUAL};
    const SummaryRow* row = s.metric_row(m.e);
    if (!l3_rows && needs_l3_rows(m.e)) {
      r.match = FinalMatch::EXCLUDED;
    } else if (row == nullptr) {
      r.match = FinalMatch::NO_ROW;
    } else {
      const std::optional<double> v = metric_value(m, quantiles);
      bool ok = same_bits(parse_real(row->value), v);
      switch (m.form) {
        case rec::Form::RATIO:
        case rec::Form::RMS:
          ok = ok && same_bits(parse_real(row->a), m.a) && same_bits(parse_real(row->b), m.b);
          break;
        case rec::Form::MEAN:
          ok = ok && same_bits(parse_real(row->y), m.defined ? std::optional<double>(m.y) : std::nullopt);
          break;
        case rec::Form::QUANT:
          ok = ok && row->n == (v ? static_cast<std::int64_t>(m.samples.size()) : 0);
          break;
        default: break;
      }
      r.match = ok ? FinalMatch::EQUAL : FinalMatch::DIFFERENT;
    }
    add(r);
  }
  for (std::size_t i = 0; i < rt.counts.size(); ++i) {
    FinalCheckRow r{0, rt.counts[i].name, count_group(i), FinalMatch::EQUAL};
    const SummaryRow* row = s.count_row(r.metric, r.group);
    if (row == nullptr) {
      r.match = FinalMatch::NO_ROW;
    } else {
      const auto v = static_cast<double>(rt.counts[i].value);
      r.match = same_bits(parse_real(row->value), v) && row->n == rt.counts[i].value ? FinalMatch::EQUAL
                                                                                       : FinalMatch::DIFFERENT;
    }
    add(r);
  }
  return out;
}

}  // namespace sim::gui::resources
