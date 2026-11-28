# SPDX-License-Identifier: MIT
"""CH10 cell expansion, CH12 run identities, and CH15 eligibility on small test folders."""
import hashlib
import json
import sys
import tempfile
import tomllib
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import campaign_check as cc

ROOT = Path(__file__).resolve().parents[2]
DIGEST = "a"*64
PAIR = "1 2 3 4 5 6 64 65 27 32 33 34 35 38 87".split()
METRICS = list(dict.fromkeys(PAIR + "21 22 25 36 37 39 41 42 66 67 84 85 86 89".split()))


def dump(path, data):
    path.write_text(json.dumps(data), encoding="utf-8")


def fixture(root, world, *, legacy_arms=False):
    """Construct a completed fixed LOOK campaign with known values and one real count axis."""
    name = f"exp_alg_{world}_paper.toml"
    file = root / name
    text = (ROOT/"campaigns"/name).read_text(encoding="utf-8")
    if legacy_arms:
        for new, old in zip(("Static-EDF", "Static-WMDD", "Static-TB", "Static-HPEDF", "VKB-EDF", "WB-EDF"),
                            ("EDF", "EDF-WMDD", "EDF-TB", "EDF-HPEDF", "VKB", "WB")):
            text = text.replace(f'"{new}"', f'"{old}"')
    file.write_text(text.replace("../scenarios", (ROOT/"scenarios").as_posix())
                    .replace("[100, 200, 300, 400, 500]", "[100]").replace('metric", value = 30', 'metric", value = 10'),
                    encoding="utf-8")
    spec = tomllib.loads(file.read_text(encoding="utf-8"))
    cid = spec["campaign"]["id"]
    folder = root / cid
    folder.mkdir()
    c = dict(id=cid, file_sha256=cc.sha256(file), master_seed="20270601", cell_kind="LOOK", run_index_base=0,
             runs_per_cell=10, runs_total=10, log_level="L1", detail_runs_per_cell=2, axes=[dict(keys=[cc.AXIS], values=["100"])],
             arms=cc.manifest_value(spec["arm"]), base_files=[
                 dict(path=p, sha256=cc.sha256(ROOT/p)) for p in ("scenarios/scn_load_base.toml", "presets/std_edf_cal_ladder.toml")])
    build, identity = dict(exe_sha256=DIGEST, config="Release"), dict(code=dict(commit="b"*40, dirty=False, tag="test"))
    counts = dict.fromkeys(cc.COUNTS, 0)
    counts["OK"] = 60
    m = dict(campaign=c, cells=[], build=build, tool=identity, counts=counts, excluded=[], stage2=None, batch_files=[],
             env=dict(finalize_failures=[], wall_start_utc="2026-01-01T00:00:00Z", wall_end_utc="2026-01-01T00:00:01Z",
                      wall_s=1, threads=6))
    batches = {k: [] for k in cc.BATCH}
    for cell, arm in enumerate(a["name"] for a in spec["arm"]):
        m["cells"].append(dict(cell=cell, arm=arm, values={cc.AXIS:"100"}, config_hash=DIGEST, excluded=False,
                               n_stage1=10, n_stage2=0, n_rejected=0))
        for index in range(10):
            rel = f"c{cell:05d}/r{index:05d}"
            run = folder / rel
            run.mkdir(parents=True)
            targets = [dict(run=index, target_id=1, state="CENSORED", n_grid=2,
                            sse_pos_grid_m2=8 if world == "ladder" else 32, sse_vel_grid_m2ps2=2),
                       dict(run=index, target_id=2, state="CENSORED" if world == "ladder" else "FAILED",
                            n_grid=1, sse_pos_grid_m2=10000, sse_vel_grid_m2ps2=10000)]
            cc.write_csv(run/"targets.csv", targets[0], targets)
            result = hashlib.sha256(rel.encode()).hexdigest()
            run_identity = dict(status="OK", mode="CAMPAIGN", run_id=f"{cid}/{rel}", run_index=index,
                                master_seed=c["master_seed"], stop=None, campaign=dict(id=cid, cell=cell, stage=1, arm=arm))
            resolved = {"target_group": [dict(name="ac", count="100")]}
            for rule in spec["campaign"]["set"] + spec["arm"][cell]["set"]:
                parts = rule["key"].split(".")
                part = resolved
                for key in parts[:-1]:
                    part = part.setdefault(key, {})
                part[parts[-1]] = cc.manifest_value(rule["value"])
            plugins = [dict(alg_id=alg, variant="STANDARD", short_name=alg.removeprefix("ALG-").removesuffix("-v1"),
                            layers=[layer]) for alg, layer in zip(resolved["policy"]["plugins"], ("L1", "L2"))]
            rm = dict(run=run_identity, plugins=plugins, results=dict(result_hash=result), build=build, tool=identity,
                      registry=dict(hash="c"*64),
                      flags=dict(exploratory=False, exploratory_reasons=[]), config=dict(hash_cell=DIGEST, resolved=resolved),
                      log=dict(level="L3" if index<2 else "L1", files=[dict(path="targets.csv", sha256=cc.sha256(run/"targets.csv"))]),
                      scenario=dict(load=dict(max=.6, mean=.4, q10=.1, q50=.4, q90=.6, n_cov=[95,88,72])))
            dump(run/"manifest.json", rm)
            marker(run, result)
            (run/"model_card.md").write_text("- Standard options only: yes\n", encoding="utf-8")
            batches["batch_runs.csv"].append(dict(cell=cell, run=index, stage=1, status="OK", exploratory=0,
                                                  result_hash16=result[:16], e=1, group="ALL"))
        for e in METRICS:
            value = "0" if e in ("84", "85", "86") else ("0.12500" if world == "ladder" else "0.37500")
            batches["batch_cells.csv"].append(dict(cell=cell, arm=arm, row_kind="DESC", e=e, metric=f"m{e}",
                                                   group="ALL", form="RATIO", estimate=value, ci_lo="0", ci_hi="0.49",
                                                   ci_method="BOOT_PCT", ci_level=".95", n_runs=10, n_targets=1000,
                                                   n_samples=1000, n_ok=10, n_abort=0, n_rejected=0, exploratory=0, search_share_low=0))
        if cell:
            for e in PAIR:
                batches["batch_pairs.csv"].append(dict(hypothesis="H-ALG-102", cell_a=cell, cell_b=0, e=e, metric=f"m{e}",
                                                       form="RMS", n_common=10, n_surv=9 if e in ("64","65") else "",
                                                       diff="-0.01700", ci_lo="-0.04", ci_hi="0.03", ci_method="BOOT_PCT",
                                                       ci_level=".95", r_ab=".7", n_abort=0, exploratory=0, comparable=int(not (e=="27" and cell>3))))
    for name, data in batches.items():
        path = folder / name
        cc.write_csv(path, list(data[0]) if data else ["cell"], data)
        m["batch_files"].append(dict(path=name, rows=len(data), sha256=cc.sha256(path)))
    dump(folder/"campaign_manifest.json", m)
    return folder, file


