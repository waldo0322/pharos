# SPDX-License-Identifier: MIT
# tv_geo_checks.py -- CH04 [D] values and additional test-vector checks.
# binary64 implementation written from the CH04 text (operation order as specified),
# 50-digit mpmath oracle where marked. INF-RNG-v1 from tools/python/ch03/tv_rng.py.
import sys, os, math
sys.dont_write_bytecode = True  # no __pycache__ under tools/ (appendix F F.4.6)
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'ch03'))
import io, contextlib
with contextlib.redirect_stdout(io.StringIO()):
    import tv_rng   # INF-RNG-v1 reference implementation (CH03); the import prints nothing
import mpmath as mp
mp.mp.dps = 50

PI_D = 3.141592653589793
K = PI_D / 180.0
C = 299792458.0
A = 6378137.0
INV_F = 298.257223563
OM = 7.292115e-5
F = 1.0 / INV_F
E2 = F * (2.0 - F)
G0 = 9.80665

def wrap(x):
    r = math.remainder(x, 2.0 * PI_D)
    return PI_D if r == -PI_D else r

def NM(phi):
    s = math.sin(phi)
    chi2 = 1.0 - E2 * s * s
    chi = math.sqrt(chi2)
    return A / chi, (A * (1.0 - E2)) / (chi2 * chi)

def lla2ecef(phi, lam, h):
    N, _ = NM(phi)
    return (((N + h) * math.cos(phi)) * math.cos(lam), ((N + h) * math.cos(phi)) * math.sin(lam),
            (N * (1.0 - E2) + h) * math.sin(phi))

def ecef2lla(X, Y, Z):
    a2 = A * A; e4 = E2 * E2
    pV = (X * X + Y * Y) / a2
    qV = ((1.0 - E2) * Z * Z) / a2
    rV = (pV + qV - e4) / 6.0
    if rV <= 0.0: raise ValueError('GEO_ECEF_CORE')
    sV = (e4 * pV * qV) / (4.0 * rV * rV * rV)
    tV = math.cbrt(1.0 + sV + math.sqrt(sV * (2.0 + sV)))
    uV = rV * (1.0 + tV + 1.0 / tV)
    vV = math.sqrt(uV * uV + e4 * qV)
    wV = (E2 * (uV + vV - qV)) / (2.0 * vV)
    kV = math.sqrt(uV + vV + wV * wV) - wV
    rho = math.sqrt(X * X + Y * Y)
    D = (kV * rho) / (kV + E2)
    S = math.sqrt(D * D + Z * Z)
    lat = 2.0 * math.atan2(Z, D + S)
    lon = 0.0 if (X == 0.0 and Y == 0.0) else wrap(math.atan2(Y, X))
    h = ((kV + E2 - 1.0) / kV) * S
    return lat, lon, h

def REN(phi, lam):
    sp, cp, sl, cl = math.sin(phi), math.cos(phi), math.sin(lam), math.cos(lam)
    return [[-sl, cl, 0.0], [-sp * cl, -sp * sl, cp], [cp * cl, cp * sl, sp]]

def mv(M, v):
    return [(M[i][0] * v[0] + M[i][1] * v[1]) + M[i][2] * v[2] for i in range(3)]

def mtv(M, v):
    return [(M[0][j] * v[0] + M[1][j] * v[1]) + M[2][j] * v[2] for j in range(3)]

class Site:
    def __init__(s, lat, lon, h, faz=0.0, tilt=15.0):
        s.phi, s.lam, s.h = lat * K, lon * K, h
        s.af, s.eb = faz * K, tilt * K
        s.P = lla2ecef(s.phi, s.lam, s.h)
        s.R = REN(s.phi, s.lam)
        N, M = NM(s.phi)
        s.RG = math.sqrt(M * N)

def enu2ecef(s, p):
    q = mtv(s.R, p); return [s.P[0] + q[0], s.P[1] + q[1], s.P[2] + q[2]]

def enu2rbe(s, p):
    x, y, z = p
    s2 = x * x + y * y; rho = math.sqrt(s2); r = math.sqrt(s2 + z * z)
    if r < 1.0: raise ValueError('GEO_R_MIN')
    alpha = 0.0 if s2 == 0.0 else math.atan2(x, y)
    return r, wrap(alpha - s.af), math.atan2(z, rho)

def rbe2enu(s, r, B, E):
    al = B + s.af
    return [(r * math.cos(E)) * math.sin(al), (r * math.cos(E)) * math.cos(al), r * math.sin(E)]

def sphere(s, p):
    x, y, z = p
    zc = z + (s.RG + s.h); s2 = x * x + y * y; nq = math.sqrt(s2 + zc * zc)
    return nq - s.RG, math.atan2(math.sqrt(s2), zc), [x / nq, y / nq, zc / nq]

