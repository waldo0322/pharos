# SPDX-License-Identifier: MIT
"""mono_cal_ref.py -- reference values of the calibrated monopulse conversion MDL-RAD-MONOPULSE-v1:BLAIR-CAL
(default) of CH06 6.8 and the numerical check that the error function
is strictly increasing on its calibrated interval over the field of view.

Error function of one axis at pointing argument x_p (CH06 6.4.2): eta(x; x_p) = D(x, x_p) / S(x, x_p) with
S = V(x, x_p + sq) + V(x, x_p - sq), D = V(x, x_p + sq) - V(x, x_p - sq) (EQ-06-020), sq = theta_sq0 / cos x_p
(EQ-06-019) and the axis voltage pattern V of EQ-06-016 - EQ-06-018 (BLAIR-PI, kappa = pi/4, N = 55, c_N = 1.43,
theta_sq0 = 0.9 deg). The constants enter as the binary64 values the simulator uses (pi, pi/4, pi/2 and
0.9 deg converted by EQ-04-012); everything else is evaluated in 40-digit arithmetic (mpmath).

Calibrated interval: the connected interval around x_p on which |eta| <= 2 (EQ-06-052 limit); its edges x_lo, x_hi
have eta = -2, +2. Conversion of a bias-corrected ratio eta_hat: |eta_hat| < 2: the root of eta(x; x_p) = eta_hat in
the interval; |eta_hat| >= 2: x_edge + (eta_hat - eta_edge) / kappa_edge at the edge eta_edge = +-2 with the slope
kappa_edge = d eta / dx there. Slopes are mpmath derivatives of eta (not difference quotients of binary64 values).

Outputs:
  --out FILE   writes the C++ header with the reference values (binary64 hexadecimal literals) that
               tests/unit/radar/test_monopulse_cal.cpp reads (tests/unit/radar/tv_rad_cal_data.hpp);
  --scan       the monotonicity scan: pointing arguments from -64.2 deg to +64.2 deg in steps of 0.01 deg (the
               BE-SEPARABLE axes reach +-60 deg, the UV-EXACT v axis reaches asin(v) = 64.11 deg at
               (B, E) = (+-60 deg, 75 deg) for e_b = 15 deg); on each interval extended by the bracket step
               sq / 4 of the simulator on both sides, 4001 points; analytic slope (binary64, numpy), sign of the
               sum pattern and of the successive differences of eta; prints the smallest slope and where it occurs.

Run: python -I -B tools/python/ch06/mono_cal_ref.py --out tests/unit/radar/tv_rad_cal_data.hpp --scan
     (mpmath, numpy; the Python of CH14 14.1.6)
"""
import argparse
import math
import sys

import mpmath as mp

mp.mp.dps = 40

N = 55
PI_D = math.pi                  # binary64 pi (src/core/constants.hpp PI)
K_D2R = PI_D / 180.0            # EQ-04-012
HALF_PI_D = 0.5 * PI_D
KAPPA_D = 0.25 * PI_D           # EQ-06-017, pi/4
CN_D = 1.43
SQ0_D = 0.9 * K_D2R             # theta_sq0 in rad (EQ-04-012)
LIMIT = 2                       # EQ-06-052


def deg(x):
    return x * K_D2R            # binary64, as the C++ tests convert


# ---- 40-digit reference -----------------------------------------------------------------------------------------
PI = mp.mpf(PI_D)
HALF_PI = mp.mpf(HALF_PI_D)
KAPPA = mp.mpf(KAPPA_D)
CN = mp.mpf(CN_D)
SQ0 = mp.mpf(SQ0_D)


def v_mp(xt, xp):
    st = mp.sin(xt)
    p1 = KAPPA * st
    p2 = HALF_PI * (st - mp.sin(xp))
    af = mp.mpf(1) if abs(p2) < mp.mpf("1e-9") else mp.sin(N * p2) / (N * mp.sin(p2))
    br = mp.sin(p1 + HALF_PI) / (p1 + HALF_PI) + mp.sin(p1 - HALF_PI) / (p1 - HALF_PI)
    return (PI / (4 * CN)) * af * br


def sd_mp(x, xp):
    sq = SQ0 / mp.cos(xp)
    vp = v_mp(x, xp + sq)
    vm = v_mp(x, xp - sq)
    return vp + vm, vp - vm


