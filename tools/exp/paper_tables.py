# SPDX-License-Identifier: MIT
"""Render publication CSVs and provenance for the two CH15 paper campaigns."""
import argparse
import json
import math
import os
import sys
import tempfile
import tomllib
from datetime import datetime
from decimal import Decimal
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from campaign_check import AuditError, EXCLUSION_FIELDS, check, deadline_metric, deadline_reasons, equal, rows, sha256, write_csv
from paper_rehash import LEGACY_POLICIES, STREAMS, paper_policy, stream_prefixes


REPO = Path(__file__).resolve().parents[2]
WORLDS = ("NONE", "SCHEDULED-300")
FILES = ("exp_alg_ladder_paper.toml", "exp_alg_sched_paper.toml")
POLICIES = tuple(display.replace("+", "-") for display in LEGACY_POLICIES.values())
PAIR_METRICS = "1 2 3 4 5 6 64 65 27 32 33 34 35 38 87".split()
RESOURCES = "27 32 33 34 35 36 37 38 39 41 42 84 85 86 87".split()
CONTEXT = "21 22 25 64 65 66 67 89".split()
CELL_FIELDS = "world targets policy cell e metric form estimate ci_lo ci_hi ci_method ci_level n_runs n_targets n_samples search_share_low".split()
SUPPORT = "failure failure_lo failure_hi track_dwells search_occupancy search_miss".split()
PAIR_FIELDS = "world targets policy base hypothesis cell_a cell_b e metric form diff ci_lo ci_hi ci_method ci_level n_common n_surv r_ab comparable search_share_low".split()
WORLD_FIELDS = "targets policy e metric off_cell on_cell off off_ci_lo off_ci_hi on on_ci_lo on_ci_hi on_minus_off n_common n_surv search_share_low".split()
LOAD_FIELDS = "world targets cell max mean q10 q50 q90 n_cov_60s n_cov_120s n_cov_last band".split()
RUN_FIELDS = "campaign world targets policy cell master_seed run_index status result_hash".split()


def load_band(peak):
    if peak <= 0.6:
        return "underload"
    return "overload" if peak >= 1.0 else "middle"


def legacy_fixture(raw):
    """Undo the paper arm rename. check() accepts these bytes only at the recorded SHA-256."""
    for old, display in LEGACY_POLICIES.items():
        current = display.replace("+", "-")
        raw = raw.replace(f'"{current}"'.encode(), f'"{old}"'.encode())
    return raw


def policy_design(spec):
    arms = [dict(a, name=paper_policy(a["name"])) for a in spec["arm"]]
    pairs = [dict(p, base=paper_policy(p["base"]), arms=[paper_policy(a) for a in p["arms"]])
             for p in spec["pair"]]
    return arms, pairs


def verify_design(audit, filename, dry):
    reference = tomllib.loads((REPO / "campaigns" / filename).read_text(encoding="utf-8"))
    trial = audit.spec
    expected, actual = dict(reference["campaign"]), dict(trial["campaign"])
    scenario = (audit.fixture.parent / actual.pop("base")).resolve()
    equal("base scenario", scenario, (REPO / "campaigns" / expected.pop("base")).resolve())
    settings = {s["key"]: s["value"] for s in actual.pop("set")}
    standard = {s["key"]: s["value"] for s in expected.pop("set")}
    if dry:
        standard["evaluation.stat.runs_look_metric"] = settings["evaluation.stat.runs_look_metric"]
        settings.pop("run.end_us", None)
    equal("campaign declaration", actual, expected)
    equal("world settings", settings, standard)
    equal("arms and pairs", policy_design(trial), policy_design(reference))
    axis, = trial["axis"]
    ref, = reference["axis"]
    equal("target counts", axis["values"], [n for n in ref["values"] if not dry or n in axis["values"]])
    equal("axis declaration", dict(axis, values=[]), dict(ref, values=[]))
    if not axis["values"]:
        raise AuditError("empty axis")


def sums(a, b):
    return str(Decimal(a) + Decimal(b)) if a and b else ""


