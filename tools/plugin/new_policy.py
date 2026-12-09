# SPDX-License-Identifier: MIT
"""Add or remove one local extension and verify its registry before publishing the edit."""
import argparse
from pathlib import Path
import json
import re
import shutil
import subprocess
import sys
import tempfile
import tomllib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/registry"))
import gen
sys.path.insert(0, str(Path(__file__).resolve().parent))
from policy_name import PolicyName, config_prefix

REG = "registry/alg.toml"
EXT = "cmake/ExtensionPolicies.cmake"
EXAMPLE = "ALG-EXT-CLASSFP-v1"
ALG = r"ALG-EXT-[A-Z0-9]+(?:-[A-Z0-9]+)*-v1"
INTERFACES = {"L1": "IRevisitPolicy", "L2": "IDispatchPolicy", "L3": "IAdmissionPolicy"}
BLOCK = re.compile(r"^// @begin (dispatch|L[123](?: L[123])*)\n(.*?)^// @end\n", re.M | re.S)
LAYER_HELP = ("Select any non-empty subset of L1,L2,L3, separated by commas or spaces. Defaults: "
              "L2 for the working example, L1,L2,L3 for the empty template. The host needs one "
              "L1 owner. Without L1, try_policy uses a compatible baseline owner or ALG-EDF-v1. "
              "Unowned L2 uses host dispatch. L3 is optional.")


def chosen_layers(value, example, label):
    if value is None:
        return ["L2"] if example else list(INTERFACES)
    layers = [item.strip().upper() for item in ",".join(value).split(",")]
    if not layers or not set(layers) <= INTERFACES.keys() or len(layers) != len(set(layers)):
        raise ValueError(f"Invalid {label}. Select at least one of L1, L2, L3 without duplicates, for example L1,L3.")
    return [layer for layer in INTERFACES if layer in layers]


def checked(root, rel):
    path = root / rel
    if path.resolve() != path or not path.is_relative_to(root):
        raise ValueError(f"Linked path {rel}. Use a regular file or folder inside this copy.")
    return path


def boundaries(name):
    return f"# begin policy {name}\n", f"# end policy {name}\n"


def edit_block(data, name, body=None):
    nl = "\r\n" if b"\r\n" in data else "\n"
    first, last = (s.replace("\n", nl).encode() for s in boundaries(name))
    if body is None:
        start = data.find(nl.encode() + first)
        end = data.find(last, start + len(first))
        if start < 0 or end < 0 or data.count(first) != 1 or data.count(last) != 1:
            raise ValueError(f"Missing or ambiguous registration for '{name}'. Inspect its policy blocks before removal.")
        return data[:start] + data[end + len(last):]
    if first in data or last in data:
        raise ValueError(f"Policy '{name}' already has a registration block. Choose an unused name.")
    return data + nl.encode() + first + (body.rstrip() + "\n").replace("\n", nl).encode() + last


def new_entry(entries, name, ident, layers, title, test_id, weighted):
    text = entries.decode().replace("\r\n", "\n")
    parts = re.split(r"(?m)(?=^\[\[entry\]\]$)", text)
    original = next((p for p in parts if re.search(r'^id = "ALG-EXT-CLASSFP-v1"$', p, re.M)), None)
    if original is None:
        raise ValueError("The example entry is missing. Restore ALG-EXT-CLASSFP-v1 in registry/alg.toml and retry.")
    # Read just this entry, even when a local policy already follows the example.
    body = original.split("\n# ", 1)[0].rstrip()
    body = body.replace(EXAMPLE, ident).replace("ext_classfp", name)
    body = body.replace('tst = ["TST-SYS-011"]', f'tst = ["{test_id}"]')
    body = re.sub(r'(?m)^title = ".*"$', f'title = "{title} ({name})"', body)
    body = body.replace('layers = ["L2"]', "layers = " + json.dumps(layers))
    if not weighted:
        body = re.sub(r'(?m)^domain = ".*"$', 'domain = "every eligible job"', body)
    return body


def has_maintainer_docs(root):
    return (root / "docs/B_glossary.md").is_file()


