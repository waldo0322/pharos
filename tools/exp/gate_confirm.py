# SPDX-License-Identifier: MIT
"""Gate-confirmation statistics (CH14 14.5.12) from campaign batch files.

Usage (standard library only, Python 3.11 or later; run from any folder):
  python -I -B tools/exp/gate_confirm.py cells <campaign_dir> --out <file.csv>
  python -I -B tools/exp/gate_confirm.py checklist <root> --out <DIR>
  python -I -B tools/exp/gate_confirm.py item4 <root> --out <DIR>

Inputs are campaign outputs of CH12 12.10 (batch_runs.csv or batch_runs.csv.gz, batch_cells.csv,
campaign_manifest.json) of the fixtures tests/campaigns/gate_confirm_*.toml.

`cells` writes one row per cell of one campaign: arm, axis values, runs, all-cause failures and the F0 / F1 / F2A /
F2B / F3 split (sums of the run rows FAIL_FRAC, FAIL_F0_FRAC, ... of batch_runs.csv, all stages, OK runs), and the
metric-1 `ALL` DECISION row of batch_cells.csv (estimate, bounds, decision, last stage).

`checklist` reads the campaign folders under <root>, each named by its campaign id, and writes
  <DIR>/summary.csv          one row per checklist item and cell group
  <DIR>/item1_decisions.csv  the 24 UNION-16 DECISION rows of GC-1 (and of the w = 1 rerun)
  <DIR>/item2_mcnemar.csv    per target and comparison: discordant pairs, tested-side count, one-sided p
  <DIR>/item4_gc6.csv        per TST-TRK-018 cell: existence, covariance and total F2A, bounds and coverage
  <DIR>/item6_fisher.csv     per UNION-16-Q cell: two-sided Fisher exact p against the ADR-0704 research row
  <DIR>/item3_gc3.csv        per GC-3 cell pair: paired upper bounds of the failure indicator and of EVAL_SWAP swaps
  <DIR>/outside_gc1.csv      outside the checklist: GC-1 UNION-16 against COMMON-16 and against UNION-16-Q per cell,
                             stage-1 pairs and the exact two-sided McNemar p (CH11 EQ-11-048)
Campaign ids: GATE-CONFIRM-GC1, -GC2A, -GC2B (run-index block w = 0), the same with suffix -W1 (w = 1),
GATE-CONFIRM-GC6-C<cc> (w = 0) or GATE-CONFIRM-GC6-W2-C<cc> (w = 2), GATE-CONFIRM-GC3-PAR and -GC3-CROSS. A missing campaign gives rows
with verdict `not run`.

Rules (CH14 14.5.12 freeze checklist):
  item 1  every GC-1 UNION-16 cell has metric-1 ALL DECISION = PASS (per-target 4 %, CH11 EQ-11-045).
  item 2  per target, pairs of equal run index in the two UNION-16 cells (stage-1 runs that are OK in both cells,
          CH11 11.10.7); n_d pairs fail in exactly one cell, n_+ of them in the tested cell (0.5 s, FAST, tenfold
          RCS); p = 1 - F_Bin(n_+ - 1; n_d, 1/2), 1 for n_d = 0, exact rational arithmetic. Met when p > 0.05 for
          every target in all three comparisons.
  item 3  per GC-3 cell pair (UNION-16, COMB-P99) with equal axis values: run differences d_r = y_r(UNION-16) -
          y_r(COMB-P99) by run index (OK in both); upper bound mean + t_{0.95, n-1} se (CH14 EQ-14-032 form);
          Use a separate all-cause failure indicator for each target and the total EVAL_SWAP count per run.
          The inclusive upper limits are +0.02 and +0.02 swaps per run. Apply both tests with updates ON and OFF.
          item3_events.csv records the EVAL_MISASSOC and EVAL_SWAP counts by cell and event target.
  item 4  per TST-TRK-018 cell: x = FAILED/F2A/EXISTENCE target outcomes, n = 3000 OK single-target runs
          including F0. Compare the one-sided 95% upper bound with 0.01. Preserve the historical total-F2A verdict.
          Read batch_cells.csv and runfolders.csv (or individual targets.csv files). The item4 subcommand reads
          only GC-6 and writes its summary to item4_summary.csv. Use a separate input root for each block.
          existence_verdict gives the current per-cell decision. The legacy columns verdict and cp_upper_0.05
          reproduce the total-F2A comparison. Bounds in incomplete rows describe only the recorded OK runs. For a closing w = 2 report, supply --release-exe PATH to item4 or
          checklist so the manifest hashes can be compared with the designated release executable.
  item 6  per GC-1 UNION-16-Q cell: two-sided Fisher exact test of (x, n) against the research row of the ADR-0704
          context table (threshold 16, miss update F_chi2_3(16); T3 - T5 with 1000 runs, the others with 200);
          met when min(1, 24 min p) > alpha_S = 0.01; and items 1 - 2 again on the w = 1 block.
Exit codes: 0 done; 2 a missing or malformed input file.
"""
import argparse
import csv
import gzip
import hashlib
import io
import json
import math
import pathlib
import re
import sys
from collections import Counter
from fractions import Fraction

FAIL_TOKENS = ("FAIL_FRAC", "FAIL_F0_FRAC", "FAIL_F1_FRAC", "FAIL_F2A_FRAC", "FAIL_F2B_FRAC", "FAIL_F3_FRAC")
CAUSES = ("F0", "F1", "F2A", "F2B", "F3")
RUN_TOKENS = FAIL_TOKENS + ("N_SWAP",)