def eta_mp(x, xp):
    s, d = sd_mp(x, xp)
    return d / s


def slope_mp(x, xp):
    return mp.diff(lambda t: eta_mp(t, xp), x)


def root_mp(xp, target, lo, hi):
    """eta(x) = target on [lo, hi], eta increasing; bisection to 1e-35 rad."""
    flo = eta_mp(lo, xp) - target
    fhi = eta_mp(hi, xp) - target
    if not (flo <= 0 <= fhi):
        raise RuntimeError("no bracket at x_p = %s" % xp)
    for _ in range(400):
        mid = (lo + hi) / 2
        if eta_mp(mid, xp) - target <= 0:
            lo = mid
        else:
            hi = mid
        if hi - lo < mp.mpf("1e-35"):
            break
    return (lo + hi) / 2


def edge_mp(xp, sg):
    """Edge of the calibrated interval on side sg (+1: eta = +2, -1: eta = -2); outward steps of sq / 8."""
    step = SQ0 / mp.cos(xp) / 8
    prev = xp
    eprev = eta_mp(xp, xp)
    for j in range(1, 400):
        x = xp + sg * j * step
        s, d = sd_mp(x, xp)
        e = d / s
        if not (s > 0) or not (sg * e > sg * eprev):
            raise RuntimeError("not monotone before the edge at x_p = %s" % xp)
        if sg * e >= LIMIT:
            lo, hi = (prev, x) if sg > 0 else (x, prev)
            return root_mp(xp, sg * LIMIT, lo, hi)
        prev, eprev = x, e
    raise RuntimeError("edge not found")


def convert_mp(xp, eta_hat):
    """x_m and kappa of the BLAIR-CAL conversion (40 digits)."""
    xlo = edge_mp(xp, -1)
    xhi = edge_mp(xp, +1)
    if abs(eta_hat) < LIMIT:
        x = root_mp(xp, eta_hat, xlo, xhi)
        return x, slope_mp(x, xp)
    xe = xhi if eta_hat > 0 else xlo
    te = LIMIT if eta_hat > 0 else -LIMIT
    k = slope_mp(xe, xp)
    return xe + (eta_hat - te) / k, k


def uv_v_max():
    """asin(v) at (B, E) = (60 deg, 75 deg), e_b = 15 deg: v = sin E cos e_b - cos E cos B sin e_b (EQ-04-015)."""
    b, e, eb = mp.mpf(deg(60.0)), mp.mpf(deg(75.0)), mp.mpf(deg(15.0))
    v = mp.sin(e) * mp.cos(eb) - mp.cos(e) * mp.cos(b) * mp.sin(eb)
    return float(mp.asin(v))


