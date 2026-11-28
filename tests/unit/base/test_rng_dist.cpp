// SPDX-License-Identifier: MIT
// INF-RNG-v1 distribution transforms: TV-EXE-003 (CH03 3.5.6), the domain table and the [D] facts of
// CH03 3.5.3, and the draw ledger of CH02 2.7.4.
#include <pharos/rng.hpp>

#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/rng/key.hpp"
#include "rng_test_util.hpp"

using base_test::bit_equal;
using base_test::rel_close;
using sim::rng::derive_key;
using sim::rng::DomainError;
using sim::rng::Purpose;
using sim::rng::Stream;

namespace {

Stream tv3(std::uint64_t j) { return Stream(derive_key(1, 0, Purpose::Test, 0, j)); }

constexpr double kRel = 1e-14;  // TV-EXE-003 tolerance for results of log, cos and pow

// Checks one real result of TV-EXE-003; counts the values that are not bit exact.
void check_real(double got, double want, int& not_bit_exact) {
  INFO("got " << got << ", want " << want);
  CHECK(rel_close(got, want, kRel));
  if (!bit_equal(got, want)) ++not_bit_exact;
}

}  // namespace

TEST_CASE("TV-EXE-003 distribution transforms", "[base][rng][TV-EXE-003]") {
  int not_bit_exact = 0;
  SECTION("j = 0 uniform01 x4, bit exact") {
    Stream s = tv3(0);
    const double want[] = {0x1.eef9586985c2ap-1, 0x1.0f323654feff2p-2, 0x1.34eb2a8fd975cp-2, 0x1.2d353317a43d4p-2};
    for (double w : want) CHECK(bit_equal(s.uniform01(), w));
    CHECK(s.draws() == 4);
  }
  SECTION("j = 1 uniform_int(-3, 5) x8") {
    Stream s = tv3(1);
    const std::int64_t want[] = {-1, 1, -1, 2, 1, -1, 0, 3};
    for (std::int64_t w : want) CHECK(s.uniform_int(-3, 5) == w);
    CHECK(s.draws() == 8);
  }
  SECTION("j = 2 uniform_int(-2^62, 2^62) x4, R = 2^63 + 1") {
    Stream s = tv3(2);
    const std::int64_t lo = -(std::int64_t{1} << 62);
    const std::int64_t hi = std::int64_t{1} << 62;
    const std::int64_t want[] = {-2867313689327141495, 928631787721997978, 1896624326081321834,
                                 4457891363660836436};
    for (std::int64_t w : want) CHECK(s.uniform_int(lo, hi) == w);
    CHECK(s.draws() == 7);
  }
  SECTION("j = 3 normal x4") {
    Stream s = tv3(3);
    const double want[] = {-0.16987785770917643, -0.21238065814912002, -0.381492411839194, 0.7434291404804055};
    for (double w : want) check_real(s.normal(), w, not_bit_exact);
    CHECK(s.draws() == 8);
  }
  SECTION("j = 4 exponential x4") {
    Stream s = tv3(4);
    const double want[] = {2.296834005257129, 0.3627125616488577, 1.1403598180235506, 0.9095079006096055};
    for (double w : want) check_real(s.exponential(), w, not_bit_exact);
    CHECK(s.draws() == 4);
  }
  SECTION("j = 5 gamma(2) x4") {
    Stream s = tv3(5);
    const double want[] = {0.793829747127837, 1.0253508193545575, 2.8328459976008875, 0.48460810769229035};
    for (double w : want) check_real(s.gamma(2.0), w, not_bit_exact);
    CHECK(s.draws() == 12);
  }
  SECTION("j = 6 gamma(0.5) x4") {
    Stream s = tv3(6);
    const double want[] = {0.3335675265979414, 0.132572743552526, 0.026694227567532824, 0.006016787950760535};
    for (double w : want) check_real(s.gamma(0.5), w, not_bit_exact);
    CHECK(s.draws() == 22);
  }
  SECTION("j = 7 bernoulli(0.3) x16") {
    Stream s = tv3(7);
    const int want[] = {0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0};
    for (int w : want) CHECK(static_cast<int>(s.bernoulli(0.3)) == w);
    CHECK(s.draws() == 16);
  }
  SECTION("j = 8 phase x2") {
    Stream s = tv3(8);
    const double want[] = {5.7851351957472055, 2.994830531420558};
    // phase uses no approximate function (one correctly rounded product), so it is checked bit exact.
    for (double w : want) CHECK(bit_equal(s.phase(), w));
    CHECK(s.draws() == 2);
  }
  SECTION("j = 9 binomial(445, 0.01) x4") {
    Stream s = tv3(9);
    const std::int64_t want[] = {3, 6, 8, 4};
    for (std::int64_t w : want) CHECK(s.binomial(445, 0.01) == w);
    CHECK(s.draws() == 1780);
  }
  SECTION("j = 10 choose_sorted(69, 3)") {
    Stream s = tv3(10);
    std::int64_t out[3] = {};
    s.choose_sorted(69, 3, out);
    CHECK(out[0] == 19);
    CHECK(out[1] == 36);
    CHECK(out[2] == 60);
    CHECK(s.draws() == 3);
  }
  SECTION("j = 11 complex_normal") {
    Stream s = tv3(11);
    const std::pair<double, double> z = s.complex_normal();
    check_real(z.first, -1.097147413538035, not_bit_exact);
    check_real(z.second, 1.2818877704454472, not_bit_exact);
    CHECK(s.draws() == 4);
  }
  SECTION("j = 12 categorical([0.5, 0.25, 0.25]) x8") {
    Stream s = tv3(12);
    const double w[] = {0.5, 0.25, 0.25};
    const std::int64_t want[] = {1, 0, 2, 0, 0, 1, 1, 0};
    for (std::int64_t x : want) CHECK(s.categorical(w, 3) == x);
    CHECK(s.draws() == 8);
  }
  if (not_bit_exact > 0) WARN(not_bit_exact << " real result(s) inside 1e-14 but not bit exact");
}

