// SPDX-License-Identifier: MIT
// src/core/records/row_builder.hpp (sim_core, header-only). Typed builders for the CSV rows that producers hand to
// the record bus (core::IRecordSink, CH02 2.4.4; CH12 12.0.3):
//
//   RowCells<File>   the cells of one row of one file, set through the typed column handles of
//                    core/records/log_columns.hpp; gives a complete RowView (IRecordSink::row) or a contiguous
//                    RowPart (IRecordSink::row_part)
//   EventRow         one events.csv row: time, event, queue class and source from the CH12 12.3.2 table
//   WarnArgs         the 17-cell row of IRecordSink::warn (source and ID cells set by the producer)
//   *_key            the RowKey of each multi-producer file (looks, tracks, dwells, detections, updates)
//
// Column 1 (run) is never set by a producer: the bus writes the run number. Every other column of a row or part must
// be set explicitly, a nullable one with set_missing() if it has no value (fill_missing() does that for the columns
// still unset, for sparse rows such as events.csv). A builder violation is a producer defect and throws
// RowBuildError, which run_one maps to E-RES INTERNAL (CH02 2.4b.3, "any other exception").
// The views and parts point into the builder: keep it alive until the bus call returns (the bus copies what it keeps).
#pragma once

#include <array>
#include <bitset>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <type_traits>

#include <pharos/types.hpp>

#include "core/errors.hpp"
#include "core/records/codes.hpp"
#include "core/records/log_codes.hpp"
#include "core/records/log_columns.hpp"
#include "core/records/row_view.hpp"
#include "core/services.hpp"

namespace sim::core::records {

class RowBuildError final : public std::logic_error {
 public:
  using std::logic_error::logic_error;
};

template <class V>
concept CellInteger = std::integral<V> && !std::same_as<V, bool> && !std::same_as<V, char> &&
                      !std::same_as<V, wchar_t> && !std::same_as<V, char8_t> && !std::same_as<V, char16_t> &&
                      !std::same_as<V, char32_t>;

template <class File>
class RowCells {
 public:
  static constexpr std::size_t kCount = File::kCount;

  void clear() noexcept {
    cells_.fill(Cell{});
    set_.reset();
  }

  template <bool Null, CellInteger V>
  void set(Col<File, I64, Null> c, V v) {
    if constexpr (std::is_unsigned_v<V>) {
      if (v > static_cast<std::make_unsigned_t<std::int64_t>>(std::numeric_limits<std::int64_t>::max())) {
        throw RowBuildError("row builder: value above the int64 range");
      }
    }
    put(c.no, Cell{static_cast<std::int64_t>(v)});
  }
  template <bool Null, CellInteger V>
  void set(Col<File, U64, Null> c, V v) {
    if constexpr (std::is_signed_v<V>) {
      if (v < 0) throw RowBuildError("row builder: negative value in a uint64 column");
    }
    put(c.no, Cell{static_cast<std::uint64_t>(v)});
  }
  template <bool Null>
  void set(Col<File, F64, Null> c, double v) {
    put(c.no, Cell{v});
  }
  template <bool Null>
  void set(Col<File, Bool, Null> c, bool v) {
    put(c.no, Cell{v});
  }
  template <bool Null>
  void set(Col<File, Str, Null> c, std::string_view v) {
    put(c.no, Cell{v});
  }
  template <bool Null>
  void set(Col<File, Enum, Null> c, std::string_view token) {
    put(c.no, Cell{token});
  }
  // A CH12 12.8.2 code of core/records/codes.hpp (or an Event): written as its token.
  template <bool Null, class E>
    requires std::is_enum_v<E> && requires(E e) { { token(e) } -> std::convertible_to<std::string_view>; }
  void set(Col<File, Enum, Null> c, E e) {
    put(c.no, Cell{std::string_view(token(e))});
  }
  template <bool Null>
  void set(Col<File, Enum, Null> c, Source s) {
    put(c.no, Cell{source_token(s)});
  }

