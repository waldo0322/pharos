# SPDX-License-Identifier: MIT
"""Check the configuration schema and registry evidence independently of the generator."""

import sys

sys.dont_write_bytecode = True

import argparse
import json
import os
import re
import tomllib
import traceback


# ------------------------------------------------------------------------------------------------ constants
# Fields of a schema element besides `path` (CH10 10.1.7 field table).
SCHEMA_FIELDS = ["scope", "type", "unit", "default", "default_if", "required_if", "optional", "range", "pattern",
                 "len", "class_values", "item", "variants", "used_if", "files", "layer", "class", "hash", "since",
                 "doc"]
MODELS_FILES = ["SCENARIO", "PRESET", "CAMPAIGN-SET", "CLI"]

TAG_ORDER = ["U", "B", "A", "D", "S", "P"]
# Evidence that cannot carry a default on its own (check 17).
WEAK_TAGS = frozenset(["U", "B"])

# Elements of adr (CH02 2.8.1): a decision record, or in an ALG-EXT- entry a decision anchor of its README.
ADR_ELEMENT_RE = re.compile(r"ADR-[0-9]+")
EXT_ELEMENT_RE = re.compile(r"EXT:[A-Za-z0-9_-]{1,32}")

# Fields of a parameter or a structure element whose strings stand in a machine cell of the documents.
PARAM_CELL_FIELDS = ("key", "default", "default_if", "range", "pattern", "required_if", "type", "len", "layer",
                     "doc", "item", "tag", "tags")
# Fields of an entry whose strings stand in a machine cell of the documents (the variant names do as well).
ENTRY_CELL_FIELDS = ("id", "role", "result_impact", "status", "default_variant", "used_if", "layers")
# What a class_values element may hold (CH02 2.8.1, tools/regtool/fields.cpp): class and range are required.
CLASS_VALUE_MEMBERS = {"class": True, "default": False, "range": True}
# The signed 64-bit range of a TOML 1.0 integer.
INT64 = (-2 ** 63, 2 ** 63 - 1)
PRM_RE = re.compile(r"PRM-[0-9]{3}")
BREAK_START_RE = re.compile(r"<br", re.I)


class StructureError(Exception):
    """An input cannot be read or does not have the structure the check needs (exit 2)."""


# ------------------------------------------------------------------------------------------------ report

class Report:
    def __init__(self):
        self.lines = []
        self.problems = 0
        self.structure = 0
        self.counts = {}
        self.order = []

    def diff(self, where, text):
        self.problems += 1
        self.lines.append("DIFF %s: %s" % (where, text))

    def count(self, form, n=1):
        if form not in self.counts:
            self.counts[form] = 0
            self.order.append(form)
        self.counts[form] += n


def show(v):
    """Compact printable form of a compared value."""
    if isinstance(v, str):
        return json.dumps(v, ensure_ascii=False)
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, (list, tuple)):
        return "[" + ", ".join(show(x) for x in v) + "]"
    if isinstance(v, dict):
        return "{" + ", ".join("%s = %s" % (k, show(x)) for k, x in v.items()) + "}"
    if v is None:
        return "(none)"
    return repr(v)


def same(a, b):
    """Deep equality that keeps bool, int and float apart (tomllib values)."""
    if isinstance(a, bool) or isinstance(b, bool):
        return isinstance(a, bool) and isinstance(b, bool) and a == b
    if isinstance(a, (list, tuple)) and isinstance(b, (list, tuple)):
        return len(a) == len(b) and all(same(x, y) for x, y in zip(a, b))
    if isinstance(a, dict) and isinstance(b, dict):
        return list(sorted(a)) == list(sorted(b)) and all(same(a[k], b[k]) for k in a)
    if type(a) is not type(b):
        return False
    return a == b


# ------------------------------------------------------------------------------------------------ input

_TREE = [None]


def shown_path(path):
    """Path as printed: relative to the tree, with forward slashes."""
    root = _TREE[0]
    if root is not None:
        try:
            rel = os.path.relpath(path, root)
        except ValueError:
            rel = path
        if not rel.startswith(".."):
            return rel.replace(os.sep, "/")
    return path


