# SPDX-License-Identifier: MIT
"""Exercise both the executable and the public policy authoring command."""
import contextlib
import hashlib
import io
import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import re
import subprocess
import sys
import tempfile
import tomllib
from types import SimpleNamespace
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/plugin"))
import try_policy
from try_policy import EDF, inventory as policy_arms, one_run, validate
from new_policy import edit_block
from policy_folders import identity, prepare


def inventory(tree):
    return {p.relative_to(tree).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for leaf in ("src", "cmake", "registry", "docs", "schemas", "tools")
            for p in (tree / leaf).rglob("*") if p.is_file()}


def author(tree, args, expected=None, shell=False):
    before = inventory(tree) if expected else {}
    root_entries = set(tree.iterdir()) if expected else set()
    if shell:
        cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", tree / "tools/plugin/new_policy.ps1", *args]
    else:
        options = {"-Name": "add", "-Remove": "remove", "-From": "--from", "-Id": "--id",
                   "-Layers": "--layers", "-Roles": "--roles", "-Policies": "--policies"}
        cmd = [sys.executable, "-I", "-B", tree / "tools/plugin/new_policy.py", *(options.get(a, a) for a in args)]
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace")
    print(" ".join(args), "exit", proc.returncode, proc.stdout.strip(), flush=True)
    if expected:
        assert proc.returncode != 0 and expected in proc.stdout, proc.stdout
        assert inventory(tree) == before, "A refusal changed files"
        assert set(tree.iterdir()) == root_entries, "A refusal left a temporary directory"
    else:
        assert proc.returncode == 0, proc.stdout


def check_public_layouts(tree):
    guide = {"user_guide.md": b"# User guide\n"}
    chapters = {"spec/08_resource_management.md": b"# Resource management\nExample: TST-ALG-901\n",
                "spec/B_glossary.md": b"# Glossary\n"}
    guides = {**guide, "model_guide.md": b"# Model guide\n", "policy_guide.md": b"# Policy guide\n",
              "validation.md": b"# Validation\n"}
    reference = None
    for layout in ({}, guide, chapters, {**guides, **chapters}, {"policy_guide.md": b"Example: TST-ALG-901\n"}):
        docs = tree / "docs"
        for name, data in layout.items():
            path = docs / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        before = inventory(tree)
        author(tree, ["-Name", "layout"])
        after = inventory(tree)
        docs_before = {name: digest for name, digest in before.items() if name.startswith("docs/")}
        if reference is None:
            reference = after
            entry = tomllib.loads((tree / "registry/alg.toml").read_text("utf-8"))["entry"][-1]
            assert entry["id"] == "ALG-EXT-LAYOUT-v1" and entry["validation"]["tst"] == ["TST-ALG-901"]
        assert after == {**reference, **docs_before}, f"Policy files or docs differ for {list(layout)}"
        author(tree, ["-Remove", "layout"])
        assert inventory(tree) == before, f"Removal changes files for {list(layout)}"
        if layout:
            shutil.rmtree(docs)


