# SPDX-License-Identifier: MIT
"""ref_stat_rows.py -- reference values of CH11 DESC rows and paired-comparison rows, written from the chapter text
alone: the estimators of the 11.10.4 method table (RATIO, RMS, MEAN, QUANT with the nearest-rank quantile of
EQ-11-041), the run-level percentile bootstrap of EQ-11-043 with its own CH03 key stream (SplitMix64 keys, purpose
10, run index 2^64 - 1, entity e, index b; uniform_int by rejection sampling) and exact rational ranks,
and for the paired row of 11.10.7 the common-run set, the paired bootstrap of the difference, the paired t interval
and p value (SciPy t), and r_AB (Pearson over the per-run values).

It prints the values of the cases that tests/unit/eval_stats/test_rows.cpp ("DESC row intervals against the
independent recomputation") and tests/unit/eval_stats/test_paired.cpp ("Pair rows against the independent
recomputation") hold, with M = 20261023 and N_boot = 9999.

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
    """EQ-11-043 percentile ranks in exact arithmetic; a is a Fraction."""
    return math.floor((n_def + 1) * a), math.ceil((n_def + 1) * (1 - a))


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
    lo, hi = exact_ranks(len(defined), (1 - Fraction(str(ci_level))) / 2)
    if not (1 <= lo <= len(defined) and 1 <= hi <= len(defined)):
        return None, None, "W-BOOTUNDEF"
    return defined[lo - 1], defined[hi - 1], "BOOT_PCT"


def desc_row(e, form, p, ci_level, runs):
    used = [r for r in runs if not (form == "MEAN" and not r["has_y"])]
    row = dict(estimate=est(form, p, used), n_runs=len(used), n_targets=sum(r["nt"] for r in used),
               n_samples=sum(r["n"] for r in used))
    if row["estimate"] is None or len(used) <= 1:
        return row
    reps = [est(form, p, [used[u] for u in rep]) for rep in resample_indices(e, len(used))]
    row["ci_lo"], row["ci_hi"], row["method"] = percentile_interval(reps, ci_level)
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
        row["diff"] = float(sum(Fraction(v) for v in d) / r)
        if r >= 2:
            sd = float(np.std(np.array(d), ddof=1))
            t = float(stats.t.ppf(1 - (1 - ci_level) / 2, r - 1))
            se = sd / math.sqrt(r)
            row.update(ci_lo=row["diff"] - t * se, ci_hi=row["diff"] + t * se, method="T",
                       p=2 * float(stats.t.sf(math.sqrt(r) * abs(float(np.mean(d))) / sd, r - 1)))
        row["r_ab"] = pearson([u for u, v in pairs], [v for u, v in pairs])
        return row
    ea, eb = est(form, p_a, ma), est(form, p_b, mb)
    row["diff"] = None if ea is None or eb is None else ea - eb
    if form != "QUANT":
        prs = [(x["a"] / x["b"], y["a"] / y["b"]) for x, y in zip(ma, mb) if x["b"] > 0 and y["b"] > 0]
        row["r_ab"] = pearson([u for u, v in prs], [v for u, v in prs])
    if len(ma) < 2:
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
    show("DESC QUANT e = 29, p = 0.95", desc_row(29, "QUANT", 0.95, 0.95,
                                                 [run(r, n=len(s[r]), nt=3, s=s[r]) for r in range(8)]))
    y = [0.5, 1.25, None, 2.0, 0.75, 1.5, 3.0, 0.25, 1.0]
    show("DESC MEAN e = 8, run 2 without y", desc_row(8, "MEAN", 0.0, 0.95,
                                                      [run(r, n=2, nt=2, y=y[r]) for r in range(9)]))

    a_sse, b_sse, cnt = [9, 25, 4, 36, 16, 1], [4, 16, 9, 25, 9, 4], [3, 5, 2, 4, 4, 1]
    show("PAIR RMS e = 10", pair_row(10, "RMS", 0.0, 0.0, 0.95, [run(r, a=a_sse[r], b=cnt[r]) for r in range(6)],
                                     [run(r, a=b_sse[r], b=cnt[r]) for r in range(6)]))
    qa = [[1, 2, 4], [0, 3], [2, 2, 5, 7], [1], [3, 6]]
    qb = [[0, 1, 2], [1, 3], [2, 4, 4, 5], [0], [2, 3]]
    show("PAIR QUANT e = 28, p_a = p_b = 0.95", pair_row(28, "QUANT", 0.95, 0.95, 0.95,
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


if __name__ == "__main__":
    main()
