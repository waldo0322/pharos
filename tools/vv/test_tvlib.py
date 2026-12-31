# SPDX-License-Identifier: MIT
"""Check emitter field counts against the committed vectors without writing them."""
import contextlib
import io
from pathlib import Path
import sys
import tomllib
import unittest
from unittest.mock import patch

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import tvlib  # noqa: E402

ROOT = Path(tvlib.tree_root())


class EmitterFieldCounts(unittest.TestCase):
    def test_case_fields(self):
        samples = {"ch02": ["ARC-001"],
                   "ch03": ["EXE-006", "EXE-008", "EXE-009", "EXE-011", "EXE-012", "EXE-013"],
                   "ch04": ["GEO-010", "GEO-011", "GEO-012", "GEO-013", "GEO-014", "GEO-015", "GEO-021"],
                   "ch10": ["SCN-011", "SCN-018"], "ch12": ["LOG-002"], "ch14": ["VV-001"]}
        for chapter, names in samples.items():
            with self.subTest(chapter=chapter):
                ids = ["TV-" + name for name in names]
                module = tvlib.import_script(ROOT, "tools/python/%s/tv_emit.py" % chapter)
                emitted = []
                with patch.object(sys, "argv", ["tv_emit.py", "--only", ",".join(ids)]), \
                        patch.object(tvlib.Tv, "write", lambda tv: emitted.append(tv)):
                    module.main()
                self.assertCountEqual([tv.id for tv in emitted], ids)
                for tv in emitted:
                    with (ROOT / "tests/vectors" / (tv.id + ".toml")).open("rb") as stream:
                        expected = tomllib.load(stream)["case"]
                    cases = tomllib.loads(tv.render()[0])["case"]
                    self.assertEqual(len(cases), len(expected), tv.id)
                    for case, ref in zip(cases, expected):
                        for key in ("input", "expected"):
                            self.assertEqual(case[key].keys(), ref[key].keys(), (tv.id, ref["name"]))

    def test_only(self):
        em = tvlib.Emitter("ch03", ["--only", "TV-EXE-009"])
        written = []
        with patch.object(tvlib.Tv, "write", lambda tv: written.append(tv.id)):
            for name in ("TV-EXE-008", "TV-EXE-009"):
                em.emit(em.tv(name, "Selection", [], "CLOSED-FORM", "D", "tools/python/ch03/tv_num.py"))
        self.assertEqual(written, ["TV-EXE-009"])

    def test_llround(self):
        with contextlib.redirect_stdout(io.StringIO()):
            time = tvlib.import_script(ROOT, "tools/python/ch03/tv_time.py")
        arc = tvlib.import_script(ROOT, "tools/python/ch10/tv_arc.py")
        mix = tvlib.import_script(ROOT, "tools/python/ch10/tv_mixgen.py")
        odd = 2**52 + 1
        for rounded in (time.llround, arc.llround, mix.round_half_away):
            with self.subTest(script=rounded.__module__):
                for x, expected in ((float(odd), odd), (-float(odd), -odd), (0.49999999999999994, 0),
                                    (-0.49999999999999994, 0), (0.5, 1), (-0.5, -1)):
                    self.assertEqual(rounded(x), expected, x)


if __name__ == "__main__":
    unittest.main()
