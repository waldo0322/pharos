// SPDX-License-Identifier: MIT
#if defined(SIM_CONTROL_TU) || defined(SIM_PLUGIN_TU)
#error "truth firewall: a WORLD/EVAL header was included from a CONTROL or plugin translation unit (CH02 2.3)"
#endif
#pragma once
// src/world/radar/iq.hpp (sim_world). Complex I/Q sample with the operation order of CH06 6.13.3 written out:
// |z|^2 = re*re + im*im, sums component by component. std::complex is not used so that every product and sum is
// the one the spec's pseudocode names.

namespace sim::world::radar {

struct Cplx {
  double re = 0.0;
  double im = 0.0;
};

[[nodiscard]] constexpr Cplx operator+(const Cplx& a, const Cplx& b) noexcept { return {a.re + b.re, a.im + b.im}; }
[[nodiscard]] constexpr Cplx scale(const Cplx& a, double s) noexcept { return {a.re * s, a.im * s}; }
[[nodiscard]] constexpr double norm2(const Cplx& z) noexcept { return z.re * z.re + z.im * z.im; }
// Re(d s*) = s_I d_I + s_Q d_Q (EQ-06-047 numerator).
[[nodiscard]] constexpr double re_conj_prod(const Cplx& s, const Cplx& d) noexcept { return s.re * d.re + s.im * d.im; }

}  // namespace sim::world::radar
