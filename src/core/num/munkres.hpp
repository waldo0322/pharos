// SPDX-License-Identifier: MIT
// src/core/num/munkres.hpp (sim_base, internal). INF-NUM-v1 N10 MUNKRES (CH03 3.10.11): minimum-cost
// assignment of a square finite cost matrix by the munkres pseudocode (exact zero tests, row-major
// scans, step 6 in the "doubly covered + h, uncovered - h" form). Ties give the assignment this
// procedure produces. Padding of rectangular problems is CH07 7.6's job.
#pragma once

#include <cstdint>
#include <vector>

#include "core/linalg/dynmat.hpp"
#include "core/num/status.hpp"

namespace sim::num {

// Working storage, reusable across calls of one run (CH02 2.4a: capacity is reused).
struct MunkresWorkspace {
  sim::linalg::DynMat a;
  std::vector<std::uint8_t> star;   // n x n, row-major
  std::vector<std::uint8_t> prime;  // n x n, row-major
  std::vector<std::uint8_t> row_cov;
  std::vector<std::uint8_t> col_cov;
  std::vector<std::int32_t> path;   // (row, col) pairs, flattened
};

// row_to_col[i] = column assigned to row i. Status OutOfDomain when c is not square or has a
// non-finite element.
// SPEC-GAP: the spec requires a finite square matrix but does not name the failure for other
// input; OutOfDomain (E-NUM) is this tree's choice.
[[nodiscard]] Status munkres(const sim::linalg::DynMat& c, std::vector<std::int32_t>& row_to_col,
                             MunkresWorkspace& ws);

[[nodiscard]] Status munkres(const sim::linalg::DynMat& c, std::vector<std::int32_t>& row_to_col);

}  // namespace sim::num
