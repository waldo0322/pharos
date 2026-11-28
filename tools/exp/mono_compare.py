# SPDX-License-Identifier: MIT
"""Summarize paired conversion campaigns from CH14 14.5.12.

Run mono_compare.py ROOT --out DIR after the seven fixtures finish. Each CSV
contains CLASS totals (including zeros), OUTCOME counts for reasons observed
in either arm, PAIR comparisons and, for E6, individual FAILURE rows.
E4 outcomes include extensions. Its tests use stage 1. E6 pairs target/run
identities and reports descriptive overlap. Use --smoke for reduced fixtures.
"""
import argparse
from collections import Counter, defaultdict
import csv
import json
import math
from pathlib import Path
import sys
import tomllib

sys.path.insert(0, str(Path(__file__).resolve().parent))
from gate_confirm import CAUSES, mcnemar_one_sided


SIGNAL, CAL = "BLAIR-SIGNAL", "BLAIR-CAL"
RCS = "target[t].rcs_mean_m2"
PERIOD = "alg.edf.aircraft.period_us"
BLOCKS = {"E2": ("E2",), "E3": ("E3",), "E4": ("E4-W0", "E4-W1"),
          "E6": ("E6-W0", "E6-W1"), "E9": ("E9",)}
FIELDS = ("sample block kind settings arm reference tested first_run last_run state cause sub "
          "count pairs reference_failed tested_failed reference_only tested_only both neither p_one_sided run target_id "
          "del_reason spawn_nominal_db").split()
FIXTURES = Path(__file__).resolve().parents[2] / "tests" / "campaigns"


def paired(reference, tested, *, exact=True):
    if not reference or reference.keys() != tested.keys():
        raise ValueError("paired observations must have the same nonempty run/target keys")
    overlap = Counter((a, tested[k]) for k, a in reference.items())
    minus, plus = overlap[True, False], overlap[False, True]
    both = overlap[True, True]
    return dict(pairs=len(reference), reference_failed=minus + both, tested_failed=plus + both,
                reference_only=minus, tested_only=plus,
                both=both, neither=overlap[False, False],
                p_one_sided=mcnemar_one_sided(plus, minus + plus) if exact else "")


def spawn_snr(case):
    radar = case["radar"]
    waveform, stc = radar["waveform"], radar["stc"]
    tau = waveform["tau_e_s"][waveform["id"] - 1]
    result = {}
    for target in case["target"]:
        distance = target["derived"]["spawn_range_m"]
        gain = min(1., (distance / stc["range_m"]) ** stc["exponent"])
        result[target["id"]] = radar["omega0_db"] + 10 * math.log10(
            tau * target["rcs_mean_m2"] * gain / distance**4)
    return result


def read_targets(folder, run):
    if not (folder / "DONE").is_file():
        raise ValueError(f"{folder}: missing DONE")
    targets = {}
    with (folder / "targets.csv").open(encoding="utf-8", newline="") as stream:
        for row in csv.DictReader(stream):
            tid = int(row["target_id"])
            if int(row["run"]) != run or tid in targets:
                raise ValueError(f"{folder}: wrong run or duplicate target {tid}")
            if row["state"] not in ("FAILED", "CENSORED", "EXCLUDED"):
                raise ValueError(f"{folder}: unknown terminal state {row['state']}")
            targets[tid] = row
    if not targets:
        raise ValueError(f"{folder}: empty target table")
    return targets


def check_arm(folder, name, cell, arm, seed, base, expected):
    record = json.loads((folder / "manifest.json").read_text(encoding="utf-8"))
    run = record["run"]
    assigned = run["campaign"]
    variants = [m["variant"] for m in record["models"] if m["id"] == "MDL-RAD-MONOPULSE-v1"]
    if (variants != [arm] or assigned["arm"] != arm or assigned["id"] != name
            or int(assigned["cell"]) != cell or int(run["run_index"]) != base
            or int(run["master_seed"]) != seed or run["status"] != "OK"):
        raise ValueError(f"{folder}: run manifest disagrees with the campaign arm")
    for path, value in expected.items():
        setting = record["config"]["resolved"]
        for part in path.split("."):
            if part == "target[t]":
                target, = [t for t in setting["target"] if t["name"] == "t"]
                setting = target
            else:
                setting = setting[part]
        if setting != value:
            raise ValueError(f"{folder}: resolved {path} differs from the comparison fixture")


