# SPDX-License-Identifier: MIT
"""App-level policy API checks. Run only against the private test driver and the product CLI."""

import csv
import json
import subprocess
import sys
import tempfile
import tomllib
from collections import Counter
from pathlib import Path

CHECK, DRIVER, PRODUCT = sys.argv[1:]
FIXTURE = Path(__file__).with_name("pattern_scenario.toml")
PATTERN = "ALG-EXT-PATTERN-v1"
EDF = "ALG-EDF-v1"
DM = "ALG-DM-v1"
LIMIT = 1_234_567


def invoke(directory, *args, exe=DRIVER, expected=0):
    result = subprocess.run([exe, *args], cwd=directory, capture_output=True, encoding="utf-8", errors="replace")
    assert result.returncode == expected, (args, result.returncode, result.stdout, result.stderr)
    return result.stdout + result.stderr


def read_csv(path):
    with path.open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))


def run(directory, *args, out="run"):
    invoke(directory, "--run", "scenario.toml", "--out", out, *args)
    path, = (directory / out).rglob("manifest.json")
    invoke(directory, "--check-manifest", str(path.relative_to(directory)))
    manifest = json.loads(path.read_bytes())
    assert manifest["run"]["status"] == "OK", manifest["run"]
    return path.parent, manifest


def settings(plugins, limit=LIMIT):
    return f"[policy]\nplugins = {json.dumps(plugins)}\norder = {json.dumps(plugins[::-1])}\nadmission_defer_max_us = {limit}\n"


def check_hooks(events, evaluations):
    # Reconstruct the unstarted TRACK jobs independently of the plug-in's read view.
    kinds, pending, deadlines = {}, set(), {}
    deferred, rejected, warnings = {}, {}, []
    outcomes, witnesses = Counter(), Counter()
    timeout = None
    hook = None
    for r in events:
        ev, job, track, time = r["event"], r["job_id"], r["track_id"], int(r["t_us"])
        if hook and (hook["time"] != time or ev.startswith("HOOK_") or ev in ("LOOK_START", "PLUGIN_TIMER")):
            hook = None
        if ev == "JOB_REQUEST" and r["tag"] == "TRACK":
            pending.add(job)
            deadlines[job] = int(r["i2"])
        if ev == "LOOK_START":
            kinds[job] = r["tag"]
        if ev in ("LOOK_START", "JOB_DISCARD", "JOB_CANCEL", "JOB_UNSERVED"):
            pending.discard(job)
        if ev == "HOOK_LOOK_COMPLETE":
            hook = {"time": time, "kind": kinds[job], "pending": pending.copy(), "updates": [], "shed": None}
        if ev == "JOB_UPDATE" and hook:
            assert hook["shed"] is None
            assert int(r["i2"]) == deadlines[job] + 1, r
            hook["updates"].append(job)
        if ev == "JOB_UPDATE":
            deadlines[job] = int(r["i2"])
        if ev == "TRACK_SHED":
            assert hook and hook["updates"] and hook["shed"] is None, r
            assert sorted(hook["updates"]) == sorted(hook["pending"]), hook
            hook["shed"] = track
        if ev == "WARNING" and r["code"] == "W-PLG":
            warnings.append((time, r["tag"]))
        if ev != "TRACK_ADMISSION":
            continue
        reason = r["reason"]
        assert r["source"] == "PLUGIN" and r["i1"] == "0" and track
        outcomes[reason] += 1
        if reason == "DEFER":
            assert int(r["i2"]) == time + LIMIT and track not in deferred
            deferred[track] = time
            continue
        assert not r["i2"] and track in deferred
        if reason == "AUTO_ADMIT":
            assert time == deferred[track] + LIMIT
            timeout = (time, "admission_timeout:" + track)
        else:
            assert reason in ("ADMIT", "REJECT") and hook and hook["shed"] and hook["shed"] != track, r
            witnesses[hook["kind"]] += 1
            if reason == "REJECT":
                rejected[track] = time
        del deferred[track]
    assert set(witnesses) == {"TRACK", "INIT", "CONFIRM", "SEARCH"}, witnesses
    assert outcomes["AUTO_ADMIT"] == 1 and outcomes["ADMIT"] and outcomes["REJECT"], outcomes
    assert outcomes["DEFER"] == outcomes["ADMIT"] + outcomes["REJECT"] + 1
    assert not deferred and warnings == [timeout], warnings
    failures = {(r["track_id"], int(r["t_evt_us"])) for r in evaluations
                if r["kind"] == "EVAL_FAIL" and r["cause"] == "F3" and r["sub"] == "REJECT"}
    assert failures == set(rejected.items()), (failures, rejected)
    print(f"Ordered hooks by kind: {dict(witnesses)}; F3 REJECT: {len(failures)}; timeout: {timeout}")
    return outcomes