  // Nullable columns only.
  template <class T>
  void set_missing(Col<File, T, true> c) {
    put(c.no, Cell{});
  }
  template <class T, class V>
  void set(Col<File, T, true> c, const std::optional<V>& v) {
    if (v) {
      set(c, *v);
    } else {
      set_missing(c);
    }
  }
  // The value when `has` is true, else an empty cell.
  template <class T, class V>
  void set_if(Col<File, T, true> c, bool has, const V& v) {
    if (has) {
      set(c, v);
    } else {
      set_missing(c);
    }
  }
  // For the fields that CH12 12.2.1 lets carry "no value" as NaN (LookOutcome.y_dwell, nis, pd_hat_used,
  // p_exist_after, TrackView.snr_hist, nis_last, pd_hat, p_exist of a track without KEEPS_P,
  // TruthSidecar.rows[].obs_snr_lin): NaN gives an empty cell. Use set() for every other real: there NaN is E-NUM.
  void set_nan_missing(Col<File, F64, true> c, double v) {
    if (std::isnan(v)) {
      set_missing(c);
    } else {
      set(c, v);
    }
  }
  // Every column of first .. last still unset becomes an empty cell; all of them must be nullable.
  template <class T1, bool N1, class T2, bool N2>
  void set_missing_range(Col<File, T1, N1> first, Col<File, T2, N2> last) {
    check_range(first.no, last.no);
    for (std::uint16_t no = first.no; no <= last.no; ++no) {
      if (!set_.test(no - 1u)) put_missing(no);
    }
  }
  // Every nullable column 2 .. kCount still unset becomes an empty cell; unset columns that are not nullable stay
  // unset (view() then refuses the row).
  void fill_missing() {
    for (std::uint16_t no = 2; no <= kCount; ++no) {
      if (!set_.test(no - 1u) && File::kNullable[no - 1u] == 'Y') put(no, Cell{});
    }
  }

  bool is_set(std::uint16_t no) const noexcept { return no >= 1 && no <= kCount && set_.test(no - 1u); }
  const Cell& cell(std::uint16_t no) const { return cells_.at(no - 1u); }

  // The complete row for IRecordSink::row: every column 2 .. kCount set; column 1 stays empty (the bus fills it).
  RowView view() const {
    for (std::uint16_t no = 2; no <= kCount; ++no) {
      if (!set_.test(no - 1u)) throw RowBuildError("row builder: column not set in a complete row");
    }
    return RowView{File::kName, std::span<const Cell>(cells_.data(), cells_.size())};
  }
  // Columns first .. last for IRecordSink::row_part; all of them set.
  template <class T1, bool N1, class T2, bool N2>
  RowPart part(Col<File, T1, N1> first, Col<File, T2, N2> last) const {
    check_range(first.no, last.no);
    for (std::uint16_t no = first.no; no <= last.no; ++no) {
      if (!set_.test(no - 1u)) throw RowBuildError("row builder: column not set in a row part");
    }
    return RowPart{first.no, std::span<const Cell>(cells_.data() + (first.no - 1u),
                                                   static_cast<std::size_t>(last.no - first.no + 1))};
  }
  template <class T, bool N>
  RowPart part(Col<File, T, N> only) const {
    return part(only, only);
  }

 private:
  void put(std::uint16_t no, Cell v) {
    if (no < 2 || no > kCount) throw RowBuildError("row builder: column 1 (run) is written by the bus");
    cells_[no - 1u] = v;
    set_.set(no - 1u);
  }
  void put_missing(std::uint16_t no) {
    if (File::kNullable[no - 1u] != 'Y') {
      throw RowBuildError("row builder: empty cell in a column that is not nullable");
    }
    put(no, Cell{});
  }
  static void check_range(std::uint16_t first, std::uint16_t last) {
    if (first < 2 || last < first || last > kCount) throw RowBuildError("row builder: bad column range");
  }

  std::array<Cell, kCount> cells_{};
  std::bitset<kCount> set_{};
};

// --- events.csv ------------------------------------------------------------------------------------------------------

// One events.csv row (CH12 12.3.3). t_us, event, qclass and source come from the constructor and the 12.3.2 table;
// the other cells are set by the named setters as the table prescribes for the event, and stay empty otherwise.
// WARNING rows are not built here: they go through IRecordSink::warn with WarnArgs. RUN_END and ERROR rows are the
// bus's own (CH12 Algorithm 12.1).
class EventRow {
 public:
  // Events with a fixed source.
  EventRow(Event e, Time t_us) : EventRow(e, t_us, event_info(e).source) {
    if (event_info(e).any_source) throw RowBuildError("events.csv: this event needs its source");
  }
  // src must be the table's source of e (WARNING and ERROR take any source).
  EventRow(Event e, Time t_us, Source src) {
    const EventInfo& info = event_info(e);
    if (!info.any_source && src != info.source) throw RowBuildError("events.csv: source differs from CH12 12.3.2");
    c_.set(cols::events::t_us, t_us);
    c_.set(cols::events::event, info.name);
    c_.set_if(cols::events::qclass, info.qclass >= 0, std::int64_t{info.qclass});
    c_.set(cols::events::source, src);
  }