def check_trial(tree):
    arms = {"baseline": [EDF], "candidate": [EDF, "ALG-EXT-CLASSFP-v1"]}
    labels = [label for _, label, _ in try_policy.METRICS]
    note = ": evaluator marks this difference ineligible for ranking."
    mismatch = "The observation request rules (L1) or their settings differ."
    unavailable = "A consistent observation request rule (L1) is unavailable."
    failures = "Compare all-cause failures (FAIL_FRAC)."
    low_search = "candidate gave search 0.197 of the declared 0.2 (less than 99%)."
    missing = "baseline has no valid value for fraction of postponed deadlines."

    def reasons(text, label):
        lines = text.splitlines()
        result = []
        for line in lines[lines.index(label + note) + 1:]:
            if not line.startswith("  "):
                break
            result.append(line.strip())
        return result

    def write_owner(folder, run):
        plugin = dict(alg_id=EDF, layers=["L1"], variant="STATIC")
        plugin.update(run.get("plugin", {}))
        resolved = {"alg": {"edf": {"k": run.get("k", [1, 2])}}}
        if "track_class" in run:
            resolved["track_class"] = run["track_class"]
        manifest = {"plugins": [plugin], "config": {"resolved": resolved}}
        (folder / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")

    def trial(baseline, candidate, model="SCHEDULED", expected="", deadlines=None):
        def run(cmd):
            out = cmd[-1]
            run = {"baseline": baseline, "candidate": candidate}[out.parent.name][int(out.name)]
            folder = out / "scenario/run"
            folder.mkdir(parents=True, exist_ok=True)
            (folder / "DONE").write_text("status=OK\nresult_hash=" + "a" * 64 + "\n", encoding="utf-8")
            (folder / "config.resolved.toml").write_text(
                f'models.MDL-RRM-SEARCH-v1 = "{model}"\nevaluation.acc.sample_set = "MAINTAINED"\n'
                'radar.dwell_time_us = 900\nradar.beam_switch_us = 100\nsearch.dwells_per_frame = 2\n'
                'search.frame_us = 10000\nsearch.block_us = 500\nsearch.block_period_us = 1000\n', encoding="utf-8")
            write_owner(folder, run)
            (folder / "targets.csv").write_text("target_id,state,n_grid,sse_pos_grid_m2\n1,CENSORED,1,1\n", encoding="utf-8")
            jobs = run.get("jobs", 10)
            rows = ["e,metric,group,a,b,value"]
            for e, (key, _, _) in zip((27, 42, 1, 3, 64), try_policy.METRICS):
                value = "" if e == 27 and not jobs else "0"
                rows.append(f"{e},{key},ALL,,,{value}")
            rows += [f"38,OCC_SEARCH_FRAC,ALL,,,{run.get('search', 0.2)}",
                     f"39,OCC_RESERVED_FRAC,ALL,,,{run.get('reserved', 0)}"]
            rows += [f"6,FAIL_F3_FRAC,ALL,{run.get('f3', 0)},100,{run.get('f3', 0)/100}",
                     f",N_JOBS_DISCARDED,KIND_TRACK,,,{run.get('discarded', 0)}",
                     ",N_JOBS_DISCARDED,KIND_SEARCH,,,2"]
            for e, key in enumerate(("DEADLINE_POSTPONED", "CANCEL_BEFORE_DEADLINE", "DEADLINE_NONIMPLICIT"), 84):
                count = int(run.get("gate") == e)
                value = count / jobs if jobs else ""
                rows.append(f"{e},{key}_FRAC,ALL,{count},{jobs},{value}")
            (folder / "summary.csv").write_text("\n".join(rows) + "\n", encoding="utf-8")
            return subprocess.CompletedProcess(cmd, 0, "")

        output = io.StringIO()
        with patch.object(try_policy, "run", run), contextlib.redirect_stdout(output):
            try_policy.comparison("pharos", "scenario", arms, len(baseline), tree)
        text = output.getvalue()
        assert expected in text, text
        if deadlines is not None:
            assert reasons(text, labels[0]) == deadlines, text
        blocked = [line.removesuffix(note) for line in text.splitlines() if line.endswith(note)]
        if labels[0] in blocked:
            assert "better for misses" not in text
        if labels[1] in blocked:
            assert "Lower load uses less" not in text
        return blocked

    for e, reason in ((84, "postponed deadlines"), (85, "canceled by the policy by deadline"),
                      (86, "differ from one revisit interval")):
        assert trial([{}], [{"gate": e}], expected=reason+" = 0.1") == labels[:1 if e == 85 else 2]
    assert trial([{}], [{"f3": 1}], expected="dropped or rejected (F3) = 0.01") == labels[:1]
    assert trial([{}], [{"discarded": 1}], expected="discarded tracking looks per run = 1 (must be zero).") == labels[:1]
    assert trial([{}, {"discarded": 1}], [{}, {}], expected="discarded tracking looks per run = 0.5 (must be zero).") == labels[:1]
    for field in ({"variant": "DYNAMIC"}, {"alg_id": "ALG-VKB-v1"}, {"layers": ["L1", "L3"]},
                  {"interface": "IPolicy"}, {"events": ["FRAME"]}):
        assert trial([{}], [{"plugin": field}]) == labels[:1]
    assert trial([{"plugin": {"layers": ["L1", "L3"], "events": ["TIMER", "FRAME"]}}],
                 [{"plugin": {"layers": ["L3", "L1"], "events": ["FRAME", "TIMER"]}}]) == []
    counts = {"track_class": {"aircraft": {"dwells": "2"}, "other": {"dwells": "3"}}}
    weighted = {"track_class": {"other": {"dwells": "3"}, "aircraft": {"dwells": "2", "weight": 2}}}
    assert trial([counts], [weighted]) == []
    weighted["track_class"]["other"]["dwells"] = "4"
    assert trial([counts], [weighted], deadlines=[mismatch, failures]) == labels[:1]
    assert trial([{}], [{"track_class": {"aircraft": {"weight": 2}}}]) == []
    assert trial([{}, {}], [{}, {"k": [2, 1]}], deadlines=[unavailable]) == labels[:1]
    assert trial([{"jobs": 0}], [{}], deadlines=[missing]) == labels[:2]
    assert trial([{"jobs": 0}], [{"k": [2, 1]}], deadlines=[mismatch, failures]) == labels[:2]
    assert trial([{"gate": 85}], [{"k": [2, 1], "search": 0.197}], deadlines=[low_search]) == labels
    canceled = "candidate recorded fraction of jobs canceled by the policy by deadline = 0.1 (must be zero)."
    assert trial([{"jobs": 0}], [{"gate": 85}], deadlines=[canceled, failures]) == labels[:2]
    assert trial([{}, {}], [{"jobs": 0}, {}]) == []
    assert trial([{}], [{"search": 0.197}], expected="candidate gave search 0.197 of the declared 0.2") == labels
    assert trial([{"search": 0.198}], [{}]) == []
    assert trial([{}, {}], [{"search": 0}, {"search": 0.4}]) == []
    assert trial([{"reserved": 0.29}], [{"reserved": 0.3}], "RESERVED") == labels
    assert trial([{"reserved": 0.3}], [{"reserved": 0.3}], "RESERVED") == []
    assert trial([{"search": 0}], [{"search": 0}], "NONE") == []
    def batch(gate=None, value=0, low=False, legacy=False, different=False, inconsistent=False):
        stage = tree / "batch"
        stage.mkdir(exist_ok=True)
        heading = "cell,arm,metric,e,group,row_kind,n_ok,n_abort,n_rejected,estimate,search_share_low"
        rows = [heading]
        pairs = ["metric,diff,comparable"]
        for cell, arm in enumerate(arms):
            for index in range(10):
                folder = stage / f"c{cell:05d}/r{index:05d}"
                folder.mkdir(parents=True, exist_ok=True)
                changed = cell and (different or (inconsistent and index == 9))
                write_owner(folder, {"k": [2, 1]} if changed else {})
            for key, _, _ in try_policy.METRICS:
                blocked = low or (gate is not None and (key == "DEADLINE_MISS_FRAC" or
                                               (key == "U_NOM_MEAN_FRAC" and gate in (84, 86))))
                blocked |= key == "DEADLINE_MISS_FRAC" and (different or inconsistent)
                if cell:
                    pairs.append(f"{key},0,{int(legacy or not blocked)}")
                rows.append(f"{cell},{arm},{key},,ALL,DESC,10,0,0,0,{int(low and cell)}")
            for e in (6, 38, 39, 84, 85, 86, "discarded"):
                count = e == "discarded"
                metric, group = ("N_JOBS_DISCARDED", "KIND_TRACK") if count else (f"m{e}", "ALL")
                x = value if cell and gate == e else (0.197 if low and cell else 0.198) if e == 38 else 0
                rows.append(f"{cell},{arm},{metric},{'' if count else e},{group},DESC,10,0,0,{x},{int(low and cell)}")
        folder = stage / "c00001/r00000"
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "config.resolved.toml").write_text(
            'models.MDL-RRM-SEARCH-v1 = "SCHEDULED"\nradar.dwell_time_us = 1000\nradar.beam_switch_us = 0\n'
            'search.dwells_per_frame = 2\nsearch.frame_us = 10000\n', encoding="utf-8")
        (stage / "batch_cells.csv").write_text("\n".join(rows), encoding="utf-8")
        (stage / "batch_pairs.csv").write_text("\n".join(pairs), encoding="utf-8")
        output = io.StringIO()
        with patch.object(try_policy, "run", return_value=subprocess.CompletedProcess([], 0)), contextlib.redirect_stdout(output):
            try_policy.campaign("pharos", tree/"scenario.toml", arms, 10, 123, stage)
        return output.getvalue()

    assert "ineligible" not in batch()
    for gate, value, reason in ((84, 0.1, "postponed deadlines"), (86, 0.1, "differ from one revisit interval"),
                                (6, 0.01, "dropped or rejected (F3)"), ("discarded", 0.1, "discarded tracking looks per run")):
        text = batch(gate, value)
        assert text.count("ineligible") == (2 if gate in (84, 86) else 1)
        assert f"{reason} = {value}" in text and "better for misses" not in text
        assert ("OCC_TRACK_FRAC" if gate in (84, 86) else "FAIL_FRAC") in text
    assert "discarded tracking looks per run = 0.1" in batch("discarded", 0.1, legacy=True)
    text = batch(low=True)
    assert text.count("ineligible") == len(labels) and "search 0.197 of the declared 0.2" in text and "better" not in text
    text = batch(84, "", different=True)
    assert reasons(text, labels[0]) == [mismatch, failures], text
    assert reasons(text, labels[1]) == ["candidate has no valid value for fraction of postponed deadlines."], text
    assert reasons(batch(85, 0.1, different=True), labels[0]) == [mismatch, canceled, failures]
    assert reasons(batch(85, 0.1, low=True, different=True), labels[0]) == [low_search]
    assert reasons(batch(84, "", inconsistent=True), labels[0]) == [unavailable]

    for tag in ("_test", "-test"):
        try:
            try_policy.main(SimpleNamespace(tag=tag))
        except ValueError as error:
            assert "starts with a letter or digit" in str(error)
        else:
            raise AssertionError(f"Accepted build tag {tag}")


