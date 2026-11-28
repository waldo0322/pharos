// SPDX-License-Identifier: MIT
// src/core/num/status.hpp (sim_base, internal). Failure values of the INF-NUM-v1 methods (CH03 3.10).
// sim_base functions report failure as a status value; sim_core and higher callers turn a failure
// into RunAbort{NUM} (E-NUM, run state ABORT_NUMERIC) at the current microsecond (CH02 2.4b.4,
// ADR-0205). Warnings (W-NUMBOUND) are returned as flags for the caller to record (CH02 2.4b.2).
#pragma once

#include <cstdint>

namespace sim::num {

enum class Status : std::uint8_t {
  Ok = 0,
  NotPositiveDefinite,  // Cholesky pivot s <= 0 or NaN (EQ-03-027, REQ-EXE-034)
  ZeroPivot,            // LU pivot exactly 0.0 (3.10.3 lu_solve)
  NoBracket,            // N4: no upper bracket after 1000 steps (EQ-03-034)
  NoConvergence,        // N4: num.eta.max_iter reached (EQ-03-034)
  TooManyTerms,         // N5: num.series.max_terms exceeded (3.10.5)
  OutOfDomain,          // argument outside the documented domain of the method
  TimeOverflow,         // N9: integer time argument outside [0, 2^62) (EQ-03-002)
};

// Record token for RunError.rule (format of CH00 0.6.1a): the INF-NUM-v1 tokens of CH02 2.4b.3.
constexpr const char* rule_token(Status s) noexcept {
  switch (s) {
    case Status::Ok: return "OK";
    case Status::NotPositiveDefinite: return "NUM_CHOL_PIVOT";
    case Status::ZeroPivot: return "NUM_LU_PIVOT";
    case Status::NoBracket: return "NUM_ETA_BRACKET";
    case Status::NoConvergence: return "NUM_ETA_ITER";
    case Status::TooManyTerms: return "NUM_SERIES_TERMS";
    case Status::OutOfDomain: return "NUM_DOMAIN";
    case Status::TimeOverflow: return "TIME_OVERFLOW";
  }
  return "INTERNAL";
}

// A scalar result with its status. value is 0.0 when status is not Ok.
struct Scalar {
  Status status;
  double value;
  [[nodiscard]] constexpr bool ok() const noexcept { return status == Status::Ok; }
};

}  // namespace sim::num
