# SPDX-License-Identifier: MIT
"""Self-test of the registry generator (gen.py) and of the independent check (verify.py).

    python -I -B tools/registry/selftest.py --tree <root> [--work <folder>] [--keep]

The test makes a fresh folder pharos_regselftest_* (under the system temporary folder, or under --work), copies
registry/, schemas/, docs/*.md and the tools into up to four subfolders (tree, tree2, ...), and runs gen.py
and verify.py there as subprocesses of the same interpreter; the cases are spread over the copies and their
results are printed in a fixed order. The tree itself is only read. The folder in which the work folder is made
is checked before anything is created: it must lie outside registry/, schemas/ and docs/ of the tree (a folder
on another drive is outside). The work folder is removed on every way out unless --keep is given.
When the authoring tool has registered local policies, both tools first check the complete input. The mutation
cases then use a private copy of the shipped registrations so that their pinned counts still check the same corpus.

Positive cases: the unmodified copy passes both tools and verify.py prints the pinned numbers of compared rows
(with --only owners the numbers of the owner checks alone) and no line with the prefix FINDING, since every
check is fatal; a second generation changes no byte; schemas/config.schema.toml is regenerated identically
after it was deleted; every generated cell is regenerated identically after it was wiped (the wipe uses the
table reader of this file); the rows of the key index, the item tables and the count tables come back after
all rows but the first of each table were deleted; an extension entry (ALG-EXT-) changes the schema and nothing
in docs; prose cells and notes stay as edited.

Negative cases: one change per compared form, on the document side and on the owner side. Each case states
the exit code each tool must return (exactly) and the names an output line of that tool must hold. Cases that
need a link, a read-only file or a file held open are made where the system allows it; a case that could not be
made is printed with the prefix SKIP and is not counted. Where a case names several things, one output line
must hold them all; some cases need a line for each.

Case names say what the case changes or requires, and where (chapter row, key index row, owner, ...). A case
of a rule area whose words do not begin with that area starts with the area and a colon: ParamDecl cell,
ParamDecl table, table row, managed table, condition table, manifest block, per-value class, item section,
overview table, ID mention, scope list, references, parameter entry, evidence tag, citations and adr, deviation
list, owner shape, owner string, cell syntax, compared form, structure file, committed schema, class_values
element, accepted edit (edits that both tools must accept), messages, verify.py options, output writing, output
link and work folder. Names are unique within a run; the lines of one case share its name.

Exit codes: 0 every case behaved as required; 1 at least one case did not; 2 the test could not be set up (the
tree does not hold what a case edits, or the work folder cannot be made where it was asked for); 3 internal
error.
"""
import argparse
import ast
import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import threading
import tomllib
import traceback

sys.dont_write_bytecode = True
_HERE = os.path.dirname(os.path.abspath(__file__))
if _HERE not in sys.path:
    sys.path.insert(0, _HERE)

TOOLS = ["gen.py", "reglib.py", "docgen.py", "tomlout.py", "verify.py"]
SCOPE_REL = "tools/registry/doc_scope.toml"
SCHEMA_REL = "schemas/config.schema.toml"

# Numbers verify.py prints for the tree as committed ("rows and cells compared per form"). They move only when
# an owner file, a managed table or the set of item sections and condition rows of the chapters changes; update
# them in the same change.
PINNED = [
    ("registry entries", 94), ("registry parameters", 221), ("structure elements", 72),
    ("schema elements compared", 326), ("tags lists checked", 31),
    ("marker lines", 113),
    ("entries checked for a defining heading", 93), ("item rows", 93),
    ("used-if rows", 12), ("used-if rows: items", 18), ("count rows", 24), ("check 14: overview tables", 10),
    ("check 14: overview rows", 54), ("ten-column tables", 98),
    ("ten-column rows: managed", 361), ("cells compared: Unit", 589), ("cells compared: Type", 589),
    ("default cells compared", 596), ("default form: plain default", 436), ("range cells compared", 596),
    ("cells compared: Tag", 289), ("cells compared: Layer", 589), ("default form: None forms", 58),
    ("shared-key rows", 6), ("shared-key rows: keys", 15), ("default form: required_if", 66),
    ("default form: default_if", 36), ("default form: list", 57), ("class rows (track_class.<name>.*)", 13),
    ("default form: per-class", 27),
    ("ten-column rows: not managed (session., edfcal., pub., const., <s>)", 18), ("rows in quoted tables", 13),
    ("structure-key rows", 81), ("default form: structure key", 81), ("default form: string", 10),
    ("appendix copy rows", 73), ("owner keys checked for a row in their chapter", 293), ("index rows", 219),
    ("cells compared: Item", 219), ("cells compared: Definition", 219), ("manifest blocks compared", 2),
    ("check 9: 'Variants: `<name>` ... default' lines", 68), ("check 9: Role / Result impact / Status lines", 93),
    ("check 9: 'Variants: default `<name>`' lines", 7), ("check 9: 'Variant: <section>' references", 1),
    ("check 9: 'Variants:' lines with a variant table below", 17), ("check 10: condition rows", 14),
    ("check 10: condition rows: keys", 25), ("check 10: used_if rows", 14), ("check 11: ParamDecl rows", 8),
    ("check 12: per-value classes", 21), ("check 12: defining rows read", 22),
    ("check 15: owner identifiers looked up in docs", 1076),
    ("check 15: PRM identifiers looked up in docs/E_source_deviations.md", 110),
    ("check 16: ACTIVE entries checked for citations or adr", 92),
    ("check 17: parameters with a default and evidence tags", 183),
]
# The forms that verify.py --only owners prints: the owner checks, without reading docs.
OWNER_FORMS = ("registry entries", "registry parameters", "structure elements", "schema elements compared",
               "tags lists checked", "check 16: ACTIVE entries checked for citations or adr",
               "check 17: parameters with a default and evidence tags")
# A number that follows the prose of the documents (every mention of an item ID is counted): only required to be
# printed and positive.
UNPINNED = ("ID mentions checked",)

MARK = re.compile(r"^<!--\s*registry:([a-z-]+(?: [A-Za-z]+)?)\s*-->$")
PIPE = re.compile(r"(?<!\\)\|")
NOTE = re.compile(r"<br\s*/?>", re.I)
FENCE = re.compile(r"^ {0,3}(`{3,}|~{3,})")
QUOTE = re.compile(r"^((?:> ?)*)")
BACKTICKED = re.compile(r"`([^`]*)`")
MACHINE = {
    "params": ("Unit", "Type", "Default", "Allowed range", "Tag", "Layer"),
    "key-index": ("Type", "Unit", "Default", "Allowed range", "Item", "Definition", "Layer"),
    "items": ("Role", "Result impact", "Status", "Default variant", "Other variants / enums", "Layer"),
    "used-if": ("`used_if`",),
}
SYNCED = ("key-index", "items", "counts")
UNTOUCHED = ("session.", "edfcal.", "pub.", "const.")

KEY = "tracker.assoc.nonassign_cost_frac"
CH00 = "docs/00_document_guide.md"
CH04 = "docs/04_coordinates_earth.md"
CH06 = "docs/06_radar_sensor_model.md"
CH07 = "docs/07_tracker_track_management.md"
CH05 = "docs/05_target_models.md"
CH08 = "docs/08_resource_management.md"
CH09 = "docs/09_scheduling_algorithms.md"
CH10 = "docs/10_scenarios.md"
CH12 = "docs/12_logs_manifest.md"
APP_D = "docs/D_design_decisions.md"
INDEX = "docs/registry_index.md"
TRK = "registry/trk.toml"
ALG = "registry/alg.toml"
EVL = "registry/evl.toml"
RRM = "registry/rrm.toml"
GEO = "registry/geo.toml"
RUN_SCHEMA = "schemas/manifest.schema.json"
CAMPAIGN_SCHEMA = "schemas/campaign_manifest.schema.json"
TGT = "registry/tgt.toml"
STRUCT = "schemas/structure.toml"
ITEM = "MDL-TRK-ASSOC-v1"
GATE = "MDL-TRK-GATE-v1"
A_LAT = "track_class.aircraft.a_lat_max_mps2"
A_LAT_GENERIC = "track_class.<class>.a_lat_max_mps2"
CT_BASIS = "track_class.aircraft.ct_sigma_basis"
TURN = "target.aircraft.markov.turn_max_s"
TURN_CELL = "20.0 if `key kind = AIRCRAFT-RANDOM`; otherwise none"
ARC_CELL = "None; required if `key kind = AIRCRAFT-ARC`"
PATTERN_CELL = "`^(0\\|[1-9][0-9]*)\\.(0\\|[1-9][0-9]*)$`"
SQUARED = "m/s\u00b2"
CUBED = "m/s\u00b3"

EXT_ENTRY = """
[[entry]]
id = "ALG-EXT-SELFTEST-v1"
version = 1
title = "Extension entry of the registry self-test"
area = "ALG"
role = "CONTROL"
result_impact = "RESULT"
status = "ACTIVE"
basis = "DESIGN"
default_variant = "KEY"
used_if = "plugin ALG-EXT-SELFTEST-v1"
layers = ["L2"]
chapter = "CH09"
adr = ["EXT:selftest"]

  [[entry.variant]]
  name = "KEY"
  tag = "A"
  implemented = true
  class = "STANDARD"

  [[entry.param]]
  key = "alg.ext_selftest.gain"
  unit = "-"
  type = "float64"
  default = 1.0
  range = "(0, 10]"
  tag = "A"
  layer = "EXPERIMENT"
  card = true
  hash = true
  scope = "PLUGIN"
  files = ["SCENARIO", "PRESET", "CAMPAIGN-SET", "CLI"]
  item = ["ALG-EXT-SELFTEST-v1"]
  variants = ["*"]
  since = "1.0"
  doc = "CH09"
"""


class SetupError(Exception):
    """The tree does not hold what a case needs (exit code 2)."""


# ------------------------------------------------------------------------------------------- table reader

class Table:
    def __init__(self, kind, arg, marker, header, rows):
        self.kind = kind          # params, key-index, items, used-if, counts
        self.arg = arg            # domain of an item table, status or class of a count table
        self.marker = marker      # line index of the marker line
        self.header = header      # stripped header cells
        self.rows = rows          # line indices of the data rows

    def col(self, name):
        if name not in self.header:
            raise SetupError("a table under registry:%s has no column %s" % (self.kind, name))
        return self.header.index(name)


class Doc:
    """Lines of one Markdown file and its tables under a marker line."""

    def __init__(self, data):
        self.lines = data.decode("utf-8").split("\n")
        self.tables = []
        fence = None
        i, n = 0, len(self.lines)
        while i < n:
            body = self.body(i)
            fm = FENCE.match(body)
            if fence is not None:
                if fm and fm.group(1)[0] == fence[0] and len(fm.group(1)) >= len(fence) \
                        and body[fm.end():].strip() == "":
                    fence = None
                i += 1
                continue
            if fm:
                fence = fm.group(1)
                i += 1
                continue
            m = MARK.match(body.strip())
            if m and i + 3 < n and self.body(i + 1).strip() == "" and self.cells(i + 2) is not None:
                words = m.group(1).split(" ")
                rows = []
                j = i + 4
                while j < n and self.cells(j) is not None and self.prefix(j) == self.prefix(i + 2):
                    rows.append(j)
                    j += 1
                self.tables.append(Table(words[0], " ".join(words[1:]), i,
                                         [c.strip() for c in self.cells(i + 2)], rows))
                i = j
                continue
            i += 1

    def prefix(self, i):
        return QUOTE.match(self.lines[i]).group(1)

    def body(self, i):
        line = self.lines[i].rstrip("\r")
        return line[QUOTE.match(line).end():]

    def cells(self, i):
        b = self.body(i).rstrip()
        if len(b) < 2 or not b.startswith("|") or not b.endswith("|") or b.endswith("\\|"):
            return None
        return PIPE.split(b)[1:-1]

    def set_cells(self, i, cells):
        cr = "\r" if self.lines[i].endswith("\r") else ""
        self.lines[i] = self.prefix(i) + "|" + "|".join(cells) + "|" + cr

    def data(self):
        return "\n".join(self.lines).encode("utf-8")

    def idents(self, table, i):
        first = self.cells(i)[0]
        if table.kind in ("params", "key-index"):
            return BACKTICKED.findall(first)
        if table.kind == "used-if":
            return [x.strip() for x in first.split(",")]
        return [first.strip()]

    def find(self, kind, ident, arg=None, nth=None):
        """(table, line index) of the one row of a table of this kind that carries the name; with `nth` as
        (number, count), row `number` of the exactly `count` rows that carry it."""
        hits = []
        for t in self.tables:
            if t.kind != kind or (arg is not None and t.arg != arg):
                continue
            for i in t.rows:
                if ident in self.idents(t, i):
                    hits.append((t, i))
        if nth is not None and len(hits) == nth[1]:
            return hits[nth[0]]
        if len(hits) != 1 or nth is not None:
            raise SetupError("%d rows carry %s in the tables under registry:%s, %d needed"
                             % (len(hits), ident, kind + (" " + arg if arg else ""), nth[1] if nth else 1))
        return hits[0]


def distinct_lines(hits):
    """True when every list of line numbers in `hits` can give its own line, no line given twice."""
    taken = {}

    def place(t, seen):
        for k in hits[t]:
            if k not in seen:
                seen.add(k)
                if k not in taken or place(taken[k], seen):
                    taken[k] = t
                    return True
        return False
    return all(place(t, set()) for t in range(len(hits)))


def gen_part(cell):
    m = NOTE.search(cell)
    return (cell[:m.start()] if m else cell).strip()


def note_part(cell):
    m = NOTE.search(cell)
    return cell.strip()[NOTE.search(cell.strip()).start():] if m else ""


def with_gen(cell, text):
    return " " + text + note_part(cell) + " "


# ------------------------------------------------------------------------------------------------ work copy

def run(cmd, env=None):
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
    return p.returncode, p.stdout.decode("utf-8", "backslashreplace"), p.stderr.decode("utf-8", "backslashreplace")


class Work:
    def __init__(self, tree, top, copy):
        self.tree = tree
        self.top = top        # the work folder, in which the copies lie
        self.copy = copy
        self.outside = copy + "_outside"   # for what a case puts outside its copy
        self.results = []     # (ok, text); ok is None for a case that could not be made
        self.pristine = {rel: self.read(rel) for rel in self.files()}    # the copy as it was made

    # -- files

    def path(self, rel):
        return os.path.join(self.copy, *rel.split("/"))

    def read(self, rel):
        with open(self.path(rel), "rb") as f:
            return f.read()

    def write(self, rel, data):
        with open(self.path(rel), "wb") as f:
            f.write(data)

    def remove(self, rel):
        os.remove(self.path(rel))

    def files(self):
        """Relative paths of every file of the copy that a tool reads or writes."""
        out = []
        for sub in ("registry", "registry/status", "schemas", "docs"):
            if os.path.isdir(self.path(sub)):
                for n in sorted(os.listdir(self.path(sub))):
                    if os.path.isfile(self.path(sub + "/" + n)):
                        out.append(sub + "/" + n)
        if os.path.isfile(self.path(SCOPE_REL)):
            out.append(SCOPE_REL)
        return out

    def restore(self, state=None):
        """Bring the copy back to the state in which it was made (or to a state taken with snapshot()), whoever
        changed it (a case or a tool)."""
        state = self.pristine if state is None else state
        for rel in self.files():
            if rel not in state:
                os.remove(self.path(rel))
        for rel, data in state.items():
            if not os.path.isfile(self.path(rel)) or self.read(rel) != data:
                self.write(rel, data)

    def snapshot(self):
        return {rel: self.read(rel) for rel in self.files()}

    def listing(self):
        """Every name under registry/, schemas/ and docs/ of the copy (a file a tool left behind shows here)."""
        out = []
        for sub in ("registry", "schemas", "docs"):
            for root, dirs, names in os.walk(self.path(sub)):
                for n in dirs + names:
                    out.append(os.path.relpath(os.path.join(root, n), self.copy).replace(os.sep, "/"))
        return sorted(out)

    def derived(self):
        """Relative paths of every file under schemas/ and docs of the copy."""
        out = []
        for sub in ("schemas", "docs"):
            for n in sorted(os.listdir(self.path(sub))):
                if os.path.isfile(self.path(sub + "/" + n)):
                    out.append(sub + "/" + n)
        return out

    def hashes(self):
        return {rel: hashlib.sha256(self.read(rel)).hexdigest() for rel in self.derived()}

    # -- tools

    def command(self, name, args):
        return [sys.executable, "-I", "-B", self.path("tools/registry/" + name), "--tree", self.copy] + list(args)

    def tool(self, name, *args):
        return run(self.command(name, args))

    def start(self, name, args):
        """Start one tool without waiting for it; expect(..., proc=) takes its result."""
        return subprocess.Popen(self.command(name, args), stdout=subprocess.PIPE, stderr=subprocess.PIPE)

    # -- results

    def record(self, ok, text):
        self.results.append((bool(ok), text))

    def skip(self, case, why):
        """A case that this system does not allow to be made; printed, not counted."""
        self.results.append((None, "%s: %s" % (case, why)))

    def expect(self, case, name, args, code, names=(), absent=(), proc=None, distinct=False):
        """Run one tool; require the exit code and, for each tuple of `names`, one output line holding them all
        (with `distinct`, a different line for each tuple)."""
        if proc is None:
            got, out, err = self.tool(name, *args)
        else:
            out, err = (x.decode("utf-8", "backslashreplace") for x in proc.communicate())
            got = proc.returncode
        lines = (out + "\n" + err).split("\n")
        label = "%s: %s %s" % (case, name, " ".join(args) if args else "(no option)")
        problems = []
        if got != code:
            problems.append("exit code %d, required %d" % (got, code))
        hits = [[k for k, ln in enumerate(lines) if all(x in ln for x in tup)] for tup in names]
        for tup, found in zip(names, hits):
            if not found:
                problems.append("no output line holds " + " + ".join(repr(x) for x in tup))
        if distinct and all(hits) and not distinct_lines(hits):
            problems.append("no %d different output lines hold %s" % (len(names), "; ".join(
                " + ".join(repr(x) for x in tup) for tup in names)))
        for tup in absent:
            if any(all(x in ln for x in tup) for ln in lines):
                problems.append("an output line holds " + " + ".join(repr(x) for x in tup))
        if got == 3 or "Traceback" in err:
            problems.append("the tool reported an internal error")
        text = "%s: required exit %d, observed %d" % (label, code, got)
        if problems:
            text += " -- " + "; ".join(problems)
        self.record(not problems, text)
        return got, out, err

    def check(self, case, cond, text):
        self.record(bool(cond), "%s: %s" % (case, text))

    # -- mutations (each asserts that the tree holds what it changes)

    def sub(self, rel, old, new, count=1):
        text = self.read(rel).decode("utf-8")
        if text.count(old) != count:
            raise SetupError("%s holds %r %d times, %d needed" % (rel, old, text.count(old), count))
        self.write(rel, text.replace(old, new).encode("utf-8"))

    def append(self, rel, text):
        self.write(rel, self.read(rel) + text.encode("utf-8"))

    def line(self, rel, start, func, nth=0, count=1):
        """Replace the line number `nth` of the exactly `count` lines that start with `start` by func(line): a
        string, a list of lines, or None (the line is deleted)."""
        lines = self.read(rel).decode("utf-8").split("\n")
        hits = [i for i, ln in enumerate(lines) if ln.startswith(start)]
        if len(hits) != count:
            raise SetupError("%s holds %d lines starting with %r, %d needed" % (rel, len(hits), start, count))
        new = func(lines[hits[nth]])
        lines[hits[nth]:hits[nth] + 1] = [] if new is None else [new] if isinstance(new, str) else list(new)
        self.write(rel, "\n".join(lines).encode("utf-8"))

    def in_line(self, rel, start, old, new, nth=0, count=1):
        """Replace `old`, which the line must hold exactly once, in a line chosen as in line()."""
        def func(ln):
            if ln.count(old) != 1:
                raise SetupError("%s: the line starting with %r holds %r %d times, one is needed"
                                 % (rel, start, old, ln.count(old)))
            return ln.replace(old, new)
        self.line(rel, start, func, nth, count)

    def sub_everywhere(self, sub, old, new):
        """Replace every occurrence of `old` in the files of one folder of the copy; at least one is needed."""
        n = 0
        for rel in self.files():
            if rel.startswith(sub + "/"):
                text = self.read(rel).decode("utf-8")
                if old in text:
                    n += text.count(old)
                    self.write(rel, text.replace(old, new).encode("utf-8"))
        if not n:
            raise SetupError("no file under %s holds %r" % (sub, old))

    def move_param(self, rel, key, target):
        """Move the [[entry.param]] block of `key`, unchanged, to the end of the entry `target` of the same file."""
        lines = self.read(rel).decode("utf-8").split("\n")
        at = [i for i, ln in enumerate(lines) if ln == '  key = "%s"' % key]
        if len(at) != 1 or lines[at[0] - 1] != "  [[entry.param]]":
            raise SetupError("%s: the parameter block of %s was not found" % (rel, key))
        end = at[0]
        while end < len(lines) and not lines[end].lstrip().startswith("[["):
            end += 1
        block = lines[at[0] - 1:end]
        del lines[at[0] - 1:end]
        ids = [i for i, ln in enumerate(lines) if ln == 'id = "%s"' % target]
        if len(ids) != 1:
            raise SetupError("%s: the entry %s was not found" % (rel, target))
        end = ids[0]
        while end < len(lines) and lines[end] != "[[entry]]":
            end += 1
        if block[-1] != "":
            block.append("")
        lines[end:end] = block
        self.write(rel, "\n".join(lines).encode("utf-8"))

    def owner(self, rel, anchor, old, new):
        """Replace `old` once inside the TOML table that starts at the one line equal to `anchor`."""
        lines = self.read(rel).decode("utf-8").split("\n")
        starts = [i for i, ln in enumerate(lines) if ln.rstrip("\r") == anchor]
        if len(starts) != 1:
            raise SetupError("%s holds the line %r %d times, one is needed" % (rel, anchor, len(starts)))
        end = starts[0] + 1
        while end < len(lines) and not lines[end].lstrip().startswith("[["):
            end += 1
        block = "\n".join(lines[starts[0]:end])
        if block.count(old) != 1:
            raise SetupError("%s: the table of %r holds %r %d times, one is needed"
                             % (rel, anchor, old, block.count(old)))
        lines[starts[0]:end] = block.replace(old, new).split("\n")
        self.write(rel, "\n".join(lines).encode("utf-8"))

    def doc(self, rel):
        return Doc(self.read(rel))

    def cell(self, rel, kind, ident, column, old, new, arg=None, nth=None):
        """Replace the generated part of one machine cell; the note stays."""
        d = self.doc(rel)
        t, i = d.find(kind, ident, arg, nth)
        cells = d.cells(i)
        c = t.col(column)
        if gen_part(cells[c]) != old:
            raise SetupError("%s: the cell %s of %s holds %r, not %r" % (rel, column, ident, gen_part(cells[c]), old))
        cells[c] = with_gen(cells[c], new)
        d.set_cells(i, cells)
        self.write(rel, d.data())

    def raw_cell(self, rel, kind, ident, column, func, nth=None):
        d = self.doc(rel)
        t, i = d.find(kind, ident, None, nth)
        cells = d.cells(i)
        cells[t.col(column)] = func(cells[t.col(column)])
        d.set_cells(i, cells)
        self.write(rel, d.data())

    def del_row(self, rel, kind, ident):
        d = self.doc(rel)
        _, i = d.find(kind, ident)
        del d.lines[i]
        self.write(rel, d.data())

    def edit_lines(self, rel, kind, ident, func, arg=None):
        """func(doc, table, row line index) edits doc.lines in place."""
        d = self.doc(rel)
        t, i = d.find(kind, ident, arg)
        func(d, t, i)
        self.write(rel, d.data())

    def after_heading(self, rel, heading, old, new, within=40):
        """Replace `old` in the first line that holds it below the one heading line that starts with `heading`."""
        lines = self.read(rel).decode("utf-8").split("\n")
        starts = [i for i, ln in enumerate(lines) if ln.startswith(heading)]
        if len(starts) != 1:
            raise SetupError("%s holds %d lines starting with %r, one is needed" % (rel, len(starts), heading))
        for i in range(starts[0], min(len(lines), starts[0] + within)):
            if old in lines[i]:
                lines[i] = lines[i].replace(old, new, 1)
                self.write(rel, "\n".join(lines).encode("utf-8"))
                return
        raise SetupError("%s: no line holds %r below the heading %r" % (rel, old, heading))

    def scope_file(self, items=(), keys=(), classes=()):
        """Rewrite doc_scope.toml of the copy with the listed names added."""
        cur = {"items": [], "keys": [], "classes": []}
        if os.path.exists(self.path(SCOPE_REL)):
            cur.update(tomllib.loads(self.read(SCOPE_REL).decode("utf-8")))
        new = {"items": list(cur["items"]) + list(items), "keys": list(cur["keys"]) + list(keys),
               "classes": list(cur["classes"]) + list(classes)}
        text = "# SPDX-License-Identifier: MIT\n"
        for name in ("items", "keys", "classes"):
            text += "%s = [%s]\n" % (name, ", ".join('"%s"' % x for x in new[name]))
        self.write(SCOPE_REL, text.encode("utf-8"))


# --------------------------------------------------------------------------------------------- positive cases

def registry_keys(w):
    keys = set()
    for n in sorted(os.listdir(w.path("registry"))):
        if n.endswith(".toml"):
            for e in tomllib.loads(w.read("registry/" + n).decode("utf-8")).get("entry", []):
                for p in e.get("param", []):
                    keys.add(p["key"])
    return keys


def is_registry_key(key, keys):
    if key in keys:
        return True
    m = re.fullmatch(r"track_class\.([^.<>*]+)\.(.+)", key)
    return bool(m and "track_class.<class>." + m.group(2) in keys)