def check_build(tree):
    """A trial builds pharos alone, also when it creates the build tree. A present tree keeps its units."""
    catch2 = tree / "out/_deps/catch2/lib/cmake/Catch2/Catch2Config.cmake"
    folder = tree / "out/build/_units/trial/win-release"
    for path in (catch2, folder / "bin/pharos.exe"):
        path.parent.mkdir(parents=True)
        path.touch()
    start, commands = subprocess.Popen, []

    def record(cmd, **options):
        commands.append(cmd)
        return start([sys.executable, "-I", "-c", ""], **options)

    def build(policies=()):
        with patch.object(subprocess, "Popen", record), contextlib.redirect_stdout(io.StringIO()):
            assert try_policy.build(tree, "trial", 2, policies) == folder / "bin/pharos.exe"
        return commands.pop()

    def value(cmd, option):
        return cmd[cmd.index(option) + 1]

    first = build()
    assert value(first, "-Target") == "pharos" and "-Define" in first and "-Units" not in first
    (folder / "build.ninja").touch()
    (folder / "CMakeCache.txt").write_text("PILOT_UNITS:STRING=base;num\n", encoding="utf-8")
    again = build()
    assert value(again, "-Target") == "pharos" and value(again, "-Units") == "base;num" and "-Define" not in again
    assert "-Policies" not in again
    assert value(build(["one folder", "two"]), "-Policies") == "one folder;two"


