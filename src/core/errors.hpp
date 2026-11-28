// SPDX-License-Identifier: MIT
// src/core/errors.hpp (sim_core). Error transport of CH02 2.4b: error classes, RunError, RunAbort and abort_run
// (2.4b.3), the run.stop table of 2.4b.3 (ADR-0205), the exit code of EQ-02-003 (2.4b.6) and the sim_core wrappers
// that turn the status results of the sim_base time helpers into RunAbort (2.4b.4). The other converters of the
// failure channel (num status values, finiteness, exceptions of sim_base and of the record encoders) are in
// src/core/failure.hpp.
// Header-only. Formatting uses std::to_chars only (CH03 3.7.1 #9); no printf family, no C variadic arguments.
#pragma once

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>

#include <pharos/types.hpp>

#include "core/records/codes.hpp"   // records::RunStatus (CH12 12.8.2 run_status codes), header-only
#include "core/time.hpp"

namespace sim::core {

enum class ErrorClass : std::uint8_t { CFG = 0, PLG = 1, NUM = 2, RES = 3, IO = 4 };

// The component that raised an error or a warning (CH02 2.4b.3): the `source` column of events.csv (CH12 12.3.3),
// which the ERROR row of a stopped run and every WARNING row need. Written to events.csv by token (source_token), never
// by value.
enum class Source : std::uint8_t {
  ENGINE = 0, TARGET_SIM = 1, SENSOR = 2, TRACKER = 3, TRACK_MGMT = 4, HOST_JOB = 5, DISPATCHER = 6, SEARCH_MGR = 7,
  PLUGIN = 8, EVALUATOR = 9 };

constexpr std::string_view source_token(Source s) noexcept {
  switch (s) {
    case Source::ENGINE: return "ENGINE";
    case Source::TARGET_SIM: return "TARGET_SIM";
    case Source::SENSOR: return "SENSOR";
    case Source::TRACKER: return "TRACKER";
    case Source::TRACK_MGMT: return "TRACK_MGMT";
    case Source::HOST_JOB: return "HOST_JOB";
    case Source::DISPATCHER: return "DISPATCHER";
    case Source::SEARCH_MGR: return "SEARCH_MGR";
    case Source::PLUGIN: return "PLUGIN";
    case Source::EVALUATOR: return "EVALUATOR";
  }
  return "ENGINE";
}

// SPEC-GAP: CH02 2.4.5 names core::FixedText<N> (fixed UTF-8 buffer of N bytes, src/core/errors.hpp) as an internal
// type with no interface. Interface chosen: append() keeps the
// text a prefix of everything appended, cut at a UTF-8 character boundary (2.4b.3: "cut to 200 UTF-8 bytes at a
// character boundary"); once something was cut, later appends are ignored.
template <std::size_t N>
class FixedText {
  static_assert(N >= 1);

 public:
  FixedText() noexcept = default;
  explicit FixedText(std::string_view s) noexcept { append(s); }

  void append(std::string_view s) noexcept {
    if (cut_) return;
    const std::size_t room = N - len_;
    std::size_t n = s.size();
    if (n > room) {
      n = room;
      // Byte s[n] is the first byte left out. While it is a continuation byte (10xxxxxx), the character that
      // contains it started inside the kept part, so drop that partial character too.
      while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0u) == 0x80u) --n;
      cut_ = true;
    }
    for (std::size_t i = 0; i < n; ++i) buf_[len_ + i] = s[i];
    len_ += n;
    buf_[len_] = '\0';
  }
  void clear() noexcept {
    len_ = 0;
    cut_ = false;
    buf_[0] = '\0';
  }

  std::string_view view() const noexcept { return {buf_, len_}; }
  const char* c_str() const noexcept { return buf_; }
  std::size_t size() const noexcept { return len_; }
  bool cut() const noexcept { return cut_; }
  static constexpr std::size_t capacity() noexcept { return N; }

 private:
  char buf_[N + 1] = {};
  std::size_t len_ = 0;
  bool cut_ = false;
};