  EventRow& target(std::uint32_t id) { return put(cols::events::target_id, id); }
  EventRow& track(TrackId id) { return put(cols::events::track_id, id); }
  EventRow& job(JobId id) { return put(cols::events::job_id, id); }
  EventRow& det(DetectionId id) { return put(cols::events::det_id, id); }
  EventRow& reason(std::string_view token) { return put(cols::events::reason, token); }
  EventRow& code(std::string_view w_or_e_class) { return put(cols::events::code, w_or_e_class); }
  EventRow& i1(std::int64_t v) { return put(cols::events::i1, v); }
  EventRow& i2(std::int64_t v) { return put(cols::events::i2, v); }
  EventRow& f1(double v) { return put(cols::events::f1, v); }
  EventRow& f2(double v) { return put(cols::events::f2, v); }
  EventRow& f3(double v) { return put(cols::events::f3, v); }
  EventRow& tag(std::string_view token) { return put(cols::events::tag, token); }
  // f1 for a value that may be NaN = "no value" (TRACK_DELETE f1 of a track without existence probability).
  EventRow& f1_nan_missing(double v) {
    c_.set_nan_missing(cols::events::f1, v);
    return *this;
  }

  RowView view() {
    c_.fill_missing();
    return c_.view();
  }

 private:
  template <class C, class V>
  EventRow& put(C col, const V& v) {
    c_.set(col, v);
    return *this;
  }
  RowCells<cols::Events> c_;
};

// The args row of IRecordSink::warn (CH02 2.4b.2, CH12 12.3.2 WARNING): the producer sets source and the cells the
// warning class uses (ID cells, reason, tag, i1, i2, f1 - f3); run, t_us, event, qclass and code are set by the bus.
class WarnArgs {
 public:
  explicit WarnArgs(Source src) { c_.set(cols::events::source, src); }

  WarnArgs& target(std::uint32_t id) { return put(cols::events::target_id, id); }
  WarnArgs& track(TrackId id) { return put(cols::events::track_id, id); }
  WarnArgs& job(JobId id) { return put(cols::events::job_id, id); }
  WarnArgs& det(DetectionId id) { return put(cols::events::det_id, id); }
  WarnArgs& reason(std::string_view token) { return put(cols::events::reason, token); }
  WarnArgs& i1(std::int64_t v) { return put(cols::events::i1, v); }
  WarnArgs& i2(std::int64_t v) { return put(cols::events::i2, v); }
  WarnArgs& f1(double v) { return put(cols::events::f1, v); }
  WarnArgs& f2(double v) { return put(cols::events::f2, v); }
  WarnArgs& f3(double v) { return put(cols::events::f3, v); }
  WarnArgs& tag(std::string_view token) { return put(cols::events::tag, token); }

  RowView view() {
    c_.fill_missing();
    c_.set(cols::events::t_us, std::int64_t{0});            // placeholders the bus overwrites
    c_.set(cols::events::event, token(Event::WARNING));
    return c_.view();
  }

 private:
  template <class C, class V>
  WarnArgs& put(C col, const V& v) {
    c_.set(col, v);
    return *this;
  }
  RowCells<cols::Events> c_;
};

// --- row keys of the multi-producer files (CH12 12.0.3, 12.4.1, 12.4.2, 12.5.2, 12.5.4, 12.6.1) ---------------------
// The RowKey parts of CH02 2.4.4:
//   - dwells.csv: seq selects the part of the dwell: 0 for the dwell columns 2 - 20, 1 + TargetId for the columns
//     24 - 45 of that target's truth row. row_close takes seq = 0 and closes the dwell with all its truth rows. The
//     bus fills columns 21 (n_rows), 22 (row) and 23 (truth_target_id = seq - 1) itself.
//   - detections.csv: seq = DetectionId, other parts 0.
//   - updates.csv: TrackId and seq = DetectionId of the first detection of the update, other parts 0.
constexpr RowKey looks_key(JobId job, TrackId track) noexcept { return RowKey{job, track, DwellKey{0, 0}, 0}; }
constexpr RowKey tracks_key(TrackId track) noexcept { return RowKey{0, track, DwellKey{0, 0}, 0}; }
constexpr RowKey dwell_key(JobId job, TrackId track, DwellKey dwell) noexcept {
  return RowKey{job, track, dwell, 0};
}
constexpr RowKey dwell_truth_key(JobId job, TrackId track, DwellKey dwell, std::uint32_t target) noexcept {
  return RowKey{job, track, dwell, std::uint64_t{target} + 1u};
}
constexpr RowKey detection_key(DetectionId det) noexcept { return RowKey{0, 0, DwellKey{0, 0}, det}; }
constexpr RowKey update_key(TrackId track, DetectionId first_det) noexcept {
  return RowKey{0, track, DwellKey{0, 0}, first_det};
}

}  // namespace sim::core::records
