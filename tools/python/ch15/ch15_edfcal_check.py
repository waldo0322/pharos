# SPDX-License-Identifier: MIT
# ch15_edfcal_check.py -- independent comparison of the four shared static period tables (CH15 15.3.4, TV-EXP-015).
# Shares no code with tools/exp/edf_calibrate.py: it reads only the files the tool wrote (presets/std_edf_cal_*.toml,
# results/EXP-CAL/calibration_*.csv) and computes the tables again by other means:
#   - design SNR (EQ-15-039) in 40-digit arithmetic, with the broadside pattern value in closed form: at x = 0 the
#     bracket of EQ-06-016 is 4/pi, so S_0 = 2 sin(N psi) / (N sin psi) / c_N with psi = (pi/2) sin(theta_sq0);
#   - look-detection probability by the closed forms of SW3: with one gamma(2) RCS draw per look and k = 2 NCI dwells
#     the summed observed SNR is gamma(2, 1 + S), so P = (1 + eta_2/(1 + S)) exp(-eta_2/(1 + S)) with
#     exp(-eta_2)(1 + eta_2) = P_fa (CH03 3.10.5: SW3 equals SW2 at k = 2, P = Q(k, eta_k/(1 + S))); for k = 1
#     P = (1 + (eta S/2)/(1 + S/2)^2) exp(-eta/(1 + S/2)) with eta = -ln P_fa (CH03 TV-EXE-009 note);
#   - band periods (EQ-15-040) in exact rational arithmetic of the 40-digit P;
#   - a Monte Carlo of 2 x 10^6 looks per design point: complex samples A e^{j phi} + n_I + j n_Q with unit-variance
#     noise, square-law detection R = |s|^2 / 2, one SW3 RCS draw per look (CH15 15.3.4 TV-EXP-015).
# Tolerances (TV-EXP-015): SNR 0.0001 dB, P absolute 1e-6, periods and k exact; Monte Carlo within two standard
# errors of the closed-form P.
# Run with the pinned environment of the vector emitters (numpy, mpmath):
#   python -I -B tools/python/ch15/ch15_edfcal_check.py
# Exit code 0 when every comparison holds, 1 otherwise.
import csv
import fractions
import io
import pathlib
import sys
import tomllib

import mpmath as mp
import numpy as np

sys.dont_write_bytecode = True
ROOT = pathlib.Path(__file__).resolve().parents[3]
mp.mp.dps = 40

# Conditions of TV-EXP-015 (CH15 15.3.4; CH04 EQ-04-037; CH06 6.2 - 6.4).
OMEGA0 = mp.power(10, mp.mpf("25.76"))      # MDL-RAD-LINK-v1 PUBLISHED, 257.6 dB
TAU_E = mp.mpf("93.6e-6")                   # waveform 8
T_D = mp.mpf("1e-3")
C = mp.mpf(299792458)
R_STC = mp.mpf(30000)
N_ELEM = 55
C_N = mp.mpf("1.43")
SQUINT0 = mp.mpf("0.9") * mp.pi / 180
PFA = mp.mpf("1e-6")
SIGMA = mp.mpf(1)
EDGES = [0, 20000, 40000, 60000, 80000, 100000, 120000]
T_MIN = 100000
DELTA_T = 10000
TABLES = {"ladder": ("NCI", 2, 1000000), "ladder_t05": ("NCI", 2, 500000), "ladder_t2": ("NCI", 2, 2000000),
          "blair6": ("BLAIR-OR", 1, 1000000)}
TOL_SNR_DB = 1e-4
TOL_P = 1e-6
MC_LOOKS = 2_000_000
MC_CHUNK = 500_000
MC_SEED = 15034


def receive_window_upper():
    return C * (T_D - TAU_E) / 2


def broadside_gain4():
    psi = mp.pi / 2 * mp.sin(SQUINT0)
    s0 = 2 * (mp.sin(N_ELEM * psi) / (N_ELEM * mp.sin(psi))) / C_N
    return (s0 * s0) ** 4


def design_snr(r):
    g = 1 if r >= R_STC else (r / R_STC) ** 3
    return OMEGA0 * TAU_E * SIGMA * g / r ** 4 * broadside_gain4()


def eta2():
    return mp.findroot(lambda x: mp.exp(-x) * (1 + x) - PFA, mp.mpf(16))


def p_nci_sw3_k2(s, eta):
    b = 1 + s
    return (1 + eta / b) * mp.exp(-eta / b)


def p_sw3_k1(s, eta):
    h = 1 + s / 2
    return (1 + (eta * s / 2) / (h * h)) * mp.exp(-eta / h)


def period(target_us, p):
    x = fractions.Fraction(target_us) * fractions.Fraction(mp.nstr(p, 35, strip_zeros=False)) / DELTA_T
    n = int(x)
    if x - n >= fractions.Fraction(1, 2):
        n += 1
    return min(target_us, max(T_MIN, DELTA_T * n))


