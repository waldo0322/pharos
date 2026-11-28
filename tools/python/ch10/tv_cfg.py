# SPDX-License-Identifier: MIT
# tv_cfg.py -- CH10 test vectors of INF-CONFIG-v1:
#   TV-SCN-001 configuration hash (TOML -> J (EQ-10-002) -> RFC 8785 JCS -> SHA-256, EQ-10-003) of the TV1 input
#              (target name t1, dwells = 2, one-band table [0.0], [1000000], [2]), the same-meaning input TV1B,
#              the one-ulp input TV1C and the float-for-integer tree TV1D. Hash-excluded keys are those of CH10 10.1.9.
#   TV-SCN-002 JCS number text, shortest to_chars text and canonical TOML float text (unchanged values).
#   TV-SCN-003 layer order (registry < preset < scenario < campaign arm < --set): the scenario layer declares
#              dwells = 2 and the one-band table [0.0], [1000000], [2].
# Run: python -I tools/python/ch10/tv_cfg.py   (standard library only)
import copy, hashlib, json, math, sys, tomllib

sys.stdout.reconfigure(encoding='utf-8')


def shortest(x):
    r = repr(x)
    mant, ex = (r.split('e') + ['0'])[:2] if 'e' in r else (r, '0')
    ex = int(ex)
    ip, fp = (mant.split('.') + [''])[:2]
    allds = ip + fp
    lead = len(allds) - len(allds.lstrip('0'))
    d = allds.lstrip('0').rstrip('0') or '0'
    n = len(ip) + ex - lead
    return d, n


def es_number(x):
    if x != x or x in (math.inf, -math.inf):
        raise ValueError('non-finite')
    if x == 0.0:
        return '0'
    if x < 0:
        return '-' + es_number(-x)
    d, n = shortest(x)
    k = len(d)
    if k <= n <= 21:
        return d + '0' * (n - k)
    if 0 < n <= 21:
        return d[:n] + '.' + d[n:]
    if -6 < n <= 0:
        return '0.' + '0' * (-n) + d
    e = n - 1
    return (d[0] + ('.' + d[1:] if k > 1 else '')) + 'e' + ('+' if e >= 0 else '-') + str(abs(e))


def jstr(s):
    out = ['"']
    for ch in s:
        if ch == '"':
            out.append('\\"')
        elif ch == '\\':
            out.append('\\\\')
        elif ord(ch) < 0x20:
            out.append({'\b': r'\b', '\f': r'\f', '\n': r'\n', '\r': r'\r', '\t': r'\t'}.get(ch, r'\u%04x' % ord(ch)))
        else:
            out.append(ch)
    out.append('"')
    return ''.join(out)


def jcs(v):
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, str):
        return jstr(v)
    if isinstance(v, float):
        return es_number(v)
    if isinstance(v, list):
        return '[' + ','.join(jcs(x) for x in v) + ']'
    if isinstance(v, dict):
        return '{' + ','.join(jstr(k) + ':' + jcs(v[k]) for k in sorted(v, key=lambda s: s.encode('utf-16-be'))) + '}'
    raise TypeError(type(v))


def J(v):                                            # EQ-10-002
    if isinstance(v, bool):
        return v
    if isinstance(v, int):
        return str(v)
    if isinstance(v, float):
        return 0.0 if v == 0.0 else v
    if isinstance(v, str):
        return v
    if isinstance(v, list):
        return [J(x) for x in v]
    if isinstance(v, dict):
        return {k: J(x) for k, x in v.items()}
    raise TypeError(type(v))


META_X = ('title', 'description', 'id', 'presets', 'resolution', 'resolved_from', 'generator', 'campaign')


def strip_x(tree):                                   # the set X of CH10 10.1.9
    c = copy.deepcopy(tree)
    for k in META_X:
        c.get('meta', {}).pop(k, None)
    for k in ('master_seed', 'index'):
        c.get('run', {}).pop(k, None)
    c.pop('logging', None)
    c.pop('gui', None)
    c.get('policy', {}).pop('name', None)
    for arr in ('target', 'target_group'):
        for e in c.get(arr, []):
            e.pop('label', None)
            e.pop('origin', None)
            e.pop('derived', None)

    def prune(d):
        if isinstance(d, dict):
            for k in list(d):
                prune(d[k])
                if isinstance(d[k], dict) and not d[k]:
                    del d[k]
        elif isinstance(d, list):
            for x in d:
                prune(x)
    prune(c)
    return c


def config_hash(text):
    s = jcs(J(strip_x(tomllib.loads(text))))
    return s, hashlib.sha256(s.encode('utf-8')).hexdigest()


TV1 = '''[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TV-001"
title = "test vector one"

[run]
master_seed = 9223372036854775807
index = 7
end_us = 180_000_000

[models]
MDL-RAD-LOOKCOMB-v1 = "NCI"
MDL-RRM-SEARCH-v1 = "NONE"

[radar_control]
pfa_lin = 1e-6

[track_class.aircraft]
dwells = 2
weight = 1.0

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [1000000]
k = [2]

[[target]]
id = 0
name = "t1"
kind = "AIRCRAFT-SEGMENTS"
label = "display only"
spawn_us = 0
rcs_mean_m2 = 1.0
cue_range_m = 2.0e5
segments.x0_m = -29460.0
segments.y0_m = 72940.0
segments.alt_m = 1260.0
segments.speed_mps = 290.0
segments.course_deg = 153.35
segments.a_h = [[59570000, 0.0], [61470000, -19.6133]]

[logging]
level = "L3"
'''