TEST_CASE("CH03 3.5.6 record: moments of normal and gamma(2), 200 000 samples", "[base][rng][record]") {
  // Values printed by tv_rng.py (sequential sums, variance with n - 1); the spec rounds them to
  // 0.000505, 0.99839, 2.00282, 2.00123 and gives gamma(2) 3.054 next() calls per sample.
  constexpr int n = 200000;
  {
    Stream s(derive_key(1, 0, Purpose::Test, 2, 0));
    std::vector<double> z(n);
    for (double& v : z) v = s.normal();
    double sum = 0.0;
    for (double v : z) sum += v;
    const double m = sum / n;
    double ss = 0.0;
    for (double v : z) ss += (v - m) * (v - m);
    CHECK(rel_close(m, 0.0005054279864209756, 1e-9));
    CHECK(rel_close(ss / (n - 1), 0.9983893885034927, 1e-12));
  }
  {
    Stream s(derive_key(1, 0, Purpose::Test, 1, 0));
    std::vector<double> g(n);
    for (double& v : g) v = s.gamma(2.0);
    double sum = 0.0;
    for (double v : g) sum += v;
    const double m = sum / n;
    double ss = 0.0;
    for (double v : g) ss += (v - m) * (v - m);
    CHECK(rel_close(m, 2.002823612254817, 1e-12));
    CHECK(rel_close(ss / (n - 1), 2.0012281386892767, 1e-12));
    CHECK(s.draws() == 610884);  // 3.05442 per sample
  }
}

