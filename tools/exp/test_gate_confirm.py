# SPDX-License-Identifier: MIT
"""Tests of tools/exp/gate_confirm.py (standard library only).

  python -I -B tools/exp/test_gate_confirm.py

Statistics against docs values or independent hand computations: the one-sided exact McNemar p (CH11 TV-EVL-010),
the one-sided Clopper-Pearson bound (CH14 14.5.8 threshold, closed form at x = 0), the two-sided Fisher exact p of two
textbook tables, t quantiles of standard tables and the paired upper bound. Then the campaign readers and the
checklist on synthetic campaign folders built in the test: pairing by run index of stage-1 OK runs, the cause split,
the item verdicts and the research-row counts of item 6. Exit code 0 when every test passes.
"""
import csv
import gzip
import hashlib
import importlib.util
import itertools
import json
import math
import pathlib
import sys
import tempfile
import tomllib
import unittest
from collections import Counter
from types import SimpleNamespace
from unittest.mock import patch

HERE = pathlib.Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("gate_confirm", HERE / "gate_confirm.py")
gc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gc)

RUN_HEAD = ["cell", "run", "stage", "status", "exploratory", "result_hash16", "e", "metric", "group", "form", "a", "b",
            "y", "value", "n"]
CELL_HEAD = ["cell", "arm", "row_kind", "e", "metric", "group", "form", "estimate", "ci_lo", "ci_hi", "ci_method",
             "ci_level", "n_runs", "n_targets", "n_samples", "n_ok", "n_abort", "n_rejected", "stage_max", "decision",
             "exploratory", "search_share_low"]


class Stats(unittest.TestCase):
    def test_mcnemar_one_sided_tv_evl_010(self):
        # CH11 TV-EVL-010, p_1s for (n10, n01); the larger count is the tested side.
        for n10, n01, p in ((0, 0, 1.0), (3, 0, 0.125), (6, 0, 0.015625), (10, 2, 0.0192871094),
                            (15, 5, 0.0206947327), (40, 25, 0.0408407670)):
            self.assertAlmostEqual(gc.mcnemar_one_sided(n10, n10 + n01), p, delta=1e-10)

    def test_mcnemar_two_sided_tv_evl_010(self):
        # CH11 TV-EVL-010, p_2s for (n10, n01), in both orders
        for n10, n01, p in ((0, 0, 1.0), (3, 0, 0.25), (6, 0, 0.03125), (10, 2, 0.0385742188),
                            (15, 5, 0.0413894653), (40, 25, 0.0816815339)):
            self.assertAlmostEqual(gc.mcnemar_two_sided(n10, n01), p, delta=1e-10)
            self.assertAlmostEqual(gc.mcnemar_two_sided(n01, n10), p, delta=1e-10)

    def test_mcnemar_tested_side_smaller(self):
        # hand: n_d = 3, n_+ = 1: P(X >= 1) = 7/8; n_+ = 0: 1.
        self.assertEqual(gc.mcnemar_one_sided(1, 3), 0.875)
        self.assertEqual(gc.mcnemar_one_sided(0, 3), 1.0)

    def test_cp_upper_closed_form_at_zero(self):
        # x = 0: U = 1 - a^(1/n) (CH10 10.8.4 example: 0.0183 for a = 0.025, n = 200)
        for n, a in ((200, 0.025), (1000, 0.025), (3000, 0.05)):
            self.assertAlmostEqual(gc.cp_upper(0, n, a), 1.0 - a ** (1.0 / n), delta=1e-13)
        self.assertAlmostEqual(gc.cp_upper(0, 200, 0.025), 0.0183, delta=5e-5)

    def test_cp_upper_tst_trk_018_threshold(self):
        # CH14 14.5.8: at n_c = 3000 at most 20 F2a failures pass, upper bound 0.009673.
        self.assertAlmostEqual(gc.cp_upper(20, 3000, 0.05), 0.009673, delta=5e-7)
        self.assertLessEqual(gc.cp_upper(20, 3000, 0.05), gc.F_FD)
        self.assertGreater(gc.cp_upper(21, 3000, 0.05), gc.F_FD)
        self.assertEqual(gc.cp_upper(5, 5, 0.05), 1.0)

    def test_cp_upper_inverts_the_binomial_cdf(self):
        for x, n in ((3, 200), (40, 1000), (20, 3000)):
            u = gc.cp_upper(x, n, 0.05)
            self.assertAlmostEqual(gc.binom_cdf(x, n, u), 0.05, delta=1e-12)

    def test_fisher_two_sided_textbook_tables(self):
        # Tea tasting (Fisher 1935): [[3, 1], [1, 3]], two-sided p = 34/70.
        self.assertAlmostEqual(gc.fisher_two_sided(3, 4, 1, 4), 34 / 70, delta=1e-15)
        # [[1, 9], [11, 3]]: x1 = 1 of 12, x2 = 9 of 12 (column totals 12, 12); hand enumeration of the
        # hypergeometric terms C(12, k) C(12, 10 - k) / C(24, 10), k = 0 ... 10, keeping those not above k = 1.
        terms = {k: math.comb(12, k) * math.comb(12, 10 - k) for k in range(0, 11)}
        p = sum(t for t in terms.values() if t <= terms[1]) / math.comb(24, 10)
        self.assertAlmostEqual(gc.fisher_two_sided(1, 12, 9, 12), p, delta=1e-15)
        self.assertAlmostEqual(p, 0.0027594561, delta=1e-9)
        # identical proportions give p = 1
        self.assertEqual(gc.fisher_two_sided(3, 200, 3, 200), 1.0)
        self.assertEqual(gc.fisher_two_sided(0, 200, 0, 200), 1.0)

    def test_t_quantiles_of_standard_tables(self):
        for q, df, t in ((0.95, 1, 6.313752), (0.95, 3, 2.353363), (0.95, 9, 1.833113), (0.95, 29, 1.699127),
                         (0.95, 120, 1.657651), (0.975, 9, 2.262157)):
            self.assertAlmostEqual(gc.t_quantile(q, df), t, delta=5e-7)

    def test_paired_upper(self):
        # hand: d = [0, 1, 0, 0]: mean 0.25, s = 0.5, se = 0.25, t_{0.95,3} = 2.353363
        mean, se, u = gc.paired_upper([0.0, 1.0, 0.0, 0.0])
        self.assertEqual((mean, se), (0.25, 0.25))
        self.assertAlmostEqual(u, 0.25 + 2.353363 * 0.25, delta=1e-6)
        self.assertEqual(gc.paired_upper([0.0] * 5), (0.0, 0.0, 0.0))
        with self.assertRaises(ValueError):
            gc.paired_upper([1.0])