def context(audit, cell):
    def row(e):
        return audit.desc[cell, e]
    f = row("1")
    return dict(failure=f["estimate"], failure_lo=f["ci_lo"], failure_hi=f["ci_hi"],
                track_dwells=row("89")["estimate"], search_miss=row("87")["estimate"],
                search_occupancy=sums(row("38")["estimate"], row("39")["estimate"]))


def side_fields(prefix, fields):
    return {f"{prefix}_{k}": v for k, v in fields.items()}


def grid_contrast(off, on, cells):
    # CH11 EQ-11-023, EQ-11-052. Each target with grid samples contributes one MSE.
    # n_surv includes retained targets with an empty grid. Each side's RMS uses its own nonempty grids.
    components = [dict(pos=[], vel=[]), dict(pos=[], vel=[])]
    survivors = 0
    for j in range(off.definition["run_index_base"], off.definition["run_index_base"] + off.definition["runs_per_cell"]):
        sets = []
        for audit, cell in zip((off, on), cells):
            path = audit.folder / f"c{cell:05d}" / f"r{j:05d}" / "targets.csv"
            m = json.loads(path.with_name("manifest.json").read_bytes())
            target_file, = [f for f in m["log"]["files"] if f["path"] == path.name]
            equal(f"{path} SHA-256", sha256(path), target_file["sha256"])
            kept = {}
            for t in rows(path):
                equal(f"{path.name} run", int(t["run"]), j)
                if t["state"] == "CENSORED":
                    tid = int(t["target_id"])
                    if tid in kept:
                        raise AuditError(f"duplicate target {tid} in {path}")
                    kept[tid] = t
            sets.append(kept)
        common = sorted(sets[0].keys() & sets[1].keys())
        survivors += len(common)
        for kept, totals in zip(sets, components):
            for tid in common:
                t = kept[tid]
                n = int(t["n_grid"])
                if n:
                    totals["pos"].append(float(t["sse_pos_grid_m2"]) / n)
                    totals["vel"].append(float(t["sse_vel_grid_m2ps2"]) / n)
    def rms(samples):
        return str(math.sqrt(math.fsum(samples) / len(samples))) if samples else ""
    return {e: ([rms(c[field]) for c in components], survivors) for e, field in (("64", "pos"), ("65", "vel"))}


def run_hash_rows(audits):
    for world, audit in zip(WORLDS, audits):
        for (cell, index), (status, digest) in sorted(audit.run_hashes.items()):
            policy, targets = audit.cells[cell]
            campaign = audit.definition["id"]
            streams = stream_prefixes(audit.run_streams[cell, index], f"{campaign}/c{cell:05d}/r{index:05d}")
            yield dict(campaign=campaign, world=world, targets=targets, policy=paper_policy(policy), cell=cell,
                       master_seed=audit.definition["master_seed"], run_index=index, status=status, result_hash=digest,
                       **streams)


