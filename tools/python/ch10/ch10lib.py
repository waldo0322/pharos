# SPDX-License-Identifier: MIT
# ch10lib.py -- reference helpers for CH10 test vectors (scenario specification).
# Independent re-implementation of the pieces of CH03/CH04/CH05/CH06 that CH10 calls:
# INF-RNG-v1 keyed streams, WGS-84 Gaussian curvature sphere, ENU<->BE, coverage,
# Blair link SNR, SW3 single-dwell Pd, Blair axis pattern and one-way beamwidth.
# Run as a script (python -I tools/python/ch10/ch10lib.py) it prints the reference values that CH10 10.9.1 lists.
import math

# ---------------- INF-RNG-v1 (CH03 3.5) ----------------
M64 = (1 << 64) - 1
GAMMA = 0x9E3779B97F4A7C15

def mix64(z):
    z &= M64
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & M64
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & M64
    return z ^ (z >> 31)

def derive_key(master, run, purpose, entity, index):
    h = mix64((master + GAMMA) & M64)
    h = mix64(h ^ ((run + GAMMA) & M64))
    h = mix64(h ^ ((purpose + 2 * GAMMA) & M64))
    h = mix64(h ^ ((entity + 3 * GAMMA) & M64))
    h = mix64(h ^ ((index + 4 * GAMMA) & M64))
    return h

class Stream:
    def __init__(self, key):
        self.s = key & M64
        self.draws = 0
    def next(self):
        self.draws += 1
        self.s = (self.s + GAMMA) & M64
        return mix64(self.s)
    def uniform01(self):
        return float(self.next() >> 11) * float.fromhex('0x1p-53')

def stream(master, run, purpose, entity, index):
    return Stream(derive_key(master, run, purpose, entity, index))

# ---------------- constants (00 0.8a) ----------------
C = 299792458.0
G0 = 9.80665
WGS_A = 6378137.0
WGS_INVF = 298.257223563
DEG = math.pi / 180.0

def deg2rad(d):
    return d * DEG

def wgs_e2():
    f = 1.0 / WGS_INVF
    return f * (2.0 - f)

def gauss_radius(lat_rad):
    e2 = wgs_e2()
    s = math.sin(lat_rad)
    chi = math.sqrt(1.0 - e2 * s * s)
    N = WGS_A / chi
    M = WGS_A * (1.0 - e2) / (chi ** 3)
    return math.sqrt(M * N)

# ---------------- geometry (CH04) ----------------
def wrap_pi(a):
    a = math.remainder(a, 2.0 * math.pi)
    if a == -math.pi:
        a = math.pi
    return a

def enu_to_rbe(p, alpha_f=0.0):
    x, y, z = p
    s2 = x * x + y * y
    rho = math.sqrt(s2)
    r = math.sqrt(s2 + z * z)
    alpha = math.atan2(x, y)
    B = wrap_pi(alpha - alpha_f)
    E = math.atan2(z, rho)
    return r, B, E

def sphere_point(s, alpha, h, RG, hs):
    psi = s / RG
    R = RG + h
    return (R * math.sin(psi) * math.sin(alpha), R * math.sin(psi) * math.cos(alpha), R * math.cos(psi) - (RG + hs))

def sphere_coords(p, RG, hs):
    x, y, z = p
    zc = z + (RG + hs)
    s2 = x * x + y * y
    nq = math.sqrt(s2 + zc * zc)
    return nq - RG, math.atan2(math.sqrt(s2), zc)

def horizon_angle(h, rho):
    return math.atan2(math.sqrt(h * (2.0 * rho + h)), rho)

def los_spherical(p, RG, hs):
    hG, psi = sphere_coords(p, RG, hs)
    if hG < 0.0:
        return False
    return psi <= horizon_angle(hs, RG) + horizon_angle(hG, RG)

TAU_E = [1.35e-6, 2.25e-6, 4.05e-6, 5.85e-6, 11.70e-6, 23.40e-6, 46.8e-6, 93.6e-6]
DR = [22.5, 22.5, 22.5, 22.5, 22.5, 22.5, 90.0, 90.0]
TD = 1000 / 1e6  # 1 ms, the one dwell length of BLAIR
TD_LONGEST = 2000 / 1e6  # 2 ms, the longest dwell of BY-RANGE: its window is that of the coverage

def range_window(wf, td=TD):
    tau = TAU_E[wf - 1]
    return (C * tau) * 0.5, (C * (td - tau)) * 0.5

def coverage(p, wf, earth='CURVED-SPHERE', RG=None, hs=0.0, eb=15.0 * DEG, bmax=60.0 * DEG, ebmax=60.0 * DEG, eps=1e-9, margin=0.0, td=TD):
    r, B, E = enu_to_rbe(p)
    if not (abs(B) <= bmax + eps and abs(E - eb) <= ebmax + eps):
        return False, 'FOV_ANGLE'
    rmin, rmax = range_window(wf, td)
    if r < rmin + margin or r > rmax - margin:
        return False, 'RANGE_WINDOW'
    if earth == 'CURVED-SPHERE' and not los_spherical(p, RG, hs):
        return False, 'EARTH_BLOCK'
    return True, 'NONE'