def monte_carlo(rng, s, k, eta):
    """Detections among MC_LOOKS looks of k dwells of mean SNR s (SW3: one RCS draw per look)."""
    hits = 0
    for start in range(0, MC_LOOKS, MC_CHUNK):
        m = min(MC_CHUNK, MC_LOOKS - start)
        g = rng.gamma(2.0, 0.5, m)                       # mean 1, chi-square with 4 degrees of freedom / 4
        amp = np.sqrt(2.0 * s * g)                       # mean SNR A^2 / 2 = s g
        z = np.zeros(m)
        best = np.zeros(m)
        for _ in range(k):
            phi = rng.uniform(0.0, 2.0 * np.pi, m)
            si = amp * np.cos(phi) + rng.standard_normal(m)
            sq = amp * np.sin(phi) + rng.standard_normal(m)
            r = 0.5 * (si * si + sq * sq)
            z += r
            best = np.maximum(best, r)
        hits += int(np.count_nonzero((z if k > 1 else best) > eta))
    return hits


def read_csv(name):
    text = (ROOT / "results" / "EXP-CAL" / ("calibration_%s.csv" % name)).read_text(encoding="utf-8")
    return list(csv.DictReader(io.StringIO(text)))


def main():
    rrx = receive_window_upper()
    far = [mp.mpf(e) for e in EDGES[1:]] + [rrx]
    snr = [design_snr(r) for r in far]
    eta_nci = eta2()
    eta_or = -mp.log(PFA)
    p_ref = {"NCI": [p_nci_sw3_k2(s, eta_nci) for s in snr], "BLAIR-OR": [p_sw3_k1(s, eta_or) for s in snr]}
    print("independent values: 10 log10 Sigma_bs(0)^4 = %s dB, R_rx = %s m, eta_2 = %s"
          % (mp.nstr(10 * mp.log10(broadside_gain4()), 6), mp.nstr(rrx, 10), mp.nstr(eta_nci, 16)))
    ok = True
    worst_snr = 0.0
    worst_p = 0.0
    for name, (comb, k, target) in TABLES.items():
        rows = read_csv(name)
        table = tomllib.loads((ROOT / "presets" / ("std_edf_cal_%s.toml" % name)).read_text(encoding="utf-8"))
        t = table["alg"]["edf"]["aircraft"]
        want_t = [period(target, p) for p in p_ref[comb]]
        same = (len(rows) == len(EDGES) and t["band_edges_m"] == [float(e) for e in EDGES]
                and t["period_us"] == want_t and t["k"] == [k] * len(EDGES)
                and [int(r["T_us"]) for r in rows] == want_t and all(int(r["k"]) == k for r in rows))
        for j, r in enumerate(rows):
            d_snr = abs(float(r["snr_db"]) - float(10 * mp.log10(snr[j])))
            d_p = abs(float(r["p_look"]) - float(p_ref[comb][j]))
            d_r = abs(float(r["far_edge_m"]) - float(far[j]))
            worst_snr = max(worst_snr, d_snr)
            worst_p = max(worst_p, d_p)
            same = same and d_snr <= TOL_SNR_DB and d_p <= TOL_P and d_r <= 1e-6
        print("table %-10s periods %s, k %d: %s" % (name, want_t, k, "agrees" if same else "DIFFERS"))
        ok = ok and same
    print("largest difference to the tool: SNR %.3e dB (tolerance %g), P %.3e (tolerance %g)"
          % (worst_snr, TOL_SNR_DB, worst_p, TOL_P))
    print("band  R_far (m)      SNR (dB)   P NCI k=2   P BLAIR-OR k=1")
    for j in range(len(EDGES)):
        print("%4d  %-12s  %9s  %10s  %10s" % (j, mp.nstr(far[j], 8), mp.nstr(10 * mp.log10(snr[j]), 7),
                                             mp.nstr(p_ref["NCI"][j], 6), mp.nstr(p_ref["BLAIR-OR"][j], 6)))
    seeds = np.random.SeedSequence(MC_SEED).spawn(2 * len(EDGES))
    inside = 0
    print("Monte Carlo, %d looks per point: band, rule, P closed form, P estimate, z" % MC_LOOKS)
    for i, (comb, k, eta) in enumerate((("NCI", 2, eta_nci), ("BLAIR-OR", 1, eta_or))):
        for j in range(len(EDGES)):
            p = float(p_ref[comb][j])
            hits = monte_carlo(np.random.default_rng(seeds[i * len(EDGES) + j]), float(snr[j]), k, float(eta))
            est = hits / MC_LOOKS
            se = (p * (1.0 - p) / MC_LOOKS) ** 0.5
            z = (est - p) / se
            inside += abs(z) <= 2.0
            print("  %d %-8s %.7f %.7f %+6.2f" % (j, comb, p, est, z))
    print("Monte Carlo points within two standard errors: %d of %d" % (inside, 2 * len(EDGES)))
    ok = ok and inside == 2 * len(EDGES)
    print("OK" if ok else "DIFFERENCES FOUND")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
