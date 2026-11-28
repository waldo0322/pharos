// SPDX-License-Identifier: MIT
// src/control/tracker/association.hpp (sim_control, internal). MDL-TRK-ASSOC-v1 (CH07 7.6.2 - 7.6.7): the padded
// GNN assignment problem (EQ-07-034) solved by INF-NUM-v1 N10, the measurement-space false-alarm density
// (EQ-07-036) and the per-mode IPDA-PDA association probabilities and moment-matched update (EQ-07-035).
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include <pharos/types.hpp>

#include "control/tracker/tracker_config.hpp"
#include "core/linalg/dynmat.hpp"
#include "core/linalg/linalg_var.hpp"
#include "core/num/munkres.hpp"
#include "core/num/status.hpp"

namespace sim::control {

inline constexpr double kCostBig = 1e300;  // C_big of EQ-07-034

// Gate matrix of one dwell: rows = candidate tracks (TrackId ascending), columns = detections (bin ascending).
// d2 = the gate statistic d2_g of the run's form (EQ-07-064); d2 > gamma3 means outside the gate. logdet =
// ln(|S_g| / |R_j|) with S_g the covariance of the decision, for MAHAL-LOGDET (ignored by MAHAL).
struct GateMatrix {
  int n_t = 0;
  int n_d = 0;
  std::vector<double> d2;      // n_t * n_d, row major
  std::vector<double> logdet;  // n_t * n_d, row major
  [[nodiscard]] double d2_at(int i, int j) const noexcept { return d2[static_cast<std::size_t>(i * n_d + j)]; }
  [[nodiscard]] double ld_at(int i, int j) const noexcept { return logdet[static_cast<std::size_t>(i * n_d + j)]; }
};

struct GnnPair {
  int track;  // row index
  int det;    // column index
};

struct GnnResult {
  num::Status status = num::Status::Ok;
  bool any_gated = false;      // false: no entry <= gamma3, no association (7.6.4)
  std::vector<GnnPair> pairs;  // rows ascending
  double total_cost = 0.0;     // sum of C over the whole permutation (padding included)
  double c0 = 0.0;             // non-assignment cost
  double l_max = 0.0;          // MAHAL-LOGDET L_max
};

// Storage of gnn_assign, kept by the caller so that a run reuses it (CH02 REQ-ARC-005).
struct GnnWork {
  num::MunkresWorkspace ws;
  linalg::DynMat cmat;
  std::vector<std::int32_t> row_to_col;
};

// EQ-07-034 + N10. gamma3 = gate threshold, fc = tracker.assoc.nonassign_cost_frac. out is overwritten; its pairs
// keep their capacity.
void gnn_assign(const GateMatrix& g, double gamma3, AssocCost cost, double fc, GnnWork& work, GnnResult& out);

// ln(|S_c| / |R|) from the two Cholesky factors: |X| = prod_i L_ii^2 (i ascending) (7.6.2).
[[nodiscard]] double logdet_ratio(const Mat<3, 3>& l_s, const Mat<3, 3>& l_r) noexcept;

// EQ-07-036. k_st, eta_st: decision statistic dimension and threshold; dr: range bin; db, de: angle offsets of the
// measured angles from the pointing; km_b, km_e: monopulse slopes k_m0 cos(b_hat), k_m0 cos(e_hat - e_b).
struct FaDensity {
  num::Status status;
  double rho;
  double rbar_fa;
  double sigma_b;
  double sigma_e;
};
[[nodiscard]] FaDensity fa_density(std::int64_t k_st, double eta_st, double dr_m, double db, double de, double km_b,
                                   double km_e) noexcept;

// EQ-07-035 for one mode j: gate-set detections i = 1..m (bin order) with innovation nu_i (3-D, wrapped),
// measurement covariance R_i, density rho_i and domain_warn flag. pd = P_D (PDHAT), pg = P_G (track_mgmt.exist.pg).
struct PdaHypIn {
  linalg::VarVec nu;
  linalg::VarMat r;
  double rho = 0.0;
  bool domain_warn = false;
};
struct PdaModeOut {
  num::Status status = num::Status::Ok;
  bool d_out_of_range = false;        // D_j not in (0, inf): the E-NUM case of 7.6.7 (status OutOfDomain)
  double d = 0.0;                     // D_j
  double b0 = 0.0;                    // beta_0j
  std::vector<double> beta;           // beta_ij
  std::vector<double> d2;             // per hypothesis
  std::vector<double> n_ij;           // N_ij
  std::vector<linalg::VarVec> x_hyp;  // x_ij
  linalg::VarVec x;                   // x_j
  linalg::VarMat p;                   // P_j (symmetrised)
};
// Storage of pda_mode, kept by the caller.
struct PdaWork {
  std::vector<double> a;              // P_D N_ij / rho_i
  std::vector<linalg::VarMat> p_hyp;  // P_ij
};
// xm, pm: mode prediction; h: Jacobian of h at xm (m x n). The order is that of PDA_UPDATE (7.6.7). out is
// overwritten; its vectors and those of work keep their capacity.
void pda_mode(const linalg::VarVec& xm, const linalg::VarMat& pm, const linalg::VarMat& h, std::span<const PdaHypIn> hyp,
              double pd, double pg, PdaWork& work, PdaModeOut& out);

}  // namespace sim::control