inline constexpr std::size_t kMessageMax = 200;  // RunError.message, UTF-8 bytes (2.4b.3)
// SPEC-GAP: run.stop.message is "<rule>: <message>" (2.4b.3 table) but no limit is given for the whole text.
// Rule tokens are short record tokens, so 256 bytes hold every token of the spec plus a full 200-byte message.
inline constexpr std::size_t kStopMessageMax = 256;

using MessageText = FixedText<kMessageMax>;
using StopText = FixedText<kStopMessageMax>;

struct RunError {
  ErrorClass cls;
  Time t_us;              // engine time when detected; -1 before the first event
  std::string_view rule;  // record token (a string literal), e.g. QUEUE_LIMIT, STEP_LIMIT, TIME_OVERFLOW, NONFINITE,
                          // MXCSR_START, MXCSR_ENGINE, MXCSR_END, MXCSR_PLUGIN, SENSOR_CMD, PARAM_ACCESS, PLUGIN_META,
                          // ORACLE_LEAK, GEO_* (CH04 4.4.6), MEMORY, INTERNAL, CSV_TOKEN, MANIFEST_SCHEMA
                          // NUM_CHOL_PIVOT, NUM_LU_PIVOT, NUM_ETA_BRACKET, NUM_ETA_ITER, NUM_SERIES_TERMS, NUM_DOMAIN
                          // (INF-NUM-v1 failures, src/core/num/status.hpp), RNG_DOMAIN (CH03 3.5.3)
  MessageText message;    // fixed template filled with IDs, keys and values only
  Source src = Source::ENGINE;   // set by abort_run_from, ENGINE otherwise
};

// Thrown inside a run; caught only in run_one (CH02 Algorithm 2.3) and rethrown unchanged by the plugin host.
class RunAbort final : public std::exception {
 public:
  explicit RunAbort(RunError e) noexcept : error_(e) {
    what_.append(error_.rule);
    what_.append(": ");
    what_.append(error_.message.view());
  }
  const RunError& error() const noexcept { return error_; }
  // SPEC-GAP: the spec does not say what what() returns. It returns run.stop.message of the 2.4b.3 table,
  // "<rule>: <message>".
  const char* what() const noexcept override { return what_.c_str(); }

 private:
  RunError error_;
  StopText what_;
};

namespace detail {

template <class T>
inline constexpr bool kAlwaysFalse = false;

template <class T>
inline constexpr bool kIsCharType = std::is_same_v<T, char> || std::is_same_v<T, wchar_t> ||
                                    std::is_same_v<T, char8_t> || std::is_same_v<T, char16_t> ||
                                    std::is_same_v<T, char32_t>;

template <std::size_t N, class I>
void append_integer(FixedText<N>& out, I v) noexcept {
  char buf[24];
  const std::to_chars_result r = std::to_chars(buf, buf + sizeof buf, v);
  if (r.ec == std::errc{}) out.append(std::string_view(buf, static_cast<std::size_t>(r.ptr - buf)));
}

// INF-SERIAL-v1 real notation (CH12 12.2.2, EQ-12-001): std::to_chars without a format argument, -0 written as 0.
template <std::size_t N>
void append_double(FixedText<N>& out, double v) noexcept {
  if (v == 0.0) v = 0.0;  // -0.0 -> +0.0
  char buf[32];
  const std::to_chars_result r = std::to_chars(buf, buf + sizeof buf, v);
  if (r.ec == std::errc{}) out.append(std::string_view(buf, static_cast<std::size_t>(r.ptr - buf)));
}

// One argument of abort_run: integers in decimal, doubles in the INF-SERIAL-v1 notation, strings verbatim (2.4b.3).
// SPEC-GAP: 2.4b.3 names these three kinds only. Enumerations are written as their integer code; bool and the
// character types are rejected at compile time (no spelling is specified); float and long double are forbidden
// anyway (CH03 3.7.1 #12).
template <std::size_t N, class T>
void append_arg(FixedText<N>& out, const T& v) noexcept {
  using U = std::remove_cvref_t<T>;
  if constexpr (std::is_same_v<U, bool>) {
    static_assert(kAlwaysFalse<U>, "abort_run: bool has no specified spelling; pass an integer or a string");
  } else if constexpr (std::is_enum_v<U>) {
    append_integer(out, static_cast<std::underlying_type_t<U>>(v));
  } else if constexpr (std::is_integral_v<U>) {
    static_assert(!kIsCharType<U>, "abort_run: pass characters as strings");
    append_integer(out, v);
  } else if constexpr (std::is_same_v<U, double>) {
    append_double(out, v);
  } else if constexpr (std::is_floating_point_v<U>) {
    static_assert(kAlwaysFalse<U>, "abort_run: float and long double are forbidden (CH03 3.7.1 #12)");
  } else if constexpr (std::is_convertible_v<const T&, std::string_view>) {
    out.append(std::string_view(v));
  } else {
    static_assert(kAlwaysFalse<U>, "abort_run: unsupported argument type");
  }
}

template <std::size_t N, class T>
void fill_next(FixedText<N>& out, std::string_view tmpl, std::size_t& pos, const T& v) noexcept {
  const std::size_t p = tmpl.find("{}", pos);
  if (p == std::string_view::npos) return;  // SPEC-GAP: more arguments than "{}" places: the rest are dropped
  out.append(tmpl.substr(pos, p - pos));
  append_arg(out, v);
  pos = p + 2;
}

}  // namespace detail

