# SPDX-License-Identifier: MIT
"""tv_emit.py -- CH12 test vectors as tests/vectors/<TV ID>.toml (CH14 14.1.6).
The reference generator tv_log.py supplies the typed inputs, records, manifests and
hashes. TV-LOG-007 builds DONE from the manifest bytes shared with TV-LOG-006 and TV-LOG-008.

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
import sys
import tomllib

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "vv"))
import tvlib  # noqa: E402
from tvlib import U64, exact  # noqa: E402

GEN = "tools/python/ch12/"
LOG = GEN + "tv_log.py"
MODELS_SER = ["INF-SERIAL-v1:STANDARD"]
MODELS_MAN = ["INF-MANIFEST-v1:JSON-2020-12"]
MANIFEST_SCHEMA = "schemas/manifest.schema.json"
CAMPAIGN_SCHEMA = "schemas/campaign_manifest.schema.json"


def load_tv_log(em):
    with contextlib.redirect_stdout(io.StringIO()):
        return tvlib.import_script(em.root, LOG)


# --------------------------------------------------------------------------------------------- TV-LOG-001

def em_log_001(em, folder):
    with open(os.path.join(folder, "tests", "vectors", "TV-LOG-001.toml"), "rb") as f:
        src = tomllib.load(f)
    tv = em.tv("TV-LOG-001", src["meta"]["title"], src["meta"]["models"], src["meta"]["evidence"], src["meta"]["tag"],
               LOG)
    for c in src["case"]:
        bits = c["input"]["binary64_hex"]
        exp = c["expected"]
        tv.case(c["name"], {"x_bits": U64(int(bits, 16))},
                {"csv_json": exp["csv_json"], "toml": exp["toml"], "jcs": exp["jcs"]}, exact())
    em.emit(tv)


# --------------------------------------------------------------------------------------------- TV-LOG-002

def em_log_002(em, L):
    block = r'''{"run": {"master_seed": "20261023", "index": "7"},
 "radar": {"dwell_time_us": "1000", "pfa": 1e-06, "pattern": {"angle_arg": "BE-SEPARABLE"}},
 "logging": {"level": "L1", "detail_runs_per_cell": "2"},
 "target": [{"rcs_mean_m2": 1.0, "cue_range_m": 135000.0, "name": "Aé\"x"}],
 "evaluation": {"lost": {"bw_source": "MODEL"}, "misassoc_count": "3"},
 "z_float_examples": [1e21, 1e20, 1e-7, 0.000001, 100.0, -0.0, 5e-324, 0.1, 123456.789]}
'''
    if json.loads(block) != L.TV002_INPUT:
        raise tvlib.TvError("TV-LOG-002: the JSON input differs from tv_log.py TV002_INPUT")
    k_empty = ["logging.*"]  # K-empty of EQ-12-013 for this input (CH12 12.7.3 table)
    alt = dict(L.TV002_INPUT)  # tv_log.py main(): the input with logging.level = L3
    alt["logging"] = dict(L.TV002_INPUT["logging"], level="L3")
    tv = em.tv("TV-LOG-002", "JCS canonical form, configuration hash and result-key hash", MODELS_MAN, "CLOSED-FORM",
               "D", LOG)
    results = {}
    for name, obj, text in (("sample object", L.TV002_INPUT, block),
                            ("logging.level = L3", alt, block.replace('"level": "L1"', '"level": "L3"'))):
        j = L.jcs(obj)
        exp = {"jcs": j, "jcs_bytes": len(j.encode("utf-8")), "sha256_full": L.sha(j),
               "hash_result_keys": L.sha(L.jcs(L.prune(obj, set(k_empty))))}
        tv.case(name, {"json": text, "prune": k_empty}, exp, exact())
        results[name] = exp
    base, l3 = results["sample object"], results["logging.level = L3"]
    if l3["sha256_full"] == base["sha256_full"] or l3["hash_result_keys"] != base["hash_result_keys"]:
        raise tvlib.TvError("TV-LOG-002 hash mismatch for the generator's L3 input")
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


def em_log_003(em, L):
    enc, st, H = L.tv003()
    tv = em.tv("TV-LOG-003", "Sample hash records, stream digests and result hash", ["INF-HASH-v2:SHA256-RECORDS"],
               "CLOSED-FORM", "D", LOG)
    for i, ((s, n, _, v), (_, _, _, b)) in enumerate(zip(L.RECORDS, enc, strict=True), 1):
        tv.case("record %02d %s/%s" % (i, s, n), record_input(L, s, n, v), {"encoded": b.hex()}, exact())
    exp = {}
    for s in L.ORDER:
        exp["%s_records" % s] = st[s][0]
        exp["%s_bytes" % s] = st[s][1]
        exp["%s_digest" % s] = st[s][2]
    exp["result_hash"] = H
    exp["result_hash16"] = H[:16]
    tv.case("streams and result hash", {"op": "streams", "streams": [s for s, _, _, _ in enc],
                                        "encoded": [b.hex() for _, _, _, b in enc]}, exp, exact())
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


def em_log_004(em, L, H):
    texts, typed = captured_csv(L, H)
    tv = em.tv("TV-LOG-004", "Sample CSV rows of the same sample", MODELS_SER, "CLOSED-FORM", "D", LOG)
    for f in L.CSV_FILES:
        cols, rows = typed[f]
        text = texts[f]
        tv.case(f, {"file": f, "columns": cols, "rows": [[cell_value(c) for c in r] for r in rows]},
                {"content": text, "sha256": L.sha(text)}, exact())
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


def em_log_006(em, L, H, st, texts):
    M = L.manifest(texts, st, H)
    mtext = L.pretty(M) + "\n"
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
    env_edits = [edit("set", "/env/cpu_model", "another CPU"), edit("set", "/env/wall_s", 99.75)]
    d_env = L.digest(apply_edits(M, env_edits))
    tv.case("env.cpu_model and env.wall_s changed", {"op": "digest", "manifest": data, "edits": env_edits},
            {"manifest_digest": d_env}, exact())
    idx_edits = [edit("set", "/run/run_index", 8)]
    d_idx = L.digest(apply_edits(M, idx_edits))
    tv.case("run.run_index = 8", {"op": "digest", "manifest": data, "edits": idx_edits},
            {"manifest_digest": d_idx}, exact())
    schema_rows = [
        ("run with an extra member hostname", [edit("set", "/run/hostname", "pc")]),
        ("scenario.load without q10", [edit("erase", "/scenario/load/q10")]),
        ("without plugin_api", [edit("erase", "/plugin_api")]),
        ("models[0] without deviations_run", [edit("erase", "/models/0/deviations_run")]),
        ("models[0] without class", [edit("erase", "/models/0/class")]),
    ]
    for name, edits in schema_rows:
        tv.case(name, {"op": "validate", "manifest": data, "schema": MANIFEST_SCHEMA, "edits": edits},
                {"schema_valid": False}, exact())
    # The two decision_kinds samples: they pass the decision_kinds schema, and fail with one name = QRAM_ADMIT.
    pointer = "/$defs/plugin/properties/decision_kinds"
    for name, sample in (("decision kinds MEASURED", L.DK_MEASURED),
                         ("decision kinds PUBLISHED and DESIGN", L.DK_PUBLISHED)):
        block = L.pretty(sample) + "\n"
        qram = [edit("set", "/0/name", "QRAM_ADMIT")]
        for suffix, edits, ok in (("", [], True), (", one name QRAM_ADMIT", qram, False)):
            tv.case(name + suffix, {"op": "fragment", "json": block, "schema": MANIFEST_SCHEMA, "pointer": pointer,
                                    "edits": edits}, {"schema_valid": ok}, exact())
    em.emit(tv)
    return M


# --------------------------------------------------------------------------------------------- TV-LOG-007, 008

def em_log_007(em, L, H, st, texts):
    tv = em.tv("TV-LOG-007", "Run folder names and the DONE file", ["INF-CAMPAIGN-v1:STANDARD"], "CLOSED-FORM", "D",
               LOG)
    for kind, ident, a, b in L.TV007:
        name = L.folder(kind, ident, a, b)   # tv_log.py folder (CH12 12.1.1)
        if kind == "campaign":
            tv.case("campaign %s cell %d run %d" % (ident, a, b),
                    {"op": "campaign", "campaign_id": ident, "cell": a, "run": b}, {"folder": name}, exact())
        else:
            tv.case("scenario %s M %d run %d" % (ident, a, b),
                    {"op": "single", "scenario_id": ident, "master_seed": a, "run": b}, {"folder": name}, exact())
    # The case: the DONE file of the TV-LOG-006 manifest file, the generator's bytes (the [[data]] file of TV-LOG-006).
    mtext = L.pretty(L.manifest(texts, st, H)) + "\n"
    data = tv.data_bytes("tv-log-006_manifest.json", mtext.encode("utf-8"), "JSON")
    done = "status=OK\nresult_hash=%s\nmanifest_sha256=%s\n" % (H, L.sha(mtext))   # tv_log.py main(), DONE line
    tv.case("DONE", {"op": "done", "status": "OK", "result_hash": H, "manifest": data},
            {"content": done, "bytes": len(done.encode("utf-8")), "sha256": L.sha(done)}, exact())
    em.emit(tv)


def em_log_008(em, L, H, st, texts):
    M = L.manifest(texts, st, H)
    mtext = L.pretty(M) + "\n"
    md, tex, mdw = L.card_md(M), L.card_tex(M), L.card_md(M, True)   # tv_log.py main(), TV-LOG-008 lines
    mo = json.loads(mtext)
    mo["scenario"]["truth_envelope"]["outside"] = ["RANGE", "ELEV"]
    mdo = L.card_md(mo)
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


def em_log_009(em, L):
    rho0, _, Hc, bfiles, runs = L.tv009()
    C = L.campaign_manifest(Hc, bfiles, runs)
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


def em_log_011(em, L):
    text, _ = L.tv011()
    tv = em.tv("TV-LOG-011", "Per-class descriptive rows with MAINTAINED and failed targets (CH12 12.10.4)",
               ["INF-CAMPAIGN-v1:STANDARD"], "CLOSED-FORM", "D", LOG)
    # tv011 writes DESC rows only and no DECISION row: the cell is a LOOK cell (CH12 Algorithm 12.5).
    tv.case("one cell, two OK runs, classes aircraft and aircraft_w2",
            {"arm": L.TV011_ARM, "cell_kind": "LOOK", "sample_set": "MAINTAINED", "runs_per_cell": 2,
             "intervals": False, "metrics": [list(x) for x in L.TV011_METRICS], "targets": [list(r) for r in L.TV011]},
            {"batch_cells_csv": text, "sha256": L.sha(text)}, exact())
    em.emit(tv)


def em_log_010(em, L):
    rho0, nbytes, Hc, bfiles, runs = L.tv009()
    C = L.campaign_manifest(Hc, bfiles, runs)
    ctext = L.pretty(C) + "\n"
    tv = em.tv("TV-LOG-010", "Sample campaign manifest of the TV-LOG-009 campaign", ["INF-CAMPAIGN-v1:STANDARD"],
               "CLOSED-FORM", "D", LOG)
    data = tv.data_bytes("tv-log-010_campaign_manifest.json", ctext.encode("utf-8"), "JSON")
    exp = {"bytes": len(ctext.encode("utf-8")), "sha256": L.sha(ctext), "rewritten_sha256": L.sha(ctext),
           "manifest_digest": C["manifest_digest"], "schema_valid": True}
    tv.case("campaign manifest file", {"op": "file", "manifest": data, "schema": CAMPAIGN_SCHEMA}, exp, exact())
    env_edits = [edit("set", "/env/threads", 8), edit("set", "/env/wall_s", 12.5)]
    d_env = L.digest(apply_edits(C, env_edits))
    tv.case("env.threads and env.wall_s changed", {"op": "digest", "manifest": data, "edits": env_edits},
            {"manifest_digest": d_env}, exact())
    # Rows 5 and 6: stage2 filled with one complete cell element passes; the same element without criterion fails.
    element = {"cell": 0, "criterion": "POOLED", "decision1": "UNDECIDED", "lower": 0.05, "upper": 0.2,
               "n_stopped": 0, "add_runs": 20}
    for name, el, ok in (("stage2 with one complete cell element", element, True),
                         ("stage2 cell element without criterion",
                          {k: v for k, v in element.items() if k != "criterion"}, False)):
        tv.case(name, {"op": "validate", "manifest": data, "schema": CAMPAIGN_SCHEMA,
                       "edits": [edit("set", "/stage2", {"rule": "EXTEND-UNDECIDED", "cells": [el]})]},
                {"schema_valid": ok}, exact())
    em.emit(tv)


def main():
    em = tvlib.Emitter("ch12")
    if em.wants("TV-LOG-001"):
        _, folder = em.run(LOG, ["{out}"])
        em_log_001(em, folder)
    L = load_tv_log(em)
    if em.wants("TV-LOG-002"):
        em_log_002(em, L)
    _, st, H = L.tv003()
    if em.wants("TV-LOG-003"):
        em_log_003(em, L)
    texts = em_log_004(em, L, H) if em.wants("TV-LOG-004") else L.csv_files(H)
    if em.wants("TV-LOG-006"):
        em_log_006(em, L, H, st, texts)
    if em.wants("TV-LOG-007"):
        em_log_007(em, L, H, st, texts)
    if em.wants("TV-LOG-008"):
        em_log_008(em, L, H, st, texts)
    if em.wants("TV-LOG-009"):
        em_log_009(em, L)
    if em.wants("TV-LOG-010"):
        em_log_010(em, L)
    if em.wants("TV-LOG-011"):
        em_log_011(em, L)
    em.finish()


if __name__ == "__main__":
    main()
