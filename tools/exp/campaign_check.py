# SPDX-License-Identifier: MIT
"""Audit a completed, single-count-axis LOOK campaign against its input file (CH10/CH12)."""
import argparse
import csv
import hashlib
import itertools
import json
import re
import subprocess
import sys
import tomllib
from collections import Counter
from dataclasses import dataclass, field
from datetime import datetime, timezone
from decimal import Decimal
from pathlib import Path
from uuid import uuid4


BATCH = tuple(f"batch_{part}.csv" for part in ("capacity", "cells", "pairs", "runs", "timeseries"))
COUNTS = ("OK", "REJECTED", "ABORT_PLUGIN", "ABORT_NUMERIC", "ABORT_RESOURCE", "ABORT_IO", "ABORT_USER")
AXIS = "target_group[ac].count"
EXCLUSION_FIELDS = ("campaign", "kind", "cell", "arm", "targets", "run", "base_cell", "e", "reason")


class AuditError(ValueError):
    pass


def equal(what, actual, expected):
    if actual != expected:
        raise AuditError(f"{what}: expected {expected!r}, found {actual!r}")


def sha256(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def manifest_value(value):
    # CH10 configuration int64 values are decimal strings in manifest JSON.
    if type(value) is int:
        return str(value)
    if isinstance(value, list):
        return [manifest_value(x) for x in value]
    if isinstance(value, dict):
        return {k: manifest_value(v) for k, v in value.items()}
    return value


def rows(path):
    with path.open(encoding="utf-8", newline="") as stream:
        yield from csv.DictReader(stream)


def write_csv(path, fields, data):
    with path.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, fields, extrasaction="ignore", lineterminator="\n")
        writer.writeheader()
        writer.writerows(data)


@dataclass
class Audit:
    folder: Path
    fixture: Path
    spec: dict
    manifest: dict
    cells: dict = field(default_factory=dict)
    run_hashes: dict = field(default_factory=dict)
    run_streams: dict = field(default_factory=dict)
    desc: dict = field(default_factory=dict)
    pairs: dict = field(default_factory=dict)
    loads: dict = field(default_factory=dict)
    l1: dict = field(default_factory=dict)
    discarded: dict = field(default_factory=dict)
    bad_cells: set = field(default_factory=set)
    bad_pairs: set = field(default_factory=set)
    exclusions: list = field(default_factory=list)
    registry_hash: str | None = None

    @property
    def definition(self):
        return self.manifest["campaign"]

    def exclude(self, kind, cell, reason, **fields):
        arm, n = self.cells[cell]
        self.exclusions.append(dict(campaign=self.definition["id"], kind=kind, cell=cell,
                                    arm=arm, targets=n, reason=reason, **fields))


def folder_names(path, prefix, expected):
    found = {f.name for f in path.iterdir() if f.is_dir() and re.match(prefix + r"\d", f.name)}
    if found != expected:
        raise AuditError(f"{path}: missing {sorted(expected-found)}, unexpected {sorted(found-expected)}")


def typed(value):
    """A JSON value in a form whose == is the equality of JSON: true and 1 differ, 1 and 1.0 do not."""
    if isinstance(value, dict):
        return "object", tuple(sorted((key, typed(item)) for key, item in value.items()))
    if isinstance(value, list):
        return "array", tuple(map(typed, value))
    if isinstance(value, (int, float)) and not isinstance(value, bool):
        return "number", float(value)
    return type(value).__name__, value


def l1_identity(manifest):
    """The recorded L1 owner as PHAROS compares it (src/app/policy_comparison.hpp), None if there is no single one."""
    plugins = manifest["plugins"]
    if not all(isinstance(p.get("layers"), list) and all(isinstance(item, str) for item in p["layers"]) for p in plugins):
        return None
    owners = [p for p in plugins if "L1" in p["layers"]]
    if len(owners) != 1:
        return None
    plugin, = owners
    variant = plugin.get("variant")
    # An item version has at most 18 digits.
    head = re.fullmatch(r"ALG-([A-Z0-9]+(?:-[A-Z0-9]+)*)-v[1-9][0-9]{0,17}", str(plugin.get("alg_id")))
    if head is None or not isinstance(variant, str) or not variant:
        return None
    key = head[1].lower().replace("-", "_")   # the name under alg. in the configuration, not the display name
    resolved = manifest["config"]["resolved"]
    settings = resolved.get("alg", {})
    params = settings.get(key, {}) if isinstance(settings, dict) else None
    if not isinstance(params, dict):
        return None
    identity = dict(alg_id=plugin["alg_id"], variant=variant, params=params)
    classes = resolved.get("track_class")
    if isinstance(classes, dict):
        dwells = {name: fields["dwells"] for name, fields in classes.items()
                  if isinstance(fields, dict) and "dwells" in fields}
        if dwells:
            identity["dwells"] = dwells
    if "interface" in plugin:
        if not isinstance(plugin["interface"], str):
            return None
        identity["interface"] = plugin["interface"]
    # Layers and events are sets. Lists in the parameters keep their order.
    for name in ("layers", "events"):
        if name in plugin:
            if not isinstance(plugin[name], list) or not all(isinstance(item, str) for item in plugin[name]):
                return None
            identity[name] = sorted(plugin[name])
    return typed(identity)


