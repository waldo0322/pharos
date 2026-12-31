# SPDX-License-Identifier: MIT
"""Exercise paper run selection, simulation inputs, stream prefixes and full hashes."""
import csv
import io
import json
import sys
import tempfile
import tomllib
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import paper_rehash as pr


ARMS = (("EDF", "Static+EDF"), ("EDF-WMDD", "Static+WMDD"), ("EDF-TB", "Static+TB"),
        ("EDF-HPEDF", "Static+HPEDF"), ("VKB", "VKB+EDF"), ("WB", "WB+EDF"))


def reference():
    for campaign, world in (("EXP-ALG-LADDER-PAPER", "NONE"), ("EXP-ALG-SCHED-PAPER", "SCHEDULED-300")):
        for arm, (_, policy) in enumerate(ARMS):
            for load, targets in enumerate(range(100, 501, 100)):
                cell = arm * 5 + load
                for index in range(30):
                    yield dict(campaign=campaign, world=world, policy=policy, targets=targets, cell=cell,
                               master_seed=20270601, run_index=index, status="OK",
                               result_hash=f"{(world == 'NONE') * 900 + cell * 30 + index:064x}")


def manifest(root, row, arm, **changes):
    key = pr.Run(row["campaign"], row["cell"], row["run_index"])
    path = root / key.campaign / f"c{key.cell:05d}" / f"r{key.index:05d}" / "manifest.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    data = {"run": {"campaign": {"id": key.campaign, "cell": key.cell, "arm": arm},
                    "run_index": key.index, "status": "OK"},
            "results": {"result_hash": row["result_hash"]}}
    data.update(changes)
    path.write_text(json.dumps(data), encoding="utf-8")
    return path


def write_archive(path, rows):
    with path.open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0].keys())
        writer.writeheader()
        writer.writerows(rows)


