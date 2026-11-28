// SPDX-License-Identifier: MIT
// src/log/row_assembler.hpp (sim_log). The row assembler of CH12 12.0.3: collects the column parts of the
// multi-producer rows by RowKey (IRecordSink::row_part) and builds the complete rows at row_close.
//
// Multi-producer files and their keys (CH12 12.4.1, 12.4.2, 12.5.2, 12.5.4, 12.6.1; CH02 2.4.4; the key makers of
// core/records/row_builder.hpp):
//   looks.csv        (JobId, TrackId)                  producer columns 2 - 125
//   tracks.csv       (TrackId)                         producer columns 2 - 32
//   detections.csv   (seq = DetectionId)               producer columns 2 - 29
//   updates.csv      (TrackId, seq = first DetectionId) producer columns 2 - 61
//   dwells.csv       (JobId, TrackId, DwellKey); seq = 0: dwell columns 2 - 20; seq = 1 + TargetId: the columns
//                    24 - 45 of that target's truth row (TargetId 0 - 0xFFFFFFFE; 0xFFFFFFFF is "no target")
// The assembler fills column 1 (run) of every row and, in dwells.csv, columns 21 (n_rows), 22 (row) and 23
// (truth_target_id = seq - 1). A dwell gives one row per truth row in ascending TargetId order, or one row with
// n_rows = 0 and every truth column empty.
// Every column of a part must be one the producers own and not yet sent for that key; at row_close every producer
// column must be set. Violations are E-RES INTERNAL. String cells are copied: a part may outlive the producer's
// buffers (a dwell part from DWELL_START is closed at the LOOK_END processing).
#pragma once

#include <bitset>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <tuple>
#include <variant>
#include <vector>

#include <pharos/types.hpp>

#include "core/records/log_schema.hpp"
#include "core/services.hpp"

namespace sim::log {

class RowAssembler {
 public:
  using Emit = std::function<void(std::span<const core::Cell>)>;

  explicit RowAssembler(std::int64_t run) : run_(run) {}

  static bool multi_producer(core::FileId f) noexcept;

  // Stores one part whose cells passed check_cells. t: time for an error.
  void add(core::FileId f, const core::RowKey& key, const core::RowPart& part, Time t);
  // Builds the rows of `key` (dwells.csv: seq must be 0) and passes each to emit, then forgets the key.
  void close(core::FileId f, const core::RowKey& key, Time t, const Emit& emit);

  std::size_t open_rows() const noexcept;   // keys added and not closed (a dwell counts once)
  void clear() noexcept;                    // drops every open row (a stopped run, CH12 12.1.2)

 private:
  using Stored = std::variant<std::monostate, std::int64_t, std::uint64_t, double, bool, std::string>;
  struct Pending {
    std::vector<Stored> cells;   // one per schema column
    std::bitset<128> filled;
  };
  struct DwellPending {
    Pending dwell;                           // columns 2 - 20
    std::map<std::uint64_t, Pending> truth;  // seq -> columns 24 - 45
  };
  using Key = std::tuple<JobId, TrackId, Time, std::uint8_t, std::uint64_t>;

  static Key key_of(const core::RowKey& k, bool with_seq) noexcept;
  static void store(Pending& p, const core::records::FileSchema& s, const core::RowPart& part, Time t);
  static void require_filled(const Pending& p, const core::records::FileSchema& s, std::uint16_t first,
                             std::uint16_t last, Time t);
  void view_of(const Pending& p, std::vector<core::Cell>& out) const;

  std::int64_t run_;
  std::map<Key, Pending> rows_[core::file_id::kCount];
  std::map<Key, DwellPending> dwells_;
  std::vector<core::Cell> buf_;
};

}  // namespace sim::log
