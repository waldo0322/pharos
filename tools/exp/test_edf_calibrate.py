# SPDX-License-Identifier: MIT
"""Tests of tools/exp/edf_calibrate.py (CH15 TST-EXP-010; standard library only).

  python -I -B tools/exp/test_edf_calibrate.py

TST-EXP-010: TV-EXP-016 rounding and rejection, TV-EXP-015's four tables, duplicate `file`, the table format
(EDFCAL_FILE) and meta.title, the four regenerated tables against the committed presets (byte equality), and the
standard files that carry the tables (both classes of SCN-LOAD-W2-BASE). The calibration world (Algorithm 15.1, CH10
INF-CONFIG-v1): CH10 rules of the values the tool reads, from `set` and from the world files, and the field
world_scenario. EQ-15-039 at far edges where R^4 or G_stc underflows, and the E-NUM of inputs without a finite design
SNR. The commit named by the committed records holds the generator. Also the numeric pieces the tool computes itself:
CH12 TV-LOG-001 (numeric text), CH03 TV-EXE-008 (eta_k), TV-EXE-009 (NCI) and TV-EXE-010 (BLAIR-OR).
Expected values come from the test fixtures and committed calibration files. Exit code 0 when every test passes.
"""
import contextlib
import csv
import hashlib
import importlib.util
import io
import json
import math
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import tomllib
import unittest
from unittest import mock

sys.dont_write_bytecode = True
HERE = pathlib.Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location("edf_calibrate", HERE / "edf_calibrate.py")
ec = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(ec)
ROOT = ec.REPO_ROOT
SETTINGS = ROOT / "experiments" / "exp_cal" / "edfcal.toml"
published_records = unittest.skipUnless(
    (ROOT / "results" / "EXP-CAL").is_dir(), "published calibration records require results/EXP-CAL")

# TV-EXP-015 (CH15 15.3.4): design range (m), design SNR (dB), NCI k = 2 P, ladder / ladder_t05 / ladder_t2 T,
# BLAIR-OR k = 1 P, blair6 T.
TV_EXP_015 = [
    (20000.0, 40.2410, 0.999999, 1000000, 500000, 2000000, 0.999996, 1000000),
    (40000.0, 33.4826, 0.999972, 1000000, 500000, 2000000, 0.999913, 1000000),
    (60000.0, 26.4389, 0.999303, 1000000, 500000, 2000000, 0.997864, 1000000),
    (80000.0, 21.4414, 0.993468, 990000, 500000, 1990000, 0.980938, 980000),
    (100000.0, 17.5650, 0.965838, 970000, 480000, 1930000, 0.909518, 910000),
    (120000.0, 14.3977, 0.883017, 880000, 440000, 1770000, 0.734511, 730000),
    (135865.9, 12.2406, 0.757778, 760000, 380000, 1520000, 0.530714, 530000),
]
TV_EDGES = [0.0, 20000.0, 40000.0, 60000.0, 80000.0, 100000.0, 120000.0]
TABLES = {"ladder": (2, 3), "ladder_t05": (2, 4), "ladder_t2": (2, 5), "blair6": (1, 7)}  # k, column of T
P_COLUMN = {"ladder": 2, "ladder_t05": 2, "ladder_t2": 2, "blair6": 6}

# CH12 TV-LOG-001: binary64 bits, CSV/JSON text, TOML text.
TV_LOG_001 = [
    ("0000000000000000", "0", "0.0"), ("8000000000000000", "0", "0.0"), ("3fb999999999999a", "0.1", "0.1"),
    ("4059000000000000", "100", "100.0"), ("3e7ad7f29abcaf48", "1e-07", "1e-07"), ("4341c37937e08000", "1e+16", "1e+16"),
    ("0000000000000001", "5e-324", "5e-324"),
    ("7fefffffffffffff", "1.7976931348623157e+308", "1.7976931348623157e+308"),
    ("40c3880000000000", "10000", "10000.0"), ("40f86a0000000000", "1e+05", "1e+05"),
    ("3f50624dd2f1a9fc", "0.001", "0.001"), ("3f1a36e2eb1c432d", "1e-04", "1e-04"),
    ("40fe240c9fbe76c9", "123456.789", "123456.789"), ("c004000000000000", "-2.5", "-2.5"),
    ("4132d68700000000", "1234567", "1234567.0"), ("3eb92a737110e454", "1.5e-06", "1.5e-06"),
    ("402ba18a998fffa0", "13.815510557964274", "13.815510557964274"),
    ("4340000000000000", "9007199254740992", "9007199254740992.0"), ("430c6bf526340000", "1e+15", "1e+15"),
    ("3fd5555555555555", "0.3333333333333333", "0.3333333333333333"),
    ("0010000000000000", "2.2250738585072014e-308", "2.2250738585072014e-308"),
    ("441ac53a7e04bcda", "123456789012345683968", "123456789012345683968.0"),
    ("43b0000000000010", "1152921504606851072", "1152921504606851072.0"), ("4480f0cf064dd592", "1e+22", "1e+22"),
    ("bf201f31f46ed246", "-0.000123", "-0.000123"), ("3f91df46a2529d39", "0.017453292519943295", "0.017453292519943295"),
    ("3fa999999999999a", "0.05", "0.05"), ("41b1de784a000000", "299792458", "299792458.0"),
    ("410095cee147ae14", "135865.86", "135865.86"), ("3f90624dd2f1a9fc", "0.016", "0.016"),
    ("415854a640000000", "6378137", "6378137.0"),
]

