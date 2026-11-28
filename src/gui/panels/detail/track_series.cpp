// SPDX-License-Identifier: MIT
#include "gui/panels/detail/track_series.hpp"

#include <algorithm>
#include <string_view>

namespace sim::gui::detail {

namespace {

namespace lc = look_col;
namespace dc = dwell_col;

bool has(Cell c) noexcept { return !cell_empty(c); }
double real(Cell c) noexcept { return cell_as_float(c); }
double integer(Cell c) noexcept { return static_cast<double>(cell_as_int(c)); }
bool flag(Cell c) noexcept { return has(c) && c == cell_bool(true); }

}  // namespace

void TrackSeries::push(SeriesId s, Time t, double y, std::uint64_t seq, int column, int aux) {
  points_[static_cast<std::size_t>(s)].push_back(
      Point{t, transformed(y, series_def(s).transform), seq, static_cast<std::int16_t>(column), static_cast<std::int16_t>(aux)});
}

// One looks.csv row of this track. Returns false (row not consumed) while a token cell it needs has not arrived in
// the string table yet (13.3b.6: such a cell shows "?"); the row is decoded again in a later frame.
bool TrackSeries::add_look(const Cell* row, std::uint64_t seq, const StringTable& strings) {
  const Cell state = row[lc::kState];
  const Cell combine = row[lc::kCombine];
  if ((has(state) && !strings.has(state)) || (has(combine) && !strings.has(combine))) return false;
  const Time t = cell_as_int(row[lc::kTerm]);
  const bool done = has(state) && strings.text(state) == "DONE";
  const Cell target = row[lc::kTruthTarget];
  const bool truth_rows = target_ == 0 || (has(target) && cell_as_int(target) == target_);

  if (done) {
    // Detection statistic: BLAIR-OR per dwell, NCI the integrated Z of the assigned detection (13.2.11 first row).
    const std::string_view comb = has(combine) ? strings.text(combine) : std::string_view();
    if (comb != "NCI") {
      for (int i = 0; i < 6; ++i) {
        const Cell y = row[lc::kY0 + i];
        if (has(y)) push(SeriesId::DWELL_STAT, t, real(y), seq, lc::kY0 + i, i);
      }
    }
    if (comb != "BLAIR-OR" && has(row[lc::kSnr])) push(SeriesId::NCI_STAT, t, real(row[lc::kSnr]), seq, lc::kSnr);
    const Cell thr = row[lc::kThreshold];
    if (has(thr)) {
      push(SeriesId::THRESHOLD, t, real(thr), seq, lc::kThreshold);
      // A miss look is drawn as a mark on the threshold line.
      if (has(row[lc::kDetected]) && !flag(row[lc::kDetected])) push(SeriesId::MISS, t, real(thr), seq, lc::kThreshold);
    }
    if (has(row[lc::kK])) push(SeriesId::K, t, integer(row[lc::kK]), seq, lc::kK);
    if (has(row[lc::kStart]) && has(row[lc::kEnd])) {
      // look length end_us - start_us (= k t_d + t_sw, CH08 EQ-08-001), exact in int64 before the ms transform
      push(SeriesId::LOOK_LEN, t, static_cast<double>(cell_as_int(row[lc::kEnd]) - cell_as_int(row[lc::kStart])), seq,
           -1);
    }
  }
  if (has(row[lc::kNis])) {
    const Cell dim = row[lc::kNisDim];
    const int m = has(dim) ? static_cast<int>(std::clamp<std::int64_t>(cell_as_int(dim), 0, 31)) : 0;
    push(SeriesId::NIS, t, real(row[lc::kNis]), seq, lc::kNis, m);
    if (m > 0) nis_dims_ |= 1u << m;
  }
  if (has(row[lc::kPExist])) push(SeriesId::P_EXIST, t, real(row[lc::kPExist]), seq, lc::kPExist);
  if (has(row[lc::kPdHat])) push(SeriesId::PD_HAT, t, real(row[lc::kPdHat]), seq, lc::kPdHat);
  if (has(row[lc::kConsMiss])) push(SeriesId::CONS_MISS, t, integer(row[lc::kConsMiss]), seq, lc::kConsMiss);
  if (has(row[lc::kInterval])) push(SeriesId::INTERVAL, t, integer(row[lc::kInterval]), seq, lc::kInterval);
  if (has(row[lc::kRelDeadline])) {
    push(SeriesId::REL_DEADLINE, t, integer(row[lc::kRelDeadline]), seq, lc::kRelDeadline);
  }
  if (has(row[lc::kLateness])) push(SeriesId::LATENESS, t, integer(row[lc::kLateness]), seq, lc::kLateness);

  if (!truth_rows) return true;
  if (has(row[lc::kNees3])) push(SeriesId::NEES3, t, real(row[lc::kNees3]), seq, lc::kNees3);
  if (has(row[lc::kNees6])) push(SeriesId::NEES6, t, real(row[lc::kNees6]), seq, lc::kNees6);
  if (has(row[lc::kAimErrBbw])) push(SeriesId::AIM_B, t, real(row[lc::kAimErrBbw]), seq, lc::kAimErrBbw);
  if (has(row[lc::kAimErrEbw])) push(SeriesId::AIM_E, t, real(row[lc::kAimErrEbw]), seq, lc::kAimErrEbw);
  if (has(row[lc::kAimErrR])) push(SeriesId::AIM_R, t, real(row[lc::kAimErrR]), seq, lc::kAimErrR);
  if (has(row[lc::kEstPos])) push(SeriesId::EST_POS, t, real(row[lc::kEstPos]), seq, lc::kEstPos);
  if (has(row[lc::kEstVel])) push(SeriesId::EST_VEL, t, real(row[lc::kEstVel]), seq, lc::kEstVel);
  const Cell a = row[lc::kTruthA];
  if (has(a)) {
    push(SeriesId::TRUTH_A, t, real(a), seq, lc::kTruthA);
    // Manoeuvre marks kappa (man0 .. man3) sit on the acceleration curve.
    constexpr std::array<SeriesId, 4> kMan{SeriesId::MAN0, SeriesId::MAN1, SeriesId::MAN2, SeriesId::MAN3};
    for (int i = 0; i < 4; ++i) {
      if (flag(row[lc::kMan0 + i])) push(kMan[static_cast<std::size_t>(i)], t, real(a), seq, lc::kMan0 + i);
    }
  }
  return true;
}

void TrackSeries::add_dwell(const Cell* row, std::uint64_t seq) {
  const Cell target = row[dc::kTruthTarget];
  const bool take = target_ != 0 ? (has(target) && cell_as_int(target) == target_) : flag(row[dc::kTruthBound]);
  const Cell obs = row[dc::kObsSnr];
  if (!take || !has(obs)) return;
  const int idx = has(row[dc::kIdx]) ? static_cast<int>(std::clamp<std::int64_t>(cell_as_int(row[dc::kIdx]), 0, 255)) : 0;
  push(flag(row[dc::kBinDet]) ? SeriesId::OBS_DET : SeriesId::OBS_NODET, cell_as_int(row[dc::kStart]), real(obs), seq,
       dc::kObsSnr, idx);
}

void TrackSeries::prune(Ring r, std::uint64_t first_kept) {
  for (std::size_t s = 0; s < kSeriesCount; ++s) {
    if (series_def(static_cast<SeriesId>(s)).ring != r) continue;
    std::deque<Point>& p = points_[s];
    while (!p.empty() && p.front().seq < first_kept) p.pop_front();
  }
}

void TrackSeries::extend(const RecordStores& stores, const TrackHistory& history) {
  // looks.csv rows
  {
    const RecordStore& st = stores[Ring::LOOK];
    const std::uint64_t base = history.looks_pruned;
    const std::uint64_t end = base + history.looks.size();
    std::uint64_t a = std::max(looks_done_, base);
    if (a < end) {
      std::size_t pos = first_after(st, history.looks[static_cast<std::size_t>(a - base)].seq - 1);
      for (; a < end; ++a) {
        const std::uint64_t seq = history.looks[static_cast<std::size_t>(a - base)].seq;
        while (pos < st.size() && st.seq(pos) < seq) ++pos;
        if (pos >= st.size()) break;
        if (st.seq(pos) == seq && !add_look(st.row(pos), seq, stores.strings)) break;
      }
    }
    looks_done_ = a;
    prune(Ring::LOOK, first_kept_seq(st));
  }
  // dwells.csv truth rows
  {
    const RecordStore& st = stores[Ring::DWELL_TRUTH];
    const std::uint64_t base = history.dwells_pruned;
    const std::uint64_t end = base + history.dwells.size();
    std::uint64_t a = std::max(dwells_done_, base);
    if (a < end) {
      std::size_t pos = first_after(st, history.dwells[static_cast<std::size_t>(a - base)].seq - 1);
      for (; a < end; ++a) {
        const std::uint64_t seq = history.dwells[static_cast<std::size_t>(a - base)].seq;
        while (pos < st.size() && st.seq(pos) < seq) ++pos;
        if (pos >= st.size()) break;
        if (st.seq(pos) == seq) add_dwell(st.row(pos), seq);
      }
    }
    dwells_done_ = a;
    prune(Ring::DWELL_TRUTH, first_kept_seq(st));
  }
}

}  // namespace sim::gui::detail