TEST_CASE("CH03 3.5.3 [D]: end values at u = 1 - 2^-53 and u = 0", "[base][rng]") {
  const std::uint64_t k_max = base_test::key_with_first_output(~std::uint64_t{0});
  const std::uint64_t k_zero = base_test::key_with_first_output(0);
  {
    Stream s(k_max);
    CHECK(s.uniform01() == 1.0 - 0x1p-53);
  }
  {
    Stream s(k_max);
    CHECK(s.uniform(1.0, 2.0) == 2.0);  // uniform(a, b) can return b
  }
  // categorical returns inside its loop: a last category of weight zero is never chosen, even at
  // u = 1 - 2^-53 and for the smallest W of the domain (the fall-through line would return it).
  {
    Stream s(k_max);
    const double w[] = {1.0, 0.0};
    CHECK(s.categorical(w, 2) == 0);
  }
  {
    Stream s(k_max);
    const double w[] = {1.0, 0.0, 0.0};
    CHECK(s.categorical(w, 3) == 0);
  }
  {
    Stream s(k_max);
    const double w[] = {std::nextafter(0x1p-1022, 1.0), 0.0};  // smallest W inside the domain
    CHECK(s.categorical(w, 2) == 0);
  }
  {
    Stream s(k_zero);
    const double w[] = {0.0, 1.0};  // u = 0 is not below acc = 0 of the first category
    CHECK(s.categorical(w, 2) == 1);
  }
  {
    Stream s(k_zero);
    CHECK(s.uniform01() == 0.0);
  }
  {
    Stream s(k_zero);
    CHECK(s.exponential() == 0.0);
  }
  {
    Stream s(k_max);
    const double e = s.exponential();  // -ln(2^-53)
    CHECK(std::isfinite(e));
    CHECK(e > 36.7);
  }
}

