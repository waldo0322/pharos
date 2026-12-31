# SPDX-License-Identifier: MIT
"""CH02 test vectors for configuration and registry hashes, exit codes and field names.

Run from the tree root:  python -I tools/python/ch02/tv_emit.py [--only TV-ARC-001,...]

Key names (input -> expected):
  TV-ARC-001  op="hash": toml -> jcs, jcs_bytes, h_cfg
              op="number_mapping": toml_a, toml_b -> jcs_equal, sha256  (the rejected integer -> number mapping)
  TV-ARC-002  paths, texts -> jcs, jcs_bytes, h_reg
  TV-ARC-003  gui_mode, gui_script_failed, internal_error, cfg_errors, statuses, interrupted, verify_failed -> exit_code
  TV-ARC-005  name, cxx_type, unit -> ok
"""
import contextlib
import io
import os
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "vv"))
import tvlib  # noqa: E402
from tvlib import exact  # noqa: E402

GEN = "tools/python/ch02/"
CFG, REG, MISC, SET2 = (GEN + n for n in ("tv_arc_cfg.py", "tv_arc_registry.py", "tv_arc_misc.py", "tv_arc_set2.py"))


def load(em, rel):
    """Import a generator with its stdout discarded and without command-line arguments (tv_arc_set2.py writes a
    file named by argv[1])."""
    argv = sys.argv
    sys.argv = [os.path.join(em.root, rel)]
    sink = io.TextIOWrapper(io.BytesIO(), encoding="utf-8")   # the generators call sys.stdout.reconfigure
    try:
        with contextlib.redirect_stdout(sink):
            return tvlib.import_script(em.root, rel)
    finally:
        sys.argv = argv


def replaced(text, old, new, where):
    if text.count(old) != 1:
        raise tvlib.TvError("%s: %r is not once in input A" % (where, old))
    return text.replace(old, new)


A = r'''[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TV-ARC"
resolution = "CONFIG"
title = "\uD56D\uACF5\uAE30"

[run]
master_seed = 9007199254740993
index = 7
end_us = 60_000_000

[models]
MDL-RAD-LOOKCOMB-v1 = "NCI"

[radar_control]
pfa_lin = 1e-06

[logging]
level = "L1"

[track_class.aircraft]
dwells = 3
weight = 2.0

[alg.edf.aircraft]
band_edges_m = [0.0, 80000.0]
'''
A2 = ("# comment lines do not enter the hash\r\n"
      "[track_class.aircraft]\r\n"
      "weight = 2.0\r\n"
      "dwells = 0x3   # hexadecimal integer\r\n"
      "[alg.edf.aircraft]\r\n"
      "band_edges_m = [ 0.0 , 8.0e4 ]\r\n"
      "[radar_control]\r\n"
      "pfa_lin = 0.000001\r\n"
      "[logging]\r\n"
      "level = \"L1\"\r\n"
      "[models]\r\n"
      "MDL-RAD-LOOKCOMB-v1 = \"NCI\"\r\n"
      "[run]\r\n"
      "end_us = 60000000\r\n"
      "index = 7\r\n"
      "master_seed = 9_007_199_254_740_993\r\n"
      "[meta]\r\n"
      "title = \"\\U0000D56D\\U0000ACF5\\U0000AE30\"\r\n"
      "resolution = \"CONFIG\"\r\n"
      "id = \"SCN-TV-ARC\"\r\n"
      "format_version = \"1.0\"\r\n"
      "kind = \"SCENARIO\"\r\n")


def em_arc_001(em, cfg):
    text_a = A
    if cfg.tomllib.loads(A2) != cfg.tomllib.loads(text_a):
        raise tvlib.TvError("TV-ARC-001 A2: the respelled input does not hold the values of A")
    text_b = replaced(text_a, "master_seed = 9007199254740993", "master_seed = 9007199254740992", "TV-ARC-001 B")
    text_c = replaced(text_a, "dwells = 3\n", "dwells = 3.0\n", "TV-ARC-001 C")
    tv = em.tv("TV-ARC-001", "Configuration hash h_cfg (EQ-02-002)", ["INF-CONFIG-v1"], "CLOSED-FORM", "D", CFG)
    res = {}
    for name, text in (("A", text_a), ("A2", A2), ("B", text_b), ("C", text_c)):
        b, h = cfg.cfg_hash(text)   # tv_arc_cfg.py cfg_hash
        res[name] = (b, h)
        tv.case("case %s" % name, {"op": "hash", "toml": text},
                {"jcs": b.decode("utf-8"), "jcs_bytes": len(b), "h_cfg": h}, exact())
    if res["A2"] != res["A"]:
        raise tvlib.TvError("TV-ARC-001 A2: not the values and hash of A")
    na = cfg.jcs(cfg.J_num(cfg.tomllib.loads(text_a))).encode("utf-8")   # tv_arc_cfg.py J_num
    nb = cfg.jcs(cfg.J_num(cfg.tomllib.loads(text_b))).encode("utf-8")
    tv.case("case D: integers as JSON numbers (rejected mapping)", {"op": "number_mapping", "toml_a": text_a,
                                                                    "toml_b": text_b},
            {"jcs_equal": na == nb, "sha256": cfg.sha256_hex(na)}, exact())
    em.emit(tv)