def read_bytes(path):
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError as e:
        raise StructureError("cannot read %s: %s" % (shown_path(path), e.strerror or e))


def read_text(path):
    data = read_bytes(path)
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError as e:
        raise StructureError("%s is not UTF-8: %s" % (shown_path(path), e))


def read_toml(path):
    text = read_text(path)
    try:
        return tomllib.loads(text)
    except ValueError as e:
        # TOMLDecodeError is a ValueError, and so is a failed conversion of a number of the text
        raise StructureError("%s is not valid TOML: %s" % (shown_path(path), e))


def need(cond, text):
    if not cond:
        raise StructureError(text)


def _strings(v):
    return isinstance(v, list) and all(isinstance(x, str) for x in v)


def _tables(v, what):
    """v when it is an array of tables; anything else is an input error."""
    need(isinstance(v, list) and all(isinstance(x, dict) for x in v), "%s is not an array of tables" % what)
    return v


def cell_unsafe(v):
    """Identify a line-break tag, backtick or line break reserved by the table format."""
    todo = [v]
    while todo:
        x = todo.pop()
        if isinstance(x, str):
            if BREAK_START_RE.search(x):
                return "a line-break tag (<br)"
            if "`" in x:
                return "a backtick"
            if re.search(r"[\r\n]", x):
                return "a physical line break"
        elif isinstance(x, dict):
            todo.extend(x.values())
        elif isinstance(x, list):
            todo.extend(x)
    return None


def need_cell_safe(v, what):
    bad = cell_unsafe(v)
    need(bad is None, "%s holds %s, which a machine cell of the documents cannot show" % (what, bad))


def wide_ints(v, path):
    """(path, bit length) of every integer of an owner value outside the signed 64-bit range of TOML 1.0."""
    out = []
    if isinstance(v, int) and not isinstance(v, bool):
        if v < INT64[0] or v > INT64[1]:
            out.append((path, v.bit_length()))
    elif isinstance(v, dict):
        for k, x in v.items():
            out.extend(wide_ints(x, path + [k]))
    elif isinstance(v, list):
        for x in v:
            if isinstance(x, dict):
                label = x.get("id", x.get("key", x.get("path", x.get("name", x.get("class")))))
                out.extend(wide_ints(x, path + [str(label)] if isinstance(label, str) else path))
            else:
                out.extend(wide_ints(x, path))
    return out


def need_narrow_ints(data, rel):
    found = wide_ints(data, [])
    need(not found, "%s: %s holds an integer of %d bits, outside the 64-bit range of a TOML 1.0 integer"
         % (rel, " ".join(found[0][0]) if found else "", found[0][1] if found else 0))


def need_tag(rec, what, required):
    """A scalar tag is one of TAG_ORDER; `required` is the reason of CH02 2.8.1 why the record needs one."""
    if "tag" in rec:
        need(rec["tag"] in TAG_ORDER, "%s: tag %s is not one of the evidence tags %s"
             % (what, show(rec["tag"]), ", ".join(TAG_ORDER)))
    else:
        need(not required, "%s has no tag, but %s (CH02 2.8.1)" % (what, required))