def sphere2enu(s, sarc, alpha, h):
    psi = sarc / s.RG; R = s.RG + h
    return [R * math.sin(psi) * math.sin(alpha), R * math.sin(psi) * math.cos(alpha), R * math.cos(psi) - (s.RG + s.h)]

def hz(h, rho):
    return math.atan2(math.sqrt(h * (2.0 * rho + h)), rho)

def los(s, p, var='SPHERICAL', dndh=-3.9e-8):
    if var == 'NONE': return True
    hG, psi, _ = sphere(s, p)
    if hG < 0.0: return False
    kap = 1.0 if var == 'SPHERICAL' else 1.0 / (1.0 + s.RG * dndh)
    rho = kap * s.RG
    return (psi / kap) <= hz(s.h, rho) + hz(hG, rho)

def fov(s, B, E, bmax=60 * K, ebmax=60 * K, eps=1e-9):
    return abs(B) <= (bmax + eps) and abs(E - s.eb) <= (ebmax + eps)

def coverage(s, p, tau, m, var='SPHERICAL', td=1000 / 1e6):
    x, y, z = p
    if math.sqrt((x * x + y * y) + z * z) < 1.0:
        return False, 'RANGE_WINDOW'
    r, B, E = enu2rbe(s, p)
    if not fov(s, B, E): return False, 'FOV_ANGLE'
    rmin = (C * tau) * 0.5; rmax = (C * (td - tau)) * 0.5
    if r < rmin + m or r > rmax - m: return False, 'RANGE_WINDOW'
    if not los(s, p, var): return False, 'EARTH_BLOCK'
    return True, 'NONE'

def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]

print('== A. LLA-ECEF-LLA round trip, INF-RNG-v1 key derive_key(20261023, 0, 99, 4003, 0) ==')
st = tv_rng.Stream(tv_rng.derive_key(20261023, 0, 99, 4003, 0))
HB = [(-1.0e4, 0.0), (0.0, 5.0e4), (5.0e4, 1.5e6)]
mh = mphi = mlam = 0.0; worst = None
for n in range(200000):
    phi = st.uniform(-PI_D / 2.0, PI_D / 2.0)
    lam = st.uniform(-PI_D, PI_D)
    k = st.uniform_int(0, 2)
    h = st.uniform(HB[k][0], HB[k][1])
    X = lla2ecef(phi, lam, h)
    p2, l2, h2 = ecef2lla(*X)
    dh = abs(h2 - h); dp = abs(p2 - phi) * A; dl = abs(wrap(l2 - lam)) * A * math.cos(phi)
    if dh > mh: mh = dh
    if dp > mphi: mphi = dp
    if dl > mlam: mlam = dl
    if n < 2: print('  first draws', n, repr(phi), repr(lam), k, repr(h))
print('  max |dh| = %.3e m, max a|dphi| = %.3e m, max a cos(phi)|dlam| = %.3e m, draws = %d' % (mh, mphi, mlam, st.draws))

print('\n== B. EQ-04-043 ==')
for v in [251.0, 457.0, 2000.0, 3000.0, 4734.0]:
    a = 2.0 * OM * v
    print('  v=%6.0f  2wv=%.6f  T2=%.6f  T4=%.6f  1ms move=%.4f  a/g0=%.4f' % (v, a, 0.5 * a * 4, 0.5 * a * 16, v * 1e-3, a / G0))
print('  w^2 a = %.6f m/s^2 (%.4f%% of g0)' % (OM * OM * A, 100 * OM * OM * A / G0))

print('\n== C. TV-GEO-011 recompute ==')
s0 = Site(0, 0, 0); s10 = Site(0, 0, 10)
for (st_, hG, sarc) in [(s0, 100, 35555.768), (s0, 100, 35755.768), (s0, 100, 41014.646), (s0, 100, 41214.646),
                        (s0, 1000, 112646.788), (s0, 1000, 112846.788), (s0, 1000, 129910.160), (s0, 1000, 130110.160),
                        (s10, 100, 46831.178), (s10, 100, 47031.178), (s10, 100, 54016.297), (s10, 100, 54216.297),
                        (s10, 1000, 123922.198), (s10, 1000, 124122.198), (s10, 1000, 142911.810), (s10, 1000, 143111.810)]:
    p = sphere2enu(st_, sarc, 30 * K, hG)
    print('  hs=%2g hG=%5g s=%11.3f ENU=(%.5f, %.5f, %.5f) SPH=%s EFF=%s' % (st_.h, hG, sarc, p[0], p[1], p[2],
          'T' if los(st_, p) else 'F', 'T' if los(st_, p, 'EFFECTIVE-EARTH') else 'F'))
