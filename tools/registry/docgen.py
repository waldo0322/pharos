# SPDX-License-Identifier: MIT
"""Generated cells of the English documents (CH00 0.6.5, 0.7).

A table in docs/ is managed when a marker line stands above its header, separated by exactly one blank line:

  <!-- registry:params -->          ten-column parameter table (inserted here above every such table)
  <!-- registry:key-index -->       the key index of CH10 10.2.7
  <!-- registry:items <DOMAIN> -->  one item table of registry_index.md
  <!-- registry:used-if -->         the used_if table of registry_index.md
  <!-- registry:counts status -->   the two count tables of registry_index.md
  <!-- registry:counts class -->

In a managed table the header row and the separator row are generated. In a machine cell the text before the first
`<br>` is generated from the owner files and the text from `<br>` on is the author's note, kept byte for byte
(`<br/>` and `<br />`, in any letter case, start a note as well).
Every other cell, every line outside managed tables and the line ends of the file are never touched.
A managed table ends at a blank line: a line with text right below its last row (a row written without its outer
pipes, for example) is an error and never the silent end of the table. The unmarked tables of UNMANAGED_TABLES,
which may name owner keys or item IDs without being compared here, are held to the same rule. The first line
with text after the closing blank lines of a managed table must not read as a detached row (it begins or ends
with a pipe, or holds two unescaped pipes) unless it begins another table, and a parameter table or the used_if
table holds at least one row. The Key cell of a parameter table holds keys in backticks separated by commas and
nothing else.

Machine cells
  params      Unit, Type, Default, Allowed range, Layer; Tag when the key is a registry parameter (a class of a
              class_values element shows the element's default, or none, and its range)
  key-index   all eight cells; rows follow the registry (rows are appended; see `prune` for deletion)
  items       ID, Role, Result impact, Status, Default variant, Other variants / enums, Layer (ALG table)
              (the Key cell of the key index and the ID cell of an item table say which row is which: an
              existing row is found by them, so they are generated only in appended rows)
  used-if     the `used_if` cell
  counts      the whole table

This module reads nothing from disk and returns text; see gen.py for the command line.
"""
import os
import re
import sys

sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)
import reglib as R     # noqa: E402
import tomlout as T    # noqa: E402

PARAM_HEADER = ["Key", "Symbol", "Meaning", "Unit", "Type", "Default", "Allowed range", "Source", "Tag", "Layer"]
PARAM_PREFIX = PARAM_HEADER[:6]
INDEX_HEADER = ["Key", "Type", "Unit", "Default", "Allowed range", "Item", "Definition", "Layer"]
ITEMS_HEADER = ["ID", "Description", "Role", "Result impact", "Status", "Default variant", "Other variants / enums",
                "Sources", "Chapter"]
ITEMS_HEADER_ALG = ["ID", "Description", "Layer", "Role", "Result impact", "Status", "Default variant",
                    "Other variants / enums", "Sources", "Chapter"]
ITEMS_PROSE = ("Description", "Sources", "Chapter")
USEDIF_HEADER = ["Item", "`used_if`", "Basis"]
COUNTS_STATUS = ["ACTIVE", "DEFERRED", "DEPRECATED"]
COUNTS_CLASS = ["STANDARD", "VALIDATION", "EXPERIMENTAL"]
DOCS_REL = "docs"
KEY_INDEX_FILE = "10_scenarios.md"
INDEX_FILE = "registry_index.md"
NOTE = "<br>"
DASH = "\u2014"
# Rows of other file kinds and placeholder rows: never managed, never compared (CH00 0.6.5).
UNMANAGED_PREFIXES = ("session.", "edfcal.", "pub.", "const.")
PLACEHOLDER = "<s>"
STANDARD_CLASS = "aircraft"

# Tables without a marker whose first column may name owner keys or item IDs. A table that is not listed here and
# is not managed must not hold such a row: it would be a row no tool compares with the owner files. An entry names
# one file and the header row as written there; the same header in another file is not exempt.
_ITEMS_A = "| ID | Content | Role | Result impact | Status | Default variant | Section |"
_ITEMS_B = "| ID | Purpose | Role | Result impact | Default variant | Section |"
UNMANAGED_TABLES = frozenset([
    # item overview tables at the head of the chapters
    ("02_system_architecture.md", _ITEMS_A),
    ("03_execution_semantics.md", _ITEMS_B),
    ("05_target_models.md", "| ID | Purpose | Role | Result impact | Status | Default variant | Section |"),
    ("06_radar_sensor_model.md", "| ID | Short name | Role | Result impact | Status | Default variant | Section |"),
    ("10_scenarios.md", _ITEMS_A),
    ("11_evaluation_metrics.md", _ITEMS_B),
    ("12_logs_manifest.md", _ITEMS_A),
    ("13_gui.md", "| ID | Description | Role | Result impact | Status | Default variant | Section |"),
    ("14_verification_validation.md", "| ID | Name | Role | Result impact | Status | Section |"),
    ("15_experiment_protocol.md", "| ID | Definition | Role | Result impact | Status | Default variant | Section |"),
    # CH08 policy examples and the TV-RRM-031 ParamDecl tables
    ("08_resource_management.md", "| `policy.plugins` | L1 | L2 | L3 | Policy name (Q-RAM examples are planned) |"),
    ("08_resource_management.md", "| Registry key | `key` | `type` | `unit` | `default_value` | `range` | `scope` |"),
    # CH09 algorithm overview tables
    ("09_scheduling_algorithms.md",
     "| ALG | Owned layers (`layers`) | L2 mode (`l2_mode`) | Short name | Compatible built-ins |"),
    ("09_scheduling_algorithms.md", "| ALG | `requires_may_change` | `reads_class_meta` |"),
    ("09_scheduling_algorithms.md", "| Entry | Decision kind | When reported |"),
    ("09_scheduling_algorithms.md", "| ALG | Layers | Family | Decision | Definition | Related real-time concept |"),
    # CH10 10.1.6a condition tables and the preset table of CH10
    ("10_scenarios.md", "| Configuration path | Field | Expression |"),
    ("10_scenarios.md", "| Item or parameter | `used_if` | Notes |"),
    ("10_scenarios.md", "| Value | Keys and defaults | Defined in |"),
    # CH12 manifest field tables, CH14 file field tables, appendix E field table
    ("12_logs_manifest.md", "| Path | Type | Meaning | Digest |"),
    ("12_logs_manifest.md", "| Path | Type | Meaning | Included in digest |"),
    ("14_verification_validation.md", "| Path | Type | Meaning |"),
    ("E_source_deviations.md", "| Field | Type | Required | Rule |"),
    # CH14 fixture fields of vv.harness and the verification matrix of 14.9.2
    ("14_verification_validation.md",
     "| Field | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag |"),
    # CH15 policy tables and the policy guide
    ("15_experiment_protocol.md",
     "| Policy | Adapted to this radar | Source/registry values | Declared without a selection rule | Sensitivity |"),
    ("15_experiment_protocol.md", "| Value | ALG | Evidence class | Sensitivity or reason for omission |"),
    ("choosing_a_policy.md", "| L1 plug-in | What it uses | What changes between looks |"),
    ("choosing_a_policy.md", "| L2 choice | Selection idea | What to inspect |"),
])

