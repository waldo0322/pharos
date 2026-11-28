# SPDX-License-Identifier: MIT
# arc_common.py -- shared helpers for the CH02 test vectors (independent of the CH10/CH12 scripts)
# JSON mapping J (CH10 EQ-10-002), RFC 8785 JCS serialisation, SHA-256.
import hashlib
from decimal import Decimal


def es_number(x: float) -> str:
    """ECMAScript Number::toString for a finite binary64 (RFC 8785 sec. 3.2.2.3)."""
    if x != x or x in (float('inf'), float('-inf')):
        raise ValueError('NaN/Inf not allowed')
    if x == 0.0:
        return '0'
    sign = '-' if x < 0 else ''
    d = Decimal(repr(abs(x)))           # repr() is the shortest decimal that reads back to x
    t = d.as_tuple()
    digits = list(t.digits)
    exp = t.exponent
    while len(digits) > 1 and digits[-1] == 0:
        digits.pop(); exp += 1
    s = ''.join(str(c) for c in digits)
    k = len(s)
    n = k + exp                          # value = 0.s * 10^n
    if k <= n <= 21:
        out = s + '0' * (n - k)
    elif 0 < n <= 21:
        out = s[:n] + '.' + s[n:]
    elif -6 < n <= 0:
        out = '0.' + '0' * (-n) + s
    else:
        e = n - 1
        es = ('+' if e >= 0 else '-') + str(abs(e))
        out = (s if k == 1 else s[0] + '.' + s[1:]) + 'e' + es
    return sign + out


def jcs_string(s: str) -> str:
    out = ['"']
    for ch in s:
        o = ord(ch)
        if ch == '"': out.append('\\"')
        elif ch == '\\': out.append('\\\\')
        elif o == 0x08: out.append(r'\b')
        elif o == 0x09: out.append(r'\t')
        elif o == 0x0A: out.append(r'\n')
        elif o == 0x0C: out.append(r'\f')
        elif o == 0x0D: out.append(r'\r')
        elif o < 0x20: out.append(r'\u%04x' % o)
        else: out.append(ch)
    out.append('"')
    return ''.join(out)


def jcs(v) -> str:
    """RFC 8785 canonical JSON text of a JSON value tree (dict, list, str, bool, None, float)."""
    if v is None: return 'null'
    if v is True: return 'true'
    if v is False: return 'false'
    if isinstance(v, str): return jcs_string(v)
    if isinstance(v, float): return es_number(v)
    if isinstance(v, int): raise TypeError('integers must be mapped to strings by J first')
    if isinstance(v, list): return '[' + ','.join(jcs(e) for e in v) + ']'
    if isinstance(v, dict):
        keys = sorted(v.keys(), key=lambda k: k.encode('utf-16-be'))
        return '{' + ','.join(jcs_string(k) + ':' + jcs(v[k]) for k in keys) + '}'
    raise TypeError(type(v))


def J(v):
    """CH10 EQ-10-002: TOML value -> JSON value. Integers become decimal strings."""
    if isinstance(v, bool): return v
    if isinstance(v, int): return str(v)
    if isinstance(v, float):
        if v == 0.0: return 0.0
        return v
    if isinstance(v, str): return v
    if isinstance(v, list): return [J(e) for e in v]
    if isinstance(v, dict): return {k: J(x) for k, x in v.items()}
    raise TypeError(type(v))


def sha256_hex(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()
