# SPDX-License-Identifier: MIT
"""CH14 tolerance test vectors.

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

GEN = "tools/python/ch14/"


def em_vv_001(em):
    text, _ = em.run(GEN + "vv_tol.py")
    lines = [ln.split() for ln in text.strip().split("\n")]
    ulp_rows = [ln for ln in lines if len(ln) == 3]
    tol_rows = [ln for ln in lines if len(ln) == 6]
    tv = em.tv("TV-VV-001", "Tolerance primitives EQ-14-001 and EQ-14-002", ["INF-VVSTAT-v1"], "CLOSED-FORM", "D",
               GEN + "vv_tol.py")
    for a, b, d in ulp_rows:
        x, y, d = float(a), float(b), int(d)
        tv.case("d_ulp(%s, %s)" % (a, b), {"op": "ULP", "x": x, "y": y}, {"d_ulp": d}, exact())
    by_y = {float(r[0]): r for r in tol_rows}
    for y in (0.95449856, 17.3128, 1.0002e-07, 1.0011e-07, 0.9544985):
        r = by_y[y]
        ys, ea, er, diff, ok = float(r[1]), float(r[2]), float(r[3]), float(r[4]), r[5] == "True"
        tv.case("pass_TOL(%s, %s)" % (r[0], r[1]), {"op": "TOL", "y": y, "y_star": ys, "eps_abs": ea, "eps_rel": er},
                {"abs_diff": diff, "pass": ok}, exact())
    em.emit(tv)


def main():
    em = tvlib.Emitter("ch14")
    if em.wants("TV-VV-001"):
        em_vv_001(em)
    em.finish()


if __name__ == "__main__":
    main()
