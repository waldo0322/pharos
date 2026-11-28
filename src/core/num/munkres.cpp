// SPDX-License-Identifier: MIT
// src/core/num/munkres.cpp (sim_base). INF-NUM-v1 N10 MUNKRES (CH03 3.10.11).
#include "core/num/munkres.hpp"

#include <cmath>
#include <cstddef>

namespace sim::num {
namespace {

std::size_t at(int i, int j, int n) noexcept {
  return static_cast<std::size_t>(i) * static_cast<std::size_t>(n) + static_cast<std::size_t>(j);
}

}  // namespace

Status munkres(const sim::linalg::DynMat& c, std::vector<std::int32_t>& row_to_col, MunkresWorkspace& ws) {
  if (!c.square()) return Status::OutOfDomain;
  const int n = c.rows();
  for (const double v : c.data())
    if (!std::isfinite(v)) return Status::OutOfDomain;
  row_to_col.assign(static_cast<std::size_t>(n), -1);
  if (n == 0) return Status::Ok;

  const auto nn = static_cast<std::size_t>(n) * static_cast<std::size_t>(n);
  sim::linalg::DynMat& a = ws.a;
  a.resize(n, n);
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j) a(i, j) = c(i, j);
  ws.star.assign(nn, 0);
  ws.prime.assign(nn, 0);
  ws.row_cov.assign(static_cast<std::size_t>(n), 0);
  ws.col_cov.assign(static_cast<std::size_t>(n), 0);
  std::vector<std::uint8_t>& star = ws.star;
  std::vector<std::uint8_t>& prime = ws.prime;
  std::vector<std::uint8_t>& row_cov = ws.row_cov;
  std::vector<std::uint8_t>& col_cov = ws.col_cov;

  // Row reduction: m = first minimum of the row (j ascending), then A[i][j] - m.
  for (int i = 0; i < n; ++i) {
    double m = a(i, 0);
    for (int j = 1; j < n; ++j)
      if (a(i, j) < m) m = a(i, j);
    for (int j = 0; j < n; ++j) a(i, j) = a(i, j) - m;
  }
  // Greedy stars, i ascending, j ascending (row_cov / col_cov used as "has a star" marks here).
  for (int i = 0; i < n; ++i) {
    for (int j = 0; j < n; ++j) {
      if (a(i, j) == 0.0 && row_cov[static_cast<std::size_t>(i)] == 0 && col_cov[static_cast<std::size_t>(j)] == 0) {
        star[at(i, j, n)] = 1;
        row_cov[static_cast<std::size_t>(i)] = 1;
        col_cov[static_cast<std::size_t>(j)] = 1;
      }
    }
  }
  row_cov.assign(static_cast<std::size_t>(n), 0);
  col_cov.assign(static_cast<std::size_t>(n), 0);

  for (;;) {
    // Cover every column that contains a star; stop when all n are covered.
    int covered = 0;
    for (int j = 0; j < n; ++j) {
      std::uint8_t has = 0;
      for (int i = 0; i < n; ++i)
        if (star[at(i, j, n)] != 0) has = 1;
      col_cov[static_cast<std::size_t>(j)] = has;
      covered += has;
    }
    if (covered == n) break;

    for (;;) {
      // First uncovered zero in row-major order.
      int zi = -1;
      int zj = -1;
      for (int i = 0; i < n && zi < 0; ++i) {
        if (row_cov[static_cast<std::size_t>(i)] != 0) continue;
        for (int j = 0; j < n; ++j) {
          if (col_cov[static_cast<std::size_t>(j)] == 0 && a(i, j) == 0.0) {
            zi = i;
            zj = j;
            break;
          }
        }
      }
      if (zi < 0) {
        // Step 6: h = smallest uncovered value; doubly covered + h, uncovered - h.
        bool have_h = false;
        double h = 0.0;
        for (int i = 0; i < n; ++i) {
          if (row_cov[static_cast<std::size_t>(i)] != 0) continue;
          for (int j = 0; j < n; ++j) {
            if (col_cov[static_cast<std::size_t>(j)] != 0) continue;
            if (!have_h || a(i, j) < h) {
              h = a(i, j);
              have_h = true;
            }
          }
        }
        for (int i = 0; i < n; ++i) {
          const bool rc = row_cov[static_cast<std::size_t>(i)] != 0;
          for (int j = 0; j < n; ++j) {
            const bool cc = col_cov[static_cast<std::size_t>(j)] != 0;
            if (rc && cc) {
              a(i, j) = a(i, j) + h;
            } else if (!rc && !cc) {
              a(i, j) = a(i, j) - h;
            }
          }
        }
        continue;
      }
      prime[at(zi, zj, n)] = 1;
      int star_col = -1;
      for (int j = 0; j < n; ++j) {
        if (star[at(zi, j, n)] != 0) {
          star_col = j;
          break;
        }
      }
      if (star_col >= 0) {
        row_cov[static_cast<std::size_t>(zi)] = 1;
        col_cov[static_cast<std::size_t>(star_col)] = 0;
        continue;
      }
      // Augmenting path from the prime (zi, zj).
      std::vector<std::int32_t>& path = ws.path;
      path.clear();
      path.push_back(zi);
      path.push_back(zj);
      for (;;) {
        const int pc = path[path.size() - 1];
        int r = -1;
        for (int i = 0; i < n; ++i) {
          if (star[at(i, pc, n)] != 0) {
            r = i;
            break;
          }
        }
        if (r < 0) break;
        path.push_back(r);
        path.push_back(pc);
        int prc = -1;
        for (int j = 0; j < n; ++j) {
          if (prime[at(r, j, n)] != 0) {
            prc = j;
            break;
          }
        }
        path.push_back(r);
        path.push_back(prc);
      }
      for (std::size_t q = 0; q < path.size(); q += 2) {
        const std::size_t idx = at(path[q], path[q + 1], n);
        star[idx] = star[idx] != 0 ? 0 : 1;
      }
      prime.assign(nn, 0);
      row_cov.assign(static_cast<std::size_t>(n), 0);
      col_cov.assign(static_cast<std::size_t>(n), 0);
      break;
    }
  }
  for (int i = 0; i < n; ++i) {
    for (int j = 0; j < n; ++j) {
      if (star[at(i, j, n)] != 0) {
        row_to_col[static_cast<std::size_t>(i)] = j;
        break;
      }
    }
  }
  return Status::Ok;
}

Status munkres(const sim::linalg::DynMat& c, std::vector<std::int32_t>& row_to_col) {
  MunkresWorkspace ws;
  return munkres(c, row_to_col, ws);
}

}  // namespace sim::num