def manifest_values(value):
    """CH10 stores configuration integers as decimal strings in the manifest."""
    if isinstance(value, list):
        return [manifest_values(v) for v in value]
    return str(value) if type(value) is int else value


class Sample:
    def __init__(self):
        self.outcomes = Counter()
        self.flags = {}
        self.failures = []

    def collect(self, folder, run, load, expected_targets):
        targets = read_targets(folder, run)
        if expected_targets is not None and len(targets) != expected_targets:
            raise ValueError(f"{folder}: expected {expected_targets} targets, found {len(targets)}")
        snr = {}
        if load and any(r["state"] == "FAILED" for r in targets.values()):
            with (folder / "scenario.resolved.toml").open("rb") as stream:
                snr = spawn_snr(tomllib.load(stream))
        for tid, r in targets.items():
            self.outcomes[r["state"], r["cause"], r["sub"]] += 1
            failed = r["state"] == "FAILED"
            self.flags[run, tid] = failed
            if load and failed:
                self.failures.append(dict(run=run, target_id=tid, cause=r["cause"], sub=r["sub"],
                                          del_reason=r["del_reason"], spawn_nominal_db=snr[tid]))

    def indices(self, lo, hi):
        return {key: value for key, value in self.flags.items() if lo <= key[0] <= hi}


def read_block(root, block, smoke):
    name = "MONO-CMP-" + block
    folder = root / name
    manifest = json.loads((folder / "campaign_manifest.json").read_text(encoding="utf-8"))
    config = manifest["campaign"]
    fixture = FIXTURES / ("mono_cmp_" + block.lower().replace("-", "_") + ".toml")
    load = block.startswith("E6")
    original = tomllib.loads(fixture.read_text(encoding="utf-8"))
    base = int(config["run_index_base"])
    n1 = int(config["runs_per_cell"])
    if (config["id"] != name or base != original["campaign"]["run_index_base"] or
            int(config["master_seed"]) != original["campaign"]["master_seed"] or n1 < 1):
        raise ValueError(f"{folder}: wrong identity, seed, run range or sample size")
    expected_cells = 2 * math.prod(len(axis["values"]) for axis in original.get("axis", []))
    fixed = {s["key"]: s["value"] for s in original["campaign"]["set"]}
    if load:
        fixed["run.end_us"] = 180_000_000
    expected_n1 = fixed.get("evaluation.stat.runs_look_metric", 200)
    if not smoke:
        axes = [{"keys": a["keys"] if "keys" in a else [a["key"]], "values": manifest_values(a["values"])}
                for a in original.get("axis", [])]
        if (config["axes"] != axes or expected_cells != len(manifest["cells"]) or n1 != expected_n1
                or config["cell_kind"] != original["campaign"]["cell_kind"]):
            raise ValueError(f"{folder}: campaign differs from {fixture.name}")
    arms = {arm["name"]: arm["set"] for arm in config["arms"]}
    if arms != {a: [{"key": "models.MDL-RAD-MONOPULSE-v1", "value": a}] for a in (SIGNAL, CAL)}:
        raise ValueError(f"{folder}: incorrect conversion assignments")
    samples = defaultdict(dict)
    seen_cells = set()
    total = 0
    for c in manifest["cells"]:
        cell, arm = int(c["cell"]), c["arm"]
        settings = json.dumps(c["values"], sort_keys=True, separators=(",", ":"))
        if (cell in seen_cells or c["excluded"] or arm not in arms or arm in samples[settings]
                or int(c["n_stage1"]) != n1 or int(c["n_rejected"])):
            raise ValueError(f"{folder}: duplicate, excluded or incomplete cell {cell}")
        seen_cells.add(cell)
        count = n1 + int(c["n_stage2"])
        total += count
        sample = Sample()
        samples[settings][arm] = sample
        cell_folder = folder / f"c{cell:05d}"
        expected = {} if smoke else {**{k: manifest_values(v) for k, v in fixed.items()}, **c["values"]}
        check_arm(cell_folder / f"r{base:05d}", name, cell, arm, int(config["master_seed"]), base, expected)
        # Two extra runs per arm satisfy the campaign minimum. W1 owns those indices.
        end = min(base + count, 8) if block == "E6-W0" else base + count
        expected_targets = (None if smoke else 100) if load else 1
        for run in range(base, end):
            sample.collect(cell_folder / f"r{run:05d}", run, load, expected_targets)
    counts = manifest["counts"]
    if (not samples or int(counts["OK"]) != total or sum(map(int, counts.values())) != total
            or any(set(by_arm) != {CAL, SIGNAL} for by_arm in samples.values())):
        raise ValueError(f"{folder}: missing arm or incomplete campaign")
    return samples, base, base + n1 - 1