def pattern(directory):
    assert PATTERN not in invoke(directory, "--list", "plugins", exe=PRODUCT)
    assert PATTERN in invoke(directory, "--list", "plugins")
    (directory / "scenario.toml").write_text(FIXTURE.read_text() + settings([PATTERN]), encoding="utf-8")
    folder, manifest = run(directory, "--set", 'logging.level="L3"')
    assert manifest["run"]["policy_name"] == "Pattern+EDF"
    plugin, = manifest["plugins"]
    assert plugin["interface"] == "POLICY" and plugin["events"] == ["TRACK_CONFIRMED", "LOOK_END"]
    assert plugin["layers"] == ["L1", "L3"] and plugin["order"] == 0
    counts = check_hooks(read_csv(folder / "events.csv"), read_csv(folder / "eval_events.csv"))
    assert manifest["admission"] == {"deferred": counts["DEFER"], "admitted": counts["ADMIT"],
                                     "auto_admitted": 1, "rejected": counts["REJECT"], "ended": 0}

    # The sole confirmed track waits beyond T_end. Product scenario-end bookkeeping counts it.
    single = FIXTURE.parents[3] / "scenarios" / "scn_blair_t1.toml"
    (directory / "scenario.toml").write_bytes(single.read_bytes())
    end, m = run(directory, "--set", f'policy.plugins=["{PATTERN}"]', "--set", 'radar_control.policy_may_change=["SHED","REJECT"]',
                 "--set", "policy.admission_defer_max_us=20000000", "--set", "run.end_us=2000000", out="ended")
    assert m["admission"] == {"deferred": 1, "admitted": 0, "auto_admitted": 0, "rejected": 0, "ended": 1}
    events = read_csv(end / "events.csv")
    offer, = [r for r in events if r["event"] == "TRACK_ADMISSION"]
    assert offer["reason"] == "DEFER" and any(r["event"] == "TRACK_DELETE" and r["reason"] == "SCENARIO_END" and
                                              r["track_id"] == offer["track_id"] for r in events)


def config(directory):
    scenario = directory / "scenario.toml"
    base = FIXTURE.read_text()
    scenario.write_text(base, encoding="utf-8")
    _, legacy = run(directory, out="legacy")
    assert "admission" not in legacy
    assert all(set(p).isdisjoint({"interface", "events", "order"}) for p in legacy["plugins"])
    plugins = [PATTERN, DM]
    policy = settings(plugins, 765_432)
    preset = directory / "presets" / "pattern_config.toml"
    preset.parent.mkdir()
    preset.write_text('[meta]\nkind="PRESET"\nformat_version="1.0"\ntitle="Policy settings"\n' + policy, encoding="utf-8")
    args = []
    for layer in ("scenario", "preset", "cli"):
        text = base
        if layer == "scenario":
            text += policy
        elif layer == "preset":
            text = text.replace('"std_edf_cal_ladder"]', '"std_edf_cal_ladder", "pattern_config"]')
        else:
            args = ["--set", "policy.plugins=" + json.dumps(plugins), "--set", "policy.order=" + json.dumps(plugins[::-1]),
                    "--set", "policy.admission_defer_max_us=765432"]
        scenario.write_text(text, encoding="utf-8")
        folder, manifest = run(directory, *args, out=layer)
        assert manifest["run"]["policy_name"] == "Pattern+DM"
        assert {p["alg_id"]: p["order"] for p in manifest["plugins"]} == {PATTERN: 1, DM: 0}
        owner, = (p for p in manifest["plugins"] if "L3" in p["layers"])
        assert owner["index"] != owner["order"]
        rows = [r for r in read_csv(folder / "events.csv") if r["event"] == "TRACK_ADMISSION"]
        assert rows and all(r["i1"] == str(owner["index"]) for r in rows)
        check_resolved(folder, plugins[::-1], 765_432)
    for invalid in ([PATTERN], [PATTERN, PATTERN], [PATTERN, EDF]):
        output = invoke(directory, "--validate", "scenario.toml", "--set", "policy.plugins=" + json.dumps(plugins),
                        "--set", "policy.order=" + json.dumps(invalid), expected=2)
        assert "CFG_PLUGIN" in output and "policy.order" in output, output
    # Both keys in campaign.set, with neither key inherited from the base. Matching the validation
    # hash checks the resolved values even when a command accepted a file with an ignored field.
    scenario.write_text(base, encoding="utf-8")
    assignments = f'{{key="policy.plugins",value={json.dumps(plugins)}}}, {{key="policy.order",value={json.dumps(plugins[::-1])}}}'
    campaign_file = directory / "set.toml"
    campaign_file.write_text(f"""[meta]
kind = "CAMPAIGN"
format_version = "1.0"
title = "Policy set"
[campaign]
id = "API-CONFIG"
base = "scenario.toml"
cell_kind = "LOOK"
master_seed = 4242
set = [{assignments}, {{key="policy.admission_defer_max_us",value=765432}}]
""", encoding="utf-8")
    reference = invoke(directory, "--validate", "scenario.toml", *args)
    check = invoke(directory, "--validate", "set.toml")

    def config_hash(lines):
        return next(field for field in lines.split() if field.startswith("config_hash="))

    assert config_hash(reference) != "config_hash=-" and config_hash(check) == config_hash(reference), (reference, check)
    print("3 invalid permutations rejected; 4 configuration sources accepted; legacy fields absent")


