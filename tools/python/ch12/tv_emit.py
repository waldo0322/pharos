# SPDX-License-Identifier: MIT
"""tv_emit.py -- CH12 test vectors as tests/vectors/<TV ID>.toml (CH14 14.1.6).
Now: TV-LOG-001, 002, 003, 004, 006, 007, 008, 009, 010, 011.

tv_log.py is the generator of every CH12 vector. TV-LOG-001 is taken over from the TV file
tv_log.py writes into <out>/tests/vectors. For the others this emitter imports tv_log.py and takes the generator's
own inputs (TV002_INPUT, RECORDS and LAYOUT, the typed CSV rows that csv_files passes to csv_text, the manifest
objects, TV007) and its results (jcs, sha, prune, tv003, csv_files, manifest, digest, campaign_manifest, folder,
card_md, card_tex, tv009, tv011); it computes no expected value itself (the DONE text of TV-LOG-007 is the
expression of tv_log.py main(), the TV-LOG-009 result hashes that of tv009). Inputs are typed values, so a binding
can rebuild the bytes with the product code. Every printed
number, hash and byte string of the CH12 tables is compared with the emitted value, and every table must have the
number of rows the emitter writes. The chapter text read is docs/12_logs_manifest.md. TV-LOG-007 builds its DONE
file from the TV-LOG-006 manifest file (the generator's bytes, a [[data]] file shared with TV-LOG-006 and 008); the
DONE example of CH12 12.12.3 must be the DONE line of tv_log.py with the manifest SHA-256 it prints, which must be the
file SHA-256 of the TV-LOG-006 table. When that SHA-256 is not the one of the manifest file, a warning names both.
Not emitted: the TV-LOG-010 batch_files hashes (CH12 prints them; the binding checks the manifest writer only) and
the TV-LOG-009 campaign-stream byte count (compared with the text only: no product function returns it).
CH12 prints no class row of TV-LOG-011; its rows are those of tv011, checked against the statements of the text.

Run from the tree root:  python -I tools/python/ch12/tv_emit.py [--only TV-LOG-002,...]

Key names (input -> expected):
  TV-LOG-001  x_bits -> csv_json, toml, jcs
  TV-LOG-002  json, prune -> jcs, jcs_bytes, sha256_full, hash_result_keys
  TV-LOG-003  op="record": stream, record, <the CH12 12.8.3 fields of that record, LAYOUT names> -> encoded
              op="streams": streams, encoded -> <s>_records, <s>_bytes, <s>_digest (s in truth, timeline, meas,
              track, eval), result_hash, result_hash16
  TV-LOG-004  file, columns, rows (cells: integer, real, boolean, token string, {} = absent) -> content, sha256
  TV-LOG-006  op="file": manifest, schema, prune_result, prune_cell -> bytes, sha256, rewritten_sha256,
              manifest_digest, config_hash, hash_result_keys, hash_cell, schema_valid
              op="digest": manifest, edits -> manifest_digest;  op="validate": manifest, schema, edits -> schema_valid
              op="fragment": json, schema, pointer, edits -> schema_valid
  TV-LOG-007  op="campaign": campaign_id, cell, run -> folder;  op="single": scenario_id, master_seed, run -> folder
              op="done": status, result_hash, manifest (the manifest file; DONE holds its SHA-256) -> content, bytes,
              sha256
  TV-LOG-008  manifest, registry_hash (of the executable), edits, tex -> md, md_sha256, w_registry [, tex, tex_sha256]
  TV-LOG-009  arms (arm of cell c at index c), cell_kind, runs_per_cell, intervals, runs ([cell, run, stage, status,
              exploratory, result_hash] per planned run), summaries (per run its summary.csv rows as the cells e,
              metric, group, form, a, b, y, value, n; {} = absent) -> rho_0_0 (EQ-12-012 record of cell 0, run 0,
              hex), campaign_hash, batch_runs_csv, batch_cells_csv
  TV-LOG-010  op="file": manifest, schema -> bytes, sha256, rewritten_sha256, manifest_digest, schema_valid
              op="digest", op="validate": as TV-LOG-006
  TV-LOG-011  arm, cell_kind, sample_set (evaluation.acc.sample_set), runs_per_cell, intervals, metrics
              ([e, metric, form]), targets ([run, target_id, class_id, weight, state, n_acc, sse_pos_m2] of the OK
              runs of cell 0) -> batch_cells_csv, sha256
  edits: array of {op = "set" | "erase" | "append", path = JSON Pointer, json = JSON text of the value}
"""
import contextlib
import io
import json
import os
import re
import sys
import tomllib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "vv"))
import tvlib  # noqa: E402
from tvlib import U64, exact  # noqa: E402

CH = "12_logs_manifest.md"
GEN = "tools/python/ch12/"
LOG = GEN + "tv_log.py"
MODELS_SER = ["INF-SERIAL-v1:STANDARD"]
MODELS_MAN = ["INF-MANIFEST-v1:JSON-2020-12"]
MANIFEST_SCHEMA = "schemas/manifest.schema.json"
CAMPAIGN_SCHEMA = "schemas/campaign_manifest.schema.json"