def collect(audits):
    tables = {k: [] for k in ("failure", "causes", "timing_resources", "context", "paired", "search", "load_bands")}
    excluded = []
    cell_maps = [{cell: (paper_policy(arm), n) for cell, (arm, n) in a.cells.items()} for a in audits]
    equal("matching policy and count cells", *cell_maps)
    for world, audit, cells in zip(WORLDS, audits, cell_maps):
        excluded.extend(dict(row, arm=paper_policy(row["arm"])) for row in audit.exclusions)
        for cell, (policy, n) in cells.items():
            if cell in audit.bad_cells:
                continue
            common = dict(world=world, targets=n, policy=policy, cell=cell, **context(audit, cell))
            if policy == "Static+EDF":
                load = audit.loads[n]
                coverage = (load["n_cov"] + [None]*3)[:3]
                tables["load_bands"].append(dict(common, **load, band=load_band(load["max"]),
                                                **dict(zip(LOAD_FIELDS[-4:-1], coverage))))
            for table, metrics in (("failure", ["1"]), ("causes", PAIR_METRICS[1:6]),
                                   ("timing_resources", RESOURCES), ("context", CONTEXT)):
                for e in metrics:
                    row = audit.desc[cell, e]
                    if not row["estimate"]:
                        excluded.append(dict(campaign=audit.definition["id"], kind="measure", cell=cell, arm=policy,
                                             targets=n, e=e, reason="undefined cell estimate"))
                        continue
                    tables[table].append(dict(row, **common))
        for key, row in audit.pairs.items():
            if key in audit.bad_pairs:
                continue
            _, a, b, e = key
            policy, n = cells[a]
            if not row["diff"]:
                excluded.append(dict(campaign=audit.definition["id"], kind="pair", cell=a, arm=policy, targets=n,
                                     base_cell=b, e=e, reason="undefined paired difference"))
                continue
            tables["paired"].append(dict(row, world=world, targets=n, policy=policy, base=cells[b][0],
                                         **side_fields("arm", context(audit, a)), **side_fields("base", context(audit, b))))

    off, on = audits
    for name in ("master_seed", "run_index_base", "runs_per_cell", "base_files"):
        equal(f"cross-world {name}", off.definition[name], on.definition[name])
    for cell, (policy, n) in cell_maps[0].items():
        grid = None
        for e in PAIR_METRICS + ["36", "37", "39", "41", "42"]:
            reasons = []
            for world, audit in zip(WORLDS, audits):
                row = audit.desc[cell, e]
                if cell in audit.bad_cells:
                    reasons.append(f"{world} ineligible cell")
                if not row["estimate"]:
                    reasons.append(f"{world} undefined estimate")
            if deadline_metric(e) or e in ("42", "43"):
                reasons.extend(deadline_reasons(off, cell, on, cell, e))
            values = [audit.desc[cell, e]["estimate"] for audit in audits]
            surv = ""
            if not reasons and e in ("64", "65"):
                if grid is None:
                    grid = grid_contrast(off, on, (cell, cell))
                values, surv = grid[e]
                if not all(values):
                    reasons.append("undefined grid estimate on common survivors")
            if reasons:
                excluded.append(dict(campaign="H-ALG-104", kind="world_difference", cell=cell, arm=policy,
                                     targets=n, e=e, reason="; ".join(reasons)))
                continue
            intervals = {f"{s}_{bound}": a.desc[cell, e][bound] if e not in ("64", "65") else ""
                         for s, a in zip(("off", "on"), audits) for bound in ("ci_lo", "ci_hi")}
            tables["search"].append(dict(policy=policy, targets=n, e=e, metric=off.desc[cell, e]["metric"], **intervals,
                                         search_share_low=str(int(any(a.desc[cell, e]["search_share_low"] == "1" for a in audits))),
                                         off_cell=cell, on_cell=cell, off=values[0], on=values[1],
                                         on_minus_off=str(Decimal(values[1])-Decimal(values[0])), n_surv=surv,
                                         n_common=off.desc[cell, e]["n_ok"], **side_fields("off", context(off, cell)),
                                         **side_fields("on", context(on, cell))))
    return tables, excluded


