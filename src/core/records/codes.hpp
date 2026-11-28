// SPDX-License-Identifier: MIT
// src/core/records/codes.hpp (sim_core, internal, header-only). Hash record constants of CH12 12.8:
// stream names and record format MAJOR numbers (12.8.1), the u16 enumeration codes and their tokens
// (12.8.2), the F1 axis bit mask (12.8.2) and the "no value" encodings (12.8.3).
//
// Codes are never changed or reused; new codes are only appended (12.8.2). Code 0 is "not
// applicable" in every enumeration; its token is the empty string (an empty CSV cell), except for
// cause, where 0 is the token NONE. The same tokens are used in the CSV columns (12.8.2).
// Tokens with a hyphen (BLAIR-OR) use an underscore in the C++ name. A reserved code (stop_kind 2,
// angle_src 2, init_cause 2, target_class 2, truth_end_reason 2, out_reason 5, sub 18, assoc 3) has
// no member and the empty token.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

#include <pharos/types.hpp>

#include "core/records/stream_id.hpp"

namespace sim::core::records {

// --- 12.8.1 streams and record format MAJOR -----------------------------------------------------

inline constexpr std::array<std::string_view, kStreamCount> kStreamName = {"truth", "timeline", "meas", "track",
                                                                           "eval"};
inline constexpr std::array<std::uint16_t, kStreamCount> kStreamMajor = {1, 1, 1, 1, 1};

// "" and 0 for an id outside the five streams.
constexpr std::string_view stream_name(StreamId s) noexcept {
  return stream_index(s) < kStreamCount ? kStreamName[stream_index(s)] : std::string_view{};
}
constexpr std::uint16_t stream_major(StreamId s) noexcept {
  return stream_index(s) < kStreamCount ? kStreamMajor[stream_index(s)] : std::uint16_t{0};
}

// --- 12.8.3 encodings of a field that has no value ----------------------------------------------

inline constexpr TrackId kNoTrack = 0;
inline constexpr std::uint32_t kNoTarget = 0xFFFFFFFFu;  // TargetId
inline constexpr DetectionId kNoDetection = 0;
inline constexpr JobId kNoJob = 0;
inline constexpr Time kNoTimeUs = -1;
// Enumerations: code 0 (the NONE member of every enum below).

// --- 12.8.2 enumeration codes -------------------------------------------------------------------

enum class TaskKind : std::uint16_t { NONE = 0, TRACK = 1, INIT = 2, CONFIRM = 3, SEARCH = 4, RESERVED = 5, OVERHEAD = 6 };
enum class Combine : std::uint16_t { NONE = 0, BLAIR_OR = 1, NCI = 2 };
// RUNNING is never written to a record; it is reserved to match CH08 JobState (12.8.2).
enum class JobState : std::uint16_t { NONE = 0, DONE = 1, DISCARDED = 2, CANCELLED = 3, PENDING = 4, RELEASED = 5,
                                      RUNNING = 6 };
enum class JobEndCause : std::uint16_t { NONE = 0, EXPIRY = 1, PLUGIN = 2, TRACK_END = 3, SCENARIO_END = 4 };
enum class StopKind : std::uint16_t { NONE = 0, DECISION = 1 };        // code 2 reserved
enum class AngleSrc : std::uint16_t { NONE = 0, MONOPULSE = 1 };       // code 2 reserved
enum class InitCause : std::uint16_t { NONE = 0, CUE = 1 };            // code 2 reserved
enum class TrackEndReason : std::uint16_t { NONE = 0, EXISTENCE = 1, COUNT_K = 2, SCORE = 3, NO_UPDATE = 4,
                                            COVARIANCE = 5, COVERAGE_EXIT = 6, SHED = 7, REJECT = 8, INIT_FAIL = 9,
                                            SCENARIO_END = 10 };
enum class TrackStatus : std::uint16_t { NONE = 0, INIT = 1, CONFIRMED = 2 };                       // CSV only
enum class TrackRole : std::uint16_t { NONE = 0, PRIMARY = 1, REDUNDANT = 2, FALSE_TRACK = 3, UNCONFIRMED = 4 };  // CSV only
enum class TargetClass : std::uint16_t { NONE = 0, AIRCRAFT = 1 };     // code 2 reserved
enum class TruthEndReason : std::uint16_t { NONE = 0, DECLARED_END = 1, SCENARIO_END = 3 };   // code 2 reserved
enum class CovReason : std::uint16_t { NONE = 0, FOV_ANGLE = 1, RANGE_WINDOW = 2, EARTH_BLOCK = 3 };
enum class GateReason : std::uint16_t { NONE = 0, NOT_ALIVE = 1, FOV_ANGLE = 2, EARTH_BLOCK = 3, RANGE_WINDOW = 4,
                                        RANGE_GATE = 5 };                                          // CSV only
enum class OutReason : std::uint16_t { NONE = 0, FOV_ANGLE = 1, RANGE_WINDOW = 2, EARTH_BLOCK = 3, TRUTH_END = 4,
                                       SCENARIO_END = 6 };              // code 5 reserved
enum class EvalKind : std::uint16_t { NONE = 0, EVAL_COV_ENTER = 1, EVAL_PRIMARY = 2, EVAL_MISASSOC = 3, EVAL_SWAP = 4,
                                      EVAL_FAIL = 5, EVAL_CENSOR = 6, EVAL_EXCLUDE = 7 };
enum class EvalState : std::uint16_t { NONE = 0, FAILED = 1, CENSORED = 2, EXCLUDED = 3 };
enum class Cause : std::uint16_t { NONE = 0, F0 = 1, F1 = 2, F2A = 3, F2B = 4, F3 = 5 };
enum class Sub : std::uint16_t { NONE = 0, INIT_FAIL = 1, NOT_CONFIRMED = 2, GRID = 3, PREPOINT = 4, TERM = 5, END = 6,
                                 UPDATE = 7, MISASSOC = 8, SHED = 9, REJECT = 10, EXISTENCE = 11, COUNT_K = 12,
                                 SCORE = 13, NO_UPDATE = 14, COVARIANCE = 15, COVERAGE = 16, TRUTH_END = 17,
                                 SCENARIO_END = 19, COVEXIT_PRED = 20, NO_COVERAGE = 21, NO_CUE = 22, SHORT = 23,
                                 COVERAGE_EXIT = 24, PREUPDATE = 25 };  // code 18 reserved
enum class Form : std::uint16_t { NONE = 0, RATIO = 1, RMS = 2, MEAN = 3, QUANT = 4, COUNT = 5, KM = 6, AJ = 7 };
enum class Assoc : std::uint16_t { NONE = 0, OWN = 1, OPPORTUNISTIC = 2, NO_ASSOC = 4, CONSUMED = 5 };
                                       // CSV only; code 3 reserved. Token NONE has code 4 here; NO_ASSOC is its C++
                                       // name because the member name NONE is the code 0 of every enum of this header.
enum class RunStatus : std::uint16_t { NONE = 0, OK = 1, REJECTED = 2, ABORT_PLUGIN = 3, ABORT_NUMERIC = 4,
                                       ABORT_RESOURCE = 5, ABORT_IO = 6, ABORT_USER = 7 };

// F1 violated axes: u8 bit mask (12.8.2). CSV text: the letters of the set bits in the order B, E, R, A.
inline constexpr std::uint8_t kAxisB = 1;
inline constexpr std::uint8_t kAxisE = 2;
inline constexpr std::uint8_t kAxisR = 4;
inline constexpr std::uint8_t kAxisA = 8;
inline std::string axes_text(std::uint8_t axes) {   // "" for 0; bits above 8 are ignored
  std::string s;
  if (axes & kAxisB) s.push_back('B');
  if (axes & kAxisE) s.push_back('E');
  if (axes & kAxisR) s.push_back('R');
  if (axes & kAxisA) s.push_back('A');
  return s;
}

template <class E>
  requires std::is_enum_v<E> && std::is_same_v<std::underlying_type_t<E>, std::uint16_t>
constexpr std::uint16_t code(E e) noexcept {
  return static_cast<std::uint16_t>(e);
}

// --- tokens (12.8.2). "" for code 0 and for a value outside the table. --------------------------

namespace detail {
template <std::size_t N>
constexpr std::string_view pick(const std::array<std::string_view, N>& t, std::uint16_t c) noexcept {
  return c < N ? t[c] : std::string_view{};
}
}  // namespace detail

constexpr std::string_view token(TaskKind e) noexcept {
  constexpr std::array<std::string_view, 7> t = {"", "TRACK", "INIT", "CONFIRM", "SEARCH", "RESERVED", "OVERHEAD"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(Combine e) noexcept {
  constexpr std::array<std::string_view, 3> t = {"", "BLAIR-OR", "NCI"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(JobState e) noexcept {
  constexpr std::array<std::string_view, 7> t = {"", "DONE", "DISCARDED", "CANCELLED", "PENDING", "RELEASED", "RUNNING"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(JobEndCause e) noexcept {
  constexpr std::array<std::string_view, 5> t = {"", "EXPIRY", "PLUGIN", "TRACK_END", "SCENARIO_END"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(StopKind e) noexcept {
  constexpr std::array<std::string_view, 2> t = {"", "DECISION"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(AngleSrc e) noexcept {
  constexpr std::array<std::string_view, 2> t = {"", "MONOPULSE"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(InitCause e) noexcept {
  constexpr std::array<std::string_view, 2> t = {"", "CUE"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(TrackEndReason e) noexcept {
  constexpr std::array<std::string_view, 11> t = {"", "EXISTENCE", "COUNT_K", "SCORE", "NO_UPDATE", "COVARIANCE",
                                                  "COVERAGE_EXIT", "SHED", "REJECT", "INIT_FAIL", "SCENARIO_END"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(TrackStatus e) noexcept {
  constexpr std::array<std::string_view, 3> t = {"", "INIT", "CONFIRMED"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(TrackRole e) noexcept {
  constexpr std::array<std::string_view, 5> t = {"", "PRIMARY", "REDUNDANT", "FALSE_TRACK", "UNCONFIRMED"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(TargetClass e) noexcept {
  constexpr std::array<std::string_view, 2> t = {"", "AIRCRAFT"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(TruthEndReason e) noexcept {
  constexpr std::array<std::string_view, 4> t = {"", "DECLARED_END", "", "SCENARIO_END"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(CovReason e) noexcept {
  constexpr std::array<std::string_view, 4> t = {"", "FOV_ANGLE", "RANGE_WINDOW", "EARTH_BLOCK"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(GateReason e) noexcept {
  constexpr std::array<std::string_view, 6> t = {"", "NOT_ALIVE", "FOV_ANGLE", "EARTH_BLOCK", "RANGE_WINDOW",
                                                 "RANGE_GATE"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(OutReason e) noexcept {
  constexpr std::array<std::string_view, 7> t = {"", "FOV_ANGLE", "RANGE_WINDOW", "EARTH_BLOCK", "TRUTH_END",
                                                 "", "SCENARIO_END"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(EvalKind e) noexcept {
  constexpr std::array<std::string_view, 8> t = {"", "EVAL_COV_ENTER", "EVAL_PRIMARY", "EVAL_MISASSOC", "EVAL_SWAP",
                                                 "EVAL_FAIL", "EVAL_CENSOR", "EVAL_EXCLUDE"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(EvalState e) noexcept {
  constexpr std::array<std::string_view, 4> t = {"", "FAILED", "CENSORED", "EXCLUDED"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(Cause e) noexcept {
  constexpr std::array<std::string_view, 6> t = {"NONE", "F0", "F1", "F2A", "F2B", "F3"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(Sub e) noexcept {
  constexpr std::array<std::string_view, 26> t = {
      "",          "INIT_FAIL",  "NOT_CONFIRMED", "GRID",       "PREPOINT",      "TERM",        "END",
      "UPDATE",    "MISASSOC",   "SHED",          "REJECT",     "EXISTENCE",     "COUNT_K",     "SCORE",
      "NO_UPDATE", "COVARIANCE", "COVERAGE",      "TRUTH_END",  "",              "SCENARIO_END", "COVEXIT_PRED",
      "NO_COVERAGE", "NO_CUE",   "SHORT",         "COVERAGE_EXIT", "PREUPDATE"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(Form e) noexcept {
  constexpr std::array<std::string_view, 8> t = {"", "RATIO", "RMS", "MEAN", "QUANT", "COUNT", "KM", "AJ"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(Assoc e) noexcept {
  constexpr std::array<std::string_view, 6> t = {"", "OWN", "OPPORTUNISTIC", "", "NONE", "CONSUMED"};
  return detail::pick(t, code(e));
}
constexpr std::string_view token(RunStatus e) noexcept {
  constexpr std::array<std::string_view, 8> t = {"", "OK", "REJECTED", "ABORT_PLUGIN", "ABORT_NUMERIC",
                                                 "ABORT_RESOURCE", "ABORT_IO", "ABORT_USER"};
  return detail::pick(t, code(e));
}

}  // namespace sim::core::records