TEST_CASE("CH03 3.5.3 domain table: violations throw before drawing", "[base][rng]") {
  Stream s(derive_key(1, 0, Purpose::Test, 7, 7));
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  CHECK_THROWS_AS(s.uniform(2.0, 1.0), DomainError);
  CHECK_THROWS_AS(s.uniform(nan, 1.0), DomainError);
  CHECK_THROWS_AS(s.uniform(0.0, inf), DomainError);
  const double dbl_max = std::numeric_limits<double>::max();
  CHECK_THROWS_AS(s.uniform(-dbl_max, dbl_max), DomainError);  // fl(b - a) = +inf (CH03 3.5.3 domain)
  CHECK_THROWS_AS(s.uniform(-dbl_max, 0x1p1023), DomainError);
  CHECK_THROWS_AS(s.uniform_int(5, 4), DomainError);
  CHECK_THROWS_AS(s.gamma(0.0), DomainError);
  CHECK_THROWS_AS(s.gamma(-1.0), DomainError);
  CHECK_THROWS_AS(s.gamma(nan), DomainError);
  CHECK_THROWS_AS(s.gamma(inf), DomainError);
  CHECK_THROWS_AS(s.bernoulli(-0.1), DomainError);
  CHECK_THROWS_AS(s.bernoulli(1.5), DomainError);
  CHECK_THROWS_AS(s.bernoulli(nan), DomainError);
  CHECK_THROWS_AS(s.binomial(-1, 0.5), DomainError);
  CHECK_THROWS_AS(s.binomial((std::int64_t{1} << 24) + 1, 0.5), DomainError);
  CHECK_THROWS_AS(s.binomial(10, nan), DomainError);
  std::int64_t out[4] = {};
  CHECK_THROWS_AS(s.choose_sorted(3, 4, out), DomainError);
  CHECK_THROWS_AS(s.choose_sorted(5, -1, out), DomainError);
  CHECK_THROWS_AS(s.choose_sorted((std::int64_t{1} << 24) + 1, 1, out), DomainError);
  CHECK_THROWS_AS(s.choose_sorted(5, 2, nullptr), DomainError);
  const double w_ok[] = {1.0, 2.0};
  CHECK_THROWS_AS(s.categorical(w_ok, 0), DomainError);
  const double w_neg[] = {1.0, -0.5};
  CHECK_THROWS_AS(s.categorical(w_neg, 2), DomainError);
  const double w_nan[] = {1.0, nan};
  CHECK_THROWS_AS(s.categorical(w_nan, 2), DomainError);
  const double w_inf[] = {inf};
  CHECK_THROWS_AS(s.categorical(w_inf, 1), DomainError);
  const double w_big[] = {std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
  CHECK_THROWS_AS(s.categorical(w_big, 2), DomainError);  // W overflows to +inf
  const double w_zero[] = {0.0, 0.0};
  CHECK_THROWS_AS(s.categorical(w_zero, 2), DomainError);
  const double w_min[] = {0x1p-1022};  // W = 2^-1022 is excluded
  CHECK_THROWS_AS(s.categorical(w_min, 1), DomainError);
  const double w_sub[] = {1e-310};
  CHECK_THROWS_AS(s.categorical(w_sub, 1), DomainError);
  CHECK(s.draws() == 0);
  try {
    s.gamma(-1.0);
  } catch (const DomainError& e) {
    CHECK(std::string_view(e.rule) == "RNG_DOMAIN");
    CHECK(std::string_view(e.what()) == "RNG_DOMAIN");
  }
  // Edges that are inside the domain.
  CHECK(s.uniform(1.0, 1.0) == 1.0);
  CHECK(std::isfinite(s.uniform(-dbl_max, 0.0)));  // fl(b - a) = DBL_MAX is finite
  CHECK(std::isfinite(s.uniform(0.0, dbl_max)));
  CHECK(s.uniform_int(4, 4) == 4);
  CHECK(s.bernoulli(0.0) == false);
  CHECK(s.bernoulli(1.0) == true);
  CHECK(s.binomial(0, 0.5) == 0);
  s.choose_sorted(0, 0, nullptr);
  std::int64_t all[5] = {};
  s.choose_sorted(5, 5, all);
  CHECK((all[0] == 0 && all[1] == 1 && all[2] == 2 && all[3] == 3 && all[4] == 4));
}

TEST_CASE("uniform_int over the full 64-bit range returns next() as int64", "[base][rng]") {
  const std::uint64_t k = derive_key(3, 0, Purpose::Test, 8, 0);
  Stream a(k);
  Stream b(k);
  const std::int64_t lo = std::numeric_limits<std::int64_t>::min();
  const std::int64_t hi = std::numeric_limits<std::int64_t>::max();
  for (int i = 0; i < 8; ++i) {
    const std::uint64_t x = b.next();
    CHECK(a.uniform_int(lo, hi) == static_cast<std::int64_t>(x));
  }
  CHECK(a.draws() == 8);
}

TEST_CASE("draw ledger: streams counted at construction, draws per next() (CH02 2.7.4)", "[base][rng]") {
  sim::rng::DrawSlot slot{0, 0};
  const std::uint64_t k = derive_key(1, 2, Purpose::Plugin, 0, 3);
  {
    Stream s(k, &slot);
    CHECK(slot.streams == 1);
    CHECK(slot.draws == 0);
    (void)s.next();
    (void)s.normal();
    CHECK(slot.draws == 3);
    CHECK(s.draws() == 3);
    Stream t(std::move(s));
    (void)t.uniform01();
    CHECK(slot.draws == 4);
    CHECK(t.draws() == 4);
    Stream u(k);
    u = std::move(t);
    (void)u.next();
    CHECK(slot.draws == 5);
  }
  CHECK(slot.streams == 1);  // destruction adds nothing
  CHECK(slot.draws == 5);
  Stream again(k, &slot);    // same index again counts as one more stream
  CHECK(slot.streams == 2);
  Stream fresh(k);
  CHECK(again.next() == fresh.next());  // same key, same sequence
}

TEST_CASE("draw ledger: a moved-from stream books nothing, self move-assignment keeps the cell", "[base][rng]") {
  sim::rng::DrawSlot slot{0, 0};
  Stream s(7, &slot);
  Stream t(std::move(s));
  (void)s.next();  // a defect in a caller; the draw must not reach the ledger
  CHECK(slot.draws == 0);
  (void)t.next();
  CHECK(slot.draws == 1);
  CHECK(slot.streams == 1);
  Stream& alias = t;
  t = std::move(alias);
  (void)t.next();
  CHECK(slot.draws == 2);
  CHECK(t.draws() == 2);
  Stream u(8, &slot);
  u = std::move(t);  // u takes t's state and cell; the moved-from t no longer books
  (void)t.next();
  CHECK(slot.draws == 2);
  (void)u.next();
  CHECK(slot.draws == 3);
  CHECK(u.draws() == 3);
  CHECK(slot.streams == 2);
}
