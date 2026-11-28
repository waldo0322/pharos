// SPDX-License-Identifier: MIT
// INF-RNG-v1 stream member functions (CH03 3.5.1 - 3.5.3). The order of operations and the
// parenthesisation follow the CH03 3.5.3 pseudocode exactly; one draw per statement (REQ-EXE-016).
#include <pharos/rng.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <vector>

#include "core/constants.hpp"
#include "core/rng/key.hpp"

namespace sim::rng {
namespace {

constexpr const char* kDomainRule = "RNG_DOMAIN";
constexpr std::int64_t kMaxTrials = std::int64_t{1} << 24;  // binomial n and choose_sorted n (CH03 3.5.3)

[[noreturn]] void domain_error() { throw DomainError(kDomainRule); }

// choose_sorted (CH03 3.5.3) never builds the whole array a = [0, n) of the pseudocode: a[0, m) is kept in
// the caller's out, and of the tail a[m, n) only as much as the swaps need. Results and draws are those of
// the pseudocode. The tail store is chosen by cost:
//   m <= kPairTailMax                         touched tail positions as (position, value) pairs on the stack
//   n - m <= kStackTailMax                    the whole tail on the stack
//   n - m <= max(kHeapTailMax, 16 m)          the whole tail on the heap (8 bytes per entry)
//   otherwise                                 an ordered map of the touched positions (at most m entries)
// So a call with m <= 64 or n - m <= 2048 allocates nothing: every false-alarm call on the look path
// (n_e <= 1355 for waveform 8, CH06 6.7) keeps the CH02 REQ-ARC-005 allocation rule for any N.
constexpr std::int64_t kPairTailMax = 64;
constexpr std::int64_t kStackTailMax = 2048;  // 16 KiB
constexpr std::int64_t kHeapTailMax = 65536;
constexpr std::int64_t kHeapTailPerChosen = 16;

// Tail positions touched by at most kPairTailMax swaps (each swap touches one tail position).
class PairTail {
 public:
  // Returns a[pos] and stores v there.
  std::int64_t exchange(std::int64_t pos, std::int64_t v) noexcept {
    for (std::size_t k = 0; k < size_; ++k) {
      if (pos_[k] == pos) {
        const std::int64_t old = val_[k];
        val_[k] = v;
        return old;
      }
    }
    pos_[size_] = pos;
    val_[size_] = v;
    ++size_;
    return pos;
  }

 private:
  std::array<std::int64_t, kPairTailMax> pos_{};
  std::array<std::int64_t, kPairTailMax> val_{};
  std::size_t size_ = 0;
};

// The whole tail in caller storage of n - m cells; cell k holds a[m + k].
class DenseTail {
 public:
  DenseTail(std::int64_t* cells, std::int64_t m, std::int64_t n) noexcept : cells_(cells), m_(m) {
    for (std::int64_t p = m; p < n; ++p) cells_[p - m] = p;
  }
  std::int64_t exchange(std::int64_t pos, std::int64_t v) noexcept {
    std::int64_t& c = cells_[pos - m_];
    const std::int64_t old = c;
    c = v;
    return old;
  }

 private:
  std::int64_t* cells_;
  std::int64_t m_;
};

// Tail positions touched by the swaps, for a tail far longer than m.
class MapTail {
 public:
  std::int64_t exchange(std::int64_t pos, std::int64_t v) {
    const auto it = moved_.try_emplace(pos, pos).first;
    const std::int64_t old = it->second;
    it->second = v;
    return old;
  }