def check_refused_arm():
    """The program names the error of an arm. The script adds the arm, not a cause of its own."""
    error = "E-CFG CFG_RANGE command-line run.end_us = 0: outside [1, 9007199254740991]"

    def run(cmd):
        return subprocess.CompletedProcess(cmd, *((0, EDF) if cmd[1] == "--list" else (2, error + "\n")))

    with patch.object(try_policy, "run", run):
        try:
            validate("pharos", "scenario", {"candidate": [EDF]})
        except ValueError as refused:
            assert str(refused) == error + "\nValidation failed for candidate. Correct the errors listed above."
        else:
            raise AssertionError("Accepted a refused arm")


def check_failed_trials(tree):
    scenario = tree / "trial.toml"
    scenario.write_text("run.master_seed = 123\n", encoding="utf-8")
    stub = tree / "stub.py"
    stub.write_text(r'''
import json
from pathlib import Path
import sys
mode, command = sys.argv[1:3]
if command == "--list":
    print("ALG-EDF-v1\nALG-EXT-CLASSFP-v1")
elif command == "--run":
    if mode in ("empty", "empty_out"):
        if mode == "empty_out":
            Path(sys.argv[-1]).mkdir(parents=True)
        print("E-IO OUTPUT_ROOT", file=sys.stderr)
        sys.exit(3)
    folder = Path(sys.argv[sys.argv.index("--out") + 1]) / "scenario/run"
    folder.mkdir(parents=True)
    (folder / "DONE").write_text("status=ABORT_PLUGIN\n", encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    print("ABORT_PLUGIN t_us=1234 PLUGIN_EXCEPTION: decision failed", folder, file=sys.stderr)
    sys.exit(3)
elif command == "--campaign":
    out = Path(sys.argv[sys.argv.index("--out") + 1]) / "TRY-POLICY"
    if mode != "missing":
        for index in (2, 1, 0):
            folder = out / "c00001" / f"r{index:05d}"
            folder.mkdir(parents=True)
            stop = dict(t_us="2345", code="E-PLG", rule="PLUGIN_ERROR", message=f"PLUGIN_ERROR: refused action {index}")
            if mode == "schema":  # the message of this rule is the path alone
                stop = dict(t_us="-1", code="E-IO", rule="MANIFEST_SCHEMA", message=f"/build/exe_sha256/{index}")
            run = dict(status="ABORT_PLUGIN" if index else "OK", campaign=dict(arm="candidate"),
                       run_index=index, stop=stop if index else None)
            validation = []
            if mode == "rejected" and index:
                run.update(status="REJECTED", stop=None)
                validation = [dict(severity="WARNING", message="earlier warning"),
                              dict(severity="ERROR", message=f"E-CFG SCN_REDRAW_LIMIT target g-{index} refused"),
                              dict(severity="ERROR", message="later error")]
            (folder / "manifest.json").write_text(json.dumps({"run": run, "validation": validation}), encoding="utf-8")
    if mode == "counts":
        (out / "batch_cells.csv").write_text("arm,metric,group,row_kind,n_ok,n_abort,n_rejected,estimate\n"
            "baseline,DEADLINE_MISS_FRAC,ALL,DESC,10,0,0,0\n"
            "candidate,DEADLINE_MISS_FRAC,ALL,DESC,8,2,0,\n", encoding="utf-8")
        (out / "batch_pairs.csv").write_text("metric,diff\n", encoding="utf-8")
    elif mode == "rejected":
        print("campaign OK=18 REJECTED=2", file=sys.stderr)
        sys.exit(2)
    else:
        print("campaign OK=18 ABORT_PLUGIN=2", file=sys.stderr)
        if mode == "named":
            print("ABORT_PLUGIN arm=candidate run_index=1 E-PLG t_us=2345 PLUGIN_ERROR: refused action 1",
                  out / "c00001/r00001", file=sys.stderr)
        sys.exit(3)
''', encoding="utf-8")
    execute = try_policy.run
    args = SimpleNamespace(name="classfp", baseline=[EDF], scenario=scenario, tag="trial", jobs=1, runs=1, policies="")
    for mode in ("empty", "empty_out", "single", "campaign", "named", "schema", "rejected", "counts", "missing",
                 "locked"):
        def run(cmd):
            return execute([sys.executable, "-I", "-B", stub, mode, *cmd[1:]])

        args.runs = 1 if mode in ("empty", "empty_out", "single") else 10
        output, errors = io.StringIO(), io.StringIO()
        lock = patch.object(Path, "rename", side_effect=PermissionError) if mode == "locked" else contextlib.nullcontext()
        with patch.object(try_policy, "ROOT", tree), patch.object(try_policy, "build", return_value="pharos"), \
                patch.object(try_policy, "run", run), contextlib.redirect_stdout(output), \
                contextlib.redirect_stderr(errors), lock:
            try:
                try_policy.main(args)
            except ValueError as error:
                message = str(error)
            else:
                raise AssertionError(f"Accepted a failed {mode} trial")
        assert not output.getvalue()
        if mode in ("empty", "empty_out"):
            assert "E-IO OUTPUT_ROOT" in message and "exit 3" in message
            assert not errors.getvalue() and not (tree / "out/try").exists()
            continue
        assert errors.getvalue().startswith("Failed trial output: ")
        path = Path(errors.getvalue().strip().removeprefix("Failed trial output: "))
        assert path.is_dir() and path.parent == tree / "out/try/ext_classfp"
        assert path.name.startswith(".pending-") if mode == "locked" else "-failed-" in path.name
        if mode == "single":
            assert "t_us=1234 PLUGIN_EXCEPTION: decision failed" in message and "exit 3" in message
            folder = Path(message.splitlines()[0].split("decision failed ")[1])
            assert folder == path / "baseline/0/scenario/run" and (folder / "DONE").is_file()
        elif mode == "rejected":
            assert "campaign OK=18 REJECTED=2" in message and "exit 2" in message
            assert ("REJECTED arm=candidate run_index=1 E-CFG SCN_REDRAW_LIMIT target g-1 refused "
                    "TRY-POLICY/c00001/r00001") in message
            assert "earlier warning" not in message and "later error" not in message and "g-2" not in message
            assert (path / "TRY-POLICY/c00001/r00001/manifest.json").is_file()
        else:
            assert (path / "comparison.toml").is_file()
            if mode != "counts":
                assert "campaign OK=18 ABORT_PLUGIN=2" in message and "exit 3" in message
            if mode == "schema":
                assert ("run_index=1 E-IO t_us=-1 MANIFEST_SCHEMA: /build/exe_sha256/1 "
                        "TRY-POLICY/c00001/r00001") in message
            elif mode != "missing":
                # Once, whether the script reads the reason from the manifest or the campaign has printed it.
                assert message.count("ABORT_PLUGIN arm=candidate run_index=1 E-PLG t_us=2345 "
                                     "PLUGIN_ERROR: refused action 1") == 1
                line = message[message.index("PLUGIN_ERROR: refused action 1"):].splitlines()[0]
                assert line.replace("\\", "/").endswith("TRY-POLICY/c00001/r00001")
                assert "refused action 2" not in message
                assert (path / "TRY-POLICY/c00001/r00001/manifest.json").is_file()

    def completed(exe, scenario, arms, runs, stage):
        (stage / "result").write_text("OK", encoding="utf-8")

    args.runs = 1
    output, errors = io.StringIO(), io.StringIO()
    with patch.object(try_policy, "ROOT", tree), patch.object(try_policy, "build", return_value="pharos"), \
            patch.object(try_policy, "validate"), patch.object(try_policy, "comparison", completed), \
            patch.object(Path, "rename", side_effect=PermissionError) as rename, \
            contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
        try_policy.main(args)
    rename.assert_called_once()
    assert not errors.getvalue() and output.getvalue().startswith("Full output: ")
    path = Path(output.getvalue().strip().removeprefix("Full output: "))
    assert path.name.startswith(".pending-") and (path / "result").read_text("utf-8") == "OK"