UNIT_MAP = {
    "-": DASH, "us": "\u00b5s", "s": "s", "m": "m", "km": "km", "mps": "m/s", "mps2": "m/s\u00b2",
    "mps3": "m/s\u00b3", "rad": "rad", "radps": "rad/s", "deg": "deg", "db": "dB", "dbsm": "dBsm",
    "m2": "m\u00b2", "m3ps2": "m\u00b3/s\u00b2", "m2ps4": "m\u00b2/s\u2074", "rad2ps2": "rad\u00b2/s\u00b2",
    "hz": "Hz", "j": "J", "w": "W", "k": "K", "jpk": "J/K", "prad": "rad\u207b\u00b9", "perm": "m\u207b\u00b9",
    "per_s": "s\u207b\u00b9", "kgpm2": "kg/m\u00b2", "bytes": "byte",
}

_PIPE = re.compile(r"(?<!\\)\|")
_QUOTE = re.compile(r"^((?:>[ \t]?)*)")
_SEP_CELL = re.compile(r"^:?-+:?$")
_FENCE = re.compile(r"^ {0,3}(`{3,}|~{3,})")
_MARK_LINE = re.compile(r"^<!--\s*registry:(.*?)\s*-->$")
_BACKTICKED = re.compile(r"`([^`]*)`")
_ID = re.compile(r"(?<![A-Za-z0-9_.-])(?:MDL|ALG|INF)-[A-Za-z0-9-]*-[vV][0-9]+(?![A-Za-z0-9_-])")
_NOTE = re.compile(r"<br\s*/?>", re.I)
_CLASS_KEY = re.compile(r"^track_class\.([^.<>*]+)\.(.+)$")
_LEN = re.compile(r"^(\d+)-(\d+)$")
_EOL = re.compile(r"\r\n|\n")


class DocError(R.InputError):
    """A document cannot be regenerated as it is (exit code 2)."""


# ---------------------------------------------------------------------------------------------- rendering

def unit_cell(unit):
    out = []
    for tok in unit.split(","):
        tok = tok.strip()
        if tok not in UNIT_MAP:
            raise DocError("unit token %r has no document spelling" % tok)
        out.append(UNIT_MAP[tok])
    return ", ".join(out)


def real_text(x):
    """Document spelling of a float: repr; an exponent is written without '+' and without leading zeros, and the
    mantissa always has a decimal point (1e-06 -> 1.0e-6)."""
    t = repr(float(x))
    if "inf" in t or "nan" in t:
        raise DocError("non-finite number %s" % t)
    if "e" in t:
        mant, exp = t.split("e")
        if "." not in mant:
            mant += ".0"
        return mant + "e" + str(int(exp))
    return t


def _element_type(typ):
    if typ.startswith("array<") and typ.endswith(">"):
        return typ[6:-1]
    return "any"


def literal(v, typ):
    """A default value in document spelling (the value's TOML type decides; `typ` tells enum values from strings)."""
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        if typ == "float64":
            return real_text(v)
        return str(v)
    if isinstance(v, float):
        if typ == "int64":
            raise DocError("float value %r for the type int64" % v)
        return real_text(v)
    if isinstance(v, str):
        if typ.startswith("enum{"):
            return v
        return T.string(v)
    if isinstance(v, list):
        et = _element_type(typ)
        return "[" + ", ".join(literal(x, et) for x in v) + "]"
    raise DocError("a default of TOML type %s has no document spelling" % type(v).__name__)


def _code(text):
    return "`" + text + "`"