# ---- binary64 scan (numpy) --------------------------------------------------------------------------------------
def scan(step_deg=0.01, xp_max_deg=64.2, n_pts=4001):
    import numpy as np

    def v_np(xt, xp):
        st = np.sin(xt)
        p1 = KAPPA_D * st
        p2 = HALF_PI_D * (st - np.sin(xp))
        with np.errstate(invalid="ignore", divide="ignore"):
            af = np.where(np.abs(p2) < 1e-9, 1.0, np.sin(N * p2) / (N * np.sin(p2)))
        br = np.sin(p1 + HALF_PI_D) / (p1 + HALF_PI_D) + np.sin(p1 - HALF_PI_D) / (p1 - HALF_PI_D)
        return (PI_D / (4.0 * CN_D)) * af * br

    def dv_np(xt, xp):
        # d V / d x_t: (pi / (4 c_N)) cos x_t [(pi/2) AF'(psi2) BR(psi1) + AF(psi2) kappa BR'(psi1)]
        st = np.sin(xt)
        p1 = KAPPA_D * st
        p2 = HALF_PI_D * (st - np.sin(xp))
        small = np.abs(p2) < 1e-4
        with np.errstate(invalid="ignore", divide="ignore"):
            af = np.where(np.abs(p2) < 1e-9, 1.0, np.sin(N * p2) / (N * np.sin(p2)))
            daf_c = (N * np.cos(N * p2) * np.sin(p2) - np.sin(N * p2) * np.cos(p2)) / (N * np.sin(p2) ** 2)
        n2 = N * N
        daf_s = (-(n2 - 1) / 3.0 * p2 + (n2 - 1) * (3 * n2 - 7) / 90.0 * p2 ** 3
                 - (n2 - 1) * (3 * n2 * n2 - 18 * n2 + 31) / 2520.0 * p2 ** 5)
        daf = np.where(np.abs(p2) < 1e-9, 0.0, np.where(small, daf_s, daf_c))
        ap, am = p1 + HALF_PI_D, p1 - HALF_PI_D
        br = np.sin(ap) / ap + np.sin(am) / am
        dbr = (ap * np.cos(ap) - np.sin(ap)) / ap ** 2 + (am * np.cos(am) - np.sin(am)) / am ** 2
        return (PI_D / (4.0 * CN_D)) * np.cos(xt) * (HALF_PI_D * daf * br + af * KAPPA_D * dbr)

    def eta_slope(x, xp):
        sq = SQ0_D / np.cos(xp)
        vp, vm = v_np(x, xp + sq), v_np(x, xp - sq)
        dp, dm = dv_np(x, xp + sq), dv_np(x, xp - sq)
        s, d = vp + vm, vp - vm
        ds, dd = dp + dm, dp - dm
        return s, d / s, (dd * s - d * ds) / (s * s)

    def edge_np(xp, sg):
        sq = SQ0_D / math.cos(xp)
        off = np.linspace(0.0, 8.0 * sq, 8001)
        x = xp + sg * off
        s, e, _ = eta_slope(x, xp)
        idx = np.nonzero(sg * e >= 2.0)[0][0]
        if not (np.all(s[:idx + 1] > 0) and np.all(np.diff(sg * e[:idx + 1]) > 0)):
            raise RuntimeError("scan: not monotone before the edge at x_p = %r" % xp)
        a, b = x[idx - 1], x[idx]
        for _ in range(80):     # bisection in binary64
            m = 0.5 * (a + b)
            if sg * (eta_slope(np.array([m]), xp)[1][0]) >= 2.0:
                b = m
            else:
                a = m
        return 0.5 * (a + b)

    n = int(round(2 * xp_max_deg / step_deg))
    best = (math.inf, None, None)          # smallest slope on [x_lo, x_hi]
    best_ext = (math.inf, None, None)      # on the interval extended by sq / 4 per side
    best_be = (math.inf, None, None)       # on [x_lo, x_hi] for |x_p| <= 60 deg (the BE-SEPARABLE axes)
    worst_s = math.inf
    n_checked = 0
    for i in range(n + 1):
        xp = deg(-xp_max_deg + i * step_deg)
        xlo = edge_np(xp, -1)
        xhi = edge_np(xp, +1)
        st = 0.25 * SQ0_D / math.cos(xp)
        x = np.linspace(xlo - st, xhi + st, n_pts)
        s, e, k = eta_slope(x, xp)
        inside = (x >= xlo) & (x <= xhi)
        if not (np.all(s > 0) and np.all(np.diff(e) > 0) and np.all(k > 0)):
            raise RuntimeError("scan: not strictly increasing at x_p = %r" % xp)
        j = int(np.argmin(np.where(inside, k, np.inf)))
        if k[j] < best[0]:
            best = (float(k[j]), xp, float(x[j]))
        if abs(xp) <= deg(60.0) + 1e-9 and k[j] < best_be[0]:
            best_be = (float(k[j]), xp, float(x[j]))
        j2 = int(np.argmin(k))
        if k[j2] < best_ext[0]:
            best_ext = (float(k[j2]), xp, float(x[j2]))
        worst_s = min(worst_s, float(s.min()))
        n_checked += 1
    return n_checked, best, best_ext, best_be, worst_s


# ---- output -----------------------------------------------------------------------------------------------------
POINTINGS = [  # (label, x_p in binary64)
    ("0 deg", deg(0.0)), ("20 deg", deg(20.0)), ("40 deg", deg(40.0)), ("60 deg", deg(60.0)),
    ("FOV edge 60 deg + 1e-9 rad", deg(60.0) + 1e-9), ("-60 deg", deg(-60.0)),
    ("-(60 deg + 1e-9 rad)", -(deg(60.0) + 1e-9)), ("UV-EXACT v axis maximum asin v(60 deg, 75 deg)", None),
]
ETA_HATS = [-3.0, -2.0, -1.5, -0.5, 0.0, 0.25, 1.0, 1.9, 2.0, 2.5]