def check_run(audit, folder, cell, index, level, digest):
    raw = (folder / "manifest.json").read_bytes()
    m = json.loads(raw)
    run = m["run"]
    arm, n = audit.cells[cell]
    definition = audit.definition
    rid = f"{definition['id']}/c{cell:05d}/r{index:05d}"
    result = m["results"]["result_hash"]
    if not re.fullmatch("[a-f0-9]{64}", result):
        raise AuditError(f"{rid}: invalid result hash")
    equal(f"{rid} DONE", (folder / "DONE").read_text(encoding="ascii").splitlines(),
          ["status=OK", f"result_hash={result}", f"manifest_sha256={hashlib.sha256(raw).hexdigest()}"])
    equal(f"{rid} identity", (run["status"], run["mode"], run["run_id"], run["run_index"],
                              run["master_seed"], run["stop"], run["campaign"]),
          ("OK", "CAMPAIGN", rid, index, definition["master_seed"], None,
           dict(id=definition["id"], cell=cell, arm=arm, stage=1)))
    equal(f"{rid} executable", m["build"]["exe_sha256"], digest)
    equal(f"{rid} code", m["tool"]["code"], audit.manifest["tool"]["code"])
    registry = m["registry"]["hash"]
    if not re.fullmatch("[0-9a-f]{64}", registry):
        raise AuditError(f"{rid}: invalid registry hash {registry!r}")
    if audit.registry_hash is None:
        audit.registry_hash = registry
    equal(f"{rid} registry hash", registry, audit.registry_hash)
    equal(f"{rid} cell hash", m["config"]["hash_cell"], audit.manifest["cells"][cell]["config_hash"])
    equal(f"{rid} effective logging", m["log"]["level"], level)
    config = m["config"]["resolved"]
    group, = [g for g in config["target_group"] if g["name"] == "ac"]
    equal(f"{rid} actual target count", int(group["count"]), n)
    l1 = l1_identity(m)
    equal(f"{rid} L1 configuration", l1, audit.l1.setdefault(cell, l1))
    arm_spec = next(a for a in audit.spec["arm"] if a["name"] == arm)
    for entry in audit.spec["campaign"]["set"] + arm_spec["set"]:
        actual = config
        for part in entry["key"].split("."):
            actual = actual[part]
        equal(f"{rid} {entry['key']}", actual, manifest_value(entry["value"]))
    if arm in ("EDF", "Static-EDF", "Static+EDF") and index == definition["run_index_base"]:
        audit.loads[n] = m["scenario"]["load"]

    reasons = []
    code = m["tool"]["code"]
    if code["dirty"] is not False:
        reasons.append("source tree was modified")
    if not code["tag"]:
        reasons.append("executable has no source tag")
    flags = m["flags"]
    if flags["exploratory"]:
        reasons.append("run exploratory: " + ", ".join(flags["exploratory_reasons"]))
    card = (folder / "model_card.md").read_text(encoding="utf-8")
    headline = re.findall(r"^- Standard options only: ([^\r\n]+)$", card, re.MULTILINE)
    if headline != ["yes"]:
        reasons.append("Standard options only: " + (" / ".join(headline) or "missing"))
    if reasons:
        audit.exclude("run", cell, "; ".join(reasons), run=index)
    audit.run_hashes[cell, index] = run["status"], result
    audit.run_streams[cell, index] = m["results"].get("streams", {})
    return result[:16], bool(reasons), flags["exploratory"]


def deadline_metric(e):
    return int(e) in (7, 27, 28, 29, 30, 31, 69, 70, 83)


