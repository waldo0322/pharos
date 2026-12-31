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
from policy_name import PolicyName, config_prefix, reserved_name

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


def build(root, tag, jobs, policies=()):
    if not (root / "out/_deps/catch2/lib/cmake/Catch2/Catch2Config.cmake").is_file():
        raise ValueError("Catch2 is missing. Complete 'Catch2 (once per clone)' in tools/build/README.md and retry.")
    tree = root / "out/build/_units" / tag / "win-release"
    cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(root / "tools/build/build.ps1"),
           "-Tag", tag, "-NoTest", "-Jobs", str(jobs), "-Incremental", "-Target", "pharos"]
    if policies:
        cmd.extend(["-Policies", ";".join(map(str, policies))])
    cache = tree / "CMakeCache.txt"
    if (tree / "build.ninja").is_file() and cache.is_file():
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


def inventory(root, name, baseline, policies=()):
    entries = tomllib.loads((root / "registry/alg.toml").read_text("utf-8"))["entry"]
    for folder in policies:
        entries.extend(tomllib.loads((folder / "registry.toml").read_text("utf-8")).get("entry", []))
    name = PolicyName.parse(name).existing_folder(entries)
    matched = [e for e in entries if any(p.startswith(f"src/plugins/{name}/") for p in e.get("code", []))]
    if len(matched) != 1:
        raise ValueError(f"No unique registry entry for src/plugins/{name}. Check -Policies and the entry's code path.")
    for ident in baseline:
        if not re.fullmatch(r"ALG-[A-Z0-9]+(?:-[A-Z0-9]+)*-v[1-9][0-9]{0,17}", ident):
            raise ValueError(f"Invalid baseline ID '{ident}'. Use ALG IDs from --list plugins with 1 to 18 version digits and no leading zero.")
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
                raise ValueError(f"{ident} is absent from --list plugins. Check the registry entry and sim_add_plugin, then rebuild.")
        validation = run([exe, "--validate", scenario, "--set", selection(ids)])
        if validation.returncode:
            raise ValueError(f"{validation.stdout.strip()}\nValidation failed for {arm}. "
                             "Correct the errors listed above.")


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
        rows = {r["metric"]: r for r in csv.DictReader(stream) if r["group"] == "ALL" or
                (r["metric"], r["group"]) == ("N_JOBS_DISCARDED", "KIND_TRACK")}
    values = []
    for key, _, scale in METRICS:
        if key not in rows:
            raise ValueError(f"Missing {key} in summary.csv. Check the evaluator output and rebuild before retrying.")
        value = rows[key]["value"]
        values.append(float(value) * scale if value else None)
    folder = done_files[0].parent
    return digest, values, folder, rows


def nominal_search(config):
    model = config["models"]["MDL-RRM-SEARCH-v1"]
    if model == "SCHEDULED":
        radar, search = config["radar"], config["search"]
        return search["dwells_per_frame"] * (radar["dwell_time_us"] + radar["beam_switch_us"]) / search["frame_us"]
    if model == "RESERVED":
        search = config["search"]
        return search["block_us"] / search["block_period_us"]
    return 0.0


def l1_owner(folder):
    # Match the recorded role owner in src/app/policy_comparison.hpp. Only layers and events are sets.
    with (folder / "manifest.json").open(encoding="utf-8") as stream:
        manifest = json.load(stream)
    owners = [p for p in manifest["plugins"] if "L1" in p["layers"]]
    if len(owners) != 1 or not owners[0].get("variant"):
        return None
    plugin = owners[0]
    ident = plugin["alg_id"]
    key = config_prefix(ident).split(".")[1]
    resolved = manifest["config"]["resolved"]
    params = resolved.get("alg", {}).get(key, {})
    owner = dict(alg_id=ident, variant=plugin["variant"], layers=sorted(plugin["layers"]), params=params)
    classes = resolved.get("track_class")
    if isinstance(classes, dict):
        dwells = {name: fields["dwells"] for name, fields in classes.items()
                  if isinstance(fields, dict) and "dwells" in fields}
        if dwells:
            owner["dwells"] = dwells
    if "interface" in plugin:
        owner["interface"] = plugin["interface"]
    if "events" in plugin:
        owner["events"] = sorted(plugin["events"])
    return owner