def default_cell(fields, typ):
    """Generated part of a Default cell from the fields default, default_if, required_if, optional."""
    has_default = "default" in fields
    dif = fields.get("default_if")
    rif = fields.get("required_if")
    opt = fields.get("optional", False)
    if not isinstance(opt, bool):
        raise DocError("optional is not a boolean")
    if dif is not None and (not isinstance(dif, list) or not dif or
                            any(not isinstance(x, dict) or "when" not in x or "value" not in x for x in dif)):
        raise DocError("default_if is not a non-empty array of { when, value } tables")
    if rif is not None and not isinstance(rif, str):
        raise DocError("required_if is not a string")
    if has_default and dif is None and rif is None and not opt:
        return literal(fields["default"], typ)
    if not has_default and dif is None and rif is None:
        return "None" if opt else "None; required"
    if not has_default and dif is None and rif is not None and not opt:
        return "None; required if " + _code(rif)
    if not has_default and dif is not None and (opt != (rif is not None)):
        parts = ["%s if %s" % (literal(x["value"], typ), _code(x["when"])) for x in dif]
        parts.append("otherwise none" if rif is None else "required if " + _code(rif))
        return "; ".join(parts)
    present = [k for k in ("default", "default_if", "required_if", "optional") if k in fields]
    raise DocError("unsupported combination of default fields: %s" % ", ".join(present))


def range_cell(fields, typ):
    """Generated part of an Allowed range cell from the fields range, len, pattern."""
    parts = []
    rng = fields.get("range", "")
    if rng:
        try:
            float(rng)
            parts.append(rng + " (fixed)")
        except ValueError:
            parts.append(rng)
    ln = fields.get("len")
    if ln:
        m = _LEN.match(ln)
        if m:
            a, b = m.group(1), m.group(2)
            if a == b:
                parts.append("Length " + a)
            elif a == "0" and typ == "string":
                parts.append("At most %s characters" % b)
            else:
                parts.append("Length %s to %s" % (a, b))
        elif ln.startswith("=") and len(ln) > 1:
            parts.append("Length of " + _code(ln[1:]))
        else:
            raise DocError("len %r has no document spelling" % ln)
    pat = fields.get("pattern")
    if pat:
        parts.append(_code(pat))
    return "; ".join(parts) if parts else DASH


def tag_cell(param):
    tags = param.get("tags")
    if tags:
        return " + ".join("[%s]" % t for t in tags)
    if param.get("tag"):
        return "[%s]" % param["tag"]
    return DASH


def layer_cell(rec):
    if "layer" not in rec:
        raise DocError("no layer")
    return rec["layer"] + (" \u00b7 experimental" if rec.get("class") == "EXPERIMENTAL" else "")


# Fields of a parameter that a class_values element replaces for its class (CH02 2.8.1): the element's range, and
# its default or no default at all (the class is then declared in the configuration).
_CLASS_REPLACED = ("default", "default_if", "required_if", "optional", "range")


def _merged(param, element):
    """Fields of one class: the parameter's fields, with the default and the range of its class_values element
    when it has one (no element: the parameter's own fields serve the class)."""
    out = {k: v for k, v in param.items() if k != "class_values"}
    if element is not None:
        for k in _CLASS_REPLACED:
            out.pop(k, None)
        for k in ("default", "range"):
            if k in element:
                out[k] = element[k]
    return out


def per_class(param, scope, fn):
    """A cell of a parameter declared per class: every documented class, then the other classes."""
    base = fn(param, param["type"])
    shown = [cv for cv in param.get("class_values", []) if cv["class"] not in scope.classes]
    if not shown:
        return base
    parts = ["%s: %s" % (cv["class"], fn(_merged(param, cv), param["type"])) for cv in shown]
    parts.append("other classes: " + base)
    return "; ".join(parts)


def variant_text(entry, v):
    marks = []
    if v["class"] == "VALIDATION":
        marks.append("validation")
    elif v["class"] == "EXPERIMENTAL":
        marks.append("experimental")
    elif v["class"] != "STANDARD":
        raise DocError("variant %s:%s has the unknown class %s" % (entry["id"], v["name"], v["class"]))
    if entry["status"] == "ACTIVE" and v["implemented"] is False:
        marks.append("not implemented")
    return _code(v["name"]) + (" (%s)" % ", ".join(marks) if marks else "")


def default_variant_cell(entry):
    for v in entry["variant"]:
        if v["name"] == entry["default_variant"]:
            return variant_text(entry, v)
    raise DocError("entry %s: default_variant %s is not a variant" % (entry["id"], entry["default_variant"]))


def other_variants_cell(entry):
    others = [variant_text(entry, v) for v in entry["variant"] if v["name"] != entry["default_variant"]]
    return ", ".join(others) if others else DASH


def layers_cell(entry):
    layers = entry.get("layers")
    return "+".join(layers) if layers else DASH


# ------------------------------------------------------------------------------------------ key resolution

class Target:
    """What one key of a parameter table resolves to. kind: 'param' (registry parameter under its own name),
    'class' (a registry parameter for one named class), 'struct' (structure element)."""

    def __init__(self, kind, key, rec, cls=None):
        self.kind = kind
        self.key = key
        self.rec = rec
        self.cls = cls

    def fields(self):
        if self.kind != "class":
            return self.rec
        element = None
        for cv in self.rec.get("class_values", []):
            if cv["class"] == self.cls:
                element = cv
        return _merged(self.rec, element)


def resolve_key(key, owners):
    """Owner record of a key written in a parameter table: (a) a registry parameter of that name; (b)
    track_class.<c>.<name> with <c> a class of a class_values list or the standard class -> the parameter
    track_class.<class>.<name> for that class; (c) a structure element (`<class>` stands for `*`)."""
    if key in owners.params:
        return Target("param", key, owners.params[key])
    m = _CLASS_KEY.match(key)
    if m and (m.group(1) in owners.classes or m.group(1) == STANDARD_CLASS):
        generic = "track_class.<class>." + m.group(2)
        if generic in owners.params:
            return Target("class", key, owners.params[generic], m.group(1))
    spath = key.replace("<class>", "*")
    if spath in owners.structure:
        return Target("struct", key, owners.structure[spath])
    return None