// Fills the "{}" places of tmpl from left to right (CH02 2.4b.3) and cuts the result to kMessageMax bytes.
// SPEC-GAP: with fewer arguments than places, the remaining "{}" stay in the text as written.
template <class... Args>
MessageText format_message(std::string_view tmpl, const Args&... args) noexcept {
  MessageText out;
  std::size_t pos = 0;
  (detail::fill_next(out, tmpl, pos, args), ...);
  out.append(tmpl.substr(pos));
  return out;
}

// rule: a string literal (record token). tmpl: fixed text with "{}" places filled left to right; integers in decimal,
// doubles with the INF-SERIAL-v1 notation (CH12 12.2.2), strings verbatim; std::to_chars only.
// The message is cut to 200 UTF-8 bytes at a character boundary.
template <class... Args>
[[noreturn]] void abort_run(ErrorClass cls, Time t, std::string_view rule, std::string_view tmpl, const Args&... args) {
  throw RunAbort(RunError{cls, t, rule, format_message(tmpl, args...)});
}

// abort_run with the raising component named (events.csv ERROR row, CH12 12.3.2). Components other than the engine
// kernel and the run assembler use this form.
template <class... Args>
[[noreturn]] void abort_run_from(Source src, ErrorClass cls, Time t, std::string_view rule, std::string_view tmpl,
                                 const Args&... args) {
  throw RunAbort(RunError{cls, t, rule, format_message(tmpl, args...), src});
}

// ---------------------------------------------------------------------------------------------------------------------
// Tokens and the run.stop table of CH02 2.4b.3 (ADR-0205). The run_status tokens are the record tokens of CH12 12.8.2.

constexpr std::string_view code_token(ErrorClass c) noexcept {
  switch (c) {
    case ErrorClass::CFG: return "E-CFG";
    case ErrorClass::PLG: return "E-PLG";
    case ErrorClass::NUM: return "E-NUM";
    case ErrorClass::RES: return "E-RES";
    case ErrorClass::IO: return "E-IO";
  }
  return "E-RES";
}

// Run status of a run stopped by RunAbort{c}. "ABORT_" is not simply followed by the ErrorClass name (2.4b.3).
// E-CFG never travels as RunAbort (2.4b.1); its run status is REJECTED.
constexpr std::string_view status_token(ErrorClass c) noexcept {
  switch (c) {
    case ErrorClass::CFG: return "REJECTED";
    case ErrorClass::PLG: return "ABORT_PLUGIN";
    case ErrorClass::NUM: return "ABORT_NUMERIC";
    case ErrorClass::RES: return "ABORT_RESOURCE";
    case ErrorClass::IO: return "ABORT_IO";
  }
  return "ABORT_RESOURCE";
}

