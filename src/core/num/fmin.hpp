// SPDX-License-Identifier: MIT
// src/core/num/fmin.hpp (sim_base, internal). INF-NUM-v1 N6 FMIN-PROFILE (CH03 3.10.7, EQ-03-040):
// Brent's bounded minimisation exactly as the fmin pseudocode, the real bisection rule of 3.10.7
// (also used by CH06 EQ-06-027), and the profile lower bound theta_L.
// The functions do not record warnings: a W-NUMBOUND condition is returned as a flag and the caller
// records it (CH02 2.4b.2: warnings go through IRecordSink, which is in sim_core).
#pragma once

#include <cmath>
#include <cstdint>

#include "core/constants.hpp"
#include "core/num/params.hpp"

namespace sim::num {

struct FminResult {
  double x;                  // minimiser
  double fx;                 // f(x); not recomputed by callers (3.10.7)
  std::int64_t evaluations;  // number of calls of f, at most num.fmin.max_iter
  bool numbound;             // evaluation limit reached: record W-NUMBOUND
};

// Minimises f on [a, b] with tolerance tol. All operations in the order of the 3.10.7 pseudocode.
// SPEC-GAP: the domain is not stated; a < b (finite) and tol > 0 are assumed, as in every use.
template <class F>
[[nodiscard]] FminResult fmin(F&& f, double a, double b, double tol, std::int64_t max_eval = kFminMaxIter) {
  const double c = sim::constants::GOLDEN_C;
  const double eps = sim::constants::SQRT_EPS;
  double v = a + c * (b - a);
  double w = v;
  double x = v;
  double e = 0.0;
  double d = 0.0;
  double fx = f(x);
  double fv = fx;
  double fw = fx;
  std::int64_t nf = 1;
  for (;;) {
    const double xm = 0.5 * (a + b);
    const double tol1 = eps * std::fabs(x) + tol / 3.0;
    const double tol2 = 2.0 * tol1;
    if (std::fabs(x - xm) <= tol2 - 0.5 * (b - a)) return {x, fx, nf, false};
    bool golden = true;
    if (std::fabs(e) > tol1) {
      double r = (x - w) * (fx - fv);
      double q = (x - v) * (fx - fw);
      double p = (x - v) * q - (x - w) * r;
      q = 2.0 * (q - r);
      if (q > 0.0) p = -p;
      q = std::fabs(q);  // always, not part of the if (3.10.7)
      r = e;
      e = d;
      if (!(std::fabs(p) >= std::fabs(0.5 * q * r) || p <= q * (a - x) || p >= q * (b - x))) {
        d = p / q;
        const double u = x + d;
        if ((u - a) < tol2 || (b - u) < tol2) d = std::copysign(tol1, xm - x);
        golden = false;
      }
    }
    if (golden) {
      e = (x >= xm) ? (a - x) : (b - x);
      d = c * e;
    }
    const double u = (std::fabs(d) >= tol1) ? (x + d) : (x + std::copysign(tol1, d));
    if (nf == max_eval) return {x, fx, nf, true};  // at most max_iter evaluations of f
    const double fu = f(u);
    nf = nf + 1;
    if (fu <= fx) {
      if (u >= x) {
        a = x;
      } else {
        b = x;
      }
      v = w;
      fv = fw;
      w = x;
      fw = fx;
      x = u;
      fx = fu;
    } else {
      if (u < x) {
        a = u;
      } else {
        b = u;
      }
      if (fu <= fw || w == x) {
        v = w;
        fv = fw;
        w = u;
        fw = fu;
      } else if (fu <= fv || v == x || v == w) {
        v = u;
        fv = fu;
      }
    }
  }
}

struct BisectResult {
  double x;                 // returned end of the bracket (hi)
  std::int64_t iterations;  // predicate evaluations at midpoints
  bool numbound;            // num.bisect.max_iter reached: record W-NUMBOUND
};

// Real bisection of 3.10.7: mid = lo + 0.5 * (hi - lo); pred(mid) true -> hi = mid, else lo = mid;
// returns hi when hi - lo <= tol or after max_iter midpoints. pred must be false at lo's side and
// true at hi's side (it is not evaluated at the ends).
// SPEC-GAP: the spec does not say which test comes first when both stop conditions hold, nor
// whether max_iter counts midpoints; here the tolerance test comes first (no warning) and max_iter
// counts predicate evaluations at midpoints.
template <class Pred>
[[nodiscard]] BisectResult bisect_real(Pred&& pred, double lo, double hi, double tol,
                                       std::int64_t max_iter = kBisectMaxIter) {
  std::int64_t it = 0;
  for (;;) {
    if (hi - lo <= tol) return {hi, it, false};
    if (it == max_iter) return {hi, it, true};
    const double mid = lo + 0.5 * (hi - lo);
    if (pred(mid)) {
      hi = mid;
    } else {
      lo = mid;
    }
    it = it + 1;
  }
}

// theta_L of EQ-03-040: the smallest theta in [theta_lo, theta_hat] with
// l(theta) >= l(theta_hat) - delta, by the real bisection on h = l(theta) - (l_hat - delta).
// h(theta_lo) >= 0 returns theta_lo without bisection and sets numbound (W-NUMBOUND).
template <class L>
[[nodiscard]] BisectResult profile_lower_bound(L&& ell, double theta_lo, double theta_hat, double ell_hat,
                                               double delta, double tol) {
  const double level = ell_hat - delta;
  if (ell(theta_lo) - level >= 0.0) return {theta_lo, 0, true};
  return bisect_real([&](double t) { return ell(t) - level >= 0.0; }, theta_lo, theta_hat, tol);
}

struct ProfileResult {
  FminResult max;       // fmin applied to f = -l; theta_hat = max.x, l(theta_hat) = -max.fx
  BisectResult lower;   // theta_L
};

// Both steps of EQ-03-040 back to back. CH07 MDL-TRK-PDEST-v1 inserts an end-point comparison
// between them, so it calls fmin and profile_lower_bound itself.
template <class L>
[[nodiscard]] ProfileResult fmin_profile(L&& ell, double theta_lo, double theta_hi, double tol, double delta) {
  ProfileResult r{};
  r.max = fmin([&](double t) { return -ell(t); }, theta_lo, theta_hi, tol);
  r.lower = profile_lower_bound(ell, theta_lo, r.max.x, -r.max.fx, delta, tol);
  return r;
}

}  // namespace sim::num
