// SPDX-License-Identifier: MIT
// MDL-RAD-LOOKCOMB-v1 (CH06 6.9): NCI combined measurement.
#include "world/radar/look_combine.hpp"

#include <cmath>

namespace sim::world::radar {

double nci_mean_ratio_e(std::span<const NciDwell> d) noexcept {
  double num = 0.0;
  double den = 0.0;
  for (const NciDwell& x : d) {
    num = num + re_conj_prod(x.s, x.de);
    den = den + norm2(x.s);
  }
  return num / den;
}

double nci_mean_ratio_b(std::span<const NciDwell> d) noexcept {
  double num = 0.0;
  double den = 0.0;
  for (const NciDwell& x : d) {
    num = num + re_conj_prod(x.s, x.db);
    den = den + norm2(x.s);
  }
  return num / den;
}

MonoMeas measure_nci_signal(const AntennaPattern& pat, const AxisPoint& xp, std::span<const NciDwell> d, double z,
                            SigmaModel model, const MonoParams& mp) {
  MonoMeas m{};
  const double k = static_cast<double>(d.size());
  m.r_e = nci_mean_ratio_e(d);  // EQ-06-059
  m.r_b = nci_mean_ratio_b(d);
  const double f = 1.0 + k / (2.0 * z);  // EQ-06-060
  m.eta_e = f * m.r_e;
  m.eta_b = f * m.r_b;
  const double km_e = mono_slope(xp.e, mp.km0);
  const double km_b = mono_slope(xp.b, mp.km0);
  const AxisPoint xm{xp.b + m.eta_b / km_b, xp.e + m.eta_e / km_e};
  const double se = sigma_estimate(km_e, z, m.r_e, k, model, mp.r_max);
  const double sb = sigma_estimate(km_b, z, m.r_b, k, model, mp.r_max);
  m.angles = axis_to_be(pat, xm, sb, se);
  m.warn = mono_domain_warn(m.eta_e, m.eta_b) || m.angles.shrunk;
  return m;
}

MonoMeas measure_nci_cal(const AntennaPattern& pat, const AxisPoint& xp, std::span<const NciDwell> d, double z,
                         SigmaModel model, const MonoParams& mp) {
  MonoMeas m{};
  const double k = static_cast<double>(d.size());
  m.r_e = nci_mean_ratio_e(d);  // EQ-06-059
  m.r_b = nci_mean_ratio_b(d);
  const double f = 1.0 + k / (2.0 * z);  // EQ-06-060
  m.eta_e = f * m.r_e;
  m.eta_b = f * m.r_b;
  const CalPoint ce = cal_axis(pat, xp.e, m.eta_e, mp.cal_tol_rel);
  const CalPoint cb = cal_axis(pat, xp.b, m.eta_b, mp.cal_tol_rel);
  m.cal_ok = ce.ok && cb.ok;
  if (!m.cal_ok) return m;
  const double se = sigma_estimate(ce.slope, z, m.r_e, k, model, mp.r_max);  // EQ-06-084, k^a_m -> kappa_a
  const double sb = sigma_estimate(cb.slope, z, m.r_b, k, model, mp.r_max);
  m.angles = axis_to_be(pat, AxisPoint{cb.x, ce.x}, sb, se);
  m.warn = mono_domain_warn(m.eta_e, m.eta_b) || m.angles.shrunk;
  return m;
}

MonoMeas measure_nci_compare(const AntennaPattern& pat, const AxisPoint& xp, std::span<const NciDwell> d, double z,
                             const NciCompareInputs& in, SigmaModel model, const MonoParams& mp) {
  MonoMeas m{};
  const double k = static_cast<double>(d.size());
  const double km_e = mono_slope(xp.e, mp.km0);
  const double km_b = mono_slope(xp.b, mp.km0);
  // EQ-06-060 with r-bar_a -> r-bar(0)_a from the noise-free sums (EQ-06-086); Z as observed.
  double ne = 0.0;
  double nb = 0.0;
  double den = 0.0;
  for (const NciNoiseFree& x : in.nf) {
    ne = ne + re_conj_prod(x.s0, x.de0);
    nb = nb + re_conj_prod(x.s0, x.db0);
    den = den + norm2(x.s0);
  }
  const double rbar0_e = ne / den;
  const double rbar0_b = nb / den;
  const double sg_e = sigma_estimate(km_e, z, rbar0_e, k, model, mp.r_max);
  const double sg_b = sigma_estimate(km_b, z, rbar0_b, k, model, mp.r_max);
  const AxisPoint xm{in.xt_mean.b + sg_b * in.z_b, in.xt_mean.e + sg_e * in.z_e};
  const double f = 1.0 + k / (2.0 * z);
  m.r_e = km_e * (xm.e - xp.e) / f;  // back-filled r-bar (6.8.4)
  m.r_b = km_b * (xm.b - xp.b) / f;
  m.eta_e = f * m.r_e;
  m.eta_b = f * m.r_b;
  m.angles = axis_to_be(pat, xm, sg_b, sg_e);
  m.warn = mono_domain_warn(m.eta_e, m.eta_b) || m.angles.shrunk;
  return m;
}

}  // namespace sim::world::radar
