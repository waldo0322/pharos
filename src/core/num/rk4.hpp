// SPDX-License-Identifier: MIT
// src/core/num/rk4.hpp (sim_base, internal). INF-NUM-v1 N9 RK4 (CH03 3.10.10, EQ-03-043): one step of
// the classical fourth-order Runge-Kutta method on the integer microsecond grid t_n = t_0 + n h.
#pragma once

#include <pharos/types.hpp>

#include "core/num/status.hpp"
#include "core/time.hpp"

namespace sim::num {

// Advances y from t_n to t_{n+1} = t_n + step_us. t_rel_us = t_n - t_0 (local integer time of the
// grid, CH05 5.1a.2). tau_n = sec(t_rel_us), h_s = sec(step_us), tau_{n+1} = sec(t_rel_us + step_us)
// made afresh from the integer time (EQ-03-005), tau_n + 0.5 h_s is one binary64 addition.
// f(tau, y) returns dy/dtau as Vec<N>. Every element is computed in the bracket order of EQ-03-043:
//   y_{n+1} = y_n + (h_s / 6) (((k1 + 2 k2) + 2 k3) + k4).
// CH05 5.1a.7 calls it with the integer offset t_us - b_j_us and the integer step. A t_rel_us + step_us outside
// [0, 2^62) gives TimeOverflow and leaves y unchanged.
template <int N, class F>
[[nodiscard]] Status rk4_step(F&& f, Time t_rel_us, Time step_us, Vec<N>& y) {
  const Time t_next = sim::core::time_add(t_rel_us, step_us);
  if (t_next == sim::core::kTimeOverflow) return Status::TimeOverflow;
  const double tau_n = sim::to_seconds(t_rel_us);
  const double h_s = sim::to_seconds(step_us);
  const double tau_n1 = sim::to_seconds(t_next);
  const double half = 0.5 * h_s;
  const double tau_half = tau_n + half;

  Vec<N> tmp{};
  const Vec<N> k1 = f(tau_n, y);
  for (int i = 0; i < N; ++i) tmp.v[i] = y.v[i] + half * k1.v[i];
  const Vec<N> k2 = f(tau_half, tmp);
  for (int i = 0; i < N; ++i) tmp.v[i] = y.v[i] + half * k2.v[i];
  const Vec<N> k3 = f(tau_half, tmp);
  for (int i = 0; i < N; ++i) tmp.v[i] = y.v[i] + h_s * k3.v[i];
  const Vec<N> k4 = f(tau_n1, tmp);
  const double h6 = h_s / 6.0;
  for (int i = 0; i < N; ++i) y.v[i] = y.v[i] + h6 * (((k1.v[i] + 2.0 * k2.v[i]) + 2.0 * k3.v[i]) + k4.v[i]);
  return Status::Ok;
}

}  // namespace sim::num
