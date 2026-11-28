# SPDX-License-Identifier: MIT
# tv_blairor.py -- exact series for BLAIR-OR scan-type look Pd (replaces Gauss-Laguerre; CH03 sec. 3.10).
# P_miss,look = sum_n D_n * NB(n; m, p = k S/(m + k S)),  D_n^{(k)} = sum_a Bin(a; n, 1/k) P(1+a, eta) D_{n-a}^{(k-1)}
import math, json, sys
import numpy as np
from scipy import stats, integrate, special

def Plow(m, x):
    term = math.exp(-x)
    for i in range(1, m + 1):
        term = term * x / i
    s = 0.0; r = 1.0; l = 0
    while True:
        s = s + r; l += 1
        r = r * x / (m + l)
        if r < 1e-17 * s: break
    return term * s

def D_table(k, eta, tol=1e-17, nmax=5000):
    # D1[n] = P(1+n, eta); grow n until D^{(k)}_n < tol (D is non-increasing in n)
    P = []
    n = 0
    while True:
        P.append(Plow(1 + n, eta))
        if P[-1] < tol * 1e-3 and n > eta: break
        n += 1
    N1 = len(P)
    N = k * N1
    while len(P) < N:
        P.append(Plow(1 + len(P), eta))
    D = P[:]  # k = 1
    for kk in range(2, k + 1):
        q = 1.0 / kk
        Dn = [0.0] * N
        for nn in range(N):
            # binomial weights Bin(a; nn, q), a = 0..nn, computed by recursion from a=0
            w = (1.0 - q) ** nn
            s = 0.0
            for a in range(nn + 1):
                s = s + w * P[a] * D[nn - a]
                if a < nn:
                    w = w * (nn - a) / (a + 1) * q / (1.0 - q)
            Dn[nn] = s
        D = Dn
    # truncate
    last = N
    for nn in range(N):
        if D[nn] < tol:
            last = nn; break
    return D[:last]

def pmiss_blairor_scan(k, eta, S, m, D):
    p = k * S / (m + k * S)
    w = (m / (m + k * S)) ** m   # NB(0)
    s = 0.0
    for n, Dn in enumerate(D):
        s = s + w * Dn
        w = w * p * (n + m) / (n + 1)
    return s

def p1_miss(s, e):
    w = math.exp(-s) if s < 745 else 0.0
    pm = 0.0; j = 0
    while True:
        P = Plow(1 + j, e)
        pm = pm + w * P
        if P < 1e-17: break
        w = w * s / (j + 1); j += 1
    return pm

def ref(k, e, S, m):
    f = lambda g: (p1_miss(S * g, e) ** k) * stats.gamma.pdf(g, m, scale=1.0 / m)
    pts = sorted(set([e / S * c for c in (0.125, 0.25, 0.5, 1, 2, 4, 8)]))
    v = 0.0; a = 0.0
    for b in pts + [np.inf]:
        vv, _ = integrate.quad(f, a, b, limit=1000, epsabs=1e-15, epsrel=1e-13)
        v += vv; a = b
    return v

out = []
for pfa in [1e-6, 1e-12]:
    for m in [1, 2]:
        for k in [2, 3, 5, 6]:
            e = special.gammainccinv(1, pfa)  # BLAIR-OR uses single-dwell threshold
            e = -math.log(pfa)
            D = D_table(k, e)
            for snr_db in [0.0, 5.0, 10.0, 15.0, 20.0, 25.0, 30.0, 40.0]:
                S = 10 ** (snr_db / 10)
                a = pmiss_blairor_scan(k, e, S, m, D)
                r = ref(k, e, S, m)
                out.append({'pfa': pfa, 'm': m, 'k': k, 'snr_db': snr_db, 'pd_series': repr(1 - a), 'pd_ref': repr(1 - r), 'absdiff': abs(a - r), 'nD': len(D)})
mx = max(o['absdiff'] for o in out)
# TV examples
tv = [o for o in out if o['pfa'] == 1e-6 and o['snr_db'] in (10.0, 20.0) and o['k'] in (2, 5)]
# k=1 equivalence with NB series (scan SW3 single dwell closed form)
e = -math.log(1e-6)
D1 = D_table(1, e)
chk = []
for snr_db in [0.0, 10.0, 13.0, 20.0]:
    S = 10 ** (snr_db / 10)
    c = (1 + (e * S / 2) / (1 + S / 2) ** 2) * math.exp(-e / (1 + S / 2))
    chk.append({'snr_db': snr_db, 'closed_sw3': repr(c), 'series_k1': repr(1 - pmiss_blairor_scan(1, e, S, 2, D1))})
json.dump({'max_absdiff': mx, 'tv': tv, 'k1_check': chk, 'all': out}, sys.stdout, indent=1)
