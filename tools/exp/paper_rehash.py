# SPDX-License-Identifier: MIT
"""Compare paper campaign manifests with an archived table of full SHA-256 hashes."""
import argparse
import csv
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import tomllib
from pathlib import Path
from typing import NamedTuple


ROOT = Path(__file__).resolve().parents[2]
ARCHIVE = ROOT / "results/EXP-PAPER/run_hashes.csv"
CAMPAIGNS = {"EXP-ALG-LADDER-PAPER": "exp_alg_ladder_paper.toml",
             "EXP-ALG-SCHED-PAPER": "exp_alg_sched_paper.toml"}
AXIS = "target_group[ac].count"
MODES = ("cell30", "run0")
LEGACY_POLICIES = {"EDF": "Static+EDF", "EDF-WMDD": "Static+WMDD", "EDF-TB": "Static+TB",
                   "EDF-HPEDF": "Static+HPEDF", "VKB": "VKB+EDF", "WB": "WB+EDF"}


def paper_policy(arm):
    """Return the archive spelling for a known legacy, campaign or display label."""
    name = LEGACY_POLICIES.get(arm, arm.replace("-", "+"))
    if name not in LEGACY_POLICIES.values():
        raise ValueError(f"unknown paper arm: {arm!r}")
    return name


class Run(NamedTuple):
    campaign: str
    cell: int
    index: int


def requested_runs(mode):
    # LADDER cell 0 is the Static+EDF / 100 / NONE cell in the archived paper grid.
    if mode == "cell30":
        return {Run("EXP-ALG-LADDER-PAPER", 0, index) for index in range(30)}
    return {Run(campaign, cell, 0) for campaign in CAMPAIGNS for cell in range(30)}


def read_archive(source):
    path = Path(source)
    if path.is_file():
        with path.open(encoding="utf-8-sig", newline="") as stream:
            return list(csv.DictReader(stream))
    if path.is_absolute() or ":" not in source or source.startswith("-"):
        raise ValueError(f"archive file not found: {source}")
    # Scope Git's ownership exception to this checkout and this read-only invocation.
    data = subprocess.check_output(["git", "-c", f"safe.directory={ROOT.as_posix()}",
                                    "show", "--end-of-options", source], cwd=ROOT, encoding="utf-8-sig")
    return list(csv.DictReader(io.StringIO(data)))


def expected_rows(rows, mode):
    wanted = requested_runs(mode)
    selected = {}
    for row in rows:
        key = Run(row["campaign"], int(row["cell"]), int(row["run_index"]))
        if key not in wanted:
            continue
        if key in selected:
            raise ValueError(f"duplicate reference row: {key}")
        if row["status"] != "OK" or not re.fullmatch("[0-9a-f]{64}", row["result_hash"]):
            raise ValueError(f"invalid reference status or SHA-256: {key}")
        selected[key] = (paper_policy(row["policy"]), row["status"], row["result_hash"])
    return selected


def toml_value(value):
    """Encode the paper campaigns' scalar, array and inline-table values."""
    if isinstance(value, dict):
        return "{ " + ", ".join(f"{k} = {toml_value(v)}" for k, v in value.items()) + " }"
    if isinstance(value, list):
        return "[" + ", ".join(toml_value(v) for v in value) + "]"
    return json.dumps(value, ensure_ascii=False, allow_nan=False)


def reduced_campaign(source, destination, mode):
    with source.open("rb") as stream:
        spec = tomllib.load(stream)
    campaign = spec["campaign"]
    base = source.parent / campaign["base"]
    campaign["base"] = Path(os.path.relpath(base, destination.parent)).as_posix()
    settings = {s["key"]: s for s in campaign["set"]}
    if mode == "cell30":
        arms = [
            arm for arm in spec["arm"]
            if any(s["key"] == "policy.plugins" and s["value"] == ["ALG-EDF-v1"] for s in arm["set"])
        ]
        axis, = spec["axis"]
        if len(arms) != 1 or axis["key"] != AXIS or 100 not in axis["values"]:
            raise ValueError(f"{source}: expected one Static+EDF arm and a 100-aircraft cell")
        spec["arm"] = arms
        axis["values"] = [100]
    else:
        # The LOOK schema requires at least ten runs. Only index zero is compared.
        settings["evaluation.stat.runs_look_metric"]["value"] = 10
    # Detailed event logs and between-arm aggregate comparisons are unnecessary for run hashes.
    settings["logging.detail_runs_per_cell"]["value"] = 0
    spec.pop("pair", None)
    lines = []
    for name, table in spec.items():
        repeated = isinstance(table, list)
        for record in table if repeated else [table]:
            lines.append(f"[[{name}]]" if repeated else f"[{name}]")
            lines.extend(f"{k} = {toml_value(v)}" for k, v in record.items())
            lines.append("")
    destination.write_text("\n".join(lines), encoding="utf-8")
    return campaign["id"]


def read_result(path, key):
    m = json.loads(path.read_bytes())
    run = m["run"]
    campaign = run["campaign"]
    identity = Run(campaign["id"], int(campaign["cell"]), int(run["run_index"]))
    if identity != key:
        raise ValueError(f"{path}: manifest identifies {identity}, expected {key}")
    return paper_policy(campaign["arm"]), run["status"], (m["results"] or {}).get("result_hash", "")


