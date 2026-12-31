// SPDX-License-Identifier: MIT
// src/app/gui_tap.cpp -- see gui_tap.hpp. CH13 13.1.4.
#include "app/gui_tap.hpp"

#include <algorithm>
#include <stdexcept>
#include <variant>

#include "core/records/log_columns.hpp"

namespace sim::app {

namespace {

namespace rec = core::records;
namespace fid = core::file_id;
namespace cols = core::records::cols;

constexpr Time kTruthGridUs = 50'000;   // 20 Hz truth grid (CH11 MDL-EVL-SAMPLE-v1, CH12 12.6.3)

template <class Col>
constexpr std::size_t at(Col c) noexcept {
  return static_cast<std::size_t>(c.no) - 1u;
}

std::optional<std::int64_t> as_int(const core::Cell& c) noexcept {
  if (const auto* v = std::get_if<std::int64_t>(&c)) return *v;
  return std::nullopt;
}

std::string_view as_text(const core::Cell& c) noexcept {
  if (const auto* v = std::get_if<std::string_view>(&c)) return *v;
  return {};
}

}  // namespace

void GuiTap::configure(const gui::GuiParams& p, Time t_end_us, Time t_sw_us) {
  p_ = p;
  ring_level_ = p.console_level == gui::ConsoleLevel::L3 ? rec::kLevelL3 : rec::kLevelL2;
  rings_.clear();
  rings_.reserve(gui::kRingCount);
  for (std::size_t q = 0; q < gui::kRingCount; ++q) {
    const auto r = static_cast<gui::Ring>(q);
    rings_.emplace_back(r, static_cast<std::size_t>(gui::ring_size(p, r)));
  }
  occ_.reset(p.util_bin_us, t_end_us, t_sw_us);
  closed_.clear();
  closed_.reserve(64);
  open_.reserve(64);
  truth_.clear();
  ended_.clear();
  last_pos_.clear();
  warn_counts_.fill(0);
  stopped_ = false;
  failed_ = false;
}

gui::Cell GuiTap::encode(const core::Cell& c) {
  // 13.1.4: int64 two's complement, uint64 bits, binary64 bits (NaN = the float empty marker), bool 0 / 1, enum and
  // string cells as the index of the tap's string table. A missing cell is never passed here: the ring row keeps the
  // empty marker of its column format.
  if (const auto* v = std::get_if<std::int64_t>(&c)) return gui::cell_int(*v);
  if (const auto* v = std::get_if<std::uint64_t>(&c)) return gui::cell_uint(*v);
  if (const auto* v = std::get_if<double>(&c)) return gui::cell_float(*v);
  if (const auto* v = std::get_if<bool>(&c)) return gui::cell_bool(*v);
  return intern(std::get<std::string_view>(c));
}

void GuiTap::copy_row(gui::Ring r, std::span<const core::Cell> cells) {
  gui::TapRing& ring = ring_of(r);
  gui::Cell* out = ring.append();
  const std::size_t m = std::min(static_cast<std::size_t>(ring.columns()), cells.size());
  for (std::size_t i = 0; i < m; ++i) {
    if (!std::holds_alternative<std::monostate>(cells[i])) out[i] = encode(cells[i]);
  }
}

void GuiTap::row(core::FileId f, const core::RowView& row) {
  if (stopped_ || !configured()) return;
  try {
    const std::span<const core::Cell> c = row.cells;
    switch (f) {
      case fid::kDwells: on_dwell(c); break;
      case fid::kDetections: copy_row(gui::Ring::DET, c); break;
      case fid::kLooks: on_look(c); break;
      case fid::kEvents: on_event(c); break;
      case fid::kEvalEvents: copy_row(gui::Ring::EVAL, c); break;
      case fid::kTruth: on_truth(c); break;
      case fid::kUpdates: note_position(c, at(cols::updates::track_id), at(cols::updates::x_e_m)); break;  // no ring
      default: break;   // tracks, targets, summary, quant, grid_err, gospa: no ring (13.1.4)
    }
  } catch (...) {
    failed_ = true;     // 13.1.3: the observer's failure stays inside it; the GUI observer raises display_failed
    stopped_ = true;
  }
}

void GuiTap::warn(std::string_view w_class, Time /*t_us*/, const core::RowView& row) {
  if (stopped_ || !configured()) return;
  try {
    const std::optional<std::size_t> k = rec::find_warn_class(w_class);
    if (k) ++warn_counts_[*k];
    const std::uint8_t level = k ? rec::kWarnClasses[*k].min_level : rec::kLevelL1;
    if (level <= ring_level_) copy_row(gui::Ring::EVENT, row.cells);
  } catch (...) {
    failed_ = true;
    stopped_ = true;
  }
}

void GuiTap::on_dwell(std::span<const core::Cell> c) {
  // DWELL: the row = 0 row of each dwell, columns 1 - 22; DWELL_TRUTH: every truth row (n_rows >= 1), all columns.
  if (c.size() <= at(cols::dwells::row)) return;
  if (as_int(c[at(cols::dwells::row)]).value_or(-1) == 0) copy_row(gui::Ring::DWELL, c);
  if (as_int(c[at(cols::dwells::n_rows)]).value_or(0) >= 1) copy_row(gui::Ring::DWELL_TRUTH, c);
}

void GuiTap::note_position(std::span<const core::Cell> c, std::size_t track_col, std::size_t x0) {
  if (c.size() <= x0 + 2 || c.size() <= track_col) return;
  const std::optional<std::int64_t> id = as_int(c[track_col]);
  const auto* e = std::get_if<double>(&c[x0]);
  const auto* n = std::get_if<double>(&c[x0 + 1]);
  const auto* u = std::get_if<double>(&c[x0 + 2]);
  if (id && e != nullptr && n != nullptr && u != nullptr) last_pos_[static_cast<TrackId>(*id)] = {*e, *n, *u};
}

void GuiTap::on_look(std::span<const core::Cell> c) {
  copy_row(gui::Ring::LOOK, c);
  note_position(c, at(cols::looks::track_id), at(cols::looks::x_e_m));
  // 13.2.9: an executed look adds [s_J, s_J + t_sw) as sw and the rest as its task kind.
  const std::optional<std::int64_t> s = as_int(c[at(cols::looks::start_us)]);
  const std::optional<std::int64_t> e = as_int(c[at(cols::looks::end_us)]);
  const std::optional<OccKind> k = occ_look_kind_of_token(as_text(c[at(cols::looks::task_kind)]));
  if (s && e && k) occ_.insert_look(*k, *s, *e);
}

void GuiTap::on_event(std::span<const core::Cell> c) {
  const std::string_view name = as_text(c[at(cols::events::event)]);
  const std::optional<rec::Event> ev = rec::find_event(name);
  // A WARNING row reaches the EVENT ring through warn() (the bus hands the completed row there); were the bus to pass
  // it through row() as well, it would not be kept twice.
  if (ev == rec::Event::WARNING) return;
  const std::uint8_t level = ev ? rec::event_info(*ev).min_level : rec::kLevelL1;
  if (level <= ring_level_) copy_row(gui::Ring::EVENT, c);   // the EVENT ring holds L2 events at L1 (13.1.4)
  if (!ev) return;
  const Time t = as_int(c[at(cols::events::t_us)]).value_or(0);
  switch (*ev) {
    case rec::Event::TRACK_DELETE:
    case rec::Event::COVERAGE_EXIT: {   // 13.1.4 table (3); INIT tracks included (INIT_FAIL)
      const std::optional<std::int64_t> id = as_int(c[at(cols::events::track_id)]);
      if (!id) break;
      const std::string_view reason = as_text(c[at(cols::events::reason)]);
      const auto k = static_cast<TrackId>(*id);
      std::array<double, 3> p{gui::kNaNPosition, gui::kNaNPosition, gui::kNaNPosition};
      if (const auto it = last_pos_.find(k); it != last_pos_.end()) {
        p = it->second;
        last_pos_.erase(it);
      }
      ended_.push_back(Ended{k, t, intern(name), reason.empty() ? gui::kEmptyCell : intern(reason), p});
      break;
    }
    case rec::Event::TRUTH_END:         // 13.1.4 table (1): the target leaves the last-truth table
      if (const std::optional<std::int64_t> id = as_int(c[at(cols::events::target_id)])) truth_.erase(*id);
      break;
    case rec::Event::STOP_START:        // 13.2.9: a stop is inserted when its start row arrives (end = i1)
      if (occ_decision_stop_token(as_text(c[at(cols::events::reason)]))) {
        if (const std::optional<std::int64_t> end = as_int(c[at(cols::events::i1)])) occ_.insert_stop(t, *end);
      }
      break;
    case rec::Event::BLOCK_START:       // a reserved search block (end = i2)
      if (const std::optional<std::int64_t> end = as_int(c[at(cols::events::i2)])) occ_.insert_block(t, *end);
      break;
    default:
      break;
  }
}

void GuiTap::on_truth(std::span<const core::Cell> c) {
  const std::optional<std::int64_t> t = as_int(c[at(cols::truth::t_us)]);
  const std::optional<std::int64_t> id = as_int(c[at(cols::truth::target_id)]);
  if (!t || !id) return;
  // 13.1.4 table (1): every grid row, unfiltered.
  std::array<gui::Cell, 17>& last = truth_[*id];
  const std::string_view types = gui::kRingColumnTypes[gui::ring_index(gui::Ring::TRUTH)];
  for (std::size_t i = 0; i < last.size(); ++i) {
    last[i] = i < c.size() && !std::holds_alternative<std::monostate>(c[i]) ? encode(c[i]) : gui::empty_cell_for(types[i]);
  }
  // TRUTH ring: grid index m = t / 50 000 a multiple of GuiParams::truth_trail_every.
  const std::int64_t every = std::max<std::int64_t>(p_.truth_trail_every, 1);
  if (*t % kTruthGridUs == 0 && (*t / kTruthGridUs) % every == 0) {
    std::copy(last.begin(), last.end(), ring_of(gui::Ring::TRUTH).append());
  }
}

void GuiTap::publish_bins(gui::Boundary b, Time t_last, const std::optional<OccRunningLook>& running, bool stopped,
                          std::vector<gui::OccBin>& open) {
  open.clear();
  if (!configured()) return;
  closed_.clear();
  if (b == gui::Boundary::END) {
    occ_.close_all(stopped ? t_last : occ_.t_end_us(), running, closed_);
  } else {
    if (b != gui::Boundary::STEP) occ_.close_ready(t_last, running, closed_);
    occ_.open_bins(t_last, running, open_);
    for (const OccBinValues& v : open_) {
      gui::OccBin o;
      o.j = v.j;
      o.o = gui::Occupancy{v.o[0], v.o[1], v.o[2], v.o[3], v.o[4], v.o[5], v.o[6], v.o[7]};
      open.push_back(o);
    }
  }
  for (const OccBinValues& v : closed_) {   // OCC element: bin number and the eight values in 13.1.4 order
    gui::Cell* row = ring_of(gui::Ring::OCC).append();
    row[0] = gui::cell_int(v.j);
    for (std::size_t k = 0; k < kOccValueCount; ++k) row[1 + k] = gui::cell_int(v.o[k]);
  }
}

void GuiTap::ended_rows(Time t_ref, std::vector<gui::EndedTrackRow>& out) {
  out.clear();
  // The list is pruned with a margin of one fade period: the END publication of a stopped run shows t_last, which
  // can lie one instant before the STEP publication that preceded it.
  while (!ended_.empty() && t_ref - ended_.front().t_us > 2 * p_.track_ended_fade_us) ended_.pop_front();
  for (const Ended& e : ended_) {
    if (t_ref - e.t_us <= p_.track_ended_fade_us) {
      out.push_back(gui::EndedTrackRow{e.id, e.t_us, e.event, e.reason, e.p_last});
    }
  }
}

void GuiTap::warning_rows(std::vector<gui::CounterRow>& out) {
  out.clear();
  for (std::size_t k = 0; k < warn_counts_.size(); ++k) {
    if (warn_counts_[k] > 0) out.push_back(gui::CounterRow{intern(rec::kWarnClasses[k].name), warn_counts_[k]});
  }
}

std::int64_t GuiTap::warning_count(std::string_view w_class) const noexcept {
  const std::optional<std::size_t> k = rec::find_warn_class(w_class);
  return k ? warn_counts_[*k] : 0;
}

void GuiTap::copy_increments(gui::Snapshot& s, const std::array<std::atomic<std::uint64_t>, gui::kRingCount>& ack,
                             const std::atomic<std::uint64_t>& ack_str) const {
  for (std::size_t q = 0; q < gui::kRingCount; ++q) {
    if (q < rings_.size()) {
      rings_[q].copy_increment(ack[q].load(std::memory_order_acquire), s.rings[q]);
      s.ring_head[q] = rings_[q].head();
    } else {
      s.rings[q].first_seq = 0;
      s.rings[q].n_rows = 0;
      s.rings[q].cells.clear();
      s.ring_head[q] = 0;
    }
  }
  if (!strings_.copy_increment(ack_str.load(std::memory_order_acquire), s.strings)) {
    throw std::length_error("a tap string is larger than the snapshot string area");   // 13.3b.4: observer failure
  }
}

}  // namespace sim::app