def next_test_id(root):
    used = set()
    folders = [("registry", ("*.toml",)), ("tests", ("*.cpp", "*.hpp")), ("src/plugins", ("*.cpp",))]
    if has_maintainer_docs(root):
        folders.append(("docs", ("*.md",)))
    for folder, patterns in folders:
        for pattern in patterns:
            for path in (root / folder).rglob(pattern):
                used.update(re.findall(rb"\bTST-ALG-9[0-9]{2}\b", path.read_bytes()))
    for number in range(901, 1000):
        ident = f"TST-ALG-{number}"
        if ident.encode() not in used:
            return ident
    raise ValueError("No unused extension test ID remains in TST-ALG-901 through TST-ALG-999.")


def policy_source(root, policy, ident, layers, prefix, mask, weighted, unified):
    plugins = root / "src/plugins"
    template = "policy.cpp.in" if unified else "template.cpp"
    source = (plugins / "_template" / template).read_text("utf-8")
    dispatch = None
    if weighted:
        example = (plugins / "ext_classfp/ext_classfp.cpp").read_text("utf-8")
        dispatch = next((m[2] for m in BLOCK.finditer(example) if m[1] == "dispatch"), None)
        if dispatch is None:
            raise ValueError("The dispatch block is missing from src/plugins/ext_classfp/ext_classfp.cpp.")
        if unified:
            dispatch = dispatch[dispatch.index("  DispatchKey key("):]

    def select(match):
        if match[1] == "dispatch":
            return (dispatch or match[2]) if "L2" in layers else ""
        return "" if set(match[1].split()).isdisjoint(layers) else match[2]

    cpp = BLOCK.sub(select, source)
    for layer, interface in INTERFACES.items():
        if layer not in layers:
            cpp = cpp.replace(", public " + interface, "")
    cpp = re.sub(r"(?m)^      \.layers = .*$", f"      .layers = {mask},", cpp)
    name = policy.folder
    events = ["PolicyEvent::" + hook.upper() for hook in re.findall(r"  void on_(\w+)\(", cpp)] if unified else []
    event_mask = " | ".join(events) or "0"
    tokens = {f"src/plugins/_template/{template}": f"src/plugins/{name}/{name}.cpp",
              "ALG-EXT-TEMPLATE-v1": ident, "ext_template": name, "TEMPLATE": policy.short,
              "TemplatePolicy": "Policy_" + policy.stem, "alg.<s>.": prefix, "kAllPolicyEvents": event_mask}
    return re.sub("|".join(map(re.escape, tokens)), lambda m: tokens[m[0]], cpp), event_mask


def files_for_policy(root, policy, ident, layers, title, test_id, weighted, unified):
    name = policy.folder
    prefix = config_prefix(ident)
    mask = " | ".join(f"static_cast<LayerMask>(Layer::{layer})" for layer in layers)
    cpp, events = policy_source(root, policy, ident, layers, prefix, mask, weighted, unified)
    rules = {"L1": "Implement the L1 hooks and replace this sentence with your tracking request rule.",
             "L2": "L2 schedules larger class weights first." if weighted else "L2 assigns equal dispatch keys.",
             "L3": "L3 admits tracks without issuing actions."}
    readme = (f"<!-- SPDX-License-Identifier: MIT -->\n# {ident}\n\n{title}.\n\n## EXT:rule\n\n"
              + " ".join(rules[layer] for layer in layers)
              + f"\n\nVariant STANDARD. No parameters are declared. New parameter keys start with `{prefix}`.\n"
              + f"\nRegistration test `{test_id}` checks the factory, metadata and interface accessors.\n")
    if unified:
        readme += ("\nEdit the IPolicy event hooks to implement your rule. Each subscribed hook gets a PolicyContext "
                   "with the actions of every role you own. Update meta_.events when adding or removing hooks.\n")
    if "L1" not in layers:
        readme += "\nSelect an L1 owner alongside this policy, for example ALG-EDF-v1.\n"
    checks = "\n".join(f"  CHECK(policy->{layer.lower()}() {'!=' if not unified and layer in layers else '=='} nullptr);"
                       for layer in INTERFACES)
    test = f"""// SPDX-License-Identifier: MIT
#include <catch2/catch_test_macros.hpp>
#include <pharos/plugin_api.hpp>

extern const sim::plugin::detail::Registration sim_reg_{name};

TEST_CASE("{test_id} {name} registration", "[{name}]") {{
  using sim::plugin::Layer;
  using sim::plugin::LayerMask;
  REQUIRE(sim_reg_{name}.factory != nullptr);
  auto policy = sim_reg_{name}.factory();
  REQUIRE(policy != nullptr);
  CHECK(policy->meta().alg_id == "{ident}");
  CHECK(policy->meta().short_name == "{policy.short}");
  CHECK(policy->meta().layers == ({mask}));
  CHECK(policy->policy() {'!=' if unified else '=='} nullptr);
  using sim::plugin::PolicyEvent;
  CHECK(policy->meta().events == ({events}));
{checks}
}}
"""
    return {name + ".cpp": cpp.encode(), "README.md": readme.encode(), "test_registration.cpp": test.encode()}