# CH03 TV-EXE-008, P_fa = 1e-6, k = 1 - 5.
TV_EXE_008 = [13.815510557964274, 16.68842079085992, 19.129168188604844, 21.350456963272137, 23.431523423392193]
# CH03 TV-EXE-009 (NCI, P_fa = 1e-6): model, k, P_d at 10 dB, P_d at 20 dB.
TV_EXE_009 = [
    ("SW0", 1, 0.24804927573644275, 1.0), ("SW0", 2, 0.7871358777894357, 1.0), ("SW0", 5, 0.9998908192436844, 1.0),
    ("SW1", 1, 0.2848035868435803, 0.8721557721439984), ("SW1", 2, 0.47430886948426665, 0.9249279578544919),
    ("SW1", 5, 0.6837033652376217, 0.9619647248305687), ("SW3", 1, 0.2918820910828369, 0.9652566475339911),
    ("SW3", 2, 0.5521088104243749, 0.987763704386024), ("SW3", 5, 0.813624744011294, 0.9968411222892758),
    ("SW2", 5, 0.9348424787996548, 0.999995381642751), ("SW4", 2, 0.6215291075937436, 0.9994534615942826),
    ("SW4", 5, 0.9784192612832533, 0.9999999996133048),
]
# CH03 TV-EXE-010 (BLAIR-OR, scan fluctuation, P_fa = 1e-6).
TV_EXE_010 = [
    ("SW1", 2, 0.36114301743886734, 0.897586163612866), ("SW1", 5, 0.4576695210224895, 0.9219537711742264),
    ("SW3", 2, 0.39521904632089755, 0.9777049382775248), ("SW3", 5, 0.5298186295987395, 0.9870495058292691),
]

SETTINGS_HEAD = "# SPDX-License-Identifier: MIT\n"
LADDER_ENTRY = """[[edfcal.table]]
file = "presets/std_edf_cal_{name}.toml"
world_scenario = "{world}"
set = [ {{ key = "models.MDL-RAD-LOOKCOMB-v1", value = "NCI" }},
        {{ key = "models.MDL-TGT-RCSFLUCT-v1", value = "SW3" }} ]
classes = {classes}
design_rcs_m2 = 1.0
target_period_us = {period}
"""


def entry(name="t", world="scenarios/scn_load_base.toml", classes='["aircraft"]', period=1000000):
    return LADDER_ENTRY.format(name=name, world=world, classes=classes, period=period)


def entry_with(key, value, world="scenarios/scn_load_base.toml"):
    """entry() with one more `set` element; value is TOML text."""
    return entry(world=world).replace('value = "SW3" }', 'value = "SW3" }, { key = "%s", value = %s }' % (key, value))


def entry_set(pairs, world="scenarios/scn_load_base.toml", name="t"):
    """An entry of class aircraft whose `set` is exactly pairs, (key, TOML text of the value) in order."""
    sets = ", ".join('{ key = "%s", value = %s }' % kv for kv in pairs)
    return ('[[edfcal.table]]\nfile = "presets/std_edf_cal_%s.toml"\nworld_scenario = "%s"\nset = [ %s ]\n'
            'classes = ["aircraft"]\ndesign_rcs_m2 = 1.0\ntarget_period_us = 1000000\n' % (name, world, sets))


WORLD_HEAD = '[meta]\nkind = "SCENARIO"\nformat_version = "1.0"\nid = "SCN-CALTEST"\n'
TARGET = '\n[[target]]\nname = "t1"\nkind = "AIRCRAFT-SEGMENTS"\n'
GROUP = '\n[[target_group]]\nname = "ac"\nkind = "AIRCRAFT"\ncount = 1\n'
HEAVY_GROUP = GROUP + '\n[[target_group]]\nname = "hv"\nkind = "AIRCRAFT"\ncount = 1\ntrack_class = "heavy"\n'


SEARCH_GRID = "\n[search]\nframe_us = 999600\ndwells_per_frame = 300\n"


def world_text(root="", meta="", tables="", groups=GROUP):
    """A world scenario: class aircraft at k = 2, one aircraft group, the search grid of the ladder (the registry
    default search variant SCHEDULED requires it, CH08 8.8.1), every other key at its registry default."""
    return root + WORLD_HEAD + meta + "\n[track_class.aircraft]\ndwells = 2\n" + SEARCH_GRID + tables + groups


class Tree:
    """A temporary repository tree for the tool: the schema of this tree, scenarios/w.toml and presets/<name>.toml."""

    def __init__(self, scenario, presets=None):
        self.dir = tempfile.TemporaryDirectory()
        root = pathlib.Path(self.dir.name).resolve()
        files = {"scenarios/w.toml": scenario}
        files.update({"presets/%s.toml" % name: text for name, text in (presets or {}).items()})
        for rel, text in files.items():
            (root / rel).parent.mkdir(parents=True, exist_ok=True)
            (root / rel).write_bytes((SETTINGS_HEAD + text).encode("utf-8"))
        (root / ec.SCHEMA_REL).parent.mkdir(parents=True)
        shutil.copyfile(ROOT / ec.SCHEMA_REL, root / ec.SCHEMA_REL)
        self.patch = mock.patch.object(ec, "REPO_ROOT", root)

    def __enter__(self):
        self.patch.start()
        return self

    def __exit__(self, *exc):
        self.patch.stop()
        self.dir.cleanup()


class Settings:
    """A settings file in a temporary folder."""

    def __init__(self, text):
        self.dir = tempfile.TemporaryDirectory()
        self.path = pathlib.Path(self.dir.name) / "edfcal.toml"
        self.path.write_bytes((SETTINGS_HEAD + text).encode("utf-8"))

    def __enter__(self):
        return self.path

    def __exit__(self, *exc):
        self.dir.cleanup()


def outputs_of(text):
    with Settings(text) as p:
        return ec.build_outputs(p)


def csv_rows(data):
    return list(csv.DictReader(io.StringIO(data.decode("utf-8"))))


class NumericText(unittest.TestCase):
    def test_tv_log_001(self):
        for bits, text, toml_text in TV_LOG_001:
            x = struct.unpack(">d", bytes.fromhex(bits))[0]
            with self.subTest(bits=bits):
                self.assertEqual(ec.num_text(x), text)
                self.assertEqual(ec.toml_float(x), toml_text)


