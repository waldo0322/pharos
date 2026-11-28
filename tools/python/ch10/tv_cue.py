# SPDX-License-Identifier: MIT
# tv_cue.py -- CH10 TV-SCN-008: PD-LEVEL cue range (EQ-10-013) with the S_req rule written in 10.3.8.
# N4 eta(1, Pfa) and N5 P_d (CH03 3.10.4, 3.10.5) implemented from the pseudo-code; bisection on the dB axis
# with the CH03 3.10.7 rule (mid = lo + 0.5 * (hi - lo); h(mid) >= 0 -> hi <- mid; stop when hi - lo <= 1e-9
# or after num.bisect.max_iter = 200 halvings; return hi). S = std::pow(10.0, x / 10.0).
# Omega0 = PUBLISHED constant 0x1.7ccb513534a81p+85 (CH06 6.2). R_stc = 30000 m, n_stc = 3.
# tau_e of the waveform rows 1 - 8 of MDL-RAD-WAVEFORM-v1 (CH06 table 2.2).
# Order: K = (Omega0 * tau_e) * sigma; R4 = pow(K / S, 0.25); STC branch K / (S * (Rstc * Rstc * Rstc)).
# Run: python -I tools/python/ch10/tv_cue.py  (prints the TV-SCN-008 values as JSON)
import json
import math
import sys

OMEGA0 = float.fromhex('0x1.7ccb513534a81p+85')
TAU_E = [1.35e-6, 2.25e-6, 4.05e-6, 5.85e-6, 11.70e-6, 23.40e-6, 46.8e-6, 93.6e-6]
RSTC = 30000.0
SIGMAS = [4.0, 2.0, 1.9, 1.7, 1.5, 1.2, 1.0, 0.1, 0.01, 0.001]


def P_lower(m, x):
    # CH03 3.10.4 P(m, x), integer m >= 1, 0 <= x <= 700
    tau = math.exp(-x)
    for i in range(1, m + 1):
        tau = tau * x / i
    s = 1.0
    w = 1.0
    l = 0
    while True:
        l += 1
        w = w * x / (m + l)
        if w < 1e-17 * s:
            break
        s = s + w
    return tau * s


def eta1(pfa):
    lnP = math.log(pfa)
    lo = -lnP
    g = (-lo + math.log(1.0)) - lnP
    assert g == 0.0
    return lo


def pd_n5(X, eta, m, k=1):
    # NCI scan form with the chi-square shape m (SW1: 1, SW3: 2), k = 1 (scan and pulse coincide)
    a = m
    vp = X / (m + X)
    w = math.pow(m / (m + X), a)
    miss = 0.0
    j = 0
    while True:
        Pj = P_lower(k + j, eta)
        miss = miss + w * Pj
        if Pj < 1e-17:
            break
        w = w * vp * (j + a) / (j + 1)
        j += 1
        if j > 100000:
            raise RuntimeError('E-NUM')
    return 1.0 - miss


def sreq(pstar, pfa, m):
    eta = eta1(pfa)
    h = lambda x: pd_n5(math.pow(10.0, x / 10.0), eta, m) - pstar
    lo, hi = -30.0, 80.0
    if h(lo) >= 0 or h(hi) < 0:
        return None, None, 0
    it = 0
    while not (hi - lo <= 1e-9) and it < 200:
        mid = lo + 0.5 * (hi - lo)
        if h(mid) >= 0:
            hi = mid
        else:
            lo = mid
        it += 1
    return math.pow(10.0, hi / 10.0), hi, it


def rcue(sig, wf, S):
    K = (OMEGA0 * TAU_E[wf - 1]) * sig
    R4 = math.pow(K / S, 0.25)
    if R4 >= RSTC:
        return R4
    return K / (S * (RSTC * RSTC * RSTC))


def pd_sw3_closed(S, eta):
    a = 1.0 + S / 2.0
    return math.exp(-eta / a) * (1.0 + eta * (S / 2.0) / (a * a))


def closed_form_hi(pstar, pfa):
    # the bisection of 10.3.8 on the SW3 k = 1 closed form (below CH03 TV-EXE-009)
    eta = eta1(pfa)
    lo, hi = -30.0, 80.0
    it = 0
    while not (hi - lo <= 1e-9) and it < 200:
        mid = lo + 0.5 * (hi - lo)
        if pd_sw3_closed(math.pow(10.0, mid / 10.0), eta) - pstar >= 0:
            hi = mid
        else:
            lo = mid
        it += 1
    return hi


def main():
    out = {}
    eta = eta1(1e-6)
    S, hi, it = sreq(0.9, 1e-6, 2.0)
    out['eta1'] = eta
    out['S_req_p0.9'] = dict(S=S, hi_db=hi, iterations=it, pd=pd_n5(S, eta, 2.0), pd_closed=pd_sw3_closed(S, eta),
                             closed_form_hi_db=closed_form_hi(0.9, 1e-6))
    out['R_cue_p0.9_wf8'] = {repr(sig): rcue(sig, 8, S) for sig in SIGMAS}
    S5, hi5, it5 = sreq(0.5, 1e-6, 2.0)
    out['S_req_p0.5'] = dict(S=S5, hi_db=hi5, iterations=it5)
    out['R_cue_p0.5_1m2_wf8'] = rcue(1.0, 8, S5)
    out['R_cue_p0.9_1m2_wf6'] = rcue(1.0, 6, S)
    json.dump(out, sys.stdout, indent=1)
    print()
    return 0


if __name__ == '__main__':
    sys.exit(main())