p = sphere2enu(s10, 47031.178, 30 * K, 100)
mpx = (mp.mpf(s10.RG) + 100) * mp.sin(mp.mpf(47031.178) / mp.mpf(s10.RG)) * mp.sin(mp.mpf(30 * K))
print('  row 10 x binary64 %.7f mp %s' % (p[0], mp.nstr(mpx, 13)))

print('\n== D. TV-GEO-022 (EQ-04-023, EQ-04-025) ==')
for args, p in [((37, 127, 50), (80000.0, 60000.0, 3000.0)), ((60, 0, 0), (0.0, 135000.0, 0.0)), ((60, 0, 0), (-100000.0, -50000.0, 10000.0))]:
    s = Site(*args)
    hG, psi, u = sphere(s, p)
    kh = [0.0, math.cos(s.phi), math.sin(s.phi)]
    c = cross(kh, u); cn = math.sqrt((c[0] * c[0] + c[1] * c[1]) + c[2] * c[2])
    e = [ci / cn for ci in c]; nn = cross(u, e)
    RG = mp.mpf(s.RG); hs = mp.mpf(s.h); x, y, z = [mp.mpf(v) for v in p]
    zc = z + (RG + hs); nq = mp.sqrt(x * x + y * y + zc * zc)
    uo = [x / nq, y / nq, zc / nq]
    ko = [mp.mpf(0), mp.cos(mp.mpf(s.phi)), mp.sin(mp.mpf(s.phi))]
    co = [ko[1] * uo[2] - ko[2] * uo[1], ko[2] * uo[0] - ko[0] * uo[2], ko[0] * uo[1] - ko[1] * uo[0]]
    con = mp.sqrt(sum(t * t for t in co)); eo = [t / con for t in co]
    no = [uo[1] * eo[2] - uo[2] * eo[1], uo[2] * eo[0] - uo[0] * eo[2], uo[0] * eo[1] - uo[1] * eo[0]]
    print('  site', args, 'p', p)
    print('    hG=%.6f (mp %s) psi=%.12e (mp %s) |kxu|=%.6f' % (hG, mp.nstr(nq - RG, 12), psi, mp.nstr(mp.atan2(mp.sqrt(x * x + y * y), zc), 13), cn))
    print('    e=(%.12f, %.12f, %.12f) mp (%s)' % (e[0], e[1], e[2], ', '.join(mp.nstr(t, 12) for t in eo)))
    print('    n=(%.12f, %.12f, %.12f) mp (%s)' % (nn[0], nn[1], nn[2], ', '.join(mp.nstr(t, 12) for t in no)))
    print('    max diff e %.1e n %.1e' % (max(abs(e[i] - float(eo[i])) for i in range(3)), max(abs(nn[i] - float(no[i])) for i in range(3))))

print('\n== E. TV-GEO-023 coverage token order (site 0,0,0, wf8, m=0) ==')
tau8 = 93.6 / 1e6
for (r, Bd, Ed) in [(100000.0, 70.0, 5.0), (140000.0, 0.0, -1.0), (100000.0, 0.0, -1.0), (100000.0, 0.0, 1.0), (10000.0, 0.0, 5.0)]:
    p = rbe2enu(s0, r, Bd * K, Ed * K)
    hG, _, _ = sphere(s0, p)
    print('  (%g, %g, %g) ENU=(%.6f, %.6f, %.6f) hG=%.3f ->' % (r, Bd, Ed, p[0], p[1], p[2], hG), coverage(s0, p, tau8, 0.0))
print('  ENU (0.3, 0.4, 0) ->', coverage(s0, [0.3, 0.4, 0.0], tau8, 0.0))

print('\n== H. cos E factor ==')
for E in (10, 20, 28.1, 30, 34.2, 60, 75):
    print('  E=%5.1f cosE=%.4f' % (E, math.cos(E * K)))

print('\n== I. horizon arc (hs=0, lat 0) ==')
s = s0; ke = 1.0 / (1.0 + s.RG * -3.9e-8)
for h in (790.0, 1000.0, 1260.0, 3000.0):
    print('  h=%6g SPH %.4f km EFF %.4f km' % (h, s.RG * hz(h, s.RG) / 1e3, ke * s.RG * hz(h, ke * s.RG) / 1e3))
for rho, name in ((s.RG, 'SPH'), (ke * s.RG, 'EFF')):
    lo_, hi_ = 0.0, 5000.0
    for _ in range(200):
        mid = 0.5 * (lo_ + hi_)
        if rho * hz(mid, rho) < 135000.0: lo_ = mid
        else: hi_ = mid
    print('  height whose horizon arc is 135 km (%s): %.1f m' % (name, lo_))
# standard generator: min spawn elevation 0.5 deg at slant up to 135 km -> visible?
for Ed in (0.5,):
    for r in (20000.0, 100000.0, 135000.0):
        p = rbe2enu(s0, r, 0.0, Ed * K)
        print('  E=0.5 r=%g hG=%.1f SPH %s EFF %s' % (r, sphere(s0, p)[0], los(s0, p), los(s0, p, 'EFFECTIVE-EARTH')))