class Numerics(unittest.TestCase):
    def test_tv_exe_008_eta(self):
        for k, want in enumerate(TV_EXE_008, start=1):
            with self.subTest(k=k):
                got = ec.eta(k, 1e-6)
                self.assertLessEqual(abs(got - want), 4e-16 * want)

    def test_tv_exe_009_nci(self):
        for model, k, p10, p20 in TV_EXE_009:
            for snr, want in ((10.0, p10), (100.0, p20)):
                with self.subTest(model=model, k=k, snr=snr):
                    self.assertLessEqual(abs(ec.look_pd(snr, k, 1e-6, model, "NCI") - want), 1e-13)

    def test_tv_exe_010_blair_or(self):
        for model, k, p10, p20 in TV_EXE_010:
            for snr, want in ((10.0, p10), (100.0, p20)):
                with self.subTest(model=model, k=k, snr=snr):
                    self.assertLessEqual(abs(ec.look_pd(snr, k, 1e-6, model, "BLAIR-OR") - want), 1e-13)


class Rounding(unittest.TestCase):
    def test_tv_exp_016(self):
        p = (1.0, 0.999996, 0.99504, 0.99496, 0.9655, 0.5, 0.104, 0.09, 0.0)
        want = (1000000, 1000000, 1000000, 990000, 970000, 500000, 100000, 100000, 100000)
        self.assertEqual(tuple(ec.band_period_us(1000000, x, 100000) for x in p), want)

    def test_llround_halves_away_from_zero(self):
        self.assertEqual([ec.llround(x) for x in (0.5, 1.5, 2.5, 2.4999999999999996, -0.5, 0.49999999999999994)],
                         [1, 2, 3, 2, -1, 0])

    def test_table_minimum_with_spacing_disabled(self):
        text = entry_with("radar.min_set_interval_us", "0")
        rows = csv_rows(outputs_of(text.replace("target_period_us = 1000000", "target_period_us = 100000"))
                        ["results/EXP-CAL/calibration_t.csv"])
        self.assertEqual([int(row["T_us"]) for row in rows], [100000] * len(TV_EDGES))
        with self.assertRaisesRegex(ec.CfgError, "target_period_us 90000"):
            outputs_of(text.replace("target_period_us = 1000000", "target_period_us = 90000"))


