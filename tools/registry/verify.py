# SPDX-License-Identifier: MIT
"""Independent check of the registry owners against the derived files.

Reads the owner files (registry/*.toml, schemas/structure.toml, the two manifest
schema files), the derived schema (schemas/config.schema.toml) and the documents under docs, and compares
IDs, keys and typed values. It shares no code with the generator: it has its own TOML loading, its own
Markdown table reader and its own typed parser of table cells.

    python -I -B tools/registry/verify.py --tree <root> [--release] [--only owners]

Checks:
   1  every MDL / ALG / INF ID named in docs (outside tv-input, tv-output and fixture fences; ALG-EXT-
      excepted) is a registry entry
   2  every entry has exactly one defining heading in its chapter file
   3  registry_index.md: item rows (ID set, role, result impact, status, default variant, variants, class and
      not-implemented marks, layers), the used_if table and the two count tables, which are recomputed
   4  config.schema.toml: path set and every field of every element against the owners
   5  every key of a parameter table is an owner key; every owner key has a row in its chapter file; the key
      index lists exactly the registry parameters that have files
   6  the Unit, Type, Default, Allowed range, Tag and Layer cells of those rows, read by the key's type
   7  the two json blocks of CH12 against the manifest schema files: the bytes between the fences are the
      bytes of the file
   9  every item section holds exactly one Role / Result impact / Status line, and its fields agree with the
      entry; the default variant that each Variants declaration of the section names (on the line, or in the
      variant table below it, after blank lines) is the default of the entry; a declaration that cannot be read,
      or whose name and word default are separated by a negation (not, no, never, n't), is a disagreement
  10  the two tables of CH10 10.1.6a. The condition table holds one row for every key of COND_TABLE_KEYS and no
      other key; default, default_if, required_if and optional of every key of a row, each on its own: every
      field the owner has is stated by the row, a field the row denies ("No `default`") is absent from the
      owner. The used_if table: the used_if of every item and parameter; the collective row of the ACTIVE ALG
      items is there when an ACTIVE built-in ALG entry exists
  11  the two ParamDecl tables of CH08, in the part of CH08 that defines TV-RRM-031: every cell as the exact
      string of CH08 8.6.4, and every payload printable ASCII
  12  per-value classes: in one clause of the Meaning cell of every chapter row of the key, each non-STANDARD
      value is named in backticks and the word for its class follows it with no other backticked text and no
      negation between (clauses are not split inside parentheses or after e.g. and i.e.)
  13  the scalar tag of a parameter or variant is the weakest element of its tags (CH02 2.8.1)
  14  the item overview tables at the head of the chapters: Role, Result impact, Status, Default variant; the
      overview tables of a chapter file list every entry of that chapter exactly once and no other entry
  15  in the reference fields of an entry (REF_FIELDS), every EQ-, TV-, TST- and REQ- identifier occurs in docs
      outside HTML comments and every ADR- identifier begins a heading of docs/D_design_decisions.md; every
      PRM- identifier of the deviation list of an entry is defined in docs/E_source_deviations.md (a heading
      begins with it, or it is the whole first cell of a table row); EXT:<label> elements are not looked up.
      An extension's validation.tst can also name its local TST-ALG-9xx registration test.
  16  every ACTIVE entry names at least one non-blank element in citations or one ADR-<digits> (or, in an
      ALG-EXT- entry, EXT:<label>) element in adr; an adr element of another form is a disagreement
  17  no registry parameter that has a default (default, a value of default_if, or a default of a class_values
      element) has evidence tags that lie entirely within U and B (its tags when present, else its scalar tag; a
      parameter without either is not checked)

Every check is fatal. Checks 4, 13, 16 and 17 read only the owner files and the schema. They also run with
--only owners.

The owner files are checked for the shapes the checks rely on (arrays of tables, arrays of strings, strings).
The first item of a parameter must be the entry that holds it. No owner string that is written into a machine
cell of the documents may hold a backtick, a line-break tag or a line break (LF or CR): see PARAM_CELL_FIELDS
and ENTRY_CELL_FIELDS, every string of a class_values element and the name of a variant. A scalar tag is one of
TAG_ORDER; a variant, and a parameter with default or default_if, has one. A class_values element holds class,
range and optionally default, nothing else; without default its class has no default (the parameter's default
fields do not reach it) and is declared in the configuration. An integer outside the signed 64-bit range of
TOML 1.0 is refused with its file and key. All of these are input errors.

A table under a marker line "<!-- registry:<kind> -->" is read strictly: the text of a machine cell before the
first <br> must be in a generated form (anything else is a structure error) and the text after it is a note.
The marker stands above the header row with exactly one blank line between them. The marker inventory is
fixed: one key index in 10_scenarios.md; eleven item tables, one used_if table and two count tables in
registry_index.md; every ten-column parameter table carries the params marker. Every row of such a table has
both outer pipes and the table ends at a blank line: a line with text right below a row is a structure error,
never the silent end of the table. The first line with text after the blank lines below such a table must not
look like a detached row (it begins or ends with a pipe or holds two unescaped pipes) unless it is the header
of another table, and a parameter table or the used_if table holds at least one row. The Key cell of a ten-column row is one or more backticked keys
separated by commas. The end rule holds for the unmarked tables listed in UNMANAGED_TABLES, which are the only
unmarked tables that may hold a row naming an owner key or a registry ID, each in its own file.

A committed schema that is missing or cannot be read as generated output (not UTF-8, not TOML, no array of
element tables with string paths) is a disagreement.

A documentation folder without any marker line is a structure error.

Names listed in tools/registry/doc_scope.toml (owner content the documents do not show) are left out of
checks 2, 3, 5, 10, 12, 14 and 15; a listed name in a cell of an unmarked table, in a Key cell or ID cell of a
managed table, or in a defining heading of any document, is a disagreement. Entries whose ID starts with
ALG-EXT- and their parameters are exempt from every document check except check 15, not from checks 4, 13, 16
and 17.

Exit codes: 0 agreement; 1 at least one disagreement; 2 structure or input error; 3 internal error.
"""

import sys

sys.dont_write_bytecode = True

import argparse
import json
import os
import re
import tomllib
import traceback


# ------------------------------------------------------------------------------------------------ constants

DOMAINS = ["INF", "GEO", "TGT", "RAD", "TRK", "RRM", "PLN", "EVL", "SCN", "VV", "ALG"]
STATUSES = ["ACTIVE", "DEFERRED", "DEPRECATED"]
CLASSES = ["STANDARD", "VALIDATION", "EXPERIMENTAL"]

# Fields of a schema element besides `path` (CH10 10.1.7 field table).
SCHEMA_FIELDS = ["scope", "type", "unit", "default", "default_if", "required_if", "optional", "range", "pattern",
                 "len", "class_values", "item", "variants", "used_if", "files", "layer", "class", "hash", "since",
                 "doc"]
MODELS_FILES = ["SCENARIO", "PRESET", "CAMPAIGN-SET", "CLI"]

# Owner unit token -> document spelling.
UNIT_TOKENS = {
    "-": "\u2014", "us": "\u00b5s", "s": "s", "m": "m", "km": "km", "mps": "m/s", "mps2": "m/s\u00b2",
    "mps3": "m/s\u00b3", "rad": "rad", "radps": "rad/s", "deg": "deg", "db": "dB", "dbsm": "dBsm",
    "m2": "m\u00b2", "m3ps2": "m\u00b3/s\u00b2", "m2ps4": "m\u00b2/s\u2074", "rad2ps2": "rad\u00b2/s\u00b2",
    "hz": "Hz", "j": "J", "w": "W", "k": "K", "jpk": "J/K", "prad": "rad\u207b\u00b9", "perm": "m\u207b\u00b9",
    "per_s": "s\u207b\u00b9", "kgpm2": "kg/m\u00b2", "bytes": "byte",
}

TEN_HEADER = ["Key", "Symbol", "Meaning", "Unit", "Type", "Default", "Allowed range", "Source", "Tag", "Layer"]
INDEX_HEADER = ["Key", "Type", "Unit", "Default", "Allowed range", "Item", "Definition", "Layer"]
ITEMS_HEADER = ["ID", "Description", "Role", "Result impact", "Status", "Default variant",
                "Other variants / enums", "Sources", "Chapter"]
ITEMS_HEADER_ALG = ["ID", "Description", "Layer", "Role", "Result impact", "Status", "Default variant",
                    "Other variants / enums", "Sources", "Chapter"]
USEDIF_HEADER = ["Item", "`used_if`", "Basis"]
COUNTS_STATUS_HEADER = ["Domain", "ACTIVE", "DEFERRED", "DEPRECATED", "Total"]
COUNTS_CLASS_HEADER = ["Domain", "STANDARD", "VALIDATION", "EXPERIMENTAL", "Total"]
PARAMDECL_HEADER = ["Registry key", "`key`", "`type`", "`unit`", "`default_value`", "`range`", "`scope`"]
COND_HEADER = ["Configuration path", "Field", "Expression"]
COND_USEDIF_HEADER = ["Item or parameter", "`used_if`", "Notes"]

UNTOUCHED_PREFIXES = ("session.", "edfcal.", "pub.", "const.")

# Tables that are not managed although a first cell consists of owner keys or registry IDs. An exemption holds
# for one file only: file name -> header rows as written, cells joined by " | ".
_OVERVIEW_A = "ID | Content | Role | Result impact | Status | Default variant | Section"
_OVERVIEW_B = "ID | Purpose | Role | Result impact | Default variant | Section"
UNMANAGED_TABLES = {
    "02_system_architecture.md": (_OVERVIEW_A,),
    "03_execution_semantics.md": (_OVERVIEW_B,),
    "05_target_models.md": ("ID | Purpose | Role | Result impact | Status | Default variant | Section",),
    "06_radar_sensor_model.md": ("ID | Short name | Role | Result impact | Status | Default variant | Section",),
    "08_resource_management.md": (
        "`policy.plugins` | L1 | L2 | L3 | Policy name (Q-RAM examples are planned)",
        "Registry key | `key` | `type` | `unit` | `default_value` | `range` | `scope`"),
    "09_scheduling_algorithms.md": (
        "ALG | Owned layers (`layers`) | L2 mode (`l2_mode`) | Short name | Compatible built-ins",
        "ALG | `requires_may_change` | `reads_class_meta`",
        "Entry | Decision kind | When reported",
        "ALG | Layers | Family | Decision | Definition | Related real-time concept"),
    "10_scenarios.md": (
        _OVERVIEW_A,
        "Configuration path | Field | Expression",
        "Item or parameter | `used_if` | Notes",
        "Value | Keys and defaults | Defined in"),
    "11_evaluation_metrics.md": (_OVERVIEW_B,),
    "12_logs_manifest.md": (
        _OVERVIEW_A,
        "Path | Type | Meaning | Digest",
        "Path | Type | Meaning | Included in digest"),
    "13_gui.md": ("ID | Description | Role | Result impact | Status | Default variant | Section",),
    "14_verification_validation.md": (
        "ID | Name | Role | Result impact | Status | Section",
        "Path | Type | Meaning",
        "Field | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag"),
    "15_experiment_protocol.md": (
        "ID | Definition | Role | Result impact | Status | Default variant | Section",
        "Policy | Adapted to this radar | Source/registry values | Declared without a selection rule | Sensitivity",
        "Value | ALG | Evidence class | Sensitivity or reason for omission"),
    "E_source_deviations.md": ("Field | Type | Required | Rule",),
    "choosing_a_policy.md": (
        "L1 plug-in | What it uses | What changes between looks",
        "L2 choice | Selection idea | What to inspect"),
}

# The keys that the condition table of CH10 10.1.6a names, in the order of its rows, each as the row spells it
# out (a short name after the first key of a row stands for the path of that key with its last part replaced).
# The table explains conditions; it is not required to hold every key that has default_if or required_if, whose
# conditions stand in the generated cells of the parameter tables and the key index. A key of this tuple
# without a row is a disagreement, and so is a row that names a key outside it.
COND_TABLE_KEYS = (
    "target.cue_range_m", "target.cue_pd", "target.rcs_mean_m2", "target.name", "target.preset",
    "target.segments.x0_m", "target.segments.y0_m", "target.segments.alt_m", "target.segments.speed_mps",
    "target.segments.course_deg", "target.segments.path_angle_deg", "target.segments.a_t", "target.segments.a_h",
    "target.segments.q", "target.segments.macros", "target.arc.slant_range_m", "target.arc.alt_m",
    "target.arc.speed_mps", "target.arc.center_bearing_deg", "target.arc.direction", "target.arc.turns",
    "target.spawn_outside_ok", "target_group.rcs_set_m2", "target_group.turn_g_set", "evaluation.cap.axis",
)

# The two ParamDecl tables of TV-RRM-031 (CH08), in document order, and the registry keys each must hold.
PARAMDECL_TABLES = (
    ("alg.edf.<class>.period_us", "alg.edf.<class>.k"),
    ("alg.qram.periods_us", "alg.qram.k1", "alg.qram.reconfig_period_us", "alg.qram.wcet_reconfig_us",
     "alg.qram.wcet_source", "alg.qram.wcet_basis"),
)

# Evidence tags from the weakest to the strongest (CH02 2.8.1): the scalar `tag` is the weakest element of `tags`.
TAG_ORDER = ["U", "B", "A", "D", "S", "P"]
# Evidence that cannot carry a default on its own (check 17).
WEAK_TAGS = frozenset(["U", "B"])

# The appendix that defines the PRM identifiers named in the deviation lists of the entries (check 15).
DEVIATIONS_DOC = "E_source_deviations.md"
# The appendix whose headings define the ADR identifiers (check 15).
DECISIONS_DOC = "D_design_decisions.md"
# Fields of an entry that hold references (check 15), as paths into the entry; deviation is read on its own.
REF_FIELDS = (("equations",), ("numeric",), ("validation", "tv"), ("validation", "tst"), ("adr",))
# Elements of adr (CH02 2.8.1): a decision record, or in an ALG-EXT- entry a decision anchor of its README.
ADR_ELEMENT_RE = re.compile(r"ADR-[0-9]+")
EXT_ELEMENT_RE = re.compile(r"EXT:[A-Za-z0-9_-]{1,32}")
# A negation that separates a value from the word it is tied to (checks 9 and 12).
NEGATION_RE = re.compile("(?i)\\b(?:not|no|never)\\b|n['\\u2019]t\\b")