def is_unmanaged_key(key):
    return key.startswith(UNMANAGED_PREFIXES) or PLACEHOLDER in key


def param_cells(target, scope):
    """Machine cells of a parameter-table row for one key: column name -> generated part."""
    rec = target.rec
    typ = rec["type"]
    out = {"Unit": unit_cell(rec["unit"]), "Type": typ}
    if target.kind == "param" and rec.get("class_values"):
        out["Default"] = per_class(rec, scope, default_cell)
        out["Allowed range"] = per_class(rec, scope, range_cell)
    else:
        f = target.fields()
        out["Default"] = default_cell(f, typ)
        out["Allowed range"] = range_cell(f, typ)
    if target.kind != "struct":
        out["Tag"] = tag_cell(rec)
    out["Layer"] = layer_cell(rec)
    return out


def index_cells(key, owners, scope):
    p = owners.params[key]
    typ = p["type"]
    item = p.get("item")
    if not isinstance(item, list) or not item:
        raise DocError("no item")
    if not isinstance(p.get("doc"), str):
        raise DocError("no doc")
    return {"Key": _code(key), "Type": typ, "Unit": unit_cell(p["unit"]),
            "Default": per_class(p, scope, default_cell), "Allowed range": per_class(p, scope, range_cell),
            "Item": item[0], "Definition": p["doc"], "Layer": layer_cell(p)}


def index_members(owners, scope):
    """Keys of the key index in the order in which missing rows are appended."""
    keys = [k for k, p in owners.params.items()
            if p.get("files") and k not in scope.keys and not R.is_extension(owners.param_entry[k]["id"])]
    keys.sort(key=lambda k: (owners.params[k].get("doc", "").encode(),
                             (owners.params[k].get("item") or [""])[0].encode(), owners.param_pos[k]))
    return keys


def item_members(owners, scope, domain):
    ids = [e["id"] for e in owners.entries
           if not R.is_extension(e["id"]) and e["id"] not in scope.items and R.domain_of(e["id"]) == domain]
    ids.sort(key=lambda s: s.encode())
    return ids


def item_cells(entry, domain):
    out = {"ID": entry["id"], "Role": entry["role"], "Result impact": entry["result_impact"],
           "Status": entry["status"], "Default variant": default_variant_cell(entry),
           "Other variants / enums": other_variants_cell(entry)}
    if domain == "ALG":
        out["Layer"] = layers_cell(entry)
    return out


def counts_rows(owners, scope, which):
    """Rows of a count table: one per domain in the fixed order, then the total."""
    cols = COUNTS_STATUS if which == "status" else COUNTS_CLASS
    table = {d: [0] * len(cols) for d in R.DOMAINS}
    for e in owners.entries:
        if R.is_extension(e["id"]) or e["id"] in scope.items:
            continue
        d = R.domain_of(e["id"])
        if d not in table:
            raise DocError("entry %s: the domain %s has no row in the count tables" % (e["id"], d))
        if which == "status":
            if e["status"] not in cols:
                raise DocError("entry %s: unknown status %s" % (e["id"], e["status"]))
            table[d][cols.index(e["status"])] += 1
        else:
            for v in e["variant"]:
                if v["class"] not in cols:
                    raise DocError("variant %s:%s: unknown class %s" % (e["id"], v["name"], v["class"]))
                table[d][cols.index(v["class"])] += 1
    rows = []
    total = [0] * len(cols)
    for d in R.DOMAINS:
        rows.append([d] + [str(n) for n in table[d]] + [str(sum(table[d]))])
        total = [a + b for a, b in zip(total, table[d])]
    rows.append(["Total"] + [str(n) for n in total] + [str(sum(total))])
    return ["Domain"] + cols + ["Total"], rows


# ------------------------------------------------------------------------------------------- table reader

def split_text(text):
    """Lines of a text and their line ends, taken from the text itself (never translated)."""
    lines, eols = [], []
    pos = 0
    for m in _EOL.finditer(text):
        lines.append(text[pos:m.start()])
        eols.append(m.group(0))
        pos = m.end()
    if pos < len(text):
        lines.append(text[pos:])
        eols.append("")
    return lines, eols


def quote_split(line):
    m = _QUOTE.match(line)
    return m.group(1), line[m.end():]


def raw_cells(body):
    """Raw cell texts of a row line (between unescaped pipes), or None when the line is not a table row."""
    core = body.rstrip()
    if len(core) < 2 or not core.startswith("|"):
        return None
    parts = _PIPE.split(core)
    if len(parts) < 3 or parts[0] != "" or parts[-1] != "":
        return None
    return parts[1:-1]


def escape_cell(text):
    """Generated text as it stands in a row: every '|' gets a backslash, also one that follows a backslash, so
    that removing one backslash before each '|' gives the text back."""
    return text.replace("|", "\\|")


def row_text(cells):
    return "| " + " | ".join(cells) + " |"


def separator_text(n):
    return "|" + "---|" * n


