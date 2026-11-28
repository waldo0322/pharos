# SPDX-License-Identifier: MIT
"""Deterministic TOML writer for the generated registry and schema files.

Values are Python int (TOML integer), float (TOML float, shortest round-trip text), bool, str, list (one-line
array) and dict (inline table, keys in insertion order). Tables and arrays of tables are written by the caller with
header lines; this module only spells keys and values. Output is UTF-8 with LF line ends.
"""
import math
import re

_BARE = re.compile(r"^[A-Za-z0-9_-]+$")


def key(k):
    return k if _BARE.match(k) else string(k)


def string(s):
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
        elif o < 0x20 or o == 0x7F:
            out.append("\\u%04X" % o)
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def real(x):
    if not math.isfinite(x):
        raise ValueError("non-finite real")
    if x == 0.0:
        return "0.0"
    t = repr(float(x))
    if "e" in t:
        mant, exp = t.split("e")
        t = mant + "e" + exp
    if "." not in t and "e" not in t and "inf" not in t:
        t += ".0"
    return t


def value(v):
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        return str(v)
    if isinstance(v, float):
        return real(v)
    if isinstance(v, str):
        return string(v)
    if isinstance(v, list):
        return "[" + ", ".join(value(x) for x in v) + "]"
    if isinstance(v, dict):
        if not v:
            return "{}"
        return "{ " + ", ".join(key(k) + " = " + value(x) for k, x in v.items()) + " }"
    raise TypeError("unsupported value %r" % (v,))


def assign(k, v, indent=""):
    return indent + key(k) + " = " + value(v) + "\n"