# Fields of a parameter or a structure element whose strings stand in a machine cell of the documents.
PARAM_CELL_FIELDS = ("key", "default", "default_if", "range", "pattern", "required_if", "type", "len", "layer",
                     "doc", "item", "tag", "tags")
# Fields of an entry whose strings stand in a machine cell of the documents (the variant names do as well).
ENTRY_CELL_FIELDS = ("id", "role", "result_impact", "status", "default_variant", "used_if", "layers")
# What a class_values element may hold (CH02 2.8.1, tools/regtool/fields.cpp): class and range are required.
CLASS_VALUE_MEMBERS = {"class": True, "default": False, "range": True}
# The signed 64-bit range of a TOML 1.0 integer.
INT64 = (-2 ** 63, 2 ** 63 - 1)

# An ID is not read out of a longer dotted name, except after "models." (the path of its schema element).
ID_BODY = r"(?:MDL|ALG|INF)-[A-Za-z0-9-]*-[vV][0-9]+(?![A-Za-z0-9_-])"
ID_RE = re.compile(r"(?:(?<![A-Za-z0-9_.-])|(?<=models\.))" + ID_BODY)
ID_CELL_RE = re.compile(r"(?<![A-Za-z0-9_.-])" + ID_BODY)
# Identifiers of equations, test vectors, tests, requirements and decisions that an owner list may name.
REF_RE = re.compile(r"(?<![A-Za-z0-9_-])(?:EQ|TV|TST|REQ|ADR)-[A-Za-z0-9]+(?:-[A-Za-z0-9]+)*(?![A-Za-z0-9_-])")
PRM_RE = re.compile(r"(?<![A-Za-z0-9_-])PRM-[0-9]+(?![A-Za-z0-9_-])")
MARKER_RE = re.compile(r"^<!--\s*registry:([a-z-]+(?: [A-Za-z]+)?)\s*-->$")
MARKER_LIKE_RE = re.compile(r"^<!--\s*registry:")
BR_RE = re.compile(r"<br\s*/?>", re.I)
BREAK_START_RE = re.compile(r"<br", re.I)
SEP_RE = re.compile(r"^\|(\s*:?-+:?\s*\|)+$")
HEADING_RE = re.compile(r"^(#{1,6}) +(.*?)\s*$")
BT_RE = re.compile(r"`([^`]+)`")
NAME_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_-]*$")
VARIANT_RE = re.compile(r"^[A-Z][A-Z0-9]*(?:-[A-Z0-9]+)*$")

MINUS = "\u2212"
EN_DASH = "\u2013"
EM_DASH = "\u2014"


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

    def struct(self, where, text):
        self.structure += 1
        self.lines.append("STRUCTURE %s: %s" % (where, text))

    def extra(self, check, where, text):
        self.diff(where, "check %d: %s" % (check, text))

    def cond(self, file, line, key, field, text):
        """One disagreement of check 10 about the field of a key."""
        self.diff("%s:%d" % (file, line), "check 10: %s %s: %s" % (key, field, text))

    def note(self, text):
        self.lines.append("NOTE %s" % text)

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
    """The name of what a string of v (also inside arrays and tables) holds that a machine cell cannot show, or
    None. A line-break tag would begin the author's note of the cell; a backtick would end the code span in
    which a cell shows a condition, a pattern or a key; a line break would end the row."""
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
        self.class_names = []
        for p in self.params.values():
            for cv in p.get("class_values", []):
                if cv["class"] not in self.class_names:
                    self.class_names.append(cv["class"])

    def is_ext(self, entry_id):
        return entry_id.startswith("ALG-EXT-")

    def ext_param(self, key):
        return self.is_ext(self.param_entry[key])


def schema_path(key):
    return key.replace(".<class>.", ".*.")


class Scope:
    """tools/registry/doc_scope.toml: owner content the documents do not show."""

    def __init__(self, tree, owners):
        self.items, self.keys, self.classes = [], [], []
        self.rel = "tools/registry/doc_scope.toml"
        path = os.path.join(tree, "tools", "registry", "doc_scope.toml")
        if not os.path.exists(path):
            return
        d = read_toml(path)
        for name in d:
            need(name in ("items", "keys", "classes"), "%s: unknown table or key %s" % (self.rel, name))
        for name in ("items", "keys", "classes"):
            v = d.get(name, [])
            need(isinstance(v, list) and all(isinstance(x, str) for x in v),
                 "%s: %s is not an array of strings" % (self.rel, name))
            need(len(set(v)) == len(v), "%s: %s lists a name twice" % (self.rel, name))
            setattr(self, name, list(v))
        for x in self.items:
            need(x in owners.entries, "%s: item %s is not a registry entry" % (self.rel, x))
        for x in self.keys:
            need(x in owners.params or x in owners.struct,
                 "%s: key %s is neither a registry parameter nor a structure path" % (self.rel, x))
        for x in self.classes:
            need(x in owners.class_names, "%s: class %s is not named in any class_values" % (self.rel, x))

    def total(self):
        return len(self.items) + len(self.keys) + len(self.classes)


# ------------------------------------------------------------------------------------------------ markdown

def split_cells(body):
    """Cells of a table row: split on '|' not preceded by a backslash."""
    s = body.strip()
    if s.startswith("|"):
        s = s[1:]
    if s.endswith("|") and not s.endswith("\\|"):
        s = s[:-1]
    return [c.strip() for c in re.split(r"(?<!\\)\|", s)]


class Row:
    __slots__ = ("line", "cells")

    def __init__(self, line, cells):
        self.line = line
        self.cells = cells


class Table:
    def __init__(self, doc, line, header, quoted):
        self.doc = doc
        self.line = line          # line of the header row (or of the first row of a detached block)
        self.header = header      # list of cells, or None for a block without header
        self.sep_line = None
        self.rows = []
        self.quoted = quoted
        self.marker = None        # marker kind text, or None
        self.marker_line = None
        self.last_line = line
        self.joined = []          # first lines of detached blocks read as part of this table
        self.tail = None          # line that follows the last row directly and is neither blank nor a row

    @property
    def ncol(self):
        return len(self.header) if self.header is not None else len(self.rows[0].cells)

    def where(self, row=None):
        return "docs/%s:%d" % (self.doc.name, row.line if row is not None else self.line)

    def col(self, name):
        return self.header.index(name)

    def header_key(self):
        return " | ".join(self.header) if self.header is not None else None


class Doc:
    """One Markdown file: lines, fences, headings, tables, marker lines."""

    def __init__(self, name, text, data=None):
        self.name = name
        self.data = data if data is not None else text.encode("utf-8")   # the bytes of the file
        raw = text.split("\n")
        self.lines = [ln[:-1] if ln.endswith("\r") else ln for ln in raw]
        n = len(self.lines)
        self.fences = []            # [line index of the opening fence, of the closing fence or None, info word]
        self.fence = [None] * n     # info word of the fence a line is in (also for the fence lines themselves)
        self.body = [""] * n        # line without quote prefix
        self.quoted = [False] * n
        self.headings = []          # (line number, level, text)
        self.tables = []
        self.markers = []           # (line number, kind, quoted)
        self.bad_markers = []       # line numbers of marker-like lines that are not well formed
        open_fence = None           # (char, length, info)
        blocks = []
        cur = None
        above = None                # the block whose row stands on the line above, when that line is a row
        for i, ln in enumerate(self.lines):
            m = re.match(r"^(?:> ?)+", ln)
            body = ln[m.end():] if m else ln
            self.body[i] = body
            self.quoted[i] = bool(m)
            st = body.strip()
            # A table ends at a blank line. Anything else below a row that does not continue the block is
            # remembered: in a table that is compared with the owners such a line is an error, not an end.
            if above is not None and st != "" and not (st.startswith("|") and above["quoted"] == self.quoted[i]):
                above["tail"] = i
            above = None
            fm = re.match(r"^(`{3,}|~{3,})(.*)$", st)
            if open_fence is not None:
                self.fence[i] = open_fence[2]
                if fm and fm.group(1)[0] == open_fence[0] and len(fm.group(1)) >= open_fence[1] \
                        and fm.group(2).strip() == "":
                    open_fence = None
                    self.fences[-1][1] = i
                cur = None
                continue
            if fm:
                info = fm.group(2).strip().split(" ")[0] if fm.group(2).strip() else ""
                open_fence = (fm.group(1)[0], len(fm.group(1)), info)
                self.fence[i] = info
                self.fences.append([i, None, info])
                cur = None
                continue
            hm = HEADING_RE.match(body)
            if hm:
                self.headings.append((i + 1, len(hm.group(1)), hm.group(2)))
            mm = MARKER_RE.match(st)
            if mm:
                self.markers.append((i + 1, mm.group(1), self.quoted[i]))
            elif MARKER_LIKE_RE.match(st):
                self.bad_markers.append(i + 1)
            if st.startswith("|"):
                if cur is not None and cur["quoted"] == self.quoted[i]:
                    cur["lines"].append(i)
                else:
                    cur = {"lines": [i], "quoted": self.quoted[i], "tail": None}
                    blocks.append(cur)
                above = cur
            else:
                cur = None
        self._build_tables(blocks)

    def _blank_between(self, a, b):
        """True when lines a+1 .. b-1 (0-based, exclusive) are blank (a bare quote prefix counts as blank)."""
        return all(self.body[k].strip() == "" and self.fence[k] is None for k in range(a + 1, b))

    def _marker_above(self, i):
        k = i - 1
        while k >= 0 and self.body[k].strip() == "" and self.fence[k] is None:
            k -= 1
        if k >= 0 and self.fence[k] is None:
            mm = MARKER_RE.match(self.body[k].strip())
            if mm:
                return k + 1, mm.group(1)
        return None, None

    def _build_tables(self, blocks):
        self.detached_after_marker = []   # (line, marker kind)
        for b in blocks:
            idx = b["lines"]
            first = idx[0]
            has_sep = len(idx) >= 2 and SEP_RE.match(self.body[idx[1]].strip()) is not None
            if has_sep:
                t = Table(self, first + 1, split_cells(self.body[first]), b["quoted"])
                t.sep_line = idx[1] + 1
                for k in idx[2:]:
                    t.rows.append(Row(k + 1, split_cells(self.body[k])))
                t.last_line = idx[-1] + 1
                t.tail = b["tail"] + 1 if b["tail"] is not None else None
                t.marker_line, t.marker = self._marker_above(first)
                self.tables.append(t)
                continue
            rows = [Row(k + 1, split_cells(self.body[k])) for k in idx]
            prev = self.tables[-1] if self.tables else None
            if prev is not None and prev.quoted == b["quoted"] and self._blank_between(prev.last_line - 1, first) \
                    and prev.last_line - 1 < first - 1 and len(rows[0].cells) == prev.ncol:
                if prev.marker is not None:
                    self.detached_after_marker.append((first + 1, prev.marker))
                else:
                    prev.rows.extend(rows)
                    prev.joined.append(first + 1)
                    prev.last_line = idx[-1] + 1
                    prev.tail = b["tail"] + 1 if b["tail"] is not None else None
                    continue
            t = Table(self, first + 1, None, b["quoted"])
            t.rows = rows
            t.last_line = idx[-1] + 1
            self.tables.append(t)

    def section_end(self, hline, level):
        """Line number (1-based, exclusive) at which the section of the heading at hline ends."""
        for ln, lv, _ in self.headings:
            if ln > hline and lv <= level:
                return ln
        return len(self.lines) + 1


def load_docs(tree):
    ddir = os.path.join(tree, "docs")
    need(os.path.isfile(os.path.join(ddir, "B_glossary.md")),
         "Document verification requires the full maintainer specification. Use --only owners in a public checkout.")
    try:
        names = sorted(n for n in os.listdir(ddir) if n.endswith(".md"))
    except OSError as e:
        raise StructureError("cannot list %s: %s" % (shown_path(ddir), e.strerror or e))
    need(names, "no docs/*.md file in the tree")
    docs = {}
    for n in names:
        data = read_bytes(os.path.join(ddir, n))
        try:
            docs[n] = Doc(n, data.decode("utf-8"), data)
        except UnicodeDecodeError as e:
            raise StructureError("docs/%s is not UTF-8: %s" % (n, e))
    return docs


def gen_part(cell):
    """Text of a machine cell before the first <br> (the whole cell when there is none)."""
    m = BR_RE.search(cell)
    return (cell[:m.start()] if m else cell).strip()


def unescape(cell):
    """Text of a cell as it was before the cell was written: every '|' of the text stands as '\\|' in the row."""
    return cell.replace("\\|", "|")


# ------------------------------------------------------------------------------------------------ typed values

def _num_text(s):
    s = s.strip().replace(MINUS, "-")
    if s.startswith("$") and s.endswith("$") and len(s) > 1:
        s = s[1:-1].strip()
    # digit groups separated by one space or thin space
    if re.fullmatch(r"-?\d{1,3}(?:[ \u2009\u202f_]\d{3})+(?:\.\d+)?", s):
        s = re.sub(r"[ \u2009\u202f_]", "", s)
    return s


def parse_int(s):
    s = _num_text(s)
    if re.fullmatch(r"-?\d+", s):
        return int(s)
    raise ValueError(s)


def parse_float(s):
    s = _num_text(s)
    if re.fullmatch(r"-?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?", s):
        return float(s)
    raise ValueError(s)


def parse_num(s):
    """Number of a range or length text: an exact int when it is written as one, else a float."""
    t = _num_text(s)
    if re.fullmatch(r"-?\d+", t):
        return int(t)
    return parse_float(t)


def split_top(s, seps):
    """Split s at any character of seps that is outside brackets, quotes, backticks and $...$."""
    out, depth, cur, i, n = [], 0, [], 0, len(s)
    quote = None
    while i < n:
        ch = s[i]
        if quote:
            cur.append(ch)
            if ch == "\\" and quote == '"' and i + 1 < n:
                cur.append(s[i + 1])
                i += 1
            elif ch == quote:
                quote = None
        elif ch in "\"`$":
            quote = ch
            cur.append(ch)
        elif ch in "([{":
            depth += 1
            cur.append(ch)
        elif ch in ")]}":
            depth -= 1
            cur.append(ch)
        elif ch in seps and depth == 0:
            out.append("".join(cur))
            cur = []
        else:
            cur.append(ch)
        i += 1
    out.append("".join(cur))
    return out


