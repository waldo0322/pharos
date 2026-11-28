// SPDX-License-Identifier: MIT
// src/core/linalg/dynmat.hpp (sim_base, internal). Run-time sized row-major matrix (CH02 2.4a), for
// example the assignment cost matrix of INF-NUM-v1 N10. Operation order follows the same N1 rules as
// the fixed-size types. Capacity is kept across resize() so that a run can reuse it.
// SPEC-GAP: CH02 2.4a names DynMat, its storage (row-major std::vector<double>) and its row and
// column counts, but gives no member names or operations. The interface below is this tree's.
#pragma once

#include <cstddef>
#include <vector>

namespace sim::linalg {

class DynMat {
 public:
  DynMat() = default;
  DynMat(int rows, int cols, double fill = 0.0) { resize(rows, cols, fill); }

  // Sets the shape and every element to fill. Keeps the allocated capacity.
  void resize(int rows, int cols, double fill = 0.0) {
    rows_ = rows < 0 ? 0 : rows;
    cols_ = cols < 0 ? 0 : cols;
    a_.assign(static_cast<std::size_t>(rows_) * static_cast<std::size_t>(cols_), fill);
  }

  [[nodiscard]] int rows() const noexcept { return rows_; }
  [[nodiscard]] int cols() const noexcept { return cols_; }
  [[nodiscard]] bool square() const noexcept { return rows_ == cols_; }

  [[nodiscard]] double& operator()(int i, int j) noexcept {
    return a_[static_cast<std::size_t>(i) * static_cast<std::size_t>(cols_) + static_cast<std::size_t>(j)];
  }
  [[nodiscard]] double operator()(int i, int j) const noexcept {
    return a_[static_cast<std::size_t>(i) * static_cast<std::size_t>(cols_) + static_cast<std::size_t>(j)];
  }

  [[nodiscard]] const std::vector<double>& data() const noexcept { return a_; }
  [[nodiscard]] std::size_t capacity() const noexcept { return a_.capacity(); }

 private:
  std::vector<double> a_;
  int rows_ = 0;
  int cols_ = 0;
};

// C = A B with the EQ-03-026 order. Returns false (C untouched) when the inner sizes differ.
[[nodiscard]] inline bool mul(const DynMat& a, const DynMat& b, DynMat& c) {
  if (a.cols() != b.rows()) return false;
  c.resize(a.rows(), b.cols());
  for (int i = 0; i < a.rows(); ++i) {
    for (int l = 0; l < b.cols(); ++l) {
      double s = 0.0;
      for (int k = 0; k < a.cols(); ++k) s = s + a(i, k) * b(k, l);
      c(i, l) = s;
    }
  }
  return true;
}

}  // namespace sim::linalg