def em_arc_002(em, reg):
    tv = em.tv("TV-ARC-002", "Registry hash H_reg (EQ-02-001)", ["INF-REGISTRY-v1"], "CLOSED-FORM", "D", REG)
    cases = [("A: the two files", {"registry/rad.toml": reg.rad_v1, "registry/data/tv_table.toml": reg.data_v1}),
             ("B: respelled", {"registry/data/tv_table.toml": reg.data_v1, "registry/rad.toml": reg.rad_v2}),
             ("C: default = 1001", {"registry/rad.toml": reg.rad_v3, "registry/data/tv_table.toml": reg.data_v1}),
             ("D: without the data file", {"registry/rad.toml": reg.rad_v1})]   # tv_arc_registry.py lines 66-69
    for name, files in cases:
        b, h = reg.reg_hash(files)
        tv.case(name, {"paths": list(files), "texts": list(files.values())},
                {"jcs": b.decode("utf-8"), "jcs_bytes": len(b), "h_reg": h}, exact())
    em.emit(tv)


def em_arc_003(em, misc, s2):
    # tv_arc_misc.py, the generator the chapter names, gives the first rows; tv_arc_set2.py repeats them.
    for i, c in enumerate(misc.cases3):
        if misc.exit_code(*c[1:]) != s2.rows[i][6]:
            raise tvlib.TvError("TV-ARC-003 row %d: tv_arc_misc.py and tv_arc_set2.py disagree" % (i + 1))
    tv = em.tv("TV-ARC-003", "Program exit code (EQ-02-003)", [], "CLOSED-FORM", "D", MISC)
    for i, r in enumerate(s2.rows, 1):
        mode, internal, cmd_cfg, states, user_int, verify_fail, doc_code = r
        got = s2.exit_code(*r[:6])   # tv_arc_set2.py exit_code
        if got != doc_code:
            raise tvlib.TvError("TV-ARC-003 row %d: generator %d, its table %d" % (i, got, doc_code))
        gui_script_failed = mode.startswith("GUI") and "step timeout" in mode   # tv_arc_set2.py exit_code, line 3
        inp = {"gui_mode": mode.startswith("GUI"), "gui_script_failed": gui_script_failed,
               "internal_error": bool(internal), "cfg_errors": int(cmd_cfg), "statuses": list(states),
               "interrupted": bool(user_int), "verify_failed": bool(verify_fail)}
        tv.case("row %02d %s" % (i, mode), inp, {"exit_code": got}, exact())
    em.emit(tv)


def em_arc_005(em, s2):
    tv = em.tv("TV-ARC-005", "Boundary field name rule (EQ-02-008)", [], "CLOSED-FORM", "D", MISC)
    for n, t, u, _ in s2.tv5:
        ok = s2.ok(n, t, u)   # tv_arc_set2.py ok (suffix set sfx(u) and _lin of 2.2a.1)
        tv.case(n, {"name": n, "cxx_type": t, "unit": u}, {"ok": ok}, exact())
    em.emit(tv)


def main():
    em = tvlib.Emitter("ch02")
    if em.wants("TV-ARC-001"):
        em_arc_001(em, load(em, CFG))
    if em.wants("TV-ARC-002"):
        em_arc_002(em, load(em, REG))
    if em.wants("TV-ARC-003") or em.wants("TV-ARC-005"):
        misc = load(em, MISC)
        s2 = load(em, SET2)
        if em.wants("TV-ARC-003"):
            em_arc_003(em, misc, s2)
        if em.wants("TV-ARC-005"):
            em_arc_005(em, s2)
    em.finish()


if __name__ == "__main__":
    main()
