# SPDX-License-Identifier: MIT
"""Build an extension and compare the evaluator's results for matched run indices."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
from datetime import datetime
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from policy_name import PolicyName, reserved_name

EDF = "ALG-EDF-v1"
METRICS = (
    ("DEADLINE_MISS_FRAC", "Missed track deadlines (%)", 100),
    ("U_NOM_MEAN_FRAC", "Mean nominal load (%)", 100),
    ("FAIL_FRAC", "Targets failed, all causes (%)", 100),
    ("FAIL_F1_FRAC", "Tracks lost (%)", 100),
    ("RMSE_GRID_POS_M", "Grid position RMS error (m)", 1),
)


def run(cmd):
    return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          encoding="utf-8", errors="replace")


def selection(ids):
    return "policy.plugins=[" + ",".join("'" + ident + "'" for ident in ids) + "]"


def build(root, tag, jobs):
    if not (root / "out/_deps/catch2/lib/cmake/Catch2/Catch2Config.cmake").is_file():
        raise ValueError("Catch2 is missing. Complete 'Catch2 (once per clone)' in tools/build/README.md and retry.")
    tree = root / "out/build/_units" / tag / "win-release"
    cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(root / "tools/build/build.ps1"),
           "-Tag", tag, "-NoTest", "-Jobs", str(jobs), "-Incremental"]
    cache = tree / "CMakeCache.txt"
    if (tree / "build.ninja").is_file() and cache.is_file():
        cmd.extend(["-Target", "pharos"])
        # A tag can be configured for the CLI alone. Rebuilding it must preserve
        # that selection when build.ps1 checks its cache for incremental use.
        for line in cache.read_text("utf-8").splitlines():
            if line.startswith("PILOT_UNITS:STRING="):
                cmd.extend(["-Units", line.split("=", 1)[1]])
                break
    else:
        cmd.extend(["-Define", f"Python3_EXECUTABLE={sys.executable},CMAKE_TRY_COMPILE_CONFIGURATION=Release"])
    print(f"Building {tag} ...", flush=True)
    compiled = 0
    with subprocess.Popen(cmd, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as process:
        for raw in process.stdout:
            # Some localized compiler shells pass include traces through the build driver.
            # Keep progress, warnings and errors readable in the terminal.
            if re.match(rb"^[^:\r\n]+:\s*[^:\r\n]+:\s+[A-Za-z]:[\\/]", raw):
                continue
            if b"Building CXX object " in raw or b"Building C object " in raw:
                compiled += 1
            sys.stdout.buffer.write(raw)
            sys.stdout.buffer.flush()
        result = process.wait()
    if result:
        raise ValueError("Build failed. Check the first diagnostic above, the x64 C++ compiler shell and the dependency setup in tools/build/README.md, then retry.")
    print(f"Compiled {compiled} source files.", flush=True)
    exe = tree / "bin/pharos.exe"
    if not exe.is_file():
        raise ValueError(f"Missing {exe}. Check the whole-tree units in tools/build/units.txt and rebuild.")
    return exe


def inventory(root, name, baseline):
    entries = tomllib.loads((root / "registry/alg.toml").read_text("utf-8"))["entry"]
    name = PolicyName.parse(name).existing_folder(entries)
    matched = [e for e in entries if any(p.startswith(f"src/plugins/{name}/") for p in e.get("code", []))]
    if len(matched) != 1:
        raise ValueError(f"No unique registry entry for src/plugins/{name}. Create the policy with new_policy.ps1 or correct its code path.")
    if any(not re.fullmatch(r"ALG-[A-Z0-9]+(?:-[A-Z0-9]+)*-v[0-9]+", x) for x in baseline):
        raise ValueError("Invalid baseline selection. Pass ALG IDs from --list plugins, separated by commas.")
    policy = matched[0]
    layers = {e["id"]: set(e.get("layers", [])) for e in entries}
    unknown = [ident for ident in baseline if ident not in layers]
    if unknown:
        raise ValueError(f"Unknown baseline ID '{unknown[0]}'. Choose a registered ID from --list plugins.")
    candidate = [ident for ident in baseline if layers[ident].isdisjoint(policy["layers"])]
    candidate.append(policy["id"])
    if not any("L1" in layers[ident] for ident in candidate):
        candidate.append(EDF)
    candidate.sort(key=lambda ident: min(layers[ident]))
    return {"baseline": baseline, "candidate": candidate}


def validate(exe, scenario, arms):
    listing = run([exe, "--list", "plugins"])
    if listing.returncode:
        raise ValueError(f"{listing.stdout.strip()}\nPlug-in listing failed. Check the startup diagnostic and rebuild.")
    registered = {line.split()[0] for line in listing.stdout.splitlines() if line.strip()}
    for arm, ids in arms.items():
        for ident in ids:
            if ident not in registered:
                raise ValueError(f"{ident} is absent from --list plugins. Check registry/alg.toml and its registration in cmake/ExtensionPolicies.cmake, then rebuild.")
        validation = run([exe, "--validate", scenario, "--set", selection(ids)])
        if validation.returncode:
            raise ValueError(f"{validation.stdout.strip()}\nValidation failed for {arm}. Correct the scenario or selection above: provide one L1 and at most one policy per layer.")


def one_run(exe, scenario, ids, index, out):
    result = run([exe, "--run", scenario, "--set", selection(ids), "--run-index", str(index), "--out", out])
    done_files = list(out.glob("*/*/DONE"))
    done = {}
    if len(done_files) == 1:
        done = dict(line.split("=", 1) for line in done_files[0].read_text("utf-8").splitlines())
    status = done.get("status", "missing DONE")
    digest = done.get("result_hash", "")
    if result.returncode or status != "OK" or not re.fullmatch("[0-9a-f]{64}", digest):
        action = ("Check the selected policy hooks for an exception or an invalid action, then retry the same index."
                  if status == "ABORT_PLUGIN" else "Check the run diagnostic and output directory, then retry the same index.")
        message = f"Run {index} for {'+'.join(ids)} did not finish OK (exit {result.returncode}, {status}). {action}"
        raise ValueError("\n".join(filter(None, (result.stdout.strip(), message))))
    with (done_files[0].parent / "summary.csv").open(encoding="utf-8", newline="") as stream:
        rows = {r["metric"]: r for r in csv.DictReader(stream) if r["group"] == "ALL"}
    values = []
    for key, _, scale in METRICS:
        if key not in rows:
            raise ValueError(f"Missing {key} in summary.csv. Check the evaluator output and rebuild before retrying.")
        value = rows[key]["value"]
        values.append(float(value) * scale if value else None)
    return digest, values, done_files[0].parent


def grid_terms(folder):
    # CH11 EQ-11-023 and metric 64. In MAINTAINED the population is the common
    # survivors. PRE-FAILURE additionally requires a positive denominator on both sides.
    with (folder / "config.resolved.toml").open("rb") as stream:
        config = tomllib.load(stream)
    maintained = config["evaluation"]["acc"]["sample_set"] == "MAINTAINED"
    with (folder / "targets.csv").open(encoding="utf-8", newline="") as stream:
        terms = {}
        for row in csv.DictReader(stream):
            count = int(row["n_grid"])
            if row["state"] == "EXCLUDED" or (maintained and row["state"] != "CENSORED"):
                continue
            if count or maintained:
                terms[int(row["target_id"])] = float(row["sse_pos_grid_m2"]) / count if count else None
    return terms


def comparison(exe, scenario, arms, runs, stage):
    records = {key: [] for key in arms}
    for index in range(runs):
        grid = {}
        with ThreadPoolExecutor(max_workers=2) as workers:
            pair = {arm: workers.submit(one_run, exe, scenario, ids, index, stage / arm / str(index))
                    for arm, ids in arms.items()}
            for arm, result in pair.items():
                digest, values, folder = result.result()
                records[arm].append(values)
                grid[arm] = grid_terms(folder)
                print(f"{arm} run {index} OK {digest}", flush=True)
        common = sorted(grid["baseline"].keys() & grid["candidate"].keys())
        for arm, terms in grid.items():
            errors = [terms[i] for i in common if terms[i] is not None]
            records[arm][-1][-1] = math.sqrt(sum(errors) / len(errors)) if errors else None
    table = [["Arm"] + [label for _, label, _ in METRICS], ["Baseline"], ["Candidate"], ["Candidate - baseline"]]
    for column, (key, label, _) in enumerate(METRICS):
        pairs = [(b[column], c[column]) for b, c in zip(records["baseline"], records["candidate"])]
        # Use the same denominator for both arm values and the difference. An undefined
        # run metric has no numeric value and does not stand for zero.
        defined = [(b, c) for b, c in pairs if b is not None and c is not None]
        for row, samples in zip(table[1:], ([b for b, c in defined], [c for b, c in defined],
                                            [c - b for b, c in defined])):
            row.append(f"{statistics.fmean(samples):.6g}" if samples else "N/A")
        if len(defined) != runs:
            print(f"{label} uses {len(defined)} of {runs} defined pairs.")
            if key == "DEADLINE_MISS_FRAC":
                for side, arm in enumerate(arms):
                    available = [pair[side] for pair in pairs if pair[side] is not None]
                    missing = runs - len(available)
                    if missing:
                        print(f"{arm} had no tracking jobs eligible for deadline scoring in {missing} of {runs} runs. "
                              "A deadline miss rate needs at least one scored tracking job.")
                    if not defined:
                        table[side + 1][-1] = (f"{statistics.fmean(available):.6g} (unpaired)" if available
                                               else "No scored tracking jobs")
                if not defined:
                    table[3][-1] = "No paired rate"
    print_table(arms, table)
    print("Differences use matched runs. Grid errors use common targets.")


def print_table(arms, table):
    for arm, ids in arms.items():
        print(f"{arm} = {', '.join(ids)}")
    widths = [max(map(len, col)) for col in zip(*table)]
    for row in table:
        print("  ".join(cell.ljust(w) for cell, w in zip(row, widths)).rstrip())
    print("Percentage differences are percentage points.")
    print("Smaller is better for misses, all-cause failures, loss and error. Lower load uses less requested beam time at the same service level.")


def campaign(exe, scenario, arms, runs, seed, stage):
    source = stage / "comparison.toml"
    text = ['[meta]', 'kind = "CAMPAIGN"', 'format_version = "1.0"',
            'title = "Paired policy comparison"', '', '[campaign]', 'id = "TRY-POLICY"',
            'arm_role = "POLICY"', 'cell_kind = "LOOK"', 'run_index_base = 0',
            'base = ' + json.dumps(Path(os.path.relpath(scenario, stage)).as_posix(), ensure_ascii=False), f'master_seed = {seed}',
            f'set = [{{ key = "evaluation.stat.runs_look_metric", value = {runs} }}]']
    for arm, ids in arms.items():
        text.extend(['', '[[arm]]', f'name = "{arm}"',
                     'set = [{ key = "policy.plugins", value = ' + json.dumps(ids) + ' }]'])
    text.extend(['', '[[pair]]', 'hypothesis = "TRY-PAIR"', 'base = "baseline"', 'metrics = [27, 42, 1, 3, 64]'])
    source.write_text("\n".join(text) + "\n", encoding="utf-8")
    for command in ([exe, "--validate", source], [exe, "--campaign", source, "--out", stage, "--threads", "4"]):
        proc = run(command)
        if proc.returncode:
            raise ValueError(f"{proc.stdout.strip()}\nCampaign {command[1]} failed (exit {proc.returncode}). Correct the reported configuration or run error and repeat the comparison.")
    cell_tables = list(stage.rglob("batch_cells.csv"))
    if len(cell_tables) != 1:
        raise ValueError("Campaign produced no unique batch_cells.csv. Check the campaign output and rerun both arms.")
    cells_file = cell_tables[0]
    def read_csv(path):
        with path.open(encoding="utf-8", newline="") as stream:
            return list(csv.DictReader(stream))
    cells = {(r["arm"], r["metric"]): r for r in read_csv(cells_file)
             if r["group"] == "ALL" and r["row_kind"] == "DESC"}
    differences = {r["metric"]: r for r in read_csv(cells_file.with_name("batch_pairs.csv"))}
    table = [["Arm"] + [label for _, label, _ in METRICS], ["Baseline"], ["Candidate"], ["Candidate - baseline"]]
    for key, label, scale in METRICS:
        for index, arm in enumerate(arms, 1):
            row = cells[arm, key]
            if int(row["n_ok"]) != runs or int(row["n_abort"]) or int(row["n_rejected"]):
                raise ValueError(f"Run in {arm} did not finish OK. Check the run diagnostic and retry the same selection.")
            value = row["estimate"]
            table[index].append(f"{float(value) * scale:.6g}" if value else "N/A")
            if key == "DEADLINE_MISS_FRAC" and not value:
                table[index][-1] = "No scored tracking jobs"
                print(f"{arm} had no tracking jobs eligible for deadline scoring. "
                      "A deadline miss rate needs at least one scored tracking job.")
        pair = differences[key]
        value = pair["diff"]
        table[3].append(f"{float(value) * scale:.6g}" if value else "N/A")
        if key == "DEADLINE_MISS_FRAC" and not value:
            table[3][-1] = "No paired rate"
        if pair["comparable"] in ("0", "false"):
            print(f"{label}: evaluator marks this difference ineligible for ranking.")
    print_table(arms, table)
    print("Campaign estimates and paired differences. Paired grid errors use common targets.")


def main(args):
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]*", args.tag) or reserved_name(args.tag):
        raise ValueError("Invalid build tag. Use a non-reserved name with letters, digits, underscores or hyphens.")
    if args.jobs < 1:
        raise ValueError("Build jobs must be a positive integer.")
    if not 1 <= args.runs <= 100000:
        raise ValueError("Invalid run count. Set -Runs to an integer from 1 to 100000.")
    scenario = (Path(args.scenario) if args.scenario else ROOT / "scenarios/scn_load_w2.toml").resolve()
    if not scenario.is_file():
        raise ValueError(f"Scenario file {scenario} does not exist. Pass an existing scenario with -Scenario.")
    baseline = [ident.strip() for arg in args.baseline for ident in arg.split(",")]
    arms = inventory(ROOT, args.name, baseline)
    exe = build(ROOT, args.tag, args.jobs)
    validate(exe, scenario, arms)
    # A LOOK campaign requires ten or more runs and an explicit master seed. If a
    # scenario inherits its seed, let the run resolver apply the scenario's own presets.
    with scenario.open("rb") as stream:
        seed = tomllib.load(stream).get("run", {}).get("master_seed")
    parent = ROOT / "out/try" / PolicyName.parse(args.name).folder
    new_dirs = [d for d in (parent, parent.parent) if not d.exists()]
    parent.mkdir(parents=True, exist_ok=True)
    try:
        with tempfile.TemporaryDirectory(dir=parent, prefix=".pending-") as tmp:
            stage = Path(tmp)
            if args.runs >= 10 and seed is not None and scenario.anchor.lower() == stage.anchor.lower():
                campaign(exe, scenario, arms, args.runs, seed, stage)
            else:
                comparison(exe, scenario, arms, args.runs, stage)
            dest = parent / (datetime.now().strftime("%Y%m%d-%H%M%S") + "-" + stage.name.removeprefix(".pending-"))
            stage.rename(dest)
    except BaseException:
        for directory in new_dirs:
            try:
                directory.rmdir()
            except OSError:
                pass  # A concurrent comparison may already own another output here.
        raise
    print(f"Full output: {dest}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--name", required=True, help="Local policy name, with or without ext_. "
                        "If the policy lacks L1, use a compatible baseline L1 owner or ALG-EDF-v1.")
    parser.add_argument("--baseline", nargs="+", default=[EDF])
    parser.add_argument("--scenario")
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--tag", default="x_try_policy")
    parser.add_argument("--jobs", type=int, default=3, help="Parallel build jobs (default: 3)")
    try:
        main(parser.parse_args())
    except (ValueError, OSError, KeyError, csv.Error) as error:
        sys.exit(str(error) + (" Check the reported file and retry." if not isinstance(error, ValueError) else ""))
