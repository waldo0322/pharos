# SPDX-License-Identifier: MIT
"""test_tvlib.py -- checks of tools/vv/tvlib.py and of the field counts the chapter emitters require.

An emitter compares every printed row, cell or record of the spec field by field with the values it writes; a field
missing from the spec text must stop it instead of shortening the comparison (tvlib.paired, the row width check of
SpecDoc.tables). Each emitter check below copies one docs chapter into a temporary folder, removes one printed
field and runs the emitter function on the copy with the file writing replaced by a list. The emitter must stop with
the TvError of exactly that comparison.

Run from the tree root with the Python of CH14 14.1.6 (the generators the emitters run are cached under out/tools):
  python -I -B tools/vv/test_tvlib.py
"""
import contextlib
import io
import os
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tvlib  # noqa: E402

ROOT = tvlib.tree_root()


def chapter_copy(folder, name, old, new):
    """docs/<name> written to folder with the one occurrence of `old` replaced by `new`."""
    with open(os.path.join(tvlib.spec_dir(ROOT), name), encoding="utf-8") as f:
        text = f.read()
    if text.count(old) != 1:
        raise AssertionError("%s: %r is not once in the chapter" % (name, old))
    with open(os.path.join(folder, name), "w", encoding="utf-8", newline="\n") as f:
        f.write(text.replace(old, new))


def emitter(chapter, spec):
    """An emitter context on the spec folder `spec` that collects its TV files instead of writing them."""
    em = tvlib.Emitter(chapter, ["--spec", spec])
    em.emit = em.written.append
    return em


def chapter_emitter(chapter):
    with contextlib.redirect_stdout(io.StringIO()):
        return tvlib.import_script(ROOT, "tools/python/%s/tv_emit.py" % chapter)


class Paired(unittest.TestCase):
    def test_equal_lengths_give_the_pairs(self):
        self.assertEqual(tvlib.paired(["1", "2"], [1, 2], "x"), [("1", 1), ("2", 2)])

    def test_a_missing_or_extra_printed_item_stops(self):
        with self.assertRaisesRegex(tvlib.TvError, "x: the spec prints 1 items, the emitter compares 2"):
            tvlib.paired(["1"], [1, 2], "x")
        with self.assertRaisesRegex(tvlib.TvError, "x: the spec prints 3 items, the emitter compares 2"):
            tvlib.paired(["1", "2", "3"], [1, 2], "x")


class TableWidth(unittest.TestCase):
    def test_rows_of_the_header_width(self):
        self.assertEqual(tvlib.SpecDoc.tables(["| a | b |", "|---|---|", "| 1 | 2 |"]), [[["a", "b"], ["1", "2"]]])

    def test_a_row_with_a_missing_cell_stops(self):
        with self.assertRaisesRegex(tvlib.TvError, "has 1 cells, its header 2"):
            tvlib.SpecDoc.tables(["| a | b |", "|---|---|", "| 1 |"])


