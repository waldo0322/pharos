# SPDX-License-Identifier: MIT
# tv_misc.py -- integer grid functions, angle wrap, deterministic Munkres (CH03 sec. 3.1, 3.10).
import math, json, sys, random
import numpy as np
from scipy.optimize import linear_sum_assignment

PI = float.fromhex('0x1.921fb54442d18p+1')
TWO_PI = float.fromhex('0x1.921fb54442d18p+2')

def floor_div(a, b):
    q = int(a / b) if False else (abs(a) // b) * (1 if a >= 0 else -1)
    # exact integer floor division (Python // is floor)
    return a // b
def ceil_div(a, b):
    return -((-a) // b)
def grid_ceil(t, t0, h):
    return t0 + ceil_div(t - t0, h) * h
def grid_floor(t, t0, h):
    return t0 + ((t - t0) // h) * h

def wrap_pi(x):
    y = x - TWO_PI * math.ceil((x - PI) / TWO_PI)
    if y > PI: y = y - TWO_PI
    if y <= -PI: y = y + TWO_PI
    return y

out = {}
out['grid'] = [{'t': t, 't0': t0, 'h': h, 'ceil': grid_ceil(t, t0, h), 'floor': grid_floor(t, t0, h)}
               for (t, t0, h) in [(0, 0, 50000), (1, 0, 50000), (49999, 0, 50000), (50000, 0, 50000), (1234567, 0, 50000),
                                  (1234567, 3000, 50000), (-1, 0, 50000), (2999, 3000, 50000)]]
# The 'wrap' block evaluates a ceiling-function angle wrap that CH03 3.10 does not use (N12 is CH04 EQ-04-011,
# test vector TV-GEO-017). It is not a test vector.
out['wrap'] = [{'x': repr(x), 'wrap': repr(wrap_pi(x)), 'hex': wrap_pi(x).hex()} for x in
               [0.0, PI, -PI, 3 * PI, -3 * PI, 7.0, -7.0, 1e-300, PI + 1e-15, 100.0]]

# ---- deterministic Munkres (square, finite costs). Zero test is exact equality.
def munkres(C):
    n = len(C)
    A = [row[:] for row in C]
    for i in range(n):                       # step 1: row minima
        m = A[i][0]
        for j in range(1, n):
            if A[i][j] < m: m = A[i][j]
        for j in range(n): A[i][j] = A[i][j] - m
    star = [[False] * n for _ in range(n)]; prime = [[False] * n for _ in range(n)]
    rowc = [False] * n; colc = [False] * n
    for i in range(n):                       # step 2: star zeros, row-major
        for j in range(n):
            if A[i][j] == 0.0 and not rowc[i] and not colc[j]:
                star[i][j] = True; rowc[i] = True; colc[j] = True
    rowc = [False] * n; colc = [False] * n
    steps = 0
    while True:
        # step 3
        for j in range(n):
            colc[j] = any(star[i][j] for i in range(n))
        if all(colc): break
        while True:
            # step 4: find first uncovered zero, row-major
            z = None
            for i in range(n):
                if rowc[i]: continue
                for j in range(n):
                    if not colc[j] and A[i][j] == 0.0:
                        z = (i, j); break
                if z: break
            if z is None:
                # step 6
                h = None
                for i in range(n):
                    if rowc[i]: continue
                    for j in range(n):
                        if not colc[j] and (h is None or A[i][j] < h): h = A[i][j]
                for i in range(n):
                    for j in range(n):
                        if rowc[i] and colc[j]: A[i][j] = A[i][j] + h
                        elif (not rowc[i]) and (not colc[j]): A[i][j] = A[i][j] - h
                steps += 1
                continue
            i, j = z
            prime[i][j] = True
            sc = None
            for jj in range(n):
                if star[i][jj]: sc = jj; break
            if sc is not None:
                rowc[i] = True; colc[sc] = False
                continue
            # step 5: augmenting path
            path = [(i, j)]
            while True:
                c = path[-1][1]
                r = None
                for ii in range(n):
                    if star[ii][c]: r = ii; break
                if r is None: break
                path.append((r, c))
                cc = None
                for jj in range(n):
                    if prime[r][jj]: cc = jj; break
                path.append((r, cc))
            for (a, b) in path:
                star[a][b] = not star[a][b]
            prime = [[False] * n for _ in range(n)]
            rowc = [False] * n; colc = [False] * n
            break
    assign = [None] * n
    for i in range(n):
        for j in range(n):
            if star[i][j]: assign[i] = j
    return assign

rnd = random.Random(7)
ok = 0; N = 2000
for _ in range(N):
    n = rnd.randint(1, 6)
    C = [[rnd.choice([rnd.random() * 10, float(rnd.randint(0, 3))]) for _ in range(n)] for _ in range(n)]
    a = munkres(C)
    cost = 0.0
    for i in range(n): cost += C[i][a[i]]
    r, c = linear_sum_assignment(np.array(C))
    ref = float(np.array(C)[r, c].sum())
    ok += abs(cost - ref) <= 1e-9 * max(1.0, ref)
out['munkres_vs_scipy_optimal'] = {'N': N, 'optimal': ok}
tv = []
for C in [[[1.0, 1.0], [1.0, 1.0]],
          [[4.0, 1.0, 3.0], [2.0, 0.0, 5.0], [3.0, 2.0, 2.0]],
          [[1.0, 2.0, 2.0], [2.0, 1.0, 1.0], [2.0, 1.0, 1.0]],
          [[0.5, 9.21, 9.21], [9.21, 9.21, 0.25], [9.21, 0.75, 9.21]],
          [[3.0, 3.0, 1.0], [1.0, 3.0, 3.0], [3.0, 1.0, 3.0]]]:
    tv.append({'C': C, 'assign_row_to_col': munkres(C)})
out['munkres_tv'] = tv
json.dump(out, sys.stdout, indent=1)
