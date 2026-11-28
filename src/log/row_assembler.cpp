// SPDX-License-Identifier: MIT
// src/log/row_assembler.cpp (sim_log). Multi-producer rows of CH12 12.0.3.
#include "log/row_assembler.hpp"

#include "core/errors.hpp"
#include "core/records/codes.hpp"
#include "core/records/log_columns.hpp"

namespace sim::log {

namespace rec = core::records;
namespace fid = core::file_id;

namespace {

// dwells.csv column ranges (CH12 12.4.1 fill table with the seq decision of core/records/row_builder.hpp).
constexpr std::uint16_t kDwellLast = 20;      // last dwell column (n_det)
constexpr std::uint16_t kDwellNRows = 21;     // n_rows: assembler
constexpr std::uint16_t kDwellRow = 22;       // row: assembler
constexpr std::uint16_t kDwellTarget = 23;    // truth_target_id: assembler (seq - 1)
constexpr std::uint16_t kTruthFirst = 24;     // first producer column of a truth row
static_assert(rec::cols::dwells::n_det.no == kDwellLast && rec::cols::dwells::n_rows.no == kDwellNRows &&
              rec::cols::dwells::row.no == kDwellRow && rec::cols::dwells::truth_target_id.no == kDwellTarget &&
              rec::cols::dwells::truth_bound.no == kTruthFirst, "dwells.csv layout of CH12 12.4.1");

[[noreturn]] void internal(Time t, const rec::FileSchema& s, std::string_view what) {
  core::abort_run(core::ErrorClass::RES, t, "INTERNAL", "{} {}", s.file, what);
}

}  // namespace

bool RowAssembler::multi_producer(core::FileId f) noexcept {
  return f == fid::kLooks || f == fid::kTracks || f == fid::kDwells || f == fid::kDetections || f == fid::kUpdates;
}

RowAssembler::Key RowAssembler::key_of(const core::RowKey& k, bool with_seq) noexcept {
  return Key{k.job, k.track, k.dwell.start_us, k.dwell.idx, with_seq ? k.seq : 0};
}

void RowAssembler::store(Pending& p, const rec::FileSchema& s, const core::RowPart& part, Time t) {
  if (p.cells.empty()) p.cells.resize(s.columns.size());
  for (std::size_t i = 0; i < part.cells.size(); ++i) {
    const std::size_t col = part.first_col - 1u + i;
    if (p.filled.test(col)) {
      core::abort_run(core::ErrorClass::RES, t, "INTERNAL", "{} {}: column sent twice for one key", s.file,
                      s.columns[col].name);
    }
    std::visit(
        [&](const auto& v) {
          using V = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<V, std::string_view>) {
            p.cells[col] = std::string(v);
          } else {
            p.cells[col] = v;
          }
        },
        part.cells[i]);
    p.filled.set(col);
  }
}

void RowAssembler::require_filled(const Pending& p, const rec::FileSchema& s, std::uint16_t first,
                                  std::uint16_t last, Time t) {
  for (std::uint16_t no = first; no <= last; ++no) {
    if (!p.filled.test(no - 1u)) {
      core::abort_run(core::ErrorClass::RES, t, "INTERNAL", "{} {}: column unset at row_close", s.file,
                      s.columns[no - 1u].name);
    }
  }
}

void RowAssembler::view_of(const Pending& p, std::vector<core::Cell>& out) const {
  out.resize(p.cells.size());
  for (std::size_t i = 0; i < p.cells.size(); ++i) {
    out[i] = std::visit(
        [](const auto& v) -> core::Cell {
          using V = std::decay_t<decltype(v)>;
          if constexpr (std::is_same_v<V, std::string>) {
            return core::Cell{std::string_view(v)};
          } else {
            return core::Cell{v};
          }
        },
        p.cells[i]);
  }
  out[0] = core::Cell{run_};
}

void RowAssembler::add(core::FileId f, const core::RowKey& key, const core::RowPart& part, Time t) {
  const rec::FileSchema& s = *rec::log_schema(f);
  if (!multi_producer(f)) internal(t, s, "row_part on a file without multi-producer rows");
  const std::size_t n = part.cells.size();
  const std::size_t ncols = s.columns.size();
  if (n == 0 || part.first_col < 2 || part.first_col - 1u + n > ncols) internal(t, s, "row_part column range");
  const auto last = static_cast<std::uint16_t>(part.first_col + n - 1u);
  if (f != fid::kDwells) {
    store(rows_[f][key_of(key, true)], s, part, t);
    return;
  }
  if (key.seq == 0) {
    if (last > kDwellLast) internal(t, s, "dwell part outside columns 2 - 20");
    store(dwells_[key_of(key, false)].dwell, s, part, t);
  } else {
    if (part.first_col < kTruthFirst) internal(t, s, "truth-row part outside columns 24 - 45");
    // seq = 1 + TargetId of a real target: 0xFFFFFFFF is "no target" (CH12 12.8.3) and larger values are no TargetId.
    if (key.seq > std::uint64_t{rec::kNoTarget}) internal(t, s, "truth-row seq is not 1 + a TargetId");
    store(dwells_[key_of(key, false)].truth[key.seq], s, part, t);
  }
}

void RowAssembler::close(core::FileId f, const core::RowKey& key, Time t, const Emit& emit) {
  const rec::FileSchema& s = *rec::log_schema(f);
  if (!multi_producer(f)) internal(t, s, "row_close on a file without multi-producer rows");
  const auto ncols = static_cast<std::uint16_t>(s.columns.size());
  if (f != fid::kDwells) {
    auto& rows = rows_[f];
    const auto it = rows.find(key_of(key, true));
    if (it == rows.end()) internal(t, s, "row_close of a key without parts");
    require_filled(it->second, s, 2, ncols, t);
    view_of(it->second, buf_);
    emit(buf_);
    rows.erase(it);
    return;
  }
  if (key.seq != 0) internal(t, s, "row_close of a dwell needs seq 0");
  const auto it = dwells_.find(key_of(key, false));
  if (it == dwells_.end() || it->second.dwell.cells.empty()) internal(t, s, "row_close of a dwell without its columns");
  DwellPending& d = it->second;
  require_filled(d.dwell, s, 2, kDwellLast, t);
  const auto n_rows = static_cast<std::int64_t>(d.truth.size());
  view_of(d.dwell, buf_);
  buf_[kDwellNRows - 1u] = core::Cell{n_rows};
  if (d.truth.empty()) {
    buf_[kDwellRow - 1u] = core::Cell{std::int64_t{0}};
    for (std::uint16_t no = kDwellTarget; no <= ncols; ++no) buf_[no - 1u] = core::Cell{};
    emit(buf_);
  } else {
    std::vector<core::Cell> truth;
    std::int64_t row = 0;
    for (const auto& [seq, tp] : d.truth) {
      require_filled(tp, s, kTruthFirst, ncols, t);
      view_of(tp, truth);
      buf_[kDwellRow - 1u] = core::Cell{row++};
      buf_[kDwellTarget - 1u] = core::Cell{static_cast<std::int64_t>(seq - 1u)};
      for (std::uint16_t no = kTruthFirst; no <= ncols; ++no) buf_[no - 1u] = truth[no - 1u];
      emit(buf_);
    }
  }
  dwells_.erase(it);
}

std::size_t RowAssembler::open_rows() const noexcept {
  std::size_t n = dwells_.size();
  for (const auto& r : rows_) n += r.size();
  return n;
}

void RowAssembler::clear() noexcept {
  for (auto& r : rows_) r.clear();
  dwells_.clear();
}

}  // namespace sim::log