def check_resolved(directory, order, limit):
    with (directory / "config.resolved.toml").open("rb") as f:
        policy = tomllib.load(f)["policy"]
    assert policy["order"] == order and policy["admission_defer_max_us"] == limit


def campaign(directory):
    (directory / "scenario.toml").write_bytes(FIXTURE.read_bytes())
    # Ten is the minimum number of LOOK runs per cell. Exercise both keys through campaign set-lists.
    campaign_text = '''[meta]
kind = "CAMPAIGN"
format_version = "1.0"
title = "Policy API determinism"
[campaign]
id = "API-PATTERN"
base = "scenario.toml"
master_seed = 4242
cell_kind = "LOOK"
arm_role = "POLICY"
set = [{key="evaluation.stat.runs_look_metric",value=10}, {key="policy.admission_defer_max_us",value=1234567},
       {key="logging.detail_runs_per_cell",value=0}]
[[arm]]
name = "Example"
set = [{key="policy.plugins",value=["ALG-EXT-PATTERN-v1"]},{key="policy.order",value=["ALG-EXT-PATTERN-v1"]}]
[[arm]]
name = "Legacy"
set = [{key="policy.plugins",value=["ALG-EDF-v1"]}]
[[pair]]
hypothesis = "H-PATTERN"
base = "Legacy"
metrics = [1]
'''
    (directory / "campaign.toml").write_text(campaign_text, encoding="utf-8")
    batches, hashes = [], []
    for threads in ("1", "8"):
        out = "workers" + threads
        invoke(directory, "--campaign", "campaign.toml", "--threads", threads, "--out", out)
        batch, = (directory / out).rglob("batch_runs.csv")
        batches.append(batch.parent)
        records = {}
        for p in batch.parent.rglob("manifest.json"):
            m = json.loads(p.read_bytes())
            assert m["run"]["status"] == "OK"
            arm = m["run"]["campaign"]["arm"]
            key = (arm, m["run"]["run_index"])
            assert key not in records
            digest = m["results"]["result_hash"]
            assert len(digest) == 64 and all(c in "0123456789abcdef" for c in digest)
            records[key] = digest
            if arm == "Example":
                assert m["admission"]["deferred"] > 0
                check_resolved(p.parent, [PATTERN], LIMIT)
            else:
                assert "admission" not in m
        assert set(records) == {(a, i) for a in ("Example", "Legacy") for i in range(10)}, records
        hashes.append(records)
    assert hashes[0] == hashes[1]
    for name in ("capacity", "cells", "pairs", "runs", "timeseries"):
        file = f"batch_{name}.csv"
        assert (batches[0] / file).read_bytes() == (batches[1] / file).read_bytes(), file
    print("5/5 batch files byte-identical; 20/20 per-run hashes equal at 1 and 8 threads")


if __name__ == "__main__":
    # A file-sync or indexing service can hold the scratch folder open for a moment after the last run;
    # the checks are complete by then, so a folder that cannot be removed is left behind.
    with tempfile.TemporaryDirectory(prefix="policy_api_", dir=Path.cwd(), ignore_cleanup_errors=True) as temp:
        {"pattern": pattern, "config": config, "campaign": campaign}[CHECK](Path(temp))
