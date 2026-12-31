# SPDX-License-Identifier: MIT
# tv_time.py -- INF-TIME-v1 checks: division vs multiplication, round trip bound, test vectors.
import numpy as np, json, sys, math, random

out = {}
# 1) all integers 1..5e6: t/1e6 vs t*1e-6 (binary64)
t = np.arange(1, 5_000_001, dtype=np.int64)
d = t.astype(np.float64) / 1e6
m = t.astype(np.float64) * 1e-6
diff = int(np.count_nonzero(d != m))
out['div_vs_mul_1_to_5e6'] = {'n': int(t.size), 'differ': diff, 'fraction': diff / t.size}
# same over 1e6..5e6, every integer
sel = (t >= 1_000_000)
out['div_vs_mul_1e6_to_5e6'] = {'n': int(sel.sum()), 'differ': int(np.count_nonzero((d != m) & sel))}
# division is correctly rounded: check vs exact rational rounding with Python fractions on a sample
from fractions import Fraction
rnd = random.Random(20261023)
bad_div = 0; bad_mul = 0
N = 20000
for _ in range(N):
    ti = rnd.randrange(1, 1 << 40)
    exact = Fraction(ti, 10**6)
    dv = ti / 1e6
    mv = ti * 1e-6
    # correctly rounded value: float(Fraction) is correctly rounded in CPython
    cr = float(exact)
    bad_div += (dv != cr)
    bad_mul += (mv != cr)
out['correct_rounding_sample'] = {'N': N, 'div_not_CR': bad_div, 'mul_not_CR': bad_mul}

# 2) round trip llround(to_seconds(t)*1e6) == t
def llround(x):
    # C llround: half away from zero
    q = abs(Fraction(x))
    n = math.floor(q + Fraction(1, 2))
    return n if x >= 0 else -n
def rt(ti):
    s = float(ti) / 1e6
    return llround(s * 1e6) == ti
# exhaustive small range and random large ranges
fails = []
for ti in range(0, 2_000_001):
    if not rt(ti):
        fails.append(ti); break
out['roundtrip_0_2e6_fail'] = fails
res = {}
for e in [40, 45, 48, 50, 51, 52, 53, 55, 60, 62]:
    lo = 1 << (e - 1); hi = 1 << e
    nf = 0; first = None
    for _ in range(20000):
        ti = rnd.randrange(lo, hi)
        if not rt(ti):
            nf += 1
            if first is None: first = ti
    res[str(e)] = {'fails': nf, 'first': first}
out['roundtrip_random_by_bitlen'] = res

# 3) example conversions (hex of binary64)
ex = {}
for ti in [1, 3, 7, 1000, 50000, 100000, 123456789, 180_000_000, (1 << 51) - 1]:
    s = float(ti) / 1e6
    ex[str(ti)] = {'div': s.hex(), 'div_dec': repr(s), 'mul': (float(ti) * 1e-6).hex()}
out['examples_us_to_s'] = ex
ex2 = {}
for s in [0.1, 0.25, 1e-6, 5e-7, 4.9999999999999996e-7, 1.0000005, 2.5e-6, -2.5e-6, 0.0000015]:
    ex2[repr(s)] = {'prod_hex': (s * 1e6).hex(), 'llround': llround(s * 1e6)}
out['examples_s_to_us'] = ex2
# error bound constant
u = 2.0 ** -53
out['bound_t_max'] = 0.5 / (2 * u + u * u)
out['2^51'] = 2 ** 51
json.dump(out, sys.stdout, indent=1)