# ---------------- link and detection (CH06) ----------------
OMEGA0_DB = 257.6
def snr_mean(R, sigma, wf, rstc=30000.0):
    tau = TAU_E[wf - 1]
    om = 10.0 ** (OMEGA0_DB / 10.0)
    g = 1.0 if R >= rstc else (R / rstc) ** 3
    return om * tau * sigma * g / R ** 4

def pd_sw3_k1(S, pfa):
    eta = -math.log(pfa)
    a = 1.0 + S / 2.0
    return math.exp(-eta / a) * (1.0 + eta * (S / 2.0) / (a * a))

def bisect(f, lo, hi, tol=1e-15, it=400):
    flo = f(lo)
    for _ in range(it):
        mid = 0.5 * (lo + hi)
        fm = f(mid)
        if (fm > 0) == (flo > 0):
            lo, flo = mid, fm
        else:
            hi = mid
        if hi - lo < tol * max(1.0, abs(mid)):
            break
    return 0.5 * (lo + hi)

def req_snr_sw3_k1(pd, pfa):
    # solve in dB for robustness
    g = lambda db: pd_sw3_k1(10.0 ** (db / 10.0), pfa) - pd
    db = bisect(g, -30.0, 80.0, tol=1e-15)
    return 10.0 ** (db / 10.0), db

def cue_range_pd(sigma, wf, pd, pfa, rstc=30000.0):
    S, _ = req_snr_sw3_k1(pd, pfa)
    tau = TAU_E[wf - 1]
    om = 10.0 ** (OMEGA0_DB / 10.0)
    K = om * tau * sigma
    R4 = (K / S) ** 0.25
    if R4 >= rstc:
        return R4
    return K / (S * rstc ** 3)

# ---------------- Blair axis pattern (CH06 EQ-06-016 .. 020, BLAIR-PI) ----------------
NEL = 55
CN = 1.43
SQ0 = 0.9 * DEG
def V(xt, xp, kappa=math.pi / 4.0):
    psi1 = kappa * math.sin(xt)
    psi2 = (math.pi / 2.0) * (math.sin(xt) - math.sin(xp))
    if abs(psi2) < 1e-9:
        af = 1.0
    else:
        af = math.sin(NEL * psi2) / (NEL * math.sin(psi2))
    br = math.sin(psi1 + math.pi / 2.0) / (psi1 + math.pi / 2.0) + math.sin(psi1 - math.pi / 2.0) / (psi1 - math.pi / 2.0)
    return (math.pi / (4.0 * CN)) * af * br

def S_axis(xt, xp):
    sq = SQ0 / math.cos(xp)
    return V(xt, xp + sq) + V(xt, xp - sq)

def beamwidth_1w_exact(xp, power=2):
    s0 = S_axis(xp, xp)
    def f(d, sgn):
        return (S_axis(xp + sgn * d, xp) / s0) ** power - 0.5
    dp = bisect(lambda d: f(d, +1), 1e-6, 0.1, tol=1e-16)
    dm = bisect(lambda d: f(d, -1), 1e-6, 0.1, tol=1e-16)
    return dp + dm

_BW_TABLE = None
def beamwidth_1w(xp):
    """table at |xp| = 0, 0.1, ..., 60 deg + linear interpolation (CH06 EQ-06-027)"""
    global _BW_TABLE
    if _BW_TABLE is None:
        _BW_TABLE = [beamwidth_1w_exact(i * 0.1 * DEG) for i in range(601)]
    a = abs(xp) / (0.1 * DEG)
    i = min(int(math.floor(a)), 599)
    w = a - i
    return _BW_TABLE[i] + (_BW_TABLE[i + 1] - _BW_TABLE[i]) * w


if __name__ == '__main__':
    # self-check: the values that CH10 10.9.1 says this re-implementation reproduces
    k = derive_key(1, 0, 1, 0, 0)
    print('CH03 TV-EXE-001 (1, 0, 1, 0, 0): key %016x, first output %016x' % (k, stream(1, 0, 1, 0, 0).next()))
    print('CH04 TV-GEO-010 R_G: %.3f, %.3f, %.3f m at latitude 0, 37, 60 deg'
          % (gauss_radius(0.0), gauss_radius(37 * DEG), gauss_radius(60 * DEG)))
    print('CH06 table 2.2: mean link SNR at 100 km (1 m2, waveform 8) %.3f dB' % (10 * math.log10(snr_mean(100000.0, 1.0, 8))))
    print('required SNR (SW3, k = 1, P_d 0.9, P_fa 1e-6) %.3f dB' % req_snr_sw3_k1(0.9, 1e-6)[1])
    print('one-way beamwidth %.4f deg (broadside), %.4f deg (60 deg)'
          % (beamwidth_1w_exact(0.0) / DEG, beamwidth_1w_exact(60 * DEG) / DEG))