class Table:
    """One block of consecutive row lines. proper is False for a block without header and separator rows."""

    def __init__(self, start, end, prefix, cells, proper):
        self.start = start        # first line of the block
        self.end = end            # one past its last line; the block stops at the first line that is not a row
        self.prefix = prefix
        self.cells = cells        # raw cells per line of the block
        self.proper = proper
        self.marker = None        # (line index, kind, argument)

    @property
    def first_row(self):
        return self.start + 2 if self.proper else self.start

    def header(self):
        return [c.strip() for c in self.cells[0]]

    def unfinished(self, lines):
        """Index of the line below the block when that line holds text, else None. A table ends at a blank line
        (or at the end of the file). A line with text right below the last row is a row written without its
        outer pipes, or a table that was never closed; either way it would fall out of the table unseen."""
        if self.end < len(lines) and quote_split(lines[self.end])[1].strip() != "":
            return self.end
        return None


def find_tables(lines):
    """Table blocks outside fenced code, and the marker lines outside fenced code."""
    tables, markers = [], []
    fence = None
    i, n = 0, len(lines)
    while i < n:
        prefix, body = quote_split(lines[i])
        m = _FENCE.match(body)
        if fence is not None:
            if m and m.group(1)[0] == fence[0] and len(m.group(1)) >= len(fence) \
                    and body[m.end():].strip() == "":
                fence = None
            i += 1
            continue
        if m:
            fence = m.group(1)
            i += 1
            continue
        mm = _MARK_LINE.match(body.strip())
        if mm:
            markers.append((i, mm.group(1)))
            i += 1
            continue
        cells = raw_cells(body)
        if cells is None:
            i += 1
            continue
        block = [cells]
        j = i + 1
        while j < n:
            p2, b2 = quote_split(lines[j])
            c2 = raw_cells(b2) if p2 == prefix else None
            if c2 is None:
                break
            block.append(c2)
            j += 1
        proper = (len(block) >= 2 and len(block[1]) == len(block[0])
                  and all(_SEP_CELL.match(c.strip()) for c in block[1]))
        tables.append(Table(i, j, prefix, block, proper))
        i = j
    return tables, markers


def attach_markers(name, lines, tables, markers):
    """Give each marker to the table below it; exactly one blank line stands between them."""
    by_start = {t.start: t for t in tables}
    for idx, arg in markers:
        k = idx + 1
        while k < len(lines) and quote_split(lines[k])[1].strip() == "":
            k += 1
        t = by_start.get(k)
        if t is None or not t.proper:
            raise DocError("%s/%s:%d: the marker registry:%s has no table below it" %
                           (DOCS_REL, name, idx + 1, arg))
        if k != idx + 2:
            raise DocError("%s/%s:%d: %d blank lines between the marker registry:%s and its table, exactly one "
                           "is required" % (DOCS_REL, name, idx + 1, k - idx - 1, arg))
        if t.marker is not None:
            raise DocError("%s/%s:%d: two markers above one table" % (DOCS_REL, name, idx + 1))
        words = arg.split(" ")
        kind = words[0]
        rest = " ".join(words[1:])
        if (kind in ("params", "key-index", "used-if") and rest == "") or \
                (kind == "items" and rest in R.DOMAINS) or (kind == "counts" and rest in ("status", "class")):
            t.marker = (idx, kind, rest)
        else:
            raise DocError("%s/%s:%d: unknown marker registry:%s" % (DOCS_REL, name, idx + 1, arg))


def marker_text(kind, rest=""):
    return "<!-- registry:%s -->" % (kind + (" " + rest if rest else ""))


def is_param_header(header):
    return header[:6] == PARAM_PREFIX


def note_of(cell):
    """The author's note of a machine cell: the text from the first line-break tag on ('' when there is none)."""
    m = _NOTE.search(cell)
    return cell[m.start():] if m else ""


def keep_note(ctx, old, generated):
    """The standing rule of a machine cell: generated part, then the author's note unchanged."""
    return generated + note_of(old)


def holds_owner_names(cell, owners):
    """True when a first cell holds an owner key or an item ID: the cell consists of backticked names, item IDs and
    the separators `,` `/` `;` only, and one backticked name is an owner key or the cell names a registry entry.
    Extension entries and their parameters never count."""
    rest = _ID.sub("", _BACKTICKED.sub("", cell))
    if rest.strip(" ,/;") != "":
        return False
    for name in _BACKTICKED.findall(cell):
        target = resolve_key(name, owners)
        if target is None:
            continue
        if target.kind == "struct" or not R.is_extension(owners.param_entry[target.rec["key"]]["id"]):
            return True
    return any(x in owners.entry_by_id and not R.is_extension(x) for x in _ID.findall(cell))


# ---------------------------------------------------------------------------------------------- generator

class Change:
    """One difference between a document and its regenerated text. kind: cell, marker, header, separator,
    row-added, row-deleted. line: 1-based line of the input text the change belongs to."""

    def __init__(self, kind, file, line, ident, column, old, new):
        self.kind = kind
        self.file = file
        self.line = line
        self.ident = ident
        self.column = column
        self.old = old
        self.new = new

    def text(self):
        return "%s/%s:%d %s %s: %s | %s" % (DOCS_REL, self.file, self.line, self.ident, self.column, self.old,
                                            self.new)


