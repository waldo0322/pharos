# SPDX-License-Identifier: MIT
"""Paired outcome and campaign reader regression tests."""
import csv
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import mono_compare as cmp


class Comparison(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def fixture(self, block, n, settings, outcome):
        load = block.startswith("E6")
        base = 2**28 if block == "E4-W1" else 0
        campaign = "MONO-CMP-" + block
        folder = self.root / campaign
        cells = []
        for values in settings:
            for arm in (cmp.CAL, cmp.SIGNAL):
                cell = len(cells)
                cells.append(dict(cell=cell, arm=arm, values=values, excluded=False,
                                  n_stage1=n, n_stage2=0, n_rejected=0))
                for i in reversed(range(n)):
                    run = base + i
                    dest = folder / f"c{cell:05d}" / f"r{run:05d}"
                    dest.mkdir(parents=True)
                    (dest / "DONE").touch()
                    if i == 0:
                        first = dict(status="OK", run_index=run, master_seed=20270202 if load else 20261111,
                                     campaign=dict(id=campaign, cell=cell, arm=arm))
                        info = dict(run=first, models=[dict(id="MDL-RAD-MONOPULSE-v1", variant=arm)])
                        (dest / "manifest.json").write_text(json.dumps(info), encoding="utf-8")
                    cause, sub = outcome(arm, values, i)
                    state = "FAILED" if cause else "CENSORED"
                    with (dest / "targets.csv").open("w", newline="", encoding="utf-8") as f:
                        writer = csv.writer(f)
                        writer.writerow(["run", "target_id", "state", "cause", "sub", "del_reason"])
                        writer.writerow([run, 4, state, cause or "NONE", sub or "SCENARIO_END", ""])
                    if load:
                        (dest / "scenario.resolved.toml").write_text(
                            "[radar]\nomega0_db=100.0\nwaveform.id=2\nwaveform.tau_e_s=[0.1,1.0]\n"
                            "stc.range_m=100.0\nstc.exponent=2\n[[target]]\nid=4\n"
                            "derived.spawn_range_m=10.0\nrcs_mean_m2=1.0\n", encoding="utf-8")
        config = dict(id=campaign, run_index_base=base, runs_per_cell=n,
                      master_seed=20270202 if load else 20261111,
                      arms=[dict(name=a, set=[dict(key="models.MDL-RAD-MONOPULSE-v1", value=a)])
                            for a in (cmp.CAL, cmp.SIGNAL)])
        manifest = dict(campaign=config, cells=cells, counts={"OK": len(cells)*n})
        (folder / "campaign_manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
        return folder

    def test_pair_keys_and_tail(self):
        a = {(7, 1): True, (7, 2): False, (8, 1): False}
        b = {(8, 1): True, (7, 2): True, (7, 1): True}
        result = cmp.paired(a, b)
        self.assertEqual((result["reference_only"], result["tested_only"], result["both"]), (0, 2, 1))
        self.assertEqual(result["p_one_sided"], 0.25)
        self.assertEqual(cmp.paired(b, a)["p_one_sided"], 1)
        with self.assertRaises(ValueError):
            cmp.paired(a, {**b, (9, 1): False})

    def test_e4_pairs_rcs_within_each_arm(self):
        def outcome(arm, values, i):
            if arm == cmp.CAL and values[cmp.RCS] == 17 and i > 0:
                return "F0", "INIT_FAIL"
            return "", ""
        self.fixture("E4-W1", 3, [{cmp.RCS: 17}, {cmp.RCS: 1.7}], outcome)
        rows = cmp.report_block(self.root, "E4-W1", True)
        tests = {r["arm"]: r for r in rows if r.get("tested") == "tenfold"}
        self.assertEqual(tests[cmp.CAL]["p_one_sided"], 0.25)
        self.assertEqual(tests[cmp.SIGNAL]["p_one_sided"], 1)
        self.assertEqual(tests[cmp.CAL]["first_run"], 2**28)
        self.assertEqual([r["count"] for r in rows if r.get("sub") == "INIT_FAIL"], [2, 0])

    def test_e6_filters_padding_and_reports_failure_snr(self):
        self.fixture("E6-W0", 10, [{}], lambda arm, v, i: ("F1", "GRID") if i >= 7 else ("", ""))
        rows = cmp.report_block(self.root, "E6-W0", True)
        details = [r for r in rows if r["kind"] == "FAILURE"]
        self.assertEqual([(r["run"], r["target_id"], r["spawn_nominal_db"]) for r in details],
                         [(7, 4, 40.0), (7, 4, 40.0)])
        pair, = [r for r in rows if r["kind"] == "PAIR"]
        self.assertEqual((pair["pairs"], pair["both"], pair["p_one_sided"]), (8, 1, ""))
        self.assertEqual(sum(r["count"] for r in rows if r["kind"] == "OUTCOME"), 16)

    def test_rejects_mislabeled_target_rows(self):
        folder = self.fixture("E2", 1, [{cmp.RCS: 1.7}], lambda *args: ("", ""))
        p = folder / "c00000/r00000/targets.csv"
        header, row = p.read_text().splitlines()
        for records in ([row, row], ["1" + row[1:]]):
            p.write_text("\n".join([header, *records]), encoding="utf-8")
            with self.assertRaises(ValueError):
                cmp.report_block(self.root, "E2", True)

    def test_rejects_unfinished_run(self):
        folder = self.root / "unfinished"
        folder.mkdir()
        with self.assertRaisesRegex(ValueError, "missing DONE"):
            cmp.read_targets(folder, 0)

    def test_rejects_overridden_conversion(self):
        folder = self.fixture("E2", 1, [{cmp.RCS: 1.7}], lambda *args: ("", ""))
        path = folder / "c00000/r00000/manifest.json"
        info = json.loads(path.read_text())
        info["models"][0]["variant"] = cmp.SIGNAL
        path.write_text(json.dumps(info), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "campaign arm"):
            cmp.report_block(self.root, "E2", True)


if __name__ == "__main__":
    unittest.main()