def deadline_reasons(left, a, right, b, e):
    reasons = []
    load = e in ("42", "43")
    if not load:
        if left.l1[a] is None or right.l1[b] is None:
            reasons.append("no single L1 owner recorded")
        elif left.l1[a] != right.l1[b]:
            reasons.append("different L1 request rule or settings")
    checks = {"84": "fraction of postponed deadlines", "86": "fraction of deadlines outside the revisit interval rule"}
    if e == "83":
        del checks["84"]
    if not load:
        checks["85"] = "fraction of jobs canceled by the policy by deadline"
        if e != "7":
            checks["6"] = "fraction of targets dropped or rejected (F3)"
        checks["discarded"] = "discarded tracking looks per run"
    for audit, cell in ((left, a), (right, b)):
        for gate, what in checks.items():
            value = (audit.discarded.get(cell) if gate == "discarded"
                     else audit.desc.get((cell, gate), {}).get("estimate"))
            if not value or Decimal(value) != 0:
                side = "" if left is right else audit.definition["id"] + " "
                reasons.append(f"{side}c{cell} {what}={value or 'undefined'} (must be zero)")
    return reasons


def search_share(audit, cell):
    values = [audit.desc[cell, e]["estimate"] for e in ("38", "39")]
    return str(sum(map(Decimal, values))) if all(values) else ""


def check_batches(audit, signatures):
    folder = audit.folder
    entries = audit.manifest["batch_files"]
    equal("batch file inventory", sorted(e["path"] for e in entries), sorted(BATCH))
    for entry in entries:
        path = folder / entry["path"]
        equal(f"{path.name} SHA-256", sha256(path), entry["sha256"])
        # CH12 batch records have one physical line per row.
        with path.open("rb") as stream:
            equal(f"{path.name} rows", sum(1 for _ in stream) - 1, entry["rows"])

    seen = Counter()
    for row in rows(folder / "batch_runs.csv"):
        key = int(row["cell"]), int(row["run"])
        if key not in signatures:
            raise AuditError(f"batch_runs.csv: unexpected run {key}")
        signature, exploratory = signatures[key]
        equal(f"batch_runs.csv {key}", (row["stage"], row["status"], row["result_hash16"], row["exploratory"]),
              ("1", "OK", signature, str(int(exploratory))))
        if (row["group"], row["e"]) == ("ALL", "1"):
            seen[key] += 1
    equal("batch_runs.csv run coverage", seen, Counter(signatures.keys()))

    exploratory_cells = set()
    for row in rows(folder / "batch_cells.csv"):
        cell = int(row["cell"])
        equal(f"batch_cells.csv c{cell} arm", row["arm"], audit.cells[cell][0])
        if row["exploratory"] not in ("0", "1"):
            raise AuditError(f"c{cell}: invalid exploratory flag")
        if row["exploratory"] == "1":
            exploratory_cells.add(cell)
        if (row["row_kind"], row["metric"], row["group"]) == ("DESC", "N_JOBS_DISCARDED", "KIND_TRACK"):
            if cell in audit.discarded:
                raise AuditError(f"batch_cells.csv duplicate discarded tracking count for c{cell}")
            audit.discarded[cell] = row["estimate"]
        if row["e"] and (row["row_kind"], row["group"]) == ("DESC", "ALL"):
            key = cell, row["e"]
            if key in audit.desc:
                raise AuditError(f"batch_cells.csv duplicate {key}")
            equal(f"c{cell} status counts", (row["n_ok"], row["n_abort"], row["n_rejected"]),
                  (str(audit.definition["runs_per_cell"]), "0", "0"))
            audit.desc[key] = row
    for cell in audit.cells:
        if (cell, "1") not in audit.desc:
            raise AuditError(f"batch_cells.csv: missing failure fraction for c{cell}")
        if cell in exploratory_cells:
            audit.exclude("cell", cell, "batch_cells.csv exploratory=1")
    audit.bad_cells.update(exploratory_cells)

    by_arm = {value: cell for cell, value in audit.cells.items()}
    declared_arms = {arm for arm, _ in by_arm}
    expected = set()
    for pair in audit.spec.get("pair", []):
        for arm in (pair["base"], *pair["arms"]):
            if arm not in declared_arms:
                raise AuditError(f"{pair['hypothesis']}: unknown pair arm {arm!r}")
        for cell, (arm, n) in audit.cells.items():
            if arm != pair["base"] and (not pair["arms"] or arm in pair["arms"]):
                base = by_arm[pair["base"], n]
                expected.update((pair["hypothesis"], cell, base, str(e)) for e in pair["metrics"])
    for row in rows(folder / "batch_pairs.csv"):
        a, b, e = int(row["cell_a"]), int(row["cell_b"]), row["e"]
        key = row["hypothesis"], a, b, e
        if key not in expected or key in audit.pairs:
            raise AuditError(f"batch_pairs.csv unexpected or duplicate {key}")
        audit.pairs[key] = row
        equal(f"{key} paired run coverage", (row["n_common"], row["n_abort"]), (str(audit.definition["runs_per_cell"]), "0"))
        reasons = []
        for name in ("comparable", "exploratory"):
            if row[name] not in ("0", "1"):
                raise AuditError(f"{key}: invalid {name}")
        if row["exploratory"] == "1":
            reasons.append("exploratory=1")
        low = any(audit.desc[c, "1"]["search_share_low"] == "1" for c in (a, b))
        # Recheck the cell values even when the saved flag allows ranking.
        if deadline_metric(e) or e in ("42", "43"):
            reasons.extend(deadline_reasons(audit, a, audit, b, e))
        if row["comparable"] == "0" and (reasons or not low):
            reasons.append("comparable=0")
        row["search_share_low"] = str(int(low))
        if low:
            # Keep the descriptive contrast in the paper tables with its ranking prohibition.
            row["comparable"] = "0"
            row["arm_search_occupancy"] = search_share(audit, a)
            row["base_search_occupancy"] = search_share(audit, b)
        if a in audit.bad_cells or b in audit.bad_cells:
            reasons.append("ineligible input cell")
        if reasons:
            audit.bad_pairs.add(key)
            audit.exclude("pair", a, "; ".join(reasons), base_cell=b, e=e)
    equal("missing pair rows", expected - audit.pairs.keys(), set())