def check_shape(rec, what, part=False, struct=False):
    """Container and member types of the fields of a parameter, a structure element (struct=True) or (part=True)
    a class_values element. The checks below read these fields without looking at their types again."""
    if part:
        for f in rec:
            need(f in CLASS_VALUE_MEMBERS, "%s: %s is not a field of a class_values element (CH02 2.8.1: class, "
                                           "default, range)" % (what, f))
        for f, required in CLASS_VALUE_MEMBERS.items():
            need(not required or f in rec, "%s: the required field %s is missing" % (what, f))
        need(isinstance(rec["range"], str), "%s: range is not a string" % what)
        for f, x in rec.items():
            need_cell_safe(x, "%s: %s" % (what, f))
        return
    for f in ("type", "unit", "layer", "range", "len", "pattern", "required_if", "used_if", "tag", "doc", "scope"):
        need(f not in rec or isinstance(rec[f], str), "%s: %s is not a string" % (what, f))
    for f in ("item", "files", "variants", "tags"):
        need(f not in rec or _strings(rec[f]), "%s: %s is not an array of strings" % (what, f))
    for f in ("optional", "hash"):
        need(f not in rec or isinstance(rec[f], bool), "%s: %s is not a boolean" % (what, f))
    if "default_if" in rec:
        for d in _tables(rec["default_if"], "%s: default_if" % what):
            need(isinstance(d.get("when"), str) and "value" in d,
                 "%s: default_if holds an element without a when string or without a value" % what)
        need(rec["default_if"], "%s: default_if is empty" % what)
    c = rec.get("class")
    need(c is None or isinstance(c, str) or (isinstance(c, dict) and all(isinstance(x, str) for x in c.values())),
         "%s: class is neither a string nor a table of strings" % what)
    for f in PARAM_CELL_FIELDS + (("used_if",) if struct else ()):
        if f in rec:
            need_cell_safe(rec[f], "%s: %s" % (what, f))
    if "class_values" in rec:
        for cv in _tables(rec["class_values"], "%s: class_values" % what):
            need(isinstance(cv.get("class"), str) and cv["class"], "%s: class_values element without class" % what)
            check_shape(cv, "%s: class_values element %s" % (what, cv["class"]), part=True)


class Owners:
    """The owner files, loaded with tomllib and nothing else."""

    def __init__(self, tree):
        self.tree = tree
        self.entries = {}      # id -> entry table
        self.entry_file = {}   # id -> registry file name
        self.params = {}       # key -> param table
        self.param_entry = {}  # key -> id of the entry that holds the param
        regdir = os.path.join(tree, "registry")
        try:
            names = sorted(n for n in os.listdir(regdir) if n.endswith(".toml"))
        except OSError as e:
            raise StructureError("cannot list %s: %s" % (shown_path(regdir), e.strerror or e))
        need(names, "no registry/*.toml file in the tree")
        for n in names:
            rel = "registry/" + n
            d = read_toml(os.path.join(regdir, n))
            need_narrow_ints(d, rel)
            for e in _tables(d.get("entry", []), "%s: entry" % rel):
                need(isinstance(e.get("id"), str), "%s: entry without id" % rel)
                need(e["id"] not in self.entries, "%s: entry %s occurs twice" % (rel, e["id"]))
                for f in ("role", "result_impact", "status", "default_variant", "chapter"):
                    need(isinstance(e.get(f), str), "%s: entry %s has no %s" % (rel, e["id"], f))
                need(isinstance(e.get("variant"), list) and e["variant"],
                     "%s: entry %s has no variant" % (rel, e["id"]))
                for v in _tables(e["variant"], "%s: entry %s: variant" % (rel, e["id"])):
                    need(isinstance(v.get("name"), str) and isinstance(v.get("class"), str)
                         and isinstance(v.get("implemented"), bool),
                         "%s: entry %s has a variant without name, class or implemented" % (rel, e["id"]))
                    vw = "%s: entry %s: variant %s" % (rel, e["id"], v["name"])
                    need_cell_safe(v["name"], vw + ": name")
                    need("tag" not in v or isinstance(v["tag"], str), "%s: tag is not a string" % vw)
                    need("tags" not in v or _strings(v["tags"]), "%s: tags is not an array of strings" % vw)
                    need_tag(v, vw, "every variant has an evidence tag in its owner file")
                need("layers" not in e or _strings(e["layers"]),
                     "%s: entry %s: layers is not an array of strings" % (rel, e["id"]))
                need("used_if" not in e or isinstance(e["used_if"], str),
                     "%s: entry %s: used_if is not a string" % (rel, e["id"]))
                for f in ENTRY_CELL_FIELDS:
                    if f in e:
                        need_cell_safe(e[f], "%s: entry %s: %s" % (rel, e["id"], f))
                for f in ("citations", "adr", "deviation"):
                    need(f not in e or _strings(e[f]), "%s: entry %s: %s is not an array of strings"
                         % (rel, e["id"], f))
                self.entries[e["id"]] = e
                self.entry_file[e["id"]] = rel
                for p in _tables(e.get("param", []), "%s: entry %s: param" % (rel, e["id"])):
                    need(isinstance(p.get("key"), str), "%s: entry %s has a param without key" % (rel, e["id"]))
                    need(p["key"] not in self.params, "%s: parameter %s occurs twice" % (rel, p["key"]))
                    for f in ("type", "unit", "layer"):
                        need(isinstance(p.get(f), str), "%s: parameter %s has no %s" % (rel, p["key"], f))
                    check_shape(p, "%s: parameter %s" % (rel, p["key"]))
                    need_tag(p, "%s: parameter %s" % (rel, p["key"]),
                             "a parameter with default or default_if needs one"
                             if "default" in p or "default_if" in p else None)
                    # CH02 2.8.1: the first item of a parameter is the entry that holds it.
                    item = p.get("item")
                    need(isinstance(item, list) and len(item) > 0 and item[0] == e["id"],
                         "%s: parameter %s: item[0] is %s, but the parameter stands in the entry %s"
                         % (rel, p["key"], show(item[0]) if isinstance(item, list) and item else "missing",
                            e["id"]))
                    self.params[p["key"]] = p
                    self.param_entry[p["key"]] = e["id"]
        srel = "schemas/structure.toml"
        sd = read_toml(os.path.join(tree, "schemas", "structure.toml"))
        need_narrow_ints(sd, srel)
        self.struct_meta = sd.get("meta", {})
        need(isinstance(self.struct_meta, dict), "%s: meta is not a table" % srel)
        self.struct = {}       # path -> element table
        for el in _tables(sd.get("element", []), "%s: element" % srel):
            need(isinstance(el.get("path"), str), "%s: element without path" % srel)
            need(el["path"] not in self.struct, "%s: path %s occurs twice" % (srel, el["path"]))
            for f in ("type", "unit", "layer"):
                need(isinstance(el.get(f), str), "%s: element %s has no %s" % (srel, el["path"], f))
            check_shape(el, "%s: element %s" % (srel, el["path"]), struct=True)
            self.struct[el["path"]] = el

    def is_ext(self, entry_id):
        return entry_id.startswith("ALG-EXT-")


