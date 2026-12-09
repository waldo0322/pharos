# SPDX-License-Identifier: MIT
"""Exercise both the executable and the public policy authoring command."""
import hashlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import re
import subprocess
import sys
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/plugin"))
from try_policy import EDF, inventory as policy_arms, one_run, validate
from new_policy import edit_block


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
                   "-Layers": "--layers", "-Roles": "--roles"}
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


def files(tree, with_docs):
    """Check policy file creation, refusal, editing, and removal. [TST-SYS-011]"""
    if with_docs and not (ROOT / "docs/B_glossary.md").is_file():
        raise SystemExit("files-docs requires the full maintainer specification.")
    for folder in ("tools/plugin", "tools/registry", "src/plugins/_template", "src/plugins/ext_classfp",
                   "src/plugins/edf", "registry", "schemas"):
        shutil.copytree(ROOT / folder, tree / folder, ignore=shutil.ignore_patterns("__pycache__"))
    if with_docs:
        shutil.copytree(ROOT / "docs", tree / "docs")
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
    if with_docs:
        # Another policy's test must not satisfy this owner's validation reference.
        test = cpp.with_name("test_registration.cpp")
        original = test.read_bytes()
        test_id = first["validation"]["tst"][0]
        test.write_bytes(original.replace(test_id.encode(), second["validation"]["tst"][0].encode()))
        author(tree, ["-Name", "missing_test"], "validation.tst: " + test_id)
        test.write_bytes(original)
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
    if not with_docs:
        check_public_layouts(tree)
        return
    # A valid owner edit causes regeneration; a bad reference fails only the subsequent verifier.
    owner = tree / "registry/alg.toml"
    pristine = owner.read_bytes()
    undefined_adr = pristine.replace(b'adr = ["EXT:rule"]', b'adr = ["ADR-9999"]', 1)
    assert undefined_adr != pristine
    owner.write_bytes(undefined_adr)
    assert not (tree / "out").exists()
    author(tree, ["-Name", "refused"], "ADR-9999 begins no heading")
    owner.write_bytes(pristine)
    doc = tree / "docs/registry_index.md"
    doc.write_bytes(doc.read_bytes().replace(b"<!-- registry:", b"<!-- registry:invalid-", 1))
    author(tree, ["-Name", "refused"], "Registry gen.py failed")


def equivalence(tree, exe):
    """Check result hashes for the two dispatch policies. [TST-SYS-011]"""
    arms = {"baseline": [EDF], "candidate": [EDF, "ALG-EXT-CLASSFP-v1"]}
    scenario = ROOT / "scenarios/scn_load_base.toml"
    validate(exe, scenario, arms)
    hashes = []
    with ThreadPoolExecutor(max_workers=2) as workers:
        pair = {name: workers.submit(one_run, exe, scenario, ids, 0, tree / name) for name, ids in arms.items()}
        for name, result in pair.items():
            digest, _, _ = result.result()
            print(name, "OK", digest, flush=True)
            hashes.append(digest)
    assert hashes[0] == hashes[1], hashes


if __name__ == "__main__":
    # A sync client may hold a just-renamed file in the build tree while the fixture checks removal.
    with tempfile.TemporaryDirectory() as temp:
        if sys.argv[1] in ("files", "files-docs"):
            files(Path(temp), with_docs=sys.argv[1] == "files-docs")
        else:
            equivalence(Path(temp), Path(sys.argv[2]).resolve())