def machine_columns(doc, table, i, keys):
    """Column indices of the generated cells of one row."""
    if table.kind == "counts":
        return list(range(1, len(table.header)))
    names = MACHINE[table.kind]
    if table.kind == "params":
        ids = doc.idents(table, i)
        if ids and all(k.startswith(UNTOUCHED) or "<s>" in k for k in ids):
            return []
        if not all(is_registry_key(k, keys) for k in ids):
            names = tuple(x for x in names if x != "Tag")
    return [c for c, h in enumerate(table.header) if h in names]


def generated_set(w, kinds):
    """{(file, table kind and argument, row name, column, generated part)} of the tables of these kinds."""
    out = set()
    keys = registry_keys(w)
    for rel in w.derived():
        if not rel.endswith(".md"):
            continue
        d = w.doc(rel)
        for t in d.tables:
            if t.kind not in kinds:
                continue
            for i in t.rows:
                cells = d.cells(i)
                name = ",".join(d.idents(t, i))
                for c in machine_columns(d, t, i, keys):
                    out.add((rel, t.kind + " " + t.arg, name, t.header[c], gen_part(cells[c])))
    return out


def parse_counts(out):
    counts = {}
    for ln in out.split("\n"):
        m = re.fullmatch(r"  (.+): (\d+)", ln)
        if m:
            counts[m.group(1)] = int(m.group(2))
    return counts


def scope_lists(w):
    if not os.path.exists(w.path(SCOPE_REL)):
        return False
    d = tomllib.loads(w.read(SCOPE_REL).decode("utf-8"))
    return bool(d.get("items") or d.get("keys") or d.get("classes"))


# A wiped cell of each table kind that each tool must name (file, key or ID, column) when the generated cells are wiped.
WIPED_GEN = [("07_tracker_track_management.md", KEY, "Default"), ("07_tracker_track_management.md", KEY, "Unit"),
             ("10_scenarios.md", KEY, "Item"), ("registry_index.md", ITEM, "Role"),
             ("registry_index.md", "MDL-TGT-AIRSEG-v1", "used_if"), ("registry_index.md", "counts status")]
WIPED_VERIFY = [("07_tracker_track_management.md", KEY, "Default"), ("10_scenarios.md", KEY, "Default"),
                ("registry_index.md", ITEM, "Role"), ("registry_index.md", "counts status")]


def positive(w):
    case = "unmodified copy"
    w.expect(case, "gen.py", ["--check"], 0)
    w.expect(case, "gen.py", ["--check", "--only", "schema"], 0)
    w.expect(case, "gen.py", ["--check", "--only", "docs"], 0)
    _, out, _ = w.expect(case, "verify.py", ["--only", "owners"], 0)
    counts = parse_counts(out)
    pinned = dict(PINNED)
    w.check(case, sorted(counts) == sorted(OWNER_FORMS) and all(counts[f] == pinned[f] for f in OWNER_FORMS),
            "verify.py --only owners prints exactly the owner forms with the pinned numbers (%s)"
            % ", ".join("%s: %s" % (f, n) for f, n in sorted(counts.items())))
    lists = scope_lists(w)
    _, out, _ = w.expect(case, "verify.py", [], 0, names=[("NOTE", SCOPE_REL)] if lists else [])
    counts = parse_counts(out)
    for form, n in PINNED:
        w.check(case, counts.get(form) == n, "verify.py prints '%s: %s', pinned %d" % (form, counts.get(form), n))
    for form in UNPINNED:
        w.check(case, counts.get(form, 0) > 0, "verify.py prints '%s: %s', required positive"
                % (form, counts.get(form)))
    extra = sorted(set(counts) - {f for f, _ in PINNED} - set(UNPINNED))
    w.check(case, not extra, "verify.py prints no form that is not pinned (%s)" % (", ".join(extra) or "none"))
    held = [ln for ln in out.split("\n") if ln.startswith("FINDING") or "accepted finding" in ln]
    w.check(case, not held, "every check is fatal: verify.py prints no FINDING line and no line about accepted "
            "findings (%d printed)" % len(held))
    if lists:
        w.expect("release gate", "verify.py", ["--release"], 1, names=[(SCOPE_REL, "release")])
    else:
        w.expect("release gate", "verify.py", ["--release"], 0)

    case = "class row without a class element"
    d = w.doc(CH07)
    t, i = d.find("params", CT_BASIS)
    w.check(case, gen_part(d.cells(i)[t.col("Default")]) == "TOTAL",
            "the Default cell of %s is TOTAL" % CT_BASIS)

    case = "second generation"
    before = w.hashes()
    for k in (1, 2):
        code, out, err = w.tool("gen.py")
        w.check(case, code == 0 and out == "" and err == "", "run %d: exit %d, %d bytes printed" %
                (k, code, len(out) + len(err)))
    w.check(case, w.hashes() == before, "no byte under schemas/ and docs changed")

    case = "schema regenerated"
    committed = w.read(SCHEMA_REL)
    w.remove(SCHEMA_REL)
    w.expect(case, "gen.py", ["--check"], 1, names=[(SCHEMA_REL, "does not exist")])
    w.expect("committed schema missing", "verify.py", [], 1, names=[(SCHEMA_REL, "does not exist")])
    code, out, _ = w.tool("gen.py")
    w.check(case, code == 0 and out.split() == ["wrote", SCHEMA_REL], "gen.py wrote only %s" % SCHEMA_REL)
    w.check(case, w.read(SCHEMA_REL) == committed, "%s is byte-identical after regeneration" % SCHEMA_REL)
    code, out, err = w.tool("gen.py")
    w.check(case, code == 0 and out == "" and err == "", "the next run prints nothing")
    w.restore()

    case = "generated cells wiped"
    keys = registry_keys(w)
    wiped = 0
    files = 0
    for rel in w.derived():
        if not rel.endswith(".md"):
            continue
        d = w.doc(rel)
        n = 0
        for t in d.tables:
            for i in t.rows:
                cells = d.cells(i)
                for c in machine_columns(d, t, i, keys):
                    cells[c] = with_gen(cells[c], "?")
                    n += 1
                d.set_cells(i, cells)
        if n:
            w.write(rel, d.data())
            wiped += n
            files += 1
    w.check(case, wiped > 0, "%d generated cells in %d files replaced by '?'" % (wiped, files))
    # The schema is still the committed file here, so each tool has to object to the wiped cells themselves.
    code, out, _ = w.expect(case, "gen.py", ["--check"], 1, names=WIPED_GEN, absent=[(SCHEMA_REL,)])
    reported = sum(1 for ln in out.split("\n") if ln.startswith("  docs/"))
    w.check(case, reported == wiped, "gen.py --check lists %d cells, %d were wiped" % (reported, wiped))
    w.expect(case, "verify.py", [], 2, names=WIPED_VERIFY, absent=[(SCHEMA_REL,)])
    w.remove(SCHEMA_REL)
    code, out, _ = w.tool("gen.py")
    w.check(case, code == 0, "gen.py exit %d" % code)
    w.check(case, w.hashes() == before, "every file under schemas/ and docs is byte-identical to the "
                                         "committed file")
    d = w.doc(CH07)
    t, i = d.find("params", CT_BASIS)
    w.check(case, gen_part(d.cells(i)[t.col("Default")]) == "TOTAL",
            "the Default cell of %s is TOTAL again" % CT_BASIS)
    code, out, err = w.tool("gen.py")
    w.check(case, code == 0 and out == "" and err == "", "the next run prints nothing")
    w.restore()

    case = "rows of the synced tables deleted"
    want = generated_set(w, SYNCED)
    count_lines = {}
    deleted = 0
    for rel in w.derived():
        if not rel.endswith(".md"):
            continue
        d = w.doc(rel)
        drop = []
        for t in d.tables:
            if t.kind in SYNCED:
                drop.extend(t.rows[1:])     # every row but the first: a table with no row is a structure error
                if t.kind == "counts":
                    count_lines[t.arg] = [d.lines[i] for i in [t.marker + 2, t.marker + 3] + t.rows]
        if drop:
            for i in sorted(drop, reverse=True):
                del d.lines[i]
            w.write(rel, d.data())
            deleted += len(drop)
    w.check(case, deleted > 0 and len(count_lines) == 2, "%d rows deleted, %d count tables" %
            (deleted, len(count_lines)))
    w.expect(case, "gen.py", ["--check"], 1)
    code, out, _ = w.tool("gen.py")
    w.check(case, code == 0, "gen.py exit %d" % code)
    got = generated_set(w, SYNCED)
    w.check(case, got == want, "the set of (row, column, generated part) equals the committed set "
                               "(%d cells; %d missing, %d unexpected)" % (len(want), len(want - got), len(got - want)))
    d = w.doc(INDEX)
    now = {t.arg: [d.lines[i] for i in [t.marker + 2, t.marker + 3] + t.rows] for t in d.tables
           if t.kind == "counts"}
    w.check(case, now == count_lines, "the two count tables are byte-identical to the committed tables")
    w.expect(case, "gen.py", ["--check"], 0)
    w.expect(case, "verify.py", [], 0)
    w.restore()

    case = "extension entry"
    w.append(ALG, EXT_ENTRY)
    w.expect(case + " before regeneration", "gen.py", ["--check"], 1, names=[(SCHEMA_REL, "alg.ext_selftest.gain")])
    w.expect(case + " before regeneration", "verify.py", [], 1, names=[(SCHEMA_REL, "alg.ext_selftest.gain")])
    code, out, _ = w.tool("gen.py")
    w.check(case, code == 0 and out.split() == ["wrote", SCHEMA_REL], "gen.py wrote only %s" % SCHEMA_REL)
    now = w.hashes()
    w.check(case, all(now[r] == before[r] for r in before if r.startswith("docs/")), "docs is unchanged")
    w.check(case, b"alg.ext_selftest.gain" in w.read(SCHEMA_REL), "the schema holds the extension key")
    w.expect(case, "gen.py", ["--check"], 0)
    _, out, _ = w.expect(case, "verify.py", [], 0)
    counts = parse_counts(out)
    moved = {"registry entries": 1, "registry parameters": 1, "schema elements compared": 1,
             "check 16: ACTIVE entries checked for citations or adr": 1,
             "check 17: parameters with a default and evidence tags": 1}
    bad = [f for f, n in PINNED if counts.get(f) != n + moved.get(f, 0)]
    bad += sorted(set(counts) - {f for f, _ in PINNED} - set(UNPINNED))
    w.check(case, not bad, "verify.py counts one more entry, parameter and schema element, one more ACTIVE entry "
                           "and one more parameter with a default, and nothing else (%s)" % (", ".join(bad) or
                                                                                              "as required"))
    w.restore()
    w.append(ALG, EXT_ENTRY.replace('adr = ["EXT:selftest"]\n', ""))
    w.expect("citations and adr: extension entry without citations and adr", "verify.py", ["--only", "owners"], 1,
             names=[(ALG, "ALG-EXT-SELFTEST-v1", "citations")])
    w.restore()

    case = "prose and notes are not generated"
    w.raw_cell(CH07, "params", KEY, "Meaning", lambda c: " An edited meaning cell ")
    w.raw_cell(CH07, "params", KEY, "Default", lambda c: " 0.5<br>an author note ")
    w.raw_cell(CH10, "key-index", KEY, "Default", lambda c: " 0.5<BR/>a note behind another tag spelling ")
    edited = w.hashes()
    w.expect(case, "gen.py", ["--check"], 0)
    w.expect(case, "verify.py", [], 0)
    code, out, err = w.tool("gen.py")
    w.check(case, code == 0 and out == "" and w.hashes() == edited, "gen.py leaves the edited cells in place")
    w.restore()


def case_jobs(cases):
    """Jobs of a list of cases. Each entry: (case, mutation, gen.py --check requirement, verify.py requirement);
    a requirement is (exit code, [names one output line must hold], [names no output line may hold], True when
    each tuple of names needs a line of its own)."""
    def job_of(case, mutate, gen, ver):
        def job(w):
            mutate(w)
            # neither call writes, so the two tools read the mutated copy side by side
            procs = [w.start("gen.py", ["--check"]), w.start("verify.py", [])]
            for name, args, req, proc in (("gen.py", ["--check"], gen, procs[0]), ("verify.py", [], ver, procs[1])):
                w.expect(case, name, args, req[0], names=req[1], absent=req[2] if len(req) > 2 else (), proc=proc,
                         distinct=len(req) > 3 and req[3])
            w.restore()
        return job
    return [job_of(*c) for c in cases]


# --------------------------------------------------------------------------------------------- negative cases