def check(folder, fixture, digest, *, legacy_fixture=None):
    if not re.fullmatch("[0-9a-fA-F]{64}", digest):
        raise AuditError("expected a 64-digit executable SHA-256")
    digest = digest.lower()
    folder, fixture = Path(folder), Path(fixture)
    manifest = json.loads((folder / "campaign_manifest.json").read_bytes())
    expected_hash = manifest["campaign"]["file_sha256"]
    raw = fixture.read_bytes()
    file_hash = hashlib.sha256(raw).hexdigest()
    if file_hash != expected_hash and legacy_fixture is not None:
        legacy = legacy_fixture(raw)
        if hashlib.sha256(legacy).hexdigest() == expected_hash:
            raw, file_hash = legacy, expected_hash
    equal("fixture SHA-256", file_hash, expected_hash)
    spec = tomllib.loads(raw.decode("utf-8"))
    audit = Audit(folder, fixture, spec, manifest)
    c, declared = audit.definition, spec["campaign"]
    settings = {s["key"]: s["value"] for s in declared["set"]}
    axis, = spec["axis"]
    equal("count axis", axis["key"], AXIS)
    equal("axes", c["axes"], [dict(keys=[AXIS], values=manifest_value(axis["values"]))])
    equal("arms", c["arms"], manifest_value(spec["arm"]))
    base = (fixture.parent / declared["base"]).resolve()
    base_spec = tomllib.loads(base.read_text(encoding="utf-8-sig"))
    source_digests = {base.name: sha256(base)}
    for preset in base_spec["meta"].get("presets", []):
        path = Path(__file__).resolve().parents[2] / "presets" / f"{preset}.toml"
        source_digests[path.name] = sha256(path)
    digests = c["base_files"]
    equal("base input count", len(digests), len(source_digests))
    equal("base and preset SHA-256", {Path(f["path"]).name: f["sha256"] for f in digests}, source_digests)
    equal("executable SHA-256", manifest["build"]["exe_sha256"], digest)
    equal("campaign ID", c["id"], declared["id"])
    equal("master seed", c["master_seed"], str(declared["master_seed"]))
    equal("cell kind", (c["cell_kind"], declared["cell_kind"]), ("LOOK", "LOOK"))
    equal("base index", c["run_index_base"], declared.get("run_index_base", 0))
    count = settings["evaluation.stat.runs_look_metric"]
    equal("fixed run count", (c["runs_per_cell"], c["runs_total"]), (count, count))
    level, detailed = settings.get("logging.level", "L1"), settings.get("logging.detail_runs_per_cell", 2)
    equal("logging declaration", (c["log_level"], c["detail_runs_per_cell"]), (level, detailed))
    plan = list(itertools.product((a["name"] for a in spec["arm"]), axis["values"]))
    equal("cell count", len(manifest["cells"]), len(plan))
    equal("status counts", manifest["counts"], {k: len(plan)*count if k == "OK" else 0 for k in COUNTS})
    equal("excluded runs", manifest["excluded"], [])
    equal("stage2", manifest["stage2"], None)
    equal("finalization failures", manifest["env"]["finalize_failures"], [])
    folder_names(folder, "c", {f"c{i:05d}" for i in range(len(plan))})
    indices = range(c["run_index_base"], c["run_index_base"] + count)
    signatures = {}
    for cell, (arm, n) in enumerate(plan):
        cm = manifest["cells"][cell]
        audit.cells[cell] = arm, n
        equal(f"c{cell} identity", (cm["cell"], cm["arm"], cm["values"]), (cell, arm, {AXIS: str(n)}))
        equal(f"c{cell} coverage", (cm["excluded"], cm["n_stage1"], cm["n_stage2"], cm["n_rejected"]),
              (False, count, 0, 0))
        directory = folder / f"c{cell:05d}"
        folder_names(directory, "r", {f"r{i:05d}" for i in indices})
        rejected = []
        for j, i in enumerate(indices):
            effective = max(level, "L3") if j < detailed else level
            signature, bad, flag = check_run(audit, directory / f"r{i:05d}", cell, i, effective, digest)
            signatures[cell, i] = signature, flag
            if bad:
                rejected.append(i)
        if rejected:
            audit.bad_cells.add(cell)
            audit.exclude("cell", cell, "batch estimate includes ineligible run indices " + ", ".join(map(str, rejected)))
    expected_done = {Path(f"c{cell:05d}", f"r{i:05d}", "DONE") for cell, i in signatures}
    equal("unexpected DONE markers", {p.relative_to(folder) for p in folder.rglob("DONE")} - expected_done, set())
    check_batches(audit, signatures)
    return audit