def parse_literal(text, typ):
    """Value of a literal written in a cell, read by the key's type. Raises ValueError when it is not one."""
    s = text.strip()
    if typ == "bool":
        if s in ("true", "false"):
            return s == "true"
        raise ValueError(s)
    if typ == "int64":
        return parse_int(s)
    if typ == "float64":
        return parse_float(s)
    if typ.startswith("enum{"):
        if s.startswith("`") and s.endswith("`") and len(s) > 2:
            s = s[1:-1]
        if NAME_RE.match(s):
            return s
        raise ValueError(s)
    if typ == "string":
        if len(s) >= 2 and s.startswith('"') and s.endswith('"'):
            try:
                return tomllib.loads("x = " + s)["x"]
            except tomllib.TOMLDecodeError:
                raise ValueError(s)
        if len(s) >= 4 and s.startswith('`"') and s.endswith('"`'):
            return parse_literal(s[1:-1], typ)
        raise ValueError(s)
    m = re.fullmatch(r"array<(.*)>", typ)
    if s.startswith("[") and s.endswith("]"):
        inner = s[1:-1].strip()
        if inner == "":
            return []
        if m:
            return [parse_literal(x, m.group(1)) for x in split_top(inner, ",")]
        try:
            return tomllib.loads("x = " + s.replace(MINUS, "-"))["x"]
        except tomllib.TOMLDecodeError:
            raise ValueError(s)
    raise ValueError(s)


def parse_range_text(s):
    """Typed form of a `range` grammar string (CH10 10.1.7): None, ('fixed', x), ('set', [..]) or an interval."""
    s = s.strip()
    if s == "":
        return None
    m = re.fullmatch(r"([\[(])\s*(.+?)\s*,\s*(.+?)\s*([\])])", s)
    if m and not s.startswith("{"):
        return ("interval", m.group(1), _bound(m.group(2)), _bound(m.group(3)), m.group(4))
    m = re.fullmatch(r"\{(.*)\}", s)
    if m:
        return ("set", [parse_num(x) for x in m.group(1).split(",")])
    return ("fixed", parse_num(s))


def _bound(s):
    t = _num_text(s)
    if t in ("inf", "+inf", "\u221e", "\\infty"):
        return float("inf")
    if t in ("-inf", "-\u221e", "-\\infty"):
        return float("-inf")
    return parse_num(t)


def parse_len_text(s):
    """('eq', key) or (lo, hi) of an owner `len` string."""
    if s.startswith("="):
        return ("eq", s[1:])
    m = re.fullmatch(r"(\d+)-(\d+)", s)
    need(m is not None, "unsupported len string %r" % s)
    return (int(m.group(1)), int(m.group(2)))


# ------------------------------------------------------------------------------------------------ owner cells

def default_spec(t, name):
    """Typed description of the Default cell that the owner fields of one target give."""
    has = lambda f: f in t
    opt = t.get("optional", False) is True
    if has("default"):
        if has("default_if") or has("required_if") or opt:
            raise StructureError("%s: unsupported field combination (default with default_if, required_if or "
                                 "optional)" % name)
        return ("value", t["default"])
    if has("default_if"):
        pairs = [(d["value"], d["when"]) for d in t["default_if"]]
        if has("required_if"):
            if opt:
                raise StructureError("%s: unsupported field combination (default_if, required_if and optional)" % name)
            return ("cond", pairs, ("required_if", t["required_if"]))
        if not opt:
            raise StructureError("%s: unsupported field combination (default_if without optional or required_if)"
                                 % name)
        return ("cond", pairs, ("optional",))
    if has("required_if"):
        if opt:
            raise StructureError("%s: unsupported field combination (required_if and optional)" % name)
        return ("none", "required_if", t["required_if"])
    if opt:
        return ("none", "optional")
    return ("none", "required")


def range_spec(t, name):
    """Typed description of the Allowed range cell of one target: (range, len, pattern)."""
    try:
        rng = parse_range_text(t.get("range", ""))
    except ValueError:
        raise StructureError("%s: range %r is outside the range grammar" % (name, t.get("range")))
    ln = parse_len_text(t["len"]) if "len" in t else None
    return (rng, ln, t.get("pattern"))


def tag_list(t):
    if "tags" in t:
        return list(t["tags"])
    if "tag" in t:
        return [t["tag"]]
    return []


def unit_cell(unit, name):
    out = []
    for tok in unit.split(","):
        tok = tok.strip()
        if tok not in UNIT_TOKENS:
            raise StructureError("%s: unit token %r is not in the unit map" % (name, tok))
        out.append(UNIT_TOKENS[tok])
    return ", ".join(out)


def layer_cell(t):
    return t["layer"] + (" \u00b7 experimental" if t.get("class") == "EXPERIMENTAL" else "")


# ------------------------------------------------------------------------------------------------ cell readers

class CellError(Exception):
    """The generated part of a cell is not in a form this reader knows."""


def prose_literal(text, typ):
    """Value of a literal written in a prose cell: also a bare string in backticks and the words Empty list."""
    s = text.strip()
    if typ == "string" and len(s) > 2 and s.startswith("`") and s.endswith("`") and '"' not in s \
            and "`" not in s[1:-1]:
        return s[1:-1]
    if s == "Empty list" and (typ.startswith("array<") or typ in ("breakpoints", "macro-list", "turn-list",
                                                                  "set-list")):
        return []
    return parse_literal(s, typ)


def read_default_strict(text, typ):
    """Generated form of a Default cell -> the same typed description default_spec() gives."""
    t = text.strip()
    if t in ("None; required", "None; declaration required"):
        return ("none", "required")
    if t == "None":
        return ("none", "optional")
    m = re.fullmatch(r"None; required (?:if|when|for) `([^`]+)`", t)
    if m:
        return ("none", "required_if", m.group(1))
    segs = [x.strip() for x in split_top(t, ";")]
    if len(segs) >= 2:
        last = segs[-1]
        tail = None
        if last.lower() == "otherwise none":
            tail = ("optional",)
        else:
            m = re.fullmatch(r"(?i)required (?:if|when|for) `([^`]+)`", last)
            if m:
                tail = ("required_if", m.group(1))
        if tail is not None:
            pairs = []
            for seg in segs[:-1]:
                m = re.fullmatch(r"(?i)(.*) (?:if|when|for) `([^`]+)`", seg)
                if not m:
                    raise CellError("default segment %r is not '<literal> if `<cond>`'" % seg)
                try:
                    pairs.append((parse_literal(m.group(1), typ), m.group(2)))
                except ValueError:
                    raise CellError("%r is not a literal of type %s" % (m.group(1), typ))
            return ("cond", pairs, tail)
    try:
        return ("value", parse_literal(t, typ))
    except ValueError:
        raise CellError("%r is not a literal of type %s and not a None or conditional form" % (t, typ))


def spec_form(spec):
    if spec[0] == "value":
        return "plain default"
    if spec[0] == "cond":
        return "default_if"
    if spec[1] == "required_if":
        return "required_if"
    return "None forms"


def show_spec(spec):
    if spec[0] == "value":
        return show(spec[1])
    if spec[0] == "none":
        if spec[1] == "required":
            return "no default, required"
        if spec[1] == "optional":
            return "no default, optional"
        return "no default, required_if %s" % show(spec[2])
    tail = "optional" if spec[2] == ("optional",) else "required_if %s" % show(spec[2][1])
    return "default_if [%s], %s" % ("; ".join("%s when %s" % (show(v), show(w)) for v, w in spec[1]), tail)


_INTERVAL = r"([\[(])\s*([^,\[\]()`$]+?)\s*,\s*([^,\[\]()`$]+?)\s*([\])])"


def read_range_strict(text):
    """Generated form of an Allowed range cell -> (range, len, pattern) as range_spec() gives."""
    t = text.strip()
    if t == EM_DASH:
        return (None, None, None)
    rng = ln = pat = None
    rest = t

    def advance(m):
        r = rest[m.end():]
        if r == "":
            return r
        if not r.startswith("; "):
            raise CellError("unexpected text %r in a range cell" % r)
        return r[2:]

    try:
        m = re.match(_INTERVAL, rest)
        if m:
            rng = ("interval", m.group(1), _bound(m.group(2)), _bound(m.group(3)), m.group(4))
            rest = advance(m)
        else:
            m = re.match(r"\{([^}]*)\}", rest)
            if m:
                rng = ("set", [parse_num(x) for x in m.group(1).split(",")])
                rest = advance(m)
            else:
                m = re.match(r"(\S+) \(fixed\)", rest)
                if m:
                    rng = ("fixed", parse_num(m.group(1)))
                    rest = advance(m)
    except ValueError as e:
        raise CellError("range %r has a bound that is not a number: %s" % (t, e))
    for rx, make in ((r"(?i)length (\d+)(?: to |" + EN_DASH + r")(\d+)", lambda g: (int(g[0]), int(g[1]))),
                     (r"(?i)(\d+)(?: to |" + EN_DASH + r")(\d+) elements", lambda g: (int(g[0]), int(g[1]))),
                     (r"(?i)length of `([^`]+)`", lambda g: ("eq", g[0])),
                     (r"(?i)length (\d+)", lambda g: (int(g[0]), int(g[0]))),
                     (r"(?i)at most (\d+) characters", lambda g: (0, int(g[0])))):
        m = re.match(rx, rest)
        if m:
            ln = make(m.groups())
            rest = advance(m)
            break
    m = re.fullmatch(r"(?i)(?:pattern )?`(.*)`", rest)
    if m:
        pat = m.group(1)
        rest = ""
    if rest != "" or (rng is None and ln is None and pat is None):
        raise CellError("range cell %r is not in a generated form" % t)
    return (rng, ln, pat)


def show_range(r):
    if r is None:
        return "(none)"
    if r[0] == "interval":
        return "%s%r, %r%s" % (r[1], r[2], r[3], r[4])
    if r[0] == "fixed":
        return "%r (fixed)" % r[1]
    return "{%s}" % ", ".join(repr(x) for x in r[1])


def show_rspec(spec):
    rng, ln, pat = spec
    parts = []
    if rng is not None:
        parts.append("range " + show_range(rng))
    if ln is not None:
        parts.append("len " + ("=%s" % ln[1] if ln[0] == "eq" else "%d-%d" % ln))
    if pat is not None:
        parts.append("pattern " + pat)
    return "; ".join(parts) if parts else "(no range, len or pattern)"


def class_fragments(text, labels):
    """'<class>: <cell>; ...; other classes: <cell>' -> [(label, text)], or None when the text has no label."""
    alt = "|".join(re.escape(x) for x in labels)
    ms = list(re.finditer(r"(?:^|; )(%s): " % alt, text))
    if not ms or ms[0].start() != 0:
        return None
    out = []
    for i, m in enumerate(ms):
        end = ms[i + 1].start() if i + 1 < len(ms) else len(text)
        out.append((m.group(1), text[m.end():end].strip()))
    return out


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


# ------------------------------------------------------------------------------------------------ documents

class Ctx:
    def __init__(self, tree, owners, scope, docs, rep):
        self.tree = tree
        self.owners = owners
        self.scope = scope
        self.docs = docs
        self.rep = rep
        self.labels = list(owners.class_names) + ["other classes"]
        self.rows_by_owner = {}    # owner name -> [(doc name, table, row)]
        self.heading_of = {}       # entry id -> (doc, line, level) of its defining heading

    def chapter_doc(self, ch):
        m = re.fullmatch(r"CH(\d\d)", ch or "")
        need(m is not None, "chapter name %r is not of the form CHnn" % ch)
        for name in self.docs:
            if name.startswith(m.group(1) + "_"):
                return self.docs[name]
        raise StructureError("no docs file for chapter %s" % ch)


def domain_of(eid):
    if eid.startswith("INF-"):
        return "INF"
    if eid.startswith("ALG-"):
        return "ALG"
    m = re.match(r"MDL-([A-Za-z0-9]+)-", eid)
    return m.group(1) if m else None


def resolve_key(ctx, key):
    """(kind, owner name, class) of a key written in a document, or None."""
    o = ctx.owners
    if key in o.params:
        return ("param", key, None)
    m = re.fullmatch(r"track_class\.([^.<>*]+)\.(.+)", key)
    if m:
        pk = "track_class.<class>." + m.group(2)
        if pk in o.params and (m.group(1) in o.class_names or m.group(1) == "aircraft"):
            return ("class", pk, m.group(1))
    sp = key.replace("<class>", "*")
    if sp in o.struct:
        return ("struct", sp, None)
    return None


def owner_file(ctx, rs):
    if rs[0] == "struct":
        return "schemas/structure.toml"
    return ctx.owners.entry_file[ctx.owners.param_entry[rs[1]]]


def class_view(p, cv):
    """Owner fields of one class of a placeholder parameter. A class_values element gives its class the element's
    range and the element's default; an element without default leaves the class with no default and no
    condition of its own (declaration required), exactly as the native resolver reads it. Without an element the
    class uses the parameter's fields."""
    eff = {k: v for k, v in p.items() if k != "class_values"}
    if cv is None:
        return eff
    eff = {k: v for k, v in eff.items() if k not in ("default", "default_if", "required_if", "optional")}
    eff["range"] = cv["range"]
    if "default" in cv:
        eff["default"] = cv["default"]
    return eff


def target_of(ctx, rs):
    """Owner fields that a row keyed this way shows (class rows: see class_view)."""
    kind, name, cls = rs
    if kind == "struct":
        return ctx.owners.struct[name]
    p = ctx.owners.params[name]
    if kind == "class":
        own = [cv for cv in p.get("class_values", []) if cv.get("class") == cls]
        return class_view(p, own[-1] if own else None)
    return p


def class_parts(ctx, rs):
    """[(label, fields)] of a placeholder parameter that has class_values, else None."""
    if rs[0] != "param":
        return None
    p = ctx.owners.params[rs[1]]
    cvs = p.get("class_values")
    if not cvs:
        return None
    base = {k: v for k, v in p.items() if k != "class_values"}
    parts = []
    for cv in cvs:
        if cv.get("class") in ctx.scope.classes:
            continue
        parts.append((cv.get("class"), class_view(p, cv)))
    if not parts:
        return None     # every override belongs to a class the documents do not show: the plain parameter cell
    parts.append(("other classes", base))
    return parts


def spec_equal(a, b):
    if a[0] != b[0]:
        return False
    if a[0] == "value":
        return same(a[1], b[1])
    if a[0] == "none":
        return a == b
    return len(a[1]) == len(b[1]) and all(same(x[0], y[0]) and x[1] == y[1] for x, y in zip(a[1], b[1])) \
        and a[2] == b[2]


