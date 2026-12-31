# SPDX-License-Identifier: MIT
"""Compare paper runs by policy, status and four stream prefixes, or by full hash for older tables."""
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
ARCHIVE = ROOT / "results/EXP-PAPER/stream_hashes.csv"
STREAMS = ("truth", "timeline", "meas", "track")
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


class Result(NamedTuple):
    policy: str
    status: str
    result_hash: str
    streams: dict


class Outcome(NamedTuple):
    verdict: str
    equal_hash: bool | None


def stream_prefixes(streams, source):
    prefixes = {}
    for name in STREAMS:
        entry = streams.get(name) if isinstance(streams, dict) else None
        digest = entry.get("digest") if isinstance(entry, dict) else None
        if not isinstance(digest, str) or not re.fullmatch("[0-9a-f]{64}", digest):
            raise ValueError(f"{source}: results.streams.{name}.digest={digest!r}, expected a SHA-256 digest")
        prefixes[name] = digest[:16]
    return prefixes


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
        prefixes = {}
        if any(name in row for name in STREAMS):
            for name in STREAMS:
                value = row.get(name)
                if not re.fullmatch("[0-9a-f]{16}", value or ""):
                    raise ValueError(f"{key}: {name}={value!r}, expected 16 lowercase hex digits")
                prefixes[name] = value
        digest = row.get("result_hash") or ""
        if row["status"] != "OK" or (not prefixes and not re.fullmatch("[0-9a-f]{64}", digest)):
            raise ValueError(f"invalid reference status or SHA-256: {key}")
        selected[key] = Result(paper_policy(row["policy"]), row["status"], digest, prefixes)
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


def read_result(path, key, compare_streams):
    m = json.loads(path.read_bytes())
    run = m["run"]
    campaign = run["campaign"]
    identity = Run(campaign["id"], int(campaign["cell"]), int(run["run_index"]))
    if identity != key:
        raise ValueError(f"{path}: manifest identifies {identity}, expected {key}")
    results = m["results"] or {}
    streams = {}
    if compare_streams and run["status"] == "OK":
        streams = stream_prefixes(results.get("streams"), path)
    return Result(paper_policy(campaign["arm"]), run["status"], results.get("result_hash", ""), streams)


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
        if key not in expected:
            outcomes[key] = Outcome("missing", None)
            print(f"MISSING reference {key}", flush=True)
            continue
        ref = expected[key]
        actual = read_result(paths[0], key, bool(ref.streams))
        equal_hash = actual.result_hash == ref.result_hash if ref.result_hash else None
        same_data = actual.streams == ref.streams if ref.streams else equal_hash
        match = actual.policy == ref.policy and actual.status == ref.status and same_data
        outcomes[key] = Outcome("matched" if match else "mismatched", equal_hash)
        if not match:
            print(f"DIFF {key}: expected {ref}, got {actual}", flush=True)


def summarize(mode, wanted, outcomes, compare_streams):
    for key in sorted(wanted - outcomes.keys()):
        print(f"MISSING manifest {key}", flush=True)
    matched = sum(value.verdict == "matched" for value in outcomes.values())
    mismatched = sum(value.verdict == "mismatched" for value in outcomes.values())
    missing = len(wanted) - matched - mismatched
    if compare_streams:
        comparisons = [v.equal_hash for v in outcomes.values() if v.equal_hash is not None]
        equal = sum(comparisons)
        print(f"{mode}: result_hash equal={equal} compared={len(comparisons)} (informational)", flush=True)
        if equal < len(comparisons):
            print("From v1.1.0 on, the result hash can differ from the paper archive when an evaluated target "
                  "receives a range-only or angles-only update because NIS_MEAN uses only those components.", flush=True)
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


def replay(exe, stage, mode, wanted, expected, outcomes, threads=8):
    ok = True
    for campaign, filename in CAMPAIGNS.items():
        keys = {key for key in wanted if key.campaign == campaign}
        if not keys:
            continue
        fixture = stage / filename
        if reduced_campaign(ROOT / "campaigns" / filename, fixture, mode) != campaign:
            raise ValueError(f"{filename}: unexpected campaign ID")
        log = fixture.with_suffix(".log")
        print(f"Running {mode} {campaign} (--threads {threads}), log: {log}", flush=True)
        with log.open("wb") as stream:
            proc = start_campaign([exe, "--campaign", fixture, "--out", stage, "--threads", str(threads)], stream)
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
                        help="reference CSV (default: results/EXP-PAPER/stream_hashes.csv). "
                             "Use run_hashes.csv to require full result hashes.")
    parser.add_argument("--threads", type=int, default=8, help="campaign workers, 1 to 256 (default: 8)")
    parser.add_argument("--mode", choices=("both", *MODES), default="both",
                        help="cell30: Static+EDF/100/NONE, run0: index zero of every cell (default: both)")
    args = parser.parse_args(argv)
    if not 1 <= args.threads <= 256:
        parser.error(f"--threads={args.threads}, expected 1 to 256")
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
                    if not replay(exe, Path(tmp), mode, wanted, expected, outcomes, args.threads):
                        ok = False
            if not summarize(mode, wanted, outcomes, any(row.streams for row in expected.values())):
                ok = False
        return 0 if ok else 1
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        print(f"paper_rehash: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