class PaperRehash(unittest.TestCase):
    def test_reference_modes_overlap_in_one_run(self):
        cell = pr.expected_rows(reference(), "cell30")
        grid = pr.expected_rows(reference(), "run0")
        self.assertEqual({k.index for k in cell}, set(range(30)))
        self.assertEqual({k.index for k in grid}, {0})
        self.assertEqual(len(grid), 60)
        self.assertEqual(cell.keys() & grid.keys(), {pr.Run("EXP-ALG-LADDER-PAPER", 0, 0)})

    def test_invalid_reference(self):
        rows = list(reference())
        for data, reason in ((rows + rows[:1], "duplicate"),
                             ([dict(rows[0], result_hash="a" * 16)] + rows[1:], "SHA-256"),
                             ([dict(rows[0], status="FAILED")] + rows[1:], "status"),
                             ([dict(rows[0], policy="Unknown")] + rows[1:], "unknown paper arm")):
            with self.subTest(reason=reason), self.assertRaisesRegex(ValueError, reason):
                pr.expected_rows(data, "run0")

    def test_stream_prefixes_decide_even_if_full_hash_disagrees(self):
        rows = list(reference())[:30]
        names = ("truth", "timeline", "meas", "track")
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            archive = root / "stream_hashes.csv"
            for i, row in enumerate(rows):
                row.update({name: f"{i * 4 + j:016x}" for j, name in enumerate(names)})
                streams = {name: {"digest": row[name] + "f" * 48} for name in names}
                streams["eval"] = {"digest": "b" * 64}
                result = row["result_hash"] if i == 0 else "a" * 64
                manifest(root, row, "EDF", results={"result_hash": result, "streams": streams})
            write_archive(archive, rows)
            output = io.StringIO()
            with patch.object(pr, "ARCHIVE", archive), redirect_stdout(output):
                rc = pr.main(["--mode", "cell30", "--existing", str(root)])
            self.assertEqual(rc, 0)
            self.assertIn("cell30: matched=30 mismatched=0 missing=0 total=30", output.getvalue())
            self.assertIn("result_hash equal=1 compared=30", output.getvalue())
            self.assertIn("range-only or angles-only", output.getvalue())

            write_archive(archive, [{k: v for k, v in row.items() if k != "result_hash"} for row in rows])
            output = io.StringIO()
            with redirect_stdout(output):
                rc = pr.main(["--mode", "cell30", "--existing", str(root), "--archive", str(archive)])
            self.assertEqual(rc, 0)
            self.assertIn("result_hash equal=0 compared=0", output.getvalue())

            for name in names:
                with self.subTest(name=name):
                    bad = dict(rows[0], **{name: rows[0][name][:-1] + "e"})
                    write_archive(archive, [bad, *rows[1:]])
                    output = io.StringIO()
                    with redirect_stdout(output):
                        rc = pr.main(["--mode", "cell30", "--existing", str(root), "--archive", str(archive)])
                    self.assertEqual(rc, 1)
                    self.assertIn("matched=29 mismatched=1 missing=0 total=30", output.getvalue())

            write_archive(archive, rows)
            for i in (1, 2):
                path, = pr.result_paths([root], pr.Run(rows[i]["campaign"], 0, i))
                data = json.loads(path.read_bytes())
                if i == 1:
                    data["run"]["status"] = "ABORT_NUMERIC"
                else:
                    data["run"]["campaign"]["arm"] = "VKB"
                path.write_text(json.dumps(data), encoding="utf-8")
            output = io.StringIO()
            with redirect_stdout(output):
                rc = pr.main(["--mode", "cell30", "--existing", str(root), "--archive", str(archive)])
            self.assertEqual(rc, 1)
            self.assertIn("matched=28 mismatched=2 missing=0 total=30", output.getvalue())

    def test_malformed_stream_columns_do_not_select_full_hash_comparison(self):
        row = dict(next(reference()), truth="a"*16, timeline="b"*16, meas="c"*16)
        for bad in (row, dict(row, track=""), dict(row, track="0"*15), dict(row, track="g"*16)):
            with self.subTest(row=bad), self.assertRaisesRegex(ValueError, "track"):
                pr.expected_rows([bad], "cell30")

    def test_threads_reach_campaign(self):
        with tempfile.TemporaryDirectory() as tmp:
            child = Mock()
            child.poll.return_value = 0
            with patch.object(pr, "start_campaign", return_value=child) as start, redirect_stdout(io.StringIO()):
                pr.replay("pharos", Path(tmp), "cell30", pr.requested_runs("cell30"), {}, {}, threads=3)
            self.assertEqual(start.call_args.args[0][-2:], ["--threads", "3"])

    def test_campaign_copies_preserve_simulation_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / "reduced.toml"
            for filename in pr.CAMPAIGNS.values():
                src = pr.ROOT / "campaigns" / filename
                original = tomllib.loads(src.read_text(encoding="utf-8"))
                for mode in pr.MODES:
                    with self.subTest(filename=filename, mode=mode):
                        pr.reduced_campaign(src, dest, mode)
                        reduced = tomllib.loads(dest.read_text(encoding="utf-8"))
                        c = reduced["campaign"]
                        self.assertEqual((dest.parent / c["base"]).resolve(),
                                         (src.parent / original["campaign"]["base"]).resolve())
                        settings = {s["key"]: s["value"] for s in c["set"]}
                        expected = {s["key"]: s["value"] for s in original["campaign"]["set"]}
                        expected["logging.detail_runs_per_cell"] = 0
                        if mode == "run0":
                            expected["evaluation.stat.runs_look_metric"] = 10
                            self.assertEqual(reduced["arm"], original["arm"])
                            self.assertEqual(reduced["axis"], original["axis"])
                        else:
                            arm, = reduced["arm"]
                            self.assertIn(arm, original["arm"])
                            self.assertIn({"key": "policy.plugins", "value": ["ALG-EDF-v1"]}, arm["set"])
                            self.assertEqual(reduced["axis"][0]["values"], [100])
                        self.assertEqual(settings, expected)
                        self.assertEqual(c["master_seed"], original["campaign"]["master_seed"])
                        self.assertEqual(c["run_index_base"], 0)

    def test_saved_campaigns_and_all_arm_spellings(self):
        rows = [row for row in reference() if row["run_index"] == 0]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            archive = root / "hashes.csv"
            for row in rows:
                old, display = ARMS[row["cell"] // 5]
                names = (old, display, display.replace("+", "-"))
                row["policy"] = names[row["cell"] % 3]
                manifest(root, row, names[(row["cell"] + 1) % 3])
            write_archive(archive, rows[::-1])
            with patch.object(pr, "ARCHIVE", archive), patch.object(pr, "start_campaign") as start:
                output = io.StringIO()
                with redirect_stdout(output):
                    rc = pr.main(["--mode", "run0", "--existing", str(root)])
                start.assert_not_called()
                self.assertEqual(rc, 0)
                self.assertIn(f"Archive: {archive}", output.getvalue())
                self.assertIn("matched=60 mismatched=0 missing=0 total=60", output.getvalue())

    def test_reports_hash_tail_and_missing_keys_on_either_side(self):
        rows = list(reference())[:30]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            archive = root / "hashes.csv"
            write_archive(archive, rows[1:])  # index 0 has a manifest only
            for row in rows[:-1]:  # index 29 has a reference only
                manifest(root, row, "EDF")
            manifest(root, rows[1], "EDF", results={"result_hash": rows[1]["result_hash"][:-1] + "f"})
            output = io.StringIO()
            with redirect_stdout(output):
                rc = pr.main(["--mode", "cell30", "--archive", str(archive),
                              "--existing", str(root / rows[0]["campaign"])])
            self.assertEqual(rc, 1)
            self.assertIn("matched=27 mismatched=1 missing=2 total=30", output.getvalue())

    def test_rejects_duplicate_or_misfiled_manifests(self):
        row = next(reference())
        expected = pr.expected_rows([row], "cell30")
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            path = manifest(root, row, "EDF")
            with self.assertRaisesRegex(ValueError, "duplicate"):
                pr.collect([root, root / row["campaign"]], set(expected), expected, {})
            manifest(root, row, "Unknown")
            with self.assertRaisesRegex(ValueError, "unknown paper arm"):
                pr.collect([root], set(expected), expected, {})
            manifest(root, row, "Static-TB")
            outcomes = {}
            with redirect_stdout(io.StringIO()):
                pr.collect([root], set(expected), expected, outcomes)
            self.assertEqual(list(outcomes.values()), [pr.Outcome("mismatched", True)])
            data = json.loads(path.read_bytes())
            data["run"]["campaign"]["cell"] += 1
            path.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "manifest identifies"):
                pr.collect([root], set(expected), expected, {})

    def test_only_retries_refused_process_starts(self):
        child = Mock()
        with patch.object(pr.subprocess, "Popen", side_effect=[PermissionError(), child]) as start, \
             patch.object(pr.time, "sleep") as sleep, redirect_stderr(io.StringIO()):
            self.assertIs(pr.start_campaign(["pharos"], None), child)
            self.assertEqual(start.call_count, 2)
            sleep.assert_called_once()
        with patch.object(pr.subprocess, "Popen", side_effect=FileNotFoundError) as start:
            with self.assertRaises(FileNotFoundError):
                pr.start_campaign(["pharos"], None)
            start.assert_called_once()

    def test_live_run0_compares_before_stopping_its_child(self):
        rows = [r for r in reference() if r["campaign"] == "EXP-ALG-LADDER-PAPER" and r["run_index"] == 0]
        expected = pr.expected_rows(rows, "run0")
        outcomes = {}
        child = Mock()
        child.poll.return_value = None
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp)

            def publish_last_run(_):
                self.assertEqual(list(outcomes.values()), [pr.Outcome("matched", True)] * 29)
                manifest(stage, rows[-1], rows[-1]["policy"], results={"result_hash": "f" * 64})

            def verify_stop():
                self.assertEqual(outcomes[pr.Run(rows[-1]["campaign"], 29, 0)], pr.Outcome("mismatched", False))

            for row in rows[:-1]:
                manifest(stage, row, row["policy"])
            child.terminate.side_effect = verify_stop
            with patch.object(pr, "start_campaign", return_value=child) as start, \
                 patch.object(pr.time, "sleep", side_effect=publish_last_run), redirect_stdout(io.StringIO()):
                self.assertTrue(pr.replay("pharos", stage, "run0", set(expected), expected, outcomes))
            start.assert_called_once()
            child.terminate.assert_called_once()
            child.wait.assert_called_once()


if __name__ == "__main__":
    unittest.main()