def registry_trial(root, trial, registry, new_test=None):
    old = {}
    folders = ["registry", "schemas"]
    with_docs = has_maintainer_docs(root)
    if with_docs:
        folders.append("docs")
        # The full verifier resolves local validation IDs against the owner's test.
        for test in (root / "src/plugins").glob("*/test_registration.cpp"):
            rel = test.relative_to(root)
            (trial / rel).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(checked(root, rel), trial / rel)
        if new_test:
            rel, data = new_test
            (trial / rel).parent.mkdir(parents=True, exist_ok=True)
            (trial / rel).write_bytes(data)
    for rel in folders:
        for path in (root / rel).rglob("*"):
            if not path.is_file():
                continue
            key = path.relative_to(root).as_posix()
            old[key] = checked(root, key).read_bytes()
            dest = trial / key
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(old[key])
    dest = trial / "tools/registry/doc_scope.toml"
    dest.parent.mkdir(parents=True)
    shutil.copyfile(root / "tools/registry/doc_scope.toml", dest)
    (trial / REG).write_bytes(registry)
    for tool in ("gen.py", "verify.py"):
        cmd = [sys.executable, "-I", "-B", str(root / "tools/registry" / tool), "--tree", str(trial)]
        if not with_docs:
            cmd.extend(["--only", "schema" if tool == "gen.py" else "owners"])
        result = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if result.returncode:
            sys.stderr.buffer.write(result.stdout)
            raise ValueError(f"Registry {tool} failed (exit {result.returncode}). Correct the reported registry or document error and retry.")
    changes = []
    for key, before in old.items():
        after = (trial / key).read_bytes()
        if before != after:
            changes.append((key, before, after))
    return changes


