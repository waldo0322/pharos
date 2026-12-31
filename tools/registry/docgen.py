# SPDX-License-Identifier: MIT
"""Parameter table and key index cells of the published specification."""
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
INDEX_HEADER = ["Key", "Type", "Unit", "Default", "Allowed range", "Explained in", "Layer"]
DASH = "\u2014"
PLACEHOLDER = "<s>"
STANDARD_CLASS = "aircraft"

UNIT_MAP = {
    "-": DASH, "us": "\u00b5s", "s": "s", "m": "m", "km": "km", "mps": "m/s", "mps2": "m/s\u00b2",
    "mps3": "m/s\u00b3", "rad": "rad", "radps": "rad/s", "deg": "deg", "db": "dB", "dbsm": "dBsm",
    "m2": "m\u00b2", "m3ps2": "m\u00b3/s\u00b2", "m2ps4": "m\u00b2/s\u2074", "rad2ps2": "rad\u00b2/s\u00b2",
    "hz": "Hz", "j": "J", "w": "W", "k": "K", "jpk": "J/K", "prad": "rad\u207b\u00b9", "perm": "m\u207b\u00b9",
    "per_s": "s\u207b\u00b9", "kgpm2": "kg/m\u00b2", "bytes": "byte",
}

_PIPE = re.compile(r"(?<!\\)\|")
_CLASS_KEY = re.compile(r"^track_class\.([^.<>*]+)\.(.+)$")
_LEN = re.compile(r"^(\d+)-(\d+)$")


class DocError(R.InputError):
    """An owner value cannot be rendered in a table."""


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


def condition(expr):
    expr = re.sub(r"\b(?:key|variant) ", "", expr)
    return _code(expr.replace(" and ", "` and `").replace(" or ", "` or `"))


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
        return "None; required if " + condition(rif)
    if not has_default and dif is not None and (opt != (rif is not None)):
        parts = ["%s if %s" % (literal(x["value"], typ), condition(x["when"])) for x in dif]
        parts.append("otherwise none" if rif is None else "required if " + condition(rif))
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


def per_class(param, fn):
    """A cell of a parameter declared per class: every documented class, then the other classes."""
    base = fn(param, param["type"])
    shown = param.get("class_values", [])
    if not shown:
        return base
    parts = ["%s: %s" % (cv["class"], fn(_merged(param, cv), param["type"])) for cv in shown]
    parts.append("other classes: " + base)
    return "; ".join(parts)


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


def param_cells(target, index):
    """Cells defined by the registry or structural schema."""
    rec = target.fields()
    typ = rec["type"]
    out = {"Unit": unit_cell(rec["unit"]), "Type": _code(typ), "Layer": _code(layer_cell(rec))}
    for field, render in (("Default", default_cell), ("Allowed range", range_cell)):
        if index:
            text = per_class(rec, render)
        else:
            text = render(rec, typ)
            if rec.get("class_values"):
                aircraft = Target("class", target.key, rec, STANDARD_CLASS).fields()
                second = render(aircraft, typ)
                if second != text:
                    text = ("None" if text == "None; required" else text) + "<br>" + second
        out[field] = text
    if not index and target.kind != "struct":
        out["Tag"] = tag_cell(rec)
    return out


def index_members(owners):
    """Active built-in registry settings that a file can supply."""
    return {k for k, p in owners.params.items() if p.get("files") and owners.param_entry[k]["status"] == "ACTIVE"
            and not R.is_extension(owners.param_entry[k]["id"])}


def raw_cells(body):
    """Raw cell texts of a row line (between unescaped pipes), or None when the line is not a table row."""
    core = body.rstrip()
    if len(core) < 2 or not core.startswith("|"):
        return None
    parts = _PIPE.split(core)
    if len(parts) < 3 or parts[0] != "" or parts[-1] != "":
        return None
    return parts[1:-1]
