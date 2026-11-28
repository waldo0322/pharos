// SPDX-License-Identifier: MIT
#if defined(SIM_PLUGIN_TU)
#error "plug-in boundary: a host header was included from a plug-in translation unit (CH02 2.1.3, 2.3.1)"
#endif
// src/core/test_hooks.hpp (sim_core). The test-build hooks of the track management (CH14 14.1.2, 14.5.1; CH07 7.6):
// the run's Seams::gate_bypass in the form the tracker reads, with the detection origin it needs, and the
// exhaustive-gating comparison of TST-TRK-013. The whole header is inside PHAROS_TEST_HOOKS and is included only
// under that macro, so that pharos.exe has neither the declarations nor their call sites (CH14 14.2.4 rule S6). A
// default-constructed TrackerHooks is the release behaviour.
#pragma once

#if defined(PHAROS_TEST_HOOKS)

#include <cstdint>

namespace sim::core {
struct Detection;
}

namespace sim::core::test_hooks {

// The origin of the detections a test hands to a look under gate_bypass. The seam stands for the look's intended
// target (CH14 14.5.7: the miss probability of the harness is 1 - P_d), so the test states which detections come from
// that target.
class IDetectionOrigin {
 public:
  virtual ~IDetectionOrigin() = default;
  [[nodiscard]] virtual bool from_look_target(const Detection& d) const = 0;
};

// TST-TRK-013 (CH07 REQ-TRK-013, CH14 14.1.2 "exhaustive gating with candidate reduction disabled"): in every
// GNN_ASSIGN of a dwell (CH07 7.6.4) the manager also gates every candidate track that the EQ-07-033 range condition
// dropped, solves the EQ-07-034 problem of all candidates and compares its pairs with those of the reduced problem.
struct CandidateCheck {
  std::int64_t dwells = 0;             // GNN_ASSIGN calls with at least one candidate track and one detection
  std::int64_t rows_all = 0;           // candidate tracks gated by the exhaustive problem (sum over the dwells)
  std::int64_t rows_kept = 0;          // of them, kept by the EQ-07-033 range condition
  std::int64_t pairs_gated_all = 0;    // track-detection pairs with d2_g <= gamma_3 among all candidates
  std::int64_t pairs_gated_kept = 0;   // of them, in a kept row
  std::int64_t pairs_assigned = 0;     // assigned pairs of the exhaustive problem
  std::int64_t dwells_differing = 0;   // dwells whose reduced and exhaustive assigned pairs differ
};

struct TrackerHooks {
  // Seams::gate_bypass (CH14 14.5.1 gate = BYPASS, CH07 7.6): in each dwell group of a look the look's own track takes
  // its detections without the gate test d2_g <= gamma_3 and without the EQ-07-033 range condition, before the other
  // tracks are associated: under GNN the detection with the smallest d2_g (the first in bin order on equal values),
  // under IPDA-PDA every detection of the group as its gate set. The gate records hold the computed statistics.
  // The seam needs single-source looks: in a look whose own track it serves, every detection of every dwell group
  // must be one that `origin` says comes from the look's target. A look with any other detection, or the seam without
  // an origin, ends the run with E-RES INTERNAL before the group is associated: a harness error, not an association.
  bool gate_bypass = false;
  const IDetectionOrigin* origin = nullptr;    // owned by the test; required with gate_bypass
  CandidateCheck* candidate_check = nullptr;   // owned by the test; null: no comparison
};

}  // namespace sim::core::test_hooks

#endif
