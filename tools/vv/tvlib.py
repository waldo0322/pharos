# SPDX-License-Identifier: MIT
"""tvlib.py -- test-vector files of spec CH14 14.1.6: writer, data files, freeze hash, schema check, spot check.

Used by the chapter emitters tools/python/<chapter>/tv_emit.py, which run or import the generator scripts that
the spec names and write tests/vectors/<TV ID>.toml (and tests/vectors/data/* for bulky arrays). An emitter only
formats generator output; it computes no expected value. The conventions fixed here are written down in
tests/vectors/README.md.

Command line (from the tree root, python -I):
  python -I tools/vv/tvlib.py check  [--root DIR]   schema check of every TV file (REQ-VV-001), exit 1 on a violation
  python -I tools/vv/tvlib.py freeze [--root DIR]   freeze hash of every TV file (CH14 14.1.4): <id> TAB TV TAB <sha256>
"""
import hashlib
import json
import math
import os
import re
import struct
import subprocess
import sys
import tomllib
from decimal import Decimal

FORMAT_VERSION = "1.0"
EVIDENCE = ("CLOSED-FORM", "ORACLE", "PUBLISHED")
TAGS = ("P", "S", "D", "A")
MODES = ("EXACT", "ULP", "TOL", "STAT")
BASES = ("EXACT", "APPROX-FN", "NUMERICAL", "ROUNDING", "FIGURE", "STATISTICAL")
TOL_KEYS = ("mode", "abs", "rel", "ulp", "basis")
STAT_CLASSES = ("STAT-H", "STAT-B")
STAT_TESTS = ("BINOM", "MULTICELL", "MULTINOM", "VAR", "BAND")
CASE_KEYS = ("name", "input", "expected", "tolerance", "stat", "calib", "post_hoc")
META_KEYS = ("id", "format_version", "title", "models", "evidence", "tag", "source", "generator", "adr")
GENERATOR_KEYS = ("script", "script_sha256", "env", "oracle_tables")
ENV_KEYS = ("python", "numpy", "scipy", "mpmath", "matlab")
# Generation environment named by the chapters (CH14 14.1.6, CH03 3.11.1).
PINNED_ENV = {"python": "3.12.7", "numpy": "1.26.4", "scipy": "1.13.1", "mpmath": "1.3.0"}
DATA_DIR = "tests/vectors/data/"
TV_ID_RE = re.compile(r"^TV-[A-Z]{2,4}-[0-9]{3}$")
BARE_KEY_RE = re.compile(r"^[A-Za-z0-9_-]+$")
HEX_SUFFIX = "_hex"
INT64_MIN, INT64_MAX = -(1 << 63), (1 << 63) - 1


class TvError(Exception):
    """A TV file, emitter or spot check violates the conventions."""


# ----------------------------------------------------------------------------------------------- values

class U64(int):
    """An unsigned 64-bit value. Written as the string '0x' + 16 lower-case hex digits (CH14 14.1.6)."""

    def __new__(cls, v):
        v = int(v)
        if not 0 <= v < (1 << 64):
            raise TvError("U64 out of range: %r" % v)
        return super().__new__(cls, v)


def u64_text(v):
    return "0x%016x" % v


def f64_bits(x):
    return struct.unpack("<Q", struct.pack("<d", x))[0]


def float_text(x):
    """TOML text of a binary64 with 17 significant digits (CH14 14.1.6); always a TOML float."""
    if not math.isfinite(x):
        raise TvError("non-finite real %r cannot be written to a TV file" % x)
    s = format(x, ".17g")
    if not any(c in s for c in ".en"):
        s += ".0"
    if float(s) != x or (x == 0.0 and math.copysign(1.0, float(s)) != math.copysign(1.0, x)):
        raise TvError("17-digit text %s does not round-trip %r" % (s, x))
    return s


def string_text(s):
    out = ['"']
    for ch in s:
        o = ord(ch)
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        elif ch == "\n":
            out.append("\\n")
        elif ch == "\t":
            out.append("\\t")
        elif o < 0x20 or o == 0x7F or o == 0xFEFF:   # U+FEFF: a byte order mark inside a test input stays visible
            out.append("\\u%04X" % o)
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def check_key(k):
    if not isinstance(k, str) or not BARE_KEY_RE.match(k):
        raise TvError("key %r is not a bare TOML key" % (k,))
    return k


