# SPDX-License-Identifier: MIT
# tv_arc_registry.py -- TV-ARC-002: registry hash (EQ-02-001).
# H_reg = SHA256(UTF8(JCS({path: J(tree(path))} over every embedded registry file))).
# Usage: python -I tools/python/ch02/tv_arc_registry.py
import sys, os
sys.dont_write_bytecode = True  # no __pycache__ under tools/ (appendix F F.4.6)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tomllib
from arc_common import J, jcs, sha256_hex

rad_v1 = '''[meta]
kind = "REGISTRY"
format_version = "1.0"
area = "RAD"

[[entry]]
id = "MDL-RAD-DWELL-v1"
version = 1
title = "Dwell length, dwell-set size and set interval"
role = "WORLD"
result_impact = "RESULT"
status = "ACTIVE"
basis = "SOURCE"
default_variant = "BLAIR"

[[entry.variant]]
name = "BLAIR"
source = "blair1996tr, p. 2-1"
tag = "P"

[[entry.param]]
key = "radar.dwell_time_us"
type = "int64"
unit = "us"
default = 1000
range = "1000"
tag = "P"
'''

# same content: comments, key order, integer spelling, blank lines, CRLF line ends
rad_v2 = ('# Registry file of area RAD (comments are not hashed)\r\n'
          '[meta]\r\nformat_version = "1.0"\r\narea = "RAD"\r\nkind = "REGISTRY"\r\n\r\n'
          '[[entry]]\r\nstatus = "ACTIVE"\r\nid = "MDL-RAD-DWELL-v1"\r\nversion = 0x1\r\n'
          'title = "Dwell length, dwell-set size and set interval"\r\nbasis = "SOURCE"\r\n'
          'role = "WORLD"\r\nresult_impact = "RESULT"\r\ndefault_variant = "BLAIR"\r\n'
          '  [[entry.variant]]\r\n  tag = "P"\r\n  name = "BLAIR"\r\n  source = "blair1996tr, p. 2-1"\r\n'
          '  [[entry.param]]\r\n  key = "radar.dwell_time_us"\r\n  default = 1_000\r\n  type = "int64"\r\n'
          '  unit = "us"\r\n  range = "1000"\r\n  tag = "P"\r\n')

data_v1 = '''[meta]
kind = "MODEL-DATA"
format_version = "1.0"
[table]
x_m = [0.0, 1500.5]
'''

rad_v3 = rad_v1.replace('default = 1000', 'default = 1001')


def reg_hash(files):
    obj = {p: J(tomllib.loads(t)) for p, t in files.items()}
    b = jcs(obj).encode('utf-8')
    return b, sha256_hex(b)


b1, h1 = reg_hash({'registry/rad.toml': rad_v1, 'registry/data/tv_table.toml': data_v1})
b2, h2 = reg_hash({'registry/data/tv_table.toml': data_v1, 'registry/rad.toml': rad_v2})
b3, h3 = reg_hash({'registry/rad.toml': rad_v3, 'registry/data/tv_table.toml': data_v1})
b4, h4 = reg_hash({'registry/rad.toml': rad_v1})
print('A bytes', len(b1), h1)
print(b1.decode())
print('B (respelled) equal:', h2 == h1)
print('C (default 1001)', h3)
print('D (data file missing)', h4)