def receipts(path, audits):
    """Read append-only launch records. Paths in argv are relative to the recorded working directory."""
    found = {a.definition["id"]: [] for a in audits}
    opened = {}
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        if not line.strip():
            continue
        entry = json.loads(line)
        args = entry["argv"]
        if len(args) < 7 or args[1] != "--campaign":
            raise AuditError(f"{path}: invalid campaign command")
        cwd = Path(entry["cwd"])
        if not cwd.is_absolute():
            raise AuditError(f"{path}: expected absolute working directory")
        recorded = Path(os.path.abspath(cwd / args[2]))
        for a in audits:
            fixture = a.fixture.resolve()
            # A receipt from another checkout must identify the same repository
            # path and pin its bytes. Its output folder is still checked below.
            relocated = (fixture.is_relative_to(REPO) and recorded.is_relative_to(cwd)
                         and recorded.relative_to(cwd) == fixture.relative_to(REPO)
                         and "exe_sha256" in entry)
            if not relocated and recorded != fixture and recorded != a.fixture.absolute():
                continue
            equal("launch options", args[3:6:2], ["--out", "--threads"])
            equal("launch switches", [x for x in args[7:] if x != "--verify-done"], [])
            equal("launch output", (cwd / args[4] / a.definition["id"]).resolve(), a.folder.resolve())
            if "exe_sha256" in entry:
                equal("recorded executable", entry["exe_sha256"], a.manifest["build"]["exe_sha256"])
                equal("recorded fixture", entry["fixture_sha256"], a.definition["file_sha256"])
            if entry["end"] and datetime.fromisoformat(entry["end"]) < datetime.fromisoformat(entry["start"]):
                raise AuditError(f"{path}: reversed launch timestamps")
            history = found[a.definition["id"]]
            launch_id = entry.get("launch_id")
            if launch_id in opened:
                previous = opened.pop(launch_id)
                equal("launch identity", (previous["argv"], previous["cwd"], previous["start"]),
                      (entry["argv"], entry["cwd"], entry["start"]))
                previous.update(entry)
            else:
                history.append(entry)
                if launch_id and not entry["end"]:
                    opened[launch_id] = entry
    for a in audits:
        history = found[a.definition["id"]]
        if not history:
            raise AuditError(f"no launch receipt for {a.fixture}")
        equal("final exit code", history[-1]["exit"], 0)
        equal("final worker count", int(history[-1]["argv"][6]), a.manifest["env"]["threads"])
        # The saved receipt records the external process interval, including final batch writes.
        env = a.manifest["env"]
        start = datetime.fromisoformat(history[-1]["start"]).timestamp()
        end = datetime.fromisoformat(history[-1]["end"]).timestamp()
        if not (start - 1 <= datetime.fromisoformat(env["wall_start_utc"]).timestamp() <=
                datetime.fromisoformat(env["wall_end_utc"]).timestamp() <= end + 1):
            raise AuditError(f"launch receipt does not cover the manifest interval for {a.fixture}")
    return found


def inventory(path, files):
    rows = {p.name: dict(file=p.name, bytes=p.stat().st_size, sha256=sha256(p)) for p in files if p != path}
    rows[path.name] = dict(file=path.name, bytes=0, sha256="")
    while True:
        write_csv(path, ("file", "bytes", "sha256"), [rows[name] for name in sorted(rows)])
        actual = path.stat().st_size
        if rows[path.name]["bytes"] == actual:
            return
        rows[path.name]["bytes"] = actual


def render(audits, out, log_path, dry=False):
    for audit, name in zip(audits, FILES):
        verify_design(audit, name, dry)
        if out.resolve().is_relative_to(audit.folder.resolve()) or audit.folder.resolve().is_relative_to(out.resolve()):
            raise AuditError("archive and campaign folders must be separate")
    equal("paired executable", audits[0].manifest["build"]["exe_sha256"], audits[1].manifest["build"]["exe_sha256"])
    equal("paired code", audits[0].manifest["tool"]["code"], audits[1].manifest["tool"]["code"])
    equal("paired registry hash", audits[0].registry_hash, audits[1].registry_hash)
    receipts(log_path, audits)
    tables, excluded = collect(audits)
    out.parent.mkdir(parents=True, exist_ok=True)
    # Complete the tables and inventory together before publishing any output.
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        stage = Path(tmp)
        write_archive(stage, audits, tables, excluded, log_path)
        out.mkdir(exist_ok=True)
        unexpected = sorted(p.name for p in out.iterdir() if not (stage / p.name).is_file() or not p.is_file())
        if unexpected:
            raise AuditError(f"unexpected entries in output directory: {', '.join(unexpected)}; use an empty directory")
        for p in sorted(stage.iterdir(), key=lambda f: (f.name == "files.csv", f.name)):
            p.replace(out / p.name)
    return tables