def launch(argv):
    """Keep a durable command receipt around the native campaign process, including interrupted launches."""
    p = argparse.ArgumentParser(description=launch.__doc__)
    p.add_argument("--log", required=True, type=Path)
    p.add_argument("--exe-sha256", required=True)
    p.add_argument("command", nargs=argparse.REMAINDER)
    args = p.parse_args(argv)
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if len(command) not in (7, 8) or command[1:6:2] != ["--campaign", "--out", "--threads"] or (
            command[7:] not in ([], ["--verify-done"])):
        p.error("expected EXE --campaign FILE --out ROOT --threads N [--verify-done]")
    command[0] = str(Path(command[0]).resolve())
    equal("launch executable SHA-256", sha256(Path(command[0])), args.exe_sha256.lower())
    fixture_hash = sha256(Path(command[2]))
    args.log.parent.mkdir(parents=True, exist_ok=True)
    entry = dict(launch_id=uuid4().hex, cwd=str(Path.cwd()), argv=command, exe_sha256=args.exe_sha256.lower(),
                 fixture_sha256=fixture_hash, start=datetime.now(timezone.utc).isoformat(), end=None, exit=None)
    def append():
        with args.log.open("a", encoding="utf-8") as stream:
            print(json.dumps(entry, ensure_ascii=False), file=stream)
    append()
    try:
        entry["exit"] = subprocess.run(command, check=False).returncode
    finally:
        entry["end"] = datetime.now(timezone.utc).isoformat()
        append()
    return entry["exit"]


def main():
    if sys.argv[1:2] == ["launch"]:
        try:
            sys.exit(launch(sys.argv[2:]))
        except (OSError, ValueError) as exc:
            sys.exit(f"launch failed: {exc}")
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    p.add_argument("--fixture", required=True, type=Path)
    p.add_argument("--exe-sha256", required=True)
    p.add_argument("--exclusions", type=Path, help="write the eligibility ledger here (default: standard output)")
    args = p.parse_args()
    try:
        audit = check(args.folder, args.fixture, args.exe_sha256)
        if args.exclusions:
            write_csv(args.exclusions, EXCLUSION_FIELDS, audit.exclusions)
        else:
            writer = csv.DictWriter(sys.stdout, EXCLUSION_FIELDS, lineterminator="\n")
            writer.writeheader()
            writer.writerows(audit.exclusions)
        for key, row in audit.pairs.items():
            if key not in audit.bad_pairs and row["search_share_low"] == "1":
                hypothesis, arm, base, metric = key
                print(f"{hypothesis} metric {metric}: below declared search share; "
                      f"c{arm}={row['arm_search_occupancy']}, c{base}={row['base_search_occupancy']}",
                      file=sys.stderr)
        print(f"{audit.definition['id']} complete: {len(audit.cells)} cells, {audit.manifest['counts']['OK']} OK, "
              f"{len(audit.bad_cells)} ineligible cells, {len(audit.bad_pairs)} ineligible pairs", file=sys.stderr)
    except (OSError, ValueError, KeyError, TypeError) as exc:
        p.exit(1, f"audit failed: {exc}\n")


if __name__ == "__main__":
    main()