def hexd(x):
    return float(x).hex()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out")
    ap.add_argument("--scan", action="store_true")
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    pts = [(lab, xp if xp is not None else uv_v_max()) for lab, xp in POINTINGS]
    rows_p = []
    rows_r = []
    for lab, xp in pts:
        xpm = mp.mpf(xp)
        e0 = eta_mp(xpm, xpm)
        k0 = slope_mp(xpm, xpm)
        xlo = edge_mp(xpm, -1)
        xhi = edge_mp(xpm, +1)
        klo = slope_mp(xlo, xpm)
        khi = slope_mp(xhi, xpm)
        rows_p.append((lab, xp, e0, k0, xlo, klo, xhi, khi))
        print("x_p %-48s %.12f deg  eta(x_p) %.12e  slope %.9f  x_lo %.12f deg (%.9f)  x_hi %.12f deg (%.9f)"
              % (lab, math.degrees(xp), float(e0), float(k0), float(mp.degrees(xlo)), float(klo),
                 float(mp.degrees(xhi)), float(khi)))
        for t in ETA_HATS:
            xm, km = convert_mp(xpm, mp.mpf(t))
            rows_r.append((lab, xp, t, xm, km))
    if a.out:
        with open(a.out, "w", encoding="ascii", newline="\n") as f:
            f.write("// SPDX-License-Identifier: MIT\n")
            f.write("// CH06 6.8 calibrated conversion for the reference antenna. Angles are in radians,\n")
            f.write("// ratios are dimensionless and slopes are in inverse radians.\n")
            f.write("#pragma once\n#include <array>\nnamespace tvcal {\n")
            f.write("// x_p, eta(x_p; x_p), slope at x_p, x_lo (eta = -2), slope at x_lo, x_hi (eta = +2), slope at x_hi\n")
            f.write("struct Pointing { double xp, eta0, slope0, x_lo, slope_lo, x_hi, slope_hi; };\n")
            f.write("inline constexpr std::array<Pointing, %d> kPointings{{\n" % len(rows_p))
            for lab, xp, e0, k0, xlo, klo, xhi, khi in rows_p:
                f.write("    {%s, %s, %s, %s, %s, %s, %s},  // %s\n"
                        % (hexd(xp), hexd(e0), hexd(k0), hexd(xlo), hexd(klo), hexd(xhi), hexd(khi), lab))
            f.write("}};\n")
            f.write("// x_p, eta_hat, x_m, kappa (d eta / dx at x_m; the edge slope for |eta_hat| >= 2)\n")
            f.write("struct Conversion { double xp, eta_hat, xm, kappa; };\n")
            f.write("inline constexpr std::array<Conversion, %d> kConversions{{\n" % len(rows_r))
            for lab, xp, t, xm, km in rows_r:
                f.write("    {%s, %s, %s, %s},  // %s, eta_hat %r\n" % (hexd(xp), hexd(t), hexd(xm), hexd(km), lab, t))
            f.write("}};\n}  // namespace tvcal\n")
        print("wrote", a.out)
    if a.scan:
        n, best, best_ext, best_be, worst_s = scan()
        print("scan: %d pointing arguments from -64.2 deg to 64.2 deg in 0.01 deg steps, 4001 points each" % n)
        print("  smallest slope on [x_lo, x_hi]: %.6f rad^-1 at x_p = %.4f deg, x - x_p = %.6f deg"
              % (best[0], math.degrees(best[1]), math.degrees(best[2] - best[1])))
        print("  smallest slope on [x_lo, x_hi] for |x_p| <= 60 deg: %.6f rad^-1 at x_p = %.4f deg, x - x_p = %.6f deg"
              % (best_be[0], math.degrees(best_be[1]), math.degrees(best_be[2] - best_be[1])))
        print("  smallest slope on [x_lo - sq/4, x_hi + sq/4]: %.6f rad^-1 at x_p = %.4f deg, x - x_p = %.6f deg"
              % (best_ext[0], math.degrees(best_ext[1]), math.degrees(best_ext[2] - best_ext[1])))
        print("  smallest sum pattern S on the extended intervals: %.6f" % worst_s)
    return 0


if __name__ == "__main__":
    sys.exit(main())
