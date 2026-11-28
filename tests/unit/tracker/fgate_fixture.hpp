// SPDX-License-Identifier: MIT
// Fixture F-GATE of CH07 7.14.1 (TV-TRK-029 - TV-TRK-031): CV-CT, DWNA, CTMC, AUGMENT-OWN, T^s = (30, 10) s, the
// process noise and the posterior state of the test at t = 0, and the measurement covariance of its detections.
#pragma once

#include <pharos/geo_types.hpp>
#include <pharos/types.hpp>

#include "control/tracker/imm.hpp"
#include "control/tracker/motion.hpp"
#include "control/tracker/tracker_config.hpp"

namespace tt {

inline sim::control::ImmModel fgate_model(const sim::geo::Site& site) {
  using namespace sim::control;
  ImmModel m{};
  m.n = 2;
  m.kind = {sim::ModeId::CV, sim::ModeId::CT, sim::ModeId::NONE};
  m.noise = {ModeNoise{1.428, 0.0, 0.0}, ModeNoise{35.70, 0.1367, 0.0}, ModeNoise{}};
  m.sojourn_s = {30.0, 10.0, 0.0};
  m.noise_time = NoiseTime::DWNA;
  m.mixing = MixingRule::AUGMENT_OWN;
  m.site = &site;
  return m;
}

// Per axis (E, N, U): position-velocity block [[sp^2, c], [c, sv^2]]; no cross-axis element.
inline void fgate_fill_blocks(sim::Mat<10, 10>& p, const double (&b)[3][3]) {
  for (int i = 0; i < 3; ++i) {
    p.m[i][i] = b[i][0] * b[i][0];
    p.m[i + 3][i + 3] = b[i][1] * b[i][1];
    p.m[i][i + 3] = b[i][2];
    p.m[i + 3][i] = b[i][2];
  }
}

inline sim::control::ImmState fgate_state() {
  sim::control::ImmState st{};
  const double xcv[6] = {15000.0, 26000.0, 3000.0, -150.0, -260.0, 0.0};
  const double xct[7] = {15000.5, 26000.8, 3000.3, -151.0, -259.0, 0.1, 0.003};
  const double bcv[3][3] = {{3.0, 2.0, 3.0}, {3.0, 2.0, 3.0}, {4.0, 1.5, 2.0}};
  const double bct[3][3] = {{5.0, 8.0, 20.0}, {5.0, 8.0, 20.0}, {6.0, 5.0, 12.0}};
  for (int a = 0; a < 6; ++a) st.m[0].x.v[a] = xcv[a];
  for (int a = 0; a < 7; ++a) st.m[1].x.v[a] = xct[a];
  fgate_fill_blocks(st.m[0].p, bcv);
  fgate_fill_blocks(st.m[1].p, bct);
  st.m[1].p.m[6][6] = 0.02 * 0.02;
  st.mu = {0.97, 0.03, 0.0};
  st.t_post = 0;
  return st;
}

// R = diag(675 m^2, (0.15 mrad)^2, (0.15 mrad)^2).
inline sim::Mat<3, 3> fgate_r() {
  sim::Mat<3, 3> r{};
  r.m[0][0] = 675.0;
  r.m[1][1] = 0.15e-3 * 0.15e-3;
  r.m[2][2] = 0.15e-3 * 0.15e-3;
  return r;
}

}  // namespace tt