def negative():
    doc_scope = "doc_scope.toml"
    cases = [
        # plain float default
        ("plain default, chapter row",
         lambda w: w.cell(CH07, "params", KEY, "Default", "0.5", "0.6"),
         (1, [("07_tracker_track_management.md", KEY, "Default")]),
         (1, [("07_tracker_track_management.md", KEY, "Default")])),
        ("plain default, key index row",
         lambda w: w.cell(CH10, "key-index", KEY, "Default", "0.5", "0.6"),
         (1, [("10_scenarios.md", KEY, "Default")]),
         (1, [("10_scenarios.md", KEY, "Default")])),
        ("plain default, owner",
         lambda w: w.owner(TRK, '  key = "%s"' % KEY, "  default = 0.5", "  default = 0.6"),
         (1, [(SCHEMA_REL, KEY), ("07_tracker_track_management.md", KEY, "Default"),
              ("10_scenarios.md", KEY, "Default")]),
         (1, [(SCHEMA_REL, KEY, TRK), ("07_tracker_track_management.md", KEY, TRK), ("10_scenarios.md", KEY, TRK)])),
        ("plain default, derived schema",
         lambda w: w.owner(SCHEMA_REL, 'path = "%s"' % KEY, "default = 0.5", "default = 0.6"),
         (1, [(SCHEMA_REL, KEY)]),
         (1, [(SCHEMA_REL, KEY, "default")])),
        # default_if
        ("default_if value, chapter row",
         lambda w: w.cell(CH05, "params", TURN, "Default", TURN_CELL, TURN_CELL.replace("20.0", "21.0")),
         (1, [("05_target_models.md", TURN, "Default")]),
         (1, [("05_target_models.md", TURN, "Default")])),
        ("default_if condition, key index row",
         lambda w: w.cell(CH10, "key-index", TURN, "Default", TURN_CELL, TURN_CELL.replace("RANDOM", "ARC")),
         (1, [("10_scenarios.md", TURN, "Default")]),
         (1, [("10_scenarios.md", TURN, "Default")])),
        ("default_if value, owner",
         lambda w: w.owner(TGT, '  key = "%s"' % TURN, "value = 20.0 }", "value = 21.0 }"),
         (1, [(SCHEMA_REL, TURN), ("05_target_models.md", TURN, "Default"), ("10_scenarios.md", TURN, "Default")]),
         (1, [("05_target_models.md", TURN, TGT), ("10_scenarios.md", TURN, TGT)])),
        ("default_if value of a structure key, owner",
         lambda w: w.owner(STRUCT, 'path = "target.cue_pd"', "value = 0.9 }", "value = 0.8 }"),
         (1, [("10_scenarios.md", "target.cue_pd", "Default")]),
         (1, [("10_scenarios.md", "target.cue_pd", "Default", STRUCT), ("check 10", "target.cue_pd", "default_if")],
          [], True)),
        # required_if
        ("required_if, chapter row",
         lambda w: w.cell(CH10, "params", "target.arc.slant_range_m", "Default", ARC_CELL, "None; required"),
         (1, [("10_scenarios.md", "target.arc.slant_range_m", "Default")]),
         (1, [("10_scenarios.md", "target.arc.slant_range_m", "Default")])),
        ("required_if, owner",
         lambda w: w.owner(STRUCT, 'path = "target.arc.slant_range_m"', 'required_if = "key kind = AIRCRAFT-ARC"',
                         'required_if = "key kind = AIRCRAFT-SEGMENTS"'),
         (1, [("10_scenarios.md", "target.arc.slant_range_m", "Default")]),
         (1, [("10_scenarios.md", "target.arc.slant_range_m", STRUCT)])),
        # class_values
        ("class_values fragment, chapter row",
         lambda w: w.cell(CH07, "params", A_LAT, "Default", "68.64655", "68.0"),
         (1, [("07_tracker_track_management.md", A_LAT, "Default")]),
         (1, [("07_tracker_track_management.md", A_LAT, "Default")])),
        ("class_values fragment, key index row",
         lambda w: w.cell(CH10, "key-index", A_LAT_GENERIC, "Default",
                        "aircraft: 68.64655; other classes: None; required",
                        "aircraft: 68.0; other classes: None; required"),
         (1, [("10_scenarios.md", A_LAT_GENERIC, "Default")]),
         (1, [("10_scenarios.md", A_LAT_GENERIC, "Default")])),
        ("class_values range fragment, key index row",
         lambda w: w.cell(CH10, "key-index", A_LAT_GENERIC, "Allowed range",
                        "aircraft: (0, 200]; other classes: (0, 1000]",
                        "aircraft: (0, 300]; other classes: (0, 1000]"),
         (1, [("10_scenarios.md", A_LAT_GENERIC, "Allowed range")]),
         (1, [("10_scenarios.md", A_LAT_GENERIC, "Allowed range")])),
        ("class_values fragment, owner",
         lambda w: w.owner(TRK, '  key = "%s"' % A_LAT_GENERIC, '{ class = "aircraft", default = 68.64655,',
                         '{ class = "aircraft", default = 68.0,'),
         (1, [("07_tracker_track_management.md", A_LAT, "Default"), ("10_scenarios.md", A_LAT_GENERIC, "Default"),
              (SCHEMA_REL, "track_class.*.a_lat_max_mps2")]),
         (1, [("07_tracker_track_management.md", A_LAT, TRK), ("10_scenarios.md", A_LAT_GENERIC, TRK)])),
        ("class row without a class element, chapter row",
         lambda w: w.cell(CH07, "params", CT_BASIS, "Default", "TOTAL", "None; required"),
         (1, [("07_tracker_track_management.md", CT_BASIS, "Default")]),
         (1, [("07_tracker_track_management.md", CT_BASIS, "Default")])),
        ("class row without a class element, owner",
         lambda w: w.owner(TRK, '  key = "track_class.<class>.ct_sigma_basis"', '  default = "TOTAL"',
                         '  default = "LON"'),
         (1, [("07_tracker_track_management.md", CT_BASIS, "Default")]),
         (1, [("07_tracker_track_management.md", CT_BASIS, TRK)])),
        # structure-key default
        ("structure-key default, chapter row",
         lambda w: w.cell(CH10, "params", "campaign.run_index_base", "Default", "0", "1"),
         (1, [("10_scenarios.md", "campaign.run_index_base", "Default")]),
         (1, [("10_scenarios.md", "campaign.run_index_base", "Default")])),
        ("structure-key default, owner",
         lambda w: w.owner(STRUCT, 'path = "campaign.run_index_base"', "default = 0", "default = 1"),
         (1, [(SCHEMA_REL, "campaign.run_index_base"), ("10_scenarios.md", "campaign.run_index_base", "Default")]),
         (1, [(SCHEMA_REL, "campaign.run_index_base"), ("10_scenarios.md", "campaign.run_index_base", STRUCT)])),
        # list default (a row of a block-quoted table)
        ("list default, row of a quoted table",
         lambda w: w.cell(CH09, "params", "alg.qram.wcet_source", "Default", "[MEASURED, MEASURED]",
                        "[MEASURED, DESIGN]"),
         (1, [("09_scheduling_algorithms.md", "alg.qram.wcet_source", "Default")]),
         (1, [("09_scheduling_algorithms.md", "alg.qram.wcet_source", "Default")])),
        ("list default, owner",
         lambda w: w.owner(ALG, '  key = "alg.qram.wcet_source"', 'default = ["MEASURED", "MEASURED"]',
                         'default = ["MEASURED", "DESIGN"]'),
         (1, [("09_scheduling_algorithms.md", "alg.qram.wcet_source", "Default")]),
         (1, [("09_scheduling_algorithms.md", "alg.qram.wcet_source", ALG)])),
        # string default
        ("string default, chapter row",
         lambda w: w.cell(CH10, "params", "meta.title", "Default", '""', '"x"'),
         (1, [("10_scenarios.md", "meta.title", "Default")]),
         (1, [("10_scenarios.md", "meta.title", "Default")])),
        ("string default, owner",
         lambda w: w.owner(STRUCT, 'path = "meta.title"', 'default = ""', 'default = "x"'),
         (1, [("10_scenarios.md", "meta.title", "Default")]),
         (1, [("10_scenarios.md", "meta.title", STRUCT)])),
        # one key of a shared row
        ("shared row, document",
         lambda w: w.cell(CH09, "params", "alg.vkb.wcet_source", "Default", "[MEASURED]", "[DESIGN]"),
         (1, [("09_scheduling_algorithms.md", "alg.vkb.wcet_source", "Default")]),
         (1, [("09_scheduling_algorithms.md", "alg.vkb.wcet_source Default"),
              ("09_scheduling_algorithms.md", "alg.wb.wcet_source Default"),
              ("09_scheduling_algorithms.md", "alg.mwmr.wcet_source Default")])),
        ("shared row, one key on the owner side",
         lambda w: w.owner(ALG, '  key = "alg.vkb.wcet_source"', 'default = ["MEASURED"]', 'default = ["DESIGN"]'),
         (2, [("09_scheduling_algorithms.md", "alg.vkb.wcet_source", "share a row")]),
         (1, [("09_scheduling_algorithms.md", "alg.vkb.wcet_source Default", ALG)],
          [("09_scheduling_algorithms.md", "alg.wb.wcet_source Default")])),
        # appendix D copy row
        ("appendix D copy row, document",
         lambda w: w.cell(APP_D, "params", "track_mgmt.exist.lambda_per_s", "Default", "0.0005", "0.0006"),
         (1, [("D_design_decisions.md", "track_mgmt.exist.lambda_per_s", "Default")]),
         (1, [("D_design_decisions.md", "track_mgmt.exist.lambda_per_s", "Default")])),
        ("appendix D copy row, owner",
         lambda w: w.owner(TRK, '  key = "track_mgmt.exist.lambda_per_s"', "  default = 0.0005",
                           "  default = 0.0006"),
         (1, [("D_design_decisions.md", "track_mgmt.exist.lambda_per_s", "Default")]),
         (1, [("D_design_decisions.md", "track_mgmt.exist.lambda_per_s", TRK)])),
        # row of a block-quoted table
        ("row of a quoted table, document",
         lambda w: w.cell(CH09, "params", "alg.qram.k1", "Default", "0.6", "0.7"),
         (1, [("09_scheduling_algorithms.md", "alg.qram.k1", "Default")]),
         (1, [("09_scheduling_algorithms.md", "alg.qram.k1", "Default")])),
        ("row of a quoted table, owner",
         lambda w: w.owner(ALG, '  key = "alg.qram.k1"', "  default = 0.6", "  default = 0.7"),
         (1, [("09_scheduling_algorithms.md", "alg.qram.k1", "Default")]),
         (1, [("09_scheduling_algorithms.md", "alg.qram.k1", ALG), ("check 11", "alg.qram.k1")])),
        # registry_index.md: default variant, item row, count cell
        ("default variant, document",
         lambda w: w.cell(INDEX, "items", ITEM, "Default variant", "`GNN`", "`IPDA-PDA`"),
         (1, [("registry_index.md", ITEM, "Default variant")]),
         (1, [("registry_index.md", ITEM, "Default variant")])),
        ("default variant, owner",
         lambda w: w.owner(TRK, 'id = "%s"' % ITEM, 'default_variant = "GNN"', 'default_variant = "IPDA-PDA"'),
         (1, [("registry_index.md", ITEM, "Default variant"), (SCHEMA_REL, "models." + ITEM)]),
         (1, [("registry_index.md", ITEM, "Default variant"), ("check 9", ITEM)])),
        ("item row deleted",
         lambda w: w.del_row(INDEX, "items", ITEM),
         (1, [("registry_index.md", ITEM)]),
         (1, [("registry_index.md", ITEM, "no item row")])),
        ("key index row deleted",
         lambda w: w.del_row(CH10, "key-index", KEY),
         (1, [("10_scenarios.md", KEY)]),
         (1, [("10_scenarios.md", KEY, "no row in the key index")])),
        ("count cell, document",
         lambda w: w.cell(INDEX, "counts", "TRK", "ACTIVE", "11", "12", arg="status"),
         (1, [("registry_index.md", "counts status TRK")]),
         (1, [("registry_index.md", "counts status TRK")])),
        ("count cell, owner status",
         lambda w: w.owner(TRK, 'id = "%s"' % ITEM, 'status = "ACTIVE"', 'status = "DEFERRED"'),
         (1, [("registry_index.md", "counts status TRK"), ("registry_index.md", ITEM, "Status")]),
         (1, [("registry_index.md", "counts status TRK"), ("registry_index.md", ITEM, "Status")])),
        # other generated cells of the item tables and the used_if table
        ("item role", lambda w: w.cell(INDEX, "items", ITEM, "Role", "CONTROL", "WORLD"),
         (1, [("registry_index.md", ITEM, "Role")]), (1, [("registry_index.md", ITEM, "Role")])),
        ("item result impact", lambda w: w.cell(INDEX, "items", ITEM, "Result impact", "RESULT", "ORACLE"),
         (1, [("registry_index.md", ITEM, "Result impact")]), (1, [("registry_index.md", ITEM, "Result impact")])),
        ("item status", lambda w: w.cell(INDEX, "items", ITEM, "Status", "ACTIVE", "DEFERRED"),
         (1, [("registry_index.md", ITEM, "Status")]), (1, [("registry_index.md", ITEM, "Status")])),
        ("class mark of a variant",
         lambda w: w.cell(INDEX, "items", ITEM, "Other variants / enums", "`IPDA-PDA` (experimental)", "`IPDA-PDA`"),
         (1, [("registry_index.md", ITEM, "Other variants / enums")]),
         (1, [("registry_index.md", ITEM, "IPDA-PDA")])),
        ("not-implemented mark, document",
         lambda w: w.cell(INDEX, "items", "MDL-EVL-LOST-v1", "Other variants / enums",
                        "`ANGULAR` (experimental, not implemented)", "`ANGULAR` (experimental)"),
         (1, [("registry_index.md", "MDL-EVL-LOST-v1", "Other variants / enums")]),
         (1, [("registry_index.md", "MDL-EVL-LOST-v1", "ANGULAR", "not implemented")])),
        ("not-implemented mark, owner",
         lambda w: w.owner(EVL, '  name = "ANGULAR"', "implemented = false", "implemented = true"),
         (1, [("registry_index.md", "MDL-EVL-LOST-v1", "Other variants / enums")]),
         (1, [("registry_index.md", "MDL-EVL-LOST-v1", "ANGULAR", EVL)])),
        ("layers of an ALG item",
         lambda w: w.cell(INDEX, "items", "ALG-QRAM-v1", "Layer", "L1+L2+L3", "L1+L2"),
         (1, [("registry_index.md", "ALG-QRAM-v1", "Layer")]), (1, [("registry_index.md", "ALG-QRAM-v1", "Layer")])),
        ("used_if cell",
         lambda w: w.cell(INDEX, "used-if", "MDL-TGT-AIRSEG-v1", "`used_if`", "`class AIRCRAFT`", "`always`"),
         (1, [("registry_index.md", "MDL-TGT-AIRSEG-v1", "used_if")]),
         (1, [("registry_index.md", "MDL-TGT-AIRSEG-v1", "used_if")])),
        # the other generated cells of a parameter row and of an index row
        ("unit cell with a non-ASCII character",
         lambda w: w.cell(CH07, "params", A_LAT, "Unit", SQUARED, CUBED),
         (1, [("07_tracker_track_management.md", A_LAT, "Unit", CUBED)]),
         (1, [("07_tracker_track_management.md", A_LAT, "Unit", CUBED)])),
        ("type cell", lambda w: w.cell(CH07, "params", KEY, "Type", "float64", "int64"),
         (1, [("07_tracker_track_management.md", KEY, "Type")]),
         (1, [("07_tracker_track_management.md", KEY, "Type")])),
        ("range cell, interval", lambda w: w.cell(CH07, "params", KEY, "Allowed range", "(0, 1]", "(0, 2]"),
         (1, [("07_tracker_track_management.md", KEY, "Allowed range")]),
         (1, [("07_tracker_track_management.md", KEY, "Allowed range")])),
        ("range, owner", lambda w: w.owner(TRK, '  key = "%s"' % KEY, '  range = "(0, 1]"', '  range = "(0, 2]"'),
         (1, [("07_tracker_track_management.md", KEY, "Allowed range")]),
         (1, [("07_tracker_track_management.md", KEY, "Allowed range", TRK)])),
        ("range cell, length",
         lambda w: w.cell(CH10, "key-index", "alg.qram.wcet_source", "Allowed range", "Length 2", "Length 3"),
         (1, [("10_scenarios.md", "alg.qram.wcet_source", "Allowed range")]),
         (1, [("10_scenarios.md", "alg.qram.wcet_source", "Allowed range")])),
        ("range cell, fixed value",
         lambda w: w.cell(CH10, "key-index", "site.face_tilt_deg", "Allowed range", "15.0 (fixed)", "16.0 (fixed)"),
         (1, [("10_scenarios.md", "site.face_tilt_deg", "Allowed range")]),
         (1, [("10_scenarios.md", "site.face_tilt_deg", "Allowed range")])),
        ("range cell, pattern with an escaped pipe",
         lambda w: w.cell(CH10, "params", "meta.format_version", "Allowed range", PATTERN_CELL,
                        PATTERN_CELL.replace("[1-9]", "[2-9]", 1)),
         (1, [("10_scenarios.md", "meta.format_version", "Allowed range")]),
         (1, [("10_scenarios.md", "meta.format_version", "Allowed range")])),
        ("tag cell", lambda w: w.cell(CH07, "params", KEY, "Tag", "[A]", "[P]"),
         (1, [("07_tracker_track_management.md", KEY, "Tag")]),
         (1, [("07_tracker_track_management.md", KEY, "Tag")])),
        ("layer cell", lambda w: w.cell(CH07, "params", KEY, "Layer", "REFERENCE", "EXPERIMENT"),
         (1, [("07_tracker_track_management.md", KEY, "Layer")]),
         (1, [("07_tracker_track_management.md", KEY, "Layer")])),
        ("index Item cell", lambda w: w.cell(CH10, "key-index", KEY, "Item", ITEM, "MDL-TRK-GATE-v1"),
         (1, [("10_scenarios.md", KEY, "Item")]), (1, [("10_scenarios.md", KEY, "Item")])),
        ("index Definition cell", lambda w: w.cell(CH10, "key-index", KEY, "Definition", "CH07", "CH08"),
         (1, [("10_scenarios.md", KEY, "Definition")]), (1, [("10_scenarios.md", KEY, "Definition")])),
        # schema elements (C10)
        ("models element of the derived schema loses a variant",
         lambda w: w.owner(SCHEMA_REL, 'path = "models.%s"' % ITEM, 'type = "enum{GNN, IPDA-PDA}"',
                         'type = "enum{GNN}"'),
         (1, [(SCHEMA_REL, "models." + ITEM)]), (1, [(SCHEMA_REL, "models." + ITEM, "type")])),
        ("structure element of the derived schema, field files",
         lambda w: w.owner(SCHEMA_REL, 'path = "campaign.run_index_base"', 'files = ["CAMPAIGN"]',
                         'files = ["SCENARIO"]'),
         (1, [(SCHEMA_REL, "campaign.run_index_base")]), (1, [(SCHEMA_REL, "campaign.run_index_base", "files")])),
        # IDs and keys
        ("entry ID misspelled in its defining heading",
         lambda w: w.sub(CH07, "### %s " % ITEM, "### MDL-TRK-ASSOX-v1 "),
         (0, []),
         (1, [("07_tracker_track_management.md", "MDL-TRK-ASSOX-v1"), (ITEM, "heading")])),
        ("chapter row deleted, the key has no row in its chapter",
         lambda w: w.del_row(CH07, "params", KEY),
         (0, []),
         (1, [("07_tracker_track_management.md", KEY, "no row")])),
        ("unknown key in a managed table, non-ASCII neighbour cell",
         lambda w: w.raw_cell(CH07, "params", A_LAT, "Key", lambda c: " `%s_x` " % A_LAT),
         (2, [("07_tracker_track_management.md", A_LAT + "_x", "unknown key")]),
         (2, [("07_tracker_track_management.md", A_LAT + "_x", "unknown key")])),
        # manifest blocks
        ("run manifest block of CH12",
         lambda w: w.after_heading(CH12, "### 12.7.6 ", "draft/2020-12/schema", "draft/2020-13/schema"),
         (0, []), (1, [("12_logs_manifest.md", "manifest.schema.json")])),
        ("campaign manifest block of CH12",
         lambda w: w.after_heading(CH12, "#### campaign_manifest.schema.json", "draft/2020-12/schema",
                                 "draft/2020-13/schema"),
         (0, []), (1, [("12_logs_manifest.md", "campaign_manifest.schema.json")])),
        ("run manifest schema file",
         lambda w: w.sub("schemas/manifest.schema.json", "draft/2020-12/schema", "draft/2020-13/schema"),
         (0, []), (1, [("12_logs_manifest.md", "schemas/manifest.schema.json")])),
        # doc_scope.toml
        ("a listed key that the documents show",
         lambda w: (w.scope_file(keys=[KEY]), w.cell(CH07, "params", KEY, "Default", "0.5", "0.6")),
         (1, [("07_tracker_track_management.md", KEY, "Default")]),
         (1, [("07_tracker_track_management.md", KEY, doc_scope),
              ("07_tracker_track_management.md", KEY, "Default")])),
        ("a listed item that the documents show",
         lambda w: w.scope_file(items=[ITEM]),
         (2, [("registry_index.md", ITEM)]),
         (1, [("registry_index.md", ITEM, doc_scope)])),
        ("a listed class that the documents show",
         lambda w: w.scope_file(classes=["aircraft"]),
         (1, [("10_scenarios.md", A_LAT_GENERIC, "Default")]),
         (1, [("class aircraft", doc_scope)])),
        ("a listed name that no owner file holds",
         lambda w: w.scope_file(keys=["no.such.key"]),
         (2, [(doc_scope, "no.such.key")]),
         (2, [(doc_scope, "no.such.key")])),
        # checks 9-12 of verify.py
        ("check 9 role line of an item section",
         lambda w: w.after_heading(CH07, "### %s " % ITEM, "Role: CONTROL.", "Role: WORLD."),
         (0, []), (1, [("check 9", "07_tracker_track_management.md", ITEM)])),
        ("check 9 default named on the Variants line",
         lambda w: w.after_heading(CH07, "### %s " % ITEM, "Variants: default `GNN`", "Variants: default `IPDA-PDA`"),
         (0, []), (1, [("check 9", "07_tracker_track_management.md", ITEM)])),
        ("check 11 ParamDecl row",
         lambda w: w.sub(CH08, "| `alg.qram.k1` | `k1` | `float64` | Empty string | `0.6` |",
                       "| `alg.qram.k1` | `k1` | `float64` | Empty string | `0.7` |"),
         (0, []), (1, [("check 11", "08_resource_management.md", "alg.qram.k1")])),
        ("check 12 per-value class named in the Meaning cell",
         lambda w: w.raw_cell(CH07, "params", CT_BASIS, "Meaning", lambda c: c.replace("experimental", "special")),
         (0, []), (1, [("check 12", "07_tracker_track_management.md", "ct_sigma_basis")])),
        # structure errors
        ("row with a missing cell",
         lambda w: w.edit_lines(CH07, "params", KEY, lambda d, t, i: d.set_cells(i, d.cells(i)[:-1])),
         (2, [("07_tracker_track_management.md", "cells")]),
         (2, [("07_tracker_track_management.md", "cells")])),
        ("generated part that is not a generated form",
         lambda w: w.cell(CH07, "params", KEY, "Default", "0.5", "about 0.5"),
         (1, [("07_tracker_track_management.md", KEY, "Default")]),
         (2, [("07_tracker_track_management.md", KEY, "Default")])),
        ("note without a line-break tag",
         lambda w: w.cell(CH07, "params", KEY, "Default", "0.5", "0.5 (provisional)"),
         (1, [("07_tracker_track_management.md", KEY, "Default")]),
         (2, [("07_tracker_track_management.md", KEY, "Default")])),
        ("marker of a parameter table removed",
         lambda w: w.edit_lines(CH07, "params", KEY, lambda d, t, i: d.lines.__delitem__(slice(t.marker, t.marker + 2))),
         (1, [("07_tracker_track_management.md", "marker")]),
         (2, [("07_tracker_track_management.md", "marker")])),
        ("marker of the key index removed",
         lambda w: w.sub(CH10, "<!-- registry:key-index -->\n\n", ""),
         (2, [("10_scenarios.md",)]),
         (2, [("10_scenarios.md",)])),
        ("two blank lines below a marker",
         lambda w: w.sub(INDEX, "<!-- registry:used-if -->\n", "<!-- registry:used-if -->\n\n"),
         (2, [("registry_index.md", "blank line")]),
         (2, [("registry_index.md", "blank line")])),
        ("unknown marker kind",
         lambda w: w.sub(INDEX, "<!-- registry:used-if -->", "<!-- registry:usedif -->"),
         (2, [("registry_index.md", "usedif")]),
         (2, [("registry_index.md", "usedif")])),
        ("header row of a managed table changed",
         lambda w: w.sub(INDEX, "| Item | `used_if` | Basis |", "| Items | `used_if` | Basis |"),
         (1, [("registry_index.md", "header")]),
         (2, [("registry_index.md", "header")])),
        ("separator row of a managed table changed",
         lambda w: w.edit_lines(CH07, "params", KEY, lambda d, t, i: d.lines.__setitem__(
             t.marker + 3, d.lines[t.marker + 3].replace("|---|---|", "| --- |---|", 1))),
         (1, [("07_tracker_track_management.md", "separator")]),
         (2, [("07_tracker_track_management.md", "separator")])),
        ("blank line inside the key index",
         lambda w: w.edit_lines(CH10, "key-index", KEY, lambda d, t, i: d.lines.insert(i, "")),
         (2, [("10_scenarios.md",)]),
         (2, [("10_scenarios.md",)])),
        ("row of an owner key in a new table without a marker",
         lambda w: w.append(CH07, "\n| Name | Value |\n|---|---|\n| `%s` | 0.9 |\n" % KEY),
         (2, [("07_tracker_track_management.md", KEY)]),
         (2, [("07_tracker_track_management.md", "without a marker")])),
        ("owner field combination that has no document form",
         lambda w: w.owner(TRK, '  key = "%s"' % KEY, "  default = 0.5\n", "  default = 0.5\n  optional = true\n"),
         (2, [(KEY, "unsupported")]),
         (2, [(KEY, "unsupported")])),
        ("owner file that is not valid TOML",
         lambda w: w.append(TRK, "\nx = = 1\n"),
         (2, [("trk.toml",)]),
         (2, [("trk.toml",)])),
    ]

    def foreign_item_row(w):
        case = "item row with prose and an ID that is no registry entry"
        w.raw_cell(INDEX, "items", ITEM, "ID", lambda c: " MDL-TRK-ASSOX-v1 ")
        w.expect(case, "gen.py", ["--check"], 2, names=[("registry_index.md", "MDL-TRK-ASSOX-v1")])
        w.expect(case, "verify.py", [], 1, names=[("registry_index.md", "MDL-TRK-ASSOX-v1"),
                                                  ("registry_index.md", ITEM, "no item row")])
        edited = w.hashes()
        w.expect(case, "gen.py", [], 2, names=[("registry_index.md", "MDL-TRK-ASSOX-v1")])
        w.check(case, w.hashes() == edited, "gen.py without --prune changes no byte")
        code, out, _ = w.tool("gen.py", "--prune")
        w.check(case, code == 0 and out.split() == ["wrote", INDEX], "gen.py --prune wrote only %s" % INDEX)
        d = w.doc(INDEX)
        rows = [i for t in d.tables if t.kind == "items" for i in t.rows]
        ids = [d.cells(i)[0].strip() for i in rows]
        w.check(case, "MDL-TRK-ASSOX-v1" not in ids and ids.count(ITEM) == 1,
                "the row of the unknown ID is deleted and a row of %s is appended" % ITEM)
        w.expect(case + ", after --prune", "gen.py", ["--check"], 0)
        w.expect(case + ", after --prune", "verify.py", [], 0)
        w.restore()

    def no_documents(w):
        case = "a tree without docs"
        os.rename(w.path("docs"), w.path("docs_moved"))
        try:
            w.expect(case, "gen.py", ["--check"], 2, names=[("docs",)])
            w.expect(case, "gen.py", ["--check", "--only", "schema"], 0)
            w.expect(case, "verify.py", [], 2, names=[("docs",)])
            w.expect(case, "verify.py", ["--only", "owners"], 0)
        finally:
            os.rename(w.path("docs_moved"), w.path("docs"))

    return case_jobs(cases) + [foreign_item_row, no_documents]


# ------------------------------------------------- negative cases by rule area: cells, rows, conditions, owners

N00, N04, N05, N06, N07, N08, N09, N10, N12, N_D, N_IDX = (
    "00_document_guide.md", "04_coordinates_earth.md", "05_target_models.md", "06_radar_sensor_model.md",
    "07_tracker_track_management.md", "08_resource_management.md", "09_scheduling_algorithms.md",
    "10_scenarios.md", "12_logs_manifest.md", "D_design_decisions.md", "registry_index.md")
K1_ROW = "> | `alg.qram.k1` |"                       # row of the second TV-RRM-031 table of CH08
COND_PD = "| `target.cue_pd` | `default_if`"         # row of the condition table of CH10 10.1.6a
COND_PRESET = "| `target.preset` | `required_if`"
SECTION = "### %s " % ITEM
RCSCORR = "MDL-TGT-RCSCORR-v1"
RCS_MEAN = "target.rcs_mean_m2"
CT_GENERIC = "track_class.<class>.ct_sigma_basis"
RUN_HEADING = "### 12.7.6 "
ZZ_ENTRY = ('[[entry]]\nid = "MDL-TGT-ZZ-v1"\nversion = 1\ntitle = "Entry of the registry self-test"\narea = "TGT"\n'
            'role = "WORLD"\nresult_impact = "RESULT"\nstatus = "ACTIVE"\nbasis = "DESIGN"\n'
            'default_variant = "KEY"\nused_if = "always"\nchapter = "CH05"\n')
ZZ_VARIANT = '\n  [[entry.variant]]\n  name = "KEY"\n  tag = "A"\n  implemented = true\n  class = "STANDARD"\n'
CAMPAIGN_HEADING = "#### campaign_manifest.schema.json"


def json_block(w, rel, heading, func):
    """func(lines, o, c) edits the lines of a file; o and c are the indices of the opening and the closing fence
    of the first json block below the one heading line that starts with `heading`."""
    lines = w.read(rel).decode("utf-8").split("\n")
    starts = [i for i, ln in enumerate(lines) if ln.startswith(heading)]
    if len(starts) != 1:
        raise SetupError("%s holds %d lines starting with %r, one is needed" % (rel, len(starts), heading))
    o = starts[0] + 1
    while o < len(lines) and lines[o] != "```json" and not lines[o].startswith("#"):
        o += 1
    if o >= len(lines) or lines[o] != "```json" or lines[o + 1] != "{":
        raise SetupError("%s: no json block that starts with '{' below the heading %r" % (rel, heading))
    c = o + 1
    while c < len(lines) and lines[c] != "```":
        c += 1
    if c >= len(lines):
        raise SetupError("%s: the json block below the heading %r is not closed" % (rel, heading))
    func(lines, o, c)
    w.write(rel, "\n".join(lines).encode("utf-8"))


def crlf_block(lines, o, c):
    for i in range(o + 1, c):
        lines[i] += "\r"


def crlf_file(w, rel):
    data = w.read(rel)
    if b"\r" in data:
        raise SetupError("%s already holds a carriage return" % rel)
    w.write(rel, data.replace(b"\n", b"\r\n"))


def drop_table(w, rel, header_start):
    """Delete the table (header, separator, rows) whose header is the one line starting with `header_start`."""
    lines = w.read(rel).decode("utf-8").split("\n")
    starts = [i for i, ln in enumerate(lines) if ln.startswith(header_start)]
    if len(starts) != 1:
        raise SetupError("%s holds %d lines starting with %r, one is needed" % (rel, len(starts), header_start))
    end = starts[0]
    mark = header_start[:header_start.index("|") + 1]
    while end < len(lines) and lines[end].startswith(mark):
        end += 1
    del lines[starts[0]:end]
    w.write(rel, "\n".join(lines).encode("utf-8"))


def no_opening_pipe(ln):
    q = QUOTE.match(ln).end()
    if not ln[q:].startswith("| "):
        raise SetupError("the line %r does not start with a pipe" % ln[:40])
    return ln[:q] + ln[q + 2:]


def no_closing_pipe(ln):
    if not ln.endswith(" |"):
        raise SetupError("the line %r does not end with a pipe" % ln[:40])
    return ln[:-2]


def dwell_row(ln):
    if ln.count("| 1000 |") != 1:
        raise SetupError("the row of radar.dwell_time_us does not hold the default 1000 once")
    return no_opening_pipe(ln.replace("| 1000 |", "| 1001 |"))