def write_campaign(folder, cid, arms, axes, cells, runs, gz=False):
    """cells: list of (cell, arm, values); runs: {(cell, run): (stage, status, fail, cause, nswap, nt)}"""
    folder.mkdir(parents=True)
    man = {"campaign": {"id": cid, "axes": axes, "arms": arms},
           "cells": [{"cell": c, "arm": a, "values": v, "excluded": False} for c, a, v in cells]}
    (folder / "campaign_manifest.json").write_text(json.dumps(man), encoding="utf-8")
    rows = []
    for (c, r), (stage, status, fail, cause, nswap, nt) in sorted(runs.items()):
        for tok in gc.FAIL_TOKENS:
            hit = fail if tok == "FAIL_FRAC" else (fail if tok == f"FAIL_{cause}_FRAC" else 0)
            rows.append([c, r, stage, status, 1, "0" * 16, 1, tok, "ALL", "RATIO", hit, nt, "", hit / nt, nt])
        rows.append([c, r, stage, status, 1, "0" * 16, 56, "N_SWAP", "ALL", "MEAN", "", "", nswap, nswap, 1])
        rows.append([c, r, stage, status, 1, "0" * 16, "", "N_TARGETS", "ALL", "COUNT", "", "", "", nt, 0])
    path = folder / ("batch_runs.csv.gz" if gz else "batch_runs.csv")
    opener = gzip.open(path, "wt", encoding="utf-8", newline="") if gz else open(path, "w", encoding="utf-8",
                                                                              newline="")
    with opener as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(RUN_HEAD)
        w.writerows(rows)
    with open(folder / "batch_cells.csv", "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(CELL_HEAD)
        for c, a, _ in cells:
            sel = [v for (cc, _), v in runs.items() if cc == c and v[1] == "OK"]
            x = sum(v[2] for v in sel)
            dec = "PASS" if x == 0 else "FAIL"
            w.writerow([c, a, "DECISION", 1, "FAIL_FRAC", "ALL", "RATIO", x / len(sel), 0, 0.5, "CP", 0.975,
                        len(sel), len(sel), len(sel), len(sel), 0, 0, max(v[0] for v in sel), dec, 1, 0])


def gc1_like(root, cid, fails, runs_per_cell=10, stage2=()):
    """GC-1 shaped campaign with arms UNION-16 and UNION-16-Q, T1-T6 x four periods.
    fails: {(arm, target, period): set of failing run indices}; stage2: cells (arm, target, period) with 5 more runs."""
    arms = [{"name": "UNION-16", "set": []}, {"name": "UNION-16-Q", "set": []}]
    cells, runs = [], {}
    n = 0
    for arm in ("UNION-16", "UNION-16-Q"):
        for t in gc.TARGETS:
            for p in gc.PERIODS_US:
                cells.append((n, arm, {"target[t].preset": t, "alg.edf.aircraft.period_us": [str(p)]}))
                bad = fails.get((arm, t, p), set())
                extra = 5 if (arm, t, p) in stage2 else 0
                for r in range(runs_per_cell + extra):
                    stage = 1 if r < runs_per_cell else 2
                    runs[(n, r)] = (stage, "OK", int(r in bad), "F1", 0.0, 1)
                n += 1
    write_campaign(root / cid, cid, arms, [], cells, runs)


def gc2_like(root, cid, key, values, fails, runs_per_cell=10):
    arms = [{"name": "UNION-16", "set": []}]
    cells, runs = [], {}
    n = 0
    for t in gc.TARGETS:
        for v in values(t):
            vals = {"target[t].preset": t, key: v}
            cells.append((n, "UNION-16", vals))
            bad = fails.get((t, v), set())
            for r in range(runs_per_cell):
                runs[(n, r)] = (1, "OK", int(r in bad), "F2B", 0.0, 1)
            n += 1
    write_campaign(root / cid, cid, arms, [], cells, runs, gz=True)


class Checklist(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.tmp.name) / "in"
        self.out = pathlib.Path(self.tmp.name) / "out"
        self.out.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def read(self, name):
        with open(self.out / name, encoding="utf-8", newline="") as f:
            return list(csv.DictReader(f))

    def test_cells_cause_split_and_stage2_runs(self):
        gc1_like(self.root, "GATE-CONFIRM-GC1", {("UNION-16", "T5", 500000): {1, 12}}, stage2={("UNION-16", "T5",
                                                                                               500000)})
        camp = gc.Campaign(self.root / "GATE-CONFIRM-GC1")
        cell = camp.find("UNION-16", **{"target[t].preset": "T5", "alg.edf.aircraft.period_us": ["500000"]})[0]
        n_ok, fails, causes, other = gc.failure_counts(camp, cell)
        self.assertEqual((n_ok, fails, causes["F1"], causes["F0"], other), (15, 2, 2, 0, 0))
        head, rows = gc.cell_rows(camp)
        row = dict(zip(head, rows[cell]))
        self.assertEqual((row["runs_ok"], row["fail_all"], row["F1"], row["decision"]), (15, 2, 2, "FAIL"))
        self.assertEqual((row["target[t].preset"], row["alg.edf.aircraft.period_us"]), ("T5", '["500000"]'))

    def test_item2_pairs_stage1_runs_by_index(self):
        # T1 at 0.5 s fails in runs 1, 2, 5 and stage-2 run 12; at 1 s in runs 2, 7.
        # Stage-1 pairs 0..9: discordant 1, 5 (0.5 s only) and 7 (1 s only): n_d = 3, n_+ = 2, p = 4/8.
        fails = {("UNION-16", "T1", 500000): {1, 2, 5, 12}, ("UNION-16", "T1", 1000000): {2, 7}}
        gc1_like(self.root, "GATE-CONFIRM-GC1", fails, stage2={("UNION-16", "T1", 500000)})
        rcs = lambda t: (str(gc.DECLARED_RCS[t]), str(10.0 * gc.DECLARED_RCS[t]))
        gc2_like(self.root, "GATE-CONFIRM-GC2B", "target[t].rcs_mean_m2", rcs, {("T3", str(10.0 * gc.DECLARED_RCS["T3"])): {0, 1, 2, 3, 4},
                                                                         ("T6", "1.9"): {4}})
        summary = gc.checklist(self.root, self.out)
        rows = self.read("item2_mcnemar.csv")
        t1 = [r for r in rows if r["comparison"] == "period 0.5 s vs 1 s" and r["target"] == "T1"][0]
        self.assertEqual((t1["pairs_stage1"], t1["n_d"], t1["n_plus"]), ("10", "3", "2"))
        self.assertEqual(float(t1["p_one_sided"]), 0.5)
        self.assertEqual(len(rows), 12)
        t3 = [r for r in rows if r["comparison"] == "mean RCS tenfold vs declared" and r["target"] == "T3"][0]
        self.assertEqual((t3["n_d"], t3["n_plus"], float(t3["p_one_sided"]), t3["verdict"]), ("5", "5", 1 / 32,
                                                                                             "fail"))
        t6 = [r for r in rows if r["comparison"] == "mean RCS tenfold vs declared" and r["target"] == "T6"][0]
        self.assertEqual((t6["n_d"], t6["n_plus"], float(t6["p_one_sided"]), t6["verdict"]), ("1", "0", 1.0, "pass"))
        by = {(r[0], r[1]): r for r in summary}
        self.assertEqual(by[("2", "mean RCS tenfold vs declared UNION-16 (w=0)")][7], "not met")
        self.assertEqual(by[("2", "period 0.5 s vs 1 s UNION-16 (w=0)")][7], "met")
        self.assertEqual(by[("1", "GC-1 UNION-16 (w=0)")][5], "22 of 24")   # T1 at 0.5 s and at 1 s fail
        self.assertEqual(by[("1", "GC-1 UNION-16 (w=0)")][7], "not met")
        self.assertEqual(by[("6", "GC-1 UNION-16 (w=1)")][7], "not run")
        self.assertEqual(by[("4", "GC-6 TST-TRK-018")][7], "not run")
        self.assertEqual([r[7] for r in summary if r[0] == "5"], ["source-recorded closure"])

    def test_item6_research_counts(self):
        gc1_like(self.root, "GATE-CONFIRM-GC1", {("UNION-16-Q", "T4", 1000000): {0, 1, 2}})
        gc.checklist(self.root, self.out)
        rows = {(r["target"], r["period_us"]): r for r in self.read("item6_fisher.csv")}
        self.assertEqual(len(rows), 24)
        # research row: T4 at 1 s 1.4 % of 1000 runs, T6 at 1.5 s 0.5 % of 200 runs, T1 0 of 200
        self.assertEqual((rows[("T4", "1000000")]["research_fail"], rows[("T4", "1000000")]["research_runs"]),
                         ("14", "1000"))
        self.assertEqual((rows[("T6", "1500000")]["research_fail"], rows[("T6", "1500000")]["research_runs"]),
                         ("1", "200"))
        self.assertEqual(rows[("T1", "500000")]["research_fail"], "0")
        p = float(rows[("T4", "1000000")]["p_fisher_two_sided"])
        self.assertEqual(p, gc.fisher_two_sided(3, 10, 14, 1000))
        # outside the checklist: UNION-16 against UNION-16-Q (no COMMON-16 arm in this campaign)
        out = [r for r in self.read("outside_gc1.csv")]
        self.assertEqual({r["comparison"] for r in out}, {"UNION-16 vs UNION-16-Q"})
        t4 = [r for r in out if (r["target"], r["period_us"]) == ("T4", "1000000")][0]
        self.assertEqual((t4["fail_union16"], t4["fail_other"], t4["n_union16_only"], t4["n_other_only"]),
                         ("0", "3", "0", "3"))
        self.assertEqual(float(t4["p_mcnemar_two_sided"]), 0.25)

    def test_item3_paired_bounds(self):
        # Both arms lose one target in run 0, but different targets. A pooled failure fraction hides this.
        cid = "GATE-CONFIRM-GC3-PAR"
        cells = [(0, "COMB-P99", {"sep": "200"}), (1, "UNION-16", {"sep": "200"})]
        runs = {}
        for r in range(10):
            runs[(0, r)] = (1, "OK", int(r == 0), "F1", 0.0, 2)
            runs[(1, r)] = (1, "OK", int(r == 0), "F1", 0.0, 2)
        write_campaign(self.root / cid, cid, [], [], cells, runs)
        for (cell, index), record in runs.items():
            folder = self.root / cid / f"c{cell:05d}" / f"r{index:05d}"
            folder.mkdir(parents=True)
            targets = [f"{index},{t}," + ("FAILED" if record[2] and t == 1 - cell else "CENSORED")
                       for t in (1, 0)]
            (folder / "targets.csv").write_text("run,target_id,state\n" + "\n".join(targets), encoding="utf-8")
            (folder / "eval_events.csv").write_text(
                "run,target_id,kind\n" + ("0,1,EVAL_MISASSOC\n" if index == 0 else ""), encoding="utf-8")
        summary = gc.checklist(self.root, self.out)
        row, second = self.read("item3_gc3.csv")
        self.assertEqual((row["cell_union16"], row["cell_comb_p99"], row["pairs"]), ("1", "0", "10"))
        self.assertAlmostEqual(float(row["fail_mean_diff"]), 0.1, delta=1e-15)
        self.assertAlmostEqual(float(second["fail_mean_diff"]), -0.1, delta=1e-15)
        self.assertAlmostEqual(float(row["fail_upper95"]), 0.1 + 1.833113 * 0.1, delta=1e-6)
        self.assertEqual((row["fail_verdict"], float(row["swap_upper95"]), row["swap_verdict"]), ("fail", 0.0, "pass"))
        events = self.read("item3_events.csv")
        self.assertEqual([(r["target_id"], r["EVAL_MISASSOC"]) for r in events],
                         [("0", "0"), ("1", "1"), ("0", "0"), ("1", "1")])
        verdicts = [r[7] for r in summary if r[0] == "3"]
        self.assertEqual(verdicts, ["not determined", "not determined"])   # the crossing campaign is missing

    def test_item3_pairs_indices_and_uses_both_confirmed_limits(self):
        # One discordance in 200 passes 0.02; two fail. Shared events in
        # reverse insertion order must cancel before computing the standard error.
        self.assertEqual((gc.LIMIT_FAIL, gc.LIMIT_SWAP), (0.02, 0.02))
        cid = "GATE-CONFIRM-GC3-PAR"
        arms = ("UNION-16", "COMB-P99", "COMB-P99-OFF", "UNION-16-OFF")
        cells = [(c, arm, {"setting": 1}) for c, arm in enumerate(arms)]
        runs, observed = {}, {}
        for cell, arm in enumerate(arms):
            for r in range(200):
                shared = r % 3 == 0
                union = arm.startswith("UNION")
                off = arm.endswith("OFF")
                failed = shared or (union and r in ((1, 2) if off else (1,)))
                swaps = int(shared) + int(union and r in ((1,) if off else (1, 2)))
                observed[cell, r] = ({0: int(failed), 1: 0}, gc.Counter({(1, "EVAL_SWAP"): swaps}))
                runs[cell, r] = (1, "OK", int(failed), "F1", swaps, 2)
        write_campaign(self.root / cid, cid, [], [], cells, runs)
        camp = gc.Campaign(self.root / cid)
        camp.runs = dict(sorted(camp.runs.items(), key=lambda p: (p[0][0], (-1)**p[0][0] * p[0][1])))
        with patch.object(gc, "gc3_run", side_effect=lambda folder, r: observed[int(folder.parent.name[1:]), r]):
            rows, events, complete = gc.item3(camp)
        self.assertFalse(complete)
        verdicts = {r[14]: (r[8], r[12]) for r in rows if r[13] == 0}
        self.assertEqual(verdicts, {"UNION-16": ("pass", "fail"), "UNION-16-OFF": ("fail", "pass")})
        self.assertTrue(all(r[7] == 0.0 for r in rows if r[13] == 1))
        self.assertGreater(sum(r[-1] for r in events), 0)

    def test_item3_geometry_coverage(self):
        records = {i: {"status": "OK", "FAIL_FRAC": (0, 2), "N_SWAP": (0, 0, 0)} for i in range(200)}
        outcomes = {0: 0, 1: 0}, Counter()
        for geometry in ("par", "cross"):
            path = HERE.parents[1] / "tests" / "campaigns" / f"gate_confirm_gc3_{geometry}.toml"
            with path.open("rb") as stream:
                fixture = tomllib.load(stream)
            axes = fixture["axis"]
            settings = list(itertools.product(*(axis["values"] for axis in axes)))
            keys = [axis["key"] for axis in axes]
            cells = [{"arm": arm["name"], "values": dict(zip(keys, values))}
                     for arm in fixture["arm"] for values in settings]
            config = dict(fixture["campaign"], axes=axes)
            camp = SimpleNamespace(id=config["id"], manifest={"campaign": config}, folder=self.root,
                                   cells=dict(enumerate(cells)), cell_runs=lambda cell: records)
            with self.subTest(geometry=geometry), patch.object(gc, "gc3_run", new=lambda folder, index: outcomes):
                self.assertTrue(gc.item3(camp)[2])
                if geometry == "cross":
                    camp.cells = {c: entry for c, entry in camp.cells.items()
                                  if entry["values"]["target[a].segments.macros"][0]["dir"] == "RIGHT"}
                    self.assertFalse(gc.item3(camp)[2])

    def test_item3_summary_requires_every_cell(self):
        for geom in ("PAR", "CROSS"):
            cid = "GATE-CONFIRM-GC3-" + geom
            write_campaign(self.root / cid, cid, [], [], [], {})

        def results(camp):
            failing = camp.id.endswith("CROSS")
            upper = 0.02001 if failing else 0.0
            return [[camp.id, 1, 0, "{}", 200, 0, 0, upper, "fail" if failing else "pass",
                     0, 0, 0.02, "pass", t, "UNION-16"] for t in (0, 1)], [], True

        with patch.object(gc, "item3", side_effect=results):
            summary = [r for r in gc.checklist(self.root, self.out) if r[0] == "3"]
        self.assertEqual([r[-1] for r in summary], ["not met", "met"])
        self.assertEqual([r[3] for r in summary], [400, 400])

    def gc6_fixture(self, c, exist, cov, n=3000, block=0):
        block_id = f"W{block}-" if block else ""
        folder = self.root / f"GATE-CONFIRM-GC6-{block_id}C{c:02d}"
        folder.mkdir(parents=True)
        config = {"id": folder.name, "master_seed": "20261111", "run_index_base": block * 2**28 + 10**6 * c}
        config.update(cell_kind="LOOK", runs_total=n)
        manifest = {"campaign": config, "counts": {"OK": n}, "cells": [{"cell": 0, "excluded": False, "values": {}}]}
        manifest["build"] = {"exe_sha256": hashlib.sha256(b"release fixture").hexdigest()}
        (folder / "campaign_manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
        f0 = n // 2
        total = exist + cov
        with open(folder / "batch_cells.csv", "w", newline="", encoding="utf-8") as f:
            w = csv.DictWriter(f, CELL_HEAD)
            w.writeheader()
            for token, count in zip(gc.FAIL_TOKENS, (f0 + total, f0, 0, total, 0, 0)):
                w.writerow(dict(cell=0, group="ALL", row_kind="DESC", metric=token, estimate=count / n,
                                n_ok=n, n_runs=n, n_samples=n, n_targets=n, n_abort=0, n_rejected=0))
            w.writerow(dict(cell=0, group="ALL", row_kind="DESC", metric="ACQ_DELAY_MEAN_US", n_samples=n-f0))
        outcomes = (f"CENSORED/NONE/SCENARIO_END={n-f0-total};FAILED/F0/INIT_FAIL={f0};"
                    f"FAILED/F2A/EXISTENCE={exist};FAILED/F2A/COVARIANCE={cov}")
        path = folder / "runfolders.csv"
        path.write_text(f"cell,runs_read,outcomes,del_reasons\n0,{n},{outcomes},EXISTENCE=999\n", encoding="utf-8")
        return folder, path

    def test_item4_partial_cells(self):
        self.gc6_fixture(0, 20, 1)
        self.gc6_fixture(1, 21, 0)
        summary = gc.checklist(self.root, self.out)
        rows = self.read("item4_gc6.csv")
        self.assertEqual(len(rows), 64)
        self.assertEqual((rows[0]["confirmed"], rows[0]["F2A_existence"], rows[0]["F2A_covariance"]),
                         ("1500", "20", "1"))
        self.assertEqual([r["existence_verdict"] for r in rows[:3]], ["pass", "fail", "not run"])
        self.assertEqual(rows[0]["historical_total_verdict"], "fail")
        self.assertGreater(float(rows[0]["existence_upper95_confirmed"]), gc.F_FD)
        self.assertEqual(next(r[7] for r in summary if r[0] == "4"), "not met")

    def test_item4_malformed_reasons(self):
        folder, path = self.gc6_fixture(0, 2, 1)
        orig = path.read_text(encoding="utf-8")
        for incorrect in ("FAILED/F2A/OTHER=1", "FAILED/F2A/EXISTENCE=1", "FAILED/F2A/COVARIANCE=-1",
                          "FAILED/F1/GRID=1", "FAILED/F2A/COVARIANCE=2"):
            with self.subTest(incorrect=incorrect):
                path.write_text(orig.replace("FAILED/F2A/COVARIANCE=1", incorrect), encoding="utf-8")
                with self.assertRaises(gc.InputError):
                    gc.gc6_row(folder, 0)

    def test_item4_coverage_and_fresh_round(self):
        from unittest.mock import patch
        self.gc6_fixture(0, 1, 2)
        self.assertEqual(gc.item4_report(self.root, self.out)[-1], "not determined")
        with patch.object(gc, "GC6_CELLS", 1):
            self.assertEqual(gc.item4_report(self.root, self.out)[-1], "not determined")
        self.gc6_fixture(1, 1, 2, block=2)
        with self.assertRaises(gc.InputError):
            gc.item4_report(self.root, self.out)
        folder, _ = self.gc6_fixture(2, 0, 0, n=500, block=2)
        self.assertEqual(gc.gc6_row(folder, 2)["existence_verdict"], "incomplete")

    def test_item4_reads_target_outcome(self):
        folder = self.root / "raw"
        folder.mkdir(parents=True)
        path = folder / "targets.csv"
        path.write_text("run,state,cause,sub,del_reason\n0,FAILED,F1,GRID,EXISTENCE\n", encoding="utf-8")
        self.assertEqual(gc.gc6_outcomes(folder, 0, 0, 1), {"FAILED/F1/GRID": 1})
        with self.assertRaises(gc.InputError):
            gc.gc6_outcomes(folder, 0, 1, 1)

    def test_item4_complete_fresh_round(self):
        self.gc6_fixture(0, 20, 1, block=2)
        for c in range(1, 64):
            self.gc6_fixture(c, 0, 0, block=2)
        release = self.out / "release.exe"
        self.assertEqual(gc.item4_report(self.root, self.out)[-1], "not determined")
        release.write_bytes(b"unrelated executable")
        with self.assertRaises(gc.InputError):
            gc.item4_report(self.root, self.out, release)
        release.write_bytes(b"release fixture")
        self.assertEqual(gc.item4_report(self.root, self.out, release)[-1], "met")
        self.assertEqual(next(r[-1] for r in gc.checklist(self.root, self.out, release) if r[0] == "4"), "met")
        rows = self.read("item4_gc6.csv")
        self.assertEqual([r["existence_verdict"] for r in rows], ["pass"] * 64)
        row = rows[0]
        self.assertNotIn("verdict", row)
        self.assertNotIn("cp_upper_0.05", row)
        self.assertEqual(row["historical_total_verdict"], "fail")
        self.assertGreater(float(row["total_upper95"]), 0.01)

    def test_item4_aborted_and_rejected_runs(self):
        for c, (status, column) in enumerate((("ABORT_USER", "n_abort"), ("REJECTED", "n_rejected"))):
            folder, _ = self.gc6_fixture(c, 0, 0, n=2999, block=2)
            manifest_path = folder / "campaign_manifest.json"
            manifest = json.loads(manifest_path.read_text())
            manifest["counts"][status] = 1
            manifest["campaign"]["runs_total"] = 3000
            manifest_path.write_text(json.dumps(manifest), encoding="utf-8")
            path = folder / "batch_cells.csv"
            with path.open(encoding="utf-8", newline="") as stream:
                rows = list(csv.DictReader(stream))
            for row in rows:
                row[column] = 1
            with path.open("w", encoding="utf-8", newline="") as stream:
                writer = csv.DictWriter(stream, CELL_HEAD)
                writer.writeheader()
                writer.writerows(rows)
        self.assertEqual(gc.item4_report(self.root, self.out)[-1], "not determined")
        rows = self.read("item4_gc6.csv")
        self.assertEqual(len(rows), 64)
        for row in rows[:2]:
            self.assertEqual((row["runs_ok"], row["runs_not_ok"], row["existence_verdict"],
                              row["historical_total_verdict"]), ("2999", "1", "incomplete", "incomplete"))
            self.assertAlmostEqual(float(row["existence_upper95"]), gc.cp_upper(0, 2999, 0.05))

    def test_item4_rejects_unplanned_block(self):
        self.gc6_fixture(0, 0, 0, block=3)
        with self.assertRaises(gc.InputError):
            gc.item4_report(self.root, self.out)


if __name__ == "__main__":
    result = unittest.main(exit=False).result
    sys.exit(0 if result.wasSuccessful() else 1)
