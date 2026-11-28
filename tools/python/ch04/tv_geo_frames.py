# SPDX-License-Identifier: MIT
# tv_geo_frames.py -- test vectors for CH04 frames (LLA/ECEF/ENU/BE/FACE/UV, Jacobians).
# Oracle: mpmath at 60 digits (independent of binary64 formulas).
import sys, math, json
sys.dont_write_bytecode = True  # no __pycache__ under tools/ (appendix F F.4.6)
sys.path.insert(0, __import__('os').path.dirname(__import__('os').path.abspath(__file__)))
import geo_lib as g
import mpmath as mp

mp.mp.dps = 60
A = mp.mpf(6378137)
F = 1 / mp.mpf('298.257223563')
E2 = F * (2 - F)


def lla2ecef_mp(phi, lam, h):
    phi, lam, h = mp.mpf(phi), mp.mpf(lam), mp.mpf(h)
    N = A / mp.sqrt(1 - E2 * mp.sin(phi) ** 2)
    return ((N + h) * mp.cos(phi) * mp.cos(lam), (N + h) * mp.cos(phi) * mp.sin(lam),
            (N * (1 - E2) + h) * mp.sin(phi))


def ecef2lla_mp(X, Y, Z):
    X, Y, Z = mp.mpf(X), mp.mpf(Y), mp.mpf(Z)
    p = mp.sqrt(X * X + Y * Y)
    lam = mp.atan2(Y, X)
    phi = mp.atan2(Z, p * (1 - E2))
    for _ in range(200):
        N = A / mp.sqrt(1 - E2 * mp.sin(phi) ** 2)
        phin = mp.atan2(Z + E2 * N * mp.sin(phi), p)
        if abs(phin - phi) < mp.mpf(10) ** -50:
            phi = phin
            break
        phi = phin
    N = A / mp.sqrt(1 - E2 * mp.sin(phi) ** 2)
    # robust height
    if abs(mp.cos(phi)) > mp.mpf('0.5'):
        h = p / mp.cos(phi) - N
    else:
        h = Z / mp.sin(phi) - N * (1 - E2)
    return phi, lam, h


out = {}
print('derived constants: e2 =', repr(g.E2), ' b =', repr(g.B_AX))

# ---- TV: LLA -> ECEF ----
pts = [(0.0, 0.0, 0.0), (90.0, 0.0, 0.0), (37.0, 127.0, 100.0), (-33.5, -70.25, 2500.0),
       (60.0, 10.0, 30000.0), (45.0, 179.999, -100.0), (0.0, 90.0, 1.0e6)]
print('\n== LLA -> ECEF (binary64 vs mp) ==')
maxerr = 0
for (la, lo, h) in pts:
    pe = g.lla2ecef(la * g.D2R, lo * g.D2R, h)
    pm = lla2ecef_mp(mp.radians(la), mp.radians(lo), h)
    err = max(abs(float(pe[i] - pm[i])) for i in range(3))
    maxerr = max(maxerr, err)
    print(f'({la:9.4f},{lo:10.4f},{h:9.1f}) -> X={float(pm[0]):.6f} Y={float(pm[1]):.6f} Z={float(pm[2]):.6f}  |err|={err:.2e}')
print('max abs err', maxerr)

# ---- TV: ECEF -> LLA (Vermeille) ----
print('\n== ECEF -> LLA (Vermeille binary64) vs mp oracle ==')
maxdphi = maxdh = 0
import random
rnd = random.Random(20261023)
worst = None
for i in range(200000):
    la = rnd.uniform(-90, 90); lo = rnd.uniform(-180, 180)
    h = rnd.choice([rnd.uniform(-10000, 0), rnd.uniform(0, 50000), rnd.uniform(5e4, 1.5e6)])
    pe = g.lla2ecef(la * g.D2R, lo * g.D2R, h)
    phi, lam, hh, r = g.ecef2lla_vermeille(*pe)
    # round trip error (binary64 vs exact input)
    dphi = abs(phi - la * g.D2R)
    dh = abs(hh - h)
    # horizontal error in metres approx
    ep = dphi * 6.4e6
    if ep > maxdphi: maxdphi = ep
    if dh > maxdh: maxdh = dh; worst = (la, lo, h)
print(f'round trip over 2e5 random pts (h in [-1e4, 1.5e6] m): max lat err*6.4e6 = {maxdphi:.3e} m, max |dh| = {maxdh:.3e} m at {worst}')

ecef_cases = [(6378137.0, 0.0, 0.0), (0.0, 0.0, 6356752.314245179), (4000000.0, 3000000.0, 3500000.0),
              (-2500000.5, -4500000.25, -3700000.75), (1000.0, 0.0, 6357000.0), (7000000.0, -500000.0, 100000.0)]