ALPHA_ITEM2 = 0.05
ALPHA_S = 0.01            # vv.show_alpha (CH14 INF-VVSTAT-v1, EQ-14-019)
F_FD = 0.01               # CH14 EQ-14-024
N_GC6 = 3000              # CH14 14.5.8
GC6_CELLS = 64
LIMIT_FAIL = 0.02
LIMIT_SWAP = 0.02

TARGETS = ("T1", "T2", "T3", "T4", "T5", "T6")
DECLARED_RCS = {"T1": 4.0, "T2": 2.0, "T3": 1.5, "T4": 1.7, "T5": 1.2, "T6": 1.9}   # CH10 10.3.2
PERIODS_US = (500000, 750000, 1000000, 1500000)

# ADR-0704 context table, row "Mode union, threshold 16 (research run)": loss percentages T1 ... T6 per period.
# T3 - T5 cells used 1000 runs, the others 200 (docs/D_design_decisions.md, ADR-0704 Context).
RESEARCH_PCT = {500000: (0.0, 0.0, 1.5, 1.4, 1.6, 0.0), 750000: (0.0, 0.0, 1.5, 1.7, 2.0, 0.0),
                1000000: (0.0, 0.0, 1.5, 1.4, 2.1, 0.5), 1500000: (0.0, 0.0, 1.6, 1.6, 1.6, 0.5)}
RESEARCH_RUNS = {"T1": 200, "T2": 200, "T3": 1000, "T4": 1000, "T5": 1000, "T6": 200}


class InputError(Exception):
    pass


# ---------------------------------------------------------------- statistics

def mcnemar_one_sided(n_plus, n_d):
    """1 - F_Bin(n_plus - 1; n_d, 1/2), exact; 1 for n_d = 0."""
    if n_d == 0:
        return 1.0
    if not 0 <= n_plus <= n_d:
        raise ValueError("n_plus outside [0, n_d]")
    tail = sum(math.comb(n_d, k) for k in range(n_plus, n_d + 1))
    return float(Fraction(tail, 2 ** n_d))


def binom_cdf(x, n, p):
    """F_Bin(x; n, p) by summing log-space terms upward from 0 (x small against n here)."""
    if x < 0:
        return 0.0
    if x >= n or p <= 0.0:
        return 1.0
    if p >= 1.0:
        return 0.0
    lp, lq = math.log(p), math.log1p(-p)
    logs = [math.lgamma(n + 1) - math.lgamma(i + 1) - math.lgamma(n - i + 1) + i * lp + (n - i) * lq
            for i in range(x + 1)]
    top = max(logs)
    return min(1.0, math.exp(top) * sum(math.exp(v - top) for v in logs))


def cp_upper(x, n, a):
    """One-sided Clopper-Pearson upper bound U_a(x, n): F_Bin(x; n, U) = a; 1 for x = n (CH11 EQ-11-042)."""
    if not 0 <= x <= n or n <= 0:
        raise ValueError("x outside [0, n]")
    if x == n:
        return 1.0
    lo, hi = x / n, 1.0
    for _ in range(200):
        mid = 0.5 * (lo + hi)
        if binom_cdf(x, n, mid) > a:
            lo = mid
        else:
            hi = mid
    return 0.5 * (lo + hi)


def fisher_two_sided(x1, n1, x2, n2):
    """Two-sided Fisher exact p of the 2 x 2 table (x1, n1 - x1; x2, n2 - x2): the sum of the conditional
    hypergeometric probabilities not above that of the observed table, in exact integer arithmetic."""
    if not (0 <= x1 <= n1 and 0 <= x2 <= n2):
        raise ValueError("counts outside their totals")
    m = x1 + x2
    lo, hi = max(0, m - n2), min(m, n1)
    terms = {k: math.comb(n1, k) * math.comb(n2, m - k) for k in range(lo, hi + 1)}
    obs = terms[x1]
    num = sum(t for t in terms.values() if t <= obs)
    return float(Fraction(num, math.comb(n1 + n2, m)))


def _betacf(a, b, x):
    tiny = 1e-300
    qab, qap, qam = a + b, a + 1.0, a - 1.0
    c, d = 1.0, 1.0 - qab * x / qap
    d = 1.0 / (d if abs(d) > tiny else tiny)
    h = d
    for m in range(1, 10000):
        m2 = 2 * m
        aa = m * (b - m) * x / ((qam + m2) * (a + m2))
        d = 1.0 + aa * d
        d = 1.0 / (d if abs(d) > tiny else tiny)
        c = 1.0 + aa / c
        c = c if abs(c) > tiny else tiny
        h *= d * c
        aa = -(a + m) * (qab + m) * x / ((a + m2) * (qap + m2))
        d = 1.0 + aa * d
        d = 1.0 / (d if abs(d) > tiny else tiny)
        c = 1.0 + aa / c
        c = c if abs(c) > tiny else tiny
        delta = d * c
        h *= delta
        if abs(delta - 1.0) < 1e-16:
            return h
    raise ArithmeticError("incomplete beta: continued fraction did not converge")