// The CH12 12.8.2 code of a run_status token; NONE for a text that is no run_status token. The one place where the
// tokens of this table meet the codes, so that callers that need the code (the finaliser takes a RunStatus) do not
// keep a second token list.
constexpr records::RunStatus run_status_code(std::string_view token) noexcept {
  using records::RunStatus;
  constexpr std::pair<std::string_view, RunStatus> kTokens[] = {
      {"OK", RunStatus::OK},
      {"REJECTED", RunStatus::REJECTED},
      {"ABORT_PLUGIN", RunStatus::ABORT_PLUGIN},
      {"ABORT_NUMERIC", RunStatus::ABORT_NUMERIC},
      {"ABORT_RESOURCE", RunStatus::ABORT_RESOURCE},
      {"ABORT_IO", RunStatus::ABORT_IO},
      {"ABORT_USER", RunStatus::ABORT_USER}};
  for (const auto& [name, code] : kTokens)
    if (token == name) return code;
  return RunStatus::NONE;
}
static_assert(run_status_code(status_token(ErrorClass::CFG)) == records::RunStatus::REJECTED &&
                  run_status_code(status_token(ErrorClass::PLG)) == records::RunStatus::ABORT_PLUGIN &&
                  run_status_code(status_token(ErrorClass::NUM)) == records::RunStatus::ABORT_NUMERIC &&
                  run_status_code(status_token(ErrorClass::RES)) == records::RunStatus::ABORT_RESOURCE &&
                  run_status_code(status_token(ErrorClass::IO)) == records::RunStatus::ABORT_IO,
              "every status token of the 2.4b.3 table has its CH12 12.8.2 code");

// One row of the 2.4b.3 table: the run status and manifest run.stop of a stopped run.
struct StopRecord {
  std::string_view status;  // run_status token (CH12 12.8.2)
  Time t_us;                // run.stop.t_us; -1 before the first event
  std::string_view code;    // run.stop.code; empty means JSON null (ABORT_USER)
  std::string_view rule;    // run.stop.rule
  StopText message;         // run.stop.message
  Source src = Source::ENGINE;   // source of the events.csv ERROR row (not in the manifest)
};

// The run status code of a stopped run (every row of the table carries a token that run_status_code knows).
constexpr records::RunStatus run_status_of(const StopRecord& s) noexcept { return run_status_code(s.status); }

// Row "std::bad_alloc": engine_now is engine.now(), or -1 when the engine was not built yet.
inline StopRecord stop_of_bad_alloc(Time engine_now) noexcept {
  return {"ABORT_RESOURCE", engine_now, "E-RES", "MEMORY", StopText("MEMORY")};
}

// Row "any other exception".
inline StopRecord stop_of_other_exception(Time engine_now) noexcept {
  return {"ABORT_RESOURCE", engine_now, "E-RES", "INTERNAL", StopText("INTERNAL")};
}

// Row "RunAbort{PLG}, {NUM}, {RES}, {IO}". sim::geo::DomainError and sim::rng::DomainError reach this row through
// RunError{NUM, engine.now(), e.rule} built by run_one or the plugin host (2.4b.3, Algorithm 2.3).
// SPEC-GAP: RunAbort{CFG} is not in the table (E-CFG never travels as an exception, 2.4b.1); it is treated as an
// internal defect, the "any other exception" row.
// The message is "<rule>: <message>" as the table prints it, also when the message is empty: a converted
// sim::geo::DomainError, which carries a rule only, gives "GEO_R_MIN: " (the printed template; the MEMORY and
// INTERNAL rows have their own template, the rule alone).
inline StopRecord stop_of(const RunError& e) noexcept {
  if (e.cls == ErrorClass::CFG) return stop_of_other_exception(e.t_us);
  StopRecord s{status_token(e.cls), e.t_us, code_token(e.cls), e.rule, StopText(), e.src};
  s.message.append(e.rule);
  s.message.append(": ");
  s.message.append(e.message.view());
  return s;
}