def value_text(v, indent=""):
    """TOML text of one value. Lists of more than 8 scalars break over lines."""
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, U64):
        return string_text(u64_text(v))
    if isinstance(v, int):
        if not INT64_MIN <= v <= INT64_MAX:
            raise TvError("integer %d outside int64: use U64 or a string" % v)
        return str(v)
    if isinstance(v, float):
        return float_text(v)
    if isinstance(v, str):
        return string_text(v)
    if isinstance(v, (list, tuple)):
        items = [value_text(x, indent + "  ") for x in v]
        nested = any(isinstance(x, (list, tuple, dict)) for x in v)
        if len(items) <= 8 and not nested:
            return "[" + ", ".join(items) + "]"
        inner = indent + "  "
        if nested:
            return "[\n" + "".join(inner + it + ",\n" for it in items) + indent + "]"
        lines = [", ".join(items[i:i + 8]) for i in range(0, len(items), 8)]
        return "[\n" + "".join(inner + ln + ",\n" for ln in lines) + indent + "]"
    if isinstance(v, dict):
        if not v:
            return "{}"
        return "{ " + ", ".join(check_key(k) + " = " + value_text(x, indent) for k, x in v.items()) + " }"
    raise TvError("unsupported value type %s" % type(v).__name__)


def has_float(v):
    if isinstance(v, bool):
        return False
    if isinstance(v, float):
        return True
    if isinstance(v, (list, tuple)):
        return any(has_float(x) for x in v)
    return False


def hex_twin(v):
    """The <key>_hex twin of a float or a (nested) list of floats (float.hex(), CH14 14.1.6)."""
    if isinstance(v, float):
        return v.hex()
    if isinstance(v, (list, tuple)):
        return [hex_twin(x) for x in v]
    raise TvError("hex twin of a non-real value %r" % (v,))


# ----------------------------------------------------------------------------------------------- tolerance

def exact():
    return {"mode": "EXACT", "basis": "EXACT"}


def ulp(n, basis="APPROX-FN"):
    return {"mode": "ULP", "ulp": int(n), "basis": basis}


def tol(abs=None, rel=None, basis="APPROX-FN"):
    t = {"mode": "TOL"}
    if abs is not None:
        t["abs"] = float(abs)
    if rel is not None:
        t["rel"] = float(rel)
    if len(t) == 1:
        raise TvError("TOL needs abs or rel")
    t["basis"] = basis
    return t


def is_single_tolerance(t):
    return isinstance(t, dict) and isinstance(t.get("mode"), str)


def tolerance_of(tolerance, key):
    """The tolerance table that applies to expected key `key`."""
    if is_single_tolerance(tolerance):
        return tolerance
    return tolerance.get(key)


# ----------------------------------------------------------------------------------------------- environment

def tree_root(start=None):
    """Tree root: the nearest folder above `start` (default: this file) holding tools/vv/tvlib.py."""
    d = os.path.abspath(start or os.path.dirname(os.path.abspath(__file__)))
    while True:
        if os.path.isfile(os.path.join(d, "tools", "vv", "tvlib.py")):
            return d
        up = os.path.dirname(d)
        if up == d:
            raise TvError("tree root not found above %s" % start)
        d = up


def spec_dir(root):
    """The specification of the repository: <root>/docs."""
    cand = os.path.join(root, "docs")
    if os.path.isfile(os.path.join(cand, "B_glossary.md")):
        return cand
    raise TvError("The default input requires the full maintainer specification. "
                  "Use --spec DIR to select a chapter folder.")


