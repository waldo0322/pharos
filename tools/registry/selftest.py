# SPDX-License-Identifier: MIT
"""Exercise the registry generator, owner checks and specification tables in temporary copies."""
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

TOOLS = ["gen.py", "reglib.py", "tomlout.py", "verify.py", "check_spec.py", "docgen.py"]
SCHEMA_REL = "schemas/config.schema.toml"

PINNED = [
    ("registry entries", 94), ("registry parameters", 226), ("structure elements", 72),
    ("schema elements compared", 331), ("tags lists checked", 34),
    ("check 16: ACTIVE entries checked for citations or adr", 92),
    ("check 17: parameters with a default and evidence tags", 186),
]

KEY = "tracker.assoc.nonassign_cost_frac"
TRK = "registry/trk.toml"
ALG = "registry/alg.toml"
EVL = "registry/evl.toml"
RRM = "registry/rrm.toml"
GEO = "registry/geo.toml"
TGT = "registry/tgt.toml"
STRUCT = "schemas/structure.toml"
ITEM = "MDL-TRK-ASSOC-v1"
GATE = "MDL-TRK-GATE-v1"
A_LAT_GENERIC = "track_class.<class>.a_lat_max_mps2"
TURN = "target.aircraft.markov.turn_max_s"
RCS_MEAN = "target.rcs_mean_m2"
CT_GENERIC = "track_class.<class>.ct_sigma_basis"


class SetupError(Exception):
    """The tree does not hold what a case needs (exit code 2)."""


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

    def files(self):
        """Registry and schema files restored between owner checks."""
        out = []
        for sub in ("registry", "registry/status", "schemas"):
            if os.path.isdir(self.path(sub)):
                for n in sorted(os.listdir(self.path(sub))):
                    if os.path.isfile(self.path(sub + "/" + n)):
                        out.append(sub + "/" + n)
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

    def listing(self):
        """Every name under registry/, schemas/ of the copy (a file a tool left behind shows here)."""
        out = []
        for sub in ("registry", "schemas"):
            for root, dirs, names in os.walk(self.path(sub)):
                for n in dirs + names:
                    out.append(os.path.relpath(os.path.join(root, n), self.copy).replace(os.sep, "/"))
        return sorted(out)

    def derived(self):
        """Relative paths of every file under schemas/ of the copy."""
        out = []
        for sub in ("schemas",):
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

def parse_counts(out):
    counts = {}
    for ln in out.split("\n"):
        m = re.fullmatch(r"  (.+): (\d+)", ln)
        if m:
            counts[m.group(1)] = int(m.group(2))
    return counts


def positive(w):
    case = "unmodified copy"
    w.expect(case, "gen.py", ["--check"], 0)
    w.expect(case, "gen.py", ["--check", "--only", "schema"], 0)
    _, out, _ = w.expect(case, "verify.py", ["--only", "owners"], 0)
    counts = parse_counts(out)
    pinned = dict(PINNED)
    w.check(case, counts == pinned, "verify.py --only owners counts %s, expected %s" % (counts, pinned))
    w.expect(case, "check_spec.py", [], 0)
    regenerate(w, case, [])


def missing_schema(w):
    case = "committed schema missing"
    committed = w.read(SCHEMA_REL)
    os.remove(w.path(SCHEMA_REL))
    for name, args in (("gen.py", ["--check"]), ("verify.py", [])):
        w.expect(case, name, args, 1, names=[(SCHEMA_REL, "does not exist")])
    regenerate(w, case, [SCHEMA_REL])
    w.check(case, os.path.isfile(w.path(SCHEMA_REL)) and w.read(SCHEMA_REL) == committed,
            "%s is byte-identical after regeneration" % SCHEMA_REL)
    w.restore()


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
  doc = "EXT"
