// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/eval/assignment.hpp (sim_eval). MDL-EVL-ASSIGN-v1 (CH11 11.2): the swap counter of EQ-11-005 / Algorithm 11.2
// for one confirmed track at one grid instant, and the GOSPA of EQ-11-038 / EQ-11-039 at one grid instant (11.9).
// Binding pi(c), primary track and MISASSOC (EQ-11-003, EQ-11-004) are kept by the evaluator and the judgement layer.

#include <cstdint>
#include <span>
#include <vector>

#include <pharos/types.hpp>

#include "core/num/munkres.hpp"
#include "world/ids.hpp"

namespace sim::eval {

struct SwapState {                     // a_c, false_c, div_c and the swap count of Algorithm 11.2
  world::TargetId a = world::kNoTarget;
  bool false_c = true;
  bool div = false;
  std::int32_t swaps = 0;
};

struct SwapCandidate {                 // one target of Y(t) with d_N(c, j; t)
  world::TargetId target;
  double dn;
};

struct SwapStep {
  bool swapped;                        // EVAL_SWAP recorded: target_id = from (a_c before), swap_to = to
  world::TargetId from;
  world::TargetId to;
};

// Algorithm 11.2 for track c; y holds Y(t) in TargetId order (may be empty). A target with d_N >= assign_thr has no
// effect and may be left out, unless it is the assigned one or the first of Y(t).
[[nodiscard]] SwapStep tam_swap_step(SwapState& s, std::span<const SwapCandidate> y, double assign_thr,
                                     double diverge_thr);

struct GospaValue {
  double gospa, loc, miss, false_;     // EQ-11-038, EQ-11-039 (p_G-th roots)
  std::int64_t n_tracks, n_truth, n_assigned;
};

// Internal constants of CH11 11.9 (no configuration keys): evaluation.gospa.order p_G = 2 and evaluation.gospa.alpha
// alpha_G = 2. The squared distances, the square roots and c_G^p_G / alpha_G of gospa() are written for p_G = 2.
inline constexpr int kGospaOrder = 2;
inline constexpr double kGospaAlpha = 2.0;
static_assert(kGospaOrder == 2, "gospa() squares the distances");

// EQ-11-038 with p_G = alpha_G = 2: x = estimates of A(t) in TrackId order, y = truths of Y(t) in TargetId order.
// Connected components of the graph D < c_G are assigned one by one with INF-NUM-v1 N10 (components ordered by their
// smallest TrackId; rows TrackId, columns TargetId ascending). Returns the N10 status (OutOfDomain only on bad input).
[[nodiscard]] num::Status gospa(std::span<const Vec<3>> x, std::span<const Vec<3>> y, double c_g, GospaValue& out,
                                num::MunkresWorkspace& ws);

}  // namespace sim::eval