 private:
  std::map<std::int64_t, std::int64_t> moved_;  // position -> value where touched
};

// The swap loop of the pseudocode with a[0, m) in head and a[m, n) in tail.
template <class Tail>
void choose_swaps(Stream& s, std::int64_t n, std::int64_t m, std::int64_t* head, Tail& tail) {
  for (std::int64_t i = 0; i < m; ++i) {
    const std::int64_t j = s.uniform_int(i, n - 1);
    if (j < m) {
      std::swap(head[i], head[j]);
    } else {
      head[i] = tail.exchange(j, head[i]);
    }
  }
}

}  // namespace

Stream::Stream(std::uint64_t key, DrawSlot* slot) : s_(key), slot_(slot), n_(0) {
  if (slot_ != nullptr) ++slot_->streams;
}

// SPEC-GAP: the spec makes the stream move-only but does not say what a moved-from stream does.
// Here it keeps its state and counter but drops the ledger cell, so draws from a moved-from stream
// (a defect anyway) are never booked twice.
Stream::Stream(Stream&& other) noexcept : s_(other.s_), slot_(other.slot_), n_(other.n_) {
  other.slot_ = nullptr;
}

Stream& Stream::operator=(Stream&& other) noexcept {
  if (this != &other) {
    s_ = other.s_;
    slot_ = other.slot_;
    n_ = other.n_;
    other.slot_ = nullptr;
  }
  return *this;
}

std::uint64_t Stream::next() {
  s_ += kGamma;
  ++n_;
  if (slot_ != nullptr) ++slot_->draws;
  return mix64(s_);
}

double Stream::uniform01() {
  const std::uint64_t x = next();
  return static_cast<double>(x >> 11) * 0x1.0p-53;
}

// Domain (CH03 3.5.3): a, b finite, a <= b and fl(b - a) finite (a = -DBL_MAX, b = DBL_MAX is outside).
double Stream::uniform(double a, double b) {
  if (!(std::isfinite(a) && std::isfinite(b) && a <= b && std::isfinite(b - a))) domain_error();
  const double u = uniform01();
  return a + (b - a) * u;
}

std::int64_t Stream::uniform_int(std::int64_t lo, std::int64_t hi) {
  if (lo > hi) domain_error();
  const std::uint64_t r = static_cast<std::uint64_t>(hi) - static_cast<std::uint64_t>(lo) + 1u;
  if (r == 0) {  // full 64-bit range
    const std::uint64_t x = next();
    return static_cast<std::int64_t>(x);
  }
  const std::uint64_t theta = (std::uint64_t{0} - r) % r;  // EQ-03-018
  for (;;) {
    const std::uint64_t x = next();
    if (x >= theta) return static_cast<std::int64_t>(static_cast<std::uint64_t>(lo) + x % r);
  }
}

double Stream::normal() {
  const double u1 = 1.0 - uniform01();
  const double u2 = uniform01();
  return std::sqrt(-2.0 * std::log(u1)) * std::cos(constants::TWO_PI * u2);  // sin part discarded
}

std::pair<double, double> Stream::complex_normal() {
  const double a = normal();
  const double b = normal();
  return {a * constants::INV_SQRT2, b * constants::INV_SQRT2};
}

double Stream::exponential() {
  const double u = uniform01();
  return -std::log(1.0 - u);
}

double Stream::gamma(double alpha) {
  if (!(alpha > 0.0 && std::isfinite(alpha))) domain_error();
  if (alpha < 1.0) {
    const double g = gamma(alpha + 1.0);
    const double u = 1.0 - uniform01();
    return g * std::pow(u, 1.0 / alpha);
  }
  const double d = alpha - 1.0 / 3.0;
  const double c = 1.0 / std::sqrt(9.0 * d);
  for (;;) {
    double x = 0.0;
    double v = 0.0;
    for (;;) {
      x = normal();
      v = 1.0 + c * x;
      if (v > 0.0) break;
    }
    v = v * v * v;
    const double u = 1.0 - uniform01();
    if (u < 1.0 - 0.0331 * x * x * x * x) return d * v;
    if (std::log(u) < 0.5 * x * x + d * (1.0 - v + std::log(v))) return d * v;
  }
}

bool Stream::bernoulli(double p) {
  if (!(p >= 0.0 && p <= 1.0)) domain_error();
  return uniform01() < p;
}

double Stream::phase() {
  const double u = uniform01();
  return constants::TWO_PI * u;
}

std::int64_t Stream::binomial(std::int64_t n, double p) {
  if (n < 0 || n > kMaxTrials || !(p >= 0.0 && p <= 1.0)) domain_error();
  std::int64_t count = 0;
  for (std::int64_t i = 0; i < n; ++i) {
    if (uniform01() < p) ++count;
  }
  return count;
}

void Stream::choose_sorted(std::int64_t n, std::int64_t m, std::int64_t* out) {
  if (m < 0 || m > n || n > kMaxTrials || (m > 0 && out == nullptr)) domain_error();
  if (m == 0) return;  // no draw, no memory (CH06 6.7: N = 0 gives the empty list)
  for (std::int64_t k = 0; k < m; ++k) out[k] = k;
  const std::int64_t tail_len = n - m;
  if (m <= kPairTailMax) {
    PairTail tail;
    choose_swaps(*this, n, m, out, tail);
  } else if (tail_len <= kStackTailMax) {
    std::array<std::int64_t, kStackTailMax> cells;
    DenseTail tail(cells.data(), m, n);
    choose_swaps(*this, n, m, out, tail);
  } else if (tail_len <= kHeapTailMax || tail_len <= kHeapTailPerChosen * m) {
    std::vector<std::int64_t> cells(static_cast<std::size_t>(tail_len));
    DenseTail tail(cells.data(), m, n);
    choose_swaps(*this, n, m, out, tail);
  } else {
    MapTail tail;
    choose_swaps(*this, n, m, out, tail);
  }
  std::sort(out, out + m);  // values are distinct, so the order is total
}

std::int64_t Stream::categorical(const double* w, std::int64_t count) {
  if (count < 1 || w == nullptr) domain_error();
  double total = 0.0;
  for (std::int64_t i = 0; i < count; ++i) {
    if (!(std::isfinite(w[i]) && w[i] >= 0.0)) domain_error();
    total = total + w[i];
  }
  if (!(total > 0x1p-1022 && std::isfinite(total))) domain_error();
  const double u = uniform01() * total;
  double acc = 0.0;
  for (std::int64_t i = 0; i < count; ++i) {
    acc = acc + w[i];
    if (u < acc) return i;
  }
  return count - 1;  // not reached inside the domain (CH03 3.5.3)
}

std::uint64_t Stream::draws() const { return n_; }

}  // namespace sim::rng