for X, Y, Z in ecef_cases:
    phi, lam, hh, r = g.ecef2lla_vermeille(X, Y, Z)
    pm = ecef2lla_mp(X, Y, Z)
    print(f'ECEF ({X},{Y},{Z}) -> phi={float(mp.degrees(pm[0])):.12f} deg lam={float(mp.degrees(pm[1])):.12f} deg h={float(pm[2]):.6f} m'
          f' | vermeille dphi={abs(phi-float(pm[0])):.2e} rad dh={abs(hh-float(pm[2])):.2e} m r_aux={r:.6e}')

# domain: Vermeille r=(p+q-e^4)/6 sign. find distance from center where r<=0
# r = 0 when p + q = e^4, i.e. (x^2+y^2)/a^2 + (1-e2) z^2/a^2 = e4
print('\nVermeille r<=0 region: equatorial radius', g.A * g.E2, 'm ; polar', g.A * g.E2 / math.sqrt(1 - g.E2), 'm')

# ---- TV: ECEF <-> ENU ----
print('\n== ECEF -> ENU ==')
site = (37.0 * g.D2R, 127.0 * g.D2R, 50.0)
ps = g.lla2ecef(*site)
print('site ECEF', ps)
tgt_lla = (37.5 * g.D2R, 127.8 * g.D2R, 9000.0)
pt = g.lla2ecef(*tgt_lla)
pn = g.ecef2enu(pt, site)
# mp oracle
psm = lla2ecef_mp(mp.radians(37), mp.radians(127), 50)
ptm = lla2ecef_mp(mp.radians(mp.mpf('37.5')), mp.radians(mp.mpf('127.8')), 9000)
phi, lam = mp.radians(37), mp.radians(127)
Rm = [[-mp.sin(lam), mp.cos(lam), 0], [-mp.sin(phi) * mp.cos(lam), -mp.sin(phi) * mp.sin(lam), mp.cos(phi)],
      [mp.cos(phi) * mp.cos(lam), mp.cos(phi) * mp.sin(lam), mp.sin(phi)]]
d = [ptm[i] - psm[i] for i in range(3)]
pnm = [sum(Rm[i][j] * d[j] for j in range(3)) for i in range(3)]
print('target ENU', [f'{float(v):.6f}' for v in pnm], ' binary64 err', max(abs(pn[i] - float(pnm[i])) for i in range(3)))
back = g.enu2ecef(pn, site)
print('ENU->ECEF round trip err', max(abs(back[i] - pt[i]) for i in range(3)))
# ENU of site's own ellipsoid foot point
foot = g.lla2ecef(site[0], site[1], 0.0)
print('ENU of ellipsoid foot point', g.ecef2enu(foot, site))

# standard site lat 0 lon 0 h 0
site0 = (0.0, 0.0, 0.0)
pt0 = g.lla2ecef(0.0, 1.0 * g.D2R, 0.0)
print('site(0,0,0): target (0,1deg,0) ENU', g.ecef2enu(pt0, site0))
pt0b = g.lla2ecef(1.0 * g.D2R, 0.0, 0.0)
print('site(0,0,0): target (1deg,0,0) ENU', g.ecef2enu(pt0b, site0))

# ---- TV: ENU <-> BE ----
print('\n== ENU <-> BE ==')
cases = [((30000.0, 80000.0, 5000.0), 0.0), ((-60000.0, 50000.0, 12000.0), 0.0),
         ((30000.0, 80000.0, 5000.0), 30.0 * g.D2R), ((10.0, -100000.0, 2000.0), 170.0 * g.D2R),
         ((0.0, 100000.0, 0.0), 0.0)]
for p, af in cases:
    r, B, E = g.enu2be(p, af)
    q = g.be2enu(r, B, E, af)
    print(f'p={p} af={g.deg(af):.1f}deg -> r={r:.6f} B={B:.15f} rad ({g.deg(B):.12f} deg) E={E:.15f} rad ({g.deg(E):.12f} deg); roundtrip err {max(abs(q[i]-p[i]) for i in range(3)):.2e} m')

# ---- TV: FACE / UV ----
print('\n== FACE / UV ==')
eb = 15.0 * g.D2R
for (Bd, Ed) in [(60.0, 15.0), (0.0, 15.0), (0.0, 0.0), (60.0, 0.0), (-60.0, 75.0), (60.0, -45.0), (30.0, 40.0), (-45.0, 10.0)]:
    u, v, w = g.be2uvw(Bd * g.D2R, Ed * g.D2R, eb)
    B2, E2_, w2 = g.uv2be(u, v, eb)
    th0 = math.degrees(math.acos(w))
    print(f'B={Bd:6.1f} E={Ed:6.1f}: u={u:.12f} v={v:.12f} w={w:.12f} theta0={th0:.6f} deg; sinB={math.sin(Bd*g.D2R):.6f} sin(E-eb)={math.sin((Ed-15)*g.D2R):.6f}; back err {abs(B2-Bd*g.D2R):.1e},{abs(E2_-Ed*g.D2R):.1e}')