def schema_path(key):
    return key.replace(".<class>.", ".*.")


def tag_list(t):
    if "tags" in t:
        return list(t["tags"])
    if "tag" in t:
        return [t["tag"]]
    return []


# ------------------------------------------------------------------------------------------------ owner checks

def models_layer(e):
    """Layer of a models.<id> element: EXPERIMENT for an ALG entry, REFERENCE for an ORACLE entry, else
    EXPERIMENT iff more than one variant has class STANDARD and implemented = true."""
    if e["id"].startswith("ALG-"):
        return "EXPERIMENT"
    if e["result_impact"] == "ORACLE":
        return "REFERENCE"
    n = sum(1 for v in e["variant"] if v["class"] == "STANDARD" and v["implemented"] is True)
    return "EXPERIMENT" if n > 1 else "REFERENCE"


def expected_elements(owners):
    """path -> (expected element table, owner file, owner name) built from the owner files alone."""
    exp = {}

    def put(path, el, src, name):
        if path in exp:
            raise StructureError("schema path %s comes from two owners (%s and %s)" % (path, exp[path][1], src))
        exp[path] = (el, src, name)

    for key, p in owners.params.items():
        el = {"path": schema_path(key)}
        for f in SCHEMA_FIELDS:
            if f in p:
                el[f] = p[f]
        put(el["path"], el, owners.entry_file[owners.param_entry[key]], key)
    for path, s in owners.struct.items():
        put(path, dict(s), "schemas/structure.toml", path)
    for eid, e in owners.entries.items():
        if e["status"] != "ACTIVE" or len(e["variant"]) < 2:
            continue
        el = {"path": "models." + eid, "scope": "MODELS",
              "type": "enum{" + ", ".join(v["name"] for v in e["variant"]) + "}", "unit": "-",
              "default": e["default_variant"], "range": "", "item": [eid], "variants": ["*"],
              "files": list(MODELS_FILES), "layer": models_layer(e)}
        marks = {v["name"]: v["class"] for v in e["variant"] if v["class"] != "STANDARD"}
        if marks:
            el["class"] = marks
        el.update({"hash": True, "since": "1.0", "doc": e["chapter"]})
        put(el["path"], el, owners.entry_file[eid], eid)
    return exp


