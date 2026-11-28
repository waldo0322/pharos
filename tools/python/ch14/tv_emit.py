# SPDX-License-Identifier: MIT
"""tv_emit.py -- CH14 test vectors as tests/vectors/<TV ID>.toml (CH14 14.1.6). Now: TV-VV-001.

Runs the generators that CH14 14.11 names (files unchanged) and formats their output; spot-checks every
printed number and decision of the TV tables, and every table must have the number of rows the emitter writes and
every compared row the number of cells it is compared with (tools/vv/tvlib.py paired). The chapter text read is
docs/14_verification_validation.md.
Run from the tree root:  python -I tools/python/ch14/tv_emit.py

Key names (input -> expected):
  TV-VV-001  op="ULP": x, y -> d_ulp ;  op="TOL": y, y_star, eps_abs, eps_rel -> abs_diff, pass
"""
import os
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "vv"))
import tvlib  # noqa: E402
from tvlib import exact  # noqa: E402

CH = "14_verification_validation.md"
GEN = "tools/python/ch14/"


def em_vv_001(em, doc):
    text, _ = em.run(GEN + "vv_tol.py")
    lines = [ln.split() for ln in text.strip().split("\n")]
    ulp_rows = [ln for ln in lines if len(ln) == 3]
    tol_rows = [ln for ln in lines if len(ln) == 6]
    tv = em.tv("TV-VV-001", "Tolerance primitives EQ-14-001 and EQ-14-002", ["INF-VVSTAT-v1"], "CLOSED-FORM", "D",
               GEN + "vv_tol.py")
    sec = doc.section(r"^\*\*TV-VV-001\*\*", end=r"^\*\*TV-VV-002")
    tables = doc.tables(sec)
    if len(tables) != 2:
        raise tvlib.TvError("TV-VV-001: %d tables, 2 expected" % len(tables))
    if len(tables[0]) - 1 != len(ulp_rows):
        raise tvlib.TvError("TV-VV-001: %d spec ulp rows, %d generator rows" % (len(tables[0]) - 1, len(ulp_rows)))
    for row, (a, b, d) in zip(tables[0][1:], ulp_rows):
        x, y, d = float(a), float(b), int(d)
        tv.case("d_ulp(%s, %s)" % (a, b), {"op": "ULP", "x": x, "y": y}, {"d_ulp": d}, exact())
        em.spot(tvlib.numbers(row[0])[-1], x, "TV-VV-001 x")
        em.spot(row[1], y, "TV-VV-001 y")
        em.spot(row[2], d, "TV-VV-001 d_ulp")
    by_y = {float(r[0]): r for r in tol_rows}
    if len(tables[1]) - 1 != 5:   # the five tolerance rows of CH14 TV-VV-001 (vv_tol.py has one more)
        raise tvlib.TvError("TV-VV-001: %d spec tolerance rows, 5 expected" % (len(tables[1]) - 1))
    for row in tables[1][1:]:
        y = next(v for v in by_y if _rounds_to(row[0], v))
        r = by_y[y]
        ys, ea, er, diff, ok = float(r[1]), float(r[2]), float(r[3]), float(r[4]), r[5] == "True"
        tv.case("pass_TOL(%s, %s)" % (r[0], r[1]), {"op": "TOL", "y": y, "y_star": ys, "eps_abs": ea, "eps_rel": er},
                {"abs_diff": diff, "pass": ok}, exact())
        for p, v in tvlib.paired(row[1:5], [ys, ea, er, diff], "TV-VV-001 tolerance row"):
            em.spot(p, v, "TV-VV-001 tolerance row")
        if {"Pass": True, "Fail": False}[row[5]] != ok:
            raise tvlib.TvError("TV-VV-001: spec verdict %s, generator %s" % (row[5], ok))
        em.spot_count += 1
    em.emit(tv)


def _rounds_to(printed, v):
    try:
        tvlib.spot(printed, v)
        return True
    except tvlib.TvError:
        return False


def main():
    em = tvlib.Emitter("ch14")
    doc = em.doc(CH)
    if em.wants("TV-VV-001"):
        em_vv_001(em, doc)
    em.finish()


if __name__ == "__main__":
    main()