"""


def extension_entry(w):
    case = "extension entry"
    w.append(ALG, EXT_ENTRY)
    for name, args in (("gen.py", ["--check"]), ("verify.py", [])):
        w.expect(case + " before regeneration", name, args, 1, names=[(SCHEMA_REL, "alg.ext_selftest.gain")])
    regenerate(w, case, [SCHEMA_REL])
    w.check(case, b'path = "alg.ext_selftest.gain"' in w.read(SCHEMA_REL), "the schema holds the extension key")
    w.expect(case, "gen.py", ["--check"], 0)
    _, out, _ = w.expect(case, "verify.py", [], 0)
    counts = parse_counts(out)
    expected = dict(PINNED)
    for field in ("registry entries", "registry parameters", "schema elements compared",
                  "check 16: ACTIVE entries checked for citations or adr",
                  "check 17: parameters with a default and evidence tags"):
        expected[field] += 1
    w.check(case, counts == expected, "verify.py counts %s, expected %s" % (counts, expected))
    w.sub(ALG, 'adr = ["EXT:selftest"]\n', "")
    w.expect(case + " without citations and adr", "verify.py", ["--only", "owners"], 1,
             names=[(ALG, "check 16", "ALG-EXT-SELFTEST-v1", "citations")])
    w.restore()


def class_without_default(w):
    case = "class_values element without default"
    w.owner(TRK, at_key(CT_GENERIC), '  range = ""\n', '  range = ""\n  class_values = [{ class = "aircraft", '
            'range = "" }]\n')
    path = "track_class.*.ct_sigma_basis"
    for name, args in (("gen.py", ["--check"]), ("verify.py", [])):
        w.expect(case, name, args, 1, names=[(SCHEMA_REL, path, "class_values")])
    regenerate(w, case, [SCHEMA_REL])
    elements = tomllib.loads(w.read(SCHEMA_REL).decode("utf-8"))["element"]
    matches = [el for el in elements if el["path"] == path]
    w.check(case, len(matches) == 1 and matches[0].get("default") == "TOTAL"
            and matches[0].get("class_values") == [{"class": "aircraft", "range": ""}],
            "aircraft has no default and other classes default to TOTAL")
    w.expect(case, "gen.py", ["--check"], 0)
    w.expect(case, "verify.py", [], 0)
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

ZZ_ENTRY = ('[[entry]]\nid = "MDL-TGT-ZZ-v1"\nversion = 1\ntitle = "Entry of the registry self-test"\narea = "TGT"\n'
            'role = "WORLD"\nresult_impact = "RESULT"\nstatus = "ACTIVE"\nbasis = "DESIGN"\n'
            'default_variant = "KEY"\nused_if = "always"\nchapter = "CH05"\n')
ZZ_VARIANT = '\n  [[entry.variant]]\n  name = "KEY"\n  tag = "A"\n  implemented = true\n  class = "STANDARD"\n'


def negative():
    key_at = '  key = "%s"' % KEY
    item_at = 'id = "%s"' % ITEM
    cases = [
        ("plain default, owner",
         lambda w: w.owner(TRK, '  key = "%s"' % KEY, "  default = 0.5", "  default = 0.6"),
         (1, [(SCHEMA_REL, KEY)]), (1, [(SCHEMA_REL, KEY)])),
        ("default_if value, owner",
         lambda w: w.owner(TGT, '  key = "%s"' % TURN, "value = 20.0 }", "value = 21.0 }"),
         (1, [(SCHEMA_REL, TURN)]), (1, [(SCHEMA_REL, TURN)])),
        ("default_if value of a structure key, owner",
         lambda w: w.owner(STRUCT, 'path = "target.cue_pd"', "value = 0.9 }", "value = 0.8 }"),
         (1, [(SCHEMA_REL, 'target.cue_pd')]), (1, [(SCHEMA_REL, 'target.cue_pd')])),
        ("required_if, owner",
         lambda w: w.owner(STRUCT, 'path = "target.arc.slant_range_m"', 'required_if = "key kind = AIRCRAFT-ARC"',
                         'required_if = "key kind = AIRCRAFT-SEGMENTS"'),
         (1, [(SCHEMA_REL, 'target.arc.slant_range_m')]), (1, [(SCHEMA_REL, 'target.arc.slant_range_m')])),
        ("class_values fragment, owner",
         lambda w: w.owner(TRK, '  key = "%s"' % A_LAT_GENERIC, '{ class = "aircraft", default = 68.64655,',
                         '{ class = "aircraft", default = 68.0,'),
         (1, [(SCHEMA_REL, "track_class.*.a_lat_max_mps2")]), (1, [(SCHEMA_REL, "track_class.*.a_lat_max_mps2")])),
        ("class row without a class element, owner",
         lambda w: w.owner(TRK, '  key = "track_class.<class>.ct_sigma_basis"', '  default = "TOTAL"',
                         '  default = "LON"'),
         (1, [(SCHEMA_REL, "track_class.*.ct_sigma_basis")]), (1, [(SCHEMA_REL, "track_class.*.ct_sigma_basis")])),
        ("structure-key default, owner",
         lambda w: w.owner(STRUCT, 'path = "campaign.run_index_base"', "default = 0", "default = 1"),
         (1, [(SCHEMA_REL, 'campaign.run_index_base')]), (1, [(SCHEMA_REL, 'campaign.run_index_base')])),
        ("list default, owner",
         lambda w: w.owner(ALG, '  key = "alg.qram.wcet_source"', 'default = ["MEASURED", "MEASURED"]',
                         'default = ["MEASURED", "DESIGN"]'),
         (1, [(SCHEMA_REL, 'alg.qram.wcet_source')]), (1, [(SCHEMA_REL, 'alg.qram.wcet_source')])),
        ("string default, owner",
         lambda w: w.owner(STRUCT, 'path = "meta.title"', 'default = ""', 'default = "x"'),
         (1, [(SCHEMA_REL, 'meta.title')]), (1, [(SCHEMA_REL, 'meta.title')])),
        ("shared row, one key on the owner side",
         lambda w: w.owner(ALG, '  key = "alg.vkb.wcet_source"', 'default = ["MEASURED"]', 'default = ["DESIGN"]'),
         (1, [(SCHEMA_REL, 'alg.vkb.wcet_source')]), (1, [(SCHEMA_REL, 'alg.vkb.wcet_source')])),
        ("track management rate, owner",
         lambda w: w.owner(TRK, '  key = "track_mgmt.exist.lambda_per_s"', "  default = 0.0005",
                           "  default = 0.0006"),
         (1, [(SCHEMA_REL, 'track_mgmt.exist.lambda_per_s')]), (1, [(SCHEMA_REL, 'track_mgmt.exist.lambda_per_s')])),
        ("default variant, owner",
         lambda w: w.owner(TRK, 'id = "%s"' % ITEM, 'default_variant = "GNN"', 'default_variant = "IPDA-PDA"'),
         (1, [(SCHEMA_REL, "models." + ITEM)]), (1, [(SCHEMA_REL, "models." + ITEM)])),
        ("range, owner",
         lambda w: w.owner(TRK, '  key = "%s"' % KEY, '  range = "(0, 1]"', '  range = "(0, 2]"'),
         (1, [(SCHEMA_REL, KEY)]), (1, [(SCHEMA_REL, KEY)])),
        ("per-value class: per-value class of another value, owner",
         lambda w: w.owner(TRK, '  key = "%s"' % CT_GENERIC, 'class = { LON = "EXPERIMENTAL" }',
                         'class = { TOTAL = "EXPERIMENTAL" }'),
         (1, [(SCHEMA_REL, "track_class.*.ct_sigma_basis")]), (1, [(SCHEMA_REL, "track_class.*.ct_sigma_basis")])),
        ("per-value class: per-value class changed to validation, owner",
         lambda w: w.owner(TRK, '  key = "%s"' % CT_GENERIC, 'class = { LON = "EXPERIMENTAL" }',
                         'class = { LON = "VALIDATION" }'),
         (1, [(SCHEMA_REL, "track_class.*.ct_sigma_basis")]), (1, [(SCHEMA_REL, "track_class.*.ct_sigma_basis")])),
        ("status, owner",
         lambda w: w.owner(TRK, item_at, 'status = "ACTIVE"', 'status = "DEFERRED"'),
         (1, [(SCHEMA_REL, "models." + ITEM)]), (1, [(SCHEMA_REL, "models." + ITEM)])),
        ("compared form: optional flag, owner",
         lambda w: w.owner(STRUCT, 'path = "axis.keys"', "optional = true\n", ""),
         (1, [(SCHEMA_REL, 'axis.keys')]), (1, [(SCHEMA_REL, 'axis.keys')])),
        ("compared form: boolean default, owner",
         lambda w: w.owner(RRM, '  key = "oracle.enabled"', "  default = false", "  default = true"),
         (1, [(SCHEMA_REL, 'oracle.enabled')]), (1, [(SCHEMA_REL, 'oracle.enabled')])),
        ("compared form: length taken from another key, owner",
         lambda w: w.owner(STRUCT, 'path = "target_group.turn_g_set"', 'len = "=target_group.rcs_set_m2"',
                         'len = "=target_group.rcs_mean_m2"'),
         (1, [(SCHEMA_REL, 'target_group.turn_g_set')]), (1, [(SCHEMA_REL, 'target_group.turn_g_set')])),
        ("compared form: largest number of characters, owner",
         lambda w: w.owner(STRUCT, 'path = "meta.title"', 'len = "0-200"', 'len = "0-201"'),
         (1, [(SCHEMA_REL, 'meta.title')]), (1, [(SCHEMA_REL, 'meta.title')])),
        ("plain default, derived schema",
         lambda w: w.owner(SCHEMA_REL, 'path = "%s"' % KEY, "default = 0.5", "default = 0.6"),
         (1, [(SCHEMA_REL, KEY)]),
         (1, [(SCHEMA_REL, KEY, "default")])),
        ("models element of the derived schema loses a variant",
         lambda w: w.owner(SCHEMA_REL, 'path = "models.%s"' % ITEM, 'type = "enum{GNN, IPDA-PDA}"',
                         'type = "enum{GNN}"'),
         (1, [(SCHEMA_REL, "models." + ITEM)]), (1, [(SCHEMA_REL, "models." + ITEM, "type")])),
        ("structure element of the derived schema, field files",
         lambda w: w.owner(SCHEMA_REL, 'path = "campaign.run_index_base"', 'files = ["CAMPAIGN"]',
                         'files = ["SCENARIO"]'),
         (1, [(SCHEMA_REL, "campaign.run_index_base")]), (1, [(SCHEMA_REL, "campaign.run_index_base", "files")])),
        ("owner file that is not valid TOML",
         lambda w: w.append(TRK, "\nx = = 1\n"),
         (2, [("trk.toml",)]),
         (2, [("trk.toml",)])),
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
         (0, []), (1, [(TGT, RCS_MEAN, "tag")])),
        ("evidence tag: tag of a variant is a stronger element of tags",
         lambda w: w.owner(EVL, '  name = "AXIS"', '  tag = "A"', '  tag = "P"'),
         (0, []), (1, [(EVL, "MDL-EVL-LOST-v1", "AXIS", "tag")])),
        ("evidence tag: tag of a variant, order of P and D",
         lambda w: w.owner(GEO, '  name = "CURVED-SPHERE"', '  tag = "D"', '  tag = "P"'),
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
        ("structure file: format version of the structure file that the generator does not support",
         lambda w: w.sub(STRUCT, '[meta]\nformat_version = "1.0"\n', '[meta]\nformat_version = "1.1"\n'),
         (2, [(STRUCT, "format_version", "1.1")]), (1, [(SCHEMA_REL, "format_version")])),
        # a number of a committed schema that cannot be converted is a difference
        ("committed schema: integer of 5000 digits in the committed schema",
         lambda w: w.owner(SCHEMA_REL, 'path = "%s"' % KEY, "default = 0.5", "default = " + "1" * 5000),
         (1, [(SCHEMA_REL,)]), (1, [(SCHEMA_REL,)])),
    ]

    def format_version(w):
        case = "structure file: format version of the structure file that the generator does not support"
        w.sub(STRUCT, '[meta]\nformat_version = "1.0"\n', '[meta]\nformat_version = "1.1"\n')
        before = w.hashes()
        w.expect(case, "gen.py", [], 2, names=[(STRUCT, "format_version", "1.1")])
        w.check(case, w.hashes() == before, "gen.py wrote nothing")
        w.expect(case, "gen.py", ["--check", "--only", "schema"], 2, names=[(STRUCT, "format_version", "1.1")])
        w.expect(case, "verify.py", ["--only", "owners"], 1, names=[(SCHEMA_REL, "format_version")])
        w.restore()

    return case_jobs(cases) + [format_version]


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


EARTH = "MDL-GEO-EARTH-v1"
N_INIT = "track_mgmt.n_init"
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


def spec_cases():
    tracker = "docs/spec/07_tracker_track_management.md"
    resource = "docs/spec/08_resource_management.md"
    index = "docs/spec/10_scenarios.md"
    logs = "docs/spec/12_logs_manifest.md"

    def check(case, rel, change, *message):
        def job(w):
            original = w.read(rel)
            changed = change(original)
            if changed == original:
                raise SetupError("%s: %s did not change the chapter" % (rel, case))
            try:
                if changed is None:
                    os.remove(w.path(rel))
                else:
                    w.write(rel, changed)
                w.expect(case, "check_spec.py", [], 1, names=[message])
            finally:
                w.write(rel, original)
        return job

    def edit(case, rel, prefix, old, new, *message):
        def mutate(data):
            text = data.decode("utf-8")
            rows = [line for line in text.splitlines(True) if line.startswith(prefix)]
            if len(rows) != 1 or (old and rows[0].count(old) != 1):
                raise SetupError("%s: expected one row starting with %r containing %r" % (rel, prefix, old))
            return text.replace(rows[0], rows[0].replace(old, new) if old else "", 1).encode("utf-8")
        return check(case, rel, mutate, os.path.basename(rel), *message)

    row = "| `%s` |" % KEY
    jobs = [edit("parameter " + field, tracker, row, "| %s |" % old, "| %s |" % new, KEY, field)
            for field, old, new in (("Unit", "—", "m"), ("Type", "`float64`", "`int64`"),
                                    ("Default", "0.5", "0.6"), ("Allowed range", "(0, 1]", "[0, 1]"),
                                    ("Layer", "`REFERENCE`", "`EXPERIMENT`"), ("Tag", "[A]", "[P]"))]
    jobs += [
        edit("condition prefix", tracker, "| `tracker.imm.single_cv_sigma_mps2` |", "`MDL-TRK-IMM-v1",
             "`variant MDL-TRK-IMM-v1", "tracker.imm.single_cv_sigma_mps2", "Default"),
        edit("missing index row", index, row, None, None, "missing index key", KEY),
        edit("unknown index row", index, row, KEY, "tracker.unknown", "unexpected or repeated index key",
             "tracker.unknown"),
        edit("index default", index, row, "| 0.5 |", "| 0.6 |", KEY, "Default"),
        edit("column name", logs, "| 3 | `event` |", "`event`", "`kind`", "events column 3", "kind"),
        edit("column unit", logs, "| 3 | `event` |", "| — |", "| s |", "events column 3", "event (s)"),
        edit("column order", logs, "| 12–13 | `i1`, `i2` |", "`i1`, `i2`", "`i2`, `i1`", "events column 12", "i2"),
        edit("file level", logs, "| `events.csv` |", "`L1`", "`L2`", "events.csv minimum level", "L2"),
    ]
    for field, old, new in (("queue class", "7", "6"), ("source", "`DISPATCHER`", "`ENGINE`"),
                            ("level", "`L3`", "`L1`")):
        jobs.append(edit("event " + field, logs, "| `JOB_RELEASE` |", "| %s |" % old, "| %s |" % new,
                         "JOB_RELEASE", "queue class, source and level"))

    jobs.append(check("unrecognized parameter header", resource,
                      lambda data: data.replace(b"| Allowed range |", b"| Range |", 1),
                      "08_resource_management.md", "unexpected Key table header", "Range"))
    jobs.append(check("missing parameter tables", resource, lambda data: None,
                      "parameter tables", "expected", "EXPECTED_PARAMETER_TABLES"))
    return jobs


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


def owner_fields():
    earth_at = 'id = "%s"' % EARTH
    lost = "MDL-EVL-LOST-v1"
    curved = '  name = "CURVED-SPHERE"'
    jobs = [refused_string(*c) for c in CELL_STRINGS]
    cases = [
        ("variant tag that is not a string",
         lambda w: w.owner(EVL, '  name = "AXIS"', '  tag = "A"', "  tag = 5"),
         [("gen.py", ["--check"], 2, [(EVL, lost, "AXIS", "tag")]),
          ("gen.py", ["--check", "--only", "schema"], 2, [(EVL, lost, "AXIS", "tag")]),
          ("verify.py", [], 2, [(EVL, lost, "AXIS", "tag")])]),
        ("variant tags that is a string",
         lambda w: w.owner(GEO, curved, '  tags = ["P", "D"]', '  tags = "P"'),
         [("gen.py", ["--check"], 2, [(GEO, EARTH, "CURVED-SPHERE", "tags")]),
          ("verify.py", [], 2, [(GEO, EARTH, "CURVED-SPHERE", "tags")])]),
        ("variant tags with an element that is not a string",
         lambda w: w.owner(GEO, curved, '  tags = ["P", "D"]', '  tags = ["P", 3]'),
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
        # an option that verify.py does not define is a usage error
        ("verify.py options: unknown option", lambda w: None,
         [("verify.py", ["--no-such-option"], 2, [("--no-such-option",)])]),
    ]
    jobs += [runs_job(*c) for c in cases]

    for number in ("PRM-40x", "PRM-40", "PRM-4001"):
        def malformed(w, number=number):
            w.owner(GEO, earth_at, 'deviation = ["PRM-401"]', 'deviation = ["PRM-401", "%s"]' % number)
        jobs.append(runs_job("deviation list: " + number, malformed, [
            GEN_SAME, ("verify.py", ["--only", "owners"], 1, [(GEO, EARTH, "deviation", number, "three digits")])]))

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
        # a parameter with a default whose tags lie within U and B, including a mixed list
        for tags in ('["U"]', '["U", "B"]', '["B", "U"]'):
            case = "evidence tag: default on the evidence tags %s" % tags
            w.owner(TRK, at_key(N_INIT), '  tag = "A"', '  tag = "U"\n  tags = %s' % tags)
            w.expect(case, "verify.py", ["--only", "owners"], 1, names=[(TRK, N_INIT)])
            regenerate(w, case)
            w.expect(case + ", schema checked", "gen.py", ["--check"], 0)
            w.expect(case + ", schema checked", "verify.py", [], 1, names=[(TRK, N_INIT)])
            w.restore()
        case = 'evidence tag: default on the evidence tags ["U", "A"]'
        w.owner(TRK, at_key(KEY), '  tag = "A"\n', '  tag = "U"\n  tags = ["U", "A"]\n')
        w.expect(case, "verify.py", ["--only", "owners"], 0)
        regenerate(w, case)
        w.expect(case + ", schema checked", "verify.py", [], 0)
        w.restore()

    def relative_names(w):
        # gen.py names the files of the tree by their relative paths with forward slashes
        native, forward = w.copy, w.copy.replace(os.sep, "/")
        edits = [(GEO, lambda: w.append(GEO, "\nx = = 1\n")), (STRUCT, lambda: w.append(STRUCT, "\nx = = 1\n"))]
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
    return jobs + [schema_shapes, variant_tag_write, default_evidence, relative_names, verify_imports]


DM = "ALG-DM-v1"
QRAM = "ALG-QRAM-v1"
BLAIR6 = "MDL-TGT-BLAIR6-v1"
ITEM_AT, EARTH_AT, BLAIR6_AT, QRAM_AT = ('id = "%s"' % x for x in (ITEM, EARTH, BLAIR6, QRAM))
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


def refused_by_both(names):
    """Runs of an owner input error: exit 2 of both tools, with and without --only."""
    return [("gen.py", ["--check"], 2, names), ("gen.py", ["--check", "--only", "schema"], 2, names),
            ("verify.py", [], 2, names), ("verify.py", ["--only", "owners"], 2, names)]


def owner_references():
    def evidence(citations, adr):
        return lambda w: (w.owner(GEO, EARTH_AT, 'adr = ["ADR-0020", "ADR-0404"]', "adr = %s" % adr),
                          w.owner(GEO, EARTH_AT, 'citations = ["nima2000wgs84, tab. 3.1", "crouse2015simulating"]',
                                  "citations = %s" % citations))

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
         lambda w: w.owner(TRK, at_key(N_INIT), '  tag = "A"\n', ""),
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
    jobs = [runs_job(*c) for c in runs]
    jobs += [refused_string(*c) for c in MACHINE_STRINGS]

    return jobs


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
    _, out, _ = w.expect("output writing: owner change that touches the schema", "gen.py", ["--check"], 1)
    changed = [ln.split(" ", 1)[1].strip() for ln in out.split("\n") if ln.startswith("DIFFERS ")]
    w.check("output writing: owner change that touches the schema", changed == [SCHEMA_REL],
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
        w.check(case, w.hashes() == before, "no file under schemas/ changed")
        w.check(case, w.listing() == names, "no file was left behind")

    # a file that cannot be replaced because another process holds it: what was replaced before is put back
    if os.name == "nt":
        for rel in changed:
            case = "output writing: output held open by another process, %s" % rel
            with open(w.path(rel), "rb"):
                w.expect(case, "gen.py", [], 2, names=[(rel,)])
            w.check(case, w.hashes() == before, "no file under schemas/ changed")
            w.check(case, w.listing() == names, "no file was left behind")
    else:
        w.skip("output writing: output held open by another process", "an open file does not block its replacement on "
               "this system")
    case = "output writing: owner change that touches the schema"
    code, out, _ = w.tool("gen.py")
    wrote = [ln.split(" ", 1)[1].strip() for ln in out.split("\n") if ln.startswith("wrote ")]
    w.check(case, code == 0 and sorted(wrote) == sorted(changed), "with nothing in the way gen.py writes the "
            "files named by --check (%s)" % ", ".join(wrote))
    w.check(case, w.listing() == names, "no file was left behind")
    w.restore()

    # an output that lies behind a link is not written
    outside = w.outside
    os.makedirs(outside, exist_ok=True)


    for rel in (SCHEMA_REL,):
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
    for rel in (SCHEMA_REL,):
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
    for sub in ("registry", "schemas", "tools/registry", "docs/spec", "tools/schema", "src/core/records"):
        if not os.path.isdir(os.path.join(tree, *sub.split("/"))):
            raise SetupError("%s has no folder %s" % (tree, sub))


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
    for sub in ("registry", "schemas", "docs/spec", "tools/schema"):
        shutil.copytree(os.path.join(tree, sub), os.path.join(copy, sub))
    records = "src/core/records"
    os.makedirs(os.path.join(copy, records))
    shutil.copyfile(os.path.join(tree, records, "log_codes.hpp"), os.path.join(copy, records, "log_codes.hpp"))
    os.makedirs(os.path.join(copy, "tools", "registry"))
    for n in TOOLS:
        shutil.copyfile(os.path.join(tree, "tools", "registry", n), os.path.join(copy, "tools", "registry", n))


def prepare_shipped_fixture(tree, copy):
    """Check the complete input, then run the fixed-count cases on the shipped registrations."""
    with open(os.path.join(copy, ALG), "rb") as stream:
        data = stream.read()

    entries = tomllib.loads(data.decode("utf-8"))["entry"]
    local = {i for i, e in enumerate(entries) if e["id"].startswith("ALG-EXT-") and e["id"] != "ALG-EXT-CLASSFP-v1"}
    if not local:
        return

    def checked_tool(root, script, *options):
        cmd = [sys.executable, "-I", "-B", os.path.join(root, "tools", "registry", script), "--tree", root]
        rc, out, err = run(cmd + list(options))
        if rc:
            raise SetupError("%s exited %d:\n%s%s" % (script, rc, out, err))

    # Check local registrations and the committed schema before generating the private fixture.
    checked_tool(tree, "gen.py", "--check")
    checked_tool(tree, "verify.py")
    head, *blocks = re.split(rb"(?m)(?=^[ \t]*\[\[[ \t]*entry[ \t]*\]\])", data)
    if len(blocks) != len(entries):
        raise SetupError("registry/alg.toml: expected one [[entry]] header per registration")
    with open(os.path.join(copy, ALG), "wb") as stream:
        stream.write(head)
        for i, block in enumerate(blocks):
            if i not in local:
                stream.write(block)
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
                                   "folder) outside registry/, schemas/ and docs/ of the tree")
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
            results, setup = run_jobs(works, [positive, missing_schema, extension_entry, class_without_default]
                                      + spec_cases() + negative() + owner_fields() + owner_references() + [write_safety])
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