def betainc(a, b, x):
    """Regularized incomplete beta I_x(a, b)."""
    if x <= 0.0:
        return 0.0
    if x >= 1.0:
        return 1.0
    lbt = math.lgamma(a + b) - math.lgamma(a) - math.lgamma(b) + a * math.log(x) + b * math.log1p(-x)
    if x < (a + 1.0) / (a + b + 2.0):
        return math.exp(lbt) * _betacf(a, b, x) / a
    return 1.0 - math.exp(lbt) * _betacf(b, a, 1.0 - x) / b


def t_cdf(t, df):
    tail = 0.5 * betainc(0.5 * df, 0.5, df / (df + t * t))
    return 1.0 - tail if t >= 0.0 else tail


def t_quantile(q, df):
    """t_{q, df} for 0.5 < q < 1 by bisection of t_cdf."""
    if not 0.5 < q < 1.0 or df < 1:
        raise ValueError("t_quantile needs 0.5 < q < 1 and df >= 1")
    lo, hi = 0.0, 1.0
    while t_cdf(hi, df) < q:
        hi *= 2.0
    for _ in range(200):
        mid = 0.5 * (lo + hi)
        if t_cdf(mid, df) < q:
            lo = mid
        else:
            hi = mid
    return 0.5 * (lo + hi)


def paired_upper(diffs, q=0.95):
    """mean + t_{q, n-1} se of paired differences (CH14 EQ-14-032 form); (mean, se, bound)."""
    n = len(diffs)
    if n < 2:
        raise ValueError("a paired bound needs at least two pairs")
    total = 0.0
    for d in diffs:
        total += d
    mean = total / n
    if all(d == diffs[0] for d in diffs):
        return diffs[0], 0.0, diffs[0]
    ss = 0.0
    for d in diffs:
        ss += (d - mean) * (d - mean)
    se = math.sqrt(ss / (n - 1)) / math.sqrt(n)
    return mean, se, mean + t_quantile(q, n - 1) * se


# ---------------------------------------------------------------- batch files

def _open_text(path):
    if path.suffix == ".gz":
        return io.TextIOWrapper(gzip.open(path, "rb"), encoding="utf-8", newline="")
    return open(path, encoding="utf-8", newline="")


def _num(text):
    return float(text) if text != "" else None


class Campaign:
    """Cells and runs of one campaign folder."""

    def __init__(self, folder):
        self.folder = pathlib.Path(folder)
        man = self.folder / "campaign_manifest.json"
        if not man.is_file():
            raise InputError(f"{man}: missing")
        self.manifest = json.loads(man.read_text(encoding="utf-8"))
        self.id = self.manifest["campaign"]["id"]
        self.cells = {c["cell"]: c for c in self.manifest["cells"] if not c["excluded"]}
        self.decision = {}
        self.runs = {}
        self._read_cells()
        self._read_runs()

    def _read_cells(self):
        path = self.folder / "batch_cells.csv"
        if not path.is_file():
            raise InputError(f"{path}: missing")
        with _open_text(path) as f:
            for r in csv.DictReader(f):
                if r["row_kind"] == "DECISION" and r["e"] == "1" and r["group"] == "ALL":
                    self.decision[int(r["cell"])] = r

    def _read_runs(self):
        path = self.folder / "batch_runs.csv"
        if not path.is_file():
            path = self.folder / "batch_runs.csv.gz"
        if not path.is_file():
            raise InputError(f"{self.folder}: no batch_runs.csv")
        with _open_text(path) as f:
            for r in csv.DictReader(f):
                if r["metric"] not in RUN_TOKENS or r["group"] != "ALL":
                    continue
                key = (int(r["cell"]), int(r["run"]))
                run = self.runs.get(key)
                if run is None:
                    run = {"stage": int(r["stage"]), "status": r["status"], "exploratory": r["exploratory"],
                           "hash16": r["result_hash16"]}
                    self.runs[key] = run
                if (r["metric"] in run or int(r["stage"]) != run["stage"] or r["status"] != run["status"]):
                    raise InputError(f"{path}: duplicate or inconsistent metric for cell/run {key}")
                run[r["metric"]] = (_num(r["a"]), _num(r["b"]), _num(r["y"]), _num(r["value"]))

    def cell_runs(self, cell, stage1_only=False):
        out = {}
        for (c, r), run in self.runs.items():
            if c == cell and (not stage1_only or run["stage"] == 1):
                out[r] = run
        return out

    def find(self, arm=None, **values):
        """Cells of this arm whose manifest values equal `values` (keys given with '.' and '[]' kept)."""
        hits = []
        for cell, c in sorted(self.cells.items()):
            if arm is not None and c["arm"] != arm:
                continue
            if all(c["values"].get(k) == v for k, v in values.items()):
                hits.append(cell)
        return hits


def failure_counts(camp, cell):
    """(runs OK, all-cause failures, {cause: count}, runs not OK) over all stages of a cell."""
    n_ok, fails, causes, other = 0, 0, {c: 0 for c in CAUSES}, 0
    for run in camp.cell_runs(cell).values():
        if run["status"] != "OK":
            other += 1
            continue
        n_ok += 1
        fails += int(run["FAIL_FRAC"][0])
        for cause, tok in zip(CAUSES, FAIL_TOKENS[1:]):
            causes[cause] += int(run[tok][0])
    return n_ok, fails, causes, other


def _text(v):
    return v if isinstance(v, str) else json.dumps(v, separators=(",", ":"))