def files(tree):
    """Check policy file creation, refusal, editing, and removal. [TST-SYS-011]"""
    for folder in ("tools/plugin", "tools/registry", "src/plugins/_template", "src/plugins/ext_classfp",
                   "src/plugins/edf", "registry", "schemas"):
        shutil.copytree(ROOT / folder, tree / folder, ignore=shutil.ignore_patterns("__pycache__"))
    (tree / "cmake").mkdir()
    shutil.copyfile(ROOT / "cmake/ExtensionPolicies.cmake", tree / "cmake/ExtensionPolicies.cmake")
    # The live tree can already contain the demonstration names used by this fixture.
    # Start from its shipped registrations, including when the author added parameters.
    for relative in ("registry/alg.toml", "cmake/ExtensionPolicies.cmake"):
        path = tree / relative
        data = path.read_bytes()
        for name in re.findall(rb"^# begin policy ([a-z0-9_]+)\r?$", data, re.M):
            data = edit_block(data, name.decode())
        path.write_bytes(data)
    subprocess.run([sys.executable, "-I", "-B", tree / "tools/registry/gen.py", "--tree", tree,
                    "--only", "schema"], check=True)
    before = inventory(tree)
    author(tree, ["-Name", "../bad"], "Invalid policy name")
    for name in ("con", "com1", "lpt9", "a" * 33, "ext_", "ext_ext_x", "a__b"):
        author(tree, ["-Name", name], "Invalid policy name")
        author(tree, ["-Remove", name], "Invalid policy name")
    author(tree, ["-Name", "edf"], "already exists")
    author(tree, ["-Name", "other", "-Id", "ALG-EXT-CLASSFP-v1"], "already exists")
    author(tree, ["-Name", "other", "-Id", "ALG-EDF-v1"], "ID 'ALG-EDF-v1' already exists")
    author(tree, ["-Name", "other", "-Id", "ALG-BAD-v1"], "Invalid extension ID")
    for name in ("edf", "ext_classfp"):
        author(tree, ["-Remove", name], "is a supplied policy")
    author(tree, ["-Remove", "absent"], "does not exist")
    for option in ("-Layers", "-Roles"):
        for value in ("", "L4", "L1,L1", "L1,"):
            author(tree, ["-Name", "bad_layers", option, value], "Invalid " + option[1:].lower())
    author(tree, ["-Name", "both", "-Roles", "L1", "-Layers", "L3"], "not allowed")
    author(tree, ["-Name", "demo", "-Id", "ALG-EXT-CUSTOM-v1"], shell=True)
    author(tree, ["-Name", "demo"], "already exists")
    cpp = tree / "src/plugins/ext_demo/ext_demo.cpp"
    source = cpp.read_text("utf-8")
    assert "ALG-EXT-CUSTOM-v1" in source and '.short_name = "DEMO"' in source and "alg.ext_custom." in source
    cpp.write_text(source.replace("-job.weight", "job.weight"), encoding="utf-8")
    author(tree, ["-Name", "ext_second_rule", "-From", "template", "-Layers", "L3,L2"])
    author(tree, ["-Name", "second_rule"], "already exists")
    entries = tomllib.loads((tree / "registry/alg.toml").read_text("utf-8"))["entry"]
    first, second = entries[-2:]
    assert first["layers"] == ["L2"] and second["layers"] == ["L2", "L3"]
    assert len(second["validation"]["tst"]) == 1 and first["validation"]["tst"] != second["validation"]["tst"]
    for entry, name in ((first, "ext_demo"), (second, "ext_second_rule")):
        readme = (tree / "src/plugins" / name / "README.md").read_text("utf-8")
        assert f"# {entry['id']}\n\n## EXT:rule\n" in readme
        assert entry["title"].endswith(f"({name})")
    folder = tree / "src/plugins/ext_second_rule"
    source = (folder / "ext_second_rule.cpp").read_text("utf-8")
    assert '.short_name = "SECONDRULE"' in source and "alg.ext_second_rule." in source
    assert "IRevisitPolicy" not in source and "L1Context" not in source
    assert second["validation"]["tst"][0] in (folder / "test_registration.cpp").read_text("utf-8")
    for name in ("second_rule", "ext_second_rule"):
        assert policy_arms(tree, name, [EDF])["candidate"] == [EDF, second["id"]]
    author(tree, ["-Name", "secondrule", "-Roles", "L2"], "Short name 'SECONDRULE' is in use")
    author(tree, ["-Name", "demo2", "-Roles", "L1,L3"], shell=True)
    unified = tree / "src/plugins/ext_demo2"
    source = (unified / "ext_demo2.cpp").read_text("utf-8")
    entry = tomllib.loads((tree / "registry/alg.toml").read_text("utf-8"))["entry"][-1]
    assert entry["layers"] == ["L1", "L3"] and "public IPolicy" in source
    hooks = set(re.findall(r"void on_(\w+)\(PolicyContext&", source))
    assert hooks == {"track_confirmed", "look_end", "job_discarded", "track_deleted", "timer", "frame"}
    assert set(re.findall(r"PolicyEvent::(\w+)", source)) == {hook.upper() for hook in hooks}
    assert entry["validation"]["tst"][0] in (unified / "test_registration.cpp").read_text("utf-8")
    assert policy_arms(tree, "demo2", [EDF, second["id"]])["candidate"] == [entry["id"]]
    assert policy_arms(tree, "demo2", [EDF, "ALG-DM-v1"])["candidate"] == [entry["id"], "ALG-DM-v1"]
    assert policy_arms(tree, "demo", ["ALG-MWMR-v1"])["candidate"] == [EDF, first["id"]]
    author(tree, ["-Remove", "demo2"])
    author(tree, ["-Remove", "ext_demo"], shell=True)
    assert "ALG-EXT-SECOND-RULE-v1" in (tree / "registry/alg.toml").read_text("utf-8")
    extra = folder / "notes.txt"
    extra.write_bytes(b"local notes")
    author(tree, ["-Remove", "second_rule"])
    assert extra.read_bytes() == b"local notes" and list(extra.parent.iterdir()) == [extra]
    extra.unlink()
    extra.parent.rmdir()
    assert inventory(tree) == before, "Add/edit/remove changed the starting tree"
    check_public_layouts(tree)


