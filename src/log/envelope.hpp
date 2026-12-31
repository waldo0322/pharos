// SPDX-License-Identifier: MIT
// src/log/envelope.hpp (sim_log). The truth envelope of a run: manifest scenario.truth_envelope (CH12 12.7.1), the
// input of the CH01 REQ-SYS-090 judgement. Per axis the binary64 minimum and maximum of the slant range r, the
// bearing B and the geometric elevation E of every truth sample (every target, every 20 Hz grid time inside its
// truth life: the truth/1 SAMPLE set), and the tokens of the axes whose minimum or maximum lies outside the source
// target bounds (closed intervals, degree bounds converted with K_d2r, exact comparison, no tolerance).
//
// The values are the truth.csv columns range_m, b_rad and e_rad (CH12 12.6.3), which are empty at a range below 1 m;
// such a sample does not count. The bus collects them from the truth.csv rows it receives before the file filter
// (CH02 2.8.7); the bus hands those rows to its single tap (ILogSink::attach), so EnvelopeTap sits there and passes
// everything on to the GUI tap, if any.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <pharos/types.hpp>

#include "core/records/row_view.hpp"
#include "core/services.hpp"

namespace sim::log {

// Source target bounds of CH01 REQ-SYS-090: slant range 20 000 - 120 000 m, elevation 2 - 80 deg, bearing
// -60 - 60 deg.
inline constexpr double kEnvelopeRangeMinM = 20000.0;
inline constexpr double kEnvelopeRangeMaxM = 120000.0;
inline constexpr double kEnvelopeElevMinDeg = 2.0;
inline constexpr double kEnvelopeElevMaxDeg = 80.0;
inline constexpr double kEnvelopeBearingMinDeg = -60.0;
inline constexpr double kEnvelopeBearingMaxDeg = 60.0;

struct EnvelopeValue {                     // scenario.truth_envelope
  double range_min_m = 0.0, range_max_m = 0.0;
  double elev_min_rad = 0.0, elev_max_rad = 0.0;
  double bearing_min_rad = 0.0, bearing_max_rad = 0.0;
  std::vector<std::string_view> outside;   // subsequence of RANGE, ELEV, BEARING, in this order
};

class TruthEnvelope {
 public:
  // One truth sample (range_m, b_rad, e_rad of its truth.csv row).
  void add(double range_m, double bearing_rad, double elev_rad) noexcept;
  std::uint64_t samples() const noexcept { return n_; }
  // nullopt when no sample arrived (REJECTED run, run stopped before the first grid time): JSON null.
  std::optional<EnvelopeValue> value() const;
  void clear() noexcept { *this = TruthEnvelope(); }

 private:
  std::uint64_t n_ = 0;
  double r_lo_ = 0.0, r_hi_ = 0.0, b_lo_ = 0.0, b_hi_ = 0.0, e_lo_ = 0.0, e_hi_ = 0.0;
};

// The outside tokens of one envelope (CH12 12.7.1 order).
std::vector<std::string_view> envelope_outside(const EnvelopeValue& v);

// An IRecordSink for ILogSink::attach: every truth.csv row feeds the envelope; every call is then passed on to next
// (the GUI tap) when there is one.
class EnvelopeTap final : public core::IRecordSink {
 public:
  explicit EnvelopeTap(TruthEnvelope& envelope, core::IRecordSink* next = nullptr) noexcept
      : envelope_(envelope), next_(next) {}

  void hash_record(core::StreamId s, std::span<const std::byte> encoded) override;
  void row(core::FileId f, const core::RowView& row) override;
  void row_part(core::FileId f, const core::RowKey& key, const core::RowPart& columns) override;
  void row_close(core::FileId f, const core::RowKey& key) override;
  void warn(std::string_view w_class, Time t_us, const core::RowView& args) override;

 private:
  TruthEnvelope& envelope_;
  core::IRecordSink* next_;
};

}  // namespace sim::log