def cell_rows(camp):
    keys = []
    for c in camp.cells.values():
        for k in c["values"]:
            if k not in keys:
                keys.append(k)
    head = ["cell", "arm"] + keys + ["runs_ok", "runs_not_ok", "fail_all", "F0", "F1", "F2A", "F2B", "F3",
                                     "dec_estimate", "dec_ci_lo", "dec_ci_hi", "dec_n_runs", "decision", "stage_max",
                                     "exploratory"]
    rows = []
    for cell in sorted(camp.cells):
        c = camp.cells[cell]
        n_ok, fails, causes, other = failure_counts(camp, cell)
        d = camp.decision.get(cell, {})
        vals = [_text(c["values"][k]) if k in c["values"] else "" for k in keys]
        rows.append([cell, c["arm"] or ""] + vals + [n_ok, other, fails] + [causes[x] for x in CAUSES] +
                    [d.get("estimate", ""), d.get("ci_lo", ""), d.get("ci_hi", ""), d.get("n_runs", ""),
                     d.get("decision", ""), d.get("stage_max", ""), d.get("exploratory", "")])
    return head, rows


# ---------------------------------------------------------------- checklist items

def pair_counts(camp_a, cell_a, camp_b, cell_b):
    """Stage-1 pairs OK in both cells: (pairs, n_d, n_a) with n_a pairs failing only in cell a."""
    ra, rb = camp_a.cell_runs(cell_a, True), camp_b.cell_runs(cell_b, True)
    pairs = n_d = n_a = 0
    for r in sorted(set(ra) & set(rb)):
        if ra[r]["status"] != "OK" or rb[r]["status"] != "OK":
            continue
        pairs += 1
        fa, fb = ra[r]["FAIL_FRAC"][0] > 0, rb[r]["FAIL_FRAC"][0] > 0
        if fa != fb:
            n_d += 1
            n_a += int(fa)
    return pairs, n_d, n_a


def _one(hits, what):
    if len(hits) != 1:
        raise InputError(f"{what}: {len(hits)} matching cells")
    return hits[0]


def item1(camp):
    rows = []
    for t in TARGETS:
        for p in PERIODS_US:
            cell = _one(camp.find("UNION-16", **{"target[t].preset": t, "alg.edf.aircraft.period_us": [str(p)]}),
                        f"{camp.id} UNION-16 {t} {p}")
            n_ok, fails, causes, _ = failure_counts(camp, cell)
            d = camp.decision[cell]
            rows.append([camp.id, cell, t, p, n_ok, fails, d["estimate"], d["ci_lo"], d["ci_hi"], d["decision"]])
    return rows


def item2(gc1, gc2a, gc2b):
    rows = []
    for t in TARGETS:
        a = _one(gc1.find("UNION-16", **{"target[t].preset": t, "alg.edf.aircraft.period_us": ["500000"]}), t)
        b = _one(gc1.find("UNION-16", **{"target[t].preset": t, "alg.edf.aircraft.period_us": ["1000000"]}), t)
        rows.append(_item2_row("period 0.5 s vs 1 s", gc1, a, gc1, b, t))
    for t in TARGETS:
        a = _one(gc2a.find("UNION-16", **{"target[t].preset": t, "models.MDL-RRM-RELOOK-v1": "FAST"}), t)
        b = _one(gc2a.find("UNION-16", **{"target[t].preset": t, "models.MDL-RRM-RELOOK-v1": "NOMINAL"}), t)
        rows.append(_item2_row("relook FAST vs NOMINAL", gc2a, a, gc2a, b, t))
    for t in TARGETS:
        cells = gc2b.find("UNION-16", **{"target[t].preset": t})
        if len(cells) != 2:
            raise InputError(f"{gc2b.id} UNION-16 {t}: {len(cells)} cells")
        rcs = {c: float(gc2b.cells[c]["values"]["target[t].rcs_mean_m2"]) for c in cells}
        b = _one([c for c in cells if rcs[c] == DECLARED_RCS[t]], f"{t} declared RCS")
        a = _one([c for c in cells if rcs[c] == 10.0 * DECLARED_RCS[t]], f"{t} tenfold RCS")
        rows.append(_item2_row("mean RCS tenfold vs declared", gc2b, a, gc2b, b, t))
    return rows


def _item2_row(comp, ca, a, cb, b, t):
    pairs, n_d, n_plus = pair_counts(ca, a, cb, b)
    p = mcnemar_one_sided(n_plus, n_d)
    fa, fb = failure_counts(ca, a)[1], failure_counts(cb, b)[1]
    return [ca.id, comp, t, a, b, pairs, n_d, n_plus, repr(p), "pass" if p > ALPHA_ITEM2 else "fail", fa, fb]


GC6_FIELDS = ("campaign", "c", "round", "run_index_base", "runs_ok", "runs_not_ok", "confirmed", "fail_all",
              "F0", "F1", "F2A", "F2B", "F3", "F2A_existence", "F2A_covariance", "existence_upper95",
              "covariance_upper95", "total_upper95", "existence_upper95_confirmed", "total_upper95_confirmed",
              "existence_verdict", "historical_total_verdict", "values", "cp_upper_0.05", "verdict")