# consistency: FACE via rotation matrix
p = g.be2enu(100000.0, 60 * g.D2R, 15 * g.D2R, 0.0)
pf = g.enu2face(p, 0.0, eb)
print('FACE of (r=100km,B=60,E=15):', pf, ' uvw', g.face2uvw(pf))
p = g.be2enu(100000.0, 20 * g.D2R, 30 * g.D2R, 40 * g.D2R)
pf = g.enu2face(p, 40 * g.D2R, eb)
print('alpha_f=40deg: ENU', p, ' FACE', pf, ' uvw', g.face2uvw(pf), ' be2uvw', g.be2uvw(20 * g.D2R, 30 * g.D2R, eb))

# corner of FOV box: max off-normal angle
best = (0, None)
for Bd in [i * 0.5 for i in range(-120, 121)]:
    for Ed in [j * 0.5 for j in range(-90, 151)]:
        u, v, w = g.be2uvw(Bd * g.D2R, Ed * g.D2R, eb)
        th = math.degrees(math.acos(max(-1, min(1, w))))
        if th > best[0]:
            best = (th, (Bd, Ed))
print('max theta0 over FOV box', best)
best = (0, None)
for Bd in [i * 0.5 for i in range(-120, 121)]:
    for Ed in [j * 0.5 for j in range(0, 151)]:
        u, v, w = g.be2uvw(Bd * g.D2R, Ed * g.D2R, eb)
        th = math.degrees(math.acos(max(-1, min(1, w))))
        if th > best[0]:
            best = (th, (Bd, Ed))
print('max theta0 over FOV box with E>=0', best)

# ---- Jacobians vs numerical ----
print('\n== Jacobians ==')
def numjac(fun, x, hs):
    J = []
    f0 = fun(x)
    m = len(f0)
    cols = []
    for j in range(len(x)):
        xp = list(x); xm = list(x)
        xp[j] += hs[j]; xm[j] -= hs[j]
        fp = fun(xp); fm = fun(xm)
        cols.append([(fp[i] - fm[i]) / (2 * hs[j]) for i in range(m)])
    return [[cols[j][i] for j in range(len(x))] for i in range(m)]

def relerr(Ja, Jn):
    num = max(abs(Ja[i][j] - Jn[i][j]) for i in range(len(Ja)) for j in range(len(Ja[0])))
    den = max(abs(Ja[i][j]) for i in range(len(Ja)) for j in range(len(Ja[0])))
    return num / den

for p in [(30000.0, 80000.0, 5000.0), (-60000.0, 50000.0, 12000.0), (5000.0, 20000.0, 70000.0)]:
    Ja = g.jac_be_wrt_enu(p)
    Jn = numjac(lambda q: g.enu2be(q, 0.0), list(p), [1.0, 1.0, 1.0])
    print('p', p, 'J =', [[f'{v:.12e}' for v in row] for row in Ja], ' rel err', f'{relerr(Ja, Jn):.2e}')
for (r, Bd, Ed, af) in [(90000.0, 20.0, 3.0, 0.0), (50000.0, -55.0, 60.0, 30.0)]:
    Ja = g.jac_enu_wrt_be(r, Bd * g.D2R, Ed * g.D2R, af * g.D2R)
    Jn = numjac(lambda q: g.be2enu(q[0], q[1], q[2], af * g.D2R), [r, Bd * g.D2R, Ed * g.D2R], [1.0, 1e-7, 1e-7])
    print('rBE', (r, Bd, Ed, af), 'J =', [[f'{v:.12e}' for v in row] for row in Ja], ' rel err', f'{relerr(Ja, Jn):.2e}')
# rates
p = (30000.0, 80000.0, 5000.0); v = (-200.0, -250.0, 10.0)
ra = g.rates(p, v)
dt = 1e-3
pp = [p[i] + v[i] * dt for i in range(3)]; pm_ = [p[i] - v[i] * dt for i in range(3)]
bp = g.enu2be(pp, 0.0); bm = g.enu2be(pm_, 0.0)
rn = [(bp[i] - bm[i]) / (2 * dt) for i in range(3)]
print('rates', ra, ' numeric', rn)
# UV jacobian
for (u, v, af) in [(0.3, 0.1, 0.0), (-0.6, 0.5, 25 * g.D2R)]:
    Ja = g.jac_be_wrt_uv(u, v, af, eb)
    def f(q):
        B, E, w = g.uv2be(q[0], q[1], eb)
        return (g.wrap_pi(B), E)
    # uv2be returns B relative to face normal azimuth; jac computed via ENU incl. alpha_f -> B = az - af => same
    Jn = numjac(f, [u, v], [1e-7, 1e-7])
    print('uv', (u, v, g.deg(af)), 'J =', [[f'{x:.12e}' for x in row] for row in Ja], ' rel err', f'{relerr(Ja, Jn):.2e}')

# wrap
print('\nwrap tests', g.wrap_pi(math.pi), g.wrap_pi(-math.pi), g.wrap_pi(3 * math.pi), g.wrap_pi(-190 * g.D2R), g.deg(g.wrap_pi(-190 * g.D2R)))
print('python version', sys.version)
