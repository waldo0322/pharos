// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/core/records/truth_records.hpp (internal, truth side). Records of the stream truth/1 (CH12 12.8.3)
// and their encoders. Fields in table order; names are the CH12 field names (class -> cls, a C++ keyword).
// Positions, velocities and accelerations are ENU m, m/s, m/s^2 (CH12 12.8.3, 00 0.9).
//
// SPEC-GAP: CH02 2.2.5 and 2.3.1 make the truth record encoders (truth stream, meas DET and TRUTH_ROW)
// sim_world code and the eval encoders sim_eval code, so that control software never includes a truth
// record format, but name no file. The headers of the truth, meas and eval streams are in
// src/core/records/ and carry the CH02 2.3.1 guard above, so a CONTROL or plugin translation unit that
// includes one does not compile; their contents use plain integer ids (no world types), so they can move
// to src/world/ and src/eval/ unchanged. timeline_records.hpp and track_records.hpp have no guard:
// control software writes those streams.

#include <cstdint>
#include <span>

#include <pharos/types.hpp>

#include "core/records/codes.hpp"
#include "core/records/record_writer.hpp"

namespace sim::core::records {

struct TruthSampleRec {  // rec 1 SAMPLE, 86 bytes: 20 Hz grid sample t = 50 000 m (CH12 12.8.4)
  static constexpr StreamId kStream = StreamId::TRUTH;
  static constexpr std::uint16_t kRec = 1;
  static constexpr const char* kName = "truth/SAMPLE";
  std::uint32_t target_id;
  Time t_us;
  Vec<3> p_enu_m;
  Vec<3> v_enu_mps;
  Vec<3> a_enu_mps2;
};

struct TruthSpawnRec {  // rec 2 SPAWN, 72 bytes
  static constexpr StreamId kStream = StreamId::TRUTH;
  static constexpr std::uint16_t kRec = 2;
  static constexpr const char* kName = "truth/SPAWN";
  std::uint32_t target_id;
  Time t_us;
  TargetClass cls;  // field "class"
  double rcs_mean_m2;
  Vec<3> p_enu_m;
  Vec<3> v_enu_mps;
};

struct TruthEndRec {  // rec 4 END, 16 bytes
  static constexpr StreamId kStream = StreamId::TRUTH;
  static constexpr std::uint16_t kRec = 4;
  static constexpr const char* kName = "truth/END";
  std::uint32_t target_id;
  Time t_us;
  TruthEndReason reason;
};

// Each encoder clears buf, writes the record (u16 rec first) and returns a view of buf.
std::span<const std::byte> encode(const TruthSampleRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TruthSpawnRec& r, RecordBuffer& buf);
std::span<const std::byte> encode(const TruthEndRec& r, RecordBuffer& buf);

}  // namespace sim::core::records