def result_paths(roots, key):
    for root in roots:
        folder = root if root.name == key.campaign else root / key.campaign
        yield folder / f"c{key.cell:05d}" / f"r{key.index:05d}" / "manifest.json"


def collect(roots, wanted, expected, outcomes):
    # The simulator publishes each completed manifest by rename. Read each run once.
    for key in sorted(wanted - outcomes.keys()):
        paths = [path for path in result_paths(roots, key) if path.is_file()]
        if not paths:
            continue
        if len(paths) != 1:
            raise ValueError(f"duplicate replay row: {key} in {paths}")
        actual = read_result(paths[0], key)
        if key not in expected:
            outcomes[key] = "missing"
            print(f"MISSING reference {key}", flush=True)
        elif actual != expected[key]:
            outcomes[key] = "mismatched"
            print(f"DIFF {key}: expected {expected[key]}, got {actual}", flush=True)
        else:
            outcomes[key] = "matched"


def summarize(mode, wanted, outcomes):
    for key in sorted(wanted - outcomes.keys()):
        print(f"MISSING manifest {key}", flush=True)
    matched = sum(value == "matched" for value in outcomes.values())
    mismatched = sum(value == "mismatched" for value in outcomes.values())
    missing = len(wanted) - matched - mismatched
    print(f"{mode}: matched={matched} mismatched={mismatched} missing={missing} total={len(wanted)}",
          flush=True)
    return matched == len(wanted)


def start_campaign(command, log):
    for attempt in range(1, 6):
        try:
            return subprocess.Popen(command, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
        except PermissionError:
            if attempt == 5:
                raise
            print(f"Process start refused; retrying (attempt {attempt + 1}/5)", file=sys.stderr, flush=True)
            time.sleep(attempt)


def stop_campaign(proc):
    if proc.poll() is None:
        proc.terminate()  # Only the child opened by start_campaign.
    proc.wait()


def replay(exe, stage, mode, wanted, expected, outcomes):
    ok = True
    for campaign, filename in CAMPAIGNS.items():
        keys = {key for key in wanted if key.campaign == campaign}
        if not keys:
            continue
        fixture = stage / filename
        if reduced_campaign(ROOT / "campaigns" / filename, fixture, mode) != campaign:
            raise ValueError(f"{filename}: unexpected campaign ID")
        log = fixture.with_suffix(".log")
        print(f"Running {mode} {campaign} (--threads 8), log: {log}", flush=True)
        with log.open("wb") as stream:
            proc = start_campaign([exe, "--campaign", fixture, "--out", stage, "--threads", "8"], stream)
            try:
                if mode == "run0":
                    while proc.poll() is None:
                        collect([stage], keys, expected, outcomes)
                        if keys <= outcomes.keys():
                            break
                        time.sleep(2)
                else:
                    proc.wait()
                # A running child here has delivered all requested run-0 manifests.
                exit_code = proc.poll()
            finally:
                stop_campaign(proc)
        if exit_code:
            print(f"{campaign} exited {exit_code}: {log.read_text(errors='replace')[-2000:]}",
                  file=sys.stderr)
            ok = False
        collect([stage], keys, expected, outcomes)
    return ok


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("tag", nargs="?", help="build tag under out/build/_units")
    parser.add_argument("--exe", type=Path, help="path to pharos.exe")
    parser.add_argument("--existing", nargs="+", type=Path, metavar="DIR",
                        help="compare existing campaign directories or their parents without a simulation")
    parser.add_argument("--archive", metavar="FILE|REV:PATH",
                        help="reference CSV (default: results/EXP-PAPER/run_hashes.csv in the checkout)")
    parser.add_argument("--mode", choices=("both", *MODES), default="both",
                        help="cell30: Static+EDF/100/NONE, run0: index zero of every cell (default: both)")
    args = parser.parse_args(argv)
    if sum(bool(arg) for arg in (args.tag, args.exe, args.existing)) != 1:
        parser.error("specify one of a build tag, --exe, or --existing")
    if args.tag and (Path(args.tag).name != args.tag or args.tag in (".", "..")):
        parser.error("tag must be a single directory name")
    exe = args.exe
    if args.tag:
        exe = ROOT / "out/build/_units" / args.tag / "win-release/bin/pharos.exe"
    if exe is not None:
        exe = exe.resolve()
        if not exe.is_file():
            parser.error(f"executable not found: {exe}")
    if args.archive is None and not ARCHIVE.is_file():
        parser.error(f"no default archive at {ARCHIVE}; supply --archive FILE or REV:PATH")
    source = args.archive or str(ARCHIVE)
    print(f"Archive: {source}", flush=True)
    try:
        rows = read_archive(source)
        ok = True
        for mode in MODES if args.mode == "both" else (args.mode,):
            wanted = requested_runs(mode)
            expected = expected_rows(rows, mode)
            outcomes = {}
            if args.existing:
                collect(args.existing, wanted, expected, outcomes)
            else:
                out = ROOT / "out"
                out.mkdir(exist_ok=True)
                with tempfile.TemporaryDirectory(prefix="paper-rehash-", dir=out, ignore_cleanup_errors=True) as tmp:
                    if not replay(exe, Path(tmp), mode, wanted, expected, outcomes):
                        ok = False
            if not summarize(mode, wanted, outcomes):
                ok = False
        return 0 if ok else 1
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        print(f"paper_rehash: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
