// SPDX-License-Identifier: MIT
// tests/harness/bindings/bind_vv.cpp. Binding of CH14 TV-VV-001 (EQ-14-001, EQ-14-002) to the comparison code of
// tests/harness/tv/compare.*. Keys: the docstring of tools/python/ch14/tv_emit.py.
#include <array>
#include <cmath>
#include <span>
#include <string>

#include "bindings/bindings.hpp"
#include "tv/compare.hpp"

namespace sim::test::tv {

namespace {

void vv_001(const CaseContext& cx, Actuals& out) {
  const std::string& op = cx.in.str("op");
  if (op == "ULP") {
    out.i64("d_ulp", static_cast<std::int64_t>(ulp_distance(cx.in.f64("x"), cx.in.f64("y"))));
  } else if (op == "TOL") {
    const double y = cx.in.f64("y"), ys = cx.in.f64("y_star");
    out.f64("abs_diff", std::fabs(y - ys));
    out.boolean("pass", pass_tol(y, ys, cx.in.f64("eps_abs"), cx.in.f64("eps_rel")));
  } else {
    throw TvError("unknown op " + op);
  }
}

constexpr std::array<Binding, 1> kVv = {{
    {"TV-VV-001", Runner::kTests, vv_001},
}};

}  // namespace

std::span<const Binding> vv_bindings() { return kVv; }

}  // namespace sim::test::tv