class EmitterFieldCounts(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.spec = self.tmp.name

    def tearDown(self):
        self.tmp.cleanup()

    def test_exe_006_truth_record_without_its_last_velocity_component(self):
        ch03 = chapter_emitter("ch03")
        record = "- `truth` record 1: (0, 0, (1000.0, −2000.5, 3000.25), (−150.0, 0.0, −0.0))."
        chapter_copy(self.spec, ch03.CH, record, record.replace(", −0.0))", "))"))
        with self.assertRaisesRegex(tvlib.TvError, r"TV-EXE-006 record: the spec prints 7 items, the emitter "
                                                   r"compares 8"):
            ch03.em_006(emitter("ch03", self.spec), tvlib.SpecDoc(os.path.join(self.spec, ch03.CH)))

    def test_exe_006_unchanged_chapter_passes(self):
        ch03 = chapter_emitter("ch03")
        chapter_copy(self.spec, ch03.CH, "- `truth` record 1: ", "- `truth` record 1: ")
        em = emitter("ch03", self.spec)
        ch03.em_006(em, tvlib.SpecDoc(os.path.join(self.spec, ch03.CH)))
        self.assertEqual([tv.id for tv in em.written], ["TV-EXE-006"])

    def test_exe_008_row_without_its_last_cell(self):
        ch03 = chapter_emitter("ch03")
        row = "| $10^{-4}$ | 9.210340371976182 | 11.756371222495419 | 13.928170618006957 | 15.913814000631158 | " \
              "17.782006970976052 |"
        chapter_copy(self.spec, ch03.CH, row, row[:row.index(" 17.78")])
        with self.assertRaisesRegex(tvlib.TvError, "has 5 cells, its header 6"):
            ch03.em_008_013(emitter("ch03", self.spec), tvlib.SpecDoc(os.path.join(self.spec, ch03.CH)))

    def test_exe_008_table_without_its_k5_column(self):
        """The header and every row lose the k = 5 column together, so each row keeps the header width; CH03 3.10.4
        documents the columns k = 1 - 5."""
        ch03 = chapter_emitter("ch03")
        with open(os.path.join(tvlib.spec_dir(ROOT), ch03.CH), encoding="utf-8") as f:
            lines = f.read().split("\n")
        head = lines.index("| $P_{fa}$ | $k$=1 | 2 | 3 | 4 | 5 |")
        table = lines[head:head + 7]
        if not all(ln.startswith("|") for ln in table) or lines[head + 7].startswith("|"):
            raise AssertionError("the TV-EXE-008 table is not 7 lines: %r" % table)

        def drop_last_cell(ln):
            return ln[:ln.rstrip().rstrip("|").rstrip().rfind("|") + 1]

        chapter_copy(self.spec, ch03.CH, "\n".join(table), "\n".join(drop_last_cell(ln) for ln in table))
        with self.assertRaisesRegex(tvlib.TvError, r"TV-EXE-008: the table columns are k = \[1, 2, 3, 4\], not the "
                                                   r"configured k = 1 - 5"):
            ch03.em_008_013(emitter("ch03", self.spec), tvlib.SpecDoc(os.path.join(self.spec, ch03.CH)))

    def test_exe_012_nis_without_its_decimal(self):
        ch03 = chapter_emitter("ch03")
        chapter_copy(self.spec, ch03.CH, "| NIS | `0x1.939a943736b96p+0` | 1.5765774378585085 |",
                     "| NIS | `0x1.939a943736b96p+0` | |")
        with self.assertRaisesRegex(tvlib.TvError, "TV-EXE-012 NIS: the spec prints 1 items, the emitter compares 2"):
            ch03.em_008_013(emitter("ch03", self.spec), tvlib.SpecDoc(os.path.join(self.spec, ch03.CH)))

    def test_scn_011_one_t_off_missing(self):
        ch10 = chapter_emitter("ch10")
        chapter_copy(self.spec, ch10.CH, "| $t_{off,1}$, $t_{off,2}$ (µs) | 98 919 250, 145 127 588 |",
                     "| $t_{off,1}$, $t_{off,2}$ (µs) | 98 919 250 |")
        em = emitter("ch10", self.spec)
        doc = tvlib.SpecDoc(os.path.join(self.spec, ch10.CH))
        with self.assertRaisesRegex(tvlib.TvError, "TV-SCN-011 t_off: the spec prints 1 items, the emitter compares 2"):
            ch10.em_scn_011(em, doc, ch10.load(em, ch10.ARC), ch10.base_file(em, doc))

    def test_scn_018_grouped_axis_row_with_an_extra_value(self):
        """CH10 10.7.12: each row of the grouped rho_s axis holds one value per key of the axis."""
        ch10 = chapter_emitter("ch10")
        chapter_copy(self.spec, ch10.CH, '["NONE", 300], ["SCHEDULED", 300]', '["NONE", 300, 99], ["SCHEDULED", 300]')
        with self.assertRaisesRegex(tvlib.TvError, r"TV-SCN-018 rho_s keys .* and row \['NONE', 300, 99\]: the spec "
                                                   r"prints 2 items, the emitter compares 3"):
            ch10.em_scn_018(emitter("ch10", self.spec), tvlib.SpecDoc(os.path.join(self.spec, ch10.CH)))

    def test_scn_018_unchanged_chapter_gives_61_cases(self):
        """10 n values times 3 rho_s rows for SCN-LOAD-n and SCN-LOAD-W2-n, and SCN-OVERLOAD-DEMO (CH10 TV-SCN-018)."""
        ch10 = chapter_emitter("ch10")
        chapter_copy(self.spec, ch10.CH, '["NONE", 300], ["SCHEDULED", 300]', '["NONE", 300], ["SCHEDULED", 300]')
        em = emitter("ch10", self.spec)
        ch10.em_scn_018(em, tvlib.SpecDoc(os.path.join(self.spec, ch10.CH)))
        self.assertEqual([len(tv.cases) for tv in em.written], [2 * 10 * 3 + 1])


if __name__ == "__main__":
    unittest.main()