def gc6_outcomes(folder, cell, base, n):
    counts = Counter()
    path = folder / "runfolders.csv"
    if path.is_file():
        with _open_text(path) as stream:
            row = _one(list(csv.DictReader(stream)), str(path))
        if int(row["cell"]) != cell or int(row["runs_read"]) != n:
            raise InputError(f"{path}: wrong cell or number of runs")
        for entry in row["outcomes"].split(";"):
            key, value = entry.split("=")
            if key in counts or not value.isdecimal() or len(key.split("/")) != 3:
                raise InputError(f"{path}: invalid or duplicate outcome {entry}")
            counts[key] = int(value)
    else:
        seen = set()
        for path in folder.rglob("targets.csv"):
            with _open_text(path) as stream:
                row = _one(list(csv.DictReader(stream)), str(path))
            run = int(row["run"])
            if run in seen or not base <= run < base + N_GC6:
                raise InputError(f"{path}: duplicate or out-of-block run {run}")
            seen.add(run)
            counts["/".join(row[key] for key in ("state", "cause", "sub"))] += 1
    if sum(counts.values()) != n:
        raise InputError(f"{folder}: target outcome total differs from OK run count")
    return counts


def gc6_row(folder, c):
    manifest = json.loads((folder / "campaign_manifest.json").read_text(encoding="utf-8"))
    config = manifest["campaign"]
    entry = _one([entry for entry in manifest["cells"] if not entry["excluded"]], str(folder))
    cell = int(entry["cell"])
    base = int(config["run_index_base"])
    block, remainder = divmod(base - 10**6 * c, 2**28)
    expected = f"GATE-CONFIRM-GC6-C{c:02d}" if block == 0 else f"GATE-CONFIRM-GC6-W{block}-C{c:02d}"
    if (config["id"] != folder.name or folder.name != expected or config["cell_kind"] != "LOOK"
            or int(config["master_seed"]) != 20261111 or remainder or block not in (0, 2)):
        raise InputError(f"{folder}: wrong campaign identity, seed or run-index base")
    row_data = {"campaign": folder.name, "c": c, "round": block, "run_index_base": base,
                "values": json.dumps(entry["values"], separators=(",", ":")),
                "exe_sha256": manifest["build"]["exe_sha256"]}
    records = {}
    with _open_text(folder / "batch_cells.csv") as stream:
        for row in csv.DictReader(stream):
            if int(row["cell"]) == cell and row["group"] == "ALL" and row["row_kind"] == "DESC":
                if row["metric"] in records:
                    raise InputError(f"{folder}: duplicate metric {row['metric']}")
                records[row["metric"]] = row
    all_runs = records["FAIL_FRAC"]
    n = int(all_runs["n_ok"])
    aborted, rejected = int(all_runs["n_abort"]), int(all_runs["n_rejected"])
    other = aborted + rejected
    counts = {key: int(value) for key, value in manifest["counts"].items()}
    if (min(counts.values()) < 0 or counts["OK"] != n or counts.get("REJECTED", 0) != rejected
            or sum(counts.values()) != n + other
            or not n + other <= int(config["runs_total"]) <= N_GC6):
        raise InputError(f"{folder}: manifest run counts disagree with batch records")
    row_data.update(runs_ok=n, runs_not_ok=other)
    if not n:
        row_data.update(existence_verdict="incomplete", historical_total_verdict="incomplete", verdict="incomplete")
        return row_data
    outcomes = gc6_outcomes(folder, cell, base, n)
    causes = Counter()
    for key, value in outcomes.items():
        state, cause, reason = key.split("/")
        if state == "FAILED":
            if cause not in CAUSES or (cause == "F2A" and reason not in ("COVARIANCE", "EXISTENCE")):
                raise InputError(f"{folder}: unexpected failure {key}")
            causes[cause] += value
        elif cause != "NONE" or state != "CENSORED":
            raise InputError(f"{folder}: unexpected outcome {key}")
    fails = sum(causes.values())
    for token, count in zip(FAIL_TOKENS, (fails, *(causes[name] for name in CAUSES))):
        metric = records[token]
        if (any(int(metric[key]) != n for key in ("n_ok", "n_runs", "n_targets", "n_samples"))
                or int(metric["n_abort"]) != aborted or int(metric["n_rejected"]) != rejected
                or not math.isclose(float(metric["estimate"]), count / n, rel_tol=0.0, abs_tol=1e-12)):
            raise InputError(f"{folder}: target outcomes disagree with {token}")
    confirmed = int(records["ACQ_DELAY_MEAN_US"]["n_samples"])
    if confirmed != n - causes["F0"]:
        raise InputError(f"{folder}: confirmation count disagrees with F0")
    exist = outcomes["FAILED/F2A/EXISTENCE"]
    cov = outcomes["FAILED/F2A/COVARIANCE"]
    total = causes["F2A"]
    ue, uv, ut = (cp_upper(x, n, 0.05) for x in (exist, cov, total))

    def verdict(bound):
        if n != N_GC6 or other:
            return "incomplete"
        return "pass" if bound <= F_FD else "fail"

    row_data.update({name: causes[name] for name in CAUSES})
    row_data.update(confirmed=confirmed, fail_all=fails, F2A_existence=exist, F2A_covariance=cov,
                    existence_upper95=ue, covariance_upper95=uv, total_upper95=ut,
                    existence_upper95_confirmed=cp_upper(exist, confirmed, 0.05) if confirmed else "",
                    total_upper95_confirmed=cp_upper(total, confirmed, 0.05) if confirmed else "",
                    existence_verdict=verdict(ue), historical_total_verdict=verdict(ut),
                    verdict=verdict(ut))
    row_data["cp_upper_0.05"] = ut
    return row_data