def clip(s, n=200):
    return s if len(s) <= n else s[:n] + " ..."


class RowCmp:
    """Comparison of the machine cells of one table row for one of its keys."""

    def __init__(self, ctx, table, row, key, rs):
        self.ctx, self.rep = ctx, ctx.rep
        self.table, self.row, self.key, self.rs = table, row, key, rs
        self.where = table.where(row)
        self.own = owner_file(ctx, rs)
        self.target = target_of(ctx, rs)
        self.parts = class_parts(ctx, rs)
        # a parameter whose class overrides all belong to classes the documents do not show: one plain cell
        self.hidden = self.parts is None and rs[0] == "param" and bool(self.target.get("class_values"))
        self.typ = self.target["type"]

    def diff(self, column, doc, owner):
        self.rep.diff(self.where, "%s %s: document %s | owner %s %s" % (self.key, column, clip(doc), self.own,
                                                                         owner))

    def bad(self, column, msg):
        self.rep.struct(self.where, "%s %s: %s" % (self.key, column, msg))

    # ---- single cells
    def unit(self, cell):
        text = gen_part(cell)
        want = unit_cell(self.target["unit"], self.key)
        self.rep.count("cells compared: Unit")
        if text != want:
            self.diff("Unit", text, "%s (%s)" % (show(self.target["unit"]), want))

    def type_(self, cell):
        text = unescape(gen_part(cell))
        self.rep.count("cells compared: Type")
        if text != self.target["type"]:
            self.diff("Type", text, self.target["type"])

    def layer(self, cell):
        text = gen_part(cell)
        self.rep.count("cells compared: Layer")
        want = layer_cell(self.target)
        if text != want:
            self.diff("Layer", text, want)

    def tag(self, cell):
        if self.rs[0] == "struct":
            return
        text = gen_part(cell)
        want = tag_list(self.target)
        shown = " + ".join("[%s]" % x for x in want) if want else EM_DASH
        self.rep.count("cells compared: Tag")
        if text != shown:
            self.diff("Tag", text, shown)

    def plain(self, column, cell, field):
        text = gen_part(cell)
        v = self.target.get(field)
        want = v[0] if isinstance(v, list) and v else v
        self.rep.count("cells compared: %s" % column)
        if text != want:
            self.diff(column, text, show(want))

    # ---- default
    def default(self, cell):
        text = unescape(gen_part(cell))
        if self.parts is None:
            if self.hidden and class_fragments(text, self.ctx.labels) is not None:
                self.rep.count("default cells compared")
                self.diff("Default", text, "one cell without class labels: every class override belongs to a "
                                           "class listed in %s" % self.ctx.scope.rel)
                return
            self._default_one(self.key, text, self.target, self.rs[0] == "class")
            return
        frs = class_fragments(text, self.ctx.labels)
        if frs is None:
            self.bad("Default", "no per-class fragments in %r" % text)
            return
        if [x for x, _ in frs] != [x for x, _ in self.parts]:
            self.rep.count("default cells compared")
            self.diff("Default", text, "class labels in the order " + ", ".join(x for x, _ in self.parts))
            return
        for (lab, frag), (_, fields) in zip(frs, self.parts):
            self._default_one("%s [%s]" % (self.key, lab), frag, fields, True)

    def _default_one(self, name, text, fields, perclass):
        rep = self.rep
        spec = default_spec(fields, "%s %s" % (self.own, self.key))
        try:
            got = read_default_strict(text, self.typ)
        except CellError as e:
            self.rep.struct(self.where, "%s Default: %s" % (name, e))
            return
        ok, form = spec_equal(got, spec), spec_form(spec)
        rep.count("default cells compared")
        rep.count("default form: %s" % form)
        if perclass:
            rep.count("default form: per-class")
        if self.rs[0] == "struct":
            rep.count("default form: structure key")
        vals = [spec[1]] if spec[0] == "value" else [v for v, _ in spec[1]] if spec[0] == "cond" else []
        if any(isinstance(v, list) for v in vals):
            rep.count("default form: list")
        if self.typ == "string" and any(isinstance(v, str) for v in vals):
            rep.count("default form: string")
        if not ok:
            rep.diff(self.where, "%s Default: document %s | owner %s %s" % (name, clip(text), self.own,
                                                                          show_spec(spec)))

    # ---- range
    def range_(self, cell):
        text = unescape(gen_part(cell))
        if self.parts is None:
            if self.hidden and class_fragments(text, self.ctx.labels) is not None:
                self.rep.count("range cells compared")
                self.diff("Allowed range", text, "one cell without class labels: every class override belongs "
                                                 "to a class listed in %s" % self.ctx.scope.rel)
                return
            self._range_one(self.key, text, self.target)
            return
        frs = class_fragments(text, self.ctx.labels)
        if frs is None:
            self.bad("Allowed range", "no per-class fragments in %r" % text)
            return
        if [x for x, _ in frs] != [x for x, _ in self.parts]:
            self.rep.count("range cells compared")
            self.diff("Allowed range", text, "class labels in the order " + ", ".join(x for x, _ in self.parts))
            return
        for (lab, frag), (_, fields) in zip(frs, self.parts):
            self._range_one("%s [%s]" % (self.key, lab), frag, fields)

    def _range_one(self, name, text, fields):
        rep = self.rep
        spec = range_spec(fields, "%s %s" % (self.own, self.key))
        try:
            got = read_range_strict(text)
        except CellError as e:
            rep.struct(self.where, "%s Allowed range: %s" % (name, e))
            return
        rep.count("range cells compared")
        if got != spec:
            rep.diff(self.where, "%s Allowed range: document %s | owner %s %s" % (name, clip(text), self.own,
                                                                                show_rspec(spec)))


def scope_hits(ctx, table, row, key, rs):
    """A name listed in doc_scope.toml must not have a row in the documents."""
    if rs[1] in ctx.scope.keys:
        ctx.rep.diff(table.where(row), "%s: listed in %s, but the documents show it" % (key, ctx.scope.rel))
    if rs[2] is not None and rs[2] in ctx.scope.classes:
        ctx.rep.diff(table.where(row), "%s: class %s is listed in %s, but the documents show it"
                     % (key, rs[2], ctx.scope.rel))


def fragment_scope_hits(ctx, table, row, key, cells):
    for cell in cells:
        frs = class_fragments(gen_part(cell), ctx.labels)
        for lab, _ in frs or []:
            if lab in ctx.scope.classes:
                ctx.rep.diff(table.where(row), "%s: class %s is listed in %s, but the documents show it"
                             % (key, lab, ctx.scope.rel))


def is_ten(table):
    return table.header is not None and table.header[:6] == TEN_HEADER[:6]


def check_table_end(rep, doc, t, what):
    """A table that is compared with the owners is written with both outer pipes in every row and ends at a
    blank line. A line that follows a row directly and is not such a row would drop out of the comparison."""
    for ln in [t.line] + [r.line for r in t.rows]:
        body = doc.body[ln - 1].rstrip()
        if not body.endswith("|") or body.endswith("\\|"):
            rep.struct("docs/%s:%d" % (doc.name, ln), "row of the table %s without its closing pipe: %s"
                       % (what, clip(body.strip(), 120)))
    if t.tail is not None:
        rep.struct("docs/%s:%d" % (doc.name, t.tail),
                   "the line follows a row of the table %s directly and is not a row with outer pipes (such a "
                   "table ends at a blank line only): %s" % (what, clip(doc.lines[t.tail - 1].strip(), 120)))


def detached_below(doc, t):
    """Line number of the first line with text after the blank lines below table t when it looks like a row cut
    off from the table (it begins or ends with a pipe, or holds two pipes without a backslash) and is not the
    header row of another table; None otherwise."""
    k, n = t.last_line, len(doc.lines)     # k: 0-based index of the line below the last row
    while k < n and doc.body[k].strip() == "" and doc.fence[k] is None:
        k += 1
    if k == t.last_line or k == n or doc.fence[k] is not None:
        return None
    if any(x.line == k + 1 and x.header is not None for x in doc.tables):
        return None
    st = doc.body[k].strip()
    if st[:1] == "|" or st[-1:] == "|" or len(re.findall(r"(?<!\\)\|", st)) > 1:
        return k + 1
    return None


def check_marker_use(ctx):
    """Every marker line stands above a table of its kind; rows detached from a marked table are an error."""
    rep = ctx.rep
    for doc in ctx.docs.values():
        used = {t.marker_line for t in doc.tables if t.marker is not None}
        for line in doc.bad_markers:
            rep.struct("docs/%s:%d" % (doc.name, line), "the line is not a marker of the form "
                                                           "<!-- registry:<kind> -->")
        for t in doc.tables:
            if t.marker is not None and t.line - t.marker_line != 2:
                rep.struct("docs/%s:%d" % (doc.name, t.marker_line),
                           "%d blank lines between the marker registry:%s and its table, exactly one is required"
                           % (t.line - t.marker_line - 1, t.marker))
        for line, kind, _ in doc.markers:
            if line not in used and doc.fence[line - 1] is None:
                rep.struct("docs/%s:%d" % (doc.name, line), "marker registry:%s without a table below it" % kind)
        for t in doc.tables:
            if t.marker is None:
                continue
            # the authors place the rows of these two kinds; the generator writes those of the others
            if not t.rows and t.marker in ("params", "used-if"):
                rep.struct(t.where(), "the table marked registry:%s has a header and no row" % t.marker)
            cut = detached_below(doc, t)
            if cut is not None:
                rep.struct("docs/%s:%d" % (doc.name, cut),
                           "a row detached by blank lines from the table marked registry:%s: %s"
                           % (t.marker, clip(doc.body[cut - 1].strip(), 120)))
            want = None
            if t.marker == "params":
                want = [TEN_HEADER]
            elif t.marker == "key-index":
                want = [INDEX_HEADER]
            elif t.marker == "used-if":
                want = [USEDIF_HEADER]
            elif t.marker == "counts status":
                want = [COUNTS_STATUS_HEADER]
            elif t.marker == "counts class":
                want = [COUNTS_CLASS_HEADER]
            elif t.marker.startswith("items ") and t.marker[6:] in DOMAINS:
                want = [ITEMS_HEADER_ALG] if t.marker[6:] == "ALG" else [ITEMS_HEADER]
            if want is None:
                rep.struct(t.where(), "unknown marker registry:%s" % t.marker)
            elif t.header not in want:
                rep.struct(t.where(), "header row of the table marked registry:%s is not %s"
                           % (t.marker, " | ".join(want[0])))
            sep = "|" + "---|" * t.ncol
            if doc.body[t.sep_line - 1].strip() != sep:
                rep.struct("docs/%s:%d" % (doc.name, t.sep_line),
                           "separator row of a marked table is not %s" % sep)
            check_table_end(rep, doc, t, "marked registry:%s" % t.marker)


def check_param_tables(ctx):
    """Checks 5 and 6 on the ten-column tables."""
    rep = ctx.rep
    for doc in ctx.docs.values():
        for t in doc.tables:
            if not is_ten(t):
                if t.marker == "params":
                    rep.struct(t.where(), "marker registry:params above a table that is not a ten-column table")
                continue
            if len(t.header) != 10:
                rep.struct(t.where(), "parameter table header has %d cells, not 10" % len(t.header))
                continue
            if t.marker != "params":
                rep.struct(t.where(), "ten-column table without the marker registry:params")
            rep.count("ten-column tables")
            if t.joined:
                rep.count("ten-column tables read across a blank line", len(t.joined))
            for r in t.rows:
                if len(r.cells) != 10:
                    rep.struct(t.where(r), "row has %d cells, its header has 10" % len(r.cells))
                    continue
                # the whole Key cell: backticked keys separated by commas, no other text
                if not re.fullmatch(r"`[^`]+`(?:\s*,\s*`[^`]+`)*", r.cells[0]):
                    rep.struct(t.where(r), "the Key cell %r is not one or more backticked keys separated by commas"
                               % clip(r.cells[0], 120))
                    continue
                keys = BT_RE.findall(r.cells[0])
                if all(k.startswith(UNTOUCHED_PREFIXES) or "<s>" in k for k in keys):
                    rep.count("ten-column rows: not managed (session., edfcal., pub., const., <s>)")
                    continue
                res = [resolve_key(ctx, k) for k in keys]
                unknown = [k for k, x in zip(keys, res) if x is None]
                if unknown:
                    rep.struct(t.where(r), "unknown key %s in a parameter table" % ", ".join(unknown))
                    continue
                if all(x[0] != "struct" and ctx.owners.ext_param(x[1]) for x in res):
                    rep.count("ten-column rows: extension keys, not compared")
                    continue
                rep.count("ten-column rows: managed")
                if len(keys) > 1:
                    rep.count("shared-key rows")
                    rep.count("shared-key rows: keys", len(keys))
                if doc.name.startswith(("D_", "E_")):
                    rep.count("appendix copy rows")
                if t.quoted:
                    rep.count("rows in quoted tables")
                if any(x[0] == "struct" for x in res):
                    rep.count("structure-key rows")
                if any(x[0] == "class" for x in res):
                    rep.count("class rows (track_class.<name>.*)")
                for k, rs in zip(keys, res):
                    scope_hits(ctx, t, r, k, rs)
                    fragment_scope_hits(ctx, t, r, k, (r.cells[5], r.cells[6]))
                    ctx.rows_by_owner.setdefault(rs[1], []).append((doc.name, t, r))
                    c = RowCmp(ctx, t, r, k, rs)
                    c.unit(r.cells[3])
                    c.type_(r.cells[4])
                    c.default(r.cells[5])
                    c.range_(r.cells[6])
                    c.tag(r.cells[8])
                    c.layer(r.cells[9])
    # coverage: a managed row in the chapter file named by the owner field `doc`; copies elsewhere do not count
    o = ctx.owners
    names = [(k, p, o.entry_file[o.param_entry[k]]) for k, p in o.params.items() if not o.ext_param(k)]
    names += [(k, s, "schemas/structure.toml") for k, s in o.struct.items()]
    for name, fields, src in names:
        if name in ctx.scope.keys:
            continue
        cdoc = ctx.chapter_doc(fields.get("doc"))
        rep.count("owner keys checked for a row in their chapter")
        if not any(dn == cdoc.name for dn, _, _ in ctx.rows_by_owner.get(name, [])):
            shown = name.replace(".*.", ".<class>.") if src.startswith("schemas/") else name
            rep.diff("docs/%s" % cdoc.name, "%s: no row in a parameter table of this file, but %s defines it "
                     "with doc = %s" % (shown, src, fields.get("doc")))