def change(root, args):
    policy = PolicyName.parse(args.name)
    reg_path, ext_path = (checked(root, rel) for rel in (REG, EXT))
    registry, cmake = reg_path.read_bytes(), ext_path.read_bytes()
    entries = tomllib.loads(registry.decode())["entry"]
    removing = args.action == "remove"
    name = policy.existing_folder(entries) if removing else policy.folder
    folder = checked(root, "src/plugins/" + name)
    if removing:
        if name == "ext_classfp" or any(not e["id"].startswith("ALG-EXT-") and
                any(p.startswith(f"src/plugins/{name}/") for p in e.get("code", [])) for e in entries):
            raise ValueError(f"'{name}' is a supplied policy. Remove only a policy you created with -Name.")
        if not folder.is_dir():
            raise ValueError(f"Policy folder '{name}' does not exist. Check the folder name in src/plugins.")
        leaves = ["README.md", name + ".cpp"]
        if f"src/plugins/{name}/test_registration.cpp".encode() in cmake:
            leaves.append("test_registration.cpp")
        owned = [checked(root, folder.relative_to(root) / leaf) for leaf in leaves]
        if any(path.exists() and not path.is_file() for path in owned):
            raise ValueError(f"A policy source path under '{name}' is a directory. Preserve its contents and restore the source path before removal.")
        changed_reg = edit_block(registry, name)
        changed_ext = edit_block(cmake, name)
    else:
        ident = args.id if args.id is not None else policy.ident
        if any(e["id"] == ident for e in entries):
            raise ValueError(f"ID '{ident}' already exists in registry/alg.toml. Choose an unused ID.")
        if not re.fullmatch(ALG, ident):
            raise ValueError(f"Invalid extension ID '{ident}'. Use ALG-EXT-<UPPERCASE-NAME>-v1.")
        for candidate in (folder, root / "src/plugins" / policy.stem):
            if candidate.exists():
                raise ValueError(f"Folder src/plugins/{candidate.name} already exists. Choose an unused name.")
        if any(re.search(r'\.short_name\s*=\s*"' + re.escape(policy.short) + '"', p.read_text("utf-8"))
               for p in (root / "src/plugins").glob("*/*.cpp")):
            raise ValueError(f"Short name '{policy.short}' is in use. Choose an unused name.")
        example = args.source == "example"
        unified = args.roles is not None
        layers = chosen_layers(args.roles if unified else args.layers, example, "roles" if unified else "layers")
        weighted = example and "L2" in layers
        title = "Fixed priority by class weight" if weighted else "Replace this title with the policy rule"
        test_id = next_test_id(root)
        files = files_for_policy(root, policy, ident, layers, title, test_id, weighted, unified)
        changed_reg = edit_block(registry, name, new_entry(registry, name, ident, layers, title, test_id, weighted))
        changed_ext = edit_block(cmake, name, f"""sim_add_plugin(NAME {name} ALG_ID {ident} SOURCES {name}.cpp)
target_sources(pu_rrm_tests PRIVATE src/plugins/{name}/test_registration.cpp)
target_link_libraries(pu_rrm_tests PRIVATE sim_plugin_{name})
add_test(NAME plugin_{name} COMMAND pu_rrm_tests "[{name}]")""")

    work = checked(root, "out")
    with tempfile.TemporaryDirectory(dir=work if work.exists() else root) as temp:
        stage = Path(temp)
        new_test = None if removing else (folder.relative_to(root) / "test_registration.cpp",
                                          files["test_registration.cpp"])
        changes = registry_trial(root, stage, changed_reg, new_test)
        # Compare against the bytes used to derive the edit, including if another writer
        # changed the registry before the trial copied the rest of the tree.
        changes = [(key, registry if key == REG else old, new) for key, old, new in changes]
        changes.append((EXT, cmake, changed_ext))
        saved = stage / "policy"
        if removing:
            saved.mkdir()
        else:
            # Stage next to the destination so the published source inherits the
            # plug-in directory's permissions, including its Windows ACL.
            pending = folder.with_name(f".{name}-{stage.name}")
            pending.mkdir()
            try:
                for leaf, data in files.items():
                    (pending / leaf).write_bytes(data)
                pending.rename(folder)
            except BaseException:
                pending.rename(saved)
                raise
        try:
            if removing:
                for path in owned:
                    if path.exists():
                        path.rename(saved / path.name)
                if not any(folder.iterdir()):
                    folder.rmdir()
            gen.publish(str(root), changes)
        except BaseException:
            if removing:
                folder.mkdir(exist_ok=True)
                for path in saved.iterdir():
                    path.rename(folder / path.name)
            else:
                folder.rename(saved)
            raise
    if removing:
        print(f"Removed policy {name}.")
    else:
        print(f"Created src/plugins/{name}/ with ID {ident}, short name {policy.short}, layers {','.join(layers)}.")
        print("Interface: " + ("IPolicy (unified hooks)." if unified else "separate layer interfaces."))
        print(f"Use {config_prefix(ident)}<key> for parameters. Registration test {test_id}.")
        if "L1" not in layers:
            print("Select one L1 owner alongside this policy. try_policy keeps a compatible baseline L1 owner or adds ALG-EDF-v1.")
        print(f"powershell -NoProfile -ExecutionPolicy Bypass -File tools\\plugin\\try_policy.ps1 -Name {name}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("action", choices=("add", "remove"))
    parser.add_argument("name", help="1-32 lower-case letters, digits and single internal underscores, starting with a letter; optional ext_ prefix")
    parser.add_argument("--id", help="Override ALG-EXT-<NAME>-v1. Configuration keys follow the selected ID.")
    parser.add_argument("--from", dest="source", choices=("example", "template"), default="example",
                        help="Use class-weight L2 dispatch (example, default) or empty hooks (template).")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--layers", "-Layers", nargs="+", metavar="LAYER", help="Generate separate layer interfaces. " + LAYER_HELP)
    mode.add_argument("--roles", "-Roles", nargs="+", metavar="ROLE",
                      help="Generate IPolicy hooks sharing one PolicyContext. Select distinct roles from L1,L2,L3.")
    try:
        change(ROOT, parser.parse_args())
    except tomllib.TOMLDecodeError as error:
        sys.exit(f"Invalid registry/alg.toml: {error}. Correct the entry and retry.")
    except (ValueError, OSError, gen.R.InputError) as error:
        sys.exit(str(error) + (" Check the named path and retry." if isinstance(error, (OSError, gen.R.InputError)) else ""))