def load_tv_log(em):
    with contextlib.redirect_stdout(io.StringIO()):
        return tvlib.import_script(em.root, LOG)


def code_blocks(lines, lang):
    """The fenced blocks of one language in a list of spec lines, as text with the final LF of each line."""
    out, cur = [], None
    for ln in lines:
        if cur is None and ln.strip() == "```" + lang:
            cur = []
        elif cur is not None and ln.strip() == "```":
            out.append("\n".join(cur) + "\n")
            cur = None
        elif cur is not None:
            cur.append(ln)
    return out


def ticked(cell):
    s = cell.strip()
    if not (s.startswith("`") and s.endswith("`")):
        raise tvlib.TvError("cell %r is not one code span" % cell)
    return s[1:-1]


def same(em, printed, value, where):
    if printed != value:
        if isinstance(printed, str) and isinstance(value, str) and "\n" in printed + value:
            a, b = printed.split("\n"), value.split("\n")
            i = next((k for k, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
            raise tvlib.TvError("%s: from text line %d the spec prints %r, the generator gives %r"
                                % (where, i + 1, a[i:i + 2], b[i:i + 2]))
        raise tvlib.TvError("%s: spec prints %r, generator gives %r" % (where, printed, value))
    em.spot_count += 1


def verdict(cell, where):
    """Schema verdict of a CH12 table cell: Pass, or Fail / Fails, possibly followed by a reason."""
    if cell.startswith("Pass"):
        return True
    if cell.startswith("Fail"):
        return False
    raise tvlib.TvError("%s: %r is no schema verdict" % (where, cell))


def rows_n(rows, n, where):
    """A table must have the number of rows the emitter writes."""
    if len(rows) != n:
        raise tvlib.TvError("%s: the table has %d rows, the emitter writes %d" % (where, len(rows), n))
    return rows


# --------------------------------------------------------------------------------------------- TV-LOG-001

def em_log_001(em, doc, folder):
    with open(os.path.join(folder, "tests", "vectors", "TV-LOG-001.toml"), "rb") as f:
        src = tomllib.load(f)
    tv = em.tv("TV-LOG-001", src["meta"]["title"], src["meta"]["models"], src["meta"]["evidence"], src["meta"]["tag"],
               LOG)
    rows = rows_n(doc.tables(doc.section(r"^TV-LOG-001 \[D\]", end=r"^```|^- |^### "))[0][1:], len(src["case"]),
                  "TV-LOG-001")
    for row, c in zip(rows, src["case"]):
        bits = c["input"]["binary64_hex"]
        exp = c["expected"]
        tv.case(c["name"], {"x_bits": U64(int(bits, 16))},
                {"csv_json": exp["csv_json"], "toml": exp["toml"], "jcs": exp["jcs"]}, exact())
        printed = [row[0], row[2], row[3], row[4]]
        if [p.strip("`") for p in printed] != [bits, exp["csv_json"], exp["toml"], exp["jcs"]]:
            raise tvlib.TvError("TV-LOG-001 %s: spec %s, generator %s" % (c["name"], printed, exp))
        em.spot_count += 4
    em.emit(tv)


# --------------------------------------------------------------------------------------------- TV-LOG-002

def em_log_002(em, doc, L):
    sec = doc.section(r"^TV-LOG-002 \[D\]", end=r"^### ")
    block = code_blocks(sec, "json")[0]
    if json.loads(block) != L.TV002_INPUT:
        raise tvlib.TvError("TV-LOG-002: the spec input block differs from tv_log.py TV002_INPUT")
    k_empty = ["logging.*"]  # K-empty of EQ-12-013 for this input (CH12 12.7.3 table)
    alt = dict(L.TV002_INPUT)  # tv_log.py main(): the input with logging.level = L3
    alt["logging"] = dict(L.TV002_INPUT["logging"], level="L3")
    tv = em.tv("TV-LOG-002", "JCS canonical form, configuration hash and result-key hash", MODELS_MAN, "CLOSED-FORM",
               "D", LOG)
    rows = rows_n(doc.tables(sec)[0][1:], 4, "TV-LOG-002")
    results = {}
    for name, obj, text in (("sample object", L.TV002_INPUT, block),
                            ("logging.level = L3", alt, block.replace('"level": "L1"', '"level": "L3"'))):
        j = L.jcs(obj)
        exp = {"jcs": j, "jcs_bytes": len(j.encode("utf-8")), "sha256_full": L.sha(j),
               "hash_result_keys": L.sha(L.jcs(L.prune(obj, set(k_empty))))}
        tv.case(name, {"json": text, "prune": k_empty}, exp, exact())
        results[name] = exp
    base, l3 = results["sample object"], results["logging.level = L3"]
    same(em, ticked(rows[0][1]), base["jcs"], "TV-LOG-002 JCS")
    m = re.fullmatch(r"JCS output, (\d+) UTF-8 bytes", rows[0][0])
    if not m:
        raise tvlib.TvError("TV-LOG-002: first row %r" % rows[0][0])
    em.spot(m.group(1), base["jcs_bytes"], "TV-LOG-002 bytes")
    same(em, ticked(rows[1][1]), base["sha256_full"], "TV-LOG-002 full hash")
    same(em, ticked(rows[2][1]), base["hash_result_keys"], "TV-LOG-002 h_res")
    # Row 4: the full hash changes and h_res does not.
    if rows[3][1] != "Full hash changes; $h^{res}_{cfg}$ stays the same":
        raise tvlib.TvError("TV-LOG-002 row 4: %r" % rows[3][1])
    if l3["sha256_full"] == base["sha256_full"] or l3["hash_result_keys"] != base["hash_result_keys"]:
        raise tvlib.TvError("TV-LOG-002 row 4 does not hold for the generator's L3 input")
    em.spot_count += 1
    em.emit(tv)


# --------------------------------------------------------------------------------------------- TV-LOG-003

def record_input(L, stream, name, values):
    """case.input of one record: the LAYOUT fields of tv_log.py with TOML types (uint64 fields as U64 texts)."""
    out = {"op": "record", "stream": stream, "record": name}
    for field, typ in L.LAYOUT[(stream, name)][1]:
        x = values[field]
        if typ == "u64":
            out[field] = U64(x)
        elif typ == "f64":
            out[field] = float(x)
        elif typ.startswith("f64["):
            out[field] = [float(y) for y in x]
        elif typ.startswith("i64["):
            out[field] = [int(y) for y in x]
        elif typ == "pairs":
            out[field] = [[float(v), int(c)] for v, c in x]
        elif typ == "str":
            out[field] = str(x)
        else:
            out[field] = int(x)
    return out


def em_log_003(em, doc, L):
    enc, st, H = L.tv003()
    tv = em.tv("TV-LOG-003", "Sample hash records, stream digests and result hash", ["INF-HASH-v2:SHA256-RECORDS"],
               "CLOSED-FORM", "D", LOG)
    tables = doc.tables(doc.section(r"^### 12\.8\.5 TV-LOG-003"))
    if len(tables) != 3:
        raise tvlib.TvError("TV-LOG-003: %d tables, 3 expected" % len(tables))
    rows = rows_n(tables[0][1:], len(L.RECORDS), "TV-LOG-003 records")
    for i, ((s, n, _, v), (_, _, _, b), row) in enumerate(zip(L.RECORDS, enc, rows), 1):
        tv.case("record %02d %s/%s" % (i, s, n), record_input(L, s, n, v), {"encoded": b.hex()}, exact())
        same(em, ticked(row[0]) + "/" + ticked(row[1]), s + "/" + n, "TV-LOG-003 row %d" % i)
        em.spot(row[3], len(b), "TV-LOG-003 row %d length" % i)
        same(em, ticked(row[4]), b.hex(), "TV-LOG-003 row %d bytes" % i)
    exp = {}
    for s in L.ORDER:
        exp["%s_records" % s] = st[s][0]
        exp["%s_bytes" % s] = st[s][1]
        exp["%s_digest" % s] = st[s][2]
    exp["result_hash"] = H
    exp["result_hash16"] = H[:16]
    tv.case("streams and result hash", {"op": "streams", "streams": [s for s, _, _, _ in enc],
                                        "encoded": [b.hex() for _, _, _, b in enc]}, exp, exact())
    for row in rows_n(tables[1][1:], len(L.ORDER), "TV-LOG-003 streams"):
        s = ticked(row[0])
        em.spot(row[1], st[s][0], "TV-LOG-003 %s records" % s)
        em.spot(row[2], st[s][1], "TV-LOG-003 %s bytes" % s)
        same(em, ticked(row[3]), st[s][2], "TV-LOG-003 %s digest" % s)
    res = rows_n(tables[2][1:], 2, "TV-LOG-003 result hash")
    same(em, ticked(res[0][1]), H, "TV-LOG-003 H")
    same(em, ticked(res[1][1]), H[:16], "TV-LOG-003 H16")
    em.emit(tv)
    return H, st


# --------------------------------------------------------------------------------------------- TV-LOG-004

def cell_value(v):
    if v is None:
        return {}   # absent value: empty CSV cell (CH12 12.2.1)
    if isinstance(v, (bool, int, float, str)):
        return v
    raise tvlib.TvError("CSV cell of type %s" % type(v).__name__)


def captured_csv(L, H):
    """csv_files(H) of tv_log.py with the (columns, rows) it hands to csv_text, file by file."""
    seen = []
    original = L.csv_text

    def capture(cols, rows):
        seen.append((list(cols), [list(r) for r in rows]))
        return original(cols, rows)

    L.csv_text = capture
    try:
        texts = L.csv_files(H)
    finally:
        L.csv_text = original
    if len(seen) != len(L.CSV_FILES):
        raise tvlib.TvError("TV-LOG-004: csv_files wrote %d files, CSV_FILES has %d" % (len(seen), len(L.CSV_FILES)))
    return texts, dict(zip(L.CSV_FILES, seen))


def em_log_004(em, doc, L, H):
    texts, typed = captured_csv(L, H)
    tv = em.tv("TV-LOG-004", "Sample CSV rows of the same sample", MODELS_SER, "CLOSED-FORM", "D", LOG)
    sec = doc.section(r"^### 12\.12\.2 TV-LOG-004", end=r"^### ")
    blocks = code_blocks(sec, "text")
    hashes = {ticked(r[0]): ticked(r[1]) for r in rows_n(doc.tables(sec)[-1][1:], len(L.CSV_FILES), "TV-LOG-004")}
    if len(blocks) != len(L.CSV_FILES):
        raise tvlib.TvError("TV-LOG-004: %d spec blocks, %d files" % (len(blocks), len(L.CSV_FILES)))
    for f, block in zip(L.CSV_FILES, blocks):
        cols, rows = typed[f]
        text = texts[f]
        tv.case(f, {"file": f, "columns": cols, "rows": [[cell_value(c) for c in r] for r in rows]},
                {"content": text, "sha256": L.sha(text)}, exact())
        same(em, block, text, "TV-LOG-004 %s block" % f)
        same(em, hashes[f], L.sha(text), "TV-LOG-004 %s SHA-256" % f)
    em.emit(tv)
    return texts


# --------------------------------------------------------------------------------------------- manifests

def edit(op, path, value=None):
    e = {"op": op, "path": path}
    if value is not None:
        e["json"] = json.dumps(value, ensure_ascii=False, separators=(",", ":"))
    return e


def apply_edits(obj, edits):
    """The edits on a copy of a JSON object (JSON Pointer paths without escapes), as the binding applies them."""
    obj = json.loads(json.dumps(obj))
    for e in edits:
        parts = e["path"].split("/")[1:]
        parent = obj
        for p in parts[:-1]:
            parent = parent[int(p)] if isinstance(parent, list) else parent[p]
        last = parts[-1]
        if e["op"] == "set":
            parent[last] = json.loads(e["json"])
        elif e["op"] == "erase":
            del parent[last]
        else:
            parent[last].append(json.loads(e["json"]))
    return obj


def em_log_006(em, doc, L, H, st, texts):
    M = L.manifest(texts, st, H)
    mtext = L.pretty(M) + "\n"
    sec = doc.section(r"^### 12\.7\.7 TV-LOG-006", end=r"^---\s*$")
    blocks = code_blocks(sec, "json")
    same(em, blocks[0], mtext, "TV-LOG-006 manifest block")
    tv = em.tv("TV-LOG-006", "Sample run manifest, summary hash and schema check", MODELS_MAN, "CLOSED-FORM", "D", LOG)
    data = tv.data_bytes("tv-log-006_manifest.json", mtext.encode("utf-8"), "JSON")
    # X of CH10 10.1.9 present in this input: run.master_seed, run.index and logging.* (CH12 12.7.7)
    x_cell = ["run.master_seed", "run.index", "logging.*"]
    cell = {k: v for k, v in L.TV002_INPUT.items() if k not in ("run", "logging")}  # tv_log.py manifest()
    exp = {"bytes": len(mtext.encode("utf-8")), "sha256": L.sha(mtext), "rewritten_sha256": L.sha(mtext),
           "manifest_digest": M["manifest_digest"], "config_hash": M["config"]["hash"],
           "hash_result_keys": M["config"]["hash_result_keys"], "hash_cell": M["config"]["hash_cell"],
           "schema_valid": True}
    if L.sha(L.jcs(cell)) != exp["hash_cell"]:
        raise tvlib.TvError("TV-LOG-006: hash_cell is not the JCS hash of the input without run and logging")
    tv.case("manifest file", {"op": "file", "manifest": data, "schema": MANIFEST_SCHEMA,
                              "prune_result": ["logging.*"], "prune_cell": x_cell}, exp, exact())
    rows = rows_n(doc.tables(sec)[0][1:], 11, "TV-LOG-006")
    em.spot(tvlib.numbers(rows[0][1])[0], exp["bytes"], "TV-LOG-006 size")
    same(em, ticked(rows[1][1]), exp["sha256"], "TV-LOG-006 file SHA-256")
    same(em, ticked(rows[2][1]), exp["manifest_digest"], "TV-LOG-006 manifest_digest")
    same(em, ticked(rows[3][1]), exp["hash_cell"], "TV-LOG-006 hash_cell")
    # The variant rows of the 12.7.7 table, in table order. The digest rows use the generator's digest(); the
    # schema rows take the verdict printed in the table (independent check: jsonschema in check_tv_log.py).
    env_edits = [edit("set", "/env/cpu_model", "another CPU"), edit("set", "/env/wall_s", 99.75)]
    d_env = L.digest(apply_edits(M, env_edits))
    if (d_env == M["manifest_digest"]) != (rows[4][1] == "Unchanged"):
        raise tvlib.TvError("TV-LOG-006 row 5 does not hold")
    tv.case("env.cpu_model and env.wall_s changed", {"op": "digest", "manifest": data, "edits": env_edits},
            {"manifest_digest": d_env}, exact())
    idx_edits = [edit("set", "/run/run_index", 8)]
    d_idx = L.digest(apply_edits(M, idx_edits))
    if (d_idx != M["manifest_digest"]) != (rows[5][1] == "Changed"):
        raise tvlib.TvError("TV-LOG-006 row 6 does not hold")
    tv.case("run.run_index = 8", {"op": "digest", "manifest": data, "edits": idx_edits},
            {"manifest_digest": d_idx}, exact())
    em.spot_count += 2
    schema_rows = [
        ("run with an extra member hostname", [edit("set", "/run/hostname", "pc")], rows[6]),
        ("scenario.load without q10", [edit("erase", "/scenario/load/q10")], rows[7]),
        ("without plugin_api", [edit("erase", "/plugin_api")], rows[8]),
        ("models[0] without deviations_run", [edit("erase", "/models/0/deviations_run")], rows[9]),
        ("models[0] without class", [edit("erase", "/models/0/class")], rows[10]),
    ]
    for name, edits, row in schema_rows:
        tv.case(name, {"op": "validate", "manifest": data, "schema": MANIFEST_SCHEMA, "edits": edits},
                {"schema_valid": verdict(row[1], name)}, exact())
        em.spot_count += 1
    # The two decision_kinds samples: they pass the decision_kinds schema, and fail with one name = QRAM_ADMIT.
    pointer = "/$defs/plugin/properties/decision_kinds"
    for name, sample, block in (("decision kinds MEASURED", L.DK_MEASURED, blocks[1]),
                                ("decision kinds PUBLISHED and DESIGN", L.DK_PUBLISHED, blocks[2])):
        same(em, block, L.pretty(sample) + "\n", "TV-LOG-006 %s block" % name)
        qram = [edit("set", "/0/name", "QRAM_ADMIT")]
        for suffix, edits, ok in (("", [], True), (", one name QRAM_ADMIT", qram, False)):
            tv.case(name + suffix, {"op": "fragment", "json": block, "schema": MANIFEST_SCHEMA, "pointer": pointer,
                                    "edits": edits}, {"schema_valid": ok}, exact())
    em.emit(tv)
    return M


# --------------------------------------------------------------------------------------------- TV-LOG-007, 008

def em_log_007(em, doc, L, H, st, texts):
    sec = doc.section(r"^### 12\.12\.3 TV-LOG-007", end=r"^#{2,6} ")
    rows = rows_n(doc.tables(sec)[0][1:], len(L.TV007), "TV-LOG-007")
    tv = em.tv("TV-LOG-007", "Run folder names and the DONE file", ["INF-CAMPAIGN-v1:STANDARD"], "CLOSED-FORM", "D",
               LOG)
    for (kind, ident, a, b), row in zip(L.TV007, rows):
        name = L.folder(kind, ident, a, b)   # tv_log.py folder (CH12 12.1.1)
        if kind == "campaign":
            printed = "Campaign `%s`, cell %d, run %d" % (ident, a, b)
            tv.case("campaign %s cell %d run %d" % (ident, a, b),
                    {"op": "campaign", "campaign_id": ident, "cell": a, "run": b}, {"folder": name}, exact())
        else:
            printed = "Scenario `%s`, $M$ = %d, run %d" % (ident, a, b)
            tv.case("scenario %s M %d run %d" % (ident, a, b),
                    {"op": "single", "scenario_id": ident, "master_seed": a, "run": b}, {"folder": name}, exact())
        same(em, row[0], printed, "TV-LOG-007 input")
        same(em, ticked(row[1]), name, "TV-LOG-007 folder")
    text = "\n".join(sec)
    m = re.search(r"^`DONE` built from TV-LOG-003's result hash and TV-LOG-006's manifest: (\d+) bytes, SHA-256 "
                  r"`([0-9a-f]{64})`", text, re.M)
    block = code_blocks(sec, "text")[0]
    lines = block.split("\n")
    printed_sha = re.fullmatch(r"manifest_sha256=([0-9a-f]{64})", lines[2]).group(1)
    # The DONE example of the text: its manifest SHA-256 is the file SHA-256 of the TV-LOG-006 table (CH12 12.7.7, row
    # "File SHA-256, manifest_sha256 in DONE"), and its bytes are the DONE line of tv_log.py main() with that hash.
    t006 = doc.tables(doc.section(r"^### 12\.7\.7 TV-LOG-006", end=r"^---\s*$"))[0][1:]
    same(em, ticked(t006[1][1]), printed_sha, "TV-LOG-007 manifest SHA-256 of TV-LOG-006")
    printed_done = "status=OK\nresult_hash=%s\nmanifest_sha256=%s\n" % (H, printed_sha)
    same(em, block, printed_done, "TV-LOG-007 DONE block")
    em.spot(m.group(1), len(printed_done.encode("utf-8")), "TV-LOG-007 DONE bytes")
    same(em, m.group(2), L.sha(printed_done), "TV-LOG-007 DONE SHA-256")
    # The case: the DONE file of the TV-LOG-006 manifest file, the generator's bytes (the [[data]] file of TV-LOG-006).
    mtext = L.pretty(L.manifest(texts, st, H)) + "\n"
    data = tv.data_bytes("tv-log-006_manifest.json", mtext.encode("utf-8"), "JSON")
    done = "status=OK\nresult_hash=%s\nmanifest_sha256=%s\n" % (H, L.sha(mtext))   # tv_log.py main(), DONE line
    if L.sha(mtext) != printed_sha:
        print("warning: TV-LOG-007: CH12 12.12.3 prints the DONE file of manifest SHA-256 %s, the TV-LOG-006 manifest "
              "file has %s (TV-LOG-006 compares the manifest with the text)" % (printed_sha, L.sha(mtext)),
              file=sys.stderr)
    tv.case("DONE", {"op": "done", "status": "OK", "result_hash": H, "manifest": data},
            {"content": done, "bytes": len(done.encode("utf-8")), "sha256": L.sha(done)}, exact())
    em.emit(tv)


def em_log_008(em, doc, L, H, st, texts):
    M = L.manifest(texts, st, H)
    mtext = L.pretty(M) + "\n"
    sec = doc.section(r"^### 12\.9\.3 TV-LOG-008", end=r"^## ")
    rows = rows_n(doc.tables(sec)[0][1:], 4, "TV-LOG-008")
    blocks = code_blocks(sec, "text")
    md, tex, mdw = L.card_md(M), L.card_tex(M), L.card_md(M, True)   # tv_log.py main(), TV-LOG-008 lines
    mo = json.loads(mtext)
    mo["scenario"]["truth_envelope"]["outside"] = ["RANGE", "ELEV"]
    mdo = L.card_md(mo)
    same(em, blocks[0], md, "TV-LOG-008 model_card.md block")
    same(em, blocks[1], tex, "TV-LOG-008 model_card.tex block")
    same(em, ticked(rows[0][1]), L.sha(md), "TV-LOG-008 md SHA-256")
    same(em, ticked(rows[1][1]), L.sha(tex), "TV-LOG-008 tex SHA-256")
    same(em, ticked(rows[2][1]), L.sha(mdw), "TV-LOG-008 W-REGISTRY SHA-256")
    m = re.fullmatch(r"`([0-9a-f]{64})`; changed line: `(.*)`", rows[3][1])
    same(em, m.group(1), L.sha(mdo), "TV-LOG-008 outside SHA-256")
    if "\n" + m.group(2) + "\n" not in mdo:
        raise tvlib.TvError("TV-LOG-008: the changed line %r is not in the generator card" % m.group(2))
    em.spot_count += 1
    tv = em.tv("TV-LOG-008", "Model card Markdown and LaTeX of the sample manifest", ["INF-MODELCARD-v1:STANDARD"],
               "CLOSED-FORM", "D", LOG)
    data = tv.data_bytes("tv-log-006_manifest.json", mtext.encode("utf-8"), "JSON")
    # The registry hash of the executable: the manifest's (no W-REGISTRY line), or another one (CH12 12.9.2).
    same_reg, other_reg = M["registry"]["hash"], L.example_hash("another registry")
    outside = [edit("set", "/scenario/truth_envelope/outside", ["RANGE", "ELEV"])]
    for name, reg, edits, card, with_tex in (("TV-LOG-006 manifest", same_reg, [], md, True),
                                             ("W-REGISTRY line", other_reg, [], mdw, False),
                                             ("outside RANGE, ELEV", same_reg, outside, mdo, False)):
        exp = {"md": card, "md_sha256": L.sha(card), "w_registry": reg != same_reg}
        if with_tex:
            exp.update({"tex": tex, "tex_sha256": L.sha(tex)})
        tv.case(name, {"manifest": data, "registry_hash": reg, "edits": edits, "tex": with_tex}, exp, exact())
    em.emit(tv)


def em_log_009(em, doc, L):
    rho0, nbytes, Hc, bfiles, runs = L.tv009()
    C = L.campaign_manifest(Hc, bfiles, runs)
    sec = doc.section(r"^TV-LOG-009 \[D\]", end=r"^TV-LOG-011 ")
    text = "\n".join(sec)
    for token in ("two cells × three runs, with only (cell 1, run 1) set to `ABORT_NUMERIC`",
                  "Each result hash is SHA-256 of `run <c> <r>`", "This vector disables interval calculation",
                  "6/150 for cell 0, 9/100 for cell 1"):
        if token not in text:
            raise tvlib.TvError("TV-LOG-009: the text no longer reads %r" % token)
    m = re.search(r"each `OK` run has (\d+) evaluated targets; failures are \(([^)]*)\) in cell 0 and \(([^)]*)\) in "
                  r"cell 1", text)
    printed = {}
    for c, cells in ((0, m.group(2)), (1, m.group(3))):
        for r, x in enumerate(v.strip() for v in cells.split(",")):
            if x != "stopped":
                printed[(c, r)] = int(x)
    if printed != L.CAMP_FAILS or L.CAMP_STATUS != {(1, 1): "ABORT_NUMERIC"} or \
            any(x[11] != float(m.group(1)) for x in runs if x[3] == "OK"):
        raise tvlib.TvError("TV-LOG-009: the failures of tv_log.py differ from the text")
    em.spot_count += 6
    rows = rows_n(doc.tables(sec)[0][1:], 3, "TV-LOG-009")
    m = re.fullmatch(r"`([0-9a-f]+)`; (\d+) bytes: 4 \+ 4 \+ 1 \+ 2 \+ 32", rows[0][1])
    same(em, m.group(1), rho0.hex(), "TV-LOG-009 record of (cell 0, run 0)")
    em.spot(m.group(2), len(rho0), "TV-LOG-009 record bytes")
    em.spot(rows[1][1], nbytes, "TV-LOG-009 campaign-stream bytes")
    same(em, ticked(rows[2][1]), Hc, "TV-LOG-009 H_camp")
    same(em, code_blocks(sec, "text")[0],
         "batch_runs.csv\n%s\nbatch_cells.csv\n%s" % (bfiles["batch_runs.csv"], bfiles["batch_cells.csv"]),
         "TV-LOG-009 CSV blocks")
    planned, summaries = [], []
    for x in runs:   # tv_log.py tv009 rows: cell, run, stage, status, exploratory, result_hash16, summary row cells
        h = L.sha(("run %d %d" % (x[0], x[1])).encode("ascii"))   # tv_log.py tv009: the result hash of run (c, r)
        if h[:16] != x[5]:
            raise tvlib.TvError("TV-LOG-009: result_hash16 of run %d %d" % (x[0], x[1]))
        planned.append([x[0], x[1], x[2], x[3], x[4], h])
        summaries.append([[cell_value(v) for v in x[6:]]])
    tv = em.tv("TV-LOG-009", "Campaign hash records and aggregation rows (EQ-12-012, Algorithm 12.5)",
               ["INF-CAMPAIGN-v1:STANDARD"], "CLOSED-FORM", "D", LOG)
    tv.case("two cells, three runs, (1, 1) ABORT_NUMERIC",
            {"arms": [L.ARMS[c] for c in sorted(L.ARMS)], "cell_kind": C["campaign"]["cell_kind"],
             "runs_per_cell": C["campaign"]["runs_per_cell"], "intervals": False, "runs": planned,
             "summaries": summaries},
            {"rho_0_0": rho0.hex(), "campaign_hash": Hc, "batch_runs_csv": bfiles["batch_runs.csv"],
             "batch_cells_csv": bfiles["batch_cells.csv"]}, exact())
    em.emit(tv)


def em_log_011(em, doc, L):
    text, _ = L.tv011()
    line = doc.lines[doc.find(r"^TV-LOG-011 \[D\]")]
    for token in ("two `OK` runs in one cell", "supplies six `targets.csv` rows with classes `aircraft` (weight 1.0) "
                  "and `aircraft_w2` (weight 2.0)", "It computes `FAIL_FRAC`, `W_SUCCESS_SUM` and `RMSE_POS_M` for "
                  "`ALL` and for each class", "With `MAINTAINED`, the failed `aircraft_w2` target contributes to "
                  "`FAIL_FRAC`", "Only the censored target of that class contributes to `RMSE_POS_M`"):
        if token not in line:
            raise tvlib.TvError("TV-LOG-011: the text no longer reads %r" % token)
    doc.find(r"^- In TV-LOG-011, `MAINTAINED` includes only censored targets in accuracy rows\. Failed targets still "
             r"contribute to the failure fraction\.$")
    w2 = sorted(r[4] for r in L.TV011 if r[2] == "aircraft_w2")
    if (len(L.TV011) != 6 or {r[0] for r in L.TV011} != {0, 1} or w2 != ["CENSORED", "FAILED"] or
            {(r[2], r[3]) for r in L.TV011} != {("aircraft", 1.0), ("aircraft_w2", 2.0)} or
            [t for _, t, _ in L.TV011_METRICS] != ["FAIL_FRAC", "W_SUCCESS_SUM", "RMSE_POS_M"]):
        raise tvlib.TvError("TV-LOG-011: the target rows or metrics of tv_log.py differ from the text")
    em.spot_count += 7
    tv = em.tv("TV-LOG-011", "Per-class descriptive rows with MAINTAINED and failed targets (CH12 12.10.4)",
               ["INF-CAMPAIGN-v1:STANDARD"], "CLOSED-FORM", "D", LOG)
    # tv011 writes DESC rows only and no DECISION row: the cell is a LOOK cell (CH12 Algorithm 12.5).
    tv.case("one cell, two OK runs, classes aircraft and aircraft_w2",
            {"arm": L.TV011_ARM, "cell_kind": "LOOK", "sample_set": "MAINTAINED", "runs_per_cell": 2,
             "intervals": False, "metrics": [list(x) for x in L.TV011_METRICS], "targets": [list(r) for r in L.TV011]},
            {"batch_cells_csv": text, "sha256": L.sha(text)}, exact())
    em.emit(tv)


def em_log_010(em, doc, L):
    rho0, nbytes, Hc, bfiles, runs = L.tv009()
    C = L.campaign_manifest(Hc, bfiles, runs)
    ctext = L.pretty(C) + "\n"
    sec = doc.section(r"^#### TV-LOG-010 ", end=r"^#{2,4} ")
    same(em, code_blocks(sec, "json")[0], ctext, "TV-LOG-010 manifest block")
    tv = em.tv("TV-LOG-010", "Sample campaign manifest of the TV-LOG-009 campaign", ["INF-CAMPAIGN-v1:STANDARD"],
               "CLOSED-FORM", "D", LOG)
    data = tv.data_bytes("tv-log-010_campaign_manifest.json", ctext.encode("utf-8"), "JSON")
    exp = {"bytes": len(ctext.encode("utf-8")), "sha256": L.sha(ctext), "rewritten_sha256": L.sha(ctext),
           "manifest_digest": C["manifest_digest"], "schema_valid": True}
    tv.case("campaign manifest file", {"op": "file", "manifest": data, "schema": CAMPAIGN_SCHEMA}, exp, exact())
    rows = rows_n(doc.tables(sec)[0][1:], 6, "TV-LOG-010")
    em.spot(tvlib.numbers(rows[0][1])[0], exp["bytes"], "TV-LOG-010 size")
    same(em, ticked(rows[1][1]), exp["sha256"], "TV-LOG-010 SHA-256")
    same(em, ticked(rows[2][1]), exp["manifest_digest"], "TV-LOG-010 manifest_digest")
    env_edits = [edit("set", "/env/threads", 8), edit("set", "/env/wall_s", 12.5)]
    d_env = L.digest(apply_edits(C, env_edits))
    if (d_env == C["manifest_digest"]) != (rows[3][1] == "Unchanged"):
        raise tvlib.TvError("TV-LOG-010 row 4 does not hold")
    tv.case("env.threads and env.wall_s changed", {"op": "digest", "manifest": data, "edits": env_edits},
            {"manifest_digest": d_env}, exact())
    # Rows 5 and 6: stage2 filled with one complete cell element passes; the same element without criterion fails.
    element = {"cell": 0, "criterion": "POOLED", "decision1": "UNDECIDED", "lower": 0.05, "upper": 0.2,
               "n_stopped": 0, "add_runs": 20}
    for name, el, ok in (("stage2 with one complete cell element", element, verdict(rows[4][1], "TV-LOG-010")),
                         ("stage2 cell element without criterion",
                          {k: v for k, v in element.items() if k != "criterion"}, verdict(rows[5][1], "TV-LOG-010"))):
        tv.case(name, {"op": "validate", "manifest": data, "schema": CAMPAIGN_SCHEMA,
                       "edits": [edit("set", "/stage2", {"rule": "EXTEND-UNDECIDED", "cells": [el]})]},
                {"schema_valid": ok}, exact())
    em.spot_count += 2
    em.emit(tv)


def main():
    em = tvlib.Emitter("ch12")
    doc = em.doc(CH)
    if em.wants("TV-LOG-001"):
        _, folder = em.run(LOG, ["{out}"])
        em_log_001(em, doc, folder)
    L = load_tv_log(em)
    if em.wants("TV-LOG-002"):
        em_log_002(em, doc, L)
    _, st, H = L.tv003()
    if em.wants("TV-LOG-003"):
        em_log_003(em, doc, L)
    texts = em_log_004(em, doc, L, H) if em.wants("TV-LOG-004") else L.csv_files(H)
    if em.wants("TV-LOG-006"):
        em_log_006(em, doc, L, H, st, texts)
    if em.wants("TV-LOG-007"):
        em_log_007(em, doc, L, H, st, texts)
    if em.wants("TV-LOG-008"):
        em_log_008(em, doc, L, H, st, texts)
    if em.wants("TV-LOG-009"):
        em_log_009(em, doc, L)
    if em.wants("TV-LOG-010"):
        em_log_010(em, doc, L)
    if em.wants("TV-LOG-011"):
        em_log_011(em, doc, L)
    em.finish()


if __name__ == "__main__":
    main()