def cell_forms():
    key_at = '  key = "%s"' % KEY
    item_at = 'id = "%s"' % ITEM
    cases = [
        # the cells of the TV-RRM-031 tables are compared as the exact strings of CH08 8.6.4
        ("ParamDecl cell: float default written as a JSON string",
         lambda w: w.in_line(CH08, K1_ROW, "| `0.6` |", '| `"0.6"` |'),
         (0, []), (1, [(N08, "check 11", "alg.qram.k1", "default_value")])),
        ("ParamDecl cell: int64 default written without quotes",
         lambda w: w.in_line(CH08, "> | `alg.qram.reconfig_period_us` |", '| `"700000"` |', "| `700000` |"),
         (0, []), (1, [(N08, "check 11", "alg.qram.reconfig_period_us", "default_value")])),
        ("ParamDecl cell: range written without the space",
         lambda w: w.in_line(CH08, "| `alg.edf.<class>.period_us` |", "`[100000, 10000000]`", "`[100000,10000000]`"),
         (0, []), (1, [(N08, "check 11", "alg.edf.<class>.period_us", "range")])),
        ("ParamDecl cell: absent default written as null",
         lambda w: w.in_line(CH08, "| `alg.edf.<class>.k` |", "| Empty string | Empty string |",
                           "| Empty string | `null` |"),
         (0, []), (1, [(N08, "check 11", "alg.edf.<class>.k", "default_value")])),
        ("ParamDecl cell: absent default written as an empty JSON string",
         lambda w: w.in_line(CH08, "| `alg.edf.<class>.k` |", "| Empty string | Empty string |",
                           '| Empty string | `""` |'),
         (0, []), (1, [(N08, "check 11", "alg.edf.<class>.k", "default_value")])),
        ("ParamDecl cell: array default with a space after the comma",
         lambda w: w.in_line(CH08, "> | `alg.qram.wcet_source` |", '`["MEASURED","MEASURED"]`',
                           '`["MEASURED", "MEASURED"]`'),
         (0, []), (1, [(N08, "check 11", "alg.qram.wcet_source", "default_value")])),
        ("ParamDecl cell: int64 array element written without quotes",
         lambda w: w.in_line(CH08, "> | `alg.qram.periods_us` |", '`["100000",', "`[100000,"),
         (0, []), (1, [(N08, "check 11", "alg.qram.periods_us", "default_value")])),
        ("ParamDecl cell: unit cell",
         lambda w: w.in_line(CH08, "> | `alg.qram.reconfig_period_us` |", "| `us` |", "| `ms` |"),
         (0, []), (1, [(N08, "check 11", "alg.qram.reconfig_period_us", "unit")])),
        ("ParamDecl cell: empty unit not spelled 'Empty string'",
         lambda w: w.in_line(CH08, K1_ROW, "| Empty string | `0.6` |", "| \u2014 | `0.6` |"),
         (0, []), (1, [(N08, "check 11", "alg.qram.k1", "unit")])),
        ("ParamDecl cell: type cell",
         lambda w: w.in_line(CH08, K1_ROW, "| `float64` |", "| `int64` |"),
         (0, []), (1, [(N08, "check 11", "alg.qram.k1", "type")])),
        ("ParamDecl cell: scope cell",
         lambda w: w.in_line(CH08, K1_ROW, "| `PLUGIN` |", "| `CLASS` |"),
         (0, []), (1, [(N08, "check 11", "alg.qram.k1", "scope")])),
        ("ParamDecl cell: key cell",
         lambda w: w.in_line(CH08, K1_ROW, "| `k1` |", "| `k_1` |"),
         (0, []), (1, [(N08, "check 11", "alg.qram.k1", "key")])),
        ("ParamDecl cell: int64 default, owner",
         lambda w: w.owner(ALG, '  key = "alg.qram.reconfig_period_us"', "  default = 700000", "  default = 700001"),
         (1, [(SCHEMA_REL, "alg.qram.reconfig_period_us")]),
         (1, [(N08, "check 11", "alg.qram.reconfig_period_us", "default_value", ALG)])),
        ("ParamDecl cell: range, owner",
         lambda w: w.owner(ALG, '  key = "alg.edf.<class>.period_us"', '  range = "[100000, 10000000]"',
                         '  range = "[100000, 20000000]"'),
         (1, [(N09, "alg.edf.<class>.period_us", "Allowed range")]),
         (1, [(N08, "check 11", "alg.edf.<class>.period_us", "range", ALG)])),
        # both TV-RRM-031 tables and their rows are required
        ("ParamDecl table: second ParamDecl table removed",
         lambda w: drop_table(w, CH08, "> | Registry key | `key` |"),
         (0, []), (2, [(N08, "ParamDecl")])),
        ("ParamDecl table: first ParamDecl table removed",
         lambda w: drop_table(w, CH08, "| Registry key | `key` |"),
         (0, []), (2, [(N08, "ParamDecl")])),
        ("ParamDecl table: ParamDecl row removed",
         lambda w: w.line(CH08, "> | `alg.qram.wcet_basis` |", lambda ln: None),
         (0, []), (1, [(N08, "check 11", "alg.qram.wcet_basis")])),
        ("ParamDecl table: ParamDecl row of a key that the table does not hold",
         lambda w: w.line(CH08, K1_ROW, lambda ln: [ln, ln.replace("`alg.qram.k1`", "`alg.qram.k1x`")]),
         (0, []), (1, [(N08, "check 11", "alg.qram.k1x")])),
        # a row that lost an outer pipe is never dropped from its table
        ("table row: row without its opening pipe and a changed default, CH00",
         lambda w: w.line(CH00, "| `radar.dwell_time_us` |", dwell_row),
         (2, [(N00, "radar.dwell_time_us")]), (2, [(N00, "radar.dwell_time_us")])),
        ("table row: row without its opening pipe, appendix D copy",
         lambda w: w.line(APP_D, "| `track_mgmt.exist.lambda_per_s` |", no_opening_pipe),
         (2, [(N_D, "track_mgmt.exist.lambda_per_s")]), (2, [(N_D, "track_mgmt.exist.lambda_per_s")])),
        ("table row: row without its opening pipe, quoted table",
         lambda w: w.line(CH09, K1_ROW, no_opening_pipe),
         (2, [(N09, "alg.qram.k1")]), (2, [(N09, "alg.qram.k1")])),
        ("table row: row without its closing pipe",
         lambda w: w.line(CH07, "| `%s` |" % KEY, no_closing_pipe),
         (2, [(N07, KEY)]), (2, [(N07, KEY)])),
        ("table row: row without its opening pipe, item table",
         lambda w: w.line(INDEX, "| %s |" % ITEM, no_opening_pipe),
         (2, [(N_IDX, ITEM)]), (2, [(N_IDX, ITEM)])),
        ("table row: row without its opening pipe, key index",
         lambda w: w.line(CH10, "| `%s` |" % KEY, no_opening_pipe),
         (2, [(N10, KEY)]), (2, [(N10, KEY)])),
        ("table row: row without its opening pipe, used_if table of the index",
         lambda w: w.line(INDEX, "| MDL-TGT-AIRSEG-v1 | `class AIRCRAFT` |", no_opening_pipe),
         (2, [(N_IDX, "MDL-TGT-AIRSEG-v1")]), (2, [(N_IDX, "MDL-TGT-AIRSEG-v1")])),
        ("table row: row of a quoted table without its quote mark",
         lambda w: w.line(CH09, K1_ROW, lambda ln: ln[2:]),
         (2, [(N09, "alg.qram.k1")]), (2, [(N09, "alg.qram.k1")])),
        ("table row: row without its opening pipe, count table",
         lambda w: w.line(INDEX, "| TRK | 11 | 0 |", no_opening_pipe),
         (2, [(N_IDX, "TRK | 11 | 0")]), (2, [(N_IDX, "TRK | 11 | 0")])),
        ("table row: row without its opening pipe, condition table of CH10 (no marker)",
         lambda w: w.line(CH10, "| `evaluation.cap.axis` | `optional = true` |", no_opening_pipe),
         (2, [(N10, "evaluation.cap.axis")]), (2, [(N10, "evaluation.cap.axis")])),
        ("table row: text line directly below a row",
         lambda w: w.line(CH07, "| `%s` |" % KEY, lambda ln: [ln, "The values above are provisional."]),
         (2, [(N07, "The values above are provisional.")]), (2, [(N07, "The values above are provisional.")])),
        # the condition table of CH10 10.1.6a (check 10) is fatal, field by field
        ("condition table: optional flag of a condition row",
         lambda w: w.in_line(CH10, COND_PD, "`optional = true`", "`optional = false`"),
         (0, []), (1, [("DIFF", N10, "check 10", "target.cue_pd", "optional")])),
        ("condition table: optional claim dropped from a condition row",
         lambda w: w.in_line(CH10, COND_PD, "`default_if`, element; `optional = true`", "`default_if`, element"),
         (0, []), (1, [("DIFF", N10, "check 10", "target.cue_pd", "optional")])),
        ("condition table: value quoted in a condition row",
         lambda w: w.in_line(CH10, COND_PD, "value = 0.9 }]`", "value = 0.8 }]`"),
         (0, []), (1, [("DIFF", N10, "check 10", "target.cue_pd", "default_if")], [("FINDING",)])),
        ("condition table: condition quoted in a default_if row",
         lambda w: w.in_line(CH10, COND_PD, "key cue_range_rule = PD-LEVEL", "key cue_range_rule = DECLARED"),
         (0, []), (1, [("DIFF", N10, "check 10", "target.cue_pd", "default_if")])),
        ("condition table: condition row deleted",
         lambda w: w.line(CH10, COND_PD, lambda ln: None),
         (0, []), (1, [("DIFF", N10, "check 10", "target.cue_pd")])),
        ("condition table: condition quoted in a required_if row",
         lambda w: w.in_line(CH10, COND_PRESET, "`key kind = BLAIR-PRESET`", "`key kind = AIRCRAFT-ARC`"),
         (0, []), (1, [("DIFF", N10, "check 10", "target.preset", "required_if")])),
        ("condition table: field named in a condition row",
         lambda w: w.in_line(CH10, COND_PRESET, "| `required_if`, element |", "| `default_if`, element |"),
         (0, []), (1, [("DIFF", N10, "check 10", "target.preset")])),
        ("condition table: one key dropped from a shared condition row",
         lambda w: w.in_line(CH10, "| `target.arc.slant_range_m`, `alt_m`, `speed_mps` |", "`alt_m`, ", ""),
         (0, []), (1, [("DIFF", N10, "check 10", "target.arc.alt_m")])),
        ("condition table: value listed for one key of a 'when' row",
         lambda w: w.in_line(CH10, "| `target.arc.center_bearing_deg`, `direction`, `turns` |", "defaults: 0.0,",
                           "defaults: 1.0,"),
         (0, []), (1, [("DIFF", N10, "check 10", "target.arc.center_bearing_deg", "default_if")])),
        ("condition table: value listed for another key of a 'when' row",
         lambda w: w.in_line(CH10, "| `target.arc.center_bearing_deg`, `direction`, `turns` |", "`CW`", "`CCW`"),
         (0, []), (1, [("DIFF", N10, "check 10", "target.arc.direction", "default_if")])),
        ("condition table: used_if quoted for an item in the used_if table of CH10",
         lambda w: w.in_line(CH10, "| MDL-TGT-AIRSEG-v1 | `class AIRCRAFT` |", "`class AIRCRAFT`", "`always`"),
         (0, []), (1, [("DIFF", N10, "check 10", "MDL-TGT-AIRSEG-v1", "used_if")])),
        ("condition table: row of an item deleted from the used_if table of CH10",
         lambda w: w.line(CH10, "| MDL-TGT-BLAIR6-v1 | `kind BLAIR-PRESET` |", lambda ln: None),
         (0, []), (1, [("DIFF", N10, "check 10", "MDL-TGT-BLAIR6-v1", "used_if")])),
        ("condition table: used_if of an item, owner",
         lambda w: w.owner(TGT, 'id = "MDL-TGT-BLAIR6-v1"', 'used_if = "kind BLAIR-PRESET"', 'used_if = "always"'),
         (1, [(N_IDX, "MDL-TGT-BLAIR6-v1", "used_if")]),
         (1, [("DIFF", N10, "check 10", "MDL-TGT-BLAIR6-v1", "used_if", TGT)])),
        ("condition table: required_if of a structure key, owner",
         lambda w: w.owner(STRUCT, 'path = "target.preset"', 'required_if = "key kind = BLAIR-PRESET"',
                         'required_if = "key kind = AIRCRAFT-ARC"'),
         (1, [(N10, "target.preset", "Default")]),
         (1, [("DIFF", N10, "check 10", "target.preset", "required_if", STRUCT)])),
        ("condition table: required_if of a registry key, owner",
         lambda w: w.owner(TGT, '  key = "%s"' % RCS_MEAN, 'or key kind = AIRCRAFT-ARC"',
                         'or key kind = BLAIR-PRESET"'),
         (1, [(N05, RCS_MEAN, "Default")]),
         (1, [("DIFF", N10, "check 10", RCS_MEAN, "required_if", TGT)])),
        ("condition table: optional of a registry key, owner",
         lambda w: w.owner(EVL, '  key = "evaluation.cap.axis"', "  optional = true\n", ""),
         (1, [("evaluation.cap.axis", "Default")]),
         (1, [("DIFF", N10, "check 10", "evaluation.cap.axis", "optional", EVL)])),
        ("condition table: a condition added to a key that has no condition row, owner",
         lambda w: w.owner(STRUCT, 'path = "meta.format_version"', 'range = ""\n',
                         'range = ""\nrequired_if = "declared meta.title"\n'),
         (1, [(N10, "meta.format_version", "Default")]),
         (1, [(N10, "meta.format_version", "Default", STRUCT)], [("check 10", "meta.format_version")])),
        # the json blocks of CH12 are compared as bytes, inside the section of their heading
        ("manifest block: CRLF after the first line of the run manifest block",
         lambda w: json_block(w, CH12, RUN_HEADING, lambda ls, o, c: ls.__setitem__(o + 1, "{\r")),
         (0, []), (1, [(N12, RUN_SCHEMA)])),
        ("manifest block: CRLF after the first line of the campaign manifest block",
         lambda w: json_block(w, CH12, CAMPAIGN_HEADING, lambda ls, o, c: ls.__setitem__(o + 1, "{\r")),
         (0, []), (1, [(N12, CAMPAIGN_SCHEMA)])),
        ("manifest block: CRLF after the last line of the run manifest block",
         lambda w: json_block(w, CH12, RUN_HEADING, lambda ls, o, c: ls.__setitem__(c - 1, ls[c - 1] + "\r")),
         (0, []), (1, [(N12, RUN_SCHEMA)])),
        ("manifest block: blank line before the closing fence",
         lambda w: json_block(w, CH12, RUN_HEADING, lambda ls, o, c: ls.insert(c, "")),
         (0, []), (1, [(N12, RUN_SCHEMA)])),
        ("manifest block: run manifest schema file with CRLF, block with LF",
         lambda w: crlf_file(w, RUN_SCHEMA),
         (0, []), (1, [(N12, RUN_SCHEMA)])),
        ("manifest block: run manifest schema file without its last line end",
         lambda w: w.write(RUN_SCHEMA, w.read(RUN_SCHEMA)[:-1]),
         (0, []), (1, [(N12, RUN_SCHEMA)])),
        ("manifest block: no json block in the section of the heading",
         lambda w: json_block(w, CH12, RUN_HEADING, lambda ls, o, c: ls.__setitem__(o, "```text")),
         (0, []), (2, [(N12, RUN_SCHEMA)])),
        ("manifest block: campaign manifest schema file",
         lambda w: w.sub(CAMPAIGN_SCHEMA, "draft/2020-12/schema", "draft/2020-13/schema"),
         (0, []), (1, [(N12, CAMPAIGN_SCHEMA)])),
        # the class word stands in the clause of its value, in every defining row of the chapter
        ("per-value class: the two values of a Meaning cell with their classes reversed",
         lambda w: w.raw_cell(CH07, "params", CT_BASIS, "Meaning", lambda c: " Acceleration basis for CT "
                            "position/velocity noise; `TOTAL` is experimental. `LON` is standard. "),
         (0, []), (1, [("check 12", N07, "ct_sigma_basis", "LON")])),
        ("per-value class: class word missing in the second row of the chapter",
         lambda w: w.raw_cell(CH10, "params", "scenario.minsep.mode", "Meaning",
                            lambda c: c.replace("experimental", "special"), nth=(1, 2)),
         (0, []), (1, [("check 12", N10, "scenario.minsep.mode", "OFF")])),
        ("per-value class: class word missing in the first row of the chapter",
         lambda w: w.raw_cell(CH10, "params", "scenario.minsep.mode", "Meaning",
                            lambda c: c.replace("experimental", "special"), nth=(0, 2)),
         (0, []), (1, [("check 12", N10, "scenario.minsep.mode", "OFF")])),
        ("per-value class: value named without backticks",
         lambda w: w.raw_cell(CH07, "params", CT_BASIS, "Meaning", lambda c: c.replace("`LON`", "LON")),
         (0, []), (1, [("check 12", N07, "ct_sigma_basis", "LON")])),
        ("per-value class: validation value called experimental",
         lambda w: w.raw_cell(CH06, "params", "radar.pattern.norm", "Meaning",
                            lambda c: c.replace("validation-only", "experimental")),
         (0, []), (1, [("check 12", N06, "radar.pattern.norm", "UNIT-BORESIGHT")])),
        ("per-value class: per-value class of another value, owner",
         lambda w: w.owner(TRK, '  key = "%s"' % CT_GENERIC, 'class = { LON = "EXPERIMENTAL" }',
                         'class = { TOTAL = "EXPERIMENTAL" }'),
         (1, [(SCHEMA_REL, "ct_sigma_basis")]), (1, [("check 12", N07, "ct_sigma_basis", "TOTAL", TRK)])),
        ("per-value class: per-value class changed to validation, owner",
         lambda w: w.owner(TRK, '  key = "%s"' % CT_GENERIC, 'class = { LON = "EXPERIMENTAL" }',
                         'class = { LON = "VALIDATION" }'),
         (1, [(SCHEMA_REL, "ct_sigma_basis")]), (1, [("check 12", N07, "ct_sigma_basis", "LON", TRK)])),
        # a recognised Role or Variants declaration is compared in every field
        ("item section: status of an item section in lower case",
         lambda w: w.after_heading(CH07, SECTION, "Status: ACTIVE.", "Status: deferred."),
         (0, []), (1, [("check 9", N07, ITEM, "Status")])),
        ("item section: default variant named without backticks",
         lambda w: w.after_heading(CH07, SECTION, "Variants: default `GNN`", "Variants: default IPDA-PDA"),
         (0, []), (1, [("check 9", N07, ITEM, "default variant")])),
        ("item section: result impact missing on the Role line",
         lambda w: w.after_heading(CH07, SECTION, "Role: CONTROL. Result impact: RESULT. Status: ACTIVE.",
                                 "Role: CONTROL. Status: ACTIVE."),
         (0, []), (1, [("check 9", N07, ITEM, "Result impact")])),
        ("item section: role of an item section in lower case",
         lambda w: w.after_heading(CH07, SECTION, "Role: CONTROL.", "Role: control."),
         (0, []), (1, [("check 9", N07, ITEM, "Role")])),
        ("item section: status stated twice",
         lambda w: w.after_heading(CH07, SECTION, "Status: ACTIVE.", "Status: ACTIVE. Status: DEFERRED."),
         (0, []), (1, [("check 9", N07, ITEM, "Status")])),
        ("item section: variant table below a bare Variants line marks no default",
         lambda w: w.in_line(CH04, "| `WGS84` |", "| Default (only variant) |", "| Only variant |"),
         (0, []), (1, [("check 9", N04, "MDL-GEO-FRAMES-v1", "default variant")])),
        ("item section: variant table below a bare Variants line names another default",
         lambda w: w.in_line(CH04, "| `WGS84` |", "| `WGS84` |", "| `WGS72` |"),
         (0, []), (1, [("check 9", N04, "MDL-GEO-FRAMES-v1", "default variant", "WGS72")])),
        ("item section: result impact, owner",
         lambda w: w.owner(TRK, item_at, 'result_impact = "RESULT"', 'result_impact = "ORACLE"'),
         (1, [(N_IDX, ITEM, "Result impact")]), (1, [("check 9", N07, ITEM, "Result impact", TRK)])),
        ("item section: role, owner",
         lambda w: w.owner(TRK, item_at, 'role = "CONTROL"', 'role = "WORLD"'),
         (1, [(N_IDX, ITEM, "Role")]), (1, [("check 9", N07, ITEM, "Role", TRK)])),
        ("item section: status, owner",
         lambda w: w.owner(TRK, item_at, 'status = "ACTIVE"', 'status = "DEFERRED"'),
         (1, [(N_IDX, ITEM, "Status")]), (1, [("check 9", N07, ITEM, "Status", TRK)])),
        # an item ID behind 'models.' is an ID mention
        ("ID mention: unknown item ID behind 'models.'",
         lambda w: w.in_line(CH10, "- Model variant selections use", "models.MDL-RAD-LOOKCOMB-v1",
                           "models.MDL-RAD-LOOKCOMX-v1"),
         (0, []), (1, [(N10, "MDL-RAD-LOOKCOMX-v1")])),
        # item[0] of a parameter is the entry that holds it
        ("parameter entry: parameter block moved to another entry",
         lambda w: w.move_param(TRK, KEY, GATE),
         (2, [(TRK, KEY, ITEM, GATE)]), (2, [(TRK, KEY, ITEM, GATE)])),
        ("parameter entry: item of a parameter names another entry",
         lambda w: w.owner(TRK, key_at, '  item = ["%s"]' % ITEM, '  item = ["%s"]' % GATE),
         (2, [(TRK, KEY, ITEM, GATE)]), (2, [(TRK, KEY, ITEM, GATE)])),
        # the scalar tag is the weakest element of tags (the generator does not judge it)
        ("evidence tag: tag of a parameter is a stronger element of tags",
         lambda w: w.owner(TGT, '  key = "%s"' % RCS_MEAN, '  tag = "A"', '  tag = "P"'),
         (0, []), (1, [(TGT, RCS_MEAN, "tag")])),
        ("evidence tag: tag of a parameter is no element of tags",
         lambda w: w.owner(TGT, '  key = "%s"' % RCS_MEAN, '  tag = "A"', '  tag = "U"'),
         (0, []), (1, [(TGT, RCS_MEAN, "tag")])),
        ("evidence tag: tags of a parameter changed under its tag",
         lambda w: w.owner(TGT, '  key = "%s"' % RCS_MEAN, '  tags = ["P", "A"]', '  tags = ["P", "D"]'),
         (1, [(N05, RCS_MEAN, "Tag")]), (1, [(TGT, RCS_MEAN, "tag")])),
        ("evidence tag: tag of a variant is a stronger element of tags",
         lambda w: w.owner(EVL, '  name = "AXIS"', '  tag = "A"', '  tag = "P"'),
         (0, []), (1, [(EVL, "MDL-EVL-LOST-v1", "AXIS", "tag")])),
        ("evidence tag: tag of a variant, order of S and D",
         lambda w: w.owner(GEO, '  name = "CURVED-SPHERE"', '  tag = "D"', '  tag = "S"'),
         (0, []), (1, [(GEO, "MDL-GEO-EARTH-v1", "CURVED-SPHERE", "tag")])),
        # an owner of the wrong shape is an input error, never an internal error
        ("owner shape: entry is an array of integers",
         lambda w: w.write("registry/zz.toml", b"entry = [1]\n"),
         (2, [("registry/zz.toml", "entry")]), (2, [("registry/zz.toml", "entry")])),
        ("owner shape: entry is a string",
         lambda w: w.write("registry/zz.toml", b'entry = "x"\n'),
         (2, [("registry/zz.toml", "entry")]), (2, [("registry/zz.toml", "entry")])),
        ("owner shape: param of an entry is an array of integers",
         lambda w: w.write("registry/zz.toml", (ZZ_ENTRY + "param = [1]\n" + ZZ_VARIANT).encode("utf-8")),
         (2, [("registry/zz.toml", "param")]), (2, [("registry/zz.toml", "param")])),
        ("owner shape: variant of an entry is a string",
         lambda w: w.write("registry/zz.toml", (ZZ_ENTRY + 'variant = "KEY"\n').encode("utf-8")),
         (2, [("registry/zz.toml", "variant")]), (2, [("registry/zz.toml", "variant")])),
        ("owner shape: variants of a parameter is an array of integers",
         lambda w: w.owner(TRK, key_at, '  variants = ["*"]', "  variants = [1]"),
         (2, [(TRK, KEY, "variants")]), (2, [(TRK, KEY, "variants")])),
        ("owner shape: range of a parameter is a number",
         lambda w: w.owner(TRK, key_at, '  range = "(0, 1]"', "  range = 1"),
         (2, [(TRK, KEY, "range")]), (2, [(TRK, KEY, "range")])),
        ("owner shape: item of a parameter is a string",
         lambda w: w.owner(TRK, key_at, '  item = ["%s"]' % ITEM, '  item = "%s"' % ITEM),
         (2, [(TRK, KEY, "item")]), (2, [(TRK, KEY, "item")])),
        ("owner shape: files of a parameter is a string",
         lambda w: w.owner(TRK, key_at, '  files = ["SCENARIO", "PRESET", "CAMPAIGN-SET", "CLI"]',
                         '  files = "SCENARIO"'),
         (2, [(TRK, KEY, "files")]), (2, [(TRK, KEY, "files")])),
        ("owner shape: tags of a parameter is a string",
         lambda w: w.owner(TGT, '  key = "%s"' % RCS_MEAN, '  tags = ["P", "A"]', '  tags = "P"'),
         (2, [(TGT, RCS_MEAN, "tags")]), (2, [(TGT, RCS_MEAN, "tags")])),
        ("owner shape: class_values of a parameter is a table",
         lambda w: w.owner(TRK, '  key = "%s"' % A_LAT_GENERIC,
                         'class_values = [{ class = "aircraft", default = 68.64655, range = "(0, 200]" }]',
                         'class_values = { class = "aircraft", default = 68.64655 }'),
         (2, [(TRK, A_LAT_GENERIC, "class_values")]), (2, [(TRK, A_LAT_GENERIC, "class_values")])),
        ("owner shape: default_if of a structure key is a string",
         lambda w: w.owner(STRUCT, 'path = "target.cue_pd"',
                         'default_if = [{ when = "key cue_range_rule = PD-LEVEL", value = 0.9 }]',
                         'default_if = "key cue_range_rule = PD-LEVEL"'),
         (2, [(STRUCT, "target.cue_pd", "default_if")]), (2, [(STRUCT, "target.cue_pd", "default_if")])),
        ("owner shape: optional of a structure key is a string",
         lambda w: w.owner(STRUCT, 'path = "target.cue_pd"', "optional = true", 'optional = "true"'),
         (2, [(STRUCT, "target.cue_pd", "optional")]), (2, [(STRUCT, "target.cue_pd", "optional")])),
        ("owner shape: element of the structure file is an array of integers",
         lambda w: w.write(STRUCT, b'element = [1]\n\n[meta]\nformat_version = "1.0"\n'),
         (2, [(STRUCT, "element")]), (2, [(STRUCT, "element")])),
        ("owner shape: meta of the structure file is a string",
         lambda w: w.sub(STRUCT, '[meta]\nformat_version = "1.0"\n', 'meta = "1.0"\n'),
         (2, [(STRUCT, "meta")]), (2, [(STRUCT, "meta")])),
        ("owner shape: row of the status count table with a missing cell",
         lambda w: w.edit_lines(INDEX, "counts", "TRK", lambda d, t, i: d.set_cells(i, d.cells(i)[:-1]),
                              arg="status"),
         (2, [(N_IDX, "cells")]), (2, [(N_IDX, "cells")])),
        ("owner shape: row of the class count table with a missing cell",
         lambda w: w.edit_lines(INDEX, "counts", "TRK",
                              lambda d, t, i: d.set_cells(i, d.cells(i)[:2] + d.cells(i)[3:]), arg="class"),
         (2, [(N_IDX, "cells")]), (2, [(N_IDX, "cells")])),
        # the overview tables of the chapters are compared; a table is exempt only at its own place
        ("overview table: status in a chapter overview table",
         lambda w: w.in_line(CH05, "| %s |" % RCSCORR, "| ACTIVE |", "| DEFERRED |"),
         (0, []), (1, [(N05, RCSCORR, "Status")])),
        ("overview table: role in a chapter overview table",
         lambda w: w.in_line(CH05, "| %s |" % RCSCORR, "| WORLD |", "| CONTROL |"),
         (0, []), (1, [(N05, RCSCORR, "Role")])),
        ("overview table: result impact in a chapter overview table",
         lambda w: w.in_line(CH05, "| %s |" % RCSCORR, "| RESULT |", "| ORACLE |"),
         (0, []), (1, [(N05, RCSCORR, "Result impact")])),
        ("overview table: default variant in a chapter overview table",
         lambda w: w.in_line(CH05, "| %s |" % RCSCORR, "| `INDEPENDENT` |", "| `SW3` |"),
         (0, []), (1, [(N05, RCSCORR, "Default variant")])),
        ("overview table: status of an item of an overview table, owner",
         lambda w: w.owner(TGT, 'id = "%s"' % RCSCORR, 'status = "ACTIVE"', 'status = "DEFERRED"'),
         (1, [(N_IDX, RCSCORR, "Status")]), (1, [(N05, RCSCORR, "Status", TGT)])),
        ("overview table: exempt header of CH14 used in another chapter for a row of an owner key",
         lambda w: w.append(CH07, "\n| Path | Type | Meaning |\n|---|---|---|\n| `%s` | float64 | A copy |\n" % KEY),
         (2, [(N07, KEY)]), (2, [(N07, KEY)])),
        ("overview table: exempt overview header used in the index for a row of an item",
         lambda w: w.append(INDEX, "\n| ID | Purpose | Role | Result impact | Status | Default variant | Section |\n"
                                 "|---|---|---|---|---|---|---|\n"
                                 "| %s | A copy | CONTROL | RESULT | DEFERRED | `GNN` | 7.6 |\n" % ITEM),
         (2, [(N_IDX, ITEM)]), (2, [(N_IDX, ITEM)])),
        # the format version of the structure file
        ("structure file: format version of the structure file that the generator does not support",
         lambda w: w.sub(STRUCT, '[meta]\nformat_version = "1.0"\n', '[meta]\nformat_version = "1.1"\n'),
         (2, [(STRUCT, "format_version", "1.1")]), (1, [(SCHEMA_REL, "format_version")])),
        # identifiers of the owner files that the documents must hold (check 15)
        ("check 15 test vector that no document holds, owner",
         lambda w: w.owner(TRK, item_at, '"TV-TRK-028"]', '"TV-TRK-028", "TV-TRK-999"]'),
         (0, []), (1, [(TRK, ITEM, "TV-TRK-999")])),
        ("check 15 decision record that no document holds, owner",
         lambda w: w.owner(TRK, item_at, 'adr = ["ADR-0029"]', 'adr = ["ADR-0029", "ADR-9999"]'),
         (0, []), (1, [(TRK, ITEM, "ADR-9999")])),
        ("check 15 equation that no document holds, owner field equations",
         lambda w: w.owner(TRK, item_at, '"EQ-07-028"]', '"EQ-07-028", "EQ-07-999"]'),
         (0, []), (1, [(TRK, ITEM, "EQ-07-999")])),
        ("check 15 equation that no document holds, owner field numeric",
         lambda w: w.owner(TRK, item_at, 'numeric = ["N10", "EQ-07-034"]', 'numeric = ["N10", "EQ-07-999"]'),
         (0, []), (1, [(TRK, ITEM, "EQ-07-999")])),
        ("check 15 test that no document holds, owner",
         lambda w: w.owner(TRK, item_at, '"TST-TRK-017"]', '"TST-TRK-017", "TST-TRK-999"]'),
         (0, []), (1, [(TRK, ITEM, "TST-TRK-999")])),
        ("check 15 identifier that is only the beginning of identifiers of the documents, owner",
         lambda w: w.owner(TRK, item_at, '"EQ-07-028"]', '"EQ-07-028", "EQ-07-03"]'),
         (0, []), (1, [(TRK, ITEM, "EQ-07-03")])),
        ("check 15 identifier removed from every document",
         lambda w: w.sub_everywhere("docs", "TST-TRK-017", "TST-TRK-917"),
         (0, []), (1, [(TRK, ITEM, "TST-TRK-017")])),
        ("check 15 identifier that the documents hold only inside a longer one",
         lambda w: w.sub_everywhere("docs", "TST-TRK-017", "TST-TRK-0171"),
         (0, []), (1, [(TRK, ITEM, "TST-TRK-017")])),
        # compared forms that had no case of their own
        ("compared form: optional key shown as required",
         lambda w: w.cell(CH10, "params", "axis.keys", "Default", "None", "None; required"),
         (1, [(N10, "axis.keys", "Default")]), (1, [(N10, "axis.keys", "Default")])),
        ("compared form: required key shown as optional",
         lambda w: w.cell(CH10, "params", "meta.format_version", "Default", "None; required", "None"),
         (1, [(N10, "meta.format_version", "Default")]), (1, [(N10, "meta.format_version", "Default")])),
        ("compared form: optional flag, owner",
         lambda w: w.owner(STRUCT, 'path = "axis.keys"', "optional = true\n", ""),
         (1, [(N10, "axis.keys", "Default")]), (1, [(N10, "axis.keys", "Default", STRUCT)])),
        ("compared form: boolean default, chapter row",
         lambda w: w.cell(CH08, "params", "oracle.enabled", "Default", "false", "true"),
         (1, [(N08, "oracle.enabled", "Default")]), (1, [(N08, "oracle.enabled", "Default")])),
        ("compared form: boolean default, key index row",
         lambda w: w.cell(CH10, "key-index", "oracle.enabled", "Default", "false", "true"),
         (1, [(N10, "oracle.enabled", "Default")]), (1, [(N10, "oracle.enabled", "Default")])),
        ("compared form: boolean default, owner",
         lambda w: w.owner(RRM, '  key = "oracle.enabled"', "  default = false", "  default = true"),
         (1, [(N08, "oracle.enabled", "Default"), (SCHEMA_REL, "oracle.enabled")]),
         (1, [(N08, "oracle.enabled", "Default", RRM), (N10, "oracle.enabled", "Default", RRM)])),
        ("compared form: length taken from another key",
         lambda w: w.cell(CH10, "params", "target_group.turn_g_set", "Allowed range",
                        "[1, inf); Length of `target_group.rcs_set_m2`",
                        "[1, inf); Length of `target_group.turn_g_set`"),
         (1, [(N10, "target_group.turn_g_set", "Allowed range")]),
         (1, [(N10, "target_group.turn_g_set", "Allowed range")])),
        ("compared form: length taken from another key, owner",
         lambda w: w.owner(STRUCT, 'path = "target_group.turn_g_set"', 'len = "=target_group.rcs_set_m2"',
                         'len = "=target_group.rcs_mean_m2"'),
         (1, [(N10, "target_group.turn_g_set", "Allowed range")]),
         (1, [(N10, "target_group.turn_g_set", "Allowed range", STRUCT)])),
        ("compared form: largest number of characters",
         lambda w: w.cell(CH10, "params", "meta.title", "Allowed range", "At most 200 characters",
                        "At most 201 characters"),
         (1, [(N10, "meta.title", "Allowed range")]), (1, [(N10, "meta.title", "Allowed range")])),
        ("compared form: largest number of characters, owner",
         lambda w: w.owner(STRUCT, 'path = "meta.title"', 'len = "0-200"', 'len = "0-201"'),
         (1, [(N10, "meta.title", "Allowed range")]), (1, [(N10, "meta.title", "Allowed range", STRUCT)])),
        ("compared form: bracket of an interval",
         lambda w: w.cell(CH07, "params", KEY, "Allowed range", "(0, 1]", "[0, 1]"),
         (1, [(N07, KEY, "Allowed range")]), (1, [(N07, KEY, "Allowed range")])),
        ("compared form: conditional default without its 'otherwise none' part",
         lambda w: w.cell(CH05, "params", TURN, "Default", TURN_CELL, TURN_CELL.replace("; otherwise none", "")),
         (1, [(N05, TURN, "Default")]), (2, [(N05, TURN, "Default")])),
        ("compared form: class-count cell",
         lambda w: w.cell(INDEX, "counts", "TRK", "EXPERIMENTAL", "10", "11", arg="class"),
         (1, [(N_IDX, "counts class TRK")]), (1, [(N_IDX, "counts class TRK")])),
        ("compared form: total of a class-count row",
         lambda w: w.cell(INDEX, "counts", "TRK", "Total", "25", "26", arg="class"),
         (1, [(N_IDX, "counts class TRK")]), (1, [(N_IDX, "counts class TRK")])),
        ("compared form: class-count cell, owner class of a variant",
         lambda w: w.owner(TRK, '  name = "IPDA-PDA"', 'class = "EXPERIMENTAL"', 'class = "VALIDATION"'),
         (1, [(N_IDX, "counts class TRK")]), (1, [(N_IDX, "counts class TRK")])),
    ]

    def moved_param(w):
        case = "parameter entry: parameter block moved to another entry"
        w.move_param(TRK, KEY, GATE)
        w.expect(case, "gen.py", ["--check", "--only", "schema"], 2, names=[(TRK, KEY, ITEM, GATE)])
        w.expect(case, "verify.py", ["--only", "owners"], 2, names=[(TRK, KEY, ITEM, GATE)])
        w.restore()

    def stronger_tag(w):
        case = "evidence tag: tag of a parameter is a stronger element of tags"
        w.owner(TGT, '  key = "%s"' % RCS_MEAN, '  tag = "A"', '  tag = "P"')
        w.expect(case, "verify.py", ["--only", "owners"], 1, names=[(TGT, RCS_MEAN, "tag")])
        w.restore()

    def format_version(w):
        case = "structure file: format version of the structure file that the generator does not support"
        w.sub(STRUCT, '[meta]\nformat_version = "1.0"\n', '[meta]\nformat_version = "1.1"\n')
        before = w.hashes()
        w.expect(case, "gen.py", [], 2, names=[(STRUCT, "format_version", "1.1")])
        w.check(case, w.hashes() == before, "gen.py wrote nothing")
        w.expect(case, "gen.py", ["--check", "--only", "schema"], 2, names=[(STRUCT, "format_version", "1.1")])
        w.expect(case, "verify.py", ["--only", "owners"], 1, names=[(SCHEMA_REL, "format_version")])
        w.restore()

    def crlf_both(w):
        case = "manifest block: schema file and block both with CRLF"
        crlf_file(w, RUN_SCHEMA)
        json_block(w, CH12, RUN_HEADING, crlf_block)
        w.expect(case, "verify.py", [], 0)
        w.restore()

    return case_jobs(cases) + [moved_param, stronger_tag, format_version, crlf_both]


