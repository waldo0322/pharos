// SPDX-License-Identifier: MIT
#include "gui/panels/gantt/gantt_readout.hpp"

#include <span>

#include "gui/display/cell_text.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/model/truth_filter.hpp"

namespace sim::gui::gantt {

namespace {

std::string time_text(Time t) { return t == kNoTimeUs ? std::string() : std::to_string(t); }

}  // namespace

std::string_view deadline_outcome(const LookRec& look) noexcept {
  if (look.deadline == kNoTimeUs) return "panel.gantt.unresolved";
  if (look.executed()) return look.end > look.deadline ? "panel.gantt.missed" : "panel.gantt.met";
  return look.t_term > look.deadline ? "panel.gantt.missed" : "panel.gantt.unresolved";
}

void look_readout(const LookRec& r, const StringTable& strings, Readout& out) {
  out.clear();
  const std::span<const display::ColumnInfo> cols = display::ring_columns(Ring::LOOK);
  for (std::size_t k = 0; k < kReadoutCount; ++k) {
    const display::ColumnInfo& c = cols[static_cast<std::size_t>(kReadoutColumns[k])];
    display::CellText t = display::cell_exact_text(r.readout[k], c.format, strings);
    out.rows.push_back(ReadoutRow{c.name, std::move(t.text), c.unit, t.copyable});
  }
}

void job_readout(const JobRow& j, Time t_sw_us, Readout& out) {
  out.clear();
  const Time dwell = job_dwell_us(j, t_sw_us);
  const std::span<const display::ColumnInfo> cols = display::ring_columns(Ring::LOOK);
  const std::array<std::string, kReadoutCount> values{
      std::to_string(j.id),
      std::string(to_token(j.kind)),
      j.track == 0 ? std::string() : std::to_string(j.track),
      time_text(j.release_req_us),
      time_text(j.release_us),
      time_text(j.deadline_us),
      time_text(j.start_us),
      time_text(j.end_us),
      std::string(),  // lateness_us: known when the look ends
      j.k > 0 ? std::to_string(static_cast<int>(j.k)) : std::string(),
      dwell > 0 ? std::to_string(dwell) : std::string(),
      std::string(),  // wf0: the executed first dwell (DONE rows only)
      j.clamped ? std::string("1") : std::string("0"),
      std::string(to_token(j.state)),
      std::string()};  // end_cause: DONE-less terminal states only
  for (std::size_t k = 0; k < kReadoutCount; ++k) {
    const display::ColumnInfo& c = cols[static_cast<std::size_t>(kReadoutColumns[k])];
    out.rows.push_back(ReadoutRow{c.name, values[k], c.unit, true, c.name == "k" && j.k_final});
  }
}

void event_readout(const std::array<Cell, 17>& row, const StringTable& strings, std::uint32_t blank, Readout& out) {
  out.clear();
  const std::span<const display::ColumnInfo> cols = display::ring_columns(Ring::EVENT);
  for (std::size_t i = 0; i < cols.size() && i < row.size(); ++i) {
    if ((blank >> i) & 1u) {  // shown and copied empty in the operator view
      out.rows.push_back(ReadoutRow{cols[i].name, std::string(), cols[i].unit, true});
      continue;
    }
    display::CellText t = display::cell_exact_text(row[i], cols[i].format, strings);
    out.rows.push_back(ReadoutRow{cols[i].name, std::move(t.text), cols[i].unit, t.copyable});
  }
}

std::uint32_t event_blank_mask(const std::array<Cell, 17>& row, const StringTable& strings, bool truth_shown) {
  if (truth_shown) return 0;
  const auto token = [&strings](Cell c) { return cell_empty(c) ? std::string_view() : strings.text(c); };
  return operator_view_event(token(row[kEvEvent]), token(row[kEvSource]), token(row[kEvCode])).blank;
}

std::string readout_copy_text(const Readout& r) {
  std::string names;
  std::string values;
  for (std::size_t i = 0; i < r.rows.size(); ++i) {
    if (!r.rows[i].copyable) return std::string();
    if (i > 0) {
      names += '\t';
      values += '\t';
    }
    names += r.rows[i].name;
    values += r.rows[i].text;
  }
  return r.rows.empty() ? std::string() : names + '\n' + values;
}

ColumnReadout column_readout(const ColumnGrid& g, int l, const KindOcc& occ) noexcept {
  const Time a = g.edge(l);
  return ColumnReadout{a, a + g.q, g.q, occ};
}

std::string fraction_text(std::int64_t occ, Time q) {
  return display::fixed_text(static_cast<double>(occ) / static_cast<double>(q), 4);
}

}  // namespace sim::gui::gantt
