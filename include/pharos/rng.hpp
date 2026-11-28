// SPDX-License-Identifier: MIT
// include/pharos/rng.hpp (sim_api, public). INF-RNG-v1 stream class of CH03 3.5.1.
// Member functions are defined in src/core/rng/ (sim_base). Key derivation (Purpose, mix64,
// derive_key) is not part of this header (CH02 2.4a, ADR-0203).
#pragma once

#include <cstdint>
#include <exception>
#include <utility>

namespace sim::rng {

// CH03 3.5.3: a distribution function called outside its domain (NaN included) is E-NUM. sim_base cannot throw
// sim_core's RunAbort (CH02 2.4b.4), so the stream throws this type before drawing anything, like
// sim::geo::DomainError (CH04 4.4.6). The two catch sites, run_one and the plug-in host, turn it into RunAbort{NUM}
// with rule = this->rule at the current microsecond (CH02 Algorithm 2.3) through
// core::run_error_of_current_exception (src/core/failure.hpp).
class DomainError final : public std::exception {
 public:
  explicit DomainError(const char* rule_token) noexcept : rule(rule_token) {}
  const char* what() const noexcept override { return rule; }
  const char* rule;  // record token, always "RNG_DOMAIN"
};

struct DrawSlot {  // one purpose cell of the run ledger
  std::uint64_t streams;
  std::uint64_t draws;
};

class Stream {  // move-only; one owner; never shared between threads
 public:
  explicit Stream(std::uint64_t key, DrawSlot* slot = nullptr);  // ++slot->streams here (CH02 2.7.4)
  Stream(Stream&&) noexcept;
  Stream& operator=(Stream&&) noexcept;
  Stream(const Stream&) = delete;
  Stream& operator=(const Stream&) = delete;
  ~Stream() = default;  // adds nothing to the ledger (CH02 2.7.4)

  std::uint64_t next();  // EQ-03-013; ++slot->draws per call
  double uniform01();    // EQ-03-014
  double uniform(double a, double b);
  std::int64_t uniform_int(std::int64_t lo, std::int64_t hi);
  double normal();                              // EQ-03-015
  std::pair<double, double> complex_normal();   // EQ-03-045; experimental (CH03 3.5.3)
  double exponential();                         // EQ-03-016
  double gamma(double shape);                   // EQ-03-017
  bool bernoulli(double p);
  double phase();                                                          // experimental (CH03 3.5.3)
  std::int64_t binomial(std::int64_t n, double p);                         // experimental (CH03 3.5.3)
  void choose_sorted(std::int64_t n, std::int64_t m, std::int64_t* out);   // experimental (CH03 3.5.3)
  std::int64_t categorical(const double* w, std::int64_t count);
  std::uint64_t draws() const;  // number of next() calls so far

 private:
  std::uint64_t s_;  // state s_n (EQ-03-013)
  DrawSlot* slot_;   // ledger cell of the purpose, may be nullptr (CH02 2.7.4)
  std::uint64_t n_;  // next() calls so far
};

}  // namespace sim::rng

namespace sim::plugin {
using RngStream = sim::rng::Stream;
}
