# SPDX-License-Identifier: MIT
"""Generate schemas/config.schema.toml from registry/*.toml and schemas/structure.toml."""
import argparse
import os
import shutil
import stat
import sys
import tempfile
import tomllib
import traceback

sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)
import reglib as R     # noqa: E402


def schema_elements_by_path(data):
    """path -> element of a text of config.schema.toml, or the reason why the text is not in the form the
    generator writes: UTF-8 TOML whose `element` is an array of tables, each with a string path."""
    try:
        doc = tomllib.loads(data.decode("utf-8"))
    except UnicodeDecodeError:
        return "it is not UTF-8"
    except tomllib.TOMLDecodeError as e:
        return "it is not valid TOML (%s)" % e
    except ValueError as e:
        return "it holds a number that cannot be read (%s)" % e
    elements = doc.get("element", [])
    if not isinstance(elements, list):
        return "element is not an array of tables"
    out = {}
    for el in elements:
        if not isinstance(el, dict) or not isinstance(el.get("path"), str):
            return "an element is not a table with a string path"
        out[el["path"]] = el
    return out


def schema_differences(old, new):
    """Paths of the schema elements that differ between two texts of config.schema.toml (best effort)."""
    a = schema_elements_by_path(old)
    if isinstance(a, str):
        return ["the committed file cannot be read as generated output: %s" % a]
    b = schema_elements_by_path(new)
    if isinstance(b, str):
        raise RuntimeError("the generated schema text cannot be read back: %s" % b)
    out = []
    for path in sorted(set(a) | set(b), key=lambda s: s.encode()):
        if path not in a:
            out.append("%s: missing in the committed file" % path)
        elif path not in b:
            out.append("%s: not generated from the owner files" % path)
        elif a[path] != b[path]:
            fields = sorted(k for k in set(a[path]) | set(b[path]) if a[path].get(k) != b[path].get(k))
            out.append("%s: %s" % (path, ", ".join(fields)))
    return out or ["same elements; comments, order or spelling differ"]


def destination(tree, rel):
    """Path at which the output `rel` is written. The path must resolve to its own place under the resolved tree:
    a symbolic link or a junction at the file or at a folder between the tree and the file would send the bytes
    somewhere else, so it is refused."""
    root = os.path.realpath(tree)
    path = R.rel_path(tree, rel)
    own = os.path.join(root, *rel.split("/"))
    real = os.path.realpath(path)
    if os.path.islink(path) or os.path.normcase(real) != os.path.normcase(own):
        raise R.InputError("%s is not written: its destination is a link or lies behind one (it resolves to %s, "
                           "not to %s)" % (rel, R.tree_name(root, real), rel))
    return own


def _on_disk(rel, path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except FileNotFoundError:
        return None
    except OSError as e:
        raise R.InputError("cannot read %s again before writing it: %s" % (rel, e.strerror or e)) from None


def _same_as_read(rel, path, old):
    if _on_disk(rel, path) != old:
        raise R.InputError("%s changed on disk after it was read; it is not overwritten" % rel)


def _stage(rel, path, data):
    """Write data to a new temporary file next to `path` and return its name."""
    tmp = None
    if os.path.exists(path) and not os.access(path, os.W_OK):
        raise R.InputError("cannot write %s: the file is read-only" % rel)
    try:
        fd, tmp = tempfile.mkstemp(prefix=os.path.basename(path) + ".", suffix=".tmp", dir=os.path.dirname(path))
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        if os.path.exists(path):
            shutil.copymode(path, tmp)
    except OSError as e:
        _discard(tmp)
        raise R.InputError("cannot write %s: %s" % (rel, e.strerror or e)) from None
    return tmp


def _discard(tmp):
    if tmp is not None:
        try:
            os.chmod(tmp, stat.S_IREAD | stat.S_IWRITE)    # a read-only file cannot be removed everywhere
            os.remove(tmp)
        except OSError:
            pass


def publish(tree, changed):
    """Put the new bytes of every changed output in place: (relative path, bytes read or None, new bytes).

    Nothing is replaced until every destination has been checked, every file on disk still holds the bytes that
    were read and every temporary file is written. A failure after the first replacement gives the files already
    replaced their old bytes back. Every failure is an input error (exit code 2) that names the file."""
    staged = []      # (relative path, path, old bytes, temporary file)
    replaced = []    # (relative path, path, old bytes)
    try:
        for rel, old, new in changed:
            path = destination(tree, rel)
            _same_as_read(rel, path, old)
            staged.append((rel, path, old, _stage(rel, path, new)))
        for rel, path, old, tmp in staged:
            _same_as_read(rel, path, old)
            try:
                os.replace(tmp, path)
            except OSError as e:
                raise R.InputError("cannot write %s: %s" % (rel, e.strerror or e)) from None
            replaced.append((rel, path, old))
    except R.InputError as e:
        lines = [str(e)]
        for _, _, _, tmp in staged:
            _discard(tmp)
        for rel, path, old in reversed(replaced):
            try:
                if old is None:
                    os.remove(path)
                else:
                    os.replace(_stage(rel, path, old), path)
                lines.append("%s was already replaced and has its old bytes again" % rel)
            except (OSError, R.InputError) as e2:
                lines.append("%s was already replaced and could NOT be restored: %s" % (rel, e2))
        if not replaced:
            lines.append("no file was changed")
        raise R.InputError("\n".join(lines)) from None


def run(args):
    owners = R.load_owners(args.tree)
    new = R.build_schema(owners).encode("utf-8")
    rel = R.SCHEMA_REL
    old = R.read_bytes(args.tree, rel) if os.path.exists(R.rel_path(args.tree, rel)) else None
    if args.check:
        if old == new:
            print("OK: the derived files equal the output generated from the owner files")
            return 0
        print("DIFFERS %s" % rel)
        if old is None:
            print("  %s: the file does not exist" % rel)
        else:
            for line in schema_differences(old, new):
                print("  %s: %s" % (rel, line))
        return 1
    destination(args.tree, rel)
    if old != new:
        publish(args.tree, [(rel, old, new)])
        print("wrote %s" % rel)
    return 0


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="backslashreplace", newline="\n")
    # An integer of any length is read, so that an owner number outside the 64-bit range of TOML is reported with
    # its file and key, and a committed schema with such a number is a difference.
    sys.set_int_max_str_digits(0)
    ap = argparse.ArgumentParser(description="Regenerate the files derived from the registry.")
    ap.add_argument("--tree", required=True, help="repository root")
    ap.add_argument("--check", action="store_true", help="compare with the committed files, write nothing")
    ap.add_argument("--only", choices=["schema"], help="generate config.schema.toml")
    args = ap.parse_args(argv)
    try:
        return run(args)
    except R.InputError as e:
        for line in str(e).split("\n"):
            print("ERROR " + line, file=sys.stderr)
        return 2
    except OSError as e:
        # a failure of the file system is a failure of an input or of an output, not of this program
        named = isinstance(e.filename, (str, bytes)) and e.filename
        name = R.tree_name(args.tree, os.fsdecode(e.filename)) if named else "file system"
        print("ERROR %s: %s" % (name, e.strerror or e), file=sys.stderr)
        return 2
    except Exception:
        traceback.print_exc()
        print("INTERNAL ERROR", file=sys.stderr)
        return 3


if __name__ == "__main__":
    sys.exit(main())