# ------------------------------------------ cases that first bring the copy into a state the tree is not in

SCOPE_ID = "MDL-TGT-SCOPETEST-v1"
SCOPE_KEY = "target.scopetest.gain"
SCOPE_ENTRY = """
[[entry]]
id = "MDL-TGT-SCOPETEST-v1"
version = 1
title = "Entry of the registry self-test that the documents do not show"
area = "TGT"
role = "WORLD"
result_impact = "RESULT"
status = "ACTIVE"
basis = "DESIGN"
default_variant = "KEY"
used_if = "always"
chapter = "CH05"
adr = ["ADR-0029"]

  [[entry.variant]]
  name = "KEY"
  tag = "A"
  implemented = true
  class = "STANDARD"

  [[entry.param]]
  key = "target.scopetest.gain"
  unit = "-"
  type = "float64"
  default = 1.0
  range = "(0, 10]"
  tag = "A"
  layer = "REFERENCE"
  card = true
  hash = true
  scope = "GLOBAL"
  files = ["SCENARIO", "PRESET", "CAMPAIGN-SET", "CLI"]
  item = ["MDL-TGT-SCOPETEST-v1"]
  variants = ["*"]
  since = "1.0"
  doc = "CH05"
"""


def regenerate(w, case, wrote=None):
    """Run gen.py in write mode twice; the second run must write nothing; both tools must then agree unless
    told otherwise by the caller. Returns the files the first run wrote."""
    code, out, err = w.tool("gen.py")
    files = [ln.split(" ", 1)[1] for ln in out.split("\n") if ln.startswith("wrote ")]
    w.check(case, code == 0 and err == "", "gen.py exit %d, wrote %s" % (code, ", ".join(files) or "nothing"))
    if wrote is not None:
        w.check(case, sorted(files) == sorted(wrote), "gen.py wrote exactly %s" % ", ".join(sorted(wrote)))
    for k in (2, 3):
        code, out, err = w.tool("gen.py")
        w.check(case, code == 0 and out == "" and err == "", "run %d: exit %d, %d bytes printed"
                % (k, code, len(out) + len(err)))
    return files


def constructed():
    doc_scope = "doc_scope.toml"

    def scope_names(w):
        # a name listed in doc_scope.toml may stand in no ID cell, Key cell or defining heading
        case = "scope list: entry and key listed in doc_scope.toml"
        w.append(TGT, SCOPE_ENTRY)
        w.scope_file(items=[SCOPE_ID], keys=[SCOPE_KEY])
        regenerate(w, case, wrote=[SCHEMA_REL])
        w.expect(case, "gen.py", ["--check"], 0)
        w.expect(case, "verify.py", [], 0, names=[("NOTE", SCOPE_REL)])
        # the release gate refuses the nonempty scope list that the full run only notes
        for args in (["--release"], ["--release", "--only", "owners"]):
            w.expect("scope list: release gate on a nonempty doc_scope.toml", "verify.py", args, 1,
                     names=[(SCOPE_REL, "release")])
        state = w.snapshot()
        scope_cases = [
            ("scope list: listed item in an ID cell of a chapter overview table",
             lambda w: w.line(CH05, "| MDL-TGT-CUE-v1 |", lambda ln: [
                 ln, "| %s | Scope test | WORLD | RESULT | ACTIVE | `KEY` | 5.9 |" % SCOPE_ID]),
             (N05, SCOPE_ID, doc_scope)),
            ("scope list: listed item in a defining heading of another chapter",
             lambda w: w.append(CH06, "\n### %s Scope test\n\n- Role: WORLD. Result impact: RESULT. Status: ACTIVE.\n"
                                    "- Variants: default `KEY`.\n" % SCOPE_ID),
             (N06, SCOPE_ID, doc_scope)),
            ("scope list: listed item in a defining heading of its own chapter",
             lambda w: w.append(CH05, "\n### %s Scope test\n\n- Role: WORLD. Result impact: RESULT. Status: ACTIVE.\n"
                                    "- Variants: default `KEY`.\n" % SCOPE_ID),
             (N05, SCOPE_ID, doc_scope)),
            ("scope list: listed key in a Key cell of a table without a marker",
             lambda w: w.line(CH10, "| `evaluation.cap.axis` | `optional = true` |", lambda ln: [
                 ln, "| `%s` | No `default` or `required_if` | Scope test |" % SCOPE_KEY]),
             (N10, SCOPE_KEY, doc_scope)),
            ("scope list: listed item in the second cell of a table without a marker",
             lambda w: w.append(CH05, "\n| Topic | ID |\n|---|---|\n| Scope test | %s |\n" % SCOPE_ID),
             (N05, SCOPE_ID, doc_scope)),
            ("scope list: listed key in the second cell of a table without a marker",
             lambda w: w.append(CH05, "\n| Topic | Key |\n|---|---|\n| Scope test | `%s` |\n" % SCOPE_KEY),
             (N05, SCOPE_KEY, doc_scope)),
        ]
        for case, mutate, names in scope_cases:
            mutate(w)
            w.expect(case, "verify.py", [], 1, names=[names])
            w.restore(state)
        w.restore()

    def cell_syntax(w):
        # strings of the owners that hold the characters of the cell syntax
        for text in ("a<br>b", "a<BR />b"):
            case = "cell syntax: string default that holds a line-break tag (%s)" % text
            w.owner(STRUCT, 'path = "meta.title"', 'default = ""', 'default = "%s"' % text)
            before = w.hashes()
            w.expect(case, "gen.py", [], 2, names=[(STRUCT, "meta.title")])
            w.check(case, w.hashes() == before, "gen.py wrote nothing")
            w.expect(case, "gen.py", ["--check"], 2, names=[(STRUCT, "meta.title")])
            w.expect(case, "verify.py", [], 2, names=[(STRUCT, "meta.title")])
            w.restore()
        for toml, cell in (('"a|b"', '"a\\|b"'), ("'a\\|b'", '"a\\\\\\|b"'), ("'a\\\\|b'", '"a\\\\\\\\\\|b"')):
            case = "cell syntax: string default that holds a pipe (%s)" % toml
            w.owner(STRUCT, 'path = "meta.title"', 'default = ""', "default = %s" % toml)
            regenerate(w, case)
            d = w.doc(CH10)
            t, i = d.find("params", "meta.title")
            got = gen_part(d.cells(i)[t.col("Default")])
            w.check(case, got == cell, "the Default cell of meta.title reads %s, required %s" % (got, cell))
            w.expect(case, "gen.py", ["--check"], 0)
            w.expect(case, "verify.py", [], 0)
            state = w.snapshot()
            other = '"a\\|b"' if cell != '"a\\|b"' else '"a\\\\\\|b"'
            w.cell(CH10, "params", "meta.title", "Default", cell, other)
            w.expect(case + ", cell changed to another string", "gen.py", ["--check"], 1,
                     names=[(N10, "meta.title", "Default")])
            w.expect(case + ", cell changed to another string", "verify.py", [], 1,
                     names=[(N10, "meta.title", "Default")])
            w.restore(state)
            w.restore()
        case = "cell syntax: pattern that holds a backslash before a pipe"
        w.owner(STRUCT, 'path = "meta.format_version"', 'pattern = "^(0|[1-9][0-9]*)\\\\.(0|[1-9][0-9]*)$"',
                'pattern = "^(0\\\\|[1-9][0-9]*)$"')
        regenerate(w, case)
        w.expect(case, "gen.py", ["--check"], 0)
        w.expect(case, "verify.py", [], 0)
        w.restore()

    def set_range(w):
        # a range written as a set
        case = "compared form: range written as a set"
        was, now = "(0, 1]", "{0.25, 0.5, 1}"
        w.owner(TRK, '  key = "%s"' % KEY, '  range = "%s"' % was, '  range = "%s"' % now)
        regenerate(w, case)
        d = w.doc(CH07)
        t, i = d.find("params", KEY)
        got = gen_part(d.cells(i)[t.col("Allowed range")])
        w.check(case, got == now, "the Allowed range cell of %s reads %s, required %s" % (KEY, got, now))
        w.expect(case, "gen.py", ["--check"], 0)
        w.expect(case, "verify.py", [], 0)
        state = w.snapshot()
        for what, other in (("member changed", "{0.25, 0.5, 2}"), ("member dropped", "{0.25, 0.5}"),
                            ("written as an interval", "[0.25, 1]")):
            w.cell(CH07, "params", KEY, "Allowed range", now, other)
            w.expect("%s, %s" % (case, what), "gen.py", ["--check"], 1, names=[(N07, KEY, "Allowed range")])
            w.expect("%s, %s" % (case, what), "verify.py", [], 1, names=[(N07, KEY, "Allowed range")])
            w.restore(state)
        w.owner(TRK, '  key = "%s"' % KEY, '  range = "%s"' % now, '  range = "{0.25, 0.5, 2}"')
        w.expect(case + ", owner", "gen.py", ["--check"], 1, names=[(N07, KEY, "Allowed range")])
        w.expect(case + ", owner", "verify.py", [], 1, names=[(N07, KEY, "Allowed range", TRK)])
        w.restore()

    def required_part(w):
        # the 'required if' part behind a conditional default (no owner key has this form today)
        case = "compared form: conditional default with a required_if part"
        cell = "0.9 if `key cue_range_rule = PD-LEVEL`; required if `key cue_range_rule = DECLARED`"
        w.owner(STRUCT, 'path = "target.cue_pd"', "optional = true\n",
                'required_if = "key cue_range_rule = DECLARED"\n')
        regenerate(w, case)
        d = w.doc(CH10)
        t, i = d.find("params", "target.cue_pd")
        got = gen_part(d.cells(i)[t.col("Default")])
        w.check(case, got == cell, "the Default cell of target.cue_pd reads %s" % got)
        w.expect(case, "gen.py", ["--check"], 0)
        # The condition table of 10.1.6a is written by hand and still shows the old fields: check 10 objects to
        # that, and to nothing in the Default cells.
        w.expect(case, "verify.py", [], 1, names=[("DIFF", N10, "check 10", "target.cue_pd", "required_if")],
                 absent=[("target.cue_pd", "Default")])
        # the condition row written with both fields agrees, and each of its two expressions is compared
        w.line(CH10, COND_PD, lambda ln: "| `target.cue_pd` | `default_if`, element; `required_if`, element | "
               '`default_if = [{ when = "key cue_range_rule = PD-LEVEL", value = 0.9 }]`; '
               '`required_if = "key cue_range_rule = DECLARED"` |')
        w.expect(case + ", condition row with both fields", "verify.py", [], 0)
        state = w.snapshot()
        w.in_line(CH10, COND_PD, '`required_if = "key cue_range_rule = DECLARED"`',
                  '`required_if = "key cue_range_rule = PD-LEVEL"`')
        w.expect("condition table: required_if expression of a condition row that also has default_if",
                 "verify.py", [], 1, names=[("DIFF", N10, "check 10", "target.cue_pd", "required_if")],
                 absent=[("check 10", "target.cue_pd", "default_if")])
        w.restore(state)
        w.in_line(CH10, COND_PD, "value = 0.9 }]`;", "value = 0.8 }]`;")
        w.expect("condition table: default_if expression of a condition row that also has required_if",
                 "verify.py", [], 1, names=[("DIFF", N10, "check 10", "target.cue_pd", "default_if")],
                 absent=[("check 10", "target.cue_pd", "required_if")])
        w.restore(state)
        for what, other in (("condition of the required_if part", cell.replace("DECLARED", "PD-LEVEL")),
                            ("required_if part dropped", "0.9 if `key cue_range_rule = PD-LEVEL`; otherwise none")):
            w.cell(CH10, "params", "target.cue_pd", "Default", cell, other)
            w.expect("%s, %s" % (case, what), "gen.py", ["--check"], 1, names=[(N10, "target.cue_pd", "Default")])
            w.expect("%s, %s" % (case, what), "verify.py", [], 1, names=[(N10, "target.cue_pd", "Default")])
            w.restore(state)
        w.owner(STRUCT, 'path = "target.cue_pd"', 'required_if = "key cue_range_rule = DECLARED"',
                'required_if = "key cue_range_rule = PD-LEVEL"')
        w.expect(case + ", owner", "gen.py", ["--check"], 1, names=[(N10, "target.cue_pd", "Default")])
        w.expect(case + ", owner", "verify.py", [], 1, names=[(N10, "target.cue_pd", "Default", STRUCT)])
        w.restore()

    def hidden_class(w):
        # a class parameter whose only class element belongs to a class listed in doc_scope.toml
        case = "scope list: class parameter whose class elements are all listed in doc_scope.toml"
        w.owner(TRK, '  key = "%s"' % CT_GENERIC, '  default = "TOTAL"\n',
                '  default = "TOTAL"\n  class_values = [{ class = "bm300", default = "LON", range = "" }]\n')
        w.scope_file(classes=["bm300"])
        regenerate(w, case, wrote=[SCHEMA_REL])
        w.expect(case, "gen.py", ["--check"], 0)
        w.expect(case, "verify.py", [], 0)
        state = w.snapshot()
        w.cell(CH10, "key-index", CT_GENERIC, "Default", "TOTAL", "other classes: TOTAL")
        w.expect(case + ", cell with a class fragment", "gen.py", ["--check"], 1,
                 names=[(N10, CT_GENERIC, "Default")])
        w.expect(case + ", cell with a class fragment", "verify.py", [], 1, names=[(N10, CT_GENERIC, "Default")])
        w.restore(state)
        w.cell(CH07, "params", CT_BASIS, "Default", "TOTAL", "LON")
        w.expect(case + ", class row shows the hidden value", "gen.py", ["--check"], 1,
                 names=[(N07, CT_BASIS, "Default")])
        w.expect(case + ", class row shows the hidden value", "verify.py", [], 1, names=[(N07, CT_BASIS, "Default")])
        w.restore()

    return [scope_names, cell_syntax, set_range, required_part, hidden_class]


# --------------------------- owner strings of machine cells, owner checks, condition table and item sections

APP_E = "docs/E_source_deviations.md"
EARTH = "MDL-GEO-EARTH-v1"
FOV = "MDL-GEO-FOV-v1"
EXT_ID = "ALG-EXT-SELFTEST-v1"
N_INIT = "track_mgmt.n_init"
ROLE_LINE = "- Role: CONTROL. Result impact: RESULT. Status: ACTIVE."
PRM_ROW = "| PRM-402 | Target range/elevation statements and field of view |"
PRM_HEADING = "#### PRM-402 Target range/elevation statements and field of view"
COND_NAME = "| `target.name` | No `default` or `required_if` |"
COND_AXIS = "| `evaluation.cap.axis` | `optional = true` |"
TURN_ROW = ('| `%s` | `default_if`, element; `optional = true` | `[{ when = "key kind = AIRCRAFT-RANDOM", '
            'value = 20.0 }]` |' % TURN)
CT_MEANING = " Acceleration basis for CT position/velocity noise; %s "
GEN_SAME = ("gen.py", ["--check"], 0, [])


def at_key(key):
    return '  key = "%s"' % key


def at_path(path):
    return 'path = "%s"' % path


# Owner strings that are rendered into a machine cell, each with a line-break tag and with a backtick: (field,
# owner file, line at which its table starts, text, the text with the tag or backtick, name of the key or entry).
CELL_STRINGS = [
    ("default", STRUCT, at_path("meta.title"), 'default = ""', 'default = "a`b"', "meta.title"),
    ("element of a list default", ALG, at_key("alg.qram.wcet_source"), 'default = ["MEASURED", "MEASURED"]',
     'default = ["MEASURED", "MEASURED<br>"]', "alg.qram.wcet_source"),
    ("default_if when", STRUCT, at_path("target.cue_pd"), '"key cue_range_rule = PD-LEVEL"',
     '"key cue_range_rule = PD-LEVEL<br>"', "target.cue_pd"),
    ("default_if when", STRUCT, at_path("target.cue_pd"), '"key cue_range_rule = PD-LEVEL"',
     '"key cue_range_rule = `PD-LEVEL`"', "target.cue_pd"),
    ("default_if when", TGT, at_key(TURN), '"key kind = AIRCRAFT-RANDOM"', '"key kind = AIRCRAFT-RANDOM<bR>"', TURN),
    ("default_if string value", STRUCT, at_path("target.arc.direction"), 'value = "CW"', 'value = "CW<br />"',
     "target.arc.direction"),
    ("default_if string value", STRUCT, at_path("target.arc.direction"), 'value = "CW"', 'value = "`CW`"',
     "target.arc.direction"),
    ("range", TRK, at_key(KEY), '  range = "(0, 1]"', '  range = "(0, 1]<BR>"', KEY),
    ("range", TRK, at_key(KEY), '  range = "(0, 1]"', '  range = "(0, `1`]"', KEY),
    ("pattern", STRUCT, at_path("meta.format_version"), 'pattern = "^(0|', 'pattern = "^(<br>)?(0|',
     "meta.format_version"),
    ("pattern", STRUCT, at_path("meta.format_version"), 'pattern = "^(0|', 'pattern = "^`?(0|',
     "meta.format_version"),
    ("pattern", STRUCT, at_path("meta.resolved_from"), 'pattern = "^([0-9a-f]{64})?$"',
     'pattern = "^`?([0-9a-f]{64})?$"', "meta.resolved_from"),
    ("required_if", STRUCT, at_path("target.arc.slant_range_m"), 'required_if = "key kind = AIRCRAFT-ARC"',
     'required_if = "key kind = AIRCRAFT-ARC<br>"', "target.arc.slant_range_m"),
    ("required_if", STRUCT, at_path("target.arc.slant_range_m"), 'required_if = "key kind = AIRCRAFT-ARC"',
     'required_if = "key kind = `AIRCRAFT-ARC`"', "target.arc.slant_range_m"),
    ("required_if", TGT, at_key("target.rcs.tau_c_s"), 'variant MDL-TGT-RCSCORR-v1 = OU-GRID"',
     'variant MDL-TGT-RCSCORR-v1 = OU-GRID<Br/>"', "target.rcs.tau_c_s"),
    ("required_if", TGT, at_key("target.rcs.tau_c_s"), 'variant MDL-TGT-RCSCORR-v1 = OU-GRID"',
     'variant MDL-TGT-RCSCORR-v1 = `OU-GRID`"', "target.rcs.tau_c_s"),
    ("type", STRUCT, at_path("target.arc.direction"), 'type = "enum{CW, CCW}"', 'type = "enum{CW, CCW}<Br"',
     "target.arc.direction"),
    ("type", STRUCT, at_path("target.arc.direction"), 'type = "enum{CW, CCW}"', 'type = "enum{CW, `CCW`}"',
     "target.arc.direction"),
    ("type", TRK, at_key("tracker.assoc.cost"), 'type = "enum{MAHAL, MAHAL-LOGDET}"',
     'type = "enum{MAHAL, MAHAL-LOGDET}<br />"', "tracker.assoc.cost"),
    ("len", STRUCT, at_path("meta.title"), 'len = "0-200"', 'len = "0-200<br>"', "meta.title"),
    ("len", STRUCT, at_path("meta.title"), 'len = "0-200"', 'len = "0-`200`"', "meta.title"),
    ("len", STRUCT, at_path("target_group.turn_g_set"), 'len = "=target_group.rcs_set_m2"',
     'len = "=`target_group.rcs_set_m2`"', "target_group.turn_g_set"),
    ("used_if of an entry", TGT, 'id = "MDL-TGT-BLAIR6-v1"', 'used_if = "kind BLAIR-PRESET"',
     'used_if = "kind BLAIR-PRESET<BR/>"', "MDL-TGT-BLAIR6-v1"),
    ("used_if of an entry", TGT, 'id = "MDL-TGT-BLAIR6-v1"', 'used_if = "kind BLAIR-PRESET"',
     'used_if = "kind `BLAIR-PRESET`"', "MDL-TGT-BLAIR6-v1"),
    ("used_if of a structure element", STRUCT, at_path("scenario.min_elev_deg"), 'used_if = "always"',
     'used_if = "always<br>"', "scenario.min_elev_deg"),
    ("used_if of a structure element", STRUCT, at_path("scenario.min_elev_deg"), 'used_if = "always"',
     'used_if = "`always`"', "scenario.min_elev_deg"),
    ("class of a class_values element", TRK, at_key(A_LAT_GENERIC), '{ class = "aircraft",',
     '{ class = "air`craft",', A_LAT_GENERIC),
    ("class of a class_values element", TRK, at_key(A_LAT_GENERIC), '{ class = "aircraft",',
     '{ class = "aircraft<br>",', A_LAT_GENERIC),
    ("range of a class_values element", TRK, at_key(A_LAT_GENERIC), 'range = "(0, 200]" }',
     'range = "(0, 200]<br>" }', A_LAT_GENERIC),
    ("range of a class_values element", TRK, at_key(A_LAT_GENERIC), 'range = "(0, 200]" }',
     'range = "(0, `200`]" }', A_LAT_GENERIC),
]