def committed_schema(path):
    """The committed schema as a TOML table, or the reason why it cannot be read as generated output (a derived
    file in another form is a disagreement with its owners, not an unusable input)."""
    if not os.path.exists(path):
        return "the file does not exist"
    data = read_bytes(path)
    try:
        d = tomllib.loads(data.decode("utf-8"))
    except UnicodeDecodeError as e:
        return "it is not UTF-8 (%s)" % e
    except ValueError as e:
        return "it is not TOML that can be read (%s)" % e
    els = d.get("element")
    if not isinstance(els, list) or not all(isinstance(x, dict) and isinstance(x.get("path"), str) for x in els):
        return "element is not an array of tables with a string path"
    return d


def check_schema(tree, owners, rep):
    rel = "schemas/config.schema.toml"
    d = committed_schema(os.path.join(tree, "schemas", "config.schema.toml"))
    if isinstance(d, str):
        rep.diff(rel, "the committed file cannot be read as generated output: %s" % d)
        return
    exp = expected_elements(owners)
    if not same(d.get("meta"), owners.struct_meta):
        rep.diff(rel, "[meta]: schema %s | owner schemas/structure.toml %s" % (show(d.get("meta")),
                                                                                show(owners.struct_meta)))
    got = {}
    order = []
    for el in d["element"]:
        if el["path"] in got:
            rep.diff(rel, "%s: path occurs twice" % el["path"])
            continue
        got[el["path"]] = el
        order.append(el["path"])
    if order != sorted(order, key=lambda s: s.encode("utf-8")):
        rep.diff(rel, "elements are not in ascending path byte order")
    for path in sorted(exp):
        el, src, name = exp[path]
        if path not in got:
            rep.diff(rel, "%s: no element, but %s defines %s" % (path, src, name))
            continue
        rep.count("schema elements compared")
        g = got[path]
        for f in ["path"] + SCHEMA_FIELDS:
            if f in el and f not in g:
                rep.diff(rel, "%s %s: schema has no such field | owner %s %s" % (path, f, src, show(el[f])))
            elif f not in el and f in g:
                rep.diff(rel, "%s %s: schema %s | owner %s has no such field" % (path, f, show(g[f]), src))
            elif f in el and not same(el[f], g[f]):
                rep.diff(rel, "%s %s: schema %s | owner %s %s" % (path, f, show(g[f]), src, show(el[f])))
        for f in g:
            if f != "path" and f not in SCHEMA_FIELDS:
                rep.diff(rel, "%s: field %s is not a schema field" % (path, f))
    for path in sorted(got):
        if path not in exp:
            rep.diff(rel, "%s: element without an owner (not a registry parameter, a structure path or a "
                          "models element of an ACTIVE entry with two or more variants)" % path)


def check_tags(owners, rep):
    """Check 13: the scalar tag of a parameter or a variant is the weakest element of its tags (CH02 2.8.1)."""
    def one(src, name, rec):
        if "tags" not in rec:
            return
        rep.count("tags lists checked")
        tags = rec["tags"]
        if not tags or any(x not in TAG_ORDER for x in tags):
            rep.diff(src, "%s tags: %s is not a list of the evidence tags %s" % (name, show(tags),
                                                                                 ", ".join(TAG_ORDER)))
            return
        weakest = min(tags, key=TAG_ORDER.index)
        if rec.get("tag") != weakest:
            rep.diff(src, "%s tag: %s | tags %s, whose weakest element is %s (order from the weakest: %s)"
                     % (name, show(rec.get("tag")), show(tags), show(weakest), ", ".join(TAG_ORDER)))

    for eid, e in owners.entries.items():
        for v in e["variant"]:
            one(owners.entry_file[eid], "%s:%s" % (eid, v["name"]), v)
    for key, p in owners.params.items():
        one(owners.entry_file[owners.param_entry[key]], key, p)