def write_archive(out, audits, tables, excluded, log_path):
    fields = {k: CELL_FIELDS + SUPPORT for k in ("failure", "causes", "timing_resources", "context")}
    fields.update(paired=PAIR_FIELDS + [f"{s}_{f}" for s in ("arm", "base") for f in SUPPORT],
                  search=WORLD_FIELDS + [f"{s}_{f}" for s in ("off", "on") for f in SUPPORT], load_bands=LOAD_FIELDS)
    files = []
    for name, data in tables.items():
        path = out / f"{name}.csv"
        write_csv(path, fields[name], data)
        files.append(path)
    hashes = list(run_hash_rows(audits))
    for name, columns in (("run_hashes", RUN_FIELDS), ("stream_hashes", [*RUN_FIELDS, *STREAMS])):
        path = out / f"{name}.csv"
        write_csv(path, columns, hashes)
        files.append(path)
    manifest = audits[0].manifest
    code = manifest["tool"]["code"]
    # Keep the published wording of the L1 exclusion in the v1.0.0 paper tables.
    if code["tag"] == "v1.0.0":
        excluded = [dict(row, reason=row["reason"].replace("different L1 request rule or settings",
                                                          "different L1 item or parameters")) for row in excluded]
    path = out / "exclusions.csv"
    write_csv(path, EXCLUSION_FIELDS, excluded)
    files.append(path)
    provenance = {
        "source_tag": code["tag"] or "absent",
        "source_commit": code["commit"],
        "executable_sha256": manifest["build"]["exe_sha256"],
        "registry_hash": audits[0].registry_hash,
        "launch_log_sha256": sha256(log_path),   # the receipt given with --launch-log
    }
    for audit in audits:
        campaign = audit.definition["id"]
        local_log = audit.folder / "launch.jsonl"
        provenance[f"{campaign}.launch_sha256"] = sha256(local_log) if local_log.exists() else "absent"
        provenance[f"{campaign}.campaign_path"] = Path(os.path.relpath(audit.fixture, REPO)).as_posix()
        provenance[f"{campaign}.campaign_sha256"] = audit.definition["file_sha256"]
        provenance[f"{campaign}.runs"] = len(audit.run_hashes)
    provenance["run_hashes_sha256"] = sha256(out / "run_hashes.csv")
    provenance["stream_hashes_sha256"] = sha256(out / "stream_hashes.csv")
    dest = out / "provenance.txt"
    with dest.open("w", encoding="ascii", newline="\n") as stream:
        for key, value in provenance.items():
            # Escape non-ASCII and control characters in paths and source tags.
            encoded = json.dumps(str(value), ensure_ascii=True)[1:-1]
            stream.write(f"{key}: {encoded}\n")
    files.append(dest)
    inventory(out / "files.csv", files)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("none", type=Path)
    p.add_argument("scheduled", type=Path)
    p.add_argument("--fixtures", nargs=2, type=Path, default=[REPO/"campaigns"/f for f in FILES],
                   metavar=("NONE_FILE", "SCHEDULED_FILE"))
    p.add_argument("--exe-sha256", required=True, help="expected digest saved before launch")
    p.add_argument("--out", required=True, type=Path, help="directory for the tables, provenance.txt and files.csv")
    p.add_argument("--launch-log", type=Path, required=True,
                   help="UTF-8 JSON lines, each with argv (list), cwd, start, end (ISO with offset), exit (integer)")
    p.add_argument("--dry-run", action="store_true", help="accept reduced counts, sample size and run horizon")
    args = p.parse_args()
    try:
        audits = [check(d, f, args.exe_sha256, legacy_fixture=legacy_fixture)
                  for d, f in zip((args.none, args.scheduled), args.fixtures)]
        tables = render(audits, args.out, args.launch_log, args.dry_run)
        print(f"{args.out}: {len(tables['failure'])} eligible failure rows, {len(tables['paired'])} paired estimates, "
              f"{len(tables['search'])} world differences")
    except (OSError, ValueError, TypeError, KeyError) as exc:
        p.exit(1, f"render failed: {exc}\n")


if __name__ == "__main__":
    main()