class ArmRanking:
    """Eligibility uses all runs in the arm, including runs without a paired deadline rate."""

    def __init__(self):
        self.nominal = None
        self.owner = None
        self.shares = {38: [], 39: []}
        self.gates = {e: [0, 0] for e in (6, 84, 85, 86)}
        self.discarded = []

    def add(self, folder, config, rows):
        owner = l1_owner(folder)
        if self.nominal is None:
            self.nominal = nominal_search(config)
            self.owner = owner
        elif self.owner != owner:
            self.owner = None
        by_id = {int(row["e"]): row for row in rows.values() if row["e"]}
        for e, samples in self.shares.items():
            value = by_id[e]["value"]
            if value:
                samples.append(float(value))
        if rows.get("N_JOBS_DISCARDED", {}).get("value"):
            self.discarded.append(float(rows["N_JOBS_DISCARDED"]["value"]))
        for e, totals in self.gates.items():
            # A run without eligible targets or jobs contributes zero to both totals.
            totals[0] += float(by_id[e]["a"])
            totals[1] += float(by_id[e]["b"])

    def estimates(self, runs):
        values = {e: a / b if b else None for e, (a, b) in self.gates.items()}
        values["discarded"] = sum(self.discarded) / runs if len(self.discarded) == runs else None
        # Match the cell's run-order binary64 sums at the 99% boundary.
        for e, samples in self.shares.items():
            total = 0.0
            for value in samples:
                total += value
            values[e] = total / len(samples) if samples else None
        return values


def ranking_reasons(key, estimates, nominal, owners):
    """Apply the checks in policy_comparison.hpp to the pair in campaign difference order."""
    pair = ("candidate", "baseline")
    reasons = []
    for arm in pair:
        values, declared = estimates[arm], nominal[arm]
        if declared is not None and declared > 0 and values.get(38) is not None and values.get(39) is not None:
            share = values[38] + values[39]
            if share < 0.99 * declared:
                reasons.append(f"{arm} gave search {share:.6g} of the declared {declared:.6g} (less than 99%).")
    if reasons:
        return reasons

    load = key in ("U_NOM_MEAN_FRAC", "U_NOM_END_FRAC")
    deadline = key == "DEADLINE_MISS_FRAC"
    missing = None
    if deadline:
        if any(owners[arm] is None for arm in pair):
            missing = "A consistent observation request rule (L1) is unavailable."
        elif owners["candidate"] != owners["baseline"]:
            reasons.append("The observation request rules (L1) or their settings differ.")

    gates = []
    if load or deadline:
        gates.append((84, "fraction of postponed deadlines"))
    if deadline:
        gates.append((85, "fraction of jobs canceled by the policy by deadline"))
    if load or deadline:
        gates.append((86, "fraction of deadlines that differ from one revisit interval"))
    if deadline:
        gates.extend([(6, "fraction of targets dropped or rejected (F3)"),
                      ("discarded", "discarded tracking looks per run")])
    for arm in pair:
        if nominal[arm] is None:
            missing = f"{arm} did not record the declared search share."
        for e, what in gates:
            value = estimates[arm].get(e)
            if value is None:
                missing = missing or f"{arm} has no valid value for {what}."
            elif value != 0:
                reasons.append(f"{arm} recorded {what} = {value:.6g} (must be zero).")
    if not reasons:
        return [missing] if missing else []
    reasons.append("Compare tracking occupancy (OCC_TRACK_FRAC)." if load else "Compare all-cause failures (FAIL_FRAC).")
    return reasons


def explain(label, reasons):
    print(f"{label}: evaluator marks this difference ineligible for ranking.")
    for reason in reasons:
        print(f"  {reason}")


def grid_terms(folder, config):
    # CH11 EQ-11-023 and metric 64. In MAINTAINED the population is the common
    # survivors. PRE-FAILURE additionally requires a positive denominator on both sides.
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
    ranking = {key: ArmRanking() for key in arms}
    for index in range(runs):
        grid = {}
        with ThreadPoolExecutor(max_workers=2) as workers:
            pair = {arm: workers.submit(one_run, exe, scenario, ids, index, stage / arm / str(index))
                    for arm, ids in arms.items()}
            for arm, result in pair.items():
                digest, values, folder, rows = result.result()
                records[arm].append(values)
                with (folder / "config.resolved.toml").open("rb") as stream:
                    config = tomllib.load(stream)
                grid[arm] = grid_terms(folder, config)
                ranking[arm].add(folder, config, rows)
                print(f"{arm} run {index} OK {digest}", flush=True)
        common = sorted(grid["baseline"].keys() & grid["candidate"].keys())
        for arm, terms in grid.items():
            errors = [terms[i] for i in common if terms[i] is not None]
            records[arm][-1][-1] = math.sqrt(sum(errors) / len(errors)) if errors else None
    table = [["Arm"] + [label for _, label, _ in METRICS], ["Baseline"], ["Candidate"], ["Candidate - baseline"]]
    estimates = {arm: r.estimates(runs) for arm, r in ranking.items()}
    nominal = {arm: r.nominal for arm, r in ranking.items()}
    owners = {arm: r.owner for arm, r in ranking.items()}
    blocked = set()
    for column, (key, label, _) in enumerate(METRICS):
        reasons = ranking_reasons(key, estimates, nominal, owners)
        if reasons:
            blocked.add(key)
            explain(label, reasons)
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
    print_table(arms, table, blocked)
    print("Differences use matched runs. Grid errors use common targets.")


