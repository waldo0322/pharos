# SPDX-License-Identifier: MIT
# tv_arc_cfg.py -- TV-ARC-001 (configuration hash, EQ-02-002) and the cross-check of CH12 TV-LOG-002 row 1.
# Usage: python -I tools/python/ch02/tv_arc_cfg.py
import sys, os
sys.dont_write_bytecode = True  # no __pycache__ under tools/ (appendix F F.4.6)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.stdout.reconfigure(encoding='utf-8')
import tomllib
from arc_common import J, jcs, sha256_hex

# ---- cross-check of CH12 TV-LOG-002 (input object of CH12 TV-LOG-002; integers already strings)
tvlog = {"run": {"master_seed": "20261023", "index": "7"},
         "radar": {"dwell_time_us": "1000", "pfa": 1e-06, "nci": {"angle_var": "INTEGRATED-SNR"}},
         "logging": {"level": "L1", "compress": "NONE"},
         "target": [{"rcs_mean_m2": 1.0, "cue_range_m": 135000.0, "name": "Aé\"x"}],
         "evaluation": {"lost": {"bw_source": "MODEL"}, "misassoc_count": "3"},
         "z_float_examples": [1e21, 1e20, 1e-7, 0.000001, 100.0, -0.0, 5e-324, 0.1, 123456.789]}
t = jcs(tvlog).encode('utf-8')
print('TV-LOG-002 cross-check: bytes', len(t), 'sha256', sha256_hex(t))
print('  jcs =', t.decode('utf-8'))

# ---- TV-ARC-001: configuration hash of a small resolved configuration (TOML text as written by the resolver)
toml_a = '''
[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TV-ARC"
resolution = "CONFIG"

[run]
master_seed = 9007199254740993
index = 7
end_us = 60_000_000

[models]
MDL-RAD-LOOKCOMB-v1 = "NCI"

[radar_control]
pfa_lin = 1e-06

[logging]
level = "L1"

[track_class.aircraft]
dwells = 3
weight = 2.0
band_edges_m = [0.0, 80000.0]
label = "\uD56D\uACF5\uAE30"
'''
# same tree, different spelling: key order, integer spelling, float spelling, comments, CRLF
toml_a2 = '''# comment lines do not enter the hash\r
[track_class.aircraft]\r
label = "\x5cud56d\x5cuacf5\x5cuae30"\r
band_edges_m = [ 0.0 , 8.0e4 ]\r
weight = 2.0\r
dwells = 0x3\r
[radar_control]\r
pfa_lin = 0.000001\r
[logging]\r
level = "L1"\r
[models]\r
MDL-RAD-LOOKCOMB-v1 = "NCI"\r
[run]\r
end_us = 60000000\r
index = 7\r
master_seed = 9_007_199_254_740_993\r
[meta]\r
resolution = "CONFIG"\r
id = "SCN-TV-ARC"\r
format_version = "1.0"\r
kind = "SCENARIO"\r
'''
toml_b = toml_a.replace('master_seed = 9007199254740993', 'master_seed = 9007199254740992')
toml_c = toml_a.replace('dwells = 3', 'dwells = 3.0')


def cfg_hash(text):
    tree = tomllib.loads(text)
    b = jcs(J(tree)).encode('utf-8')
    return b, sha256_hex(b)


ba, ha = cfg_hash(toml_a)
ba2, ha2 = cfg_hash(toml_a2.replace('\x5cud56d\x5cuacf5\x5cuae30', '\uD56D\uACF5\uAE30'))
bb, hb = cfg_hash(toml_b)
bc, hc = cfg_hash(toml_c)
print('TV-ARC-001 A  bytes', len(ba), 'sha', ha)
print('  jcs =', ba.decode('utf-8'))
print('TV-ARC-001 A2 same?', ha2 == ha, ha2)
print('TV-ARC-001 B  (seed 2^53) sha', hb)
print('TV-ARC-001 C  (dwells 3.0) sha', hc)


# what a binary64-number mapping would do (rejected alternative)
def J_num(v):
    if isinstance(v, bool): return v
    if isinstance(v, int): return float(v)
    if isinstance(v, list): return [J_num(e) for e in v]
    if isinstance(v, dict): return {k: J_num(x) for k, x in v.items()}
    return v


na = jcs(J_num(tomllib.loads(toml_a))).encode('utf-8')
nb = jcs(J_num(tomllib.loads(toml_b))).encode('utf-8')
print('number mapping A==B (collision)?', na == nb, sha256_hex(na))
