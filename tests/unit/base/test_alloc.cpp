// SPDX-License-Identifier: MIT
// Count the global operator new calls of the stream functions. With a dwell of 1 ms, waveform 8 has n_e <= 1354, so
// the stream calls of FA_SAMPLE (CH06 6.7), binomial and choose_sorted, allocate nothing for any N. A dwell of 2 ms
// has up to 3020 bins, and choose_sorted uses the heap for N from 65 to 971.
// This executable replaces the global allocation functions.
#include <pharos/rng.hpp>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/rng/key.hpp"

namespace {
std::atomic<long long> g_allocs{0};
}  // namespace

void* operator new(std::size_t n) {
  g_allocs.fetch_add(1);
  if (void* p = std::malloc(n == 0 ? 1 : n)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

using sim::rng::derive_key;
using sim::rng::Purpose;
using sim::rng::Stream;

namespace {

template <class F>
long long allocations_of(F&& f) {
  const long long before = g_allocs.load();
  std::forward<F>(f)();
  return g_allocs.load() - before;
}

struct Case {
  std::int64_t n, m;
};

}  // namespace

TEST_CASE("choose_sorted allocates nothing for m <= 64 or n - m <= 2048", "[base][rng][alloc]") {
  const Case cases[] = {
      {1355, 0}, {1355, 1}, {1355, 2}, {1355, 64}, {1355, 65}, {1355, 1000}, {1355, 1355}, {19, 19}, {69, 19},
      {113, 40}, {6645, 64}, {6645, 4597}, {65536, 65536}, {std::int64_t{1} << 24, 3}, {std::int64_t{1} << 24, 64},
  };
  std::vector<std::int64_t> out(std::size_t{1} << 16);  // allocated before counting
  Stream s(derive_key(1, 0, Purpose::Test, 400, 0));
  for (const Case& c : cases) {
    INFO("n = " << c.n << ", m = " << c.m);
    const long long a = allocations_of([&] { s.choose_sorted(c.n, c.m, out.data()); });
    CHECK(a == 0);
  }
}

TEST_CASE("choose_sorted allocates on the heap tail stores only (counter control)", "[base][rng][alloc]") {
  const Case cases[] = {{6645, 100}, {100000, 5000}};
  std::vector<std::int64_t> out(5000);
  Stream s(derive_key(1, 0, Purpose::Test, 400, 1));
  for (const Case& c : cases) {
    INFO("n = " << c.n << ", m = " << c.m);
    const long long a = allocations_of([&] { s.choose_sorted(c.n, c.m, out.data()); });
    CHECK(a > 0);
  }
}

TEST_CASE("the other distribution transforms allocate nothing", "[base][rng][alloc]") {
  Stream s(derive_key(1, 0, Purpose::Test, 400, 2));
  const double w[] = {0.2, 0.3, 0.5};
  const long long a = allocations_of([&] {
    for (int i = 0; i < 100; ++i) {
      (void)s.binomial(1355, 1e-3);
      (void)s.uniform_int(-3, 5);
      (void)s.categorical(w, 3);
      (void)s.uniform(-1.0, 1.0);
      (void)s.normal();
      (void)s.complex_normal();
      (void)s.exponential();
      (void)s.gamma(0.5);
      (void)s.gamma(2.0);
      (void)s.phase();
      (void)s.bernoulli(0.5);
    }
  });
  CHECK(a == 0);
  CHECK(s.draws() > 135500);
}