def find_tables(ctx, docname, marker, header, what, count=1):
    """Tables of one inventory kind, found by their marker; a table of that header without the marker, and a
    table with that marker in another file, are structure errors."""
    doc = ctx.docs.get(docname)
    if doc is None:
        raise StructureError("docs/%s is missing (%s)" % (docname, what))
    found = [t for t in doc.tables if t.marker is not None and marker(t.marker)]
    for d in ctx.docs.values():
        for t in d.tables:
            if t.marker is not None and marker(t.marker) and d is not doc:
                ctx.rep.struct(t.where(), "%s is expected in docs/%s only" % (what, docname))
    unmarked = [t for t in doc.tables if t.marker is None and t.header is not None and header(t.header)]
    for t in unmarked:
        ctx.rep.struct(t.where(), "%s without its marker" % what)
    if len(found) != count:
        raise StructureError("docs/%s: %d table(s) found for %s, the inventory needs %d"
                             % (docname, len(found), what, count))
    return found


def check_key_index(ctx):
    rep = ctx.rep
    o = ctx.owners
    t = find_tables(ctx, "10_scenarios.md", lambda m: m == "key-index", lambda h: h == INDEX_HEADER,
                    "the key index (10.2.7)")[0]
    if t.joined:
        rep.count("key index read across a blank line", len(t.joined))
    seen = {}
    for r in t.rows:
        if len(r.cells) != 8:
            rep.struct(t.where(r), "row has %d cells, its header has 8" % len(r.cells))
            continue
        keys = BT_RE.findall(r.cells[0])
        if len(keys) != 1 or r.cells[0] != "`%s`" % keys[0]:
            rep.struct(t.where(r), "the Key cell %r is not one backticked key" % r.cells[0])
            continue
        k = keys[0]
        if k not in o.params:
            rep.struct(t.where(r), "unknown key %s in the key index" % k)
            continue
        if k in seen:
            rep.diff(t.where(r), "%s: second row in the key index (first at line %d)" % (k, seen[k]))
            continue
        seen[k] = r.line
        rs = ("param", k, None)
        scope_hits(ctx, t, r, k, rs)
        fragment_scope_hits(ctx, t, r, k, (r.cells[3], r.cells[4]))
        if o.ext_param(k):
            rep.diff(t.where(r), "%s: key of an extension entry in the key index" % k)
            continue
        rep.count("index rows")
        c = RowCmp(ctx, t, r, k, rs)
        c.type_(r.cells[1])
        c.unit(r.cells[2])
        c.default(r.cells[3])
        c.range_(r.cells[4])
        c.plain("Item", r.cells[5], "item")
        c.plain("Definition", r.cells[6], "doc")
        c.layer(r.cells[7])
    for k, p in o.params.items():
        if o.ext_param(k) or k in ctx.scope.keys:
            continue
        src = o.entry_file[o.param_entry[k]]
        if p.get("files"):
            if k not in seen:
                rep.diff(t.where(), "%s: no row in the key index, but %s lists it with files %s"
                         % (k, src, show(p.get("files"))))
        elif k in seen:
            rep.diff("docs/10_scenarios.md:%d" % seen[k], "%s: row in the key index, but %s gives it no files"
                     % (k, src))


def read_variant(fragment):
    """(name, class, implemented) of one variant fragment; CellError when the fragment is not in that form."""
    m = re.fullmatch(r"`([^`]+)`\s*(?:\((.*)\))?", fragment, re.S)
    if not m or not VARIANT_RE.match(m.group(1)):
        raise CellError("%r is not '`<variant>`' with optional marks" % fragment)
    cls, impl = "STANDARD", True
    if m.group(2) is not None:
        if " (" not in fragment:
            raise CellError("%r: marks are not separated by one space" % fragment)
        rest = [w.strip() for w in re.split(r"[,;]", m.group(2))]
        if rest and rest[0] in ("validation", "experimental"):
            cls = rest.pop(0).upper()
        if rest == ["not implemented"]:
            impl = False
            rest = []
        if rest or m.group(2).strip() == "":
            raise CellError("%r carries text other than the marks" % fragment)
    return (m.group(1), cls, impl)


def check_item_tables(ctx):
    """Check 3: the item tables, the used-if table and the two count tables of registry_index.md."""
    rep = ctx.rep
    o = ctx.owners
    name = "registry_index.md"
    tables = find_tables(ctx, name, lambda m: m.startswith("items "),
                         lambda h: h[:2] == ["ID", "Description"], "the item tables", len(DOMAINS))
    by_domain = {}
    for t in tables:
        dom = t.marker[6:]
        if dom not in DOMAINS or dom in by_domain:
            raise StructureError("%s: item table for domain %s is unknown or occurs twice" % (t.where(), dom))
        by_domain[dom] = t
    missing = [d for d in DOMAINS if d not in by_domain]
    if missing:
        raise StructureError("docs/%s: no item table for domain %s" % (name, ", ".join(missing)))
    listed = {}
    for dom in DOMAINS:
        t = by_domain[dom]
        cols = {}
        for h in ("ID", "Role", "Result impact", "Status", "Default variant", "Other variants / enums"):
            if h not in t.header:
                raise StructureError("%s: item table without the column %s" % (t.where(), h))
            cols[h] = t.col(h)
        lay = t.col("Layer") if "Layer" in t.header else None
        if dom == "ALG" and lay is None:
            raise StructureError("%s: the ALG item table has no Layer column" % t.where())
        if t.joined:
            rep.count("item tables read across a blank line", len(t.joined))
        for r in t.rows:
            if len(r.cells) != len(t.header):
                rep.struct(t.where(r), "row has %d cells, its header has %d" % (len(r.cells), len(t.header)))
                continue
            eid = r.cells[cols["ID"]].strip("`").strip()
            w = t.where(r)
            if eid in ctx.scope.items:
                rep.diff(w, "%s: listed in %s, but the documents show it" % (eid, ctx.scope.rel))
            if eid not in o.entries:
                rep.diff(w, "%s: item row without a registry entry" % eid)
                continue
            if o.is_ext(eid):
                rep.diff(w, "%s: extension entry in the item tables" % eid)
                continue
            if eid in listed:
                rep.diff(w, "%s: second item row (first at line %d)" % (eid, listed[eid]))
                continue
            listed[eid] = r.line
            e = o.entries[eid]
            src = o.entry_file[eid]
            if domain_of(eid) != dom:
                rep.diff(w, "%s: row in the table of domain %s" % (eid, dom))
            rep.count("item rows")

            def cmp(column, got, want):
                if got != want:
                    rep.diff(w, "%s %s: document %s | owner %s %s" % (eid, column, clip(str(got)), src, want))

            def cmp_impl(column, got, want):
                if got != want:
                    rep.diff(w, "%s %s: document %s | owner %s implemented = %s"
                             % (eid, column, "without the mark (not implemented)" if got
                                else "marked (not implemented)", src, "true" if want else "false"))

            cmp("Role", gen_part(r.cells[cols["Role"]]), e["role"])
            cmp("Result impact", gen_part(r.cells[cols["Result impact"]]), e["result_impact"])
            cmp("Status", gen_part(r.cells[cols["Status"]]), e["status"])
            active = e["status"] == "ACTIVE"
            want_vars = [(v["name"], v["class"], v["implemented"] if active else True) for v in e["variant"]]
            want_def = [v for v in want_vars if v[0] == e["default_variant"]]
            want_other = [v for v in want_vars if v[0] != e["default_variant"]]
            # default variant
            dcell = gen_part(r.cells[cols["Default variant"]])
            try:
                dv = read_variant(dcell)
            except CellError as ex:
                rep.struct(w, "%s Default variant: %s" % (eid, ex))
                dv = None
            if dv is not None:
                if len(want_def) != 1:
                    raise StructureError("%s: default_variant of %s is not one of its variants" % (src, eid))
                cmp("Default variant", dv[0], want_def[0][0])
                if dv[0] == want_def[0][0]:
                    cmp("Default variant class", dv[1], want_def[0][1])
                    cmp_impl("Default variant", dv[2], want_def[0][2])
            # other variants
            ocell = gen_part(r.cells[cols["Other variants / enums"]])
            got = []
            bad = False
            if not (ocell == EM_DASH):
                frs = [x.strip() for x in split_top(ocell, ",")]
                if ", ".join(frs) != ocell:
                    rep.struct(w, "%s Other variants / enums: %r is not a list of variants joined by ', '"
                               % (eid, clip(ocell)))
                    bad = True
                    frs = []
                for fr in frs:
                    try:
                        got.append(read_variant(fr))
                    except CellError as ex:
                        rep.struct(w, "%s Other variants / enums: %s" % (eid, ex))
                        bad = True
                        break
            if not bad:
                if [v[0] for v in got] != [v[0] for v in want_other]:
                    cmp("Other variants", ", ".join(v[0] for v in got) or "(none)",
                        ", ".join(v[0] for v in want_other) or "(none)")
                else:
                    for g, x in zip(got, want_other):
                        cmp("variant %s class" % g[0], g[1], x[1])
                        cmp_impl("variant %s" % g[0], g[2], x[2])
            if lay is not None:
                cmp("Layer", gen_part(r.cells[lay]), "+".join(e.get("layers", [])))
    for eid, e in o.entries.items():
        if o.is_ext(eid) or eid in ctx.scope.items:
            continue
        dom = domain_of(eid)
        if dom not in DOMAINS:
            raise StructureError("%s: entry %s belongs to no domain of the index" % (o.entry_file[eid], eid))
        if eid not in listed:
            rep.diff(by_domain[dom].where(), "%s: no item row, but %s holds the entry" % (eid, o.entry_file[eid]))

    # used-if table
    t = find_tables(ctx, name, lambda m: m == "used-if", lambda h: h == USEDIF_HEADER, "the used_if table")[0]
    shown = set()
    for r in t.rows:
        if len(r.cells) != 3:
            rep.struct(t.where(r), "row has %d cells, its header has 3" % len(r.cells))
            continue
        ids = ID_RE.findall(r.cells[0])
        text = gen_part(r.cells[1])
        bts = BT_RE.findall(text)
        if not ids or not bts or text != "`%s`" % bts[0]:
            rep.struct(t.where(r), "used_if row is not '<IDs> | `<cond>`': %r | %r" % (r.cells[0], clip(text)))
            continue
        rep.count("used-if rows")
        for eid in ids:
            if eid in ctx.scope.items:
                rep.diff(t.where(r), "%s: listed in %s, but the documents show it" % (eid, ctx.scope.rel))
            if eid not in o.entries:
                rep.diff(t.where(r), "%s: used_if row without a registry entry" % eid)
                continue
            shown.add(eid)
            rep.count("used-if rows: items")
            if o.entries[eid].get("used_if") != bts[0]:
                rep.diff(t.where(r), "%s used_if: document %s | owner %s %s"
                         % (eid, bts[0], o.entry_file[eid], show(o.entries[eid].get("used_if"))))
    for eid, e in o.entries.items():
        if o.is_ext(eid) or eid in ctx.scope.items or eid.startswith("ALG-") or e["status"] != "ACTIVE":
            continue
        if e.get("used_if") != "always" and eid not in shown:
            rep.diff(t.where(), "%s: no row in the used_if table, but %s gives used_if %s"
                     % (eid, o.entry_file[eid], show(e.get("used_if"))))

    # count tables, recomputed
    for marker, header, labels, pick in (
            ("counts status", COUNTS_STATUS_HEADER, STATUSES, lambda e: [e["status"]]),
            ("counts class", COUNTS_CLASS_HEADER, CLASSES, lambda e: [v["class"] for v in e["variant"]])):
        t = find_tables(ctx, name, lambda m, k=marker: m == k, lambda h, x=header: h == x,
                        "the table registry:%s" % marker)[0]
        want = {d: [0] * len(labels) for d in DOMAINS}
        for eid, e in o.entries.items():
            if o.is_ext(eid) or eid in ctx.scope.items:
                continue
            for lab in pick(e):
                if lab not in labels:
                    raise StructureError("%s: entry %s has the unknown value %s" % (o.entry_file[eid], eid, lab))
                want[domain_of(eid)][labels.index(lab)] += 1
        rows = [[d] + want[d] + [sum(want[d])] for d in DOMAINS]
        tot = [sum(want[d][i] for d in DOMAINS) for i in range(len(labels))]
        rows.append(["Total"] + tot + [sum(tot)])
        if len(t.rows) != len(rows):
            rep.diff(t.where(), "%s: the table has %d rows, the owners give %d" % (marker, len(t.rows), len(rows)))
        for r in t.rows:
            if len(r.cells) != len(header):
                rep.struct(t.where(r), "row has %d cells, its header has %d" % (len(r.cells), len(header)))
        for r, wrow in zip(t.rows, rows):
            if len(r.cells) != len(header):
                continue
            rep.count("count rows")
            got = [gen_part(c) for c in r.cells]
            if got != [str(x) for x in wrow]:
                rep.diff(t.where(r), "%s %s: document %s | owners %s"
                         % (marker, wrow[0], " | ".join(got), " | ".join(str(x) for x in wrow)))


def check_ids(ctx):
    """Checks 1 and 2: IDs named in the documents, and the defining heading of every entry."""
    rep = ctx.rep
    o = ctx.owners
    for doc in ctx.docs.values():
        for i, ln in enumerate(doc.lines):
            if doc.fence[i] in ("tv-input", "tv-output", "fixture"):
                continue
            for m in ID_RE.finditer(ln):
                rep.count("ID mentions checked")
                x = m.group(0)
                if x not in o.entries and not x.startswith("ALG-EXT-"):
                    rep.diff("docs/%s:%d" % (doc.name, i + 1), "%s: not a registry entry" % x)
    for eid, e in o.entries.items():
        if o.is_ext(eid):
            continue
        rx = re.compile(r"(?:[0-9A-Za-z.]+ )?" + re.escape(eid) + r"(?![A-Za-z0-9_-])")
        if eid in ctx.scope.items:
            for d in ctx.docs.values():
                for ln, _, text in d.headings:
                    if rx.match(text):
                        rep.diff("docs/%s:%d" % (d.name, ln), "%s: listed in %s, but a heading of the "
                                 "documents defines it" % (eid, ctx.scope.rel))
            continue
        doc = ctx.chapter_doc(e["chapter"])
        heads = [(ln, lv) for ln, lv, text in doc.headings if rx.match(text)]
        rep.count("entries checked for a defining heading")
        if len(heads) == 1:
            ctx.heading_of[eid] = (doc, heads[0][0], heads[0][1])
        elif not heads:
            rep.diff("docs/%s" % doc.name, "%s: no defining heading in this file, but %s holds the entry with "
                     "chapter = %s" % (eid, o.entry_file[eid], e["chapter"]))
        else:
            rep.diff("docs/%s:%d" % (doc.name, heads[1][0]), "%s: %d defining headings (lines %s)"
                     % (eid, len(heads), ", ".join(str(ln) for ln, _ in heads)))