print('\n== J. UV clamp before EQ-04-016 ==')
st = tv_rng.Stream(tv_rng.derive_key(1, 0, 99, 4999, 0))
def clamp_fail(R2, rad_lo, rad_hi, n=200000):
    bad = 0
    for _ in range(n):
        th = st.uniform(-PI_D, PI_D); rad = st.uniform(rad_lo, rad_hi)
        u = rad * math.cos(th); v = rad * math.sin(th)
        sc = math.sqrt(R2 / (u * u + v * v)); u = u * sc; v = v * sc
        if (1.0 - u * u) - v * v < 1e-12: bad += 1
    return bad / n
print('  radius^2 1-1e-12, start radius exactly sqrt(1-1e-12): fail %.3f' % clamp_fail(1.0 - 1e-12, math.sqrt(1.0 - 1e-12), math.sqrt(1.0 - 1e-12)))
print('  radius^2 1-1e-12, start radius in [0.999999, 1.0]: fail %.3f' % clamp_fail(1.0 - 1e-12, 0.999999, 1.0))
print('  radius^2 1-1e-12, start radius in [1.0, 1.2]: fail %.3f' % clamp_fail(1.0 - 1e-12, 1.0, 1.2))
print('  radius^2 1-2e-12, start radius exactly sqrt(1-1e-12): fail %.5f' % clamp_fail(1.0 - 2e-12, math.sqrt(1.0 - 1e-12), math.sqrt(1.0 - 1e-12)))
print('  radius^2 1-2e-12, start radius in [0.999999, 1.0]: fail %.5f' % clamp_fail(1.0 - 2e-12, 0.999999, 1.0))
print('  radius^2 1-2e-12, start radius in [1.0, 1.2]: fail %.5f' % clamp_fail(1.0 - 2e-12, 1.0, 1.2))

print('\n== K. third echo SNR, 1 m2, wf8 ==')
print('  c td = %.1f m; SNR = %.2f dB' % (C * 1e-3, 17.3 - 40 * math.log10(C * 1e-3 / 100000.0)))

print('\n== L. zenith signed zeros, EQ-04-009 with the s2 == 0 rule ==')
for p in [(0.0, 0.0, 5000.0), (-0.0, -0.0, 5000.0), (0.0, -0.0, 5000.0), (-0.0, 0.0, 5000.0)]:
    x, y, z = p
    print('  ', p, 'atan2(x,y)=%r' % math.atan2(x, y), 'rule ->', enu2rbe(s0, p))

print('\n== N. |h - hG| at arc 135 km and 286 km ==')
for lat in (0.0, 37.0, 60.0):
    s = Site(lat, 0.0, 0.0)
    for sarc in (135000.0, 286000.0):
        mx = 0.0
        for az in range(0, 360, 5):
            for hG in (0.0, 1e4, 3e4, 1e5):
                p = sphere2enu(s, sarc, az * K, hG)
                h = ecef2lla(*enu2ecef(s, p))[2]
                mx = max(mx, abs(h - hG))
        print('  lat %g s=%g km max|h-hG| = %.2f m' % (lat, sarc / 1e3, mx))

print('\n== O. propagation, aberration ==')
print('  R/c at 135865.942 m = %.4f ms; v R/c (4734) = %.3f m; v/c = %.3e' % (135865.942 / C * 1e3, 4734 * 135865.942 / C, 4734 / C))

print('\n== P. narrowest window ==')
for tau_us in (1.35, 93.6):
    t = tau_us / 1e6
    print('  tau %g us width %.1f m' % (tau_us, (C * (1e-3 - t)) * 0.5 - (C * t) * 0.5))

print('\n== Q. Blair fig. 4.4 reading ==')
for (X, Y) in ((30.5, 9.5), (21.0, 31.5)):
    print('  (%g, %g): from X %.1f deg, from Y %.1f deg' % (X, Y, math.degrees(math.atan2(Y, X)), math.degrees(math.atan2(X, Y))))

print('\n== R. max aircraft elevation of the standard generator (slant 20 km, hG 4570 m, site 0,0,0) ==')
lo_, hi_ = 0.0, 0.5
for _ in range(200):
    mid = 0.5 * (lo_ + hi_)
    p = rbe2enu(s0, 20000.0, 0.0, mid)
    if sphere(s0, p)[0] < 4570.0: lo_ = mid
    else: hi_ = mid
print('  E = %.3f deg, 1 - cos E = %.4f' % (math.degrees(lo_), 1.0 - math.cos(lo_)))
print('  1 - cos 10 deg = %.4f' % (1.0 - math.cos(10 * K)))
