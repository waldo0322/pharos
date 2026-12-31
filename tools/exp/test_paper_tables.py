# SPDX-License-Identifier: MIT
"""Test eligibility, paired signs, shared survivors and the two-world archive."""
import csv
import json
import os
import sys
import tempfile
import tomllib
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import paper_tables as pt
from test_campaign_check import DIGEST, ROOT, fixture

DISPLAY = ("Static+EDF", "Static+WMDD", "Static+TB", "Static+HPEDF", "VKB+EDF", "WB+EDF")


class Renderer(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.root = Path(cls.tmp.name)
        cls.inputs = [fixture(cls.root, w) for w in ("ladder", "sched")]
        cls.log = cls.root / "launch.jsonl"
        with cls.log.open("w", encoding="utf-8") as stream:
            for folder, f in cls.inputs:
                event = dict(argv=["pharos.exe", "--campaign", str(f), "--out", str(folder.parent), "--threads", "6"],
                             cwd=str(cls.root), start="2026-01-01T00:00:00Z", end="2026-01-01T00:00:02Z", exit=0)
                print(json.dumps(event), file=stream)

    def setUp(self):
        self.audits = [pt.check(d, f, DIGEST) for d, f in self.inputs]

    def test_tracked_design(self):
        table = tomllib.loads((ROOT/"presets/std_edf_cal_ladder.toml").read_text(encoding="utf-8"))["alg"]["edf"]["aircraft"]
        for name, world in zip(pt.FILES, ("NONE", "SCHEDULED")):
            spec = tomllib.loads((ROOT/"campaigns"/name).read_text(encoding="utf-8"))
            self.assertEqual([a["name"] for a in spec["arm"]], list(pt.POLICIES))
            self.assertEqual(spec["axis"][0]["values"], [100,200,300,400,500])
            self.assertEqual(list(map(str,spec["pair"][0]["metrics"])), pt.PAIR_METRICS)
            c = spec["campaign"]
            self.assertEqual((c["cell_kind"],c["master_seed"],c["run_index_base"]), ("LOOK",20270601,0))
            sets = {r["key"]:r["value"] for r in c["set"]}
            self.assertEqual(sets["models.MDL-RRM-SEARCH-v1"],world)
            self.assertEqual((sets["logging.level"],sets["logging.detail_runs_per_cell"],sets["evaluation.stat.runs_look_metric"]),
                             ("L1",2,30))
            expected_plugins = (["ALG-EDF-v1"], ["ALG-EDF-v1", "ALG-WMDD-v1"],
                                ["ALG-EDF-v1", "ALG-TB-v1"], ["ALG-EDF-v1", "ALG-HPEDF-v1"],
                                ["ALG-VKB-v1"], ["ALG-WB-v1"])
            for arm, expected in zip(spec["arm"], expected_plugins, strict=True):
                config = {r["key"]:r["value"] for r in arm["set"]}
                plugins = config["policy.plugins"]
                self.assertEqual(plugins, expected)
                if "ALG-EDF-v1" in plugins:
                    self.assertEqual({k:config[f"alg.edf.aircraft.{k}"] for k in table},table)

    def test_exact_sources_signs_and_bands(self):
        t, excluded = pt.collect(self.audits)
        self.assertEqual(len(t["failure"]),12)
        self.assertEqual([(r["policy"], r["targets"]) for r in t["load_bands"]], [("Static+EDF", 100)] * 2)
        self.assertEqual([t["failure"][i]["estimate"] for i in (0,6)],["0.12500","0.37500"])
        pair = next(r for r in t["paired"] if r["e"]=="64")
        self.assertEqual([pair[k] for k in ("policy","base","diff","ci_lo","ci_hi","n_common","n_surv","comparable")],
                         ["Static+WMDD","Static+EDF","-0.01700","-0.04","0.03","10","9","1"])
        self.assertFalse(any(r["policy"]=="VKB+EDF" and r["e"]=="27" for r in t["paired"]))
        self.assertTrue(any("comparable=0" in r["reason"] and "L1" in r["reason"] for r in excluded))
        search = {r["e"]:r for r in t["search"] if r["policy"]=="Static+EDF"}
        self.assertEqual(search["1"]["on_minus_off"], "0.25000")
        self.assertEqual((search["64"]["on_minus_off"],search["64"]["n_surv"]), ("2.0",10))
        self.assertEqual([pt.load_band(x) for x in (.6,.60001,.99999,1)], ["underload","middle","middle","overload"])

    def test_starvation_and_undefined_measures(self):
        a = self.audits[1]
        a.desc[0,"1"]["search_share_low"] = "1"
        a.desc[1,"27"]["estimate"] = ""
        t, excluded = pt.collect(self.audits)
        row, = (r for r in t["search"] if (r["policy"], r["e"]) == ("Static+EDF", "1"))
        self.assertEqual(row["search_share_low"], "1")
        self.assertEqual((row["off_search_occupancy"], row["on_search_occupancy"]), ("0.25000", "0.75000"))
        self.assertTrue(any(r["kind"]=="measure" and r["e"]=="27" for r in excluded))

    def test_cross_world_deadline_and_load_checks(self):
        off, on = self.audits
        on.discarded[1] = "0.1"
        off.desc[2,"6"]["estimate"] = "0.01"
        on.desc[3,"86"]["estimate"] = "0.2"
        tables, excluded = pt.collect(self.audits)
        for e, expected in (("27", {0,4,5}), ("42", {0,1,2,4,5})):
            self.assertEqual({r["on_cell"] for r in tables["search"] if r["e"] == e}, expected)
        self.assertTrue(any("discarded tracking looks per run=0.1" in r["reason"] for r in excluded))

    def test_ineligible_cells_never_enter_a_difference(self):
        a = self.audits[0]
        a.bad_cells.update(a.cells)
        a.bad_pairs.update(a.pairs)
        t, excluded = pt.collect(self.audits)
        self.assertFalse(t["search"])
        self.assertFalse(any(r["world"]=="NONE" for r in t["paired"]+t["failure"]))
        self.assertTrue(any(r["kind"]=="world_difference" for r in excluded))

    def test_wrong_design_or_launch_rejected(self):
        with self.assertRaises(pt.AuditError):
            pt.verify_design(self.audits[0],pt.FILES[0],False)
        with self.assertRaises(pt.AuditError):
            pt.verify_design(self.audits[0],pt.FILES[1],True)
        path = self.root/"wrong.jsonl"
        path.write_text(self.log.read_text().replace('"exit": 0','"exit": 2'),encoding="utf-8")
        with self.assertRaisesRegex(pt.AuditError, "exit code"):
            pt.receipts(path, self.audits)

    def test_old_runs_with_renamed_fixture(self):
        root = self.root / "legacy"
        root.mkdir()
        folder, path = fixture(root, "ladder", legacy_arms=True)
        original_hash = pt.sha256(path)
        path.write_bytes(self.inputs[0][1].read_bytes())
        old = pt.check(folder, path, DIGEST, legacy_fixture=pt.legacy_fixture)
        self.assertEqual(old.definition["file_sha256"], original_hash)
        pt.verify_design(old, pt.FILES[0], dry=True)
        mixed = [old, self.audits[1]]
        tables, exclusions = pt.collect(mixed)
        self.assertTrue(all(tables.values()))
        self.assertEqual([r["policy"] for r in tables["failure"]], list(DISPLAY) * 2)
        self.assertEqual({r["base"] for r in tables["paired"]}, {"Static+EDF"})
        self.assertEqual({r["arm"] for r in exclusions}, {"VKB+EDF", "WB+EDF"})
        self.assertEqual(list(pt.run_hash_rows(mixed)), list(pt.run_hash_rows(self.audits)))
        path.write_bytes(path.read_bytes() + b"# changed beyond the rename\n")
        with self.assertRaisesRegex(pt.AuditError, "fixture SHA-256"):
            pt.check(folder, path, DIGEST, legacy_fixture=pt.legacy_fixture)

    def test_unknown_arm(self):
        self.audits[0].spec["arm"][1]["name"] = "unexpected"
        with self.assertRaisesRegex(ValueError, "unknown paper arm.*unexpected"):
            pt.verify_design(self.audits[0], pt.FILES[0], dry=True)

    def test_provenance_must_agree(self):
        code = self.audits[1].manifest["tool"]["code"]
        for field, different in (("tag", "different-tag"), ("commit", "e"*40)):
            with self.subTest(field=field):
                original = code[field]
                code[field] = different
                with self.assertRaises(pt.AuditError) as error:
                    pt.render(self.audits, self.root/"disagree", self.log, dry=True)
                self.assertIn(original, str(error.exception))
                self.assertIn(different, str(error.exception))
                code[field] = original
        self.audits[1].registry_hash = "f"*64
        with self.assertRaisesRegex(pt.AuditError, "registry hash"):
            pt.render(self.audits, self.root/"disagree", self.log, dry=True)

    def test_archive_contents(self):
        out = self.root/"paper"
        local_receipt = self.inputs[1][0]/"launch.jsonl"
        local_receipt.write_bytes(self.log.read_bytes())
        self.addCleanup(local_receipt.unlink)
        pt.render(self.audits,out,self.log,dry=True)
        with (out/"files.csv").open(encoding="utf-8") as stream:
            entries = list(csv.DictReader(stream))
        sizes = {r["file"]:int(r["bytes"]) for r in entries}
        self.assertEqual(set(sizes), {
            "failure.csv", "causes.csv", "timing_resources.csv", "context.csv", "paired.csv",
            "search.csv", "load_bands.csv", "run_hashes.csv", "stream_hashes.csv", "exclusions.csv",
            "provenance.txt", "files.csv",
        })
        self.assertEqual(sizes,{p.name:p.stat().st_size for p in out.iterdir()})
        for entry in entries:
            p = out / entry["file"]
            self.assertEqual(entry["sha256"], "" if p.name == "files.csv" else pt.sha256(p))
        expected_lines = ["source_tag: test", "source_commit: " + "b"*40, "executable_sha256: " + DIGEST,
                          "registry_hash: " + "c"*64, "launch_log_sha256: " + pt.sha256(self.log)]
        for audit, receipt_hash in zip(self.audits, ("absent", pt.sha256(local_receipt))):
            cid = audit.definition["id"]
            name = Path(os.path.relpath(audit.fixture, ROOT)).as_posix()
            expected_lines.extend([f"{cid}.launch_sha256: {receipt_hash}", f"{cid}.campaign_path: {name}",
                                   f"{cid}.campaign_sha256: {pt.sha256(audit.fixture)}", f"{cid}.runs: 60"])
        expected_lines.append("run_hashes_sha256: " + pt.sha256(out/"run_hashes.csv"))
        expected_lines.append("stream_hashes_sha256: " + pt.sha256(out/"stream_hashes.csv"))
        self.assertEqual((out/"provenance.txt").read_bytes(), ("\n".join(expected_lines) + "\n").encode("ascii"))
        for table in (p for p in out.glob("*.csv") if p.name != "files.csv"):
            data = list(pt.rows(table))
            self.assertTrue(data, table.name)
            for row in data:
                for column in {"policy", "base", "arm"} & row.keys():
                    self.assertIn(row[column], DISPLAY, table.name)
        self.assertEqual(next(pt.rows(out/"paired.csv"))["diff"],"-0.01700")
        hashes = list(pt.rows(out/"run_hashes.csv"))
        expected = [(world, str(cell), str(index)) for world in pt.WORLDS for cell in range(6) for index in range(10)]
        self.assertEqual([(r["world"], r["cell"], r["run_index"]) for r in hashes], expected)
        manifest = json.loads((self.inputs[0][0]/"c00000/r00000/manifest.json").read_bytes())
        self.assertEqual(hashes[0]["result_hash"], manifest["results"]["result_hash"])
        streams = list(pt.rows(out/"stream_hashes.csv"))
        for row, ref in zip(streams, hashes, strict=True):
            path = self.root / row["campaign"] / f"c{int(row['cell']):05d}" / f"r{int(row['run_index']):05d}"
            results = json.loads((path / "manifest.json").read_bytes())["results"]
            prefixes = {k: results["streams"][k]["digest"][:16] for k in ("truth", "timeline", "meas", "track")}
            self.assertEqual(row, {**ref, **prefixes})

    def test_invalid_stream_digest(self):
        for bad in (None, "a" * 16, "0" * 63 + "z"):
            self.audits[0].run_streams[0, 0]["track"]["digest"] = bad
            with self.subTest(digest=bad), self.assertRaisesRegex(ValueError, "track.digest"):
                list(pt.run_hash_rows(self.audits))

    def test_published_exclusion_text(self):
        for audit in self.audits:
            audit.manifest["tool"]["code"]["tag"] = "v1.0.0"
        out = self.root / "paper-exclusions"
        pt.render(self.audits, out, self.log, dry=True)
        row = next(r for r in pt.rows(out / "exclusions.csv") if r["kind"] == "pair" and r["e"] == "27")
        self.assertEqual(row["reason"], "different L1 item or parameters; comparable=0")


if __name__ == "__main__":
    unittest.main()