def item4_report(root, out, release_exe=None):
    rows = []
    groups = []
    folders = [d for d in root.iterdir() if d.is_dir() and d.name.startswith("GATE-CONFIRM-GC6-")]
    for d in folders:
        match = re.fullmatch(r"GATE-CONFIRM-GC6-(?:W2-)?C([0-9]{2})", d.name)
        if not match or int(match[1]) >= GC6_CELLS:
            raise InputError(f"{d}: unexpected GC-6 block or cell")
    fresh = any(d.name.startswith("GATE-CONFIRM-GC6-W2-") for d in folders)
    for c in range(GC6_CELLS):
        old = root / f"GATE-CONFIRM-GC6-C{c:02d}"
        folder = root / (f"GATE-CONFIRM-GC6-W2-C{c:02d}" if fresh else old.name)
        if fresh and old.exists():
            raise InputError(f"{root}: mixed run-index blocks")
        if folder.is_dir():
            row = gc6_row(folder, c)
            groups.append(row)
        else:
            row = {"campaign": folder.name, "c": c, "existence_verdict": "not run",
                   "historical_total_verdict": "not run", "verdict": "not run"}
        rows.append(row)
    blocks = {row["round"] for row in groups}
    if blocks == {2}:
        hashes = {row["exe_sha256"] for row in groups}
        if len(hashes) != 1:
            raise InputError(f"{root}: GC-6 campaigns use different executables")
        if release_exe is not None:
            with open(release_exe, "rb") as stream:
                if hashlib.file_digest(stream, "sha256").hexdigest() not in hashes:
                    raise InputError(f"{root}: campaign executable differs from the release executable")
    passed = sum(row["existence_verdict"] == "pass" for row in groups)
    verdict = "not run"
    value = ""
    if groups:
        bounds = [row["existence_upper95"] for row in groups if "existence_upper95" in row]
        value = f"{passed} of {len(groups)}; {max(bounds) if bounds else 'no bound'}"
        verdict = "not determined"
        if any(row["existence_verdict"] == "fail" for row in groups):
            verdict = "not met"
        elif passed == GC6_CELLS and blocks == {2} and release_exe is not None:
            verdict = "met"
    _write(out / "item4_gc6.csv", GC6_FIELDS, ([row.get(key, "") for key in GC6_FIELDS] for row in rows))
    return ["4", "GC-6 TST-TRK-018", len(groups), sum(row["runs_ok"] for row in groups),
            "cells with existence upper 95% <= 0.01 and maximum bound", value, "64 of 64", verdict]


def item6(gc1):
    rows = []
    for p in PERIODS_US:
        for i, t in enumerate(TARGETS):
            cell = _one(gc1.find("UNION-16-Q", **{"target[t].preset": t, "alg.edf.aircraft.period_us": [str(p)]}),
                        f"UNION-16-Q {t} {p}")
            n_ok, fails, _, _ = failure_counts(gc1, cell)
            n_h = RESEARCH_RUNS[t]
            x_h = round(RESEARCH_PCT[p][i] * n_h / 100.0)
            rows.append([gc1.id, cell, t, p, fails, n_ok, x_h, n_h, repr(fisher_two_sided(fails, n_ok, x_h, n_h))])
    return rows


def mcnemar_two_sided(n10, n01):
    """Exact two-sided McNemar p: min(1, 2 P(X >= max(n10, n01))), X ~ Bin(n10 + n01, 1/2); 1 without discordant
    pairs (CH11 EQ-11-048)."""
    n = n10 + n01
    if n == 0:
        return 1.0
    return min(1.0, 2.0 * mcnemar_one_sided(max(n10, n01), n))


def outside_gc1(gc1):
    """Comparisons outside the checklist on GC-1: UNION-16 against COMMON-16 and against UNION-16-Q, per cell."""
    rows = []
    for other in ("COMMON-16", "UNION-16-Q"):
        if not gc1.find(other):
            continue
        for t in TARGETS:
            for p in PERIODS_US:
                vals = {"target[t].preset": t, "alg.edf.aircraft.period_us": [str(p)]}
                a = _one(gc1.find("UNION-16", **vals), f"UNION-16 {t} {p}")
                b = _one(gc1.find(other, **vals), f"{other} {t} {p}")
                na, fa = failure_counts(gc1, a)[:2]
                nb, fb = failure_counts(gc1, b)[:2]
                pairs, n_d, n_a = pair_counts(gc1, a, gc1, b)
                rows.append([gc1.id, f"UNION-16 vs {other}", t, p, a, b, fa, na, fb, nb, pairs, n_a, n_d - n_a,
                             repr(mcnemar_two_sided(n_a, n_d - n_a))])
    return rows


def gc3_run(folder, index):
    failures = {}
    events = Counter()
    with _open_text(folder / "targets.csv") as stream:
        for row in csv.DictReader(stream):
            target = int(row["target_id"])
            if (int(row["run"]) != index or target in failures
                    or row["state"] not in ("CENSORED", "FAILED")):
                raise InputError(f"{folder}: invalid target outcome")
            failures[target] = int(row["state"] == "FAILED")
    if set(failures) != {0, 1}:
        raise InputError(f"{folder}: expected both fixture targets")
    with _open_text(folder / "eval_events.csv") as stream:
        for row in csv.DictReader(stream):
            kind = row["kind"]
            if kind in ("EVAL_SWAP", "EVAL_MISASSOC"):
                target = int(row["target_id"])
                if int(row["run"]) != index or target not in failures:
                    raise InputError(f"{folder}: event belongs to an unexpected run or target")
                events[target, kind] += 1
    return failures, events


