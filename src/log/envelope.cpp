// SPDX-License-Identifier: MIT
// src/log/envelope.cpp (sim_log). Truth envelope accumulator and its bus tap (CH12 12.7.1, CH01 REQ-SYS-090).
#include "log/envelope.hpp"

#include <variant>

#include "core/constants.hpp"
#include "core/records/log_columns.hpp"

namespace sim::log {

void TruthEnvelope::add(double range_m, double bearing_rad, double elev_rad) noexcept {
  if (n_ == 0) {
    r_lo_ = r_hi_ = range_m;
    b_lo_ = b_hi_ = bearing_rad;
    e_lo_ = e_hi_ = elev_rad;
  } else {
    if (range_m < r_lo_) r_lo_ = range_m;
    if (range_m > r_hi_) r_hi_ = range_m;
    if (bearing_rad < b_lo_) b_lo_ = bearing_rad;
    if (bearing_rad > b_hi_) b_hi_ = bearing_rad;
    if (elev_rad < e_lo_) e_lo_ = elev_rad;
    if (elev_rad > e_hi_) e_hi_ = elev_rad;
  }
  ++n_;
}

std::vector<std::string_view> envelope_outside(const EnvelopeValue& v) {
  // Degree bounds: one binary64 multiplication by K_d2r each (CH04 EQ-04-012).
  constexpr double k = constants::K_D2R;
  std::vector<std::string_view> out;
  if (v.range_min_m < kEnvelopeRangeMinM || v.range_max_m > kEnvelopeRangeMaxM) out.push_back("RANGE");
  if (v.elev_min_rad < kEnvelopeElevMinDeg * k || v.elev_max_rad > kEnvelopeElevMaxDeg * k) out.push_back("ELEV");
  if (v.bearing_min_rad < kEnvelopeBearingMinDeg * k || v.bearing_max_rad > kEnvelopeBearingMaxDeg * k) {
    out.push_back("BEARING");
  }
  return out;
}

std::optional<EnvelopeValue> TruthEnvelope::value() const {
  if (n_ == 0) return std::nullopt;
  EnvelopeValue v{r_lo_, r_hi_, e_lo_, e_hi_, b_lo_, b_hi_, {}};
  v.outside = envelope_outside(v);
  return v;
}

void EnvelopeTap::hash_record(core::StreamId s, std::span<const std::byte> encoded) {
  if (next_ != nullptr) next_->hash_record(s, encoded);
}

void EnvelopeTap::row(core::FileId f, const core::RowView& row) {
  namespace tc = core::records::cols::truth;
  if (f == core::file_id::kTruth && row.cells.size() >= tc::e_rad.no) {
    const auto* r = std::get_if<double>(&row.cells[tc::range_m.no - 1u]);
    const auto* b = std::get_if<double>(&row.cells[tc::b_rad.no - 1u]);
    const auto* e = std::get_if<double>(&row.cells[tc::e_rad.no - 1u]);
    if (r != nullptr && b != nullptr && e != nullptr) envelope_.add(*r, *b, *e);
  }
  if (next_ != nullptr) next_->row(f, row);
}

void EnvelopeTap::row_part(core::FileId f, const core::RowKey& key, const core::RowPart& columns) {
  if (next_ != nullptr) next_->row_part(f, key, columns);
}

void EnvelopeTap::row_close(core::FileId f, const core::RowKey& key) {
  if (next_ != nullptr) next_->row_close(f, key);
}

void EnvelopeTap::warn(std::string_view w_class, Time t_us, const core::RowView& args) {
  if (next_ != nullptr) next_->warn(w_class, t_us, args);
}

}  // namespace sim::log
