# SPDX-License-Identifier: MIT
# tv_num.py -- INF-NUM-v1 reference implementations and test vectors (CH03 3.10).
# TV-EXE-008 (N4), TV-EXE-009 (N5 NCI), TV-EXE-011 (N3), TV-EXE-012 (N1, N2), TV-EXE-013 (N6) in tv_num.json;
# TV-EXE-011 expected values as the binary64 rounding of 50-digit exact values, SciPy and procedure errors.
# The Gauss-Laguerre block in tv_num.json is a record of the rejected method (CH03 3.10.5 [INFO]).
# Generation environment: Python 3.12.7, NumPy 1.26.4, SciPy 1.13.1, mpmath 1.3.0 (CH03 3.11.1).
# Each section prints its own block. JSON outputs go to the folder given by --out DIR
# (default out/tools/ch03 below the current directory). Run from the repository root.
import os as _os, sys as _sys
OUT_DIR = _sys.argv[_sys.argv.index('--out') + 1] if '--out' in _sys.argv else _os.path.join('out', 'tools', 'ch03')


def out_path(name):
    _os.makedirs(OUT_DIR, exist_ok=True)
    return _os.path.join(OUT_DIR, name)


def tv_exe_008_013():
    # N4, N5, N3, N1/N2, N6 reference values.
    import math, json, sys
    import numpy as np
    from scipy import special, stats, linalg, integrate

    out = {}

    # ---------- N4: eta_k = Q^{-1}(k, Pfa), integer k, guarded Newton on ln Q
    def lnQ(k, x):
        # Q(k,x) = e^{-x} sum_{i<k} x^i/i!  -> ln Q = -x + ln S
        t = 1.0; S = 1.0
        for i in range(1, k):
            t = t * x / i
            S = S + t
        return -x + math.log(S), t, S  # t = x^{k-1}/(k-1)!

    def eta(k, pfa):
        lp = math.log(pfa)
        lo = -lp
        g_lo, _, _ = lnQ(k, lo)
        g_lo -= lp
        if g_lo == 0.0:
            return lo, 0
        hi = lo + k
        nb = 0
        while True:
            g_hi = lnQ(k, hi)[0] - lp
            if g_hi < 0.0: break
            hi = hi + k; nb += 1
            if nb > 1000: raise RuntimeError('bracket')
        x = 0.5 * (lo + hi)
        for it in range(1, 101):
            g, t, S = lnQ(k, x)
            g = g - lp
            if g == 0.0: return x, it
            if g > 0.0: lo = x
            else: hi = x
            dg = -t / S
            xn = x - g / dg
            if abs(xn - x) <= 1e-14 * xn:          # convergence test before the bracket test (CH03 3.10.4)
                return xn, it
            if not (lo < xn < hi):
                xn = 0.5 * (lo + hi)
            x = xn
        raise RuntimeError('no convergence')

    etas = {}
    for pfa in [1e-4, 1e-5, 1e-6, 1e-8, 1e-12]:
        row = {}
        for k in range(1, 7):
            e, it = eta(k, pfa)
            ref = special.gammainccinv(k, pfa)
            row[str(k)] = {'eta': repr(e), 'iters': it, 'scipy': repr(float(ref)), 'rel': abs(e - ref) / ref}
        etas['%g' % pfa] = row
    out['eta'] = etas

    # ---------- N5: Pd via Poisson / negative-binomial mixtures of P(m, eta) (lower regularized gamma)
    def Plow(m, x):
        # P(m, x) = e^{-x} sum_{i>=m} x^i/i!  computed without cancellation (m >= 1)
        # term_m = e^{-x} x^m / m!  via logs to avoid overflow
        if x > 700.0: raise RuntimeError('domain')
        term = math.exp(-x)
        for i in range(1, m + 1):
            term = term * x / i
        s = 0.0; r = 1.0; l = 0
        while True:
            s = s + r
            l += 1
            r = r * x / (m + l)
            if r < 1e-17 * s: break
        return term * s

    def pmiss_series(k, eta_k, kind, Xbar, m=1):
        # weights w_j for J: SW0 Poisson(X), scan chi2_{2m}: NB(m, theta=Xbar/m), pulse chi2_{2m} equal SNR: NB(k*m, theta=Sbar/m)
        if kind == 'SW0':
            w = math.exp(-Xbar) if Xbar < 745 else 0.0
            ratio = lambda j: Xbar / (j + 1)
        else:
            shape = m if kind == 'SCAN' else k * m
            theta = (Xbar / m) if kind == 'SCAN' else (Xbar / k / m)
            p = theta / (1.0 + theta)
            w = (1.0 / (1.0 + theta)) ** shape
            ratio = lambda j: p * (j + shape) / (j + 1)
        pm = 0.0; j = 0
        while True:
            P = Plow(k + j, eta_k)
            pm = pm + w * P
            if P < 1e-17: break
            w = w * ratio(j); j += 1
            if j > 100000: raise RuntimeError('terms')
        return pm, j

    def pd_ref(k, eta_k, kind, Xbar, m=1):
        # independent reference: numerical integration with scipy (ncx2 survival mixed over gamma)
        if kind == 'SW0':
            return float(stats.ncx2.sf(2 * eta_k, 2 * k, 2 * Xbar))
        if kind == 'SCAN':
            f = lambda g: stats.ncx2.sf(2 * eta_k, 2 * k, 2 * Xbar * g) * stats.gamma.pdf(g, m, scale=1.0 / m)
            v, _ = integrate.quad(f, 0, np.inf, limit=500, epsabs=1e-13, epsrel=1e-12, points=None)
            return v
        if kind == 'PULSE':
            f = lambda g: stats.ncx2.sf(2 * eta_k, 2 * k, 2 * (Xbar / k) * g) * stats.gamma.pdf(g, k * m, scale=1.0 / m)
            v, _ = integrate.quad(f, 0, np.inf, limit=500, epsabs=1e-13, epsrel=1e-12)
            return v

    pdt = []
    for kind, m in [('SW0', 1), ('SCAN', 1), ('SCAN', 2), ('PULSE', 1), ('PULSE', 2)]:
        for k in [1, 2, 5]:
            for snr_db in [0.0, 10.0, 15.0, 20.0, 30.0]:
                X = 10 ** (snr_db / 10) * k   # total mean SNR over k dwells, equal per dwell
                e, _ = eta(k, 1e-6)
                pm, nt = pmiss_series(k, e, kind, X, m)
                pd = 1.0 - pm
                ref = pd_ref(k, e, kind, X, m)
                pdt.append({'kind': kind, 'm': m, 'k': k, 'snr_db_per_dwell': snr_db, 'pd_series': repr(pd), 'terms': nt, 'pd_ref': repr(ref), 'absdiff': abs(pd - ref)})
    out['pd_series'] = pdt
    out['pd_series_maxabs'] = max(r['absdiff'] for r in pdt)
    # SW3 single dwell closed form check: Pd = (1 + 2 S/(2+S)^2 * eta ... ) use known: Pd = (1 + eta*S/2/(1+S/2)^2) exp(-eta/(1+S/2))
    cf = []
    for snr_db in [0.0, 10.0, 13.0, 20.0]:
        S = 10 ** (snr_db / 10); e = -math.log(1e-6)
        c = (1 + (e * S / 2) / (1 + S / 2) ** 2) * math.exp(-e / (1 + S / 2))
        pm, _ = pmiss_series(1, e, 'SCAN', S, 2)
        cf.append({'snr_db': snr_db, 'closed': repr(c), 'series': repr(1 - pm), 'diff': abs(c - (1 - pm))})
    out['sw3_single_closed_vs_series'] = cf

    # ---------- N6: BLAIR-OR scan-type look Pd = 1 - E_g[(1-p1(Sbar g))^k] by generalized Gauss-Laguerre
    def p1_miss(s, e):
        return pmiss_series(1, e, 'SW0', s)[0]
    def blairor_ref(k, e, Sbar, m):
        f = lambda g: (p1_miss(Sbar * g, e) ** k) * stats.gamma.pdf(g, m, scale=1.0 / m)
        # split at a few points to help quad
        pts = sorted(set([e / Sbar * c for c in (0.25, 0.5, 1, 2, 4)]))
        v = 0.0; a = 0.0
        for b in pts + [np.inf]:
            vv, _ = integrate.quad(f, a, b, limit=500, epsabs=1e-14, epsrel=1e-12)
            v += vv; a = b
        return 1.0 - v
    def blairor_gl(k, e, Sbar, m, n):
        x, w = special.roots_genlaguerre(n, m - 1)
        w = w / math.gamma(m)
        s = 0.0
        for xi, wi in zip(x, w):
            g = xi / m
            s += wi * (p1_miss(Sbar * g, e) ** k)
        return 1.0 - s
    gl = []
    e1 = -math.log(1e-6)
    for m in [1, 2]:
        for k in [2, 3, 5]:
            for snr_db in [5.0, 10.0, 15.0, 20.0, 25.0, 30.0]:
                S = 10 ** (snr_db / 10)
                ref = blairor_ref(k, e1, S, m)
                row = {'m': m, 'k': k, 'snr_db': snr_db, 'ref': ref}
                for n in [16, 32, 64, 128]:
                    row['err_%d' % n] = abs(blairor_gl(k, e1, S, m, n) - ref)
                gl.append(row)
    out['blairor_gl'] = gl

    # ---------- N3: Pade 13 coefficients and expm
    from fractions import Fraction
    c = [Fraction(math.factorial(26 - j) * math.factorial(13), math.factorial(26) * math.factorial(j) * math.factorial(13 - j)) for j in range(14)]
    b = [cj / c[13] for cj in c]
    out['pade13_b'] = [str(x) for x in b]
    out['pade13_b_integer'] = all(x.denominator == 1 for x in b)
    THETA13 = 5.371920351148152
    def matmul(A, B):
        n = len(A); p = len(B[0]); q = len(B)
        C = [[0.0] * p for _ in range(n)]
        for i in range(n):
            for j in range(p):
                s = 0.0
                for kk in range(q):
                    s = s + A[i][kk] * B[kk][j]
                C[i][j] = s
        return C
    def madd(A, B, a=1.0, bb=1.0):
        return [[a * A[i][j] + bb * B[i][j] for j in range(len(A[0]))] for i in range(len(A))]
    def eye(n): return [[1.0 if i == j else 0.0 for j in range(n)] for i in range(n)]
    def lu_solve(A, B):
        n = len(A); A = [r[:] for r in A]; B = [r[:] for r in B]
        for kk in range(n):
            piv = kk; best = abs(A[kk][kk])
            for i in range(kk + 1, n):
                if abs(A[i][kk]) > best: best = abs(A[i][kk]); piv = i
            if best == 0.0: raise RuntimeError('singular')
            A[kk], A[piv] = A[piv], A[kk]; B[kk], B[piv] = B[piv], B[kk]
            for i in range(kk + 1, n):
                f = A[i][kk] / A[kk][kk]
                for j in range(kk, n): A[i][j] = A[i][j] - f * A[kk][j]
                for j in range(len(B[0])): B[i][j] = B[i][j] - f * B[kk][j]
        X = [[0.0] * len(B[0]) for _ in range(n)]
        for j in range(len(B[0])):
            for i in range(n - 1, -1, -1):
                s = B[i][j]
                for kk in range(i + 1, n): s = s - A[i][kk] * X[kk][j]
                X[i][j] = s / A[i][i]
        return X
    def expm_pade13(A):
        n = len(A)
        nrm = max(sum(abs(A[i][j]) for i in range(n)) for j in range(n))
        s = 0
        while nrm > THETA13 * (2.0 ** s): s += 1
        A = [[x / (2.0 ** s) for x in r] for r in A]
        bf = [float(x) for x in b]
        I = eye(n); A2 = matmul(A, A); A4 = matmul(A2, A2); A6 = matmul(A4, A2)
        def lin(c6, c4, c2, c0=None):
            M = [[c6 * A6[i][j] + c4 * A4[i][j] + c2 * A2[i][j] for j in range(n)] for i in range(n)]
            if c0 is not None:
                M = [[M[i][j] + c0 * I[i][j] for j in range(n)] for i in range(n)]
            return M
        U1 = lin(bf[13], bf[11], bf[9])
        U2 = lin(bf[7], bf[5], bf[3], bf[1])
        U = matmul(A, madd(matmul(A6, U1), U2))
        V1 = lin(bf[12], bf[10], bf[8])
        V2 = lin(bf[6], bf[4], bf[2], bf[0])
        V = madd(matmul(A6, V1), V2)
        R = lu_solve(madd(V, U, 1.0, -1.0), madd(V, U))
        for _ in range(s): R = matmul(R, R)
        return R, s
    ex = []
    for Qm, dt in [([[-0.2, 0.2], [0.5, -0.5]], 0.5), ([[-0.2, 0.2], [0.5, -0.5]], 3.0),
                   ([[-0.3, 0.2, 0.1], [0.4, -0.6, 0.2], [0.05, 0.15, -0.2]], 1.0),
                   ([[-3.0, 2.0, 1.0], [4.0, -6.0, 2.0], [0.5, 1.5, -2.0]], 2.0)]:
        A = [[x * dt for x in r] for r in Qm]
        R, s = expm_pade13(A)
        ref = linalg.expm(np.array(A))
        err = float(np.max(np.abs(np.array(R) - ref)))
        row = {'Q': Qm, 'dt': dt, 's': s, 'maxabs_vs_scipy': err, 'R': [[repr(x) for x in r] for r in R]}
        if len(Qm) == 2:
            q12 = Qm[0][1]; q21 = Qm[1][0]; sm = q12 + q21; ee = math.exp(-sm * dt)
            P = [[(q21 + q12 * ee) / sm, q12 * (1 - ee) / sm], [q21 * (1 - ee) / sm, (q12 + q21 * ee) / sm]]
            row['closed2'] = [[repr(x) for x in r] for r in P]
            row['closed2_vs_scipy'] = float(np.max(np.abs(np.array(P) - ref)))
        ex.append(row)
    out['expm'] = ex

    # ---------- N1/N2: Cholesky, solve, NIS, logdet, Joseph (exact operation order)
    def chol(A):
        n = len(A); L = [[0.0] * n for _ in range(n)]
        for j in range(n):
            s = A[j][j]
            for kk in range(j): s = s - L[j][kk] * L[j][kk]
            if not (s > 0.0): raise RuntimeError('E-NUM')
            L[j][j] = math.sqrt(s)
            for i in range(j + 1, n):
                s = A[i][j]
                for kk in range(j): s = s - L[i][kk] * L[j][kk]
                L[i][j] = s / L[j][j]
        return L
    def fwd(L, b):
        n = len(L); y = [0.0] * n
        for i in range(n):
            s = b[i]
            for kk in range(i): s = s - L[i][kk] * y[kk]
            y[i] = s / L[i][i]
        return y
    def bwd(L, y):
        n = len(L); x = [0.0] * n
        for i in range(n - 1, -1, -1):
            s = y[i]
            for kk in range(i + 1, n): s = s - L[kk][i] * x[kk]
            x[i] = s / L[i][i]
        return x
    S = [[4.0, 1.2, -0.4], [1.2, 2.5, 0.3], [-0.4, 0.3, 1.1]]
    nu = [0.7, -1.3, 0.25]
    L = chol(S)
    y = fwd(L, nu); x = bwd(L, y)
    nis = 0.0
    for v in y: nis = nis + v * v
    ld = 0.0
    for i in range(3): ld = ld + math.log(L[i][i])
    ld = 2.0 * ld
    out['chol'] = {'S': S, 'nu': nu, 'L': [[x2.hex() for x2 in r] for r in L], 'x_hex': [v.hex() for v in x], 'x': [repr(v) for v in x],
                   'nis': repr(nis), 'nis_hex': nis.hex(), 'logdet': repr(ld),
                   'x_numpy': [repr(float(v)) for v in np.linalg.solve(np.array(S), np.array(nu))]}

    # ---------- N7: Brent fmin (Forsythe-Malcolm-Moler form) on a test function
    def fmin(f, ax, bx, tol):
        c = 0.5 * (3.0 - math.sqrt(5.0))
        eps = 2.0 ** -26
        a = ax; bb = bx; v = a + c * (bb - a); w = v; x = v; e = 0.0; d = 0.0
        fx = f(x); fv = fx; fw = fx; nf = 1
        while True:
            xm = 0.5 * (a + bb)
            tol1 = eps * abs(x) + tol / 3.0
            tol2 = 2.0 * tol1
            if abs(x - xm) <= (tol2 - 0.5 * (bb - a)): break
            golden = True
            if abs(e) > tol1:
                r = (x - w) * (fx - fv)
                q = (x - v) * (fx - fw)
                p = (x - v) * q - (x - w) * r
                q = 2.0 * (q - r)
                if q > 0.0: p = -p
                q = abs(q)
                r = e; e = d
                if not (abs(p) >= abs(0.5 * q * r) or p <= q * (a - x) or p >= q * (bb - x)):
                    d = p / q; u = x + d
                    if (u - a) < tol2 or (bb - u) < tol2:
                        d = math.copysign(tol1, xm - x)
                    golden = False
            if golden:
                e = (a - x) if x >= xm else (bb - x)
                d = c * e
            u = x + d if abs(d) >= tol1 else x + math.copysign(tol1, d)
            fu = f(u); nf += 1
            if fu <= fx:
                if u >= x: a = x
                else: bb = x
                v = w; fv = fw; w = x; fw = fx; x = u; fx = fu
            else:
                if u < x: a = u
                else: bb = u
                if fu <= fw or w == x:
                    v = w; fv = fw; w = u; fw = fu
                elif fu <= fv or v == x or v == w:
                    v = u; fv = fu
        return x, nf
    f1 = lambda x: (x - 2.0) ** 2 * (x + 1.0) ** 2 + x  # smooth, one local min in [0,4]
    xm1, nf1 = fmin(f1, 0.0, 4.0, 1e-10)
    f2 = lambda x: math.cos(x) + 0.1 * x
    xm2, nf2 = fmin(f2, 2.0, 5.0, 1e-10)
    from scipy.optimize import minimize_scalar
    r1 = minimize_scalar(f1, bounds=(0, 4), method='bounded', options={'xatol': 1e-12})
    r2 = minimize_scalar(f2, bounds=(2, 5), method='bounded', options={'xatol': 1e-12})
    out['fmin'] = {'f1_xmin': repr(xm1), 'f1_nf': nf1, 'f1_scipy': repr(r1.x), 'f2_xmin': repr(xm2), 'f2_nf': nf2, 'f2_scipy': repr(r2.x),
                   'f2_exact': repr(math.pi - math.asin(0.1))}

    # ---------- Vermeille ECEF->LLA closed form: round trip check
    a = 6378137.0; invf = 298.257223563; f = 1 / invf; e2 = f * (2 - f)
    def lla2ecef(lat, lon, h):
        N = a / math.sqrt(1 - e2 * math.sin(lat) ** 2)
        return ((N + h) * math.cos(lat) * math.cos(lon), (N + h) * math.cos(lat) * math.sin(lon), (N * (1 - e2) + h) * math.sin(lat))
    def vermeille(X, Y, Z):
        e4 = e2 * e2
        p = (X * X + Y * Y) / (a * a)
        q = (1 - e2) / (a * a) * Z * Z
        r = (p + q - e4) / 6.0
        s = e4 * p * q / (4.0 * r ** 3)
        t = (1 + s + math.sqrt(s * (2 + s))) ** (1.0 / 3.0)
        u = r * (1 + t + 1 / t)
        v = math.sqrt(u * u + e4 * q)
        w = e2 * (u + v - q) / (2 * v)
        k = math.sqrt(u + v + w * w) - w
        D = k * math.sqrt(X * X + Y * Y) / (k + e2)
        lat = 2 * math.atan2(Z, D + math.sqrt(D * D + Z * Z))
        lon = math.atan2(Y, X)
        h = (k + e2 - 1) / k * math.sqrt(D * D + Z * Z)
        return lat, lon, h
    import random
    rnd = random.Random(1)
    maxdh = 0.0; maxdlat = 0.0
    for _ in range(20000):
        lat = math.radians(rnd.uniform(-89.9, 89.9)); lon = math.radians(rnd.uniform(-180, 180)); h = rnd.uniform(-1000, 1.0e6)
        X, Y, Z = lla2ecef(lat, lon, h)
        la, lo, hh = vermeille(X, Y, Z)
        maxdh = max(maxdh, abs(hh - h)); maxdlat = max(maxdlat, abs(la - lat))
    out['vermeille_roundtrip'] = {'max_dh_m': maxdh, 'max_dlat_rad': maxdlat, 'h_range_m': [-1000, 1.0e6]}
    json.dump(out, open(out_path('tv_num.json'), 'w'), indent=1)
    print('wrote', out_path('tv_num.json'))