def item3(camp):
    observations, event_rows = {}, []
    for cell, entry in sorted(camp.cells.items()):
        values = json.dumps(entry["values"], sort_keys=True, separators=(",", ":"))
        key = entry["arm"], values
        if key in observations:
            raise InputError(f"{camp.id}: duplicate axis values for {entry['arm']}")
        runs = {}
        totals = Counter()
        for index, batch in camp.cell_runs(cell).items():
            if batch["status"] != "OK":
                continue
            folder = camp.folder / f"c{cell:05d}" / f"r{index:05d}"
            failures, events = gc3_run(folder, index)
            swaps = sum(events[t, "EVAL_SWAP"] for t in failures)
            if (batch["FAIL_FRAC"][:2] != (sum(failures.values()), 2)
                    or batch["N_SWAP"][2] != swaps):
                raise InputError(f"{folder}: batch metrics disagree with target or event records")
            runs[index] = failures, swaps
            totals.update(events)
        observations[key] = cell, runs
        for target in (0, 1):
            event_rows.append([camp.id, cell, entry["arm"], values, target, len(runs),
                               totals[target, "EVAL_MISASSOC"], totals[target, "EVAL_SWAP"]])

    rows = []
    complete = True
    for suffix in ("", "-OFF"):
        union, baseline = "UNION-16" + suffix, "COMB-P99" + suffix
        settings = {v for arm, v in observations if arm in (union, baseline)}
        for values in sorted(settings):
            if (union, values) not in observations or (baseline, values) not in observations:
                complete = False
                continue
            cell, a = observations[union, values]
            base, b = observations[baseline, values]
            indices = sorted(a.keys() & b.keys())
            complete &= set(indices) == set(range(200)) == a.keys() == b.keys()
            if len(indices) < 2:
                continue
            ms, ss, us = paired_upper([a[r][1] - b[r][1] for r in indices])
            for target in (0, 1):
                mf, sf, uf = paired_upper([a[r][0][target] - b[r][0][target] for r in indices])
                rows.append([camp.id, cell, base, values, len(indices), mf, sf, uf,
                             "pass" if uf <= LIMIT_FAIL else "fail", ms, ss, us,
                             "pass" if us <= LIMIT_SWAP else "fail", target, union])
    config = camp.manifest["campaign"]
    complete &= (config.get("cell_kind") == "LOOK" and str(config.get("master_seed")) == "20261111"
                 and str(config.get("run_index_base")) == "0")
    if complete:
        arms = {"COMB-P99", "UNION-16", "COMMON-16", "UNION-P9999", "COMB-P99-OFF", "UNION-16-OFF"}
        axes = {values for _, values in observations}
        declared_axes = config.get("axes", [])
        expected = math.prod(len(axis["values"]) for axis in declared_axes)
        complete = (bool(declared_axes) and 0 < len(axes) == expected
                    and set(observations) == {(arm, values) for arm in arms for values in axes})
    return rows, event_rows, complete


# ---------------------------------------------------------------- output