// Row "MXCSR mismatch at the end (status OK until then)": t = T_end, message "MXCSR_END: start=0x<hex4>, end=0x<hex4>".
// SPEC-GAP: <hex4> is "the MXCSR value in four hexadecimal digits (e.g. 1F80)"; written here as the low 16 bits of
// the value read by _mm_getcsr(), upper case, zero-padded (the status flags are included, as read).
namespace detail {
template <std::size_t N>
void append_hex4(FixedText<N>& out, std::uint32_t v) noexcept {
  constexpr char kHex[] = "0123456789ABCDEF";
  char h[4];
  for (int i = 3; i >= 0; --i) {
    h[i] = kHex[v & 0xFu];
    v >>= 4;
  }
  out.append(std::string_view(h, 4));
}
}  // namespace detail

inline StopRecord stop_of_mxcsr_end(Time t_end, std::uint32_t mxcsr_start, std::uint32_t mxcsr_end) noexcept {
  StopRecord s{"ABORT_RESOURCE", t_end, "E-RES", "MXCSR_END", StopText()};
  s.message.append("MXCSR_END: start=0x");
  detail::append_hex4(s.message, mxcsr_start);
  s.message.append(", end=0x");
  detail::append_hex4(s.message, mxcsr_end);
  return s;
}

// Row "STOP_USER of the observer": t and step are Engine::stop_point() (CH02 2.4.1); code is JSON null.
inline StopRecord stop_of_user(Time t_us, std::int64_t step_in_instant) noexcept {
  StopRecord s{"ABORT_USER", t_us, std::string_view(), "STOP_USER", StopText()};
  s.message.append("STOP_USER: step=");
  detail::append_integer(s.message, step_in_instant);
  return s;
}

// ---------------------------------------------------------------------------------------------------------------------
// EQ-02-003 program exit code. The first matching line wins.
// SPEC-GAP: CH02 Algorithm 2.4 calls EXIT_CODE([res]) from sim_app but gives no file or signature. The rule is a pure
// function of the facts below, so it is placed next to the run status tokens; sim_app fills the facts.
struct ExitFacts {
  bool process_internal_error = false;           // process-level internal error (2.4b.1)
  bool command_cfg_error = false;                // command-level E-CFG exists (2.4b.6)
  bool gui_script_failed = false;                // --gui-script run whose script failed
  bool gui_mode = false;                         // GUI mode: no arguments, --replay, --gui-script
  bool interrupted_with_unstarted_runs = false;  // CLI run stopped by the user signal with planned runs not started
  bool any_rejected = false;                     // a planned run (earlier runs of a resume included) is REJECTED
  bool any_abort = false;                        // a planned run is ABORT_*
  bool verify_failed = false;                    // the --verify judgement failed
};

constexpr int exit_code(const ExitFacts& f) noexcept {
  if (f.process_internal_error) return 1;
  if (f.command_cfg_error) return 2;
  if (f.gui_script_failed) return 4;
  if (f.gui_mode) return 0;
  if (f.interrupted_with_unstarted_runs) return 5;
  if (f.any_rejected) return 2;
  if (f.any_abort) return 3;
  if (f.verify_failed) return 4;
  return 0;
}

// ---------------------------------------------------------------------------------------------------------------------
// sim_core wrappers of the sim_base time helpers (CH03 3.1.1, CH02 2.4b.4): a result outside [0, 2^62) ends the run
// with E-RES TIME_OVERFLOW at the engine time `now`. sim_base returns the status value kTimeOverflow; every
// engine-side sum or product of Time values goes through these two wrappers.
// The TST-EXE-002 hook inject_time_add (CH14 14.1.2) sits in front of these calls.
[[nodiscard]] inline Time time_add_or_abort(Time a, Time b, Time now) {
  const Time s = time_add(a, b);
  if (s == kTimeOverflow) abort_run(ErrorClass::RES, now, "TIME_OVERFLOW", "time_add({}, {})", a, b);
  return s;
}

[[nodiscard]] inline Time time_mul_or_abort(Time n, Time len, Time now) {
  const Time p = time_mul(n, len);
  if (p == kTimeOverflow) abort_run(ErrorClass::RES, now, "TIME_OVERFLOW", "time_mul({}, {})", n, len);
  return p;
}

}  // namespace sim::core