def tv_exe_011_exact():
    # Exact rounding of TV-EXE-011, SciPy max difference, procedure error over all elements.
    import math
    import numpy as np, mpmath as mp
    from scipy import linalg
    # ---------- N3: Pade 13 with the LU pseudocode, exact values and SciPy
    from fractions import Fraction
    cc = [Fraction(math.factorial(26 - j) * math.factorial(13), math.factorial(26) * math.factorial(j) * math.factorial(13 - j)) for j in range(14)]
    bcoef = [float(x / cc[13]) for x in cc]
    TH = float.fromhex('0x1.57cd8b04397b4p+2')
    def mm(A, B):
        n = len(A); p = len(B[0]); qn = len(B)
        C = [[0.0] * p for _ in range(n)]
        for i in range(n):
            for j in range(p):
                s = 0.0
                for t in range(qn): s = s + A[i][t] * B[t][j]
                C[i][j] = s
        return C
    def lu_solve(A, B):
        n = len(A); m = len(B[0]); A = [r[:] for r in A]; B = [r[:] for r in B]
        for k in range(n):
            p = k
            for i in range(k + 1, n):
                if abs(A[i][k]) > abs(A[p][k]): p = i
            if A[p][k] == 0.0: raise RuntimeError('E-NUM')
            A[k], A[p] = A[p], A[k]; B[k], B[p] = B[p], B[k]
            for i in range(k + 1, n):
                f = A[i][k] / A[k][k]
                for j in range(k + 1, n): A[i][j] = A[i][j] - f * A[k][j]
                for j in range(m): B[i][j] = B[i][j] - f * B[k][j]
        X = [[0.0] * m for _ in range(n)]
        for c in range(m):
            for i in range(n - 1, -1, -1):
                s = B[i][c]
                for l in range(i + 1, n): s = s - A[i][l] * X[l][c]
                X[i][c] = s / A[i][i]
        return X
    def expm13(Q, dt):
        n = len(Q); A = [[x * dt for x in r] for r in Q]
        nrm = 0.0
        for l in range(n):
            cs = 0.0
            for i in range(n): cs = cs + abs(A[i][l])
            nrm = max(nrm, cs)
        s = 0
        while nrm > TH * 2.0 ** s: s += 1
        A = [[x * 2.0 ** -s for x in r] for r in A]
        I = [[1.0 if i == j else 0.0 for j in range(n)] for i in range(n)]
        A2 = mm(A, A); A4 = mm(A2, A2); A6 = mm(A4, A2)
        def lc(terms):
            R = [[0.0] * n for _ in range(n)]
            for i in range(n):
                for j in range(n):
                    acc = None
                    for cf, Mx in terms:
                        v = cf * Mx[i][j]
                        acc = v if acc is None else acc + v
                    R[i][j] = acc
            return R
        inner_u = lc([(bcoef[13], A6), (bcoef[11], A4), (bcoef[9], A2)])
        t = mm(A6, inner_u)
        U0 = lc([(1.0, t), (bcoef[7], A6), (bcoef[5], A4), (bcoef[3], A2), (bcoef[1], I)])
        U = mm(A, U0)
        inner_v = lc([(bcoef[12], A6), (bcoef[10], A4), (bcoef[8], A2)])
        tv = mm(A6, inner_v)
        V = lc([(1.0, tv), (bcoef[6], A6), (bcoef[4], A4), (bcoef[2], A2), (bcoef[0], I)])
        VmU = [[V[i][j] - U[i][j] for j in range(n)] for i in range(n)]
        VpU = [[V[i][j] + U[i][j] for j in range(n)] for i in range(n)]
        R = lu_solve(VmU, VpU)
        for _ in range(s): R = mm(R, R)
        return R, s
    mp.mp.dps = 50
    def exact_expm(Q, dt):
        return mp.expm(mp.matrix(Q) * mp.mpf(dt))
    mp.mp.dps = 50
    cases = [([[-0.2, 0.2], [0.5, -0.5]], 0.5), ([[-0.2, 0.2], [0.5, -0.5]], 3.0), ([[-1e-6, 1e-6], [2e-6, -2e-6]], 0.1),
             ([[-0.3, 0.2, 0.1], [0.4, -0.6, 0.2], [0.05, 0.15, -0.2]], 1.0), ([[-3.0, 2.0, 1.0], [4.0, -6.0, 2.0], [0.5, 1.5, -2.0]], 2.0)]
    def closed2(q12, q21, dt):
        sg = q12 + q21; g = -math.expm1(-sg * dt); a = (q12 / sg) * g; b = (q21 / sg) * g
        return [[1.0 - a, a], [b, 1.0 - b]]
    for Q, dt in cases:
        n = len(Q)
        E = mp.expm(mp.matrix(Q) * mp.mpf(dt))
        Er = [[float(E[i, j]) for j in range(n)] for i in range(n)]
        sp = linalg.expm(np.array(Q) * dt)
        R, s = (closed2(Q[0][1], Q[1][0], dt), '-') if n == 2 else expm13(Q, dt)
        d_sp = max(abs(sp[i][j] - Er[i][j]) for i in range(n) for j in range(n))
        d_pr = max(abs(R[i][j] - float(E[i, j])) for i in range(n) for j in range(n))
        d_pr_r = max(abs(R[i][j] - Er[i][j]) for i in range(n) for j in range(n))
        print('n=%d dt=%g s=%s row0 exact-rounded %s | SciPy-vs-rounded max %.2g | proc-vs-exact max %.2g | proc-vs-rounded max %.2g'
              % (n, dt, s, [repr(v) for v in Er[0]], d_sp, d_pr, d_pr_r))

    print('--- procedure vs exact (unrounded, mpmath 50 digits), max over all elements')
    for Q, dt in cases:
        n = len(Q)
        E = mp.expm(mp.matrix(Q) * mp.mpf(dt))
        R, s = (closed2(Q[0][1], Q[1][0], dt), '-') if n == 2 else expm13(Q, dt)
        d = max(abs(mp.mpf(R[i][j]) - E[i, j]) for i in range(n) for j in range(n))
        print('n=%d dt=%g: %.3g' % (n, dt, float(d)))

SECTIONS = [tv_exe_008_013, tv_exe_011_exact]

if __name__ == '__main__':
    for fn in SECTIONS:
        print('=== ' + fn.__name__, flush=True)
        fn()