def print_table(arms, table, blocked):
    for arm, ids in arms.items():
        print(f"{arm} = {', '.join(ids)}")
    widths = [max(map(len, col)) for col in zip(*table)]
    for row in table:
        print("  ".join(cell.ljust(w) for cell, w in zip(row, widths)).rstrip())
    print("Percentage differences are percentage points.")
    if "FAIL_FRAC" in blocked:
        print("Do not rank these runs. Use RESERVED search for an overload comparison.")
        return
    if "DEADLINE_MISS_FRAC" in blocked:
        print("Smaller is better for all-cause failures, loss and error.")
    else:
        print("Smaller is better for misses, all-cause failures, loss and error.")
    if "U_NOM_MEAN_FRAC" not in blocked:
        print("Lower load uses less requested beam time at the same service level.")


def campaign_failure(stage, message):
    # Run folders sort by cell and run index. A partial campaign may lack a readable manifest.
    for path in sorted(stage.glob("TRY-POLICY/c*/r*/manifest.json")):
        try:
            manifest = json.loads(path.read_text("utf-8"))
            record = manifest["run"]
            if record["status"] == "OK":
                continue
            arm = record["campaign"]["arm"]
            detail = f"{record['status']} arm={arm} run_index={record['run_index']}"
            stop = record.get("stop")
            if isinstance(stop, dict):
                rule, text = stop.get("rule") or "", stop.get("message") or ""
                if not text.startswith(rule):
                    text = f"{rule}: {text}" if text else rule
                detail += f" {stop.get('code') or '-'} t_us={stop.get('t_us', '-')} {text}"
            elif stop is None:
                for entry in manifest.get("validation", []):
                    if isinstance(entry, dict) and entry.get("severity") == "ERROR":
                        detail += f" {entry['message']}"
                        break
        except (OSError, ValueError, KeyError, TypeError):
            continue
        # A campaign that reads all its runs reports this one itself.
        if detail in message:
            return ValueError(message)
        return ValueError(f"{message}\n{detail} {path.parent.relative_to(stage).as_posix()}")
    return ValueError(message)


def cell_l1_owner(folder, runs):
    owner = l1_owner(folder / "r00000")
    for index in range(1, runs):
        if owner is None or l1_owner(folder / f"r{index:05d}") != owner:
            return None
    return owner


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
            raise campaign_failure(stage, f"{proc.stdout.strip()}\nCampaign {command[1]} failed (exit {proc.returncode}). "
                                   "Correct the reported configuration or run error and repeat the comparison.")
    cell_tables = list(stage.rglob("batch_cells.csv"))
    if len(cell_tables) != 1:
        raise campaign_failure(stage, "Campaign produced no unique batch_cells.csv. Check the campaign output and rerun both arms.")
    cells_file = cell_tables[0]
    def read_csv(path):
        with path.open(encoding="utf-8", newline="") as stream:
            return list(csv.DictReader(stream))
    cells = {}
    estimates = {arm: {} for arm in arms}
    nominal = dict.fromkeys(arms, 0.0)
    owners = dict.fromkeys(arms)
    for row in read_csv(cells_file):
        if row["row_kind"] != "DESC":
            continue
        arm = row["arm"]
        if row["group"] == "ALL":
            cells[arm, row["metric"]] = row
            if not row.get("e"):
                continue
            field = int(row["e"])
        elif (row["metric"], row["group"]) == ("N_JOBS_DISCARDED", "KIND_TRACK"):
            field = "discarded"
        else:
            continue
        estimates[arm][field] = float(row["estimate"]) if row["estimate"] else None
        if field == 38 and row["search_share_low"] == "1":
            config = cells_file.parent / f"c{int(row['cell']):05d}/r00000/config.resolved.toml"
            with config.open("rb") as stream:
                nominal[arm] = nominal_search(tomllib.load(stream))
    blocked = set()
    differences = {r["metric"]: r for r in read_csv(cells_file.with_name("batch_pairs.csv"))}
    table = [["Arm"] + [label for _, label, _ in METRICS], ["Baseline"], ["Candidate"], ["Candidate - baseline"]]
    for key, label, scale in METRICS:
        for index, arm in enumerate(arms, 1):
            row = cells[arm, key]
            if int(row["n_ok"]) != runs or int(row["n_abort"]) or int(row["n_rejected"]):
                raise campaign_failure(stage, f"Run in {arm} did not finish OK. Check the run diagnostic and retry the same selection.")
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
        if key == "DEADLINE_MISS_FRAC" and not any(cells[arm, key]["search_share_low"] == "1" for arm in arms):
            for arm in arms:
                folder = cells_file.parent / f"c{int(cells[arm, key]['cell']):05d}"
                owners[arm] = cell_l1_owner(folder, runs)
        reasons = ranking_reasons(key, estimates, nominal, owners)
        if pair["comparable"] in ("0", "false") and not reasons:
            reasons.append("The campaign ruled out ranking. See the cell checks in README.txt.")
        if reasons:
            blocked.add(key)
            explain(label, reasons)
    print_table(arms, table, blocked)
    print("Campaign estimates and paired differences. Paired grid errors use common targets.")