TV1B = '''# TV1B: same meaning as TV1, different spelling
[[target]]
segments = { a_h = [[59_570_000, 0e0], [61_470_000, -1.96133e1]], course_deg = 153.35, speed_mps = 2.9e2, alt_m = 1.26e3, y0_m = 7.294e4, x0_m = -2.946e4 }
cue_range_m = 200000.0
rcs_mean_m2 = 1e0
spawn_us = 0x0
kind = "AIRCRAFT-SEGMENTS"
name = "t1"
id = 0
label = "other label"

[logging]
level = "L1"

[track_class]
aircraft = { weight = 1e0, dwells = 0x2 }

[alg]
edf = { aircraft = { k = [0b10], period_us = [1_000_000], band_edges_m = [-0.0] } }

[radar_control]
pfa_lin = 0.000001

[models]
"MDL-RRM-SEARCH-v1" = "NONE"
MDL-RAD-LOOKCOMB-v1 = "NCI"

[run]
end_us = 0xABA9500
index = 3
master_seed = 1

[meta]
description = "different text"
id = "SCN-OTHER"
format_version = "1.0"
kind = "SCENARIO"
'''

TV1C = TV1.replace('pfa_lin = 1e-6', 'pfa_lin = 1.0000000000000002e-6')
TV1D = TV1.replace('dwells = 2\n', 'dwells = 2.0\n')
assert TV1C != TV1 and TV1D != TV1


def cpp_to_chars(x):
    if x == 0.0:
        return '-0' if math.copysign(1.0, x) < 0 else '0'
    neg = x < 0
    d, n = shortest(abs(x))
    k = len(d)
    fixed = d + '0' * (n - k) if n >= k else (d[:n] + '.' + d[n:] if n > 0 else '0.' + '0' * (-n) + d)
    e = n - 1
    sci = d[0] + ('.' + d[1:] if k > 1 else '') + 'e' + ('+' if e >= 0 else '-') + '%02d' % abs(e)
    return ('-' if neg else '') + (fixed if len(fixed) <= len(sci) else sci)


def toml_float(x):
    if x == 0.0:
        return '0.0'
    s = cpp_to_chars(x)
    return s if ('.' in s or 'e' in s) else s + '.0'


def deep_merge(base, over):
    for k, v in over.items():
        if isinstance(v, dict) and isinstance(base.get(k), dict):
            deep_merge(base[k], v)
        else:
            base[k] = copy.deepcopy(v)
    return base


def main():
    out = {}
    for name, t in (('TV1', TV1), ('TV1B', TV1B), ('TV1C', TV1C), ('TV1D', TV1D)):
        s, h = config_hash(t)
        out[name] = {'jcs': s, 'sha256': h}
    vals = [0.1, 1e-7, 1e-6, 1e-4, 2.5e-6, 4.0, 100.0, -0.0, 1e16, 1e20, 1e21, 123456789012345680000.0,
            7 * 9.80665, 68.64655, 5e-324, 1.7976931348623157e308]
    out['TV-SCN-002'] = [{'repr': repr(v), 'jcs': es_number(v), 'to_chars': cpp_to_chars(v), 'toml': toml_float(v),
                          'roundtrip': tomllib.loads('x = ' + toml_float(v))['x'] == (0.0 if v == 0.0 else v)} for v in vals]
    out['ints'] = {str(i): jcs(J(i)) for i in (0, -3, 2 ** 63 - 1)}
    layers = [
        ('registry', {'radar_control': {'pfa_lin': 1e-6}, 'track_class': {'aircraft': {'weight': 1.0, 'dwells': 1}}}),
        ('preset', {'radar_control': {'pfa_lin': 1e-5}, 'track_class': {'aircraft': {'weight': 2.0}},
                    'alg': {'edf': {'aircraft': {'band_edges_m': [0.0, 80000.0], 'period_us': [1000000, 2000000], 'k': [1, 1]}}}}),
        ('scenario', {'radar_control': {'pfa_lin': 1e-4}, 'track_class': {'aircraft': {'dwells': 2}},
                      'alg': {'edf': {'aircraft': {'band_edges_m': [0.0], 'period_us': [1000000], 'k': [2]}}}}),
        ('campaign arm', {'radar_control': {'pfa_lin': 1e-8}}),
        ('--set 1', {'radar_control': {'pfa_lin': 1e-12}}),
        ('--set 2', {'track_class': {'aircraft': {'weight': 5.0}}}),
    ]
    res = {}
    for _, l in layers:
        deep_merge(res, l)
    out['TV-SCN-003'] = res
    with open(__file__.replace('.py', '_out.json'), 'w', encoding='utf-8') as fh:
        json.dump(out, fh, indent=1, ensure_ascii=False)
    for name in ('TV1', 'TV1B', 'TV1C', 'TV1D'):
        print(name, out[name]['sha256'])
    print('JCS(TV1) =', out['TV1']['jcs'])
    print('TV1 == TV1B:', out['TV1']['sha256'] == out['TV1B']['sha256'])
    for r in out['TV-SCN-002']:
        print('TV-SCN-002', r)
    print('ints', out['ints'])
    print('TV-SCN-003 final', json.dumps(res, ensure_ascii=False))
    return 0


if __name__ == '__main__':
    sys.exit(main())