# A committed schema that is not in the generated form: (what, bytes, the reason an output line of each tool must
# name beside the file).
UNREADABLE = "cannot be read as generated output"
SCHEMA_SHAPES = [
    ("the single line 'element = 7'", b"element = 7\n", "element"),
    ("element is a string", b'element = "x"\n', "element"),
    ("element is a table", b'[element]\npath = "meta.title"\n', "element"),
    ("path of an element is an array", b"[[element]]\npath = [1]\n", "path"),
    ("path of an element is a number", b"[[element]]\npath = 1\n", "path"),
    ("element without a path", b'[[element]]\ntype = "string"\n', "path"),
    ("element is an integer of 5000 digits", b"element = " + b"1" * 5000 + b"\n", "element"),
    ("not valid TOML", b"element = = 7\n", "TOML"),
    ("not UTF-8", b"\xff\xfe[[element]]\n", "UTF-8"),
]

ALLOWED_IMPORTS = {"argparse", "json", "os", "re", "sys", "tomllib", "traceback"}


def below_heading(w, rel, heading, start, func, within=40):
    """Replace the first line that starts with `start` below the one heading line that starts with `heading` by
    func(line): a string, a list of lines, or None (the line is deleted)."""
    lines = w.read(rel).decode("utf-8").split("\n")
    starts = [i for i, ln in enumerate(lines) if ln.startswith(heading)]
    if len(starts) != 1:
        raise SetupError("%s holds %d lines starting with %r, one is needed" % (rel, len(starts), heading))
    for i in range(starts[0] + 1, min(len(lines), starts[0] + within)):
        if lines[i].startswith("#"):
            break
        if lines[i].startswith(start):
            new = func(lines[i])
            lines[i:i + 1] = [] if new is None else [new] if isinstance(new, str) else list(new)
            w.write(rel, "\n".join(lines).encode("utf-8"))
            return
    raise SetupError("%s: no line starts with %r in the section of the heading %r" % (rel, start, heading))


def runs_job(case, mutate, runs):
    """A job that applies `mutate` and then runs each (tool, options, exit code, names[, absent]) of `runs` side
    by side; none of the runs may write."""
    def job(w):
        mutate(w)
        procs = [w.start(r[0], r[1]) for r in runs]
        for r, p in zip(runs, procs):
            w.expect(case, r[0], r[1], r[2], names=r[3], absent=r[4] if len(r) > 4 else (), proc=p)
        w.restore()
    return job


def refused_string(field, rel, anchor, old, new, name):
    """An owner string with a line-break tag, a backtick or a line break is an input error of both tools; nothing
    is written."""
    what = "with a backtick" if "`" in new and "`" not in old else \
        "with a line feed" if "\\n" in new and "\\n" not in old else \
        "with a carriage return" if "\\r" in new and "\\r" not in old else "with a line-break tag"
    case = "owner string: %s %s (%s)" % (field, what, new.strip())
    reason = {"with a backtick": "backtick", "with a line-break tag": "line-break tag"}.get(what, "line break")
    # a line feed in a name that a tool prints ends that output line, so the reason may stand on the next one
    want = [(rel, name), (reason,)] if "\\n" in new and "\\n" not in old else [(rel, name, reason)]

    def job(w):
        w.owner(rel, anchor, old, new)
        before, names = w.hashes(), w.listing()
        w.expect(case, "gen.py", [], 2, names=want)
        w.check(case, w.hashes() == before and w.listing() == names, "gen.py wrote nothing")
        procs = [w.start("gen.py", ["--check"]), w.start("verify.py", [])]
        w.expect(case, "gen.py", ["--check"], 2, names=want, proc=procs[0])
        w.expect(case, "verify.py", [], 2, names=want, proc=procs[1])
        w.restore()
    return job


def condition_tables():
    earth_at = 'id = "%s"' % EARTH
    lost = "MDL-EVL-LOST-v1"
    curved = '  name = "CURVED-SPHERE"'
    jobs = [refused_string(*c) for c in CELL_STRINGS]
    cases = [
        # the condition table of CH10 10.1.6a holds the rows of a pinned key set
        ("condition table: row of a pinned structure key deleted from the condition table",
         lambda w: w.line(CH10, COND_NAME, lambda ln: None),
         [GEN_SAME, ("verify.py", [], 1, [("DIFF", N10, "check 10", "target.name")], [("FINDING",)])]),
        ("condition table: row of a pinned registry key deleted from the condition table",
         lambda w: w.line(CH10, COND_AXIS, lambda ln: None),
         [GEN_SAME, ("verify.py", [], 1, [("DIFF", N10, "check 10", "evaluation.cap.axis")], [("FINDING",)])]),
        ("condition table: row for a key outside the pinned set, every field as in the owner",
         lambda w: w.line(CH10, COND_NAME, lambda ln: [ln, TURN_ROW]),
         [GEN_SAME, ("verify.py", [], 1, [("DIFF", N10, "check 10", TURN, "add", "tools/registry/verify.py")],
                     [("FINDING",)])]),
        ("condition table: row for a key outside the pinned set with a value that is not the owner's",
         lambda w: w.line(CH10, COND_NAME, lambda ln: [ln, TURN_ROW.replace("20.0", "21.0")]),
         [GEN_SAME, ("verify.py", [], 1, [("DIFF", N10, "check 10", TURN, "add", "tools/registry/verify.py"),
                                          ("DIFF", N10, "check 10", TURN, "default_if")])]),
        # exactly one Role line in every item section; Variants declarations are not counted
        ("item section: Role line of an item section deleted",
         lambda w: below_heading(w, CH07, SECTION, "- Role:", lambda ln: None),
         [GEN_SAME, ("verify.py", [], 1, [("check 9", N07, ITEM)])]),
        ("item section: Role line of an item section doubled",
         lambda w: below_heading(w, CH07, SECTION, "- Role:", lambda ln: [ln, ln]),
         [GEN_SAME, ("verify.py", [], 1, [("check 9", N07, ITEM)])]),
        ("item section: second Role line below the Layers line of an ALG section",
         lambda w: below_heading(w, CH09, "### ALG-EDF-v1 ", "- Layers:", lambda ln: [ln, ROLE_LINE]),
         [GEN_SAME, ("verify.py", [], 1, [("check 9", N09, "ALG-EDF-v1")])]),
        ("item section: Variants line of an item section doubled",
         lambda w: below_heading(w, CH07, SECTION, "- Variants:", lambda ln: [ln, ln]),
         [GEN_SAME, ("verify.py", [], 0, [])]),
        # the class word follows its value in the clause, with no other backticked value between them
        ("per-value class: class words of two values reversed inside one clause",
         lambda w: w.raw_cell(CH07, "params", CT_BASIS, "Meaning", lambda c: CT_MEANING % (
             "`TOTAL` is experimental, `LON` is standard")),
         [GEN_SAME, ("verify.py", [], 1, [("check 12", N07, "ct_sigma_basis", "LON")])]),
        ("per-value class: class word before its value",
         lambda w: w.raw_cell(CH07, "params", CT_BASIS, "Meaning", lambda c: CT_MEANING % "experimental `LON`"),
         [GEN_SAME, ("verify.py", [], 1, [("check 12", N07, "ct_sigma_basis", "LON")])]),
        ("per-value class: another backticked value between a value and its class word",
         lambda w: w.raw_cell(CH07, "params", CT_BASIS, "Meaning", lambda c: CT_MEANING % (
             "`LON` and `TOTAL` are experimental")),
         [GEN_SAME, ("verify.py", [], 1, [("check 12", N07, "ct_sigma_basis", "LON")])]),
        ("per-value class: two values in one clause, each followed by its own class word",
         lambda w: w.raw_cell(CH07, "params", CT_BASIS, "Meaning", lambda c: CT_MEANING % (
             "`LON` is experimental, `TOTAL` is standard")),
         [GEN_SAME, ("verify.py", [], 0, [])]),
        # the shape of the variant fields tag and tags, in both tools
        ("variant tag that is not a string",
         lambda w: w.owner(EVL, '  name = "AXIS"', '  tag = "A"', "  tag = 5"),
         [("gen.py", ["--check"], 2, [(EVL, lost, "AXIS", "tag")]),
          ("gen.py", ["--check", "--only", "schema"], 2, [(EVL, lost, "AXIS", "tag")]),
          ("verify.py", [], 2, [(EVL, lost, "AXIS", "tag")])]),
        ("variant tags that is a string",
         lambda w: w.owner(GEO, curved, '  tags = ["S", "D"]', '  tags = "S"'),
         [("gen.py", ["--check"], 2, [(GEO, EARTH, "CURVED-SPHERE", "tags")]),
          ("verify.py", [], 2, [(GEO, EARTH, "CURVED-SPHERE", "tags")])]),
        ("variant tags with an element that is not a string",
         lambda w: w.owner(GEO, curved, '  tags = ["S", "D"]', '  tags = ["S", 3]'),
         [("gen.py", ["--check"], 2, [(GEO, EARTH, "CURVED-SPHERE", "tags")]),
          ("verify.py", [], 2, [(GEO, EARTH, "CURVED-SPHERE", "tags")])]),
        # an ACTIVE entry names at least one element in citations or adr
        ("citations and adr: ACTIVE entry with empty citations and adr",
         lambda w: (w.owner(GEO, earth_at, 'adr = ["ADR-0020", "ADR-0404"]', "adr = []"),
                    w.owner(GEO, earth_at, 'citations = ["nima2000wgs84, tab. 3.1", "crouse2015simulating"]',
                            "citations = []")),
         [GEN_SAME, ("verify.py", [], 1, [(GEO, EARTH, "citations")]),
          ("verify.py", ["--only", "owners"], 1, [(GEO, EARTH, "citations")])]),
        ("citations and adr: ACTIVE entry with citations and an empty adr",
         lambda w: w.owner(GEO, earth_at, 'adr = ["ADR-0020", "ADR-0404"]', "adr = []"),
         [GEN_SAME, ("verify.py", [], 0, []), ("verify.py", ["--only", "owners"], 0, [])]),
        ("citations and adr: ACTIVE entry with adr and empty citations",
         lambda w: w.owner(GEO, earth_at, 'citations = ["nima2000wgs84, tab. 3.1", "crouse2015simulating"]',
                           "citations = []"),
         [GEN_SAME, ("verify.py", [], 0, []), ("verify.py", ["--only", "owners"], 0, [])]),
        ("citations and adr: DEFERRED entry with empty citations and adr",
         lambda w: w.owner("registry/arc.toml", 'id = "INF-PERF-v1"', 'adr = ["ADR-0208"]', "adr = []"),
         [GEN_SAME, ("verify.py", [], 0, []), ("verify.py", ["--only", "owners"], 0, [])]),
        # a default does not rest on evidence U and B alone (tag without tags; default_if; class_values)
        ("evidence tag: default_if on the evidence tag U",
         lambda w: w.owner(TGT, at_key(TURN), '  tag = "A"', '  tag = "U"'),
         [("verify.py", ["--only", "owners"], 1, [(TGT, TURN)])]),
        ("evidence tag: class_values default on the evidence tag B",
         lambda w: w.owner(TRK, at_key(A_LAT_GENERIC), '  tag = "P"', '  tag = "B"'),
         [("verify.py", ["--only", "owners"], 1, [(TRK, A_LAT_GENERIC)])]),
        ("evidence tag: parameter without a default on the evidence tags U",
         lambda w: (w.owner(TGT, at_key(RCS_MEAN), '  tags = ["P", "A"]', '  tags = ["U"]'),
                    w.owner(TGT, at_key(RCS_MEAN), '  tag = "A"', '  tag = "U"')),
         [("verify.py", ["--only", "owners"], 0, [])]),
        # a PRM of a deviation list is defined in appendix E (needs docs)
        ("deviation list: unknown PRM in a deviation list",
         lambda w: w.owner(GEO, earth_at, 'deviation = ["PRM-401"]', 'deviation = ["PRM-401", "PRM-998"]'),
         [GEN_SAME, ("verify.py", [], 1, [(GEO, EARTH, "PRM-998")]), ("verify.py", ["--only", "owners"], 0, [])]),
        ("deviation list: PRM of a deviation list named in appendix E only in prose and in a later cell of a row",
         lambda w: (w.owner(GEO, earth_at, 'deviation = ["PRM-401"]', 'deviation = ["PRM-401", "PRM-998"]'),
                    w.append(APP_E, "\nA sentence that names PRM-998.\n\n| Topic | Identifier |\n|---|---|\n"
                                    "| Self-test | PRM-998 |\n")),
         [GEN_SAME, ("verify.py", [], 1, [(GEO, EARTH, "PRM-998")])]),
        ("deviation list: PRM of a deviation list defined in appendix E by its table row only",
         lambda w: w.line(APP_E, PRM_HEADING, lambda ln: ln.replace("PRM-402 ", "", 1)),
         [GEN_SAME, ("verify.py", [], 0, [])]),
        ("deviation list: PRM of a deviation list defined in appendix E by its heading only",
         lambda w: w.line(APP_E, PRM_ROW, lambda ln: None),
         [GEN_SAME, ("verify.py", [], 0, [])]),
        ("deviation list: PRM of a deviation list without its heading and table row in appendix E",
         lambda w: (w.line(APP_E, PRM_HEADING, lambda ln: ln.replace("PRM-402 ", "", 1)),
                    w.line(APP_E, PRM_ROW, lambda ln: None)),
         [GEN_SAME, ("verify.py", [], 1, [(GEO, FOV, "PRM-402")]), ("verify.py", ["--only", "owners"], 0, [])]),
        # the syntax of a PRM is judged before any lookup in appendix E, which needs docs
        ("deviation list: PRM of a deviation list that is not of the form PRM-<digits>",
         lambda w: w.owner(GEO, earth_at, 'deviation = ["PRM-401"]', 'deviation = ["PRM-401", "PRM-40x"]'),
         [GEN_SAME, ("verify.py", [], 1, [(GEO, EARTH, "deviation", "PRM-40x", "PRM-<digits>")],
                     [("E_source_deviations.md", "PRM-40x")]),
          ("verify.py", ["--only", "owners"], 0, [])]),
        # an option that verify.py does not define is a usage error
        ("verify.py options: unknown option", lambda w: None,
         [("verify.py", ["--no-such-option"], 2, [("--no-such-option",)])]),
    ]
    jobs += [runs_job(*c) for c in cases]

    def unlisted_condition(w):
        # a key with a condition needs no row in the condition table
        case = "condition table: key with a condition and no row in the condition table"
        w.owner(STRUCT, at_path("meta.format_version"), 'range = ""\n',
                'range = ""\nrequired_if = "declared meta.title"\n')
        regenerate(w, case)
        w.expect(case, "gen.py", ["--check"], 0)
        w.expect(case, "verify.py", [], 0, absent=[("check 10", "meta.format_version")])
        w.restore()

    def schema_shapes(w):
        # a committed schema that cannot be read as generated output is a difference, never an internal error
        committed = w.read(SCHEMA_REL)
        for what, data, reason in SCHEMA_SHAPES:
            case = "committed schema not in the generated form: %s" % what
            w.write(SCHEMA_REL, data)
            want = [(SCHEMA_REL, UNREADABLE, reason)]
            procs = [w.start("gen.py", ["--check"]), w.start("gen.py", ["--check", "--only", "schema"]),
                     w.start("verify.py", []), w.start("verify.py", ["--only", "owners"])]
            w.expect(case, "gen.py", ["--check"], 1, names=want, proc=procs[0])
            w.expect(case, "gen.py", ["--check", "--only", "schema"], 1, names=want, proc=procs[1])
            # the committed file is output, so the verifier reports a difference too, never an input error
            w.expect(case, "verify.py", [], 1, names=want, proc=procs[2])
            w.expect(case, "verify.py", ["--only", "owners"], 1, names=want, proc=procs[3])
            code, out, err = w.tool("gen.py")
            w.check(case, code == 0 and out.split() == ["wrote", SCHEMA_REL] and w.read(SCHEMA_REL) == committed,
                    "gen.py exit %d, wrote %s; the committed schema is written again" % (code, out.split()[1:]))
            w.restore()

    def variant_tag_write(w):
        # the generator refuses the variant tag before it writes anything
        case = "variant tag that is not a string"
        w.owner(EVL, '  name = "AXIS"', '  tag = "A"', "  tag = 5")
        before, names = w.hashes(), w.listing()
        w.expect(case, "gen.py", [], 2, names=[(EVL, lost, "AXIS", "tag")])
        w.check(case, w.hashes() == before and w.listing() == names, "gen.py wrote nothing")
        w.restore()

    def default_evidence(w):
        # a parameter with a default whose tags lie within U and B, also after the documents follow it
        for tags in ('["U"]', '["U", "B"]', '["B", "U"]'):
            case = "evidence tag: default on the evidence tags %s" % tags
            w.owner(TRK, at_key(N_INIT), '  tags = ["U", "A"]', "  tags = %s" % tags)
            w.expect(case, "verify.py", ["--only", "owners"], 1, names=[(TRK, N_INIT)])
            regenerate(w, case)
            w.expect(case + ", documents regenerated", "gen.py", ["--check"], 0)
            w.expect(case + ", documents regenerated", "verify.py", [], 1, names=[(TRK, N_INIT)])
            w.restore()
        case = 'evidence tag: default on the evidence tags ["U", "A"]'
        w.owner(TRK, at_key(KEY), '  tag = "A"\n', '  tag = "U"\n  tags = ["U", "A"]\n')
        w.expect(case, "verify.py", ["--only", "owners"], 0)
        regenerate(w, case)
        w.expect(case + ", documents regenerated", "verify.py", [], 0)
        w.restore()

    def relative_names(w):
        # gen.py names the files of the tree by their relative paths with forward slashes
        native, forward = w.copy, w.copy.replace(os.sep, "/")
        edits = [(GEO, lambda: w.append(GEO, "\nx = = 1\n")), (STRUCT, lambda: w.append(STRUCT, "\nx = = 1\n")),
                 (CH07, lambda: w.write(CH07, w.read(CH07) + b"\xff\n"))]
        for rel, edit in edits:
            case = "messages: gen.py names %s by its path in the tree" % rel
            edit()
            for args in ([], ["--check"]):
                _, out, err = w.expect(case, "gen.py", args, 2, names=[(rel,)])
                text = out + "\n" + err
                w.check(case, native not in text and forward not in text, "gen.py %s names no file by its path "
                        "in the work folder" % (" ".join(args) or "(no option)"))
            w.restore()

    def verify_imports(w):
        # verify.py uses no code of the generator
        case = "verify.py imports only standard modules"
        names, other = set(), []
        for node in ast.walk(ast.parse(w.read("tools/registry/verify.py").decode("utf-8"))):
            if isinstance(node, ast.Import):
                names.update(a.name.split(".")[0] for a in node.names)
            elif isinstance(node, ast.ImportFrom):
                names.add("." if node.level else (node.module or "").split(".")[0])
            elif isinstance(node, ast.Name) and node.id == "__import__":
                other.append("__import__")
            elif isinstance(node, ast.Attribute) and node.attr == "path" and isinstance(node.value, ast.Name) \
                    and node.value.id == "sys":
                other.append("sys.path")
        w.check(case, names <= ALLOWED_IMPORTS, "verify.py imports %s; allowed: %s"
                % (", ".join(sorted(names)), ", ".join(sorted(ALLOWED_IMPORTS))))
        w.check(case, not other, "verify.py neither loads a module by name nor uses sys.path (%s)"
                % (", ".join(sorted(set(other))) or "none"))

    return jobs + [unlisted_condition, schema_shapes, variant_tag_write, default_evidence, relative_names,
                   verify_imports]


# ------------------------------------------ negative cases by rule area: tables, references, owner values

DM = "ALG-DM-v1"
QRAM = "ALG-QRAM-v1"
BLAIR6 = "MDL-TGT-BLAIR6-v1"
DWELL = "radar.dwell_time_us"
DWELL_ROW = "| `%s` |" % DWELL
WCET_BASIS = "alg.qram.wcet_basis"
SEG_X0 = "target.segments.x0_m"
ITEM_AT, EARTH_AT, BLAIR6_AT, QRAM_AT = ('id = "%s"' % x for x in (ITEM, EARTH, BLAIR6, QRAM))
PRESET_ROW = "| `target.preset` | `required_if`, element | `key kind = BLAIR-PRESET` |"
ARC_ROW = "| `target.arc.slant_range_m`, `alt_m`, `speed_mps` |"
ALG_ROW = "| ACTIVE ALG items |"
GNN_FROM = "Variants: default `GNN` and"
LON_FROM = "`LON` is experimental"
VARIANT_HEADER = "| Variant | Source | Difference | Default |"
TV030 = "**TV-RRM-030 "

# Owner strings of the other machine cells, each with a line-break tag, a backtick, a line feed or a carriage
# return (written as TOML escapes): the fields of refused_string().
MACHINE_STRINGS = [
    ("role", TGT, BLAIR6_AT, 'role = "WORLD"', 'role = "WORLD<br>note"', BLAIR6),
    ("role", TGT, BLAIR6_AT, 'role = "WORLD"', 'role = "WORLD\\n"', BLAIR6),
    ("result_impact", TGT, BLAIR6_AT, 'result_impact = "RESULT"', 'result_impact = "RES`ULT"', BLAIR6),
    ("result_impact", TGT, BLAIR6_AT, 'result_impact = "RESULT"', 'result_impact = "RESULT\\r"', BLAIR6),
    ("status", TRK, ITEM_AT, 'status = "ACTIVE"', 'status = "ACTIVE<BR>"', ITEM),
    ("status", TRK, ITEM_AT, 'status = "ACTIVE"', 'status = "ACTIVE\\n"', ITEM),
    ("default_variant", TRK, ITEM_AT, 'default_variant = "GNN"', 'default_variant = "`GNN`"', ITEM),
    ("default_variant", TRK, ITEM_AT, 'default_variant = "GNN"', 'default_variant = "GNN\\r"', ITEM),
    ("variant name", TRK, '  name = "IPDA-PDA"', 'name = "IPDA-PDA"', 'name = "IPDA`PDA"', ITEM),
    ("variant name", TRK, '  name = "IPDA-PDA"', 'name = "IPDA-PDA"', 'name = "IPDA-PDA<br>"', ITEM),
    ("variant name", TRK, '  name = "IPDA-PDA"', 'name = "IPDA-PDA"', 'name = "IPDA-PDA\\n"', ITEM),
    ("layer", TRK, at_key(KEY), '  layer = "REFERENCE"', '  layer = "REFERENCE<br>"', KEY),
    ("layer", TRK, at_key(KEY), '  layer = "REFERENCE"', '  layer = "REFERENCE\\n"', KEY),
    ("doc", TRK, at_key(KEY), '  doc = "CH07"', '  doc = "CH07`"', KEY),
    ("doc", TRK, at_key(KEY), '  doc = "CH07"', '  doc = "CH07\\r"', KEY),
    ("item", TRK, at_key(KEY), '  item = ["%s"]' % ITEM, '  item = ["%s", "%s<br>"]' % (ITEM, GATE), KEY),
    ("item", TRK, at_key(KEY), '  item = ["%s"]' % ITEM, '  item = ["%s", "`%s`"]' % (ITEM, GATE), KEY),
    ("layers of an ALG entry", ALG, QRAM_AT, 'layers = ["L1", "L2", "L3"]', 'layers = ["L1", "L2", "L3<br>"]', QRAM),
    ("layers of an ALG entry", ALG, QRAM_AT, 'layers = ["L1", "L2", "L3"]', 'layers = ["L1", "L2", "`L3`"]', QRAM),
    ("layers of an ALG entry", ALG, QRAM_AT, 'layers = ["L1", "L2", "L3"]', 'layers = ["L1", "L2", "L3\\n"]', QRAM),
    ("required_if", STRUCT, at_path("target.arc.slant_range_m"), 'required_if = "key kind = AIRCRAFT-ARC"',
     'required_if = "key kind = AIRCRAFT-ARC\\n"', "target.arc.slant_range_m"),
    ("range", TRK, at_key(KEY), '  range = "(0, 1]"', '  range = "(0, 1]\\r"', KEY),
    ("default", STRUCT, at_path("meta.title"), 'default = ""', 'default = "a\\nb"', "meta.title"),
    ("default", STRUCT, at_path("meta.title"), 'default = ""', 'default = "a\\rb"', "meta.title"),
    ("used_if of an entry", TGT, BLAIR6_AT, 'used_if = "kind BLAIR-PRESET"', 'used_if = "kind BLAIR-PRESET\\n"',
     BLAIR6),
    ("class of a class_values element", TRK, at_key(A_LAT_GENERIC), '{ class = "aircraft",',
     '{ class = "aircraft\\r",', A_LAT_GENERIC),
    ("default_if when", STRUCT, at_path("target.cue_pd"), '"key cue_range_rule = PD-LEVEL"',
     '"key cue_range_rule = PD-LEVEL\\n"', "target.cue_pd"),
    ("type", STRUCT, at_path("target.arc.direction"), 'type = "enum{CW, CCW}"', 'type = "enum{CW,\\nCCW}"',
     "target.arc.direction"),
]


def swap(old, new):
    """A cell function that replaces `old`, which the cell must hold exactly once."""
    def func(cell):
        if cell.count(old) != 1:
            raise SetupError("the cell %r holds %r %d times, one is needed" % (cell.strip()[:40], old, cell.count(old)))
        return cell.replace(old, new)
    return func


