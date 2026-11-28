# SPDX-License-Identifier: MIT
"""CH04 checks for MDL-GEO-FOV-v1 and EQ-04-033.

Sections:
  1. CH04 4.5.5 [INFO]: lower elevation limit -45 deg of the angular field of view.
  2. EQ-04-033: range_rate on the zenith axis (TV-GEO-008 additional check).

binary64 code follows the CH04 operation order; mpmath (50 digits) is the oracle.
Inputs come from the CH04 text only.

Usage (from the repository root): python -I tools/python/ch04/tv_geo_fovcheck.py
"""
import math
import sys

import mpmath as mp

mp.mp.dps = 50
PI = 3.141592653589793
K = PI / 180.0                       # EQ-04-012
A = 6378137.0                        # const.wgs84.a_m
INVF = 298.257223563                 # const.wgs84.inv_f
F = 1.0 / INVF                       # EQ-04-001
E2 = F * (2.0 - F)
C = 299792458.0                      # const.c_mps
TAU_US = [1.35, 2.25, 4.05, 5.85, 11.70, 23.40, 46.8, 93.6]   # Blair tab. 2.2, microseconds
TAU = [t / 1e6 for t in TAU_US]      # radar.waveform.tau_e_s
TD = 1000 / 1e6                      # sec(radar.dwell_time_us)


def wrap(x):                         # EQ-04-011
    r = math.remainder(x, 2.0 * PI)
    return PI if r == -PI else r


def radii(phi):                      # EQ-04-002 (M, N)
    s = math.sin(phi)
    chi2 = 1.0 - E2 * s * s
    chi = math.sqrt(chi2)
    return (A * (1.0 - E2)) / (chi2 * chi), A / chi


def make_site(lat_deg, lon_deg, h, az_deg=0.0, tilt_deg=15.0):
    phi = lat_deg * K
    M, N = radii(phi)
    return {'phi': phi, 'lam': lon_deg * K, 'h': h, 'rg': math.sqrt(M * N),
            'az': az_deg * K, 'tilt': tilt_deg * K}


def range_window(tau):               # EQ-04-037, margin 0
    return (C * tau) * 0.5, (C * (TD - tau)) * 0.5


def enu_to_rbe(st, p):               # EQ-04-009
    x, y, z = p
    s2 = x * x + y * y
    rho = math.sqrt(s2)
    r = math.sqrt(s2 + z * z)
    if r < 1.0:
        raise ValueError('GEO_R_MIN')
    alpha = 0.0 if s2 == 0.0 else math.atan2(x, y)
    return r, wrap(alpha - st['az']), math.atan2(z, rho)


def rbe_to_enu(st, r, B, E):         # EQ-04-010
    al = B + st['az']
    return ((r * math.cos(E)) * math.sin(al), (r * math.cos(E)) * math.cos(al), r * math.sin(E))


def enu_to_sphere(st, p):            # EQ-04-023 (h_G, psi)
    x, y, z = p
    zc = z + (st['rg'] + st['h'])
    s2 = x * x + y * y
    return math.sqrt(s2 + zc * zc) - st['rg'], math.atan2(math.sqrt(s2), zc)


def horizon_angle(h, rad):           # EQ-04-029
    if h < 0.0:
        raise ValueError('GEO_HORIZON_H')
    return math.atan2(math.sqrt(h * (2.0 * rad + h)), rad)


def los_visible(st, p):              # EQ-04-030, SPHERICAL (kappa = 1)
    hG, psi = enu_to_sphere(st, p)
    if hG < 0.0:
        return False
    return (psi / 1.0) <= horizon_angle(st['h'], 1.0 * st['rg']) + horizon_angle(hG, 1.0 * st['rg'])


def fov_angle_inside(st, B, E):      # EQ-04-036
    lim = 60.0 * K
    return abs(B) <= (lim + 1e-9) and abs(E - st['tilt']) <= (lim + 1e-9)


def coverage(st, p, tau, m):         # EQ-04-038, 4.5.3
    x, y, z = p
    if math.sqrt((x * x + y * y) + z * z) < 1.0:
        return False, 'RANGE_WINDOW'
    r, B, E = enu_to_rbe(st, p)
    if not fov_angle_inside(st, B, E):
        return False, 'FOV_ANGLE'
    rmin, rmax = range_window(tau)
    if r < rmin + m or r > rmax - m:
        return False, 'RANGE_WINDOW'
    if not los_visible(st, p):
        return False, 'EARTH_BLOCK'
    return True, 'NONE'


def range_rate(p, v):                # EQ-04-033, first component only
    x, y, z = p
    vx, vy, vz = v
    r = math.sqrt((x * x + y * y) + z * z)
    if r < 1.0:
        raise ValueError('GEO_R_MIN')
    sv = x * vx + y * vy
    return (sv + z * vz) / r


def section(title):
    print('\n== ' + title + ' ==')


def main():
    sys.stdout.reconfigure(encoding='utf-8')

    # ------------------------------------------------------------------ 1. 4.5.5 [INFO]
    section('4.5.5 [INFO] lower elevation limit -45 deg')
    st0 = make_site(0.0, 0.0, 0.0)
    rg0 = st0['rg']
    RG = mp.mpf(rg0)
    for r in [range_window(TAU[0])[1], 286000.0]:
        print('h_s=0: h_G >= 0 gives sin E >= -r/(2 R_G); r=%.1f -> E >= %.4f deg' % (
            r, math.degrees(math.asin(-r / (2.0 * rg0)))))
    print('E = -45 deg needs r >= sqrt(2) R_G = %.1f m' % (math.sqrt(2.0) * rg0))
    for label, rlo in [('wf1', range_window(TAU[0])[0]), ('wf8', range_window(TAU[7])[0])]:
        rl = mp.mpf(rlo)
        se = -mp.sin(mp.pi / 4)
        hs0 = mp.findroot(lambda hs: mp.sqrt(rl ** 2 + 2 * rl * se * (RG + hs) + (RG + hs) ** 2) - RG,
                          rl * mp.sin(mp.pi / 4))
        print('%s: r_lo=%.4f m, site height where h_G(r_lo, E=-45 deg) = 0: %s m' % (label, rlo, mp.nstr(hs0, 10)))
    st = make_site(0.0, 0.0, 1000.0)
    p = rbe_to_enu(st, 1000.0, 0.0, -60.0 * K)
    print('h_s=1000 wf1 r=1000 B=0 E=-60: h_G=%.4f LOS=%s coverage=%s' % (
        enu_to_sphere(st, p)[0], los_visible(st, p), coverage(st, p, TAU[0], 0.0)))
    for hs in [143.2, 143.0]:
        st = make_site(0.0, 0.0, hs)
        p = rbe_to_enu(st, range_window(TAU[0])[0] + 0.01, 0.0, -44.999 * K)
        print('h_s=%g wf1 r=R_min+0.01 B=0 E=-44.999: h_G=%.5f coverage=%s' % (
            hs, enu_to_sphere(st, p)[0], coverage(st, p, TAU[0], 0.0)))

    # ------------------------------------------------------------------ 2. EQ-04-033
    section('EQ-04-033 range rate')
    pz, vz = (0.0, 0.0, 5000.0), (10.0, 0.0, -100.0)
    print('zenith range_rate = %r' % range_rate(pz, vz))


if __name__ == '__main__':
    main()