def sha256_file(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


_IMPORT_RE = re.compile(r"^\s*(?:from\s+([A-Za-z_][\w.]*)\s+import|import\s+([A-Za-z_][\w.]*(?:\s+as\s+\w+)?"
                        r"(?:\s*,\s*[A-Za-z_][\w.]*(?:\s+as\s+\w+)?)*))", re.M)


def imported_modules(path, seen=None):
    """Top-level module names imported by a script and by the sibling modules it imports."""
    seen = set() if seen is None else seen
    if path in seen:
        return set()
    seen.add(path)
    with open(path, encoding="utf-8") as f:
        text = f.read()
    mods = set()
    for m in _IMPORT_RE.finditer(text):
        names = [m.group(1)] if m.group(1) else [p.split()[0] for p in m.group(2).split(",")]
        for n in names:
            top = n.split(".")[0]
            mods.add(top)
            sib = os.path.join(os.path.dirname(path), top + ".py")
            if os.path.isfile(sib):
                mods |= imported_modules(sib, seen)
    return mods


def generation_env(script_path):
    """meta.generator.env: python always, numpy/scipy/mpmath only when the script imports them (CH14 14.1.6)."""
    env = {"python": sys.version.split()[0]}
    mods = imported_modules(script_path)
    for name in ("numpy", "scipy", "mpmath"):
        if name in mods:
            env[name] = __import__(name).__version__
    return env


def env_warnings(env):
    return ["%s %s differs from the pinned %s" % (k, v, PINNED_ENV[k])
            for k, v in env.items() if k in PINNED_ENV and v != PINNED_ENV[k]]


# ----------------------------------------------------------------------------------------------- writer

class Tv:
    """One test vector being built: meta, cases, data files."""

    def __init__(self, emitter, tv_id, title, models, evidence, tag, script, source=None):
        if not TV_ID_RE.match(tv_id):
            raise TvError("bad TV ID %r" % tv_id)
        self.em = emitter
        self.id = tv_id
        self.title = title
        self.models = list(models)
        self.evidence = evidence
        self.tag = tag
        self.script = script
        self.source = source
        self.cases = []
        self.data = []  # (rel path, bytes, format)

    def case(self, name, input, expected, tolerance, stat=None, calib=None, post_hoc=None):
        for k in list(input) + list(expected):
            check_key(k)
            if k.endswith(HEX_SUFFIX):
                raise TvError("%s %s: key %s ends with %s (reserved for hex twins)" % (self.id, name, k, HEX_SUFFIX))
        for k in expected:
            if k in TOL_KEYS:
                raise TvError("%s %s: expected key %s collides with a tolerance field name" % (self.id, name, k))
        if any(c["name"] == name for c in self.cases):
            raise TvError("%s: duplicate case name %r" % (self.id, name))
        c = {"name": name, "input": dict(input), "expected": dict(expected), "tolerance": tolerance}
        if stat is not None:
            c["stat"] = stat
        if calib is not None:
            c["calib"] = bool(calib)
        if post_hoc is not None:
            c["post_hoc"] = bool(post_hoc)
        self.cases.append(c)
        return c

    def data_json(self, name, obj):
        """Add tests/vectors/data/<name> holding obj as JSON (shortest round-trip reals, LF, no BOM)."""
        text = json.dumps(obj, ensure_ascii=False, separators=(",", ":"), allow_nan=False) + "\n"
        return self._data(name, text.encode("utf-8"), "JSON")

    def data_csv(self, name, text):
        return self._data(name, text.encode("utf-8"), "CSV")

    def data_bytes(self, name, data, fmt):
        """Add tests/vectors/data/<name> holding exactly these bytes (a file the spec prints byte for byte)."""
        if fmt not in ("JSON", "CSV"):
            raise TvError("data format %r is neither JSON nor CSV" % fmt)
        return self._data(name, bytes(data), fmt)

    def _data(self, name, data, fmt):
        if "/" in name or "\\" in name or not re.match(r"^[A-Za-z0-9_.-]+$", name):
            raise TvError("bad data file name %r" % name)
        rel = DATA_DIR + name
        self.data.append((rel, data, fmt))
        return rel

    def render(self):
        root = self.em.root
        script_abs = os.path.join(root, self.script)
        env = generation_env(script_abs)
        lines = ["[meta]",
                 "id = " + string_text(self.id),
                 "format_version = " + string_text(FORMAT_VERSION),
                 "title = " + string_text(self.title),
                 "models = " + value_text(self.models),
                 "evidence = " + string_text(self.evidence),
                 "tag = " + string_text(self.tag)]
        if self.source is not None:
            lines.append("source = " + string_text(self.source))
        lines += ["", "[meta.generator]",
                  "script = " + string_text(self.script),
                  "script_sha256 = " + string_text(sha256_file(script_abs)),
                  "env = " + value_text(env)]
        for c in self.cases:
            lines += ["", "[[case]]", "name = " + string_text(c["name"])]
            for flag in ("calib", "post_hoc"):
                if flag in c:
                    lines.append(flag + " = " + value_text(c[flag]))
            lines += ["", "[case.input]"]
            lines += ["%s = %s" % (k, value_text(v)) for k, v in c["input"].items()]
            lines += ["", "[case.expected]"]
            for k, v in c["expected"].items():
                lines.append("%s = %s" % (k, value_text(v)))
                t = tolerance_of(c["tolerance"], k)
                if t is not None and t.get("mode") in ("EXACT", "ULP") and has_float(v):
                    lines.append("%s%s = %s" % (k, HEX_SUFFIX, value_text(hex_twin(v))))
            lines += ["", "[case.tolerance]"]
            t = c["tolerance"]
            if is_single_tolerance(t):
                lines += ["%s = %s" % (k, value_text(t[k])) for k in TOL_KEYS if k in t]
            else:
                lines += ["%s = %s" % (k, value_text({f: v[f] for f in TOL_KEYS if f in v})) for k, v in t.items()]
            if "stat" in c:
                lines += ["", "[case.stat]"] + ["%s = %s" % (k, value_text(v)) for k, v in c["stat"].items()]
        for rel, data, fmt in sorted(self.data, key=lambda d: d[0].encode("utf-8")):
            lines += ["", "[[data]]", "path = " + string_text(rel),
                      "sha256 = " + string_text(hashlib.sha256(data).hexdigest()),
                      "format = " + string_text(fmt)]
        return "\n".join(lines) + "\n", env

    def write(self):
        text, env = self.render()
        root = self.em.root
        for rel, data, _ in self.data:
            p = os.path.join(root, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(data)
        path = os.path.join(root, "tests", "vectors", self.id + ".toml")
        with open(path, "wb") as f:
            f.write(text.encode("utf-8"))
        errors = check_file(path, root)
        if errors:
            raise TvError("%s fails the schema check:\n  " % self.id + "\n  ".join(errors))
        for w in env_warnings(env):
            print("warning: %s: %s" % (self.id, w), file=sys.stderr)
        return path


# ----------------------------------------------------------------------------------------------- emitter

class Emitter:
    """Context of one chapter emitter: tree root, spec folder, generator runs cached under out/tools/<chapter>."""

    def __init__(self, chapter, argv=None):
        argv = sys.argv[1:] if argv is None else argv
        self.root = tree_root(argv[argv.index("--root") + 1] if "--root" in argv else None)
        self.spec = argv[argv.index("--spec") + 1] if "--spec" in argv else spec_dir(self.root)
        self.only = set(argv[argv.index("--only") + 1].split(",")) if "--only" in argv else None
        self.chapter = chapter
        self.cache = os.path.join(self.root, "out", "tools", chapter)
        self.written = []
        self.spot_count = 0

    def wants(self, tv_id):
        return self.only is None or tv_id in self.only

    def tv(self, tv_id, title, models, evidence, tag, script, source=None):
        return Tv(self, tv_id, title, models, evidence, tag, script, source)

    def run(self, script, args=()):
        """Run a generator with python -I from its own cache folder; return (stdout text, folder).

        The folder name carries the script SHA-256, so a changed script runs again and an unchanged one does not.
        Generators that write files into the current folder or into --out DIR write them there. The command is the
        one of the generator's header (python -I) plus -X utf8, which changes only the text encoding of its output."""
        sha = sha256_file(os.path.join(self.root, script))
        stem = os.path.splitext(os.path.basename(script))[0]
        folder = os.path.join(self.cache, "%s.%s" % (stem, sha[:16]))
        done = os.path.join(folder, "stdout.txt")
        if not os.path.isfile(done):
            os.makedirs(folder, exist_ok=True)
            # -X utf8 fixes the encoding of the generator's stdout (paths it prints may hold non-ASCII text).
            cmd = [sys.executable, "-I", "-X", "utf8", os.path.join(self.root, script)] + [a.replace("{out}", folder) for a in args]
            print("running %s" % script, file=sys.stderr, flush=True)
            res = subprocess.run(cmd, cwd=folder, capture_output=True)
            if res.returncode != 0:
                raise TvError("%s failed (%d):\n%s" % (script, res.returncode, res.stderr.decode("utf-8", "replace")))
            with open(done + ".tmp", "wb") as f:
                f.write(res.stdout)
            os.replace(done + ".tmp", done)
        with open(done, "rb") as f:
            return f.read().decode("utf-8").replace("\r\n", "\n"), folder  # Windows text-mode stdout

    def run_json(self, script, args=()):
        text, _ = self.run(script, args)
        return json.loads(text)

    def doc(self, name):
        return SpecDoc(os.path.join(self.spec, name))

    def spot(self, printed, value, where):
        spot(printed, value, where)
        self.spot_count += 1

    def emit(self, tv):
        self.written.append(tv.write())

    def finish(self):
        print("%s: %d TV files, %d spot checks" % (self.chapter, len(self.written), self.spot_count))


# ----------------------------------------------------------------------------------------------- spot check

class SpecDoc:
    """A spec chapter as lines, with section and pipe-table access for the spot check."""

    def __init__(self, path):
        with open(path, encoding="utf-8") as f:
            self.lines = f.read().split("\n")
        self.name = os.path.basename(path)

    def find(self, pattern, start=0):
        rx = re.compile(pattern)
        for i in range(start, len(self.lines)):
            if rx.search(self.lines[i]):
                return i
        raise TvError("%s: no line matches %r after line %d" % (self.name, pattern, start + 1))

    def section(self, pattern, end=r"^(#{1,6} |\*\*TV-|---\s*$)"):
        """Lines from the first line matching `pattern` up to the next heading, bold TV head or rule."""
        i = self.find(pattern)
        rx = re.compile(end)
        j = i + 1
        while j < len(self.lines) and not rx.search(self.lines[j]):
            j += 1
        return self.lines[i:j]

    @staticmethod
    def tables(lines):
        """Pipe tables in `lines`: each a list of rows (header first, separator dropped), cells stripped. Every row
        must have the header's number of cells, so that a lost or extra cell stops the emitter."""
        out, cur = [], None
        for ln in lines:
            s = ln.strip()
            if s.startswith("|") and s.endswith("|"):
                cells = [c.strip() for c in split_cells(s[1:-1])]
                if all(re.fullmatch(r":?-{3,}:?", c) for c in cells):
                    continue
                cur = cur if cur is not None else []
                if cur and len(cells) != len(cur[0]):
                    raise TvError("table row %r has %d cells, its header %d" % (s, len(cells), len(cur[0])))
                cur.append(cells)
            else:
                if cur:
                    out.append(cur)
                cur = None
        if cur:
            out.append(cur)
        return out

    def table(self, pattern, index=0):
        """Rows (without the header) of the index-th table of the section headed by `pattern`."""
        ts = self.tables(self.section(pattern))
        if index >= len(ts):
            raise TvError("%s: section %r has %d tables" % (self.name, pattern, len(ts)))
        return ts[index][1:]


def split_cells(s):
    cells, cur, tick, dollar = [], [], False, False
    for ch in s:
        if ch == "`":
            tick = not tick
        elif ch == "$" and not tick:
            dollar = not dollar
        if ch == "|" and not tick and not dollar:
            cells.append("".join(cur))
            cur = []
        else:
            cur.append(ch)
    cells.append("".join(cur))
    return cells


_NUM_RE = re.compile(r"-?0x[0-9a-fA-F.]+p[+-]?\d+|(?<![\w.])[0-9a-f]{16}(?![\w])|"
                     r"(?<![\w.])-?(?:\d{1,3}(?: \d{3})+(?!\d)|\d+)(?:\.\d+)?(?:e[+-]?\d+)?")


def normalize_printed(text):
    s = text.replace("\u2212", "-").replace("\u2009", " ").replace("\u202f", " ").replace("`", "")
    s = re.sub(r"\\times\s*10\^\{?(-?\d+)\}?", r"e\1", s)
    s = re.sub(r"(\d)\s*×\s*10\^\{?(-?\d+)\}?", r"\1e\2", s)
    return s.replace("$", "").strip()


def numbers(text):
    """The printed number tokens of a table cell, in order (hex reals, 16-digit hex, decimals)."""
    return [m.group(0) for m in _NUM_RE.finditer(normalize_printed(text))]


def paired(printed, values, where):
    """The printed items of the spec (rows, cells or numbers) side by side with the emitted values they are compared
    with. Both sides must have the same length, so that a missing or extra printed field stops the emitter instead of
    shortening the comparison."""
    printed, values = list(printed), list(values)
    if len(printed) != len(values):
        raise TvError("%s: the spec prints %d items, the emitter compares %d" % (where, len(printed), len(values)))
    return list(zip(printed, values))


def spot(printed, value, where=""):
    """Check that the printed spec number equals `value` rounded to the printed digits.

    Hex reals compare bit for bit, 16 hex digits compare as a uint64, integers exactly, other decimals within
    half a unit of the last printed digit (exact decimal arithmetic on the binary64 value)."""
    p = normalize_printed(printed).replace(" ", "")
    ok = True
    if re.fullmatch(r"-?0x[0-9a-fA-F.]+p[+-]?\d+", p):
        ok = isinstance(value, float) and f64_bits(float.fromhex(p)) == f64_bits(value)
    elif re.fullmatch(r"[0-9a-f]{16}", p) and isinstance(value, int) and not isinstance(value, bool):
        ok = "%016x" % value == p
    else:
        try:
            d = Decimal(p)
        except ArithmeticError:
            raise TvError("%s: printed %r is not a number" % (where, printed))
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            ok = False
        elif isinstance(value, int) or ("." not in p and "e" not in p.lower() and float(value).is_integer()):
            ok = Decimal(value) == d
        else:
            q = d.as_tuple().exponent
            ok = abs(Decimal(value) - d) <= Decimal(5).scaleb(q - 1)
    if not ok:
        raise TvError("spot check %s: spec prints %s, emitted value is %r" % (where, printed, value))


_EXPR_OK = re.compile(r"^[0-9.+\-*/() pie]*$")


def spot_expr(printed, value, where=""):
    """Spot check of a printed closed-form expression such as $2^{16}\\cdot2+9$, 1/12 or $(2\\pi)^2/12$.

    Integers must match exactly; reals within 4 ulp of the binary64 evaluation of the printed expression."""
    s = normalize_printed(printed)
    s = s.replace("\\cdot", "*").replace("\\,", "*").replace("\\pi", "pi").replace("π", "pi").replace(" ", "")
    s = re.sub(r"\^\{([^}]*)\}", r"**(\1)", s).replace("^", "**")
    s = re.sub(r"(\d)\(", r"\1*(", s)
    if not _EXPR_OK.match(s):
        raise TvError("%s: printed expression %r is outside the spot-check grammar" % (where, printed))
    got = eval(s, {"__builtins__": {}}, {"pi": math.pi})  # grammar restricted above
    if isinstance(value, int) and not isinstance(value, bool):
        ok = isinstance(got, int) and got == value
    else:
        ok = abs(float(got) - value) <= 4 * math.ulp(value)
    if not ok:
        raise TvError("spot check %s: spec prints %s = %r, emitted value is %r" % (where, printed, got, value))


def import_script(root, rel):
    """Import a generator or reference module from the tree without writing bytecode."""
    import importlib.util
    sys.dont_write_bytecode = True
    path = os.path.join(root, rel)
    folder = os.path.dirname(path)
    if folder not in sys.path:
        sys.path.insert(0, folder)
    name = os.path.splitext(os.path.basename(rel))[0]
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return mod


# ----------------------------------------------------------------------------------------------- freeze hash

def jcs_number(x):
    """ECMAScript Number-to-string of a finite binary64 (RFC 8785 sec. 3.2.2.3); -0 -> 0."""
    if not math.isfinite(x):
        raise TvError("non-finite number in JCS")
    if x == 0.0:
        return "0"
    r = repr(abs(x))
    m = re.fullmatch(r"(\d+)(?:\.(\d+))?(?:e([+-]\d+))?", r)
    intp, frac, e10 = m.group(1), m.group(2) or "", int(m.group(3) or 0)
    alld = intp + frac
    lz = len(alld) - len(alld.lstrip("0"))
    digits = alld.lstrip("0").rstrip("0")
    n = len(intp) - lz + e10
    k = len(digits)
    if k <= n <= 21:
        s = digits + "0" * (n - k)
    elif 0 < n <= 21:
        s = digits[:n] + "." + digits[n:]
    elif -6 < n <= 0:
        s = "0." + "0" * (-n) + digits
    else:
        e = n - 1
        s = digits[0] + ("." + digits[1:] if k > 1 else "") + "e" + ("+" if e >= 0 else "-") + str(abs(e))
    return ("-" if x < 0 else "") + s


def jcs(v):
    """RFC 8785 text of the J image of a TOML value (CH10 EQ-10-002: integers -> decimal strings)."""
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        return json.dumps(str(v))
    if isinstance(v, float):
        return jcs_number(v)
    if isinstance(v, str):
        return json.dumps(v, ensure_ascii=False)
    if isinstance(v, list):
        return "[" + ",".join(jcs(x) for x in v) + "]"
    if isinstance(v, dict):
        keys = sorted(v, key=lambda s: s.encode("utf-16-be"))
        return "{" + ",".join(json.dumps(k, ensure_ascii=False) + ":" + jcs(v[k]) for k in keys) + "}"
    raise TvError("value of type %s has no J image" % type(v).__name__)


def freeze_hash(doc):
    """SHA-256 of JCS(J({"cases": [...], "data": [...]})) of a parsed TV file (CH14 14.1.4)."""
    cases = [{k: c[k] for k in CASE_KEYS if k in c} for c in doc.get("case", [])]
    data = sorted(({"path": d["path"], "sha256": d["sha256"]} for d in doc.get("data", [])),
                  key=lambda d: d["path"].encode("utf-8"))
    return hashlib.sha256(jcs({"cases": cases, "data": data}).encode("utf-8")).hexdigest()


# ----------------------------------------------------------------------------------------------- schema check

def _check_tolerance_table(t, where, errors):
    if not isinstance(t, dict):
        errors.append("%s: tolerance is not a table" % where)
        return None
    for k in t:
        if k not in TOL_KEYS:
            errors.append("%s: unknown tolerance field %s" % (where, k))
    mode = t.get("mode")
    if mode not in MODES:
        errors.append("%s: mode %r not in %s" % (where, mode, MODES))
    if t.get("basis") not in BASES:
        errors.append("%s: basis %r not in %s" % (where, t.get("basis"), BASES))
    for k in ("abs", "rel"):
        if k in t and (isinstance(t[k], bool) or not isinstance(t[k], (int, float)) or t[k] < 0):
            errors.append("%s: %s must be a non-negative number" % (where, k))
    if "ulp" in t and (isinstance(t["ulp"], bool) or not isinstance(t["ulp"], int) or t["ulp"] < 0):
        errors.append("%s: ulp must be a non-negative integer" % where)
    if mode == "ULP" and "ulp" not in t:
        errors.append("%s: mode ULP needs ulp" % where)
    if mode == "TOL" and "abs" not in t and "rel" not in t:
        errors.append("%s: mode TOL needs abs or rel" % where)
    return mode


def _hex_matches(v, h):
    if isinstance(v, float):
        try:
            return isinstance(h, str) and f64_bits(float.fromhex(h)) == f64_bits(v)
        except (ValueError, OverflowError):
            return False
    if isinstance(v, list):
        return isinstance(h, list) and len(h) == len(v) and all(_hex_matches(a, b) for a, b in zip(v, h))
    return False


def check_doc(doc, file_id, root):
    """Violations of the CH14 14.1.6 schema and of the tests/vectors/README.md conventions."""
    errors = []
    for k in doc:
        if k not in ("meta", "case", "data"):
            errors.append("unknown top-level key %s" % k)
    meta = doc.get("meta")
    if not isinstance(meta, dict):
        return errors + ["missing [meta]"]
    for k in meta:
        if k not in META_KEYS:
            errors.append("unknown meta key %s" % k)
    for k in ("id", "format_version", "title", "models", "evidence", "tag", "generator"):
        if k not in meta:
            errors.append("missing meta.%s" % k)
    if meta.get("id") != file_id:
        errors.append("meta.id %r differs from the file name %r" % (meta.get("id"), file_id))
    if meta.get("format_version") != FORMAT_VERSION:
        errors.append("meta.format_version must be %r" % FORMAT_VERSION)
    if not isinstance(meta.get("title"), str) or "\n" in meta.get("title", ""):
        errors.append("meta.title must be a one-line string")
    if not isinstance(meta.get("models"), list) or not all(isinstance(m, str) for m in meta.get("models", [])):
        errors.append("meta.models must be an array of strings")
    if meta.get("evidence") not in EVIDENCE:
        errors.append("meta.evidence %r not in %s" % (meta.get("evidence"), EVIDENCE))
    if meta.get("tag") not in TAGS:
        errors.append("meta.tag %r not in %s" % (meta.get("tag"), TAGS))
    if meta.get("evidence") == "PUBLISHED" and not isinstance(meta.get("source"), str):
        errors.append("meta.source is required for PUBLISHED evidence")
    if "adr" in meta and (not isinstance(meta["adr"], list) or not all(isinstance(a, str) for a in meta["adr"])):
        errors.append("meta.adr must be an array of strings")
    gen = meta.get("generator")
    if isinstance(gen, dict):
        for k in gen:
            if k not in GENERATOR_KEYS:
                errors.append("unknown meta.generator key %s" % k)
        script = gen.get("script")
        if not isinstance(script, str):
            errors.append("missing meta.generator.script")
        else:
            p = os.path.join(root, script)
            if not os.path.isfile(p):
                errors.append("generator script %s does not exist" % script)
            elif gen.get("script_sha256") != sha256_file(p):
                errors.append("meta.generator.script_sha256 differs from the SHA-256 of %s" % script)
        env = gen.get("env")
        if not isinstance(env, dict) or "python" not in env:
            errors.append("meta.generator.env must be a table with python")
        else:
            for k, v in env.items():
                if k not in ENV_KEYS or not isinstance(v, str):
                    errors.append("meta.generator.env.%s is not a known version string" % k)
        if "oracle_tables" in gen and not isinstance(gen["oracle_tables"], list):
            errors.append("meta.generator.oracle_tables must be an array")
    elif gen is not None:
        errors.append("meta.generator must be a table")
    cases = doc.get("case")
    if not isinstance(cases, list) or not cases:
        return errors + ["missing [[case]]"]
    names = set()
    for i, c in enumerate(cases):
        where = "case %d (%s)" % (i, c.get("name"))
        for k in c:
            if k not in CASE_KEYS:
                errors.append("%s: unknown key %s" % (where, k))
        for k in ("name", "input", "expected", "tolerance"):
            if k not in c:
                errors.append("%s: missing %s" % (where, k))
        if c.get("name") in names:
            errors.append("%s: duplicate case name" % where)
        names.add(c.get("name"))
        for k in ("calib", "post_hoc"):
            if k in c and not isinstance(c[k], bool):
                errors.append("%s: %s must be a boolean" % (where, k))
        exp, t = c.get("expected"), c.get("tolerance")
        if not isinstance(c.get("input"), dict) or not isinstance(exp, dict) or t is None:
            continue
        keys = [k for k in exp if not (k.endswith(HEX_SUFFIX) and k[:-len(HEX_SUFFIX)] in exp)]
        if is_single_tolerance(t):
            _check_tolerance_table(t, where, errors)
        elif isinstance(t, dict):
            for k in t:
                if k not in keys:
                    errors.append("%s: tolerance for unknown expected key %s" % (where, k))
        for k in keys:
            if k.endswith(HEX_SUFFIX):
                errors.append("%s: %s has no base key" % (where, k))
                continue
            tk = tolerance_of(t, k) if isinstance(t, dict) else None
            if tk is None:
                errors.append("%s: no tolerance for expected key %s" % (where, k))
                continue
            mode = _check_tolerance_table(tk, "%s.%s" % (where, k), errors) if not is_single_tolerance(t) else t.get("mode")
            twin = exp.get(k + HEX_SUFFIX)
            if mode in ("EXACT", "ULP") and has_float(exp[k]):
                if not _hex_matches(exp[k], twin):
                    errors.append("%s: %s%s missing or not equal to the bits of %s" % (where, k, HEX_SUFFIX, k))
            elif twin is not None:
                errors.append("%s: %s%s present although %s is not a real under EXACT/ULP" % (where, k, HEX_SUFFIX, k))
            if mode == "STAT" and not isinstance(c.get("stat"), dict):
                errors.append("%s: mode STAT needs case.stat" % where)
        st = c.get("stat")
        if st is not None:
            for k in ("class", "test", "n", "theta_ref", "b0", "units", "key_entity"):
                if k not in st:
                    errors.append("%s: missing stat.%s" % (where, k))
            if st.get("class") not in STAT_CLASSES:
                errors.append("%s: stat.class not in %s" % (where, STAT_CLASSES))
            if st.get("test") not in STAT_TESTS:
                errors.append("%s: stat.test not in %s" % (where, STAT_TESTS))
    data = doc.get("data", [])
    if "data" in doc and (not isinstance(data, list) or not data):
        errors.append("[[data]] present but empty")
        data = []
    paths = []
    for d in data:
        p = d.get("path")
        if not isinstance(p, str) or not p.startswith(DATA_DIR):
            errors.append("data path %r is not under %s" % (p, DATA_DIR))
            continue
        for k in d:
            if k not in ("path", "sha256", "format"):
                errors.append("data %s: unknown key %s" % (p, k))
        if d.get("format") not in ("JSON", "CSV"):
            errors.append("data %s: format must be JSON or CSV" % p)
        fp = os.path.join(root, p)
        if not os.path.isfile(fp):
            errors.append("data file %s does not exist" % p)
        elif d.get("sha256") != sha256_file(fp):
            errors.append("data %s: sha256 differs from the file" % p)
        paths.append(p.encode("utf-8"))
    if paths != sorted(paths) or len(set(paths)) != len(paths):
        errors.append("[[data]] paths are not unique and in byte order")
    return errors


def check_file(path, root):
    with open(path, "rb") as f:
        raw = f.read()
    errors = []
    if raw.startswith(b"\xef\xbb\xbf") or b"\r" in raw:
        errors.append("file must be UTF-8 without BOM and with LF line ends")
    try:
        doc = tomllib.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, tomllib.TOMLDecodeError) as e:
        return errors + ["not TOML 1.0: %s" % e]
    return errors + check_doc(doc, os.path.splitext(os.path.basename(path))[0], root)


def tv_files(root):
    d = os.path.join(root, "tests", "vectors")
    return sorted(os.path.join(d, n) for n in os.listdir(d) if n.endswith(".toml") and TV_ID_RE.match(n[:-5]))


def main(argv):
    if not argv or argv[0] not in ("check", "freeze"):
        print(__doc__)
        return 2
    root = tree_root(argv[argv.index("--root") + 1] if "--root" in argv else None)
    bad = 0
    for p in tv_files(root):
        if argv[0] == "check":
            errs = check_file(p, root)
            for e in errs:
                print("%s: %s" % (os.path.basename(p), e))
            bad += bool(errs)
        else:
            with open(p, "rb") as f:
                doc = tomllib.loads(f.read().decode("utf-8"))
            print("%s\tTV\t%s" % (doc["meta"]["id"], freeze_hash(doc)))
    if argv[0] == "check":
        print("%d TV files, %d with violations" % (len(tv_files(root)), bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