class Tables(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = ec.build_outputs(SETTINGS)

    def test_tv_exp_015(self):
        for name, (k, tcol) in TABLES.items():
            rows = csv_rows(self.out["results/EXP-CAL/calibration_%s.csv" % name])
            self.assertEqual(len(rows), 7)
            for j, (row, tv) in enumerate(zip(rows, TV_EXP_015)):
                with self.subTest(table=name, band=j):
                    self.assertEqual(row["class"], "aircraft")
                    self.assertEqual(int(row["band"]), j)
                    self.assertEqual(float(row["lower_edge_m"]), TV_EDGES[j])
                    self.assertLessEqual(abs(float(row["far_edge_m"]) - tv[0]), 0.05)
                    self.assertLessEqual(abs(float(row["snr_db"]) - tv[1]), 1e-4)
                    self.assertLessEqual(abs(float(row["p_look"]) - tv[P_COLUMN[name]]), 1e-6)
                    self.assertEqual(int(row["T_us"]), tv[tcol])
                    self.assertEqual(int(row["k"]), k)
            table = tomllib.loads(self.out["presets/std_edf_cal_%s.toml" % name].decode("utf-8"))
            t = table["alg"]["edf"]["aircraft"]
            self.assertEqual(t["band_edges_m"], TV_EDGES)
            self.assertEqual(t["period_us"], [tv[tcol] for tv in TV_EXP_015])
            self.assertEqual(t["k"], [k] * 7)

    def test_regenerated_tables_equal_committed_files(self):
        for name in TABLES:
            rel = "presets/std_edf_cal_%s.toml" % name
            with self.subTest(table=name):
                self.assertEqual(self.out[rel], (ROOT / rel).read_bytes())

    @published_records
    def test_regenerated_csv_matches_published_records(self):
        for name in TABLES:
            with self.subTest(table=name):
                rel = "results/EXP-CAL/calibration_%s.csv" % name
                self.assertEqual(self.out[rel], (ROOT / rel).read_bytes())

    @published_records
    def test_committed_records_describe_the_committed_inputs(self):
        for name in TABLES:
            with self.subTest(table=name):
                rec = json.loads((ROOT / ("results/EXP-CAL/calibration_%s.json" % name)).read_bytes())
                new = json.loads(self.out["results/EXP-CAL/calibration_%s.json" % name])
                self.assertEqual(list(rec), ["table_file", "table_sha256", "world_scenario", "world_scenario_sha256",
                                             "set", "waveform", "classes", "edfcal", "edfcal_sha256",
                                             "design_rcs_m2", "target_period_us", "tool"])
                self.assertEqual({k: v for k, v in rec.items() if k != "tool"},
                                 {k: v for k, v in new.items() if k != "tool"})
                self.assertEqual(rec["table_sha256"],
                                 hashlib.sha256((ROOT / rec["table_file"]).read_bytes()).hexdigest())
                self.assertEqual(rec["edfcal_sha256"], hashlib.sha256(SETTINGS.read_bytes()).hexdigest())
                self.assertEqual(rec["waveform"], 8)
                # A record that is part of its release commit cannot hold the hash of that commit. It names the tag.
                if rec["tool"]["code_commit"] is None:
                    self.assertRegex(rec["tool"]["code_tag"], r"^v[0-9]+\.[0-9]+\.[0-9]+$")
                else:
                    self.assertRegex(rec["tool"]["code_commit"], r"^[0-9a-f]{40}$")

    def test_committed_tables_have_the_table_format(self):
        for name in TABLES:
            with self.subTest(table=name):
                text = (ROOT / ("presets/std_edf_cal_%s.toml" % name)).read_text(encoding="utf-8")
                ec.check_table(text, name)
                self.assertIn('title = "Shared static period table: table %s"\n' % name, text)
                self.assertNotIn("\r", text)
                self.assertTrue(text.endswith("]\n") and not text.endswith("\n\n"))

    def test_ladder_example_bytes(self):
        """CH15 15.3.4 example of table ladder, below the SPDX line of every file of presets/ (CH10 10.7)."""
        want = ("# SPDX-License-Identifier: MIT\n"
                "# presets/std_edf_cal_ladder.toml -- shared static period table (CH15 15.3.4)\n"
                "# Written by tools/exp/edf_calibrate.py (INF-EDFCAL-v1). Do not edit by hand.\n"
                "[meta]\n"
                'kind = "PRESET"\n'
                'format_version = "1.0"\n'
                'title = "Shared static period table: table ladder"\n'
                'description = "Calibration record: results/EXP-CAL/calibration_ladder.json"\n'
                "\n"
                "[alg.edf.aircraft]\n"
                "band_edges_m = [0.0, 20000.0, 40000.0, 60000.0, 80000.0, 1e+05, 120000.0]\n"
                "period_us = [1000000, 1000000, 1000000, 990000, 970000, 880000, 760000]\n"
                "k = [2, 2, 2, 2, 2, 2, 2]\n")
        self.assertEqual(self.out["presets/std_edf_cal_ladder.toml"].decode("utf-8"), want)


class Format(unittest.TestCase):
    def setUp(self):
        self.text = (ROOT / "presets/std_edf_cal_ladder.toml").read_text(encoding="utf-8")

    def rejects(self, text, name="ladder"):
        with self.assertRaises(ec.CfgError) as cm:
            ec.check_table(text, name)
        self.assertEqual(cm.exception.token, "EDFCAL_FILE")

    def test_invalid_tables(self):
        self.rejects(self.text, "ladder_t2")                                                   # meta.title
        self.rejects(self.text.replace('kind = "PRESET"', 'kind = "SCENARIO"'))
        self.rejects(self.text.replace('format_version = "1.0"\n', 'format_version = "1.0"\nid = "X"\n'))
        self.rejects(self.text + "weight = 1.0\n")                                             # extra class key
        self.rejects(self.text + "\n[alg.hpedf]\nk_permille = 700\n")                          # extra plug-in table
        self.rejects(self.text + "\n[models]\nMDL-RAD-LOOKCOMB-v1 = \"NCI\"\n")                # extra table
        self.rejects(self.text.replace("880000, 760000]", "880000]"))                         # length
        self.rejects(self.text.replace("k = [2, 2, 2, 2, 2, 2, 2]", "k = [2, 2, 2, 2, 2, 2, 6]"))
        self.rejects(self.text.replace("760000]", "90000]"))                                  # below 100 000 us
        self.rejects(self.text.replace("[0.0, 20000.0", "[1.0, 20000.0"))                     # first edge
        self.rejects(self.text.replace("40000.0, 60000.0", "60000.0, 40000.0"))               # order

    def test_unequal_band_k_is_a_valid_format(self):
        ec.check_table(self.text.replace("k = [2, 2, 2, 2, 2, 2, 2]", "k = [1, 2, 2, 2, 2, 2, 5]"), "ladder")


class Rejection(unittest.TestCase):
    def assert_token(self, text, token):
        with self.assertRaises(ec.CfgError) as cm:
            outputs_of(text)
        self.assertEqual(cm.exception.token, token, str(cm.exception))

    def test_tv_exp_016_receive_window(self):
        self.assert_token("[edfcal]\nband_edges_m = [0.0, 20000.0, 140000.0]\n\n" + entry(), "EDFCAL_GRID")

    def test_tv_exp_016_duplicate_file(self):
        self.assert_token(entry("a") + "\n" + entry("a", period=500000), "EDFCAL_FILE")

    def test_grid(self):
        for edges in ("[1000.0, 20000.0]", "[0.0, 20000.0, 20000.0]", "[0.0, 40000.0, 20000.0]", "[]",
                      "[" + ", ".join("%d.0" % (5000 * i) for i in range(17)) + "]", "[0.0, 135865.95]"):
            with self.subTest(edges=edges):
                self.assert_token("[edfcal]\nband_edges_m = %s\n\n" % edges + entry(), "EDFCAL_GRID")
        out = outputs_of("[edfcal]\nband_edges_m = [0.0, 135865.94]\n\n" + entry())
        self.assertEqual(len(csv_rows(out["results/EXP-CAL/calibration_t.csv"])), 2)

    def test_file_format(self):
        cases = [
            entry() + "\n[meta]\nkind = \"SCENARIO\"\n",                                  # other top-level table
            "[edfcal]\nband_edges_m = [0.0]\nperiod = 1\n\n" + entry(),                  # unknown [edfcal] field
            entry().replace("target_period_us", "weight = 1\ntarget_period_us"),         # unknown entry field
            entry().replace("design_rcs_m2 = 1.0\n", ""),                                # missing field
            entry().replace("std_edf_cal_t", "edf_t"),                                   # file name
            entry().replace("std_edf_cal_t", "std_edf_cal_T"),
            entry(world="scenarios/no_such_file.toml"),
            entry(world="presets/blair96_radar.toml"),                                   # not a SCENARIO
            entry(classes="[]"),
            entry(classes='["aircraft", "aircraft"]'),
            entry().replace("design_rcs_m2 = 1.0", "design_rcs_m2 = 0.0"),
            entry().replace("design_rcs_m2 = 1.0", "design_rcs_m2 = 1000.5"),
            entry(period=90000),
            entry(period=10000010),
            entry().replace('value = "SW3" }', 'value = "SW3" }, { key = "models.MDL-TGT-RCSFLUCT-v1", value = "SW1" }'),
            entry().replace('value = "SW3" }', 'value = "SW9" }'),
            entry().replace('value = "SW3" }', 'value = "SW3" }, { key = "meta.title", value = "x" }'),
            entry().replace('value = "SW3" }', 'value = "SW3" }, { key = "run.master_seed", value = 1 }'),
            entry().replace('value = "SW3" }', 'value = "SW3" }, { key = "radar.no_such_key", value = 1 }'),
            entry().replace('value = "SW3" }', 'value = "SW3" }, { key = "target_group[zz].count", value = 1 }'),
            "x = 1\n" + entry(),
            "[edfcal]\nband_edges_m = [0.0]\n",                                          # no [[edfcal.table]]
            "[edfcal]\nband_edges_m = 0.0\n\n" + entry(),
        ]
        for text in cases:
            with self.subTest(text=text):
                self.assert_token(text, "EDFCAL_FILE")

    def test_world_class_and_dwell_count(self):
        self.assert_token(entry(classes='["aircraft_w10"]'), "EDFCAL_FILE")          # no target of the class
        self.assert_token(entry().replace('value = "SW3" }', 'value = "SW3" }, '
                                          '{ key = "radar.max_dwells_per_look", value = 1 }'), "EDFCAL_FILE")


def assert_refused(case, make_outputs, rule):
    """EDFCAL_FILE (CH15 15.1.12) whose text names the CH10 rule that the world breaks."""
    with case.assertRaises(ec.CfgError) as cm:
        make_outputs()
    case.assertEqual(cm.exception.token, "EDFCAL_FILE", str(cm.exception))
    case.assertIn(rule, str(cm.exception))


class WorldSet(unittest.TestCase):
    """Algorithm 15.1 resolves W under CH10 INF-CONFIG-v1: a `set` value or path that the simulator refuses is
    EDFCAL_FILE."""

    def refused(self, text, rule):
        assert_refused(self, lambda: outputs_of(text), rule)

    def test_values_outside_their_schema_element(self):
        """CH10 10.1.7 ranges: radar.waveform.id is fixed to 8 (TV-SCN-016 #3), radar_control.pfa_lin in
        [1e-12, 1e-2], target_group.count in [0, 65535], radar.max_dwells_per_look in [1, 5]; class names follow
        ^[a-z][a-z0-9_]{0,31}$ (CH10 10.2.5); an int64 key holds no float (CH10 10.1.1)."""
        for key, value, rule in (("radar.waveform.id", "7", "CFG_RANGE"),
                                 ("radar_control.pfa_lin", "0.2", "CFG_RANGE"),
                                 ("target_group[ac].count", "65536", "CFG_RANGE"),
                                 ("radar.max_dwells_per_look", "6", "CFG_RANGE"),
                                 ("track_class.aircraft.inherit", '"Aircraft"', "CFG_RANGE"),
                                 ("radar.n_elem", "55.0", "CFG_TYPE")):
            with self.subTest(key=key, value=value):
                self.refused(entry_with(key, value), rule)

    def test_target_arrays_need_a_selector(self):
        """CH10 10.1.3: elements of target and target_group are chosen only with a selector (CFG_PATH)."""
        self.refused(entry_with("target_group.count", "5"), "CFG_PATH")
        self.refused(entry_with("target.track_class", '"aircraft"'), "CFG_PATH")

    def test_s2_rules_of_the_values_read(self):
        """CH10 10.1.7: radar.waveform.tau_e_s is the fixed CH06 column; CH10 10.2.5: no class inherits itself; the
        schema limits of radar.stc.exponent (0 - 8) and radar.dwell_time_us (1 - 1000000)."""
        taus = "[1.35e-06, 2.25e-06, 4.05e-06, 5.85e-06, 1.17e-05, 2.34e-05, 4.68e-05, 9.0e-05]"
        for key, value in (("radar.waveform.tau_e_s", taus), ("track_class.aircraft.inherit", '"aircraft"'),
                           ("radar.stc.exponent", "-1"), ("radar.stc.exponent", "9"), ("radar.dwell_time_us", "0")):
            with self.subTest(key=key, value=value):
                self.refused(entry_with(key, value), "CFG_RANGE")

    def test_dwell_limits(self):
        """CH10 10.5.2a: X27, track_mgmt.init_dwells above radar.max_dwells_per_look; X29, a dwell shorter than twice
        the pulse of 93.6 us; X30, a shortest dwell above radar.dwell_max_us (2000 us) unless one length is selected."""
        limit = ("radar.max_dwells_per_look", "2")
        outputs_of(entry_set([limit, ("track_mgmt.init_dwells", "2")]))
        self.refused(entry_set([limit, ("track_mgmt.init_dwells", "3")]), "X27")
        self.refused(entry_set([("radar.dwell_time_us", "187")]), "X29")
        self.refused(entry_set([("radar.dwell_time_us", "2001")]), "X30")
        for more in ((), [("radar.dwell_max_us", "2001")], [("models.MDL-RAD-DWELL-v1", '"BLAIR"')]):
            outputs_of(entry_set([("radar.dwell_time_us", "2001" if more else "2000"), *more]))

    def test_fixed_waveform_columns(self):
        """CH10 10.1.7, CH06 6.3: radar.waveform.dr_m and radar.waveform.n_sub are fixed columns like tau_e_s; an
        element other than the registry value is CFG_RANGE although the tool computes with waveform 8's tau_e only."""
        for key, value in (("radar.waveform.dr_m", "[22.5, 22.5, 22.5, 22.5, 22.5, 22.5, 90.0, 89.0]"),
                           ("radar.waveform.n_sub", "[9, 15, 27, 39, 78, 156, 78, 155]")):
            with self.subTest(key=key):
                self.refused(entry_with(key, value), "CFG_RANGE")

    def test_scheduled_search_grid_of_the_dwell_time(self):
        """CH08 8.8.1 on the ladder world with one dwell length (search.frame_us = 999600, search.dwells_per_frame = 300,
        so T_s = 999600 / 300 = 3332 us, radar.beam_switch_us = 0): T_s must exceed C_s = t_d + t_sw. t_d = 4000 us and
        3332 us are CFG_SEARCH_GRID, 3331 us gives a table; t_sw = 2332 us with t_d = 1000 us gives C_s = 3332 us;
        T_f = 999601 us is not a multiple of n_s = 300."""
        one_length = ("models.MDL-RAD-DWELL-v1", '"BLAIR"')
        for key, value in (("radar.dwell_time_us", "4000"), ("radar.dwell_time_us", "3332"),
                           ("radar.beam_switch_us", "2332"), ("search.frame_us", "999601")):
            with self.subTest(key=key, value=value):
                self.refused(entry_set([one_length, (key, value)]), "CFG_SEARCH_GRID")
        files = outputs_of(entry_set([one_length, ("radar.dwell_time_us", "3331")]))
        rows = csv_rows(files["results/EXP-CAL/calibration_t.csv"])
        self.assertEqual([int(r["band"]) for r in rows], list(range(7)))

    def test_reserved_search_grid_of_the_dwell_time(self):
        """CH08 8.3.2 with t_d = 1000 us: B_s and P_s are multiples of t_d and B_s < P_s (CFG_SEARCH_GRID); both keys
        are required with RESERVED (CFG_REQUIRED). B_s = 2000 us, P_s = 10000 us give the ladder table."""
        reserved = [("models.MDL-RAD-LOOKCOMB-v1", '"NCI"'), ("models.MDL-TGT-RCSFLUCT-v1", '"SW3"'),
                    ("models.MDL-RRM-SEARCH-v1", '"RESERVED"')]
        for block, period, rule in ((1500, 10000, "CFG_SEARCH_GRID"), (10000, 10000, "CFG_SEARCH_GRID"),
                                    (2000, 10500, "CFG_SEARCH_GRID"), (None, 10000, "CFG_REQUIRED"),
                                    (2000, None, "CFG_REQUIRED")):
            pairs = reserved + [(k, str(v)) for k, v in (("search.block_us", block), ("search.block_period_us", period))
                                if v is not None]
            with self.subTest(block=block, period=period):
                self.refused(entry_set(pairs), rule)
        out = outputs_of(entry_set(reserved + [("search.block_us", "2000"), ("search.block_period_us", "10000")]))
        table = tomllib.loads(out["presets/std_edf_cal_t.toml"].decode("utf-8"))
        self.assertEqual(table["alg"]["edf"]["aircraft"]["period_us"], [tv[3] for tv in TV_EXP_015])

    def test_combination_rules_of_the_variants_read(self):
        """CH10 10.5.2 CFG_COMBINATION rule 2: SW2 or SW4 with MDL-TGT-RCSCORR-v1:OU-GRID. Rule 17: IPDA-PDA with
        BLAIR-OR and k_max,cfg >= 2 (CH07 7.6.7 item 1): the ladder aircraft (k = 2); on the SCN-BLAIR-T1 world
        (aircraft k = 1, alg.edf.aircraft.k all 1, confirmation IMMEDIATE) the default allows K, so the bound is 5.
        Withhold K or cap the radar at one dwell to recover the blair6 table. MDL-RAD-FA-v1:ON and
        tracker.assoc.opportunistic = OFF keep IPDA-PDA clear of rules 24 and 5."""
        for fluct in ("SW2", "SW4"):
            with self.subTest(fluctuation=fluct):
                self.refused(entry_set([("models.MDL-RAD-LOOKCOMB-v1", '"NCI"'), ("models.MDL-TGT-RCSFLUCT-v1",
                                                                                 '"%s"' % fluct),
                                        ("models.MDL-TGT-RCSCORR-v1", '"OU-GRID"')]), "CFG_COMBINATION")
        ipda = [("models.MDL-RAD-LOOKCOMB-v1", '"BLAIR-OR"'), ("models.MDL-TGT-RCSFLUCT-v1", '"SW3"'),
                ("models.MDL-TRK-ASSOC-v1", '"IPDA-PDA"'), ("models.MDL-RAD-FA-v1", '"ON"'),
                ("tracker.assoc.opportunistic", '"OFF"')]
        self.refused(entry_set(ipda), "CFG_COMBINATION")
        blair = "scenarios/scn_blair_t1.toml"
        self.refused(entry_set(ipda, world=blair),
                     "IPDA-PDA cannot be combined with BLAIR-OR when the maximum dwell count for this check is at least "
                     "two (here 5). Set radar.max_dwells_per_look = 1, or omit K from radar_control.policy_may_change "
                     "and keep all dwell counts at one.")
        no_k = [("radar_control.policy_may_change", '["SHED", "REJECT"]')]
        for extra in ([("alg.edf.aircraft.k", "[1, 1, 1, 1, 1, 1, 2]")],
                      [("models.MDL-TRK-CONFIRM-v1", '"M-OF-N"'), ("track_mgmt.init_dwells", "2")]):
            with self.subTest(extra=extra):
                self.refused(entry_set(ipda + no_k + extra, world=blair), "(here 2)")
        for extra in ([("radar.max_dwells_per_look", "1")], no_k, no_k + [("models.MDL-TRK-CONFIRM-v1", '"M-OF-N"')]):
            with self.subTest(extra=extra):
                out = outputs_of(entry_set(ipda + extra, world=blair))
                table = tomllib.loads(out["presets/std_edf_cal_t.toml"].decode("utf-8"))
                self.assertEqual(table["alg"]["edf"]["aircraft"]["period_us"], [tv[7] for tv in TV_EXP_015])

    def test_world_scenario_is_a_relative_path_inside_the_tree(self):
        """CH15 15.3.4 field world_scenario: a path relative to the repository root, read on the host platform."""
        with Tree(world_text()), tempfile.TemporaryDirectory() as d:
            root = ec.REPO_ROOT
            inside = root / "scenarios" / "w.toml"
            outside = pathlib.Path(d) / "w.toml"
            outside.write_bytes(inside.read_bytes())
            names = [str(inside), inside.as_posix(), "/scenarios/w.toml", "\\scenarios\\w.toml",
                     os.path.relpath(outside, root)]
            if root.drive:
                names.append(root.drive + "scenarios/w.toml")
            for name in names:
                with self.subTest(world=name):
                    self.refused(entry(world=name.replace("\\", "\\\\")), "world_scenario")


class WorldFiles(unittest.TestCase):
    """The same rules for values the world scenario and its presets declare (CH10 EQ-10-001 layers 2 and 3)."""

    @staticmethod
    def outputs(scenario, presets=None):
        with Tree(scenario, presets):
            return outputs_of(entry(world="scenarios/w.toml"))

    def refused(self, scenario, rule, presets=None):
        assert_refused(self, lambda: self.outputs(scenario, presets), rule)

    def test_world_of_registry_values_gives_table_ladder(self):
        """A world of registry values with aircraft k = 2 under NCI + SW3: the ladder column of TV-EXP-015."""
        table = tomllib.loads(self.outputs(world_text())["presets/std_edf_cal_t.toml"].decode("utf-8"))
        self.assertEqual(table["alg"]["edf"]["aircraft"]["period_us"], [tv[3] for tv in TV_EXP_015])

    def test_resolved_dwell_rule(self):
        radar = "\n[radar]\ndwell_time_us = 2500\n"
        by_range = '\n[models]\nMDL-RAD-DWELL-v1 = "BY-RANGE"\n'
        self.refused(world_text(tables=radar), "X30")
        for resolution in ("CONFIG", "FULL"):
            with self.subTest(resolution=resolution):
                meta = 'resolution = "%s"\ngenerator = "1.0.1"\n' % resolution
                scenario = world_text(meta=meta, tables=radar, groups=TARGET)
                files = self.outputs(scenario)
                last = csv_rows(files["results/EXP-CAL/calibration_t.csv"])[-1]
                self.assertAlmostEqual(float(last["far_edge_m"]), (2500 - 93.6) * 1e-6 * 299792458 / 2)
                self.refused(world_text(meta=meta, tables=radar + by_range, groups=TARGET), "X30")
                with Tree(scenario):
                    override = entry_with("models.MDL-RAD-DWELL-v1", '"BY-RANGE"', world="scenarios/w.toml")
                    assert_refused(self, lambda: outputs_of(override), "X30")

    def test_resolved_world_skips_preset_lookup(self):
        presets = 'presets = ["absent"]\n'
        self.refused(world_text(meta=presets), "CFG_PRESET_NOT_FOUND")
        for resolution in ("CONFIG", "FULL"):
            with self.subTest(resolution=resolution):
                meta = presets + 'resolution = "%s"\ngenerator = "1.0.1"\n' % resolution
                self.outputs(world_text(meta=meta, groups=TARGET))

    def test_declared_values_outside_their_schema_element(self):
        """CH10 10.1.7 ranges and pattern, 10.1.6 [models] variants (CFG_MODEL_ID), a value where a table belongs or
        a target_group that is not an array of tables (CFG_TYPE), the schema range of radar.stc.exponent,
        and meta.presets without a repeated name (CH10 10.2.2)."""
        cases = [(world_text(tables="\n[radar.waveform]\nid = 7\n"), "CFG_RANGE"),
                 (world_text(tables="\n[radar_control]\npfa_lin = 0.2\n"), "CFG_RANGE"),
                 (world_text(tables='\n[models]\nMDL-RAD-LINK-v1 = "FOO"\n'), "CFG_MODEL_ID"),
                 (world_text(root="radar = 5\n"), "CFG_TYPE"),
                 (world_text(root="target_group = 3\n", groups=""), "CFG_TYPE"),
                 (world_text(tables="\n[radar.stc]\nexponent = -1\n"), "CFG_RANGE"),
                 (world_text(groups=GROUP + 'track_class = "Heavy"\n'), "CFG_RANGE"),
                 (world_text(meta='presets = ["p", "p"]\n'), "CFG_RANGE")]
        preset = '[meta]\nkind = "PRESET"\nformat_version = "1.0"\n'
        for scenario, rule in cases:
            with self.subTest(scenario=scenario):
                self.refused(scenario, rule, {"p": preset})

    def test_presets_hold_no_targets(self):
        """CH10 10.1.4: only the scenario creates the target and target_group arrays (CFG_SECTION_NOT_ALLOWED)."""
        preset = '[meta]\nkind = "PRESET"\nformat_version = "1.0"\n\n[[target]]\nname = "t1"\n'
        self.refused(world_text(meta='presets = ["p"]\n', groups=""), "CFG_SECTION_NOT_ALLOWED", {"p": preset})

    def test_every_used_class(self):
        """CH10 10.2.5: a used class is declared or standard (SCN_TRACK_CLASS) and inherits from the standard class or
        a declared class without inherit (CFG_RANGE); CH10 10.5.2a X1 holds for every used class, also one that is
        not calibrated."""
        cases = [(world_text(groups=HEAVY_GROUP), "SCN_TRACK_CLASS"),
                 (world_text(tables="\n[radar]\nmax_dwells_per_look = 2\n\n[track_class.heavy]\ndwells = 3\n",
                             groups=HEAVY_GROUP), "X1"),
                 (world_text(tables='\n[track_class.heavy]\ninherit = "medium"\n', groups=HEAVY_GROUP), "CFG_RANGE"),
                 (world_text(tables='\n[track_class.heavy]\ninherit = "medium"\n\n[track_class.medium]\n'
                                    'inherit = "aircraft"\n', groups=HEAVY_GROUP), "CFG_RANGE")]
        for scenario, rule in cases:
            with self.subTest(scenario=scenario):
                self.refused(scenario, rule)


class DesignSnr(unittest.TestCase):
    """EQ-15-039 beyond the usual grids."""

    def test_tiny_first_far_edge(self):
        """Far edges 1e-90 m (R^4 underflows) and 1e-110 m (G_stc too). Below R_stc the design SNR goes as R^-1
        (CH15 EQ-15-038 note, CH06 EQ-06-002), so its dB value is TV-EXP-015 band 0 (40.2410 dB at 20 000 m) plus
        10 log10(20000 / R); the last band is TV-EXP-015 band 6."""
        for r in (1e-90, 1e-110):
            with self.subTest(r=r):
                rows = csv_rows(outputs_of("[edfcal]\nband_edges_m = [0.0, %r]\n\n" % r + entry())
                                ["results/EXP-CAL/calibration_t.csv"])
                self.assertEqual(len(rows), 2)
                self.assertEqual(float(rows[0]["far_edge_m"]), r)
                want_db = TV_EXP_015[0][1] + 10.0 * math.log10(20000.0 / r)
                self.assertLessEqual(abs(float(rows[0]["snr_db"]) - want_db), 1e-4)
                self.assertLessEqual(abs(float(rows[0]["p_look"]) - 1.0), 1e-6)
                self.assertEqual(int(rows[0]["T_us"]), 1000000)
                far, snr_db, p = TV_EXP_015[6][:3]
                self.assertLessEqual(abs(float(rows[1]["far_edge_m"]) - far), 0.05)
                self.assertLessEqual(abs(float(rows[1]["snr_db"]) - snr_db), 1e-4)
                self.assertLessEqual(abs(float(rows[1]["p_look"]) - p), 1e-6)
                self.assertEqual(int(rows[1]["T_us"]), TV_EXP_015[6][3])

    def test_scaled_evaluation_keeps_the_ordinary_bits(self):
        """At the TV-EXP-015 design points every intermediate is normal; the mantissa-and-exponent evaluation then
        gives the same binary64 value as the ordinary evaluation that the committed tables carry."""
        s0 = ec.axis_sum(0.0, 0.0, 0.9 * ec.K_D2R, 55, 1.43)
        rrx = (ec.C_MPS * (1000 / 1e6 - 9.36e-05)) * 0.5
        for r in TV_EDGES[1:] + [rrx]:
            args = (ec.OMEGA0_PUBLISHED, 9.36e-05, 1.0, r, 30000.0, 3, s0 * s0)
            with self.subTest(r=r):
                self.assertEqual(ec.design_snr(*args).hex(), ec.design_snr_scaled(*args).hex())

    def test_link_and_array_ranges(self):
        for key in ("radar.pt_w", "radar.loss_tot_lin", "radar.n_elem"):
            with self.subTest(key=key), self.assertRaisesRegex(ec.CfgError, "CFG_RANGE"):
                outputs_of(entry_with(key, "0" if key == "radar.n_elem" else "0.0"))
        with self.assertRaises(ec.NumError):
            outputs_of(entry_with("radar.pt_w", "1e300"))

    def test_main_reports_refusals_and_writes_nothing(self):
        """Exit codes of the tool: 2 with E-CFG, 1 with E-NUM; an error writes nothing."""
        for text, code, head in ((entry_with("target_group.count", "5"), 2, "E-CFG EDFCAL_FILE "),
                                 (entry_with("radar.pt_w", "1e300"), 1, "E-NUM ")):
            with self.subTest(code=code), Settings(text) as path, tempfile.TemporaryDirectory() as out:
                err = io.StringIO()
                with contextlib.redirect_stderr(err):
                    self.assertEqual(ec.main([str(path), "--out", out]), code)
                self.assertTrue(err.getvalue().startswith(head), err.getvalue())
                self.assertEqual(list(pathlib.Path(out).iterdir()), [])


class Provenance(unittest.TestCase):
    """CH15 15.3.4 record field tool (CH02 2.10.2): the revision a committed record names holds the generator."""

    @published_records
    def test_recorded_revision_holds_the_generator(self):
        git = shutil.which("git")
        if git is None:
            self.skipTest("git is not on PATH; the recorded revisions are not checked")

        def run(*args):
            return subprocess.run([git, "-C", str(ROOT), *args], capture_output=True, encoding="utf-8",
                                  errors="replace")

        top = run("rev-parse", "--show-toplevel")
        if top.returncode != 0 or pathlib.Path(top.stdout.strip()).resolve() != ROOT:
            self.skipTest("%s is not a git checkout; the recorded revisions are not checked" % ROOT)
        for name in TABLES:
            record = json.loads((ROOT / ("results/EXP-CAL/calibration_%s.json" % name)).read_bytes())
            revision = record["tool"]["code_commit"] or record["tool"]["code_tag"]
            with self.subTest(table=name, revision=revision):
                known = run("cat-file", "-e", revision + "^{commit}").returncode == 0
                if not known:
                    self.skipTest("recorded revision %s is absent from this repository's history" % revision)
                self.assertEqual(run("cat-file", "-e", revision + ":tools/exp/edf_calibrate.py").returncode, 0,
                                 "revision %s does not hold tools/exp/edf_calibrate.py" % revision)


class StandardFiles(unittest.TestCase):
    """CH10 10.6.2: which standard scenario selects which table; SCN-LOAD-W2-BASE copies table ladder to both classes."""

    @staticmethod
    def scenario(name):
        return tomllib.loads((ROOT / "scenarios" / (name + ".toml")).read_text(encoding="utf-8"))

    def test_presets_of_the_standard_scenarios(self):
        for name in ("scn_load_base", "scn_load_w2", "scn_overload_demo"):
            with self.subTest(scenario=name):
                self.assertEqual(self.scenario(name)["meta"]["presets"], ["std_edf_cal_ladder"])
        for n in range(1, 7):
            with self.subTest(scenario=n):
                s = self.scenario("scn_blair_t%d" % n)
                self.assertEqual(s["meta"]["presets"], ["blair96_geometry", "blair96_radar", "std_edf_cal_blair6"])
                self.assertNotIn("alg", s)
        for name in ("scn_load_base", "scn_overload_demo"):
            self.assertNotIn("alg", self.scenario(name))
        arc = self.scenario("scn_arc_single")
        self.assertNotIn("presets", arc["meta"])
        self.assertEqual(arc["alg"]["edf"]["aircraft"], {"band_edges_m": [0.0], "period_us": [1000000], "k": [2]})

    def test_both_wlad_classes_carry_table_ladder(self):
        ladder = tomllib.loads((ROOT / "presets/std_edf_cal_ladder.toml").read_text(encoding="utf-8"))
        w2 = self.scenario("scn_load_w2")
        self.assertEqual(list(w2["alg"]["edf"]), ["aircraft_w10"])
        self.assertEqual(w2["alg"]["edf"]["aircraft_w10"], ladder["alg"]["edf"]["aircraft"])
        out = outputs_of(entry(name="w2", world="scenarios/scn_load_w2.toml", classes='["aircraft", "aircraft_w10"]'))
        table = tomllib.loads(out["presets/std_edf_cal_w2.toml"].decode("utf-8"))
        self.assertEqual(list(table["alg"]["edf"]), ["aircraft", "aircraft_w10"])
        self.assertEqual(table["alg"]["edf"]["aircraft"], ladder["alg"]["edf"]["aircraft"])
        self.assertEqual(table["alg"]["edf"]["aircraft_w10"], ladder["alg"]["edf"]["aircraft"])


if __name__ == "__main__":
    unittest.main(verbosity=1)