def check_folder_errors(tree, work, cmake, ninja):
    """Exercise the configure checks without compiling a second copy of the engine."""
    (tree / "CMakeLists.txt").write_text(f"""cmake_minimum_required(VERSION 3.26)
project(check NONE)
set(_reg_py "{Path(sys.executable).as_posix()}" -I -B)
include("{ROOT.as_posix()}/cmake/SimPlugins.cmake")
add_custom_target(sim_plugin_edf)
set_property(GLOBAL PROPERTY SIM_PLUGIN_LIST ALG-EDF-v1 sim_reg_edf)
sim_policy_folders()
""", encoding="utf-8")
    folder = work / "정책 invalid"

    def refuse(path, file, rule):
        cmd = [cmake, "-S", tree, "-B", work / "configure", "-G", "Ninja", f"-DCMAKE_MAKE_PROGRAM={ninja}",
               f"-DPHAROS_POLICY_FOLDERS={path.as_posix()}"]
        result = try_policy.run(cmd)
        message = " ".join(result.stdout.split())
        assert result.returncode and path.name in message and file in message and rule in message, message

    refuse(folder, "policies.cmake", "does not exist")
    refuse(tree / "src", "policies.cmake", "outside the checkout")
    folder.mkdir()
    refuse(folder, "policies.cmake", "required policy file")
    script = folder / "policies.cmake"
    script.touch()
    refuse(folder, "registry.toml", "required policy file")
    (folder / "registry.toml").touch()
    for name, ident, rule in (("edf", "ALG-A-v1", "duplicate policy name"), ("other", EDF, "duplicate ALG ID")):
        script.write_text(f"sim_add_plugin(NAME {name} ALG_ID {ident} SOURCES example.cpp)\n", encoding="utf-8")
        refuse(folder, script.name, rule)