def marker(run, result):
    (run/"DONE").write_text(f"status=OK\nresult_hash={result}\nmanifest_sha256={cc.sha256(run/'manifest.json')}\n",
                            encoding="ascii")


class Checker(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.folder, self.file = fixture(self.root, "ladder")

    def audit(self):
        return cc.check(self.folder, self.file, DIGEST)

    def test_complete_and_noncomparable(self):
        report = self.audit()
        self.assertEqual((len(report.cells), report.bad_cells, len(report.bad_pairs)), (6, set(), 2))
        self.assertTrue(all("comparable=0" in r["reason"] for r in report.exclusions))

    def test_one_bad_card_excludes_all_affected_aggregates(self):
        (self.folder/"c00000/r00003/model_card.md").write_text("- Standard options only: no (ORACLE)\n")
        report = self.audit()
        self.assertEqual(report.bad_cells, {0})
        self.assertEqual(len(report.bad_pairs), 5*len(PAIR))
        self.assertTrue(any(r.get("run")==3 and "ORACLE" in r["reason"] for r in report.exclusions))

    def test_publication_requires_tag_and_unmodified_source(self):
        paths = [self.folder / "campaign_manifest.json", *self.folder.glob("c*/r*/manifest.json")]
        for path in paths:
            value = json.loads(path.read_bytes())
            value["tool"]["code"].update(dirty=True, tag=None)
            dump(path, value)
            if path.name == "manifest.json":
                marker(path.parent, value["results"]["result_hash"])
        report = self.audit()
        self.assertEqual(report.bad_cells, set(report.cells))
        runs = [row for row in report.exclusions if row["kind"] == "run"]
        self.assertEqual(len(runs), report.manifest["counts"]["OK"])
        self.assertTrue(all("modified" in r["reason"] and "no source tag" in r["reason"] for r in runs))

    def test_search_share_and_deadline_conditions_are_independent(self):
        entries = self.folder / "batch_cells.csv"
        cells = list(cc.rows(entries))
        for row in cells:
            if row["cell"] == "0":
                row["search_share_low"] = "1"
        cc.write_csv(entries, cells[0], cells)
        pairs = self.folder / "batch_pairs.csv"
        data = list(cc.rows(pairs))
        for row in data:
            row["comparable"] = "0"
        cc.write_csv(pairs, data[0], data)
        path = self.folder / "campaign_manifest.json"
        manifest = json.loads(path.read_bytes())
        for f in manifest["batch_files"]:
            f["sha256"] = cc.sha256(self.folder / f["path"])
        dump(path, manifest)
        report = self.audit()
        for key, row in report.pairs.items():
            self.assertEqual(key in report.bad_pairs, key[3] == "27" and key[1] > 3)
            self.assertEqual(row["search_share_low"], "1")
            self.assertEqual((row["arm_search_occupancy"], row["base_search_occupancy"]),
                             ("0.25000", "0.25000"))

    def test_corrupt_or_missing_artifacts(self):
        run = self.folder/"c00000/r00000"
        for path in (run/"DONE", run/"manifest.json", self.file, self.folder/"batch_capacity.csv"):
            with self.subTest(path=path):
                original = path.read_bytes()
                path.write_bytes(original+b" ")
                with self.assertRaises(cc.AuditError):
                    self.audit()
                path.write_bytes(original)
        (self.folder/"c00000/r00099").mkdir()
        with self.assertRaisesRegex(cc.AuditError, "unexpected"):
            self.audit()

    def test_seed_logging_hash_and_run_identity(self):
        run = self.folder/"c00000/r00000"
        path = run/"manifest.json"
        source = path.read_bytes()
        for section, key, value in (("log","level","L1"), ("run","master_seed","0"), ("run","run_index",4),
                                    ("config","hash_cell","0"*64), ("build","exe_sha256","e"*64),
                                    ("registry","hash","d"*64)):
            with self.subTest(section=section, key=key):
                m = json.loads(source)
                m[section][key] = value
                dump(path, m)
                marker(run, m["results"]["result_hash"])
                with self.assertRaises(cc.AuditError):
                    self.audit()

    def test_campaign_counters_and_missing_indices(self):
        path = self.folder/"campaign_manifest.json"
        source = path.read_bytes()
        for section, key, value in (("counts","ABORT_USER",1), ("counts","REJECTED",1), ("env","finalize_failures",[1]),
                                    ("campaign","runs_total",11), ("campaign","file_sha256","0"*64)):
            with self.subTest(key=key):
                m = json.loads(source)
                m[section][key] = value
                dump(path, m)
                with self.assertRaises(cc.AuditError):
                    self.audit()
        path.write_bytes(source)
        (self.folder/"c00000/r00001").rename(self.folder/"c00000/x")
        with self.assertRaisesRegex(cc.AuditError,"missing"):
            self.audit()

    def test_batch_cell_eligibility_and_auxiliary_rows(self):
        path = self.folder/"batch_cells.csv"
        data = list(cc.rows(path))
        data[0]["exploratory"] = "1"
        for name in ("N_TARGETS", "N_TRACKS"):
            data.append(dict(data[0], e="", metric=name))
        cc.write_csv(path, data[0], data)
        manifest = self.folder/"campaign_manifest.json"
        m = json.loads(manifest.read_bytes())
        record = next(f for f in m["batch_files"] if f["path"] == path.name)
        record.update(rows=len(data), sha256=cc.sha256(path))
        dump(manifest, m)
        report = self.audit()
        self.assertEqual(report.bad_cells, {0})
        self.assertTrue(any(r["reason"]=="batch_cells.csv exploratory=1" for r in report.exclusions))

    def test_launch_receipt_preserves_original_command_and_exit(self):
        log = self.root/"launch.jsonl"
        command = [str(self.file), "--campaign", str(self.file), "--out", str(self.root), "--threads", "6", "--verify-done"]
        argv = ["--exe-sha256", cc.sha256(self.file), "--log", str(log), "--", *command]
        with patch.object(cc.subprocess, "run", return_value=cc.subprocess.CompletedProcess(command, 2)) as proc:
            self.assertEqual(cc.launch(argv), 2)
            proc.assert_called_once_with(command, check=False)
        start, end = map(json.loads, log.read_text(encoding="utf-8").splitlines())
        self.assertEqual(start["launch_id"], end["launch_id"])
        self.assertIsNone(start["end"])
        self.assertEqual((end["exit"], end["argv"]), (2, command))


if __name__ == "__main__":
    unittest.main()
