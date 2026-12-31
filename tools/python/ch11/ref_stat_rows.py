# SPDX-License-Identifier: MIT
"""ref_stat_rows.py -- reference values of CH11 DESC rows and paired-comparison rows, written from the chapter text
alone: the estimators of the 11.10.1 method table (RATIO, RMS, MEAN, QUANT with the nearest-rank quantile of
EQ-11-041), the run-level percentile bootstrap of EQ-11-043 with its own CH03 key stream (SplitMix64 keys, purpose
10, run index 2^64 - 1, entity e, index b; uniform_int by rejection sampling) and ranks computed in binary64, the conditions
of EQ-11-058 with the limits of EQ-11-044 for few runs or few events (SciPy beta quantiles),
and for the paired row of 11.10.7 the common-run set, the paired bootstrap of the difference, the paired t interval
and p value (SciPy t), and r_AB (Pearson over the per-run values).

It prints the values of the cases that tests/unit/eval_stats/test_rows.cpp ("DESC row intervals against the
independent recomputation"), tests/unit/eval_stats/test_paired.cpp ("Pair rows against the independent
recomputation") and the W-BOOTUNDEF cases of tests/unit/campaign/test_aggregate_tv.cpp hold, with M = 20261023 and
N_boot = 9999.

Run: python -I -B tools/python/ch11/ref_stat_rows.py   (NumPy and SciPy; the Python of CH14 14.1.6)
"""
import math
import sys
from fractions import Fraction

import numpy as np
from scipy import stats

sys.stdout.reconfigure(encoding="utf-8")

M64 = (1 << 64) - 1
GAMMA = 0x9E3779B97F4A7C15
SEED = 20261023
NBOOT = 9999
UNDEF_MAX = Fraction("0.01")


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
    return mix64(h ^ ((index + 4 * GAMMA) & M64))


class Stream:
    def __init__(self, key):
        self.s = key

    def next(self):
        self.s = (self.s + GAMMA) & M64
        return mix64(self.s)

    def uniform_int(self, lo, hi):
        span = (hi - lo + 1) & M64
        if span == 0:
            return self.next()
        theta = ((1 << 64) - span) % span
        while True:
            x = self.next()
            if x >= theta:
                return lo + x % span


_indices = {}


def resample_indices(e, r):
    """The N_boot replicates of r run positions for metric e (EQ-11-043)."""
    key = (e, r)
    if key not in _indices:
        out = []
        for b in range(1, NBOOT + 1):
            st = Stream(derive_key(SEED, M64, 10, e, b))
            out.append([st.uniform_int(0, r - 1) for _ in range(r)])
        _indices[key] = out
    return _indices[key]


def exact_ranks(n_def, a):
    """EQ-11-043 percentile ranks. The rule takes the product in binary64."""
    g = (n_def + 1) * float(a)
    near = round(g)
    lo = near if abs(g - near) <= 1e-9 else math.floor(g)
    return lo, n_def + 1 - lo


def quant(pool, p):
    pool = sorted(pool)
    if not pool:
        return None
    k = 1 if p <= 0 else math.ceil(p * len(pool))
    return pool[k - 1]


def est(form, p, recs):
    if form in ("RATIO", "RMS"):
        sa = sum(Fraction(r["a"]) for r in recs)
        sb = sum(Fraction(r["b"]) for r in recs)
        if sb == 0:
            return None
        q = float(sa) / float(sb)
        return q if form == "RATIO" else math.sqrt(q)
    if form == "MEAN":
        ys = [r["y"] for r in recs if r["has_y"]]
        if not ys:
            return None
        return float(sum(Fraction(y) for y in ys) / len(ys))
    return quant([v for r in recs for v in r["s"]], p)


def percentile_interval(reps, ci_level):
    defined = sorted(v for v in reps if v is not None)
    if Fraction(NBOOT - len(defined), NBOOT) > UNDEF_MAX:
        return None, None, "W-BOOTUNDEF"
    lo, hi = exact_ranks(len(defined), (1.0 - float(ci_level)) / 2.0)
    if not (1 <= lo <= len(defined) and 1 <= hi <= len(defined)):
        return None, None, "W-BOOTUNDEF"
    return defined[lo - 1], defined[hi - 1], "BOOT_PCT"