def check_folders(tree, work):
    before = inventory(tree)
    folder, build = work / "정책 A", work / "build"
    option = ["-Policies", str(folder)]
    author(tree, ["-Name", "local", "-Policies", str(tree / "inside")], "outside the checkout")
    author(tree, ["-Name", "demo", *option], shell=True)
    author(tree, ["-Name", "aaa", *option])
    demo, aaa = "ALG-EXT-DEMO-v1", "ALG-EXT-AAA-v1"
    assert policy_arms(tree, "demo", [EDF, aaa], [folder])["candidate"] == [EDF, demo]
    registry = folder / "registry.toml"
    original = registry.read_bytes()
    paths = ("ext_aaa/README.md", "ext_aaa/ext_aaa.cpp", "ext_aaa/test_registration.cpp",
             "ext_demo/README.md", "ext_demo/ext_demo.cpp", "ext_demo/test_registration.cpp",
             "policies.cmake", "registry.toml")
    lines = "".join(f"{hashlib.sha256((folder / p).read_bytes()).hexdigest()}  {p}\n" for p in paths)
    (folder / ".cache").mkdir()
    (folder / ".cache/file").touch()
    (folder / "ext_demo/.hidden").touch()
    both = [[folder, demo, aaa]]
    prepare(tree, build, both)
    info = build / "generated/policy_folders.inc"
    record, = json.loads(json.loads(info.read_text("ascii")))
    assert record["name"] == folder.name and record["alg_ids"] == [aaa, demo]
    assert record["sha256"] == hashlib.sha256(lines.encode()).hexdigest()
    joined = build / "policy_registry/registry/alg.toml"
    stamp = lambda: {p: p.stat().st_mtime_ns for p in build.rglob("*") if p.is_file()}
    previous = stamp()
    prepare(tree, build, both)
    assert stamp() == previous
    # Give the last entry a parameter and check the build schema without updating the checkout.
    blocks = (tree / "registry/alg.toml").read_bytes().split(b"[[entry.param]]")
    param = next(b for b in blocks if b'key = "alg.tb.level_host"' in b)
    registry.write_bytes(original + b"\n[[entry.param]]" + param.replace(b"alg.tb.", b"alg.ext_aaa.")
                         .replace(b"ALG-TB-v1", aaa.encode()))
    prepare(tree, build, both)
    assert joined.read_bytes().endswith(registry.read_bytes()) and previous[info] != info.stat().st_mtime_ns
    assert b'path = "alg.ext_aaa.level_host"' in (build / "policy_registry/schemas/config.schema.toml").read_bytes()
    for data, groups, message in (
            (original, [[folder, demo]], "has no sim_add_plugin"),
            (original, [[folder, demo, aaa, "ALG-OTHER-v1"]], "has no entry"),
            (original.replace(b'area = "ALG"', b'area = "RAD"'), both, "must be ALG"),
            (original.replace(demo.encode(), EDF.encode()), both, "duplicate ALG ID"),
            (original, both + both, "duplicate ALG ID")):
        registry.write_bytes(data)
        try:
            prepare(tree, build, groups)
        except ValueError as error:
            assert str(folder) in str(error) and "registry.toml" in str(error) and message in str(error), error
        else:
            raise AssertionError(message)
    author(tree, ["-Remove", "demo", *option], shell=True)
    author(tree, ["-Remove", "aaa", *option])
    assert not registry.read_bytes() and not (folder / "policies.cmake").read_bytes()
    assert (folder / "ext_demo/.hidden").is_file() and not (folder / "ext_aaa").exists()
    assert inventory(tree) == before
    if shutil.which("git"):
        repo = work / "git"
        shutil.unpack_archive(ROOT / "tests/unit/manifest/build_info_fixture.zip", repo)
        record = identity(repo, [])
        assert record["commit"] == subprocess.check_output(["git", "-C", repo, "rev-parse", "HEAD"]).decode().strip()
        assert record["dirty"] is False
        (repo / "extra").touch()
        assert identity(repo, [])["dirty"] is True
        nested = repo / "nested"
        nested.mkdir()
        assert identity(nested, [])["dirty"] is False