class Generator:
    def __init__(self, owners, scope, prune=False, merge=None):
        self.owners = owners
        self.scope = scope
        self.prune = prune
        self.merge = merge or keep_note
        self.problems = []
        self.inventory = []      # (file, kind, argument) of every managed table that is not a params table
        self.counts = {"params tables": 0, "params rows managed": 0, "params rows untouched": 0,
                       "key-index rows": 0, "items rows": 0, "used-if rows": 0}

    # -- one file

    def generate(self, name, text):
        """New text of one document and the list of changes."""
        self.name = name
        self.changes = []
        lines, eols = split_text(text)
        self.lines = lines
        tables, markers = find_tables(lines)
        attach_markers(name, lines, tables, markers)
        self.table_at = {t.start: t for t in tables}
        self.replace = {}
        self.insert = {}        # line index -> lines inserted before it
        self.delete = set()
        for t in tables:
            try:
                self._table(t)
            except DocError as e:
                self.problems.append(str(e))
        if not self.replace and not self.insert and not self.delete:
            return text, []
        # The line end of new lines is the first one of the file; the last line keeps the file's final state.
        eol = next((e for e in eols if e), "\n")
        out = []
        for i in range(len(lines) + 1):
            for new in self.insert.get(i, ()):
                out.append([new, eol])
            if i < len(lines) and i not in self.delete:
                out.append([self.replace.get(i, lines[i]), eols[i]])
        for pair in out[:-1]:
            if pair[1] == "":
                pair[1] = eol
        if out:
            out[-1][1] = eols[-1]
        return "".join(a + b for a, b in out), self.changes

    def _change(self, kind, line, ident, column, old, new):
        self.changes.append(Change(kind, self.name, line + 1, ident, column, old, new))

    def _where(self, line):
        return "%s/%s:%d" % (DOCS_REL, self.name, line + 1)

    def _closed(self, t, what):
        """A table that is generated or compared ends at a blank line (exit code 2 otherwise)."""
        k = t.unfinished(self.lines)
        if k is not None:
            raise DocError("%s: the line follows a row of %s directly and is not a row with outer pipes; such a "
                           "table ends at a blank line only: %s" %
                           (self._where(k), what, quote_split(self.lines[k])[1].strip()[:120]))

    def _settled(self, t, what, placed):
        """No row stands detached below a generated table: the first line with text after the blank lines that end
        the table is not a row cut off from it, that is a line that begins or ends with a pipe or holds two
        unescaped pipes and does not begin the next table. A table whose rows the authors place (`placed`: a
        parameter table, the used_if table) holds at least one row; the rows of the key index, the item tables and
        the count tables are written here and may all be missing. Exit code 2 otherwise."""
        if placed and t.end - t.start <= 2:
            raise DocError("%s: %s has a header and no row" % (self._where(t.start), what))
        k = t.end
        while k < len(self.lines) and quote_split(self.lines[k])[1].strip() == "":
            k += 1
        if k == t.end or k == len(self.lines):
            return
        follow = self.table_at.get(k)
        if follow is not None and follow.proper:
            return
        body = quote_split(self.lines[k])[1].strip()
        if body.startswith("|") or body.endswith("|") or len(_PIPE.findall(body)) >= 2:
            raise DocError("%s: the line stands detached by a blank line below %s and reads as one of its rows; "
                           "keep the rows together: %s" % (self._where(k), what, body[:120]))

    def _table(self, t):
        if not t.proper:
            self._unmanaged(t)
            return
        header = t.header()
        if t.marker is None:
            if is_param_header(header):
                self._closed(t, "a parameter table")
                self._settled(t, "a parameter table", True)
                self._place_marker(t, "params")
                self._params(t)
            else:
                self._unmanaged(t)
            return
        kind, rest = t.marker[1], t.marker[2]
        self._closed(t, "the table under %s" % marker_text(kind, rest))
        self._settled(t, "the table under %s" % marker_text(kind, rest), kind in ("params", "used-if"))
        if kind == "params":
            if not is_param_header(header):
                raise DocError("%s: the table under registry:params is not a parameter table" %
                               self._where(t.start))
            self._params(t)
            return
        self.inventory.append((self.name, kind, rest))
        if kind == "key-index":
            self._key_index(t)
        elif kind == "items":
            self._items(t, rest)
        elif kind == "used-if":
            self._used_if(t)
        else:
            self._counts(t, rest)

    def _unmanaged(self, t):
        header = row_text(t.header()) if t.proper else None
        if (self.name, header) in UNMANAGED_TABLES:
            self._closed(t, "the table with the header %s" % header[:60])
            return
        for k in range(t.first_row - t.start, t.end - t.start):
            if t.cells[k] and holds_owner_names(t.cells[k][0], self.owners):
                what = "a table without a marker" if t.proper else "a table fragment without a header"
                raise DocError("%s: the row of %s stands in %s; no tool compares it with the owner files"
                               % (self._where(t.start + k), t.cells[k][0].strip(), what))

    def _place_marker(self, t, kind, rest=""):
        new = []
        if t.start > 0 and quote_split(self.lines[t.start - 1])[1].strip() != "":
            new.append(t.prefix.rstrip())
            blank = t.prefix.rstrip()
        else:
            blank = self.lines[t.start - 1] if t.start > 0 else t.prefix.rstrip()
        text = marker_text(kind, rest)
        new.append(t.prefix + text)
        new.append(blank)
        self.insert.setdefault(t.start, []).extend(new)
        self._change("marker", t.start, kind + (" " + rest if rest else ""), "marker", "(none)", text)

    def _head(self, t, header):
        """Generated header row and separator row."""
        n = len(header)
        want = t.prefix + row_text(header)
        if self.lines[t.start] != want:
            self.replace[t.start] = want
            self._change("header", t.start, "table", "header", quote_split(self.lines[t.start])[1], row_text(header))
        want = t.prefix + separator_text(n)
        if self.lines[t.start + 1] != want:
            self.replace[t.start + 1] = want
            self._change("separator", t.start + 1, "table", "separator",
                         quote_split(self.lines[t.start + 1])[1], separator_text(n))

    def _rows(self, t, n):
        """(line index, raw cells) of every data row; a row with another cell count is an error."""
        out = []
        for k in range(2, t.end - t.start):
            if len(t.cells[k]) != n:
                raise DocError("%s: the row has %d cells, its table has %d columns" %
                               (self._where(t.start + k), len(t.cells[k]), n))
            out.append((t.start + k, t.cells[k]))
        return out

    def _write_row(self, t, line, raw, new_cells):
        """Replace the changed cells of one row; untouched cells keep their bytes."""
        if not new_cells:
            return
        segs = list(raw)
        for col, text in new_cells.items():
            segs[col] = " " + text + " "
        body = quote_split(self.lines[line])[1]
        trail = body[len(body.rstrip()):]
        self.replace[line] = t.prefix + "|" + "|".join(segs) + "|" + trail

    def _machine(self, t, line, raw, header, ident, cells, targets=None):
        """Apply the generated parts `cells` (column name -> text) to one row."""
        new_cells = {}
        for col, name in enumerate(header):
            if name not in cells:
                continue
            old = raw[col].strip()
            gen = escape_cell(cells[name])
            ctx = {"file": self.name, "line": line + 1, "ident": ident, "column": name, "targets": targets,
                   "table": t.marker[1] if t.marker else "params"}
            new = self.merge(ctx, old, gen)
            if new != old:
                new_cells[col] = new
                self._change("cell", line, ident, name, old, new)
        self._write_row(t, line, raw, new_cells)

    # -- parameter tables

    def _params(self, t):
        header = t.header()
        if len(header) != len(PARAM_HEADER):
            raise DocError("%s: a parameter table has %d columns, not %d" %
                           (self._where(t.start), len(header), len(PARAM_HEADER)))
        self._head(t, PARAM_HEADER)
        self.counts["params tables"] += 1
        for line, raw in self._rows(t, len(PARAM_HEADER)):
            try:
                self._param_row(t, line, raw)
            except DocError as e:
                self.problems.append(str(e))

    def _param_row(self, t, line, raw):
        # The Key cell holds keys in backticks separated by commas and nothing else: a word beside the keys would
        # attribute the row's values to a name that is not compared.
        parts = [x.strip() for x in raw[0].split(",")]
        if not all(len(x) > 2 and x[0] == x[-1] == "`" and "`" not in x[1:-1] for x in parts):
            raise DocError("%s: the Key cell %s is not a list of keys in backticks separated by commas" %
                           (self._where(line), raw[0].strip()[:120]))
        keys = [x[1:-1] for x in parts]
        if all(is_unmanaged_key(k) for k in keys):
            self.counts["params rows untouched"] += 1
            return
        targets = []
        for k in keys:
            tg = resolve_key(k, self.owners)
            if tg is None:
                raise DocError("%s: unknown key %s in a managed table" % (self._where(line), k))
            targets.append(tg)
        cells = None
        for tg in targets:
            try:
                c = param_cells(tg, self.scope)
            except DocError as e:
                raise DocError("%s: %s: %s" % (self._where(line), tg.key, e)) from None
            if cells is None:
                cells = c
            elif c != cells:
                diff = sorted(k for k in set(c) | set(cells) if c.get(k) != cells.get(k))
                raise DocError("%s: the keys %s share a row but differ in %s; split the row" %
                               (self._where(line), ", ".join(keys), ", ".join(diff)))
        self.counts["params rows managed"] += 1
        self._machine(t, line, raw, PARAM_HEADER, ",".join(keys), cells, targets)

    # -- key index

    def _key_index(self, t):
        if len(t.header()) != len(INDEX_HEADER):
            raise DocError("%s: the key index has %d columns, not %d" %
                           (self._where(t.start), len(t.header()), len(INDEX_HEADER)))
        self._head(t, INDEX_HEADER)
        members = index_members(self.owners, self.scope)
        want = set(members)
        seen = {}
        for line, raw in self._rows(t, len(INDEX_HEADER)):
            names = _BACKTICKED.findall(raw[0])
            if len(names) != 1 or raw[0].strip() != _code(names[0]):
                self.problems.append("%s: the Key cell of an index row must be one key in backticks" %
                                     self._where(line))
                continue
            key = names[0]
            if key in seen:
                self.problems.append("%s: the key %s already has the index row at line %d" %
                                     (self._where(line), key, seen[key] + 1))
                continue
            seen[key] = line
            if key not in want:
                self._foreign(t, line, raw, key, key in self.owners.params,
                              [c for c in raw if note_of(c)], "key")
                continue
            try:
                cells = index_cells(key, self.owners, self.scope)
            except DocError as e:
                self.problems.append("%s: %s: %s" % (self._where(line), key, e))
                continue
            self.counts["key-index rows"] += 1
            self._machine(t, line, raw, INDEX_HEADER, key, cells)
        added = []
        for key in members:
            if key in seen:
                continue
            try:
                cells = index_cells(key, self.owners, self.scope)
            except DocError as e:
                self.problems.append("%s/%s: %s: %s" % (DOCS_REL, self.name, key, e))
                continue
            text = row_text([escape_cell(cells[h]) for h in INDEX_HEADER])
            added.append(t.prefix + text)
            self.counts["key-index rows"] += 1
            self._change("row-added", t.end - 1, key, "row", "(none)", text)
        if added:
            self.insert.setdefault(t.end, []).extend(added)

    def _foreign(self, t, line, raw, ident, known, kept, what):
        """A row of a synced table whose key or ID is not a member of the table."""
        if not self.prune and (kept or not known):
            if not known:
                self.problems.append("%s: unknown %s %s in a managed table" % (self._where(line), what, ident))
            else:
                self.problems.append("%s: the row of %s does not belong to this table and holds prose or a note; "
                                     "it is deleted only with --prune" % (self._where(line), ident))
            return
        self.delete.add(line)
        self._change("row-deleted", line, ident, "row", quote_split(self.lines[line])[1], "(deleted)")

    # -- item tables

    def _items(self, t, domain):
        header = ITEMS_HEADER_ALG if domain == "ALG" else ITEMS_HEADER
        if len(t.header()) != len(header):
            raise DocError("%s: the item table of %s has %d columns, not %d" %
                           (self._where(t.start), domain, len(t.header()), len(header)))
        self._head(t, header)
        members = item_members(self.owners, self.scope, domain)
        want = set(members)
        seen = {}
        for line, raw in self._rows(t, len(header)):
            item_id = raw[0].strip()
            if item_id in seen:
                self.problems.append("%s: the item %s already has the row at line %d" %
                                     (self._where(line), item_id, seen[item_id] + 1))
                continue
            seen[item_id] = line
            if item_id not in want:
                prose = [raw[c] for c, h in enumerate(header)
                         if (h in ITEMS_PROSE and raw[c].strip() not in ("", DASH)) or note_of(raw[c])]
                self._foreign(t, line, raw, item_id or "(empty ID cell)", item_id in self.owners.entry_by_id,
                              prose, "item ID")
                continue
            try:
                cells = item_cells(self.owners.entry_by_id[item_id], domain)
            except DocError as e:
                self.problems.append("%s: %s" % (self._where(line), e))
                continue
            self.counts["items rows"] += 1
            self._machine(t, line, raw, header, item_id, cells)
        added = []
        for item_id in members:
            if item_id in seen:
                continue
            try:
                cells = item_cells(self.owners.entry_by_id[item_id], domain)
            except DocError as e:
                self.problems.append("%s/%s: %s" % (DOCS_REL, self.name, e))
                continue
            text = row_text([escape_cell(cells.get(h, DASH)) for h in header])
            added.append(t.prefix + text)
            self.counts["items rows"] += 1
            self._change("row-added", t.end - 1, item_id, "row", "(none)", text)
        if added:
            self.insert.setdefault(t.end, []).extend(added)

    # -- used_if table

    def _used_if(self, t):
        if len(t.header()) != len(USEDIF_HEADER):
            raise DocError("%s: the used_if table has %d columns, not %d" %
                           (self._where(t.start), len(t.header()), len(USEDIF_HEADER)))
        self._head(t, USEDIF_HEADER)
        for line, raw in self._rows(t, len(USEDIF_HEADER)):
            ids = [x.strip() for x in raw[0].split(",")]
            values = []
            bad = False
            for item_id in ids:
                e = self.owners.entry_by_id.get(item_id)
                if e is None:
                    self.problems.append("%s: unknown item ID %s in a managed table" %
                                         (self._where(line), item_id or "(empty)"))
                    bad = True
                elif not isinstance(e.get("used_if"), str):
                    self.problems.append("%s: the entry %s has no used_if" % (self._where(line), item_id))
                    bad = True
                else:
                    values.append(e["used_if"])
            if bad:
                continue
            if len(set(values)) != 1:
                self.problems.append("%s: the items %s share a row but differ in used_if; split the row" %
                                     (self._where(line), ", ".join(ids)))
                continue
            self.counts["used-if rows"] += 1
            self._machine(t, line, raw, USEDIF_HEADER, ",".join(ids), {"`used_if`": _code(values[0])})

    # -- count tables

    def _counts(self, t, which):
        header, rows = counts_rows(self.owners, self.scope, which)
        # A row of another width is not a count row that could be regenerated in place: the table is damaged.
        self._rows(t, len(header))
        want = [t.prefix + row_text(header), t.prefix + separator_text(len(header))]
        want.extend(t.prefix + row_text(r) for r in rows)
        have = self.lines[t.start:t.end]
        if have == want:
            return
        ident = "counts " + which
        if len(have) == len(want):
            for k, (a, b) in enumerate(zip(have, want)):
                if a == b:
                    continue
                self.replace[t.start + k] = b
                old = raw_cells(quote_split(a)[1]) or []
                new = raw_cells(quote_split(b)[1]) or []
                if k >= 2 and len(old) == len(new) and old[0].strip() == new[0].strip():
                    for c in range(1, len(new)):
                        if old[c].strip() != new[c].strip():
                            self._change("cell", t.start + k, ident + " " + new[0].strip(), header[c],
                                         old[c].strip(), new[c].strip())
                else:
                    self._change("cell", t.start + k, ident, "row", quote_split(a)[1], quote_split(b)[1])
            return
        for k in range(t.start, t.end):
            self.delete.add(k)
        self.insert.setdefault(t.end, []).extend(want)
        self._change("cell", t.start, ident, "table", "%d lines" % len(have), "%d lines" % len(want))

    # -- after all files

    def check_inventory(self):
        """The fixed set of managed tables that are not parameter tables (exit code 2 when it differs)."""
        want = [(KEY_INDEX_FILE, "key-index", ""), (INDEX_FILE, "used-if", ""),
                (INDEX_FILE, "counts", "status"), (INDEX_FILE, "counts", "class")]
        want.extend((INDEX_FILE, "items", d) for d in R.DOMAINS)
        have = list(self.inventory)
        for w in want:
            n = have.count(w)
            if n != 1:
                self.problems.append("%s/%s: %d tables under %s, exactly one is required" %
                                     (DOCS_REL, w[0], n, marker_text(w[1], w[2])))
        for h in have:
            if h not in want:
                self.problems.append("%s/%s: the marker %s does not belong in this file" %
                                     (DOCS_REL, h[0], marker_text(h[1], h[2])))