def check_manifest_blocks(ctx):
    """Check 7: the bytes between the fences of the two json blocks of CH12 are the bytes of the schema files."""
    rep = ctx.rep
    doc = ctx.chapter_doc("CH12")
    starts = [0]            # byte offset at which each line of the file begins
    pos = doc.data.find(b"\n")
    while pos != -1:
        starts.append(pos + 1)
        pos = doc.data.find(b"\n", pos + 1)
    for rel, prefix in (("schemas/manifest.schema.json", "12.7.6 "),
                        ("schemas/campaign_manifest.schema.json", "campaign_manifest.schema.json")):
        data = read_bytes(os.path.join(ctx.tree, *rel.split("/")))
        hl = [(ln, lv) for ln, lv, text in doc.headings if text.startswith(prefix)]
        if len(hl) != 1:
            raise StructureError("docs/%s: %d headings start with %r (block of %s)"
                                 % (doc.name, len(hl), prefix, rel))
        end = doc.section_end(hl[0][0], hl[0][1])
        inside = [f for f in doc.fences if f[2] == "json" and hl[0][0] <= f[0] < end - 1]
        if len(inside) != 1:
            raise StructureError("docs/%s: %d json blocks in the section of the heading at line %d, exactly one "
                                 "is required (block of %s)" % (doc.name, len(inside), hl[0][0], rel))
        first, last = inside[0][0], inside[0][1]
        if last is None or last >= end - 1:
            raise StructureError("docs/%s: the json block opened at line %d is not closed inside its section "
                                 "(block of %s)" % (doc.name, first + 1, rel))
        block = doc.data[starts[first + 1]:starts[last]]
        rep.count("manifest blocks compared")
        try:
            json.loads(data.decode("utf-8"))
        except (UnicodeDecodeError, ValueError) as e:
            rep.diff(rel, "the file is not valid JSON: %s" % e)
        try:
            json.loads(block.decode("utf-8"))
        except (UnicodeDecodeError, ValueError) as e:
            rep.diff("docs/%s:%d" % (doc.name, first + 2), "%s: the block is not valid JSON: %s" % (rel, e))
        if block != data:
            a, b = block.split(b"\n"), data.split(b"\n")
            k = 0
            while k < len(a) and k < len(b) and a[k] == b[k]:
                k += 1
            rep.diff("docs/%s:%d" % (doc.name, first + 2 + k),
                     "%s: the bytes of the block differ from the file at line %d of the file: document %s | file %s"
                     % (rel, k + 1, show(a[k].decode("utf-8", "replace")) if k < len(a) else "(end of block)",
                        show(b[k].decode("utf-8", "replace")) if k < len(b) else "(end of file)"))


# ------------------------------------------------------------------------------------------------ checks 9-12

ROLE_FIELDS = (("Role", r"Role:", "role"), ("Result impact", r"Result (?:impact|effect):", "result_impact"),
               ("Status", r"Status:", "status"))


def declared_default(doc, index, rest, end):
    """(form, name) of the default variant that a Variants declaration names. rest is the text after the colon,
    index the 0-based line of the declaration, end the 1-based line at which the item section ends. name is None
    when the declaration only refers to a section. Raises CellError when the declaration cannot be read."""
    m = re.match(r"\u00a7?\d+(?:\.\d+)*[a-z]?(?:,\s*|\.?\s*$)", rest)
    if m:
        rest = rest[m.end():]
        if rest.strip() == "":
            return "reference", None
    if rest.strip() == "":
        # the variants stand in a table below the line, after blank lines inside the item section: a header that
        # starts with Variant
        k = index + 1
        while k < end - 1 and doc.body[k].strip() == "" and doc.fence[k] is None:
            k += 1
        t = None
        if k > index + 1:
            for cand in doc.tables:
                if cand.line == k + 1 and cand.line < end:
                    t = cand
        if t is None or t.header is None or t.header[0] != "Variant" or "Default" not in t.header:
            raise CellError("no variant table with the columns Variant and Default below the line")
        col = t.col("Default")
        marked = []
        for r in t.rows:
            if len(r.cells) != len(t.header):
                raise CellError("the variant table has a row with %d cells at line %d" % (len(r.cells), r.line))
            if re.match(r"(?:Default|Yes)(?![A-Za-z0-9_-])", r.cells[col]):
                marked.append(r)
        if len(marked) != 1:
            raise CellError("the variant table marks %d rows as the default" % len(marked))
        names = BT_RE.findall(marked[0].cells[0])
        if not names:
            raise CellError("the default row of the variant table names no variant in backticks")
        return "table", names[0]
    m = re.match(r"default `([^`]+)`", rest)
    if m:
        return "default first", m.group(1)
    m = re.match(r"`([^`]+)`([^`]*)", rest)
    w = re.search(r"\bdefault\b", m.group(2)) if m else None
    if w is not None:
        if NEGATION_RE.search(m.group(2)[:w.start()]):
            raise CellError("a negation stands between `%s` and the word default: %s" % (m.group(1), clip(rest, 60)))
        return "name first", m.group(1)
    raise CellError("the declaration names no default variant in a form that can be read: %s" % clip(rest, 60))


def check_item_lines(ctx):
    """Check 9: exactly one Role / Result impact / Status line per item section, its fields, and the default
    named by each Variants declaration of the section."""
    rep = ctx.rep
    o = ctx.owners
    forms = {"default first": "check 9: 'Variants: default `<name>`' lines",
             "name first": "check 9: 'Variants: `<name>` ... default' lines",
             "table": "check 9: 'Variants:' lines with a variant table below",
             "reference": "check 9: 'Variant: <section>' references"}
    starts = {}
    for eid, (doc, line, level) in ctx.heading_of.items():
        starts.setdefault(doc.name, []).append(line)
    for eid, (doc, line, level) in ctx.heading_of.items():
        e = o.entries[eid]
        src = o.entry_file[eid]
        end = doc.section_end(line, level)
        later = [x for x in starts[doc.name] if x > line]
        if later:
            end = min(end, min(later))
        role_lines = []
        for i in range(line, end - 1):
            if doc.fence[i] is not None:
                continue
            ln = doc.body[i]
            w = "docs/%s:%d" % (doc.name, i + 1)
            if re.search(r"(?:^\s*- |\. )Role:", ln):
                # Once the line is a declaration, each of its three fields must be there and must be readable.
                role_lines.append(i + 1)
                rep.count("check 9: Role / Result impact / Status lines")
                for label, rx, field in ROLE_FIELDS:
                    ms = list(re.finditer(rx + r"\s*", ln))
                    if len(ms) != 1:
                        rep.extra(9, w, "%s %s: the declaration names the field %d times | owner %s %s"
                                  % (eid, label, len(ms), src, e[field]))
                        continue
                    tail = ln[ms[0].end():]
                    m = re.match(r"[A-Z][A-Z-]*(?![A-Za-z0-9_-])", tail)
                    if not m:
                        rep.extra(9, w, "%s %s: unreadable value %s | owner %s %s"
                                  % (eid, label, show(tail[:24]), src, e[field]))
                    elif m.group(0) != e[field]:
                        rep.extra(9, w, "%s %s: document %s | owner %s %s" % (eid, label, m.group(0), src, e[field]))
            for m in re.finditer(r"(?:^\s*- |\. )Variants?:\s*(.*)$", ln):
                try:
                    form, named = declared_default(doc, i, m.group(1), end)
                except CellError as ex:
                    rep.extra(9, w, "%s default variant: %s | owner %s %s" % (eid, ex, src, e["default_variant"]))
                    continue
                rep.count(forms[form])
                if named is not None and named != e["default_variant"]:
                    rep.extra(9, w, "%s default variant: document %s | owner %s %s"
                              % (eid, named, src, e["default_variant"]))
        if len(role_lines) != 1:
            rep.extra(9, "docs/%s:%d" % (doc.name, line),
                      "%s: the item section holds %d Role / Result impact / Status lines%s, exactly one is required "
                      "| owner %s Role %s, Result impact %s, Status %s"
                      % (eid, len(role_lines), " (lines %s)" % ", ".join(str(x) for x in role_lines)
                         if role_lines else "", src, e["role"], e["result_impact"], e["status"]))


def _cond_tables(ctx):
    doc = ctx.chapter_doc("CH10")
    a = [t for t in doc.tables if t.header == COND_HEADER]
    b = [t for t in doc.tables if t.header == COND_USEDIF_HEADER]
    if len(a) != 1 or len(b) != 1:
        raise StructureError("docs/%s: the two tables of 10.1.6a were not found by their headers (%d and %d)"
                             % (doc.name, len(a), len(b)))
    return a[0], b[0]


COND_FIELDS = ("default", "default_if", "required_if", "optional")


def read_cond_row(field_cell, expr_cell):
    """One row of the condition table -> (denied, claims, expr, problems).

    The Field cell is read in parts separated by ';'. A part that begins with No, Not or Never denies the fields
    it names in backticks (denied: a set of field names); every other part states them. claims: stated field
    name -> the value assigned to it in its span (TOML spacing, so `optional=true` is `optional = true`; None
    when only the name stands there). expr: 'default_if' or 'required_if' -> ('value', TOML value) or ('when',
    condition string), taken from a span of the Expression cell that assigns the field, or, when the row states
    exactly one of the two fields, from the first other span."""
    problems = []
    denied = set()
    claims = {}
    for part in split_top(field_cell, ";"):
        negated = re.match(r"\s*(?:no|not|never)\b", part, re.I) is not None
        for tok in BT_RE.findall(part):
            m = re.fullmatch(r"\s*([A-Za-z_]+)\s*(?:=\s*(.*?))?\s*", tok)
            name = m.group(1) if m else tok
            if name not in COND_FIELDS:
                problems.append("the Field cell names %s, which is not one of %s" % (tok, ", ".join(COND_FIELDS)))
                continue
            if negated:
                denied.add(name)
                continue
            if m.group(2) is None:
                claims[name] = None
                continue
            try:
                claims[name] = tomllib.loads("x = " + m.group(2))["x"]
            except ValueError:
                problems.append("the value in %s is not a TOML value" % tok)
                claims[name] = None
    expr = {}
    free = []
    for sp in BT_RE.findall(expr_cell):
        m = re.match(r"(default_if|required_if)\s*=", sp)
        if m:
            try:
                expr[m.group(1)] = ("value", tomllib.loads(sp)[m.group(1)])
            except (ValueError, KeyError):
                problems.append("the expression %s is not a TOML pair" % clip(sp, 80))
        else:
            free.append(sp)
    for f in ("default_if", "required_if"):
        if claims.get(f) is not None and f not in expr:
            expr[f] = ("value", claims[f])
    open_fields = [f for f in ("default_if", "required_if") if f in claims and f not in expr]
    if len(open_fields) == 1 and free:
        f, sp = open_fields[0], free[0]
        if f == "required_if":
            expr[f] = ("value", sp)
        elif sp.startswith("["):
            try:
                expr[f] = ("value", tomllib.loads("x = " + sp)["x"])
            except ValueError:
                problems.append("the expression %s is not a TOML value" % clip(sp, 80))
        elif re.match(r"when\s*=", sp):
            try:
                expr[f] = ("when", tomllib.loads(sp)["when"])
            except (ValueError, KeyError):
                problems.append("the expression %s is not a TOML pair" % clip(sp, 80))
        else:
            problems.append("the default_if expression %s is neither an array nor a when pair" % clip(sp, 80))
    return denied, claims, expr, problems


