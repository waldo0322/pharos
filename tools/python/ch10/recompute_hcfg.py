# SPDX-License-Identifier: MIT
"""recompute_hcfg.py -- configuration hash H_cfg (CH10 EQ-10-002, EQ-10-003) of resolved configuration files,
computed from their bytes alone: TOML, the exclusion set X and the pruning rule of CH10 10.1.9 (written here from
that text, not read from the schema), J of EQ-10-002, RFC 8785 JCS with the number text of 10.1.9, SHA-256. It also
prints the hash of the whole tree without X removed (CH02 EQ-02-002, h_cfg).

Each argument is a config.resolved.toml, or a run folder: then its config.resolved.toml is hashed and the two values
are compared with config.hash_cell (H_cfg) and config.hash (h_cfg) of the folder's manifest.json (CH12 12.7.1). The
exit code is 1 when a run folder disagrees.

Run: python -I -B tools/python/ch10/recompute_hcfg.py <file or run folder> ...   (standard library only)
"""
import hashlib
import json
import os
import sys
import tomllib
from decimal import Decimal

sys.stdout.reconfigure(encoding="utf-8")

META_X = ("title", "description", "id", "presets", "resolution", "resolved_from", "generator", "campaign")


def es_number(x):
    """10.1.9: shortest round-trip digits d1..dk and exponent n with |x| = 0.d1..dk x 10^n, ECMAScript layout."""
    if x == 0:
        return "0"
    sign = "-" if x < 0 else ""
    t = Decimal(repr(abs(x))).as_tuple()
    digits = "".join(str(d) for d in t.digits).lstrip("0")
    exp = t.exponent
    while len(digits) > 1 and digits.endswith("0"):
        digits = digits[:-1]
        exp += 1
    k = len(digits)
    n = k + exp
    if k <= n <= 21:
        return sign + digits + "0" * (n - k)
    if 0 < n <= 21:
        return sign + digits[:n] + "." + digits[n:]
    if -6 < n <= 0:
        return sign + "0." + "0" * (-n) + digits
    e = n - 1
    return sign + digits[0] + ("." + digits[1:] if k > 1 else "") + "e" + ("+" if e >= 0 else "-") + str(abs(e))


def jcs_string(s):
    out = ['"']
    for ch in s:
        o = ord(ch)
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        elif o in (8, 9, 10, 12, 13):
            out.append({8: "\\b", 9: "\\t", 10: "\\n", 12: "\\f", 13: "\\r"}[o])
        elif o < 0x20:
            out.append("\\u%04x" % o)
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def jcs(v):
    """JCS of J(v): integers become JSON strings (EQ-10-002), members in UTF-16 code unit order."""
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        return '"%d"' % v
    if isinstance(v, float):
        return es_number(v)
    if isinstance(v, str):
        return jcs_string(v)
    if isinstance(v, list):
        return "[" + ",".join(jcs(x) for x in v) + "]"
    if isinstance(v, dict):
        keys = sorted(v, key=lambda s: s.encode("utf-16-be"))
        return "{" + ",".join(jcs_string(k) + ":" + jcs(v[k]) for k in keys) + "}"
    raise TypeError(type(v))


def remove_x(c):
    """C without X. A table emptied by a removal goes; a table that was empty before stays; array lengths stay."""

    def drop(table, key):
        if key in table:
            del table[key]
            return True
        return False

    def prune(table, emptied):
        for k in list(table):
            if k in emptied and isinstance(table[k], dict) and not table[k]:
                del table[k]

    c = json.loads(json.dumps(c))
    emptied = set()
    meta = c.get("meta")
    if isinstance(meta, dict) and any([drop(meta, k) for k in META_X]):
        emptied.add("meta")
    run = c.get("run")
    if isinstance(run, dict) and any([drop(run, k) for k in ("master_seed", "index")]):
        emptied.add("run")
    drop(c, "logging")
    policy = c.get("policy")
    if isinstance(policy, dict) and drop(policy, "name"):
        emptied.add("policy")
    for arr, keys in (("target", ("label", "origin", "derived")), ("target_group", ("label",))):
        for e in c.get(arr, []):
            for k in keys:
                drop(e, k)
    prune(c, emptied)
    return c


def hashes(path):
    with open(path, "rb") as f:
        tree = tomllib.loads(f.read().decode("utf-8"))
    h_cfg = hashlib.sha256(jcs(remove_x(tree)).encode("utf-8")).hexdigest()
    whole = hashlib.sha256(jcs(tree).encode("utf-8")).hexdigest()
    return h_cfg, whole


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    bad = 0
    for arg in argv:
        if os.path.isdir(arg):
            h_cfg, whole = hashes(os.path.join(arg, "config.resolved.toml"))
            with open(os.path.join(arg, "manifest.json"), encoding="utf-8") as f:
                config = json.load(f)["config"]
            same = h_cfg == config["hash_cell"] and whole == config["hash"]
            bad += 0 if same else 1
            print("%s  H_cfg %s  h_cfg %s  %s" % (arg, h_cfg, whole, "same as the manifest" if same else "DIFFERENT"))
        else:
            h_cfg, whole = hashes(arg)
            print("%s  H_cfg %s  h_cfg(whole tree) %s" % (arg, h_cfg, whole))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
