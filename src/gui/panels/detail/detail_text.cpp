// SPDX-License-Identifier: MIT
#include "gui/panels/detail/detail_text.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gui/display/cell_text.hpp"
#include "gui/display/number_text.hpp"
#include "gui/display/ring_columns.hpp"
#include "gui/panels/detail/decimate.hpp"
#include "gui/panels/gantt/run_inspection.hpp"
#include "gui/panels/tables/track_status.hpp"

namespace sim::gui::detail {

namespace {

std::string_view format_letters(Ring r) noexcept { return kRingColumnTypes[ring_index(r)]; }

std::string track_list(std::span<const TrackId> tracks) {
  std::string s;
  for (TrackId k : tracks) {
    if (!s.empty()) s += ", ";
    s += std::to_string(k);
  }
  return s;
}

}  // namespace

std::vector<ReadoutCell> readout_cells(Ring r, const Cell* row, const StringTable& strings, bool truth_shown) {
  std::vector<ReadoutCell> out;
  const auto cols = display::ring_columns(r);
  const std::string_view f = format_letters(r);
  for (std::size_t i = 0; i < cols.size(); ++i) {
    if (!column_shown(r, static_cast<int>(i), truth_shown)) continue;
    const auto& col = cols[i];
    const auto unit = col.quantity == display::Quantity::PROBABILITY ? "prob." : col.unit;
    out.push_back(ReadoutCell{col.name, display::cell_exact_text(row[i], f[i], strings).text, unit});
  }
  return out;
}

const Cell* row_by_seq(const RecordStore& store, std::uint64_t seq) noexcept {
  const std::optional<std::size_t> i = position_of(store, seq);
  return i ? store.row(*i) : nullptr;
}

std::optional<std::string> point_copy_text(SeriesId s, const Point& p, const RecordStores& stores) {
  const SeriesDef& d = series_def(s);
  const Cell* row = row_by_seq(stores[d.ring], p.seq);
  if (row == nullptr) return std::nullopt;
  if (p.column < 0) {  // look length: display-only value of this chapter
    const Time len = cell_as_int(row[look_col::kEnd]) - cell_as_int(row[look_col::kStart]);
    return display::display_copy_text(static_cast<double>(len), "EQ-08-001");
  }
  const auto c = static_cast<std::size_t>(p.column);
  const display::CellText t = display::cell_exact_text(row[c], format_letters(d.ring)[c], stores.strings);
  if (!t.copyable) return std::nullopt;
  return t.text;
}

std::string copy_data_csv(PlotId plot, std::span<const ShownSeries> shown, Time t_lo, Time t_hi, Time t_cut,
                          const RecordStores& stores) {
  const Ring r = plot_def(plot).ring;
  std::vector<int> columns;
  if (r == Ring::LOOK) {
    columns = {look_col::kTerm, look_col::kTrack, look_col::kJob};
  } else {
    columns = {dwell_col::kStart, dwell_col::kTrack, dwell_col::kJob, dwell_col::kIdx};
  }
  std::vector<bool> wanted(static_cast<std::size_t>(kRingColumns[ring_index(r)]), false);
  for (const ShownSeries& s : shown) {
    for (int c : series_def(s.series).value_columns) {
      if (c >= 0) wanted[static_cast<std::size_t>(c)] = true;
    }
  }
  for (int c : plot_columns(plot)) {
    if (wanted[static_cast<std::size_t>(c)]) columns.push_back(c);
  }

  std::vector<std::uint64_t> seqs;
  for (const ShownSeries& s : shown) {
    const std::deque<Point>& pts = s.track->points(s.series);
    const std::size_t n = cut_index(pts, t_cut);
    for (std::size_t i = lower_index(pts, n, static_cast<double>(t_lo)); i < n && pts[i].t_us <= t_hi; ++i) {
      seqs.push_back(pts[i].seq);
    }
  }
  std::sort(seqs.begin(), seqs.end());
  seqs.erase(std::unique(seqs.begin(), seqs.end()), seqs.end());

  const auto names = display::ring_columns(r);
  const std::string_view f = format_letters(r);
  std::string csv;
  for (std::size_t j = 0; j < columns.size(); ++j) {
    if (j > 0) csv += ',';
    csv += names[static_cast<std::size_t>(columns[j])].name;
  }
  csv += '\n';
  const RecordStore& st = stores[r];
  std::string line;
  for (std::uint64_t seq : seqs) {
    const Cell* row = row_by_seq(st, seq);
    if (row == nullptr) continue;
    line.clear();
    bool ok = true;
    for (std::size_t j = 0; j < columns.size() && ok; ++j) {
      const auto c = static_cast<std::size_t>(columns[j]);
      const display::CellText t = display::cell_exact_text(row[c], f[c], stores.strings);
      ok = t.copyable;
      if (j > 0) line += ',';
      line += t.text;
    }
    if (!ok) continue;
    csv += line;
    csv += '\n';
  }
  return csv;
}

std::string window_header(const WindowKey& key, const ViewModel& vm, const Strings& str, const HistoryIndex& index) {
  if (key.target) {
    std::string cls;
    if (vm.rs != nullptr) {
      for (const TargetStatic& t : vm.rs->targets) {
        if (t.target_id != key.id) continue;
        cls = t.cls;
        break;
      }
    }
    const std::string tracks = key.tracks.empty() ? std::string(str.tr("detail.header.no_tracks")) : track_list(key.tracks);
    // A target without a label (CH10 [[target]] label is optional) shows its class alone.
    const std::string names = cls.empty() ? "" : " · " + variant_cell(cls);
    return str.fmt("detail.header.target", {{"id", target_label(vm.rs, key.id)}, {"names", names}, {"tracks", tracks}});
  }
  const auto id = static_cast<TrackId>(key.id);
  std::string status;
  std::string cls;
  const auto it = std::lower_bound(vm.tracks.begin(), vm.tracks.end(), id,
                                   [](const TrackRow& r, TrackId k) { return r.id < k; });
  if (it != vm.tracks.end() && it->id == id) {
    status = str.tr(track_status_key(display::track_glyph(it->status, it->init_phase, it->consecutive_misses)));
    cls = std::string(it->cls.name, strnlen(it->cls.name, sizeof it->cls.name));
  } else {
    const auto e = std::find_if(vm.ended.begin(), vm.ended.end(), [id](const EndedTrackRow& r) { return r.id == id; });
    if (e != vm.ended.end() && vm.stores != nullptr) {
      const auto reason = vm.stores->strings.text(e->reason);
      status = reason.empty() ? str.tr(track_status_key(display::TrackGlyph::ENDED)) :
          str.fmt("detail.status.ended", {{"reason", track_end_reason(reason)}});
    } else {
      status = str.tr("detail.status.not_live");
    }
  }
  // looks.csv rows of the track up to the display time (replay holds the whole run): one for each job, also for one
  // that never ran
  std::int64_t rows = 0;
  if (const TrackHistory* h = index.track(id)) {
    rows = std::upper_bound(h->looks.begin(), h->looks.end(), vm.t_disp_us,
                            [](Time t, const RowRef& r) { return t < r.t_us; }) -
           h->looks.begin();
  }
  const auto jobs = count_text(rows, "job ended", "jobs ended");
  if (cls.empty()) {
    return str.fmt("detail.header.track_noclass", {{"id", std::to_string(key.id)}, {"status", status}, {"jobs", jobs}});
  }
  return str.fmt("detail.header.track",
                 {{"id", std::to_string(key.id)}, {"status", status}, {"class", variant_cell(cls)}, {"jobs", jobs}});
}

std::string history_notice(const RecordStores& stores, bool truth_shown, const Strings& str) {
  std::string out;
  const auto add = [&](Ring r, std::string_view file) {
    const RecordStore& st = stores[r];
    if (st.dropped() > 0 && st.first_time()) {
      if (!out.empty()) out += "   ";
      out += str.fmt("detail.notice.history_start", {{"file", file}, {"t", display::txt_s(*st.first_time())}});
    }
    if (st.missed() > 0) {
      if (!out.empty()) out += "   ";
      out += str.fmt("detail.notice.missed", {{"file", file}, {"n", std::to_string(st.missed())}});
    }
  };
  add(Ring::LOOK, "looks.csv");
  if (truth_shown) add(Ring::DWELL_TRUTH, "dwells.csv");
  return out;
}

std::int64_t refresh_period_us(double refresh_hz) noexcept {
  if (!(refresh_hz > 0.0)) return 1;
  return std::max<std::int64_t>(1, std::llround(1e6 / refresh_hz));
}

bool RefreshGate::due(std::int64_t wall_us, double refresh_hz) noexcept {
  if (started_ && wall_us >= last_us_ && wall_us - last_us_ < refresh_period_us(refresh_hz)) return false;
  started_ = true;
  last_us_ = wall_us;
  return true;
}

}  // namespace sim::gui::detail