def keep_trial(stage, failed):
    suffix = stage.name.removeprefix(".pending-")
    name = datetime.now().strftime("%Y%m%d-%H%M%S") + ("-failed-" if failed else "-") + suffix
    try:
        return stage.rename(stage.with_name(name))
    except OSError:
        return stage  # Another process may be holding the folder open.


def discard_empty_trial(stage):
    try:
        stage.rmdir()
        return True
    except OSError:
        pass
    # A direct run can create its --out folder before it writes a file.
    folders = []
    for folder, _, files in os.walk(stage):
        if files:
            return False
        folders.append(Path(folder))
    try:
        for folder in reversed(folders):
            folder.rmdir()
    except OSError:
        return False
    return bool(folders)


def main(args):
    if not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]*", args.tag) or reserved_name(args.tag):
        raise ValueError("Invalid build tag. Use a non-reserved name that starts with a letter or digit and contains only letters, digits, underscores or hyphens.")
    if args.jobs < 1:
        raise ValueError("Build jobs must be a positive integer.")
    if not 1 <= args.runs <= 100000:
        raise ValueError("Invalid run count. Set -Runs to an integer from 1 to 100000.")
    scenario = (Path(args.scenario) if args.scenario else ROOT / "scenarios/scn_load_w2.toml").resolve()
    if not scenario.is_file():
        raise ValueError(f"Scenario file {scenario} does not exist. Pass an existing scenario with -Scenario.")
    baseline = [ident.strip() for arg in args.baseline for ident in arg.split(",")]
    policies = [Path(p).resolve() for p in args.policies.split(";")] if args.policies else []
    arms = inventory(ROOT, args.name, baseline, policies)
    exe = build(ROOT, args.tag, args.jobs, policies)
    validate(exe, scenario, arms)
    # A LOOK campaign requires ten or more runs and an explicit master seed. If a
    # scenario inherits its seed, let the run resolver apply the scenario's own presets.
    with scenario.open("rb") as stream:
        seed = tomllib.load(stream).get("run", {}).get("master_seed")
    parent = ROOT / "out/try" / PolicyName.parse(args.name).folder
    new_dirs = [d for d in (parent, parent.parent) if not d.exists()]
    stage = None
    try:
        parent.mkdir(parents=True, exist_ok=True)
        stage = Path(tempfile.mkdtemp(dir=parent, prefix=".pending-"))
        if args.runs >= 10 and seed is not None and scenario.anchor.lower() == stage.anchor.lower():
            campaign(exe, scenario, arms, args.runs, seed, stage)
        else:
            comparison(exe, scenario, arms, args.runs, stage)
    except BaseException as error:
        if stage is None or discard_empty_trial(stage):
            for directory in new_dirs:
                try:
                    directory.rmdir()
                except OSError:
                    pass  # A concurrent comparison may already own another output here.
        else:
            failed = keep_trial(stage, failed=True)
            print(f"Failed trial output: {failed}", file=sys.stderr, flush=True)
            if isinstance(error, ValueError) and str(stage) in str(error):
                raise ValueError(str(error).replace(str(stage), str(failed))) from None
        raise
    dest = keep_trial(stage, failed=False)
    try:
        print(f"Full output: {dest}")
    except UnicodeEncodeError:
        print(f"Full output: {dest}", file=sys.stderr)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--name", required=True, help="Local policy name, with or without ext_. "
                        "If the policy lacks L1, use a compatible baseline L1 owner or ALG-EDF-v1.")
    parser.add_argument("--baseline", nargs="+", default=[EDF])
    parser.add_argument("--scenario")
    parser.add_argument("--policies", help="Policy folders separated by semicolons.")
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--tag", default="x_try_policy")
    parser.add_argument("--jobs", type=int, default=3, help="Parallel build jobs (default: 3)")
    try:
        main(parser.parse_args())
    except KeyboardInterrupt:
        sys.exit("Trial interrupted.")
    except (ValueError, OSError, KeyError, csv.Error) as error:
        sys.exit(str(error) + (" Check the reported file and retry." if not isinstance(error, ValueError) else ""))