def check_cond_tables(ctx):
    """Check 10: the two tables of CH10 10.1.6a. Condition table: one row for every key of COND_TABLE_KEYS and no
    row for another key; default, default_if, required_if and optional of every key of a row, each compared on
    its own: a field the owner has is stated by the row, a field the row denies is absent from the owner, and a
    stated field agrees with the owner. used_if table: the quoted condition of every item and parameter, and the
    collective row of the ACTIVE ALG items."""
    rep = ctx.rep
    o = ctx.owners
    ta, tb = _cond_tables(ctx)
    fa = "docs/%s" % ta.doc.name
    named = {}
    for r in ta.rows:
        w = ta.where(r)
        if len(r.cells) != 3:
            rep.struct(w, "row has %d cells, its header has 3" % len(r.cells))
            continue
        names = BT_RE.findall(r.cells[0])
        keys = []
        for n in names:
            if not keys or resolve_key(ctx, n) is not None:
                keys.append(n)
            else:
                keys.append(keys[0].rsplit(".", 1)[0] + "." + n)
        if not keys:
            rep.struct(w, "no key in the first cell %r" % r.cells[0])
            continue
        rep.count("check 10: condition rows")
        denied, claims, expr, problems = read_cond_row(r.cells[1], r.cells[2])
        for pos, k in enumerate(keys):
            if k in named:
                rep.cond(fa, r.line, k, "row", "second row for the key in the condition table (first at line %d)"
                         % named[k])
                continue
            named[k] = r.line
            if k not in COND_TABLE_KEYS:
                rep.cond(fa, r.line, k, "key", "the row names a key outside the key set of the condition table; "
                                               "add the key to COND_TABLE_KEYS in tools/registry/verify.py")
            rs = resolve_key(ctx, k)
            if rs is None:
                rep.cond(fa, r.line, k, "key", "not an owner key")
                continue
            rep.count("check 10: condition rows: keys")
            t = target_of(ctx, rs)
            src = owner_file(ctx, rs)
            for text in problems:
                rep.cond(fa, r.line, k, "fields", text)
            has = {f: t.get(f) is True if f == "optional" else f in t for f in COND_FIELDS}
            for f in COND_FIELDS:
                stated = f in claims or f in expr
                if f in denied:
                    if stated:
                        rep.cond(fa, r.line, k, f, "the row both states and denies the field")
                    elif has[f]:
                        rep.cond(fa, r.line, k, f, "document says no %s | owner %s %s = %s"
                                 % (f, src, f, show(t[f])))
                elif has[f] and not stated:
                    rep.cond(fa, r.line, k, f, "the row does not state the field | owner %s %s = %s"
                             % (src, f, show(t[f])))
            if claims.get("optional", False) is None:
                rep.cond(fa, r.line, k, "optional", "the document names optional without a value | owner %s %s"
                         % (src, show(t.get("optional", False))))
            elif "optional" in claims and not same(claims["optional"], t.get("optional", False)):
                rep.cond(fa, r.line, k, "optional", "document %s | owner %s %s"
                         % (show(claims["optional"]), src, show(t.get("optional", False))))
            if "default" in claims:
                if "default" not in t:
                    rep.cond(fa, r.line, k, "default", "document names default | owner %s has no default" % src)
                elif claims["default"] is not None and not same(claims["default"], t["default"]):
                    rep.cond(fa, r.line, k, "default", "document %s | owner %s %s"
                             % (show(claims["default"]), src, show(t["default"])))
            for f in ("required_if", "default_if"):
                if f in denied or not (f in claims or f in expr):
                    continue
                if f not in t:
                    rep.cond(fa, r.line, k, f, "document %s | owner %s has no %s"
                             % (show(expr[f][1]) if f in expr else "names the field", src, f))
                    continue
                if f not in expr:
                    rep.cond(fa, r.line, k, f, "no quoted expression in the document | owner %s %s"
                             % (src, show(t[f])))
                    continue
                kind, val = expr[f]
                if kind == "value":
                    if not same(val, t[f]):
                        rep.cond(fa, r.line, k, f, "document %s | owner %s %s" % (show(val), src, show(t[f])))
                    continue
                # 'when = "<cond>"' with the values listed after "defaults:", one per key of the row
                di = t[f]
                if len(di) != 1 or di[0]["when"] != val:
                    rep.cond(fa, r.line, k, f, "document when %s | owner %s %s"
                             % (show(val), src, show([x["when"] for x in di])))
                    continue
                m = re.search(r"defaults?:\s*(.*)$", r.cells[2])
                vals = [x.strip() for x in split_top(m.group(1), ",")] if m else []
                if len(vals) != len(keys):
                    rep.cond(fa, r.line, k, f, "the document lists %d values for %d keys" % (len(vals), len(keys)))
                    continue
                try:
                    v = prose_literal(vals[pos].strip("`") if t["type"].startswith("enum{") or
                                      vals[pos].startswith("`[") else vals[pos], t["type"])
                except ValueError:
                    rep.cond(fa, r.line, k, f, "%r is not a literal of type %s" % (vals[pos], t["type"]))
                    continue
                if not same(v, di[0]["value"]):
                    rep.cond(fa, r.line, k, f, "document value %s | owner %s %s"
                             % (show(v), src, show(di[0]["value"])))
    for k in COND_TABLE_KEYS:
        if k in named:
            continue
        rs = resolve_key(ctx, k)
        if rs is not None and rs[1] in ctx.scope.keys:
            continue
        rep.cond(fa, ta.line, k, "row", "no row in the condition table of 10.1.6a, but COND_TABLE_KEYS in "
                                        "tools/registry/verify.py names the key")

    owner_keys = [(k, p, o.entry_file[o.param_entry[k]]) for k, p in o.params.items() if not o.ext_param(k)]
    owner_keys += [(k, s, "schemas/structure.toml") for k, s in o.struct.items()]
    fb = "docs/%s" % tb.doc.name
    shown_items, shown_keys = set(), set()
    collective = []
    for r in tb.rows:
        w = tb.where(r)
        if len(r.cells) != 3:
            rep.struct(w, "row has %d cells, its header has 3" % len(r.cells))
            continue
        first = clip(r.cells[0], 60)
        conds = BT_RE.findall(r.cells[1])
        if not conds:
            rep.cond(fb, r.line, first, "used_if", "no quoted used_if in %r" % clip(r.cells[1]))
            continue
        cond = conds[0]
        rep.count("check 10: used_if rows")
        ids = ID_RE.findall(r.cells[0])
        pk = BT_RE.findall(r.cells[0])
        if ids:
            for eid in ids:
                if eid not in o.entries:
                    rep.cond(fb, r.line, eid, "used_if", "not a registry entry")
                    continue
                shown_items.add(eid)
                if o.entries[eid].get("used_if") != cond:
                    rep.cond(fb, r.line, eid, "used_if", "document %s | owner %s %s"
                             % (show(cond), o.entry_file[eid], show(o.entries[eid].get("used_if"))))
        elif r.cells[0].startswith("Parameter ") and pk:
            rs = resolve_key(ctx, pk[0])
            if rs is None:
                rep.cond(fb, r.line, pk[0], "used_if", "not an owner key")
                continue
            shown_keys.add(rs[1])
            t = target_of(ctx, rs)
            if t.get("used_if") != cond:
                rep.cond(fb, r.line, pk[0], "used_if", "document %s | owner %s %s"
                         % (show(cond), owner_file(ctx, rs), show(t.get("used_if"))))
        elif r.cells[0].strip() == "ACTIVE ALG items":
            collective.append(r.line)
            if len(collective) > 1:
                rep.cond(fb, r.line, "ACTIVE ALG items", "used_if", "second collective row (first at line %d)"
                         % collective[0])
            for eid, e in o.entries.items():
                if eid.startswith("ALG-") and not o.is_ext(eid) and e["status"] == "ACTIVE":
                    want = cond.replace("<alg_id>", eid)
                    if e.get("used_if") != want:
                        rep.cond(fb, r.line, eid, "used_if", "document %s | owner %s %s"
                                 % (show(want), o.entry_file[eid], show(e.get("used_if"))))
        else:
            rep.cond(fb, r.line, first, "used_if", "unreadable first cell")
    algs = [eid for eid, e in o.entries.items() if eid.startswith("ALG-") and not o.is_ext(eid)
            and eid not in ctx.scope.items and e["status"] == "ACTIVE"]
    if algs and not collective:
        rep.cond(fb, tb.line, "ACTIVE ALG items", "used_if", "no collective row in the used_if table of 10.1.6a, "
                 "but the owners hold %d ACTIVE ALG entries (%s)" % (len(algs), ", ".join(sorted(algs))))
    for eid, e in o.entries.items():
        if o.is_ext(eid) or eid in ctx.scope.items or eid.startswith("ALG-") or e["status"] != "ACTIVE":
            continue
        if e.get("used_if") != "always" and eid not in shown_items:
            rep.cond(fb, tb.line, eid, "used_if", "no row in the used_if table of 10.1.6a | owner %s %s"
                     % (o.entry_file[eid], show(e.get("used_if"))))
    for name, fields, src in owner_keys:
        if "used_if" in fields and name not in ctx.scope.keys and name not in shown_keys:
            rep.cond(fb, tb.line, name, "used_if", "no row in the used_if table of 10.1.6a | owner %s %s"
                     % (src, show(fields["used_if"])))


def jcs_number(x):
    """A finite binary64 as RFC 8785 writes it (the ECMAScript rules quoted in CH10 10.1.9)."""
    if x != x or x in (float("inf"), float("-inf")):
        raise ValueError("non-finite number")
    if x == 0:
        return "0"
    sign = "-" if x < 0 else ""
    mant, _, exp = repr(abs(x)).partition("e")      # repr gives the shortest digits that round-trip
    whole, _, frac = mant.partition(".")
    digits = whole + frac
    n = len(whole) + (int(exp) if exp else 0)       # |x| = 0.d1 d2 ... dk * 10^n once leading zeros are gone
    lead = len(digits) - len(digits.lstrip("0"))
    digits = digits.lstrip("0").rstrip("0")
    n -= lead
    k = len(digits)
    if k <= n <= 21:
        return sign + digits + "0" * (n - k)
    if 0 < n <= 21:
        return sign + digits[:n] + "." + digits[n:]
    if -6 < n <= 0:
        return sign + "0." + "0" * (-n) + digits
    e = n - 1
    return sign + digits[0] + ("." + digits[1:] if k > 1 else "") + "e" + ("+" if e >= 0 else "-") + str(abs(e))


def decl_default(v, typ):
    """default_value of a ParamDecl (CH08 8.6.4): J of CH10 EQ-10-002 applied to the owner default, written as
    JCS. The declared type decides between the quoted decimal of an integer and the number of a real."""
    m = re.fullmatch(r"array<(.*)>", typ)
    if isinstance(v, list):
        return "[" + ",".join(decl_default(x, m.group(1) if m else "any") for x in v) + "]"
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        return jcs_number(float(v)) if typ == "float64" else '"%d"' % v
    if isinstance(v, float):
        return jcs_number(v)
    if isinstance(v, str):
        return json.dumps(v, ensure_ascii=False)
    if isinstance(v, dict):
        return "{" + ",".join("%s:%s" % (json.dumps(k, ensure_ascii=False), decl_default(v[k], "any"))
                              for k in sorted(v)) + "}"
    raise ValueError("a default of type %s has no ParamDecl form" % type(v).__name__)


def decl_payloads(key, tg):
    """(field, payload) of the six ParamDecl strings of one registry key (CH08 8.6.4)."""
    parts = key.split(".")[2:]
    if parts and parts[0] == "<class>":
        parts = parts[1:]
    unit = "" if tg["unit"].strip() == "-" else ", ".join(x.strip() for x in tg["unit"].split(","))
    default = decl_default(tg["default"], tg["type"]) if "default" in tg else ""
    return [("key", ".".join(parts)), ("type", tg["type"]), ("unit", unit), ("default_value", default),
            ("range", tg.get("range", "")), ("scope", tg.get("scope", ""))]


def decl_cells(key, payloads):
    """The seven cells of the TV-RRM-031 row of one registry key, as exact strings."""
    def cell(payload):
        return "Empty string" if payload == "" else "`" + payload.replace("|", "\\|") + "`"

    return ["`%s`" % key] + [cell(p) for _, p in payloads]


def paramdecl_part(doc):
    """(first, end) 1-based lines of the part of CH08 that defines TV-RRM-031: from its bold definition line to the
    next heading or the next bold TV definition."""
    starts = [i for i, b in enumerate(doc.body)
              if doc.fence[i] is None and re.match(r"\*\*TV-RRM-031(?![A-Za-z0-9-])", b.strip())]
    need(len(starts) == 1, "docs/%s: %d lines define TV-RRM-031 (a line that begins with **TV-RRM-031), "
                           "exactly one is required" % (doc.name, len(starts)))
    first = starts[0] + 1
    end = len(doc.lines) + 1
    for ln, _, _ in doc.headings:
        if ln > first:
            end = min(end, ln)
            break
    for i in range(first, end - 1):
        if doc.fence[i] is None and doc.body[i].strip().startswith("**TV-"):
            end = i + 1
            break
    return first, end


def check_paramdecl(ctx):
    """Check 11: the two ParamDecl tables of TV-RRM-031 (CH08), cell by cell as exact strings, and every payload
    printable ASCII (CH08 8.6.4)."""
    rep = ctx.rep
    o = ctx.owners
    doc = ctx.chapter_doc("CH08")
    first, end = paramdecl_part(doc)
    tables = [t for t in doc.tables if t.header == PARAMDECL_HEADER and first < t.line < end]
    if len(tables) != len(PARAMDECL_TABLES):
        raise StructureError("docs/%s: %d ParamDecl tables found by their header in the definition of "
                             "TV-RRM-031 (lines %d to %d), it has %d"
                             % (doc.name, len(tables), first, end - 1, len(PARAMDECL_TABLES)))
    for t, wanted in zip(tables, PARAMDECL_TABLES):
        seen = []
        for r in t.rows:
            w = t.where(r)
            if len(r.cells) != 7:
                rep.struct(w, "row has %d cells, its header has 7" % len(r.cells))
                continue
            k = r.cells[0].strip("`")
            seen.append(k)
            if k not in o.params or not k.startswith("alg.") or k.count(".") < 2:
                rep.extra(11, w, "%s: not a registry parameter of an ALG entry" % k)
                continue
            if k not in wanted:
                rep.extra(11, w, "%s: the row does not belong to this ParamDecl table (its keys are %s)"
                          % (k, ", ".join(wanted)))
                continue
            rep.count("check 11: ParamDecl rows")
            src = o.entry_file[o.param_entry[k]]
            try:
                payloads = decl_payloads(k, o.params[k])
            except (ValueError, OverflowError) as ex:
                raise StructureError("%s: %s: %s" % (src, k, ex))
            for field, payload in payloads:
                odd = [ch for ch in payload if not " " <= ch <= "~"]
                if odd:
                    rep.extra(11, w, "%s %s: the ParamDecl payload %s holds U+%04X, which is not printable ASCII "
                                     "(CH08 8.6.4) | owner %s" % (k, field, show(payload), ord(odd[0]), src))
            want = decl_cells(k, payloads)
            for col, got, exp in zip(PARAMDECL_HEADER, r.cells, want):
                if got != exp:
                    rep.extra(11, w, "%s %s: document %s | owner %s gives the cell %s"
                              % (k, col.strip("`"), got, src, exp))
        for k in wanted:
            if seen.count(k) != 1:
                rep.extra(11, t.where(), "%s: %d rows in this ParamDecl table, exactly one is required"
                          % (k, seen.count(k)))


def clauses(text):
    """Clauses of a prose cell: split at a line-break tag, and at ';' and after '.', '!' or '?' followed by white
    space when that character stands outside backticks, outside $...$ and outside parentheses; the point of the
    abbreviations e.g. and i.e. ends no clause."""
    out = []
    for piece in BR_RE.split(text):
        cur, quote, depth = [], None, 0
        n = len(piece)
        for i, ch in enumerate(piece):
            cur.append(ch)
            if quote:
                if ch == quote:
                    quote = None
            elif ch in "`$":
                quote = ch
            elif ch == "(":
                depth += 1
            elif ch == ")":
                depth = max(0, depth - 1)
            elif depth:
                continue
            elif ch == ";":
                cur.pop()
                out.append("".join(cur))
                cur = []
            elif ch in ".!?" and (i + 1 == n or piece[i + 1].isspace()) \
                    and not re.search(r"(?i)(?<![A-Za-z])(?:e\.g|i\.e)\.$", "".join(cur)):
                out.append("".join(cur))
                cur = []
        out.append("".join(cur))
    return [c.strip() for c in out if c.strip()]