def equivalence(tree, exe):
    """Check result hashes for the two dispatch policies. [TST-SYS-011]"""
    arms = {"baseline": [EDF], "candidate": [EDF, "ALG-EXT-CLASSFP-v1"]}
    scenario = ROOT / "scenarios/scn_load_base.toml"
    validate(exe, scenario, arms)
    hashes = []
    with ThreadPoolExecutor(max_workers=2) as workers:
        pair = {name: workers.submit(one_run, exe, scenario, ids, 0, tree / name) for name, ids in arms.items()}
        for name, result in pair.items():
            digest, _, _, _ = result.result()
            print(name, "OK", digest, flush=True)
            hashes.append(digest)
    assert hashes[0] == hashes[1], hashes


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    # A sync client may hold a just-renamed file in the build tree while the fixture checks removal.
    scratch = ROOT / "out/tmp"
    scratch.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=scratch) as temp:
        if sys.argv[1] == "files":
            tree = Path(temp) / "checkout"
            files(tree)
            check_folders(tree, Path(temp))
            if len(sys.argv) > 2:
                check_folder_errors(tree, Path(temp), *sys.argv[2:])
            check_trial(tree)
            check_build(tree)
            check_refused_arm()
            check_failed_trials(tree)
        else:
            equivalence(Path(temp), Path(sys.argv[2]).resolve())