def report_block(root, block, smoke):
    samples, first, last = read_block(root, block, smoke)
    load = block.startswith("E6")
    if block == "E6-W0":
        last = min(last, 7)
    rows = []
    for settings, by_arm in sorted(samples.items()):
        meta = dict(block=block, settings=settings)
        for arm, sample in by_arm.items():
            indices = [r for r, _ in sample.flags]
            limits = dict(first_run=min(indices), last_run=max(indices))
            classes = Counter()
            for (state, cause, _), n in sample.outcomes.items():
                if state == "FAILED":
                    classes[cause] += n
            for cause in (*CAUSES, "ALL"):
                count = classes.total() if cause == "ALL" else classes[cause]
                rows.append(dict(meta, kind="CLASS", arm=arm, state="FAILED", cause=cause, sub="",
                                 count=count, **limits))
            for state, cause, sub in sorted(by_arm[SIGNAL].outcomes.keys() | by_arm[CAL].outcomes.keys()):
                rows.append(dict(meta, kind="OUTCOME", arm=arm, state=state, cause=cause, sub=sub,
                                 count=sample.outcomes[state, cause, sub], **limits))
            rows.extend(dict(meta, kind="FAILURE", arm=arm, **row) for row in sample.failures)
        windows = [(first, last)]
        if block == "E9" and first == 0 and last == 1999:
            windows.extend([(0, 199), (200, 1999), (0, 999), (1000, 1999)])
        for lo, hi in windows:
            ref, cal = (by_arm[arm].indices(lo, hi) for arm in (SIGNAL, CAL))
            rows.append(dict(meta, kind="PAIR", reference=SIGNAL, tested=CAL, first_run=lo, last_run=hi,
                             **paired(ref, cal, exact=not load)))
    if block.startswith("E4"):
        by_rcs = {float(json.loads(s)[RCS]): arms for s, arms in samples.items()}
        if set(by_rcs) != {1.7, 17.0}:
            raise ValueError(f"{block}: both declared and tenfold RCS are required")
        for arm in (SIGNAL, CAL):
            a, b = (by_rcs[rcs][arm].indices(first, last) for rcs in (1.7, 17.0))
            rows.append(dict(block=block, kind="PAIR", arm=arm, reference="declared", tested="tenfold",
                             first_run=first, last_run=last, **paired(a, b)))
    return rows


def write_reports(root, out, smoke=False):
    reports = {}
    for experiment, blocks in BLOCKS.items():
        rows = [r for block in blocks for r in report_block(root, block, smoke)]
        if experiment == "E6":
            # Publish the combined estimate as counts over the two disjoint analysis windows.
            pooled = Counter()
            last_run = max(r["last_run"] for r in rows if r["kind"] == "PAIR")
            for row in rows:
                if row["kind"] in ("CLASS", "OUTCOME"):
                    pooled[row["kind"], row["arm"], row["state"], row["cause"], row["sub"]] += row["count"]
            for (kind, arm, state, cause, sub), count in sorted(pooled.items()):
                rows.append(dict(block="E6-ALL", kind=kind, arm=arm, state=state, cause=cause,
                                 sub=sub, count=count, first_run=0, last_run=last_run))
        reports[experiment] = rows
    out.mkdir(parents=True, exist_ok=True)
    for experiment, rows in reports.items():
        with (out / (experiment + ".csv")).open("w", encoding="utf-8", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=FIELDS, lineterminator="\n")
            writer.writeheader()
            writer.writerows(dict(r, sample="smoke" if smoke else "campaign") for r in rows)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--smoke", action="store_true", help="accept reduced fixtures and mark every row as smoke")
    args = parser.parse_args(argv)
    try:
        write_reports(args.root, args.out, args.smoke)
    except (ValueError, KeyError, OSError) as error:
        print(error, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