def quantile_has_interval(p, n, ci_level):
    """EQ-11-058: compare the larger one-sided probability with the binary64 tail probability."""
    p = float(p)
    q = max(p, 1.0 - p)
    tail = (1.0 - float(ci_level)) / 2.0
    if q >= 1.0:
        return False
    # Round each multiplication and stop once the remaining factors cannot change the decision.
    probability = 1.0
    for _ in range(n):
        probability *= q
        if probability <= tail:
            return True
    return False


def binomial_limits(x, n, a):
    """EQ-11-042 as beta quantiles."""
    lo = 0.0 if x == 0 else float(stats.beta.ppf(a, x, n - x + 1))
    hi = 1.0 if x == n else float(stats.beta.ppf(1 - a, x + 1, n - x))
    return lo, hi


def few_runs_or_events(recs, ci_level, lo, hi):
    """The limits of EQ-11-044 at (1 - ci_level) / 2 on each side from the bootstrap limits lo and hi, or None where
    EQ-11-058 lets those stand alone."""
    x, n = sum(int(r["a"]) for r in recs), sum(int(r["b"]) for r in recs)
    r = sum(1 for q in recs if q["b"] > 0)
    f, deff = Fraction(x, n), Fraction(1)
    if r > 1 and 0 < x < n:
        s = sum((int(q["a"]) - f * int(q["b"])) ** 2 for q in recs)
        deff = max(deff, Fraction(r, r - 1) * s / n ** 2 / (f * (1 - f) / n))
    if r >= 30 and min(x, n - x) / deff >= 30:
        return None
    n1, a = math.floor(n / deff), (1 - ci_level) / 2
    all_lo, all_hi = binomial_limits(x, n, a)
    down, up = binomial_limits(x * n1 // n, n1, a)[0], binomial_limits(-(-x * n1 // n), n1, a)[1]
    return min(lo, all_lo, down), max(hi, all_hi, up), "DEC_MAX"


def desc_row(e, form, p, ci_level, runs):
    used = [r for r in runs if not (form == "MEAN" and not r["has_y"])]
    row = dict(estimate=est(form, p, used), n_runs=len(used), n_targets=sum(r["nt"] for r in used),
               n_samples=sum(r["n"] for r in used))
    if row["estimate"] is None or len(used) <= 1:
        return row
    if form == "QUANT" and not quantile_has_interval(p, sum(len(r["s"]) for r in used), ci_level):
        return row
    reps = [est(form, p, [used[u] for u in rep]) for rep in resample_indices(e, len(used))]
    row["ci_lo"], row["ci_hi"], row["method"] = percentile_interval(reps, ci_level)
    if row["method"] == "BOOT_PCT" and (1 <= e <= 7 or e == 63):
        few = few_runs_or_events(used, ci_level, row["ci_lo"], row["ci_hi"])
        if few is not None:
            row["ci_lo"], row["ci_hi"], row["method"] = few
    row["undefined_replicates"] = sum(1 for v in reps if v is None)
    return row


def pearson(xs, ys):
    if len(xs) < 3:
        return None
    x = np.array(xs, dtype=float)
    y = np.array(ys, dtype=float)
    if np.all(x == x[0]) or np.all(y == y[0]):
        return None
    return float(np.corrcoef(x, y)[0, 1])


def pair_row(e, form, p_a, p_b, ci_level, cell_a, cell_b):
    """Both cells hold OK runs only; the common runs in ascending run number."""
    bm = {c["run"]: c for c in cell_b}
    runs = sorted(r["run"] for r in cell_a if r["run"] in bm)
    am = {c["run"]: c for c in cell_a}
    ma = [am[r] for r in runs]
    mb = [bm[r] for r in runs]
    row = dict(n_common=len(runs))
    if form == "MEAN":
        pairs = [(x["y"], y["y"]) for x, y in zip(ma, mb) if x["has_y"] and y["has_y"]]
        d = [u - v for u, v in pairs]
        r = len(d)
        row["diff"] = float(sum(Fraction(v) for v in d) / r) if r else None
        if r >= 2:
            sd = 0.0 if all(v == d[0] for v in d) else float(np.std(np.array(d), ddof=1))
            t = float(stats.t.ppf(1 - (1 - ci_level) / 2, r - 1))
            se = sd / math.sqrt(r)
            row.update(ci_lo=row["diff"] - t * se, ci_hi=row["diff"] + t * se, method="T")
            if sd > 0:
                row["p"] = 2 * float(stats.t.sf(math.sqrt(r) * abs(float(np.mean(d))) / sd, r - 1))
        row["r_ab"] = pearson([u for u, v in pairs], [v for u, v in pairs])
        return row
    ea, eb = est(form, p_a, ma), est(form, p_b, mb)
    row["diff"] = None if ea is None or eb is None else ea - eb
    if form != "QUANT":
        prs = [(x["a"] / x["b"], y["a"] / y["b"]) for x, y in zip(ma, mb) if x["b"] > 0 and y["b"] > 0]
        row["r_ab"] = pearson([u for u, v in prs], [v for u, v in prs])
    if row["diff"] is None or len(ma) < 2:
        return row
    if form == "QUANT" and not (quantile_has_interval(p_a, sum(len(r["s"]) for r in ma), ci_level) and
                                quantile_has_interval(p_b, sum(len(r["s"]) for r in mb), ci_level)):
        return row
    reps = []
    for rep in resample_indices(e, len(ma)):
        va = est(form, p_a, [ma[u] for u in rep])
        vb = est(form, p_b, [mb[u] for u in rep])
        reps.append(None if va is None or vb is None else va - vb)
    row["ci_lo"], row["ci_hi"], row["method"] = percentile_interval(reps, ci_level)
    row["undefined_replicates"] = sum(1 for v in reps if v is None)
    return row


def run(run_no, a=0.0, b=0.0, n=0, nt=0, s=(), y=None):
    return dict(run=run_no, a=a, b=b, n=n, nt=nt, s=list(s), has_y=y is not None, y=0.0 if y is None else y)


def show(name, row):
    print(name)
    for k, v in row.items():
        print("   %-21s %r" % (k, v))


def main():
    a = [4, 9, 1, 16, 25, 0, 36, 9, 4, 49, 1, 16]
    b = [2, 3, 1, 4, 5, 1, 4, 3, 2, 5, 1, 4]
    rms = [run(r, a=a[r], b=b[r], n=b[r], nt=b[r]) for r in range(12)]
    show("DESC RMS e = 10, ci_level 0.90", desc_row(10, "RMS", 0.0, 0.90, rms))
    show("DESC RMS e = 10, ci_level 0.95", desc_row(10, "RMS", 0.0, 0.95, rms))
    s = [[1, 4, 9], [2, 2], [0, 5, 7, 8], [3], [6, 6, 10], [1, 2], [4, 11], [0, 3, 3]]
    for p in (0.5, 0.95):
        show("DESC QUANT e = 29, p = %s" % p, desc_row(29, "QUANT", p, 0.95,
                                                       [run(r, n=len(s[r]), nt=3, s=s[r]) for r in range(8)]))
    y = [0.5, 1.25, None, 2.0, 0.75, 1.5, 3.0, 0.25, 1.0]
    show("DESC MEAN e = 8, run 2 without y", desc_row(8, "MEAN", 0.0, 0.95,
                                                      [run(r, n=2, nt=2, y=y[r]) for r in range(9)]))

    a_sse, b_sse, cnt = [9, 25, 4, 36, 16, 1], [4, 16, 9, 25, 9, 4], [3, 5, 2, 4, 4, 1]
    show("PAIR RMS e = 10", pair_row(10, "RMS", 0.0, 0.0, 0.95, [run(r, a=a_sse[r], b=cnt[r]) for r in range(6)],
                                     [run(r, a=b_sse[r], b=cnt[r]) for r in range(6)]))
    qa = [[1, 2, 4], [0, 3], [2, 2, 5, 7], [1], [3, 6]]
    qb = [[0, 1, 2], [1, 3], [2, 4, 4, 5], [0], [2, 3]]
    for p in (0.5, 0.95):
        show("PAIR QUANT e = 28, p_a = p_b = %s" % p, pair_row(28, "QUANT", p, p, 0.95,
                                                               [run(r, s=qa[r]) for r in range(5)],
                                                               [run(r, s=qb[r]) for r in range(5)]))
    ya = [1.5, 2.0, 0.75, None, 3.25, 2.5, 1.0]
    yb = [1.0, 2.5, 0.5, 1.75, 2.0, None, 0.25]
    show("PAIR MEAN e = 8, an undefined y on each side", pair_row(8, "MEAN", 0.0, 0.0, 0.95,
                                                                  [run(r, y=ya[r]) for r in range(7)],
                                                                  [run(r, y=yb[r]) for r in range(7)]))
    show("PAIR RATIO e = 2, run 2 without an evaluated target",
         pair_row(2, "RATIO", 0.0, 0.0, 0.95, [run(0, a=2, b=4), run(1, a=1, b=4), run(2)],
                  [run(0, a=0, b=4), run(1, a=1, b=4), run(2)]))

    dl_a = [run(r, a=1, b=4) if r > 5 else run(r) for r in range(10)]
    dl_b = [run(r, a=2, b=4) if r < 4 else run(r) for r in range(10)]
    show("DESC RATIO e = 27, cell A without a job in runs 0 - 5", desc_row(27, "RATIO", 0.0, 0.95, dl_a))
    show("DESC RATIO e = 27, cell B without a job in runs 4 - 9", desc_row(27, "RATIO", 0.0, 0.95, dl_b))
    show("PAIR RATIO e = 27, cell B against cell A", pair_row(27, "RATIO", 0.0, 0.0, 0.95, dl_b, dl_a))
    for e in (1, 3):
        show("DESC RATIO e = %d, run 2 without an evaluated target" % e,
             desc_row(e, "RATIO", 0.0, 0.95, [run(0, a=1, b=4), run(1, a=1, b=4), run(2)]))

    def failures(e, n, x, ci_level=0.95):
        return desc_row(e, "RATIO", 0.0, ci_level, [run(r, a=v, b=n, n=n, nt=n) for r, v in enumerate(x)])

    show("DESC RATIO e = 1, no failure in 30 runs of 100 targets", failures(1, 100, [0] * 30))
    show("DESC RATIO e = 1, three failures in 30 runs of 100 targets",
         failures(1, 100, [1 if r in (4, 11, 25) else 0 for r in range(30)]))
    show("DESC RATIO e = 3, 20 failures of 480 targets in three of twelve runs",
         failures(3, 40, [0, 0, 9, 0, 0, 0, 7, 0, 0, 0, 0, 4]))
    show("DESC RATIO e = 7, 478 of 480 targets without a miss", failures(7, 40, [40, 40, 39, 40, 40, 40, 40, 40, 39, 40, 40, 40]))
    x = [2, 1, 3, 2, 0, 4, 2, 1, 3, 2]
    show("DESC RATIO e = 1, 20 failures of 400 targets in ten runs", failures(1, 40, x))
    show("DESC RATIO e = 1, 60 failures of 1200 targets in 30 runs", failures(1, 40, 3 * x))
    show("DESC RATIO e = 1, one failure of 40 targets in each of 30 runs", failures(1, 40, [1] * 30))
    show("DESC RATIO e = 1, the same without the failure of run 7", failures(1, 40, [int(r != 7) for r in range(30)]))
    show("DESC RATIO e = 1, two failures of 40 targets in each of 29 runs", failures(1, 40, [2] * 29))
    show("DESC RATIO e = 7, 39 of 40 targets in each of 30 runs", failures(7, 40, [39] * 30))
    show("DESC RATIO e = 7, the same with all 40 in run 7", failures(7, 40, [39 + int(r == 7) for r in range(30)]))
    show("DESC RATIO e = 1, no failure in 30 runs of 100 targets, ci_level 0.90", failures(1, 100, [0] * 30, 0.90))


if __name__ == "__main__":
    main()