def empty_table(w, rel, kind, arg=None):
    """Delete every row of the one table of a file under registry:<kind> [arg]; marker and header stay."""
    d = w.doc(rel)
    tables = [t for t in d.tables if t.kind == kind and (arg is None or t.arg == arg) and t.rows]
    if len(tables) != 1:
        raise SetupError("%s holds %d tables with rows under registry:%s, one is needed"
                         % (rel, len(tables), kind + (" " + arg if arg else "")))
    del d.lines[tables[0].rows[0]:tables[0].rows[-1] + 1]
    w.write(rel, d.data())


def after_table(w, rel, kind, ident, new):
    """Insert the lines `new` directly below the last row of the table that holds the row of `ident`."""
    d = w.doc(rel)
    t, _ = d.find(kind, ident)
    d.lines[t.rows[-1] + 1:t.rows[-1] + 1] = new
    w.write(rel, d.data())


def move_paramdecl(w):
    """Move both TV-RRM-031 tables of CH08, unchanged and in their order, to just above the TV-RRM-030 line."""
    lines = w.read(CH08).decode("utf-8").split("\n")
    first = [i for i, ln in enumerate(lines) if ln.startswith("| Registry key | `key` |")]
    last = [i for i, ln in enumerate(lines) if ln.startswith("> | `%s` |" % WCET_BASIS)]
    at = [i for i, ln in enumerate(lines) if ln.startswith(TV030)]
    if len(first) != 1 or len(last) != 1 or len(at) != 1 or not at[0] < first[0] < last[0]:
        raise SetupError("%s: the TV-RRM-031 tables were not found below the TV-RRM-030 line" % CH08)
    block = lines[first[0]:last[0] + 1]
    del lines[first[0]:last[0] + 1]
    lines[at[0]:at[0]] = block + [""]
    w.write(CH08, "\n".join(lines).encode("utf-8"))


def second_block(lines, o, c):
    lines[c + 1:c + 1] = ["", "```json", "{}", "```"]


def overview_copy(w):
    """Replace the CH05 overview row of MDL-TGT-AIRSEG-v1 by a copy of the row above it."""
    lines = w.read(CH05).decode("utf-8").split("\n")
    src = [i for i, ln in enumerate(lines) if ln.startswith("| MDL-TGT-TRUTHGRID-v1 |")]
    dst = [i for i, ln in enumerate(lines) if ln.startswith("| MDL-TGT-AIRSEG-v1 |")]
    if len(src) != 1 or len(dst) != 1 or dst[0] != src[0] + 1:
        raise SetupError("%s: the overview rows of MDL-TGT-TRUTHGRID-v1 and MDL-TGT-AIRSEG-v1 were not found" % CH05)
    lines[dst[0]] = lines[src[0]]
    w.write(CH05, "\n".join(lines).encode("utf-8"))


def refused_by_both(names):
    """Runs of an owner input error: exit 2 of both tools, with and without the documents."""
    return [("gen.py", ["--check"], 2, names), ("gen.py", ["--check", "--only", "schema"], 2, names),
            ("verify.py", [], 2, names), ("verify.py", ["--only", "owners"], 2, names)]


def owner_references():
    def adr_9999(w):
        w.owner(TRK, ITEM_AT, 'adr = ["ADR-0029"]', 'adr = ["ADR-0029", "ADR-9999"]')

    def eq_999(w):
        w.owner(TRK, ITEM_AT, '"EQ-07-028"]', '"EQ-07-028", "EQ-07-999"]')

    def prm_998(w):
        w.owner(GEO, EARTH_AT, 'deviation = ["PRM-401"]', 'deviation = ["PRM-401", "PRM-998"]')

    def evidence(citations, adr):
        return lambda w: (w.owner(GEO, EARTH_AT, 'adr = ["ADR-0020", "ADR-0404"]', "adr = %s" % adr),
                          w.owner(GEO, EARTH_AT, 'citations = ["nima2000wgs84, tab. 3.1", "crouse2015simulating"]',
                                  "citations = %s" % citations))

    def ct_meaning(text):
        return lambda w: w.raw_cell(CH07, "params", CT_BASIS, "Meaning", swap(LON_FROM, text))

    def gnn_line(text):
        return lambda w: w.after_heading(CH07, SECTION, GNN_FROM, text)

    same = (0, [])
    check9 = (1, [("check 9", N07, ITEM)])
    check12 = (1, [("check 12", N07, "ct_sigma_basis", "LON")])
    cases = [
        # the Key cell is a list of backticked keys and nothing else; a managed table has a row
        ("managed table: Key cell with a key and trailing text",
         lambda w: w.raw_cell(CH00, "params", DWELL, "Key", lambda c: " `%s` and radar.pt_w " % DWELL),
         (2, [(N00, DWELL, "Key cell")]), (2, [(N00, DWELL, "Key cell")])),
        ("managed table: Key cell with leading text",
         lambda w: w.raw_cell(CH00, "params", DWELL, "Key", lambda c: " see `%s` " % DWELL),
         (2, [(N00, DWELL, "Key cell")]), (2, [(N00, DWELL, "Key cell")])),
        ("managed table: Key cell with keys joined by 'and'",
         lambda w: w.raw_cell(CH05, "params", SEG_X0, "Key", swap("`, `", "` and `")),
         (2, [(N05, SEG_X0, "Key cell")]), (2, [(N05, SEG_X0, "Key cell")])),
        ("managed table: Key cell with keys separated by a semicolon",
         lambda w: w.raw_cell(CH05, "params", SEG_X0, "Key", swap("`, `", "`; `")),
         (2, [(N05, SEG_X0, "Key cell")]), (2, [(N05, SEG_X0, "Key cell")])),
        ("managed table: parameter table with a header and no row",
         lambda w: w.line(CH00, DWELL_ROW, lambda ln: None),
         (2, [(N00, "header and no row")]), (2, [(N00, "header and no row")])),
        ("managed table: used_if table with a header and no row", lambda w: empty_table(w, INDEX, "used-if"),
         (2, [(N_IDX, "header and no row")]), (2, [(N_IDX, "header and no row")])),
        ("managed table: key index with a header and no row is a difference",
         lambda w: empty_table(w, CH10, "key-index"),
         (1, [(N10,)]), (1, [(N10,)])),
        ("managed table: item table with a header and no row is a difference",
         lambda w: empty_table(w, INDEX, "items", "GEO"),
         (1, [(N_IDX,)]), (1, [(N_IDX,)])),
        ("managed table: count table with a header and no row is a difference",
         lambda w: empty_table(w, INDEX, "counts", "status"),
         (1, [(N_IDX,)]), (1, [(N_IDX,)])),
        # a row detached from a marked table by a blank line
        ("table row: row detached by a blank line, without its opening pipe and with a changed default, CH00",
         lambda w: w.line(CH00, DWELL_ROW, lambda ln: ["", dwell_row(ln)]),
         (2, [(N00,)]), (2, [(N00, "header and no row"), (N00, "detached", DWELL)], [], True)),
        ("table row: row of a quoted table detached by a quoted blank line",
         lambda w: w.line(CH09, K1_ROW, lambda ln: [">", ln]),
         (2, [(N09, "detached")]), (2, [(N09, "detached")])),
        ("table row: line with two pipes after the blank line below a table",
         lambda w: after_table(w, CH07, "params", KEY, ["", "`%s` | 0.6 | REFERENCE" % KEY]),
         (2, [(N07, "detached")]), (2, [(N07, "detached")])),
        ("table row: line that ends with a pipe after the blank line below a table",
         lambda w: after_table(w, CH07, "params", KEY, ["", "`%s` 0.6 |" % KEY]),
         (2, [(N07, "detached")]), (2, [(N07, "detached")])),
        ("table row: line that starts with a pipe after the blank line below a table",
         lambda w: after_table(w, CH07, "params", KEY, ["", "| `%s` 0.6" % KEY]),
         (2, [(N07, "detached")]), (2, [(N07, "detached")])),
        ("table row: table that follows a marked table after a blank line",
         lambda w: after_table(w, CH00, "params", DWELL, ["", "| Name | Value |", "|---|---|", "| a | b |"]),
         same, same),
        ("table row: sentence with one pipe after the blank line below a table",
         lambda w: after_table(w, CH00, "params", DWELL, ["", "A sentence with one | character."]), same, same),
        # a condition row states every condition field of the owner, and each key has one row
        ("condition table: condition row that denies the owner's required_if",
         lambda w: w.line(CH10, PRESET_ROW, lambda ln: "| `target.preset` | No `default` | Never required. |"),
         same, (1, [("DIFF", N10, "check 10", "target.preset", "required_if")])),
        ("condition table: condition row that denies the field the owner has",
         lambda w: w.in_line(CH10, "| `target.cue_range_m` | `required_if`", "| `required_if`, element |",
                             "| No `required_if` |"),
         same, (1, [("DIFF", N10, "check 10", "target.cue_range_m", "required_if")])),
        ("condition table: condition row that denies the owner's optional",
         lambda w: w.in_line(CH10, COND_AXIS, "| `optional = true` |", "| Not `optional` |"),
         same, (1, [("DIFF", N10, "check 10", "evaluation.cap.axis", "optional")])),
        ("condition table: collective row of the ACTIVE ALG items deleted",
         lambda w: w.line(CH10, ALG_ROW, lambda ln: None),
         same, (1, [("DIFF", N10, "check 10", "ACTIVE ALG items", "no collective row")])),
        ("condition table: collective row of the ACTIVE ALG items doubled",
         lambda w: w.line(CH10, ALG_ROW, lambda ln: [ln, ln]),
         same, (1, [("DIFF", N10, "check 10", "ACTIVE ALG items", "second")])),
        ("condition table: second row for a key of the condition table",
         lambda w: w.line(CH10, PRESET_ROW, lambda ln: [ln, ln]),
         same, (1, [("DIFF", N10, "check 10", "target.preset", "second row")])),
        ("condition table: second row for a key of a shared condition row",
         lambda w: w.line(CH10, ARC_ROW, lambda ln: [
             ln, "| `target.arc.alt_m` | `required_if`, element | `key kind = AIRCRAFT-ARC` |"]),
         same, (1, [("DIFF", N10, "check 10", "target.arc.alt_m", "second row")])),
        ("condition table: optional added to a key whose condition row denies every field, owner",
         lambda w: w.owner(STRUCT, at_path("target.name"), 'range = ""\n', 'range = ""\noptional = true\n'),
         (1, [(N10, "target.name", "Default")]), (1, [("DIFF", N10, "check 10", "target.name", "optional", STRUCT)])),
        # overview rows name each entry of the chapter once; a negation breaks a declaration
        ("overview table: overview row replaced by a copy of the row above it", overview_copy,
         same, (1, [(N05, "MDL-TGT-TRUTHGRID-v1"), (N05, "MDL-TGT-AIRSEG-v1")], [], True)),
        ("overview table: overview row deleted", lambda w: w.line(CH05, "| %s |" % RCSCORR, lambda ln: None),
         same, (1, [(N05, RCSCORR)])),
        ("overview table: overview row for an entry of another chapter",
         lambda w: w.line(CH05, "| %s |" % RCSCORR, lambda ln: [
             ln, "| %s | Association | CONTROL | RESULT | ACTIVE | `GNN` | 7.6 |" % ITEM]),
         same, (1, [(N05, ITEM)])),
        ("item section: Variants line that negates the default with 'not'",
         gnn_line("Variants: `GNN` is not the default and"), same, check9),
        ("item section: Variants line that negates the default with n't",
         gnn_line("Variants: `GNN` isn't the default and"), same, check9),
        ("item section: Variants line that negates the default with 'never'",
         gnn_line("Variants: `GNN` is never the default and"), same, check9),
        ("item section: Variants line that negates the default with 'no'",
         gnn_line("Variants: `GNN`, no default, and"), same, check9),
        ("item section: Variants line that names the variant before the word default",
         gnn_line("Variants: `GNN` is the default and"), same, same),
        ("per-value class: class word negated with 'not'", ct_meaning("`LON` is not experimental"), same, check12),
        ("per-value class: class word negated with n't", ct_meaning("`LON` isn't experimental"), same, check12),
        ("per-value class: class word negated with 'never'", ct_meaning("`LON` is never experimental"), same, check12),
        ("per-value class: negation after the class word", ct_meaning("`LON` is experimental and is not the default"),
         same, same),
        # a reference resolves only at a defining place
        ("references: decision record named only in an HTML comment of appendix D",
         lambda w: (adr_9999(w), w.append(APP_D, "\n<!-- ADR-9999 -->\n")), same, (1, [(TRK, ITEM, "ADR-9999")])),
        ("references: decision record in a heading of appendix D that does not begin with it",
         lambda w: (adr_9999(w), w.append(APP_D, "\n### Why ADR-9999 was withdrawn\n")),
         same, (1, [(TRK, ITEM, "ADR-9999")])),
        ("references: decision record named in prose of appendix D",
         lambda w: (adr_9999(w), w.append(APP_D, "\nThe record ADR-9999 is planned.\n")),
         same, (1, [(TRK, ITEM, "ADR-9999")])),
        ("references: decision record heading in a chapter, not in appendix D",
         lambda w: (adr_9999(w), w.append(CH07, "\n### ADR-9999 Self-test record\n")),
         same, (1, [(TRK, ITEM, "ADR-9999")])),
        ("references: decision record with its own heading in appendix D",
         lambda w: (adr_9999(w), w.append(APP_D, "\n### ADR-9999 Self-test record\n")), same, same),
        ("references: equation named only in a comment of several lines",
         lambda w: (eq_999(w), w.append(CH07, "\n<!--\nEQ-07-999\n-->\n")), same, (1, [(TRK, ITEM, "EQ-07-999")])),
        ("references: equation named only in a comment inside a line",
         lambda w: (eq_999(w), w.append(CH07, "\nText <!-- EQ-07-999 --> text.\n")),
         same, (1, [(TRK, ITEM, "EQ-07-999")])),
        ("references: equation named in prose",
         lambda w: (eq_999(w), w.append(CH07, "\nA sentence that names EQ-07-999.\n")),
         same, same),
        ("references: equation named after a closed comment of the same line",
         lambda w: (eq_999(w), w.append(CH07, "\n<!-- note --> EQ-07-999 is named here.\n")), same, same),
        ("references: test vector named only in an HTML comment",
         lambda w: (w.owner(TRK, ITEM_AT, '"TV-TRK-028"]', '"TV-TRK-028", "TV-TRK-999"]'),
                    w.append(CH07, "\n<!-- TV-TRK-999 -->\n")),
         same, (1, [(TRK, ITEM, "TV-TRK-999")])),
        ("references: deviation in a heading of appendix E that does not begin with it",
         lambda w: (prm_998(w), w.append(APP_E, "\n#### Why PRM-998 was withdrawn\n")),
         same, (1, [(GEO, EARTH, "PRM-998")])),
        ("references: deviation named only in an HTML comment of appendix E",
         lambda w: (prm_998(w), w.append(APP_E, "\n<!-- PRM-998 -->\n")), same, (1, [(GEO, EARTH, "PRM-998")])),
        ("references: deviation with its own heading in appendix E",
         lambda w: (prm_998(w), w.append(APP_E, "\n#### PRM-998 Self-test deviation\n")), same, same),
        ("references: deviation defined by the whole first cell of a table row, in backticks",
         lambda w: (prm_998(w), w.append(APP_E, "\n| PRM | Topic |\n|---|---|\n| `PRM-998` | Self-test |\n")),
         same, same),
        # the ParamDecl tables belong to the definition of TV-RRM-031; one json block per section
        ("ParamDecl table: both ParamDecl tables moved above the definition of TV-RRM-030", move_paramdecl,
         same, (2, [(N08, "TV-RRM-031")])),
        ("manifest block: second json block in the section of the run manifest schema",
         lambda w: json_block(w, CH12, RUN_HEADING, second_block), same, (2, [(N12, "json")])),
        ("manifest block: second json block in the section of the campaign manifest schema",
         lambda w: json_block(w, CH12, CAMPAIGN_HEADING, second_block), same, (2, [(N12, "json")])),
        # a number of a committed schema that cannot be converted is a difference
        ("committed schema: integer of 5000 digits in the committed schema",
         lambda w: w.owner(SCHEMA_REL, 'path = "%s"' % KEY, "default = 0.5", "default = " + "1" * 5000),
         (1, [(SCHEMA_REL,)]), (1, [(SCHEMA_REL,)])),
        # legitimate edits that both tools accept
        ("accepted edit: two blank lines between a Variants line and its variant table",
         lambda w: w.line(CH04, VARIANT_HEADER, lambda ln: ["", ln], 0, 4), same, same),
        ("accepted edit: three blank lines between a Variants line and its variant table",
         lambda w: w.line(CH04, VARIANT_HEADER, lambda ln: ["", "", ln], 0, 4), same, same),
        ("accepted edit: variant table below blank lines that marks no default",
         lambda w: (w.line(CH04, VARIANT_HEADER, lambda ln: ["", ln], 0, 4),
                    w.in_line(CH04, "| `WGS84` |", "| Default (only variant) |", "| Only variant |")),
         same, (1, [("check 9", N04, "MDL-GEO-FRAMES-v1", "default variant")])),
        ("accepted edit: field assignment without spaces in a condition row",
         lambda w: w.in_line(CH10, COND_AXIS, "`optional = true`", "`optional=true`"), same, same),
        ("accepted edit: field assignment without spaces in a condition row with default_if",
         lambda w: w.in_line(CH10, COND_PD, "`optional = true`", "`optional=true`"), same, same),
        ("accepted edit: field assignment with wider spaces in a condition row",
         lambda w: w.in_line(CH10, COND_AXIS, "`optional = true`", "`optional  =  true`"), same, same),
        ("accepted edit: field assignment without spaces and with a value that is not the owner's",
         lambda w: w.in_line(CH10, COND_AXIS, "`optional = true`", "`optional=false`"),
         same, (1, [("DIFF", N10, "check 10", "evaluation.cap.axis", "optional")])),
        ("accepted edit: class word after a parenthesis with e.g.",
         ct_meaning("`LON` (e.g. for this class) is experimental"), same, same),
        ("accepted edit: class word after a parenthesis with i.e.",
         ct_meaning("`LON` (i.e. the longitudinal basis) is experimental"), same, same),
        ("accepted edit: class word after a parenthesis that holds a semicolon",
         ct_meaning("`LON` (along track; EQ-07-016) is experimental"), same, same),
        ("accepted edit: class word after e.g. outside parentheses",
         ct_meaning("`LON`, e.g. for this class, is experimental"), same, same),
        ("accepted edit: class word in the sentence after the value",
         ct_meaning("`LON` is used here. It is experimental"),
         same, check12),
        ("accepted edit: path of a code array that holds a test identifier",
         lambda w: w.owner(GEO, EARTH_AT, 'code = ["include/pharos/geo.hpp",',
                           'code = ["tests/fixtures/TST-ARC-013-replay.json", "include/pharos/geo.hpp",'), same, same),
        ("accepted edit: path of a code array that holds an equation identifier",
         lambda w: w.owner(GEO, EARTH_AT, 'code = ["include/pharos/geo.hpp",',
                           'code = ["src/core/geo/EQ-04-999.cpp", "include/pharos/geo.hpp",'), same, same),
        ("accepted edit: test vector identifier in a text field of an entry",
         lambda w: w.owner(GEO, EARTH_AT, 'approx = "The table of CH04 4.2.5.', 'approx = "The table of CH04 4.2.5 '
                           'and TV-GEO-999.'), same, same),
    ]
    a_lat_at = at_key(A_LAT_GENERIC)
    a_lat_old = '{ class = "aircraft", default = 68.64655,'
    variant_at = '  name = "INVERSE-DEADLINE"'
    runs = [
        # a class_values element holds class, range and an optional default, nothing else
        ("class_values element: default_if inside a class_values element",
         lambda w: w.owner(TRK, a_lat_at, a_lat_old, '{ class = "aircraft", default_if = [{ when = "always", '
                           'value = 68.0 }], default = 68.64655,'),
         refused_by_both([(TRK, A_LAT_GENERIC, "default_if")])),
        ("class_values element without range",
         lambda w: w.owner(TRK, a_lat_at, '{ class = "aircraft", default = 68.64655, range = "(0, 200]" }',
                           '{ class = "aircraft", default = 68.64655 }'),
         refused_by_both([(TRK, A_LAT_GENERIC, "range")])),
        ("class_values element with a member that is no field of it",
         lambda w: w.owner(TRK, a_lat_at, a_lat_old, '{ class = "aircraft", optional = true, default = 68.64655,'),
         refused_by_both([(TRK, A_LAT_GENERIC, "optional")])),
        # the vocabulary and the presence of the scalar tag; elements of citations and adr that count
        ("evidence tag: scalar tag of a variant outside U, B, A, D, S, P",
         lambda w: w.owner(ALG, variant_at, '  tag = "A"', '  tag = "X"'),
         refused_by_both([(ALG, DM, "INVERSE-DEADLINE", "tag", "evidence tags")])),
        ("evidence tag: scalar tag of a variant in lower case",
         lambda w: w.owner(ALG, variant_at, '  tag = "A"', '  tag = "a"'),
         refused_by_both([(ALG, DM, "INVERSE-DEADLINE", "tag", "evidence tags")])),
        ("evidence tag: variant without tag",
         lambda w: w.owner(ALG, variant_at, '  tag = "A"\n', ""),
         refused_by_both([(ALG, DM, "INVERSE-DEADLINE", "no tag")])),
        ("evidence tag: scalar tag of a parameter outside U, B, A, D, S, P",
         lambda w: w.owner(TRK, at_key(KEY), '  tag = "A"', '  tag = "X"'),
         refused_by_both([(TRK, KEY, "tag", "evidence tags")])),
        ("evidence tag: scalar tag outside U, B, A, D, S, P of a parameter with tags",
         lambda w: w.owner(TGT, at_key(RCS_MEAN), '  tag = "A"', '  tag = "Q"'),
         refused_by_both([(TGT, RCS_MEAN, "tag", "evidence tags")])),
        ("evidence tag: parameter with a default and neither tag nor tags",
         lambda w: w.owner(TRK, at_key(N_INIT), '  tag = "U"\n  tags = ["U", "A"]\n', ""),
         refused_by_both([(TRK, N_INIT, "no tag")])),
        ("evidence tag: parameter with default_if and without tag",
         lambda w: w.owner(TGT, at_key(TURN), '  tag = "A"\n', ""), refused_by_both([(TGT, TURN, "no tag")])),
        ("citations and adr: ACTIVE entry whose only citation is blank", evidence('[" "]', "[]"),
         [GEN_SAME, ("verify.py", [], 1, [(GEO, EARTH, "citations", "no valid element")]),
          ("verify.py", ["--only", "owners"], 1, [(GEO, EARTH, "citations", "no valid element")])]),
        ("citations and adr: ACTIVE entry whose only adr element is blank", evidence("[]", '[""]'),
         [GEN_SAME, ("verify.py", [], 1, [(GEO, EARTH, "adr", "no valid element")]),
          ("verify.py", ["--only", "owners"], 1, [(GEO, EARTH, "adr", "no valid element")])]),
        ("citations and adr: ACTIVE entry whose only adr element is not ADR-<digits>",
         evidence("[]", '["see ADR-0404"]'),
         [GEN_SAME, ("verify.py", [], 1, [(GEO, EARTH, "adr", "no valid element")]),
          ("verify.py", ["--only", "owners"], 1, [(GEO, EARTH, "adr", "no valid element")])]),
        ("citations and adr: adr element that is not ADR-<digits> beside valid elements",
         lambda w: w.owner(GEO, EARTH_AT, 'adr = ["ADR-0020", "ADR-0404"]', 'adr = ["ADR-0020", "ADR 0404"]'),
         [GEN_SAME, ("verify.py", ["--only", "owners"], 1, [(GEO, EARTH, "ADR 0404", "ADR-<digits>")])]),
        # an owner integer outside the signed 64-bit range is an input error that names file and key
        ("owner integer of 310 digits as a float64 default",
         lambda w: w.owner(ALG, at_key("alg.qram.k1"), "  default = 0.6", "  default = " + "9" * 310),
         refused_by_both([(ALG, "alg.qram.k1", "64-bit")])),
        ("owner integer of 5000 digits as a float64 default",
         lambda w: w.owner(ALG, at_key("alg.qram.k1"), "  default = 0.6", "  default = " + "1" * 5000),
         refused_by_both([(ALG, "alg.qram.k1", "64-bit")])),
        ("owner integer one above the signed 64-bit range, structure key",
         lambda w: w.owner(STRUCT, at_path("campaign.run_index_base"), "default = 0", "default = 9223372036854775808"),
         refused_by_both([(STRUCT, "campaign.run_index_base", "64-bit")])),
        ("owner integer one below the signed 64-bit range, structure key",
         lambda w: w.owner(STRUCT, at_path("campaign.run_index_base"), "default = 0", "default = -9223372036854775809"),
         refused_by_both([(STRUCT, "campaign.run_index_base", "64-bit")])),
        ("owner integer of 400 digits in a class_values element",
         lambda w: w.owner(TRK, a_lat_at, a_lat_old, '{ class = "aircraft", default = %s,' % ("4" * 400)),
         refused_by_both([(TRK, A_LAT_GENERIC, "64-bit")])),
        ("owner integer of 30 digits as a default_if value",
         lambda w: w.owner(TGT, at_key(TURN), "value = 20.0 }", "value = %s }" % ("9" * 30)),
         refused_by_both([(TGT, TURN, "64-bit")])),
    ]
    jobs = case_jobs(cases) + [runs_job(*c) for c in runs]
    jobs += [refused_string(*c) for c in MACHINE_STRINGS]

    def class_without_default(w):
        # an element without default leaves its class without a default; the base default is not inherited
        case = "class_values element without default"
        w.owner(TRK, at_key(CT_GENERIC), '  range = ""\n', '  range = ""\n  class_values = [{ class = "aircraft", '
                'range = "" }]\n')
        procs = [w.start("gen.py", ["--check"]), w.start("verify.py", [])]
        w.expect(case, "gen.py", ["--check"], 1, names=[(N07, CT_BASIS, "Default"), (N10, CT_GENERIC, "Default"),
                                                       (SCHEMA_REL, "ct_sigma_basis")], proc=procs[0])
        # the plain cell of the key index is no generated form for a key with a visible class element (exit 2)
        w.expect(case, "verify.py", [], 2, names=[(N07, CT_BASIS, "Default", TRK), (N10, CT_GENERIC, "Default")],
                 proc=procs[1])
        regenerate(w, case)
        cells = {}
        for rel, kind, key, want in ((CH07, "params", CT_BASIS, "None; required"),
                                     (CH10, "key-index", CT_GENERIC, "aircraft: None; required; other classes: TOTAL")):
            d = w.doc(rel)
            t, i = d.find(kind, key)
            cells[key] = gen_part(d.cells(i)[t.col("Default")])
            w.check(case, cells[key] == want, "the Default cell of %s reads %s, required %s" % (key, cells[key], want))
        w.expect(case + ", documents regenerated", "gen.py", ["--check"], 0)
        w.expect(case + ", documents regenerated", "verify.py", [], 0)
        state = w.snapshot()
        for rel, kind, key, short, code in ((CH07, "params", CT_BASIS, N07, 1),
                                            (CH10, "key-index", CT_GENERIC, N10, 2)):
            if cells[key] == "TOTAL":
                continue
            w.cell(rel, kind, key, "Default", cells[key], "TOTAL")
            procs = [w.start("gen.py", ["--check"]), w.start("verify.py", [])]
            for name, args, want, proc in (("gen.py", ["--check"], 1, procs[0]), ("verify.py", [], code, procs[1])):
                w.expect(case + ", the cell shows the default of the other classes", name, args, want,
                         names=[(short, key, "Default")], proc=proc)
            w.restore(state)
        w.restore()

    def non_ascii_payload(w):
        # every ParamDecl payload is printable ASCII
        case = "ParamDecl payload with a character outside printable ASCII"
        micro = chr(0xB5)       # the micro sign of the unit us, outside printable ASCII
        w.owner(ALG, at_key(WCET_BASIS), '  default = ["", ""]', '  default = ["%ss", ""]' % micro)
        regenerate(w, case)
        w.in_line(CH08, "> | `%s` |" % WCET_BASIS, '`["",""]`', '`["%ss",""]`' % micro)
        procs = [w.start("gen.py", ["--check"]), w.start("verify.py", [])]
        w.expect(case, "gen.py", ["--check"], 0, proc=procs[0])
        w.expect(case, "verify.py", [], 1, names=[("DIFF", "check 11", WCET_BASIS, "default_value", "ASCII")],
                 proc=procs[1])
        w.restore()

    def extension_refs(w):
        # the references of an extension entry are looked up like the others, except EXT:<label>
        w.append(ALG, EXT_ENTRY)
        regenerate(w, "references: extension entry", wrote=[SCHEMA_REL])
        w.expect("references: extension entry", "verify.py", [], 0)
        state = w.snapshot()
        ext_at, adr = 'id = "%s"' % EXT_ID, 'adr = ["EXT:selftest"]'
        for case, new, name in (
                ("references: deviation of an extension entry without a definition in appendix E",
                 adr + '\ndeviation = ["PRM-998"]', "PRM-998"),
                ("references: decision record of an extension entry that begins no heading of appendix D",
                 'adr = ["EXT:selftest", "ADR-9999"]', "ADR-9999"),
                ("references: test vector of an extension entry that no document holds",
                 adr + '\nvalidation = { tv = ["TV-ALG-999"], tst = [] }', "TV-ALG-999"),
                ("references: equation of an extension entry that no document holds",
                 adr + '\nequations = ["EQ-09-999"]', "EQ-09-999")):
            w.owner(ALG, ext_at, adr, new)
            w.expect(case, "verify.py", [], 1, names=[(ALG, EXT_ID, name)], absent=[("EXT:selftest",)])
            w.restore(state)
        case = "references: EXT:<label> of an extension entry whose label reads like an identifier"
        w.owner(ALG, ext_at, adr, 'adr = ["EXT:selftest", "EXT:TV-ALG-998"]')
        w.expect(case, "verify.py", [], 0)
        w.restore()

    return jobs + [class_without_default, non_ascii_payload, extension_refs]


