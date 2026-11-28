// SPDX-License-Identifier: MIT
// src/app/occupancy.cpp (sim_app). EQ-13-005 occupancy bins (CH13 13.2.9); see occupancy.hpp for the protocol.

#include "app/occupancy.hpp"

#include <algorithm>
#include <numeric>

namespace sim::app {

namespace {

// |[a, b) n [lo, hi)|, 0 when they do not meet.
Time overlap(Time a, Time b, Time lo, Time hi) noexcept {
  const Time s = std::max(a, lo);
  const Time e = std::min(b, hi);
  return e > s ? e - s : 0;
}

}  // namespace

Time OccBinValues::width_us() const noexcept { return std::accumulate(o.begin(), o.end(), Time{0}); }

std::optional<OccKind> occ_look_kind_of_token(std::string_view task_kind) noexcept {
  if (task_kind == "TRACK") return OccKind::TRACK;
  if (task_kind == "INIT") return OccKind::INIT;
  if (task_kind == "CONFIRM") return OccKind::CONFIRM;
  if (task_kind == "SEARCH") return OccKind::SEARCH;
  return std::nullopt;
}

bool occ_decision_stop_token(std::string_view stop_reason) noexcept { return stop_reason == "DECISION"; }

void OccupancyBins::reset(Time bin_us, Time t_end_us, Time t_sw_us) {
  bin_us_ = bin_us > 0 ? bin_us : 1;
  t_end_us_ = t_end_us > 0 ? t_end_us : 0;
  t_sw_us_ = t_sw_us > 0 ? t_sw_us : 0;
  low_ = 0;
  sums_.clear();
  tail_.clear();
  horizon_ = 0;
  late_us_ = 0;
  finished_ = false;
}

OccupancyBins::Sums& OccupancyBins::sums_of(std::int64_t j) {
  const auto idx = static_cast<std::size_t>(j - low_);
  while (sums_.size() <= idx) sums_.emplace_back(Sums{});
  return sums_[idx];
}

void OccupancyBins::insert(OccKind k, Time s_us, Time e_us) {
  if (finished_) return;
  Time s = std::max<Time>(s_us, 0);
  const Time e = std::min(e_us, t_end_us_);
  if (e <= s) return;
  const Time closed_end = low_ * bin_us_;
  if (s < closed_end) {  // closed bins never change (13.2.9)
    late_us_ += std::min(e, closed_end) - s;
    s = closed_end;
    if (e <= s) return;
  }
  const std::size_t ki = occ_index(k);
  for (std::int64_t j = s / bin_us_; j * bin_us_ < e; ++j) {
    sums_of(j)[ki] += overlap(s, e, j * bin_us_, (j + 1) * bin_us_);
  }
  if (e > horizon_) tail_.push_back(Piece{k, s, e});
}

void OccupancyBins::insert_look(OccKind look_kind, Time start_us, Time end_us) {
  const Time sw_end = std::min(start_us + t_sw_us_, end_us);
  insert(OccKind::SW, start_us, sw_end);
  insert(look_kind, sw_end, end_us);
}

void OccupancyBins::advance(Time t_c) {
  if (t_c <= horizon_) return;
  horizon_ = t_c;
  tail_.erase(std::remove_if(tail_.begin(), tail_.end(), [this](const Piece& p) { return p.e <= horizon_; }),
              tail_.end());
}

OccBinValues OccupancyBins::values(std::int64_t j, Time t_c) const {
  OccBinValues b;
  b.j = j;
  const Time lo = j * bin_us_;
  const Time full_hi = std::min((j + 1) * bin_us_, t_end_us_);
  const Time hi = std::min(full_hi, t_c);
  if (hi <= lo) return b;  // B_j is empty: every value 0
  const auto idx = static_cast<std::size_t>(j - low_);
  if (j >= low_ && idx < sums_.size()) std::copy(sums_[idx].begin(), sums_[idx].end(), b.o.begin());
  // The sums hold the whole bin; B_j ends at t_c, so the parts of intervals that go on past t_c come off.
  if (hi < full_hi) {
    for (const Piece& p : tail_) b.o[occ_index(p.kind)] -= overlap(p.s, p.e, hi, full_hi);
  }
  return b;
}

void OccupancyBins::add_running(OccBinValues& b, Time lo, Time hi, const OccRunningLook& r, Time t_sw, Time t_c) {
  const Time sw_end = std::min(r.start_us + t_sw, t_c);
  b.o[occ_index(OccKind::SW)] += overlap(r.start_us, sw_end, lo, hi);
  b.o[occ_index(r.kind)] += overlap(sw_end, t_c, lo, hi);
}

namespace {

// O_idle = |B_j| - sum of the kinds (EQ-13-005: the cut width, not Delta_u).
void set_idle(OccBinValues& b, Time width) {
  Time busy = 0;
  for (std::size_t k = 0; k < kOccKindCount; ++k) busy += b.o[k];
  b.o[kOccIdle] = width - busy;
}

}  // namespace

std::size_t OccupancyBins::close_ready(Time t_last, const std::optional<OccRunningLook>& running,
                                       std::vector<OccBinValues>& out) {
  if (finished_) return 0;
  advance(t_last);
  std::size_t n = 0;
  for (;;) {
    const Time lo = low_ * bin_us_;
    if (lo >= t_end_us_) break;
    const Time end = lo + bin_us_;
    if (end > t_last) break;                               // t_last >= (j + 1) Delta_u
    if (running && running->start_us < end) break;         // a running look overlaps the bin
    OccBinValues b = values(low_, end);
    set_idle(b, std::min(end, t_end_us_) - lo);
    out.push_back(b);
    if (!sums_.empty()) sums_.pop_front();
    ++low_;
    ++n;
  }
  return n;
}

void OccupancyBins::open_bins(Time t_c, const std::optional<OccRunningLook>& running, std::vector<OccBinValues>& out) {
  out.clear();
  if (finished_ || t_c < 0) return;
  advance(t_c);
  const std::int64_t top = t_c / bin_us_;
  for (std::int64_t j = low_; j <= top && j * bin_us_ < t_end_us_; ++j) {
    OccBinValues b = values(j, t_c);
    const Time lo = j * bin_us_;
    const Time hi = std::min({(j + 1) * bin_us_, t_end_us_, t_c});
    const Time width = hi > lo ? hi - lo : 0;
    if (running && width > 0) add_running(b, lo, hi, *running, t_sw_us_, t_c);
    set_idle(b, width);
    out.push_back(b);
  }
}

std::size_t OccupancyBins::close_all(Time t_c, const std::optional<OccRunningLook>& running,
                                     std::vector<OccBinValues>& out) {
  if (finished_) return 0;
  advance(t_c);
  if (running) insert_look(running->kind, running->start_us, t_c);  // its row never comes (13.2.9, run end)
  std::size_t n = 0;
  const Time stop = std::min(t_end_us_, t_c);
  for (std::int64_t j = low_; j * bin_us_ < stop; ++j) {
    OccBinValues b = values(j, t_c);
    set_idle(b, std::min((j + 1) * bin_us_, stop) - j * bin_us_);
    out.push_back(b);
    ++n;
  }
  low_ += static_cast<std::int64_t>(n);
  sums_.clear();
  tail_.clear();
  finished_ = true;
  return n;
}

}  // namespace sim::app
