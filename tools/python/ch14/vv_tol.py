# SPDX-License-Identifier: MIT
# vv_tol.py -- CH14 tolerance primitives: ulp distance (EQ-14-002) and abs/rel check (EQ-14-001); TV-VV-001.
# Run from the repository root: python -I tools/python/ch14/vv_tol.py
import struct, math
def ordered(x):
    b = struct.unpack("<q", struct.pack("<d", x))[0]
    return b if b >= 0 else -(b & 0x7FFFFFFFFFFFFFFF)   # sign-magnitude -> monotone integer, -0 -> 0
def ulp_dist(a, b):
    return abs(ordered(a) - ordered(b))
cases = [(1.0, math.nextafter(1.0, 2.0)), (-0.0, 0.0), (1.0, 1.0000000000000004), (5e-324, -5e-324),
         (0.1 + 0.2, 0.3), (2.0, math.nextafter(2.0, 0.0)), (1e300, 1.0000000000000002e300)]
for a, b in cases:
    print(repr(a), repr(b), ulp_dist(a, b))
def tol_ok(y, ys, ea, er):
    return abs(y - ys) <= max(ea, er * abs(ys))
for y, ys, ea, er in [(0.95449856, 0.9544985609, 1e-8, 0.0), (17.3128, 17.312758487381075, 1e-4, 0.0),
                      (1.0001e-7, 1.0e-7, 1e-12, 1e-3), (1.0002e-7, 1.0e-7, 1e-12, 1e-3), (1.0011e-7, 1.0e-7, 1e-12, 1e-3), (0.9544985, 0.9544985609, 1e-8, 0.0)]:
    print(y, ys, ea, er, abs(y-ys), tol_ok(y, ys, ea, er))