# ---------------------------------------------------------------- how gen.py writes

LATE_SENTENCE = b"\nA sentence that was added after the generator had read the file.\n"
LATE_EDIT = """# SPDX-License-Identifier: MIT
import os
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen

if not (hasattr(gen, "build_docs") and hasattr(gen, "main")):
    sys.exit(4)
late, inner = sys.argv[1], gen.build_docs


def build_docs(*args, **kwargs):
    out = inner(*args, **kwargs)
    with open(late, "ab") as f:
        f.write(%r)
    return out


gen.build_docs = build_docs
sys.exit(gen.main(sys.argv[2:]))
""" % LATE_SENTENCE


def junction(link, target):
    """Make a directory junction (Windows); False when the system does not allow it."""
    if os.name != "nt":
        return False
    code, _, _ = run(["cmd", "/c", "mklink", "/J", link, target])
    return code == 0 and os.path.isdir(link)


def tree_state(w, extra=()):
    state = w.hashes()
    for path in extra:
        with open(path, "rb") as f:
            state[path] = hashlib.sha256(f.read()).hexdigest()
    return state


def write_safety(w):
    key_at = '  key = "%s"' % KEY

    def owner_change():
        w.owner(TRK, key_at, "  default = 0.5", "  default = 0.6")

    owner_change()
    _, out, _ = w.expect("output writing: owner change that touches several outputs", "gen.py", ["--check"], 1)
    changed = [ln.split(" ", 1)[1].strip() for ln in out.split("\n") if ln.startswith("DIFFERS ")]
    w.check("output writing: owner change that touches several outputs", len(changed) >= 3 and SCHEMA_REL in changed,
            "gen.py --check names %d files (%s)" % (len(changed), ", ".join(changed)))
    before, names = w.hashes(), w.listing()

    # a file that cannot be written: nothing is written at all
    for rel in changed:
        case = "output writing: read-only output %s" % rel
        os.chmod(w.path(rel), stat.S_IREAD)
        try:
            w.expect(case, "gen.py", [], 2, names=[(rel,)])
        finally:
            os.chmod(w.path(rel), stat.S_IREAD | stat.S_IWRITE)
        w.check(case, w.hashes() == before, "no file under schemas/ and docs changed")
        w.check(case, w.listing() == names, "no file was left behind")

    # a file that cannot be replaced because another process holds it: what was replaced before is put back
    if os.name == "nt":
        for rel in changed:
            case = "output writing: output held open by another process, %s" % rel
            with open(w.path(rel), "rb"):
                w.expect(case, "gen.py", [], 2, names=[(rel,)])
            w.check(case, w.hashes() == before, "no file under schemas/ and docs changed")
            w.check(case, w.listing() == names, "no file was left behind")
    else:
        w.skip("output writing: output held open by another process", "an open file does not block its replacement on "
               "this system")

    # a file edited after gen.py read it is not overwritten. gen.py has no option that stops it between reading
    # and writing, so a driver wraps its function build_docs and edits the file when that function returns.
    driver = w.path("tools/registry/late_edit.py")
    with open(driver, "wb") as f:
        f.write(LATE_EDIT.encode("utf-8"))
    for rel in [r for r in changed if r != SCHEMA_REL][-1:] + [CH12]:
        case = "output writing: document edited after it was read, %s" % rel
        code, out, err = run([sys.executable, "-I", "-B", driver, w.path(rel), "--tree", w.copy])
        edited = dict(before)
        edited[rel] = hashlib.sha256(w.pristine[rel] + LATE_SENTENCE).hexdigest()
        if rel in changed:
            w.check(case, code == 2 and "Traceback" not in err and any(rel in ln for ln in err.split("\n")),
                    "required exit 2 and a line naming the file, observed exit %d%s"
                    % (code, " (gen.py no longer has build_docs and main: the driver needs another place)"
                       if code == 4 else ""))
            w.check(case, w.hashes() == edited, "the file holds the late edit and no other file changed")
        else:
            # a file gen.py does not write keeps the edit and does not stop the run
            wrote = [ln.split(" ", 1)[1].strip() for ln in out.split("\n") if ln.startswith("wrote ")]
            w.check(case, code == 0 and sorted(wrote) == sorted(changed), "a file that is not written does not "
                    "stop the run: exit %d, wrote %s" % (code, ", ".join(wrote) or "nothing"))
            w.check(case, w.hashes()[rel] == edited[rel], "the file holds the late edit")
        w.check(case, w.listing() == names, "no file was left behind")
        w.restore()
        owner_change()
    os.remove(driver)

    case = "output writing: owner change that touches several outputs"
    code, out, _ = w.tool("gen.py")
    wrote = [ln.split(" ", 1)[1].strip() for ln in out.split("\n") if ln.startswith("wrote ")]
    w.check(case, code == 0 and sorted(wrote) == sorted(changed), "with nothing in the way gen.py writes the "
            "files named by --check (%s)" % ", ".join(wrote))
    w.check(case, w.listing() == names, "no file was left behind")
    w.restore()

    # an output that lies behind a link is not written
    outside = w.outside
    os.makedirs(outside, exist_ok=True)

    case = "output link: docs is a junction to a folder outside the tree"
    moved = os.path.join(outside, "docs")
    owner_change()
    os.rename(w.path("docs"), moved)
    if junction(w.path("docs"), moved):
        try:
            before = w.hashes()
            w.expect(case, "gen.py", ["--check"], 1, names=[(N07, KEY, "Default")])
            w.expect(case, "gen.py", [], 2, names=[("docs",)])
            w.check(case, w.hashes() == before, "no file of the outside folder and no file under schemas/ changed")
            w.check(case, sorted(os.listdir(moved)) == sorted(n for n in os.listdir(os.path.join(
                w.tree, "docs")) if n.endswith(".md")), "no file was left behind in the outside folder")
        finally:
            os.rmdir(w.path("docs"))
            os.rename(moved, w.path("docs"))
    else:
        os.rename(moved, w.path("docs"))
        w.skip(case, "a directory junction could not be made on this system")
    w.restore()

    for rel in (SCHEMA_REL, CH07):
        case = "output link: %s is a symbolic link to a file outside the tree" % rel
        target = os.path.join(outside, "linked_" + os.path.basename(rel))
        owner_change()
        os.replace(w.path(rel), target)
        try:
            os.symlink(target, w.path(rel))
            made = True
        except (OSError, NotImplementedError):
            made = False
        if made:
            try:
                before = tree_state(w, [target])
                w.expect(case, "gen.py", [], 2, names=[(rel,)])
                w.check(case, tree_state(w, [target]) == before, "neither the outside file nor a file of the tree "
                        "changed")
            finally:
                os.remove(w.path(rel))
                os.replace(target, w.path(rel))
        else:
            os.replace(target, w.path(rel))
            w.skip(case, "a symbolic link could not be made on this system (it needs a privilege)")
        w.restore()

    # a hard link is replaced like any other file; the other name keeps its bytes
    for rel in (SCHEMA_REL, CH07):
        case = "output link: %s is a hard link to a file outside the tree" % rel
        target = os.path.join(outside, "hard_" + os.path.basename(rel))
        owner_change()
        os.replace(w.path(rel), target)
        try:
            os.link(target, w.path(rel))
            made = True
        except (OSError, NotImplementedError):
            made = False
        if made:
            try:
                with open(target, "rb") as f:
                    kept = f.read()
                _, out, _ = w.expect(case, "gen.py", [], 0, names=[("wrote", rel)])
                with open(target, "rb") as f:
                    now = f.read()
                w.check(case, now == kept, "the other name of the hard link keeps its bytes")
                w.check(case, w.read(rel) != kept, "the file of the tree was replaced by the generated text")
                w.check(case, os.stat(w.path(rel)).st_nlink == 1, "the file of the tree is no longer linked to the "
                        "other name (link count %d)" % os.stat(w.path(rel)).st_nlink)
                w.expect(case + ", after the run", "gen.py", ["--check"], 0)
            finally:
                if os.path.exists(w.path(rel)):
                    os.remove(w.path(rel))
                os.replace(target, w.path(rel))
        else:
            os.replace(target, w.path(rel))
            w.skip(case, "a hard link could not be made on this system")
        w.restore()


# ---------------------------------------------------------------- the work folder of this script

def selftest_run(*args, env=None):
    return run([sys.executable, "-I", "-B", os.path.abspath(__file__)] + list(args), env)


def work_folder(w):
    def dirs():
        out = []
        for root, names, _ in os.walk(w.copy):
            out.extend(os.path.join(root, n) for n in names)
        return sorted(out)

    def refused(case, base, names):
        before = dirs()
        code, out, err = selftest_run("--tree", w.copy, "--work", base)
        lines = (out + "\n" + err).split("\n")
        ok = code == 2 and "Traceback" not in err and any(all(x in ln for x in names) for ln in lines)
        w.check(case, ok, "required exit 2 and a line holding %s, observed exit %d"
                % (" + ".join(repr(x) for x in names), code))
        w.check(case, dirs() == before and not os.path.exists(base), "nothing was created")

    # the pure rule, with made-up paths: a folder on another drive is outside the tree
    same = lambda p: p
    if os.name == "nt":
        rule = [("C:\\t\\out\\w", None), ("C:\\w", None), ("D:\\w", None), ("D:\\t\\registry\\w", None),
                ("\\\\server\\share\\w", None), ("C:\\t\\registry", "registry"), ("C:\\t\\registry\\w", "registry"),
                ("c:\\T\\Schemas\\w\\x", "schemas"), ("C:\\t\\docs\\w", "docs"), ("C:\\t\\docsx", None),
                ("C:\\t\\out\\..\\docs\\w", "docs"), ("C:\\t", None)]
        tree = "C:\\t"
    else:
        rule = [("/t/out/w", None), ("/w", None), ("/t/registry", "registry"), ("/t/registry/w", "registry"),
                ("/t/schemas/w/x", "schemas"), ("/t/docs/w", "docs"), ("/t/docsx", None),
                ("/t/out/../docs/w", "docs"), ("/t", None)]
        tree = "/t"
    for base, want in rule:
        got = protected_folder(tree, base, resolve=same)
        w.check("work folder: rule for the work folder", got == want, "%s with the tree %s: %s, required %s"
                % (base, tree, got or "allowed", want or "allowed"))

    # the script itself, with the copy as its tree
    for sub in ("registry", "schemas", "docs", "registry/status"):
        refused("work folder under %s of the tree" % sub, os.path.join(w.path(sub), "selftest_work", "deep"),
                ("work folder", sub.split("/")[0]))
    refused("work folder under registry of the tree, written with '..'",
            os.path.join(w.copy, "tools", "..", "registry", "selftest_work"), ("work folder", "registry"))
    if os.name == "nt":
        refused("work folder under schemas of the tree, written in upper case",
                os.path.join(w.copy.upper(), "SCHEMAS", "SELFTEST_WORK"), ("work folder", "schemas"))
        letters = [c for c in "DEFGHIJKLMNOPQRSTUVWXYZ" if not os.path.exists(c + ":\\")]
        if letters:
            base = letters[-1] + ":\\pharos_regselftest_probe"
            code, out, err = selftest_run("--tree", w.copy, "--work", base)
            w.check("work folder on a drive that does not exist", code == 2 and "Traceback" not in err
                    and any("SETUP ERROR" in ln and base in ln for ln in err.split("\n")),
                    "--work %s: required exit 2 and a SETUP ERROR line naming the folder, observed exit %d"
                    % (base, code))
        else:
            w.skip("work folder on a drive that does not exist", "every drive letter is in use")
        w.skip("work folder on another drive that exists", "not run: it would need a second drive and "
               "would write to it; the rule itself is checked above with made-up paths")
    case = "work folder behind a junction into registry of the tree"
    os.makedirs(w.outside, exist_ok=True)
    link = os.path.join(w.outside, "link_into_registry")
    if junction(link, w.path("registry")):
        try:
            refused(case, os.path.join(link, "selftest_work"), ("work folder", "registry"))
        finally:
            os.rmdir(link)
    else:
        w.skip(case, "a directory junction could not be made on this system")

    # a run that stops after its work folder was made removes it
    case = "work folder removed when the run stops with a setup error"
    fake = os.path.join(w.outside, "tree_without_tools")
    for sub in ("registry", "schemas", "docs", os.path.join("tools", "registry")):
        os.makedirs(os.path.join(fake, sub))
    with open(os.path.join(fake, "docs", "B_glossary.md"), "wb") as marker:
        marker.write(b"# Glossary\n")
    base = os.path.join(w.outside, "work_of_the_stopped_run")
    code, out, err = selftest_run("--tree", fake, "--work", base)
    w.check(case, code == 2 and any("SETUP ERROR" in ln and "gen.py" in ln for ln in err.split("\n")),
            "required exit 2 and a SETUP ERROR line naming gen.py, observed exit %d" % code)
    w.check(case, os.path.isdir(base) and os.listdir(base) == [], "the folder given with --work exists and is "
            "empty (%s)" % (", ".join(os.listdir(base)) if os.path.isdir(base) else "missing"))
    case = "work folder removed when the run stops with a setup error, default place"
    temp = os.path.join(w.outside, "temporary_folder_of_the_stopped_run")
    os.makedirs(temp)
    env = dict(os.environ, TMPDIR=temp, TEMP=temp, TMP=temp)
    code, out, err = selftest_run("--tree", fake, env=env)
    w.check(case, code == 2 and os.listdir(temp) == [], "required exit 2 and an empty temporary folder, "
            "observed exit %d, %d names left" % (code, len(os.listdir(temp))))
    shutil.rmtree(temp, ignore_errors=True)
    shutil.rmtree(fake, ignore_errors=True)
    shutil.rmtree(base, ignore_errors=True)


# ----------------------------------------------------------------------------------------------------- main

PREFIX = "pharos_regselftest_"
PROTECTED = ("registry", "schemas", "docs")


def protected_folder(tree, base, resolve=os.path.realpath):
    """Name of the folder of the tree (registry, schemas or docs) in or under which `base` lies, else None.
    Both paths are compared after links are resolved; a path on another drive lies outside the tree."""
    real = os.path.normcase(os.path.normpath(resolve(base)))
    for sub in PROTECTED:
        inside = os.path.normcase(os.path.normpath(resolve(os.path.join(tree, sub))))
        try:
            if os.path.commonpath([real, inside]) == inside:
                return sub
        except ValueError:
            continue    # different drives (or a drive against none): the two paths have nothing in common
    return None


def check_tree(tree):
    for sub in ("registry", "schemas", "tools/registry"):
        if not os.path.isdir(os.path.join(tree, *sub.split("/"))):
            raise SetupError("%s has no folder %s" % (tree, sub))
    if not os.path.isfile(os.path.join(tree, "docs", "B_glossary.md")):
        raise SetupError("Registry self-tests require the full maintainer specification.")


def make_top(tree, work):
    """Make the work folder. The place is judged before anything is created."""
    base = os.path.abspath(work) if work else tempfile.gettempdir()
    sub = protected_folder(tree, base)
    if sub is not None:
        raise SetupError("the work folder must be outside %s of the tree (%s); nothing was created" % (sub, base))
    try:
        if work:
            os.makedirs(base, exist_ok=True)
        return tempfile.mkdtemp(prefix=PREFIX, dir=base)
    except OSError as e:
        raise SetupError("the work folder cannot be made in %s: %s" % (base, e.strerror or e))


def fill_copy(tree, top, copy):
    sub = protected_folder(tree, top)
    if sub is not None:
        raise SetupError("the work folder must be outside %s of the tree (%s)" % (sub, top))
    os.makedirs(copy)
    shutil.copytree(os.path.join(tree, "registry"), os.path.join(copy, "registry"))
    shutil.copytree(os.path.join(tree, "schemas"), os.path.join(copy, "schemas"))
    os.makedirs(os.path.join(copy, "docs"))
    for n in sorted(os.listdir(os.path.join(tree, "docs"))):
        src = os.path.join(tree, "docs", n)
        if n.endswith(".md") and os.path.isfile(src):
            shutil.copyfile(src, os.path.join(copy, "docs", n))
    os.makedirs(os.path.join(copy, "tools", "registry"))
    for n in TOOLS + ["doc_scope.toml"]:
        src = os.path.join(tree, "tools", "registry", n)
        if os.path.isfile(src):
            shutil.copyfile(src, os.path.join(copy, "tools", "registry", n))
        elif n != "doc_scope.toml":
            raise SetupError("tools/registry/%s is missing" % n)


def prepare_shipped_fixture(tree, copy):
    """Check the complete input, then run the fixed-count cases on the shipped registrations."""
    with open(os.path.join(copy, ALG), "rb") as stream:
        data = stream.read()

    def omit_local(match):
        entries = tomllib.loads(match[2].decode("utf-8")).get("entry", [])
        if (len(entries) != 1 or not entries[0]["id"].startswith("ALG-EXT-")
                or entries[0]["id"] == "ALG-EXT-CLASSFP-v1"):
            raise SetupError("a generated policy block in registry/alg.toml must contain one local extension")
        return b""

    pattern = rb"\r?\n# begin policy ([a-z0-9_]+)\r?\n(.*?)^# end policy \1\r?(?:\n|$)"
    shipped = re.sub(pattern, omit_local, data, flags=re.M | re.S)
    if shipped == data:
        return

    def checked_tool(root, script, *options):
        cmd = [sys.executable, "-I", "-B", os.path.join(root, "tools", "registry", script), "--tree", root]
        rc, out, err = run(cmd + list(options))
        if rc:
            raise SetupError("%s exited %d:\n%s%s" % (script, rc, out, err))

    # These checks include the local tests and the original derived files before
    # generating anything in the private fixture.
    checked_tool(tree, "gen.py", "--check")
    checked_tool(tree, "verify.py")
    with open(os.path.join(copy, ALG), "wb") as stream:
        stream.write(shipped)
    checked_tool(copy, "gen.py")


def is_link(path):
    try:
        st = os.lstat(path)
    except OSError:
        return False
    return stat.S_ISLNK(st.st_mode) or bool(getattr(st, "st_file_attributes", 0)
                                            & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0))


def remove_tree(top):
    """Remove the work folder (best effort). A link in it is removed and never followed; a read-only file is
    made writable first."""
    def clear(folder):
        try:
            names = os.listdir(folder)
        except OSError:
            return
        for n in names:
            p = os.path.join(folder, n)
            if is_link(p):
                for rm in (os.rmdir, os.remove):
                    try:
                        rm(p)
                        break
                    except OSError:
                        pass
            elif os.path.isdir(p):
                clear(p)
            elif not os.access(p, os.W_OK):
                try:
                    os.chmod(p, stat.S_IREAD | stat.S_IWRITE)
                except OSError:
                    pass
    clear(top)
    shutil.rmtree(top, ignore_errors=True)


def copies():
    """Number of copies of the tree on which the cases run side by side."""
    return max(1, min(4, (os.cpu_count() or 2) // 2))


def run_jobs(works, jobs):
    """Run every job on one of the copies. Returns (results in the order of the jobs, setup errors)."""
    done = [None] * len(jobs)       # (records, exception or None)
    lock = threading.Lock()
    state = {"next": 0, "stop": False}

    def worker(w):
        while True:
            with lock:
                i = state["next"]
                if state["stop"] or i >= len(jobs):
                    return
                state["next"] = i + 1
            w.results = []
            error = None
            try:
                jobs[i](w)
            except SetupError as e:
                error = e
                w.restore()
            except BaseException as e:      # an error of this script: no further job is started
                error = e
                with lock:
                    state["stop"] = True
            done[i] = (w.results, error)
            w.results = []

    threads = [threading.Thread(target=worker, args=(w,)) for w in works]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    results, setup = [], []
    for entry in done:
        if entry is None:
            continue
        records, error = entry
        results.extend(records)
        if isinstance(error, SetupError):
            setup.append(str(error))
        elif error is not None:
            raise error
    return results, setup


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="backslashreplace", newline="\n")
    ap = argparse.ArgumentParser(description="Self-test of the registry generator and of the independent check.")
    ap.add_argument("--tree", required=True, help="repository root (read only)")
    ap.add_argument("--work", help="folder in which the work folder is made (default: the system temporary "
                                   "folder); it need not be empty and must lie outside registry/, schemas/ and "
                                   "docs/ of the tree")
    ap.add_argument("--keep", action="store_true", help="keep the work folder")
    args = ap.parse_args(argv)
    top = None
    results = None
    code = 0
    try:
        try:
            tree = os.path.abspath(args.tree)
            check_tree(tree)
            top = make_top(tree, args.work)
            fixture = os.path.join(top, "tree")
            fill_copy(tree, top, fixture)
            prepare_shipped_fixture(tree, fixture)
            works = [Work(tree, top, fixture)]
            for k in range(1, copies()):
                copy = os.path.join(top, "tree%d" % (k + 1))
                fill_copy(fixture, top, copy)
                works.append(Work(tree, top, copy))
            results, setup = run_jobs(works, [positive] + negative() + cell_forms() + constructed() + condition_tables()
                                      + owner_references() + [write_safety, work_folder])
        except SetupError as e:
            setup = [str(e)]
        if results is not None:
            failed = sum(1 for ok, _ in results if ok is False)
            skipped = sum(1 for ok, _ in results if ok is None)
            for ok, text in results:
                print("%s %s" % ("SKIP" if ok is None else "PASS" if ok else "FAIL", text))
            print("%d checks, %d failed" % (len(results) - skipped, failed))
            if skipped:
                print("%d cases could not be made on this system (lines SKIP)" % skipped)
            code = 1 if failed else 0
        if setup:
            # A case whose setup failed was not run: the tree does not hold what the case edits.
            sys.stdout.flush()
            for text in setup:
                print("SETUP ERROR %s" % text, file=sys.stderr)
            code = 2
    except Exception:
        traceback.print_exc()
        print("INTERNAL ERROR", file=sys.stderr)
        code = 3
    finally:
        if top is not None and not args.keep:
            remove_tree(top)
        elif top is not None:
            print("work folder kept: %s" % top)
    return code


if __name__ == "__main__":
    sys.exit(main())
