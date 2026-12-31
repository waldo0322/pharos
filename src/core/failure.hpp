// SPDX-License-Identifier: MIT
// src/core/failure.hpp (sim_core). The failure channel between the libraries below the engine and a run: how a
// failure in sim_base, sim_serial or a record encoder becomes the RunAbort of CH02 2.4b.3.
//
// CH02 2.4b.4: sim_base reports failures as status values, which sim_core wrappers convert; sim::geo (CH04 4.4.6) and
// sim::rng throw their own DomainError. The catch sites convert it: run_one and the plug-in host (CH02 Algorithm 2.3),
// the scenario stage of an input check (app/scenario_check.hpp) and the background check of the GUI
// (gui/editor/validate_loop.cpp). Every conversion is in this header and in errors.hpp:
//
//   library                        reports a failure as                    converted by
//   time (core/time.hpp)           the status value kTimeOverflow          time_add_or_abort, time_mul_or_abort
//                                                                           (errors.hpp) at the call site
//   num, linalg (core/num, linalg) sim::num::Status in the result          require_ok, value_or_abort at the call site
//   any real value                 check_finite: index of the first        require_finite at the call site
//                                  non-finite element
//   geo (public API)               sim::geo::DomainError{rule}             run_error_of_current_exception at the catch
//   rng (public API)               sim::rng::DomainError{rule}             sites above
//   record encoders (sim_core)     records::EncodeError{where, index}      (same catch sites)
//   serial (sim_serial)            result structs (ok flag, error, path)   the sim_log caller: abort_run(IO or NUM)
//
// A status value is used where the signature is ours; an exception type only where the function is part of the public
// plug-in API (a status result would change that API) or where the failing code does not know the engine time.
#pragma once

#include <cstdint>
#include <exception>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include <pharos/rng.hpp>     // sim::rng::DomainError
#include <pharos/types.hpp>

#include "core/errors.hpp"
#include "core/geo/errors.hpp"               // sim::geo::DomainError
#include "core/num/finite.hpp"               // sim::num::check_finite
#include "core/num/status.hpp"               // sim::num::Status, rule_token
#include "core/records/record_writer.hpp"    // records::EncodeError

namespace sim::core {

// Error class of an INF-NUM-v1 status: E-RES for a time overflow (CH03 3.1.1), E-NUM for every other failure.
constexpr ErrorClass class_of(num::Status s) noexcept {
  return s == num::Status::TimeOverflow ? ErrorClass::RES : ErrorClass::NUM;
}

// Ends the run when a sim_base numeric function did not return Ok. `where` names the call site with a fixed text
// (for example "imm.update.cholesky"); it is the whole message. The rule is num::rule_token(s).
inline void require_ok(num::Status s, std::string_view where, Time now, Source src = Source::ENGINE) {
  if (s != num::Status::Ok) abort_run_from(src, class_of(s), now, num::rule_token(s), "{}", where);
}

// The value of a scalar result, or the end of the run. Never read Scalar::value without one of these two checks: it
// is 0.0 on failure.
[[nodiscard]] inline double value_or_abort(const num::Scalar& r, std::string_view where, Time now,
                                           Source src = Source::ENGINE) {
  require_ok(r.status, where, now, src);
  return r.value;
}

// CH02 2.4b.4: E-NUM NONFINITE when a value is NaN or +-Inf; the message is "<where> <index>" with the 0-based
// index of the first such element (the same text as for a record encoder failure).
inline void require_finite(std::span<const double> values, std::string_view where, Time t,
                           Source src = Source::ENGINE) {
  const std::int64_t i = num::check_finite(values);
  if (i >= 0) abort_run_from(src, ErrorClass::NUM, t, "NONFINITE", "{} {}", where, i);
}

// The condition that a rule of geo::DomainError (core/geo/errors.hpp) stands for. geo::DomainError and rng::DomainError
// carry a rule only; the message of the RunError made from one is a fixed sentence.
constexpr std::string_view domain_condition(std::string_view rule) noexcept {
  if (rule == geo::kRuleRMin) return "range must be at least 1 m and cannot be NaN";
  if (rule == geo::kRuleZenith) return "horizontal distance must be at least one millionth of the range";
  if (rule == geo::kRuleUvEdge) return "1 - u^2 - v^2 must be at least 1e-12 and cannot be NaN";
  if (rule == geo::kRuleEcefCore)
    return "position must be more than about 43 km from the Earth's center and cannot be NaN";
  if (rule == geo::kRuleLlaHeight) return "height must be from -100000 m to 100000000 m and cannot be NaN";
  if (rule == geo::kRuleBasisPole)
    return "sine of the angle between local vertical and Earth's axis must be at least 0.001 and cannot be NaN";
  if (rule == geo::kRuleHorizonH) return "height must be at least 0 m and cannot be NaN";
  return {};
}

// The RunError of the exception that is being handled, for the exception types with a fixed meaning inside a run.
// Call it inside a catch block only. `now` is the engine time of the failure (Engine::now(); T_end in the run-end
// stage). Returns nullopt for std::bad_alloc and for every type not listed here: the caller owns those rows (run_one:
// the MEMORY and INTERNAL rows of the 2.4b.3 table; the plug-in host: RunAbort{PLG}).
[[nodiscard]] inline std::optional<RunError> run_error_of_current_exception(Time now) noexcept {
  try {
    throw;
  } catch (const RunAbort& e) {
    return e.error();
  } catch (const geo::DomainError& e) {
    return RunError{ErrorClass::NUM, now, e.rule, MessageText(domain_condition(e.rule))};
  } catch (const rng::DomainError& e) {
    return RunError{ErrorClass::NUM, now, e.rule,
                    MessageText("arguments of a random draw must be inside its domain and cannot be NaN")};
  } catch (const records::EncodeError& e) {
    return RunError{ErrorClass::NUM, now, e.rule, format_message("{} {}", e.where, e.index)};
  } catch (...) {
    return std::nullopt;
  }
}

// The run status and run.stop of the exception that is being handled: the catch table of CH02 Algorithm 2.3 in one
// place. Call it inside a catch block only. engine_now is Engine::now(), -1 when the engine was not built, T_end in
// the run-end stage.
// CH02 2.4b.3: run.stop.t_us is engine.now(), -1 until the engine takes its first instant whatever the error carries.
// The time inside the RunError is not used, because not every thrower has a clock: the record bus stamps its own
// errors (CSV_TOKEN, NONFINITE, INTERNAL of a row) with the latest row time it saw.
[[nodiscard]] inline StopRecord stop_of_current_exception(Time engine_now) noexcept {
  if (std::optional<RunError> e = run_error_of_current_exception(engine_now)) {
    e->t_us = engine_now < 0 ? Time{-1} : engine_now;
    return stop_of(*e);
  }
  try {
    throw;
  } catch (const std::bad_alloc&) {
    return stop_of_bad_alloc(engine_now);
  } catch (...) {
    return stop_of_other_exception(engine_now);
  }
}

// Text of an input-check finding for a failure: lead, error class and message. A failure that carries only a rule ends
// with the rule.
inline std::string stop_finding_text(std::string_view lead, const StopRecord& stop) {
  std::string text = std::string(lead) + " " + std::string(stop.code) + " " + std::string(stop.message.view());
  if (text.ends_with(": ")) text.resize(text.size() - 2);
  return text;
}

}  // namespace sim::core
