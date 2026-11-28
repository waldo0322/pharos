// SPDX-License-Identifier: MIT
// src/eval/assignment.cpp (sim_eval). Algorithm 11.2 (swap counter) and EQ-11-038 / EQ-11-039 (GOSPA).

#include "eval/assignment.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "core/linalg/dynmat.hpp"

namespace sim::eval {

SwapStep tam_swap_step(SwapState& s, std::span<const SwapCandidate> y, double assign_thr, double diverge_thr) {
  SwapStep step{false, world::kNoTarget, world::kNoTarget};
  // j*(c, t) = argmin over Y(t) of (d_N, j); y is in TargetId order, so the first minimum wins ties.
  const SwapCandidate* best = nullptr;
  const SwapCandidate* cur = nullptr;
  for (const SwapCandidate& c : y) {
    if (best == nullptr || c.dn < best->dn) best = &c;
    if (c.target == s.a) cur = &c;
  }
  const auto reassign = [&](world::TargetId to) {
    if (to != s.a && !s.false_c) {
      ++s.swaps;
      step = SwapStep{true, s.a, to};
    }
    s.a = to;
    s.div = false;
  };
  if (s.a == world::kNoTarget) {                         // not assigned yet (new or false)
    if (best != nullptr && best->dn < assign_thr) {
      s.a = best->target;
      s.false_c = false;
    }
  } else if (cur == nullptr) {                           // assigned target left the evaluation interval
    if (best != nullptr && best->dn < assign_thr) reassign(best->target);
  } else if (cur->dn > diverge_thr) {
    if (!s.div) ++s.divcount;
    s.div = true;
    if (best->dn < assign_thr) reassign(best->target);
  } else {
    s.div = false;
  }
  return step;
}

num::Status gospa(std::span<const Vec<3>> x, std::span<const Vec<3>> y, double c_g, GospaValue& out,
                  num::MunkresWorkspace& ws) {
  const std::size_t nx = x.size();
  const std::size_t ny = y.size();
  const double c2 = c_g * c_g;             // c_G^p_G
  const double half = c2 / kGospaAlpha;     // c_G^p_G / alpha_G
  std::vector<double> d2(nx * ny);
  std::vector<std::uint8_t> edge(nx * ny);
  std::vector<std::size_t> parent(nx + ny);
  std::iota(parent.begin(), parent.end(), std::size_t{0});
  const auto find = [&](std::size_t a) {
    while (parent[a] != a) a = parent[a] = parent[parent[a]];
    return a;
  };
  for (std::size_t i = 0; i < nx; ++i) {
    for (std::size_t j = 0; j < ny; ++j) {
      const double dx = x[i].v[0] - y[j].v[0];
      const double dy = x[i].v[1] - y[j].v[1];
      const double dz = x[i].v[2] - y[j].v[2];
      const double s = (dx * dx + dy * dy) + dz * dz;
      d2[i * ny + j] = s;
      if (std::sqrt(s) < c_g) {
        edge[i * ny + j] = 1;
        const std::size_t a = find(i);
        const std::size_t b = find(nx + j);
        if (a != b) parent[std::max(a, b)] = std::min(a, b);
      }
    }
  }
  // Components with at least one edge, ordered by their smallest track index (= TrackId order of x).
  double loc = 0.0;
  std::int64_t assigned = 0;
  std::vector<std::size_t> rows, cols;
  std::vector<std::uint8_t> done(nx + ny, 0);
  linalg::DynMat cost;
  std::vector<std::int32_t> r2c;
  for (std::size_t i0 = 0; i0 < nx; ++i0) {
    const std::size_t root = find(i0);
    if (done[root]) continue;
    rows.clear();
    cols.clear();
    for (std::size_t i = 0; i < nx; ++i)
      if (find(i) == root) rows.push_back(i);
    for (std::size_t j = 0; j < ny; ++j)
      if (find(nx + j) == root) cols.push_back(j);
    done[root] = 1;
    if (cols.empty()) continue;            // an isolated track: unassigned
    const int n = static_cast<int>(std::max(rows.size(), cols.size()));
    cost.resize(n, n, half);
    for (std::size_t a = 0; a < rows.size(); ++a)
      for (std::size_t b = 0; b < cols.size(); ++b)
        cost(static_cast<int>(a), static_cast<int>(b)) = std::min(d2[rows[a] * ny + cols[b]], c2);
    const num::Status st = num::munkres(cost, r2c, ws);
    if (st != num::Status::Ok) return st;
    for (std::size_t a = 0; a < rows.size(); ++a) {
      const std::int32_t b = r2c[a];
      if (b < 0 || static_cast<std::size_t>(b) >= cols.size()) continue;
      const std::size_t k = rows[a] * ny + cols[static_cast<std::size_t>(b)];
      if (!edge[k]) continue;              // D >= c_G: the same cost as two unassigned elements
      loc = loc + d2[k];
      ++assigned;
    }
  }
  // EQ-11-038 summation order: loc over the components in TrackId order, rows ascending inside a component;
  // GOSPA^2 = (loc + (c^2/2)(|Y| - |Gamma|)) + (c^2/2)(|X| - |Gamma|).
  const double miss = half * static_cast<double>(static_cast<std::int64_t>(ny) - assigned);
  const double fals = half * static_cast<double>(static_cast<std::int64_t>(nx) - assigned);
  out.gospa = std::sqrt((loc + miss) + fals);
  out.loc = std::sqrt(loc);
  out.miss = std::sqrt(miss);
  out.false_ = std::sqrt(fals);
  out.n_tracks = static_cast<std::int64_t>(nx);
  out.n_truth = static_cast<std::int64_t>(ny);
  out.n_assigned = assigned;
  return num::Status::Ok;
}

}  // namespace sim::eval