def check_sources(owners, rep):
    """Check 16: an ACTIVE entry names at least one element in citations or in adr. A citation counts when it is
    not blank; an adr element counts when it is ADR-<digits>, or EXT:<label> in an ALG-EXT- entry (CH02 2.8.1).
    An adr element of another form is a disagreement in any entry."""
    for eid, e in owners.entries.items():
        src = owners.entry_file[eid]
        cites = [c for c in e.get("citations", []) if c.strip()]
        records = []
        for a in e.get("adr", []):
            if ADR_ELEMENT_RE.fullmatch(a) or (owners.is_ext(eid) and EXT_ELEMENT_RE.fullmatch(a)):
                records.append(a)
            else:
                rep.diff(src, "check 16: %s adr: %s is not ADR-<digits>%s" % (
                    eid, show(a), " or EXT:<label>" if owners.is_ext(eid) else
                    " (EXT:<label> belongs to ALG-EXT- entries only)"))
        if e["status"] != "ACTIVE":
            continue
        rep.count("check 16: ACTIVE entries checked for citations or adr")
        if not cites and not records:
            rep.diff(src, "check 16: %s: the entry is ACTIVE, but citations and adr name no valid element (a "
                          "non-blank citation, or an ADR identifier)" % eid)


def check_default_evidence(owners, rep):
    """Check 17: a registry parameter with a default does not rest on the evidence tags U and B alone."""
    for key, p in owners.params.items():
        where = []
        if "default" in p:
            where.append("default")
        if "default_if" in p:
            where.append("default_if")
        for cv in p.get("class_values", []):
            if "default" in cv:
                where.append("class_values element %s" % cv["class"])
        evidence = tag_list(p)
        if not where or not evidence:
            continue
        rep.count("check 17: parameters with a default and evidence tags")
        if set(evidence) <= WEAK_TAGS:
            rep.diff(owners.entry_file[owners.param_entry[key]],
                     "check 17: %s: the parameter has a default (%s), but its evidence %s lies entirely within "
                     "U and B" % (key, ", ".join(where), " + ".join("[%s]" % x for x in evidence)))


def check_deviations(owners, rep):
    for eid, entry in owners.entries.items():
        for number in entry.get("deviation", []):
            if not PRM_RE.fullmatch(number):
                rep.diff(owners.entry_file[eid], "%s deviation: %s must be PRM- followed by exactly three digits"
                         % (eid, show(number)))


# ------------------------------------------------------------------------------------------------ main

def run(args, rep):
    tree = os.path.abspath(args.tree)
    need(os.path.isdir(tree), "%s is not a directory" % args.tree)
    _TREE[0] = tree
    owners = Owners(tree)
    rep.count("registry entries", len(owners.entries))
    rep.count("registry parameters", len(owners.params))
    rep.count("structure elements", len(owners.struct))
    check_schema(tree, owners, rep)
    check_tags(owners, rep)
    check_sources(owners, rep)
    check_default_evidence(owners, rep)
    check_deviations(owners, rep)


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="backslashreplace", newline="\n")
        except (AttributeError, ValueError):
            pass
    # integers of any length are read and printed: an owner number outside 64 bits is then refused by name
    sys.set_int_max_str_digits(0)
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tree", required=True, help="repository root")
    ap.add_argument("--only", choices=["owners"], help="check the owner files and the schema")
    args = ap.parse_args(argv)
    rep = Report()
    code = 0
    try:
        try:
            run(args, rep)
        except StructureError as e:
            rep.structure += 1
            rep.lines.append("STRUCTURE %s" % e)
        out = list(rep.lines)
        out.append("rows and cells compared per form:")
        for form in rep.order:
            out.append("  %s: %d" % (form, rep.counts[form]))
        if rep.structure:
            out.append("structure errors: %d, problems: %d" % (rep.structure, rep.problems))
            code = 2
        elif rep.problems:
            out.append("%d problems" % rep.problems)
            code = 1
        else:
            out.append("OK")
        sys.stdout.write("\n".join(out) + "\n")
        sys.stdout.flush()
    except Exception:
        traceback.print_exc(file=sys.stderr)
        sys.stderr.write("internal error in verify.py\n")
        return 3
    return code


if __name__ == "__main__":
    sys.exit(main())
