# SPDX-License-Identifier: MIT
"""tv_emit.py -- CH02 test vectors as tests/vectors/<TV ID>.toml (CH14 14.1.6). Now: TV-ARC-001, 002, 003, 005.

The generators the chapter names (tv_arc_cfg.py, tv_arc_registry.py, tv_arc_misc.py and, for the later rows,
tv_arc_set2.py; files unchanged) are imported with their printed output discarded, and their own functions give
the cases: cfg_hash, J_num, jcs and sha256_hex of tv_arc_cfg.py / arc_common.py, reg_hash, the rows lists and
exit_code / ok of tv_arc_set2.py. TV-ARC-001 takes its input A from the TOML block of docs and builds A2 - D from
it as the table describes them. Every printed number, hash, JCS text and decision of the CH02 tables is compared with
the emitted value, and every table must have the number of rows the emitter writes. The chapter text read is
docs/02_system_architecture.md.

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
import re
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "vv"))
import tvlib  # noqa: E402
from tvlib import exact  # noqa: E402

CH = "02_system_architecture.md"
GEN = "tools/python/ch02/"
CFG, REG, MISC, SET2 = (GEN + n for n in ("tv_arc_cfg.py", "tv_arc_registry.py", "tv_arc_misc.py", "tv_arc_set2.py"))
LABEL = "\ud56d\uacf5\uae30"   # the three characters of TV-ARC-001 meta.title (U+D56D, U+ACF5, U+AE30)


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


def ticked(cell):
    s = cell.strip()
    if not (s.startswith("`") and s.endswith("`")):
        raise tvlib.TvError("cell %r is not one code span" % cell)
    return s[1:-1]


def same(em, printed, value, where):
    if printed != value:
        raise tvlib.TvError("%s: spec prints %r, generator gives %r" % (where, printed, value))
    em.spot_count += 1


def rows_of(doc, sec, n, where):
    """Rows of the first table of `sec`; the table must have exactly n rows."""
    ts = doc.tables(sec)
    if not ts:
        raise tvlib.TvError("%s: no table" % where)
    rows = ts[0][1:]
    if len(rows) != n:
        raise tvlib.TvError("%s: the table has %d rows, the emitter writes %d" % (where, len(rows), n))
    return rows


def code_block(lines, lang):
    out, cur = [], None
    for ln in lines:
        if cur is None and ln.strip() == "```" + lang:
            cur = []
        elif cur is not None and ln.strip() == "```":
            return "\n".join(cur) + "\n"
        elif cur is not None:
            cur.append(ln)
    raise tvlib.TvError("no ```%s block" % lang)


def replaced(text, old, new, where):
    if text.count(old) != 1:
        raise tvlib.TvError("%s: %r is not once in input A" % (where, old))
    return text.replace(old, new)


# Input A2 of the TV-ARC-001 table: the values of A with reordered sections and keys, comments, CRLF line ends,
# dwells = 0x3, 8.0e4, 0.000001, 9_007_199_254_740_993 and the eight-digit \U escapes of meta.title.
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


def em_arc_001(em, doc, cfg):
    sec = doc.section(r"^\*\*TV-ARC-001\*\*", end=r"^#{1,6} ")   # the input block and the table follow the head
    text_a = code_block(sec, "toml")
    rows = rows_of(doc, sec, 5, "TV-ARC-001")
    if [r[0] for r in rows] != ["A", "A2", "B", "C", "D"]:
        raise tvlib.TvError("TV-ARC-001: cases %s, expected A, A2, B, C, D" % [r[0] for r in rows])
    for token in ("CRLF", "`dwells = 0x3`", "`8.0e4`", "`0.000001`", "`9_007_199_254_740_993`",
                  "`\\U0000D56D\\U0000ACF5\\U0000AE30`"):
        if token not in rows[1][1]:
            raise tvlib.TvError("TV-ARC-001 A2: the row no longer names %s" % token)
    if cfg.tomllib.loads(A2) != cfg.tomllib.loads(text_a):
        raise tvlib.TvError("TV-ARC-001 A2: the respelled input does not hold the values of A")
    text_b = replaced(text_a, "master_seed = 9007199254740993", "master_seed = 9007199254740992", "TV-ARC-001 B")
    text_c = replaced(text_a, "dwells = 3\n", "dwells = 3.0\n", "TV-ARC-001 C")
    if "`master_seed = 9007199254740992`" not in rows[2][1] or "`dwells = 3.0`" not in rows[3][1]:
        raise tvlib.TvError("TV-ARC-001 B, C: the rows no longer describe these edits of A")
    em.spot_count += 2
    tv = em.tv("TV-ARC-001", "Configuration hash h_cfg (EQ-02-002)", ["INF-CONFIG-v1"], "CLOSED-FORM", "D", CFG)
    res = {}
    for name, text in (("A", text_a), ("A2", A2), ("B", text_b), ("C", text_c)):
        b, h = cfg.cfg_hash(text)   # tv_arc_cfg.py cfg_hash
        res[name] = (b, h)
        tv.case("case %s" % name, {"op": "hash", "toml": text},
                {"jcs": b.decode("utf-8"), "jcs_bytes": len(b), "h_cfg": h}, exact())
    m = re.match(r"^JCS, (\d+) bytes: `(.*)`; \$h_\{cfg\}\$ = `([0-9a-f]{64})`$", rows[0][2])
    if not m:
        raise tvlib.TvError("TV-ARC-001 A: result cell %r" % rows[0][2])
    em.spot(m.group(1), len(res["A"][0]), "TV-ARC-001 A bytes")
    same(em, m.group(2), res["A"][0].decode("utf-8").replace(LABEL, "\\uD56D\\uACF5\\uAE30"),
         "TV-ARC-001 A JCS")   # the table writes the three characters as \u escapes (2.8.6 note)
    same(em, m.group(3), res["A"][1], "TV-ARC-001 A hash")
    if rows[1][2] != "Same values and $h_{cfg}$ as A" or res["A2"] != res["A"]:
        raise tvlib.TvError("TV-ARC-001 A2: not the values and hash of A")
    em.spot_count += 1
    same(em, ticked(rows[2][2]), res["B"][1], "TV-ARC-001 B")
    same(em, ticked(rows[3][2]), res["C"][1], "TV-ARC-001 C")
    na = cfg.jcs(cfg.J_num(cfg.tomllib.loads(text_a))).encode("utf-8")   # tv_arc_cfg.py J_num
    nb = cfg.jcs(cfg.J_num(cfg.tomllib.loads(text_b))).encode("utf-8")
    tv.case("case D: integers as JSON numbers (rejected mapping)", {"op": "number_mapping", "toml_a": text_a,
                                                                    "toml_b": text_b},
            {"jcs_equal": na == nb, "sha256": cfg.sha256_hex(na)}, exact())
    m = re.match(r"^Identical JCS texts, hash `([0-9a-f]{64})`$", rows[4][2])
    if not m or na != nb:
        raise tvlib.TvError("TV-ARC-001 D: the texts do not collide or the cell is %r" % rows[4][2])
    same(em, m.group(1), cfg.sha256_hex(na), "TV-ARC-001 D hash")
    em.emit(tv)


def em_arc_002(em, doc, reg):
    sec = doc.section(r"^\*\*TV-ARC-002\*\*", end=r"^#{1,6} ")
    rows = rows_of(doc, sec, 4, "TV-ARC-002")
    tv = em.tv("TV-ARC-002", "Registry hash H_reg (EQ-02-001)", ["INF-REGISTRY-v1"], "CLOSED-FORM", "D", REG)
    cases = [("A: the two files", {"registry/rad.toml": reg.rad_v1, "registry/data/tv_table.toml": reg.data_v1}),
             ("B: respelled", {"registry/data/tv_table.toml": reg.data_v1, "registry/rad.toml": reg.rad_v2}),
             ("C: default = 1001", {"registry/rad.toml": reg.rad_v3, "registry/data/tv_table.toml": reg.data_v1}),
             ("D: without the data file", {"registry/rad.toml": reg.rad_v1})]   # tv_arc_registry.py lines 66-69
    out = {}
    for (name, files), row in zip(cases, rows):
        if not row[0].startswith(name[:3]):
            raise tvlib.TvError("TV-ARC-002: row %r is not case %s" % (row[0], name))
        b, h = reg.reg_hash(files)
        out[name] = (b, h)
        tv.case(name, {"paths": list(files), "texts": list(files.values())},
                {"jcs": b.decode("utf-8"), "jcs_bytes": len(b), "h_reg": h}, exact())
        em.spot(row[1], len(b), "TV-ARC-002 %s bytes" % name)
        if row[2] == "Same as A":
            if h != out["A: the two files"][1]:
                raise tvlib.TvError("TV-ARC-002 %s: not the hash of A" % name)
            em.spot_count += 1
        else:
            same(em, ticked(row[2]), h, "TV-ARC-002 %s hash" % name)
    same(em, code_block(sec, "text"), out["A: the two files"][0].decode("utf-8") + "\n", "TV-ARC-002 A JCS text")
    em.emit(tv)


YES_NO = {"Yes": True, "No": False}


def statuses_of(cell):
    """The planned-run statuses of a TV-ARC-003 cell: '(none)', 'OK × 3', 'OK × 4 (previous execution)' or a list."""
    s = re.sub(r"\s*\(previous execution\)$", "", cell.strip())
    if s == "(none)":
        return []
    m = re.fullmatch(r"([A-Z_]+) × (\d+)", s)
    if m:
        return [m.group(1)] * int(m.group(2))
    return [x.strip() for x in s.split(",")]


def em_arc_003(em, doc, misc, s2):
    rows = rows_of(doc, doc.section(r"^\*\*TV-ARC-003\*\*"), len(s2.rows), "TV-ARC-003")
    # tv_arc_misc.py, the generator the chapter names, gives the first rows; tv_arc_set2.py repeats them.
    for i, c in enumerate(misc.cases3):
        if misc.exit_code(*c[1:]) != s2.rows[i][6]:
            raise tvlib.TvError("TV-ARC-003 row %d: tv_arc_misc.py and tv_arc_set2.py disagree" % (i + 1))
    tv = em.tv("TV-ARC-003", "Program exit code (EQ-02-003)", [], "CLOSED-FORM", "D", MISC)
    for i, (r, row) in enumerate(zip(s2.rows, rows), 1):
        mode, internal, cmd_cfg, states, user_int, verify_fail, doc_code = r
        got = s2.exit_code(*r[:6])   # tv_arc_set2.py exit_code
        if got != doc_code:
            raise tvlib.TvError("TV-ARC-003 row %d: generator %d, its table %d" % (i, got, doc_code))
        gui_script_failed = mode.startswith("GUI") and "step timeout" in mode   # tv_arc_set2.py exit_code, line 3
        inp = {"gui_mode": mode.startswith("GUI"), "gui_script_failed": gui_script_failed,
               "internal_error": bool(internal), "cfg_errors": int(cmd_cfg), "statuses": list(states),
               "interrupted": bool(user_int), "verify_failed": bool(verify_fail)}
        tv.case("row %02d %s" % (i, mode), inp, {"exit_code": got}, exact())
        facts = (row[0].split()[0], YES_NO[row[1]], int(row[2]), statuses_of(row[3]), YES_NO[row[4]],
                 YES_NO[row[5]], YES_NO[row[6]])
        if facts != (mode[:3], bool(internal), int(cmd_cfg), list(states), bool(user_int), bool(verify_fail),
                     gui_script_failed):
            raise tvlib.TvError("TV-ARC-003 row %d: spec facts %s differ from the generator row %s" % (i, row, r))
        em.spot(row[7], got, "TV-ARC-003 row %d" % i)
        em.spot_count += 6
    em.emit(tv)


UNITS = {"µs": "us", "—": "-", "dB": "db", "m/s": "mps", "m/s²": "mps2", "J": "j"}   # CH02 table -> tv_arc_set2.py


def em_arc_005(em, doc, s2):
    rows = rows_of(doc, doc.section(r"^\*\*TV-ARC-005\*\*"), len(s2.tv5), "TV-ARC-005")
    tv = em.tv("TV-ARC-005", "Boundary field name rule (EQ-02-008)", [], "CLOSED-FORM", "D", MISC)
    for (n, t, u, _), row in zip(s2.tv5, rows):
        ok = s2.ok(n, t, u)   # tv_arc_set2.py ok (suffix set sfx(u) and _lin of 2.2a.1)
        tv.case(n, {"name": n, "cxx_type": t, "unit": u}, {"ok": ok}, exact())
        same(em, [ticked(row[0]), row[1], UNITS.get(row[2], row[2])], [n, t, u], "TV-ARC-005 input")
        verdict = row[3].split(":")[0]
        if verdict not in ("True", "False") or (verdict == "True") != ok:
            raise tvlib.TvError("TV-ARC-005 %s: spec %s, generator %s" % (n, row[3], ok))
        em.spot_count += 1
    em.emit(tv)


def main():
    em = tvlib.Emitter("ch02")
    doc = em.doc(CH)
    if em.wants("TV-ARC-001"):
        em_arc_001(em, doc, load(em, CFG))
    if em.wants("TV-ARC-002"):
        em_arc_002(em, doc, load(em, REG))
    if em.wants("TV-ARC-003") or em.wants("TV-ARC-005"):
        misc = load(em, MISC)
        s2 = load(em, SET2)
        if em.wants("TV-ARC-003"):
            em_arc_003(em, doc, misc, s2)
        if em.wants("TV-ARC-005"):
            em_arc_005(em, doc, s2)
    em.finish()


if __name__ == "__main__":
    main()
