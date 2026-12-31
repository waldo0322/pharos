# SPDX-License-Identifier: MIT
"""Prepare the registry and the policy folder records of one build."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tomllib

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/registry"))
import gen

REG = "registry/alg.toml"


def checked(root, rel):
    path = root / rel
    if path.resolve() != path or not path.is_relative_to(root):
        raise ValueError(f"Linked path {rel}. Use a regular file or folder inside this copy.")
    return path


def write_changed(path, data):
    if not path.exists() or path.read_bytes() != data:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)


def join_registry(root, dest, registry):
    """Make the same private copy for a build and for new_policy's trial."""
    old = {}
    for rel in ("registry", "schemas"):
        for path in (root / rel).rglob("*"):
            if path.is_file():
                key = path.relative_to(root).as_posix()
                old[key] = checked(root, key).read_bytes()
                if key != gen.R.SCHEMA_REL:
                    write_changed(dest / key, registry if key == REG else old[key])
        for path in (dest / rel).rglob("*"):
            if path.is_file() and path.relative_to(dest).as_posix() not in old:
                path.unlink()
    schema = gen.R.build_schema(gen.R.load_owners(str(dest)))
    write_changed(dest / gen.R.SCHEMA_REL, schema.encode())
    return old


def identity(folder, ids):
    def unreadable(error):
        raise error

    files = []
    for path, dirs, names in os.walk(folder, onerror=unreadable):
        dirs[:] = [d for d in dirs if not d.startswith(".")]
        rel = Path(path).relative_to(folder)
        files.extend((rel / n).as_posix().encode() for n in names if not n.startswith("."))
    digest = hashlib.sha256()
    for name in sorted(files):
        with (folder / name.decode()).open("rb") as stream:
            checksum = hashlib.file_digest(stream, "sha256").hexdigest()
        digest.update(checksum.encode() + b"  " + name + b"\n")
    commit = dirty = None
    if any((p / ".git").exists() for p in (folder, *folder.parents)):
        git = ["git", "--no-optional-locks", "-C", str(folder)]
        head = subprocess.run([*git, "rev-parse", "--verify", "--quiet", "HEAD"], stdout=subprocess.PIPE)
        commit = head.stdout.decode().strip() or None
        dirty = bool(subprocess.check_output([*git, "status", "--porcelain=v1", "--untracked-files=normal", "--", "."]))
    return dict(name=folder.name, alg_ids=sorted(ids), sha256=digest.hexdigest(), commit=commit, dirty=dirty)


def prepare(root, build, folders):
    registry = (root / REG).read_bytes()
    seen = {e["id"] for e in tomllib.loads(registry.decode())["entry"]}
    records = []
    for path, *plugins in folders:
        folder = Path(path)
        source = folder / "registry.toml"
        data = source.read_bytes()
        try:
            doc = tomllib.loads(data.decode())
        except ValueError as error:
            raise ValueError(f"{source}: {error}") from None
        entries = doc.get("entry", [])
        if doc.keys() - {"entry"} or not isinstance(entries, list) or not all(isinstance(e, dict) for e in entries):
            raise ValueError(f"{source}: use only [[entry]] blocks for algorithms")
        ids = set()
        for entry in entries:
            ident = entry.get("id")
            if not isinstance(ident, str):
                raise ValueError(f"{source}: each [[entry]] requires an ALG ID")
            if entry.get("area") != "ALG":
                raise ValueError(f"{source}: {ident} area {entry.get('area')!r} must be ALG")
            if ident in seen:
                raise ValueError(f"{source}: duplicate ALG ID {ident}")
            if ident not in plugins:
                raise ValueError(f"{source}: {ident} has no sim_add_plugin in policies.cmake")
            seen.add(ident)
            ids.add(ident)
        for ident in plugins:
            if ident not in ids:
                raise ValueError(f"{folder}/policies.cmake: {ident} has no entry in registry.toml")
        records.append(identity(folder, ids))
        registry += b"\n" + data
    join_registry(root, build / "policy_registry", registry)
    # A C++ string literal containing ASCII JSON, including for non-ASCII folder names.
    write_changed(build / "generated/policy_folders.inc", (json.dumps(json.dumps(records)) + "\n").encode())


if __name__ == "__main__":
    sys.stderr.reconfigure(encoding="utf-8")
    parser = argparse.ArgumentParser()
    parser.add_argument("--folder", nargs="+", action="append", required=True)
    try:
        prepare(ROOT, Path.cwd(), parser.parse_args().folder)
    except (OSError, ValueError, subprocess.CalledProcessError, gen.R.InputError) as error:
        sys.exit(str(error))