def _write(path, head, rows):
    with open(path, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(head)
        w.writerows(rows)


def checklist(root, out, release_exe=None):
    root, out = pathlib.Path(root), pathlib.Path(out)
    out.mkdir(parents=True, exist_ok=True)
    camps = {}
    for d in sorted(root.iterdir()):
        if (d / "campaign_manifest.json").is_file() and not d.name.startswith("GATE-CONFIRM-GC6-"):
            camp = Campaign(d)
            camps[camp.id] = camp
    summary = []
    i1_rows, i2_rows = [], []
    for block, suffix in (("w=0", ""), ("w=1", "-W1")):
        gc1 = camps.get("GATE-CONFIRM-GC1" + suffix)
        item = "1" if block == "w=0" else "6"
        if gc1 is None:
            summary.append([item, f"GC-1 UNION-16 ({block})", 24, 0, "cells with DECISION PASS", "", "24 of 24",
                            "not run"])
        else:
            rows = item1(gc1)
            i1_rows += rows
            npass = sum(r[9] == "PASS" for r in rows)
            summary.append([item, f"GC-1 UNION-16 ({block})", len(rows), sum(r[4] for r in rows),
                            "cells with DECISION PASS", f"{npass} of {len(rows)}", "24 of 24",
                            "met" if npass == 24 else "not met"])
        gc2a, gc2b = camps.get("GATE-CONFIRM-GC2A" + suffix), camps.get("GATE-CONFIRM-GC2B" + suffix)
        if gc1 is None or gc2a is None or gc2b is None:
            summary.append([item if block == "w=1" else "2", f"GC-1/GC-2 UNION-16 ({block})", 36, 0,
                            "min one-sided McNemar p over 18 target comparisons", "", "> 0.05", "not run"])
            continue
        rows = item2(gc1, gc2a, gc2b)
        i2_rows += rows
        for comp in ("period 0.5 s vs 1 s", "relook FAST vs NOMINAL", "mean RCS tenfold vs declared"):
            sel = [r for r in rows if r[1] == comp]
            pmin = min(float(r[8]) for r in sel)
            summary.append(["2" if block == "w=0" else "6", f"{comp} UNION-16 ({block})", 2 * len(sel),
                            sum(r[5] for r in sel), "min one-sided McNemar p over 6 targets", repr(pmin), "> 0.05",
                            "met" if all(float(r[8]) > ALPHA_ITEM2 for r in sel) else "not met"])
    _write(out / "item1_decisions.csv",
           ["campaign", "cell", "target", "period_us", "runs_ok", "fail_all", "estimate", "ci_lo", "ci_hi",
            "decision"], i1_rows)
    _write(out / "item2_mcnemar.csv",
           ["campaign", "comparison", "target", "cell_tested", "cell_reference", "pairs_stage1", "n_d", "n_plus",
            "p_one_sided", "verdict", "fail_all_tested", "fail_all_reference"], i2_rows)

    gc3 = [camps[k] for k in ("GATE-CONFIRM-GC3-PAR", "GATE-CONFIRM-GC3-CROSS") if k in camps]
    results = [item3(camp) for camp in gc3]
    i3_rows = [r for rows, _, _ in results for r in rows]
    _write(out / "item3_events.csv", ["campaign", "cell", "arm", "values", "target_id", "runs_ok",
                                      "EVAL_MISASSOC", "EVAL_SWAP"],
           [r for _, events, _ in results for r in events])
    _write(out / "item3_gc3.csv",
           ["campaign", "cell_union16", "cell_comb_p99", "values", "pairs", "fail_mean_diff", "fail_se",
            "fail_upper95", "fail_verdict", "swap_mean_diff", "swap_se", "swap_upper95", "swap_verdict",
            "target_id", "tested_arm"], i3_rows)
    if i3_rows:
        uf = max(float(r[7]) for r in i3_rows)
        us = max(float(r[11]) for r in i3_rows)
        groups = ", ".join(c.id for c in gc3)
        full = len(gc3) == 2 and all(complete for _, _, complete in results)
        paired_runs = sum(r[4] for r in i3_rows if r[13] == 0)
        summary.append(["3", f"GC-3 UNION-16 - COMB-P99 ({groups})", len(i3_rows), paired_runs,
                        "max paired upper bound, failure indicator", repr(uf), "<= 0.02",
                        ("met" if uf <= LIMIT_FAIL else "not met") if full else "not determined"])
        summary.append(["3", f"GC-3 UNION-16 - COMB-P99 ({groups})", len(i3_rows), paired_runs,
                        "max paired upper bound, EVAL_SWAP swaps per run", repr(us), "<= 0.02",
                        ("met" if us <= LIMIT_SWAP else "not met") if full else "not determined"])
    else:
        summary.append(["3", "GC-3 UNION-16 - COMB-P99", 0, 0, "max paired upper bounds", "", "<= 0.02",
                        "not determined" if gc3 else "not run"])

    summary.append(item4_report(root, out, release_exe))
    summary.append(["5", "none (ct_sigma_basis = TOTAL, CH07 7.15 #22)", 0, 0, "no run statistic; GC-4 does not decide",
                    "", "", "source-recorded closure"])

    gc1 = camps.get("GATE-CONFIRM-GC1")
    if gc1 is None:
        summary.append(["6", "GC-1 UNION-16-Q vs ADR-0704 research row", 24, 0, "min(1, 24 min p)", "", "> 0.01",
                        "not run"])
    else:
        i6_rows = item6(gc1)
        _write(out / "item6_fisher.csv",
               ["campaign", "cell", "target", "period_us", "fail_all", "runs_ok", "research_fail", "research_runs",
                "p_fisher_two_sided"], i6_rows)
        comb = min(1.0, 24.0 * min(float(r[8]) for r in i6_rows))
        summary.append(["6", "GC-1 UNION-16-Q vs ADR-0704 research row", 24, sum(r[5] for r in i6_rows),
                        "min(1, 24 min Fisher p)", repr(comb), "> 0.01", "met" if comb > ALPHA_S else "not met"])
        _write(out / "outside_gc1.csv",
               ["campaign", "comparison", "target", "period_us", "cell_union16", "cell_other", "fail_union16",
                "runs_union16", "fail_other", "runs_other", "pairs_stage1", "n_union16_only", "n_other_only",
                "p_mcnemar_two_sided"], outside_gc1(gc1))
    _write(out / "summary.csv", ["item", "group", "cells", "runs", "statistic", "value", "limit", "verdict"], summary)
    return summary


def main(argv=None):
    ap = argparse.ArgumentParser(description="gate-confirmation statistics (CH14 14.5.12)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("cells")
    c.add_argument("campaign_dir")
    c.add_argument("--out", required=True)
    k = sub.add_parser("checklist")
    k.add_argument("root")
    k.add_argument("--out", required=True)
    i = sub.add_parser("item4")
    i.add_argument("root", type=pathlib.Path)
    i.add_argument("--out", type=pathlib.Path, required=True)
    for command in (k, i):
        command.add_argument("--release-exe", type=pathlib.Path, help="designated release executable for w = 2 closure")
    args = ap.parse_args(argv)
    try:
        if args.cmd == "cells":
            head, rows = cell_rows(Campaign(args.campaign_dir))
            _write(pathlib.Path(args.out), head, rows)
        elif args.cmd == "item4":
            row = item4_report(args.root, args.out, args.release_exe)
            _write(args.out / "item4_summary.csv",
                   ["item", "group", "cells", "runs", "statistic", "value", "limit", "verdict"], [row])
            print(",".join(map(str, row)))
        else:
            for row in checklist(args.root, args.out, args.release_exe):
                print(",".join(str(x) for x in row))
    except (InputError, KeyError, ValueError, OSError) as e:
        print(f"gate_confirm: {e}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