def names_class(clause, value, word):
    """True when the clause names `value` in backticks and the word follows it with no backtick and no negation
    between the two, so that the word belongs to this value, not to another backticked value of the same clause,
    and is not denied."""
    for m in BT_RE.finditer(clause):
        if m.group(1) != value:
            continue
        rest = clause[m.end():]
        w = re.search(r"(?i)\b%s\b" % re.escape(word), rest)
        if w is not None and "`" not in rest[:w.start()] and not NEGATION_RE.search(rest[:w.start()]):
            return True
    return False


def check_value_classes(ctx):
    """Check 12: in every defining row of a key with a per-value class table, each non-STANDARD value is named
    in backticks in one clause of the Meaning cell and the word for its class follows it in that clause, with no
    other backticked text between the value and the word."""
    rep = ctx.rep
    o = ctx.owners
    names = [(k, p, o.entry_file[o.param_entry[k]]) for k, p in o.params.items() if not o.ext_param(k)]
    names += [(k, s, "schemas/structure.toml") for k, s in o.struct.items()]
    for name, fields, src in names:
        cls = fields.get("class")
        if not isinstance(cls, dict) or name in ctx.scope.keys:
            continue
        cdoc = ctx.chapter_doc(fields.get("doc"))
        rows = [(t, r) for dn, t, r in ctx.rows_by_owner.get(name, []) if dn == cdoc.name]
        for value, c in cls.items():
            if c == "STANDARD":
                continue
            word = {"EXPERIMENTAL": "experimental", "VALIDATION": "validation"}.get(c)
            if word is None:
                raise StructureError("%s: %s has the unknown class %s" % (src, name, c))
            if rows:
                rep.count("check 12: per-value classes")
            for t, r in rows:
                rep.count("check 12: defining rows read")
                if not any(names_class(c2, value, word) for c2 in clauses(r.cells[2])):
                    rep.extra(12, t.where(r), "%s: no clause of the Meaning cell names `%s` followed by the word %s "
                              "(with no other backticked text between the two) | owner %s class %s = %s"
                              % (name, value, word, src, value, c))


def holds_owner_name(ctx, cell):
    """True when a first cell consists of backticked names and IDs only and one is an owner key or entry ID."""
    if ID_CELL_RE.sub("", BT_RE.sub("", cell)).strip(" ,/;") != "":
        return False
    o = ctx.owners
    for k in BT_RE.findall(cell):
        rs = resolve_key(ctx, k)
        if rs is not None and (rs[0] == "struct" or not o.ext_param(rs[1])):
            return True
    return any(x in o.entries and not o.is_ext(x) for x in ID_CELL_RE.findall(cell))


def managed_kind(doc, table):
    if table.header is None:
        return False
    if is_ten(table):
        return True
    if doc.name == "10_scenarios.md" and table.header == INDEX_HEADER:
        return True
    return doc.name == "registry_index.md" and (table.header[:2] == ["ID", "Description"] or table.header in
                                                (USEDIF_HEADER, COUNTS_STATUS_HEADER, COUNTS_CLASS_HEADER))


def check_unmanaged(ctx):
    """No row that names an owner key or ID may stand in an unmarked table, except in the tables listed for their
    file in UNMANAGED_TABLES; those are held to the row form of a compared table."""
    for doc in ctx.docs.values():
        for t in doc.tables:
            if t.marker is not None or managed_kind(doc, t):
                continue
            key = t.header_key()
            if key is not None and key in UNMANAGED_TABLES.get(doc.name, ()):
                check_table_end(ctx.rep, doc, t, "with the header %s" % clip(key, 60))
                continue
            for r in t.rows:
                if r.cells and holds_owner_name(ctx, r.cells[0]):
                    ctx.rep.struct(t.where(r), "the row of %s names an owner key or ID in a table without a "
                                               "marker (header: %s)" % (clip(r.cells[0], 80),
                                                                        clip(key, 80) if key else "none"))
                    break


def check_scope_names(ctx):
    """A name listed in doc_scope.toml stands in no cell of an unmarked table, whatever the table is and whichever
    column holds it. The rows of the managed kinds report it where they are compared; this covers every other
    table."""
    sc = ctx.scope
    if not sc.total():
        return
    for doc in ctx.docs.values():
        for t in doc.tables:
            if t.marker is not None or managed_kind(doc, t):
                continue
            for r in t.rows:
                for cell in r.cells:
                    for k in BT_RE.findall(cell):
                        rs = resolve_key(ctx, k)
                        if rs is not None:
                            scope_hits(ctx, t, r, k, rs)
                    for x in ID_RE.findall(cell):
                        if x in sc.items:
                            ctx.rep.diff(t.where(r), "%s: listed in %s, but the documents show it" % (x, sc.rel))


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


def is_overview(doc, t):
    h = t.header
    return (h is not None and t.marker is None and doc.name != "registry_index.md" and h[0] == "ID"
            and "Role" in h and "Result impact" in h and h[-1] == "Section")


def check_overview(ctx):
    """Check 14: the item overview tables at the head of the chapters. The Role, Result impact, Status and
    Default variant cells of a row are the fields of the registry entry named in its ID cell, compared as
    written. The overview tables of a chapter file together name every entry whose chapter is that file's
    chapter once, and no other entry."""
    rep = ctx.rep
    o = ctx.owners
    for doc in ctx.docs.values():
        listed = {}        # entry id -> line of its overview row in this file
        first = None
        for t in doc.tables:
            if not is_overview(doc, t):
                continue
            rep.count("check 14: overview tables")
            first = first or t
            for r in t.rows:
                w = t.where(r)
                if len(r.cells) != len(t.header):
                    rep.struct(w, "row has %d cells, its header has %d" % (len(r.cells), len(t.header)))
                    continue
                eid = r.cells[0].strip("`").strip()
                if eid in listed:
                    rep.diff(w, "%s: second overview row in this file (first at line %d)" % (eid, listed[eid]))
                    continue
                listed[eid] = r.line
                if eid not in o.entries:
                    rep.diff(w, "%s: overview row without a registry entry" % eid)
                    continue
                if o.is_ext(eid):
                    rep.diff(w, "%s: extension entry in an overview table" % eid)
                    continue
                m = re.match(r"(\d\d)_", doc.name)
                if o.entries[eid]["chapter"] != ("CH" + m.group(1) if m else None):
                    rep.diff(w, "%s: overview row in this file, but %s gives chapter = %s"
                             % (eid, o.entry_file[eid], o.entries[eid]["chapter"]))
                rep.count("check 14: overview rows")
                e = o.entries[eid]
                for col, want in (("Role", e["role"]), ("Result impact", e["result_impact"]),
                                  ("Status", e["status"]), ("Default variant", "`%s`" % e["default_variant"])):
                    if col in t.header and r.cells[t.col(col)] != want:
                        rep.diff(w, "%s %s: document %s | owner %s %s"
                                 % (eid, col, clip(r.cells[t.col(col)]), o.entry_file[eid], want))
        if first is None:
            continue
        m = re.match(r"(\d\d)_", doc.name)
        for eid in sorted(o.entries):
            e = o.entries[eid]
            if m and e["chapter"] == "CH" + m.group(1) and eid not in listed and not o.is_ext(eid) \
                    and eid not in ctx.scope.items:
                rep.diff(first.where(), "%s: no row in the overview of this file, but %s holds the entry with "
                                        "chapter = %s" % (eid, o.entry_file[eid], e["chapter"]))


def heading_ids(doc, rx):
    """Identifiers with which a heading of the document begins (a defining place)."""
    out = set()
    for _, _, text in doc.headings:
        m = rx.match(text)
        if m:
            out.add(m.group(0))
    return out


def prm_definitions(ctx):
    """PRM identifiers that docs/E_source_deviations.md defines: a heading begins with it, or it is the whole
    first cell of a table row (backticks aside)."""
    doc = ctx.docs.get(DEVIATIONS_DOC)
    if doc is None:
        raise StructureError("docs/%s is missing (the PRM identifiers of the deviation lists, check 15)"
                             % DEVIATIONS_DOC)
    out = heading_ids(doc, PRM_RE)
    for t in doc.tables:
        for r in t.rows:
            first = r.cells[0].strip("`").strip() if r.cells else ""
            if PRM_RE.fullmatch(first):
                out.add(first)
    return out


def outside_comments(doc):
    """The lines of a document with the text of HTML comments removed (fenced code is kept as it is)."""
    out, open_ = [], False
    for i, ln in enumerate(doc.lines):
        if doc.fence[i] is not None:
            out.append(ln)
            continue
        kept, pos = [], 0
        while pos <= len(ln):
            if open_:
                k = ln.find("-->", pos)
                if k < 0:
                    break
                open_, pos = False, k + 3
            else:
                k = ln.find("<!--", pos)
                kept.append(ln[pos:] if k < 0 else ln[pos:k])
                if k < 0:
                    break
                open_, pos = True, k + 4
        out.append("".join(kept))
    return out


def extension_registration_tests(tree, entry):
    """Local extension validation IDs may be defined in the generated Catch2 test."""
    ids = set()
    for source in entry.get("code", []):
        match = re.fullmatch(r"src/plugins/([A-Za-z0-9_]+)/[^/\\]+\.cpp", source)
        if match:
            test = os.path.join(tree, "src", "plugins", match[1], "test_registration.cpp")
            if os.path.isfile(test):
                ids.update(re.findall(r'^\s*TEST_CASE\s*\(\s*"(TST-ALG-9[0-9]{2})(?=[ "])',
                                      read_text(test), re.M))
    return ids


def check_owner_refs(ctx):
    """Check 15: in the reference fields of an entry (REF_FIELDS), every EQ-, TV-, TST- or REQ- identifier occurs
    in docs outside HTML comments, and every ADR- identifier begins a heading of docs/D_design_decisions.md;
    every PRM- identifier of the deviation list of an entry is defined in docs/E_source_deviations.md. Paths
    and other strings of the owner files are not read. Extension entries are checked as well; their EXT:<label>
    decision anchors belong to the README of the plug-in and are not looked up. Their validation.tst may
    reference the extension's own Catch2 registration test."""
    rep = ctx.rep
    o = ctx.owners
    present = set()
    for doc in ctx.docs.values():
        for ln in outside_comments(doc):
            present.update(x for x in REF_RE.findall(ln) if not x.startswith("ADR-"))
    records = None
    defined = None

    def field_strings(e, path):
        v = e
        for k in path:
            if not isinstance(v, dict) or k not in v:
                return []
            v = v[k]
        need(_strings(v), "%s: entry %s: %s is not an array of strings" % (o.entry_file[e["id"]], e["id"],
                                                                           ".".join(path)))
        return v

    for eid, e in o.entries.items():
        if eid in ctx.scope.items:
            continue
        src = o.entry_file[eid]
        local_tests = extension_registration_tests(ctx.tree, e) if o.is_ext(eid) else set()
        for path in REF_FIELDS:
            for s in field_strings(e, path):
                if s.startswith("EXT:"):
                    continue
                for x in REF_RE.findall(s):
                    if path == ("validation", "tst") and x in local_tests:
                        rep.count("check 15: local registration tests checked")
                        continue
                    rep.count("check 15: owner identifiers looked up in docs")
                    if x.startswith("ADR-"):
                        if records is None:
                            need(DECISIONS_DOC in ctx.docs, "docs/%s is missing (the ADR identifiers of the "
                                                            "owner files, check 15)" % DECISIONS_DOC)
                            records = heading_ids(ctx.docs[DECISIONS_DOC], re.compile(
                                r"ADR-[A-Za-z0-9]+(?:-[A-Za-z0-9]+)*(?![A-Za-z0-9_-])"))
                        if x not in records:
                            rep.diff(src, "%s %s: %s begins no heading of docs/%s" % (eid, ".".join(path), x,
                                                                                         DECISIONS_DOC))
                    elif x not in present:
                        where = "docs outside HTML comments"
                        if o.is_ext(eid) and path == ("validation", "tst") and re.fullmatch(r"TST-ALG-9[0-9]{2}", x):
                            where += " or the extension's test_registration.cpp"
                        rep.diff(src, "%s %s: %s occurs nowhere in %s" % (eid, ".".join(path), x, where))
        for x in e.get("deviation", []):
            rep.count("check 15: PRM identifiers looked up in docs/%s" % DEVIATIONS_DOC)
            if not PRM_RE.fullmatch(x):
                rep.diff(src, "%s deviation: %s is not a PRM identifier (PRM-<digits>)" % (eid, show(x)))
                continue
            if defined is None:
                defined = prm_definitions(ctx)
            if x not in defined:
                rep.diff(src, "%s deviation: %s is not defined in docs/%s (no heading begins with it and no "
                              "table row has it as its whole first cell)" % (eid, x, DEVIATIONS_DOC))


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
    if args.only == "owners" and not args.release:
        return
    scope = Scope(tree, owners)
    if scope.total():
        rep.note("%s lists %d items, %d keys, %d classes (%d exclusions)"
                 % (scope.rel, len(scope.items), len(scope.keys), len(scope.classes), scope.total()))
        if args.release:
            rep.diff(scope.rel, "the file lists %d names; a release needs it empty" % scope.total())
    if args.only == "owners":
        return
    docs = load_docs(tree)
    ctx = Ctx(tree, owners, scope, docs, rep)
    markers = sum(len(d.markers) for d in docs.values())
    need(markers, "docs holds no registry marker: the key index, the item tables, the used_if table, the two "
                  "count tables and every parameter table need their marker")
    rep.count("marker lines", markers)
    check_marker_use(ctx)
    check_scope_names(ctx)
    check_ids(ctx)
    check_item_tables(ctx)
    check_overview(ctx)
    check_param_tables(ctx)
    check_key_index(ctx)
    check_manifest_blocks(ctx)
    check_item_lines(ctx)
    check_cond_tables(ctx)
    check_paramdecl(ctx)
    check_value_classes(ctx)
    check_owner_refs(ctx)
    check_unmanaged(ctx)


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="backslashreplace", newline="\n")
        except (AttributeError, ValueError):
            pass
    # integers of any length are read and printed: an owner number outside 64 bits is then refused by name
    sys.set_int_max_str_digits(0)
    ap = argparse.ArgumentParser(description="Independent check of the registry owners against the derived "
                                             "schema and the documents under docs.")
    ap.add_argument("--tree", required=True, help="repository root")
    ap.add_argument("--release", action="store_true",
                    help="also fail while tools/registry/doc_scope.toml lists anything")
    ap.add_argument("--only", choices=["owners"],
                    help="owners: the checks of the owner files and the schema only (reads nothing under docs/)")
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
