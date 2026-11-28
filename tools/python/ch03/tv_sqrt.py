# SPDX-License-Identifier: MIT
# tv_sqrt.py -- correctly rounded binary64 sqrt reference via exact decimal arithmetic (CH03 sec. 3.7).
import math, json, sys, random, struct
from decimal import Decimal, getcontext
getcontext().prec = 80
def cr_sqrt(x):
    return float(Decimal(x).sqrt())   # Decimal(x) is exact; float() of Decimal is correctly rounded
xs = [2.0, 3.0, 0.1, 0.5, 1234.5678, 1e-300, 5e-324, 1.7976931348623157e308, 2.0 ** -1074 * 3, 0.9999999999999999]
tv = [{'x': repr(x), 'x_hex': x.hex(), 'sqrt_hex': cr_sqrt(x).hex(), 'sqrt': repr(cr_sqrt(x))} for x in xs]
rnd = random.Random(3); bad = 0; N = 100000
for _ in range(N):
    bits = rnd.getrandbits(63)  # positive doubles incl. subnormals
    x = struct.unpack('<d', struct.pack('<Q', bits))[0]
    if not math.isfinite(x): continue
    if math.sqrt(x) != cr_sqrt(x): bad += 1
json.dump({'tv': tv, 'host_math_sqrt_mismatch': bad, 'N': N}, sys.stdout, indent=1)
