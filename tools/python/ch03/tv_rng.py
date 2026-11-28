# SPDX-License-Identifier: MIT
# tv_rng.py -- reference implementation of INF-RNG-v1 (CH03 3.5-3.6) and its test vectors.
# TV-EXE-001 - TV-EXE-003 (tv_rng.json), TV-EXE-016 (tv_exe_016.json and printed table),
# end value of uniform(a, b), domain of categorical, KS and normal quantiles, closed-form moments of TV-EXE-016.
# Generation environment: Python 3.12.7, NumPy 1.26.4, SciPy 1.13.1, mpmath 1.3.0 (CH03 3.11.1).
# Each section prints its own block. JSON outputs go to the folder given by --out DIR
# (default out/tools/ch03 below the current directory). Run from the repository root.
import os as _os, sys as _sys
OUT_DIR = _sys.argv[_sys.argv.index('--out') + 1] if '--out' in _sys.argv else _os.path.join('out', 'tools', 'ch03')


def out_path(name):
    _os.makedirs(OUT_DIR, exist_ok=True)
    return _os.path.join(OUT_DIR, name)


# INF-RNG-v1 reference implementation at module level, so that other scripts can import it
# (CH04 tv_geo_checks.py). The test-vector sections below use it.
import math

M64 = (1 << 64) - 1
GAMMA = 0x9E3779B97F4A7C15
TWO_PI = float.fromhex('0x1.921fb54442d18p+2')
INV_SQRT2 = float.fromhex('0x1.6a09e667f3bcdp-1')
TWO_M53 = float.fromhex('0x1p-53')

def mix64(z):
    z &= M64
    z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & M64
    z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & M64
    return z ^ (z >> 31)

def derive_key(master, run, purpose, entity, index):
    h = mix64((master + GAMMA) & M64)
    h = mix64(h ^ ((run + 1 * GAMMA) & M64))
    h = mix64(h ^ ((purpose + 2 * GAMMA) & M64))
    h = mix64(h ^ ((entity + 3 * GAMMA) & M64))
    h = mix64(h ^ ((index + 4 * GAMMA) & M64))
    return h

class Stream:
    def __init__(self, key):
        self.s = key & M64
        self.draws = 0
    def next(self):
        self.draws += 1
        self.s = (self.s + GAMMA) & M64
        return mix64(self.s)
    def uniform01(self):
        return float(self.next() >> 11) * TWO_M53
    def uniform(self, a, b):
        return a + (b - a) * self.uniform01()
    def uniform_int(self, lo, hi):
        rng = (hi - lo + 1) & M64
        if rng == 0:
            x = self.next()
            return x - (1 << 64) if x >= (1 << 63) else x
        thr = ((1 << 64) - rng) % rng
        while True:
            x = self.next()
            if x >= thr:
                return lo + (x % rng)
    def normal(self):
        u1 = 1.0 - self.uniform01()
        u2 = self.uniform01()
        return math.sqrt(-2.0 * math.log(u1)) * math.cos(TWO_PI * u2)
    def complex_normal(self):
        a = self.normal()
        b = self.normal()
        return (a * INV_SQRT2, b * INV_SQRT2)
    def exponential(self):
        return -math.log(1.0 - self.uniform01())
    def gamma(self, shape):
        assert shape > 0.0
        if shape < 1.0:
            g = self.gamma(shape + 1.0)
            u = 1.0 - self.uniform01()
            return g * math.pow(u, 1.0 / shape)
        d = shape - 1.0 / 3.0
        c = 1.0 / math.sqrt(9.0 * d)
        while True:
            while True:
                x = self.normal()
                v = 1.0 + c * x
                if v > 0.0:
                    break
            v = v * v * v
            u = 1.0 - self.uniform01()
            if u < 1.0 - 0.0331 * x * x * x * x:
                return d * v
            if math.log(u) < 0.5 * x * x + d * (1.0 - v + math.log(v)):
                return d * v
    def bernoulli(self, p):
        return self.uniform01() < p
    def phase(self):
        return TWO_PI * self.uniform01()
    def binomial(self, n, p):
        c = 0
        for _ in range(n):
            if self.uniform01() < p:
                c += 1
        return c
    def choose_sorted(self, n, m):
        a = list(range(n))
        for i in range(m):
            j = self.uniform_int(i, n - 1)
            a[i], a[j] = a[j], a[i]
        return sorted(a[:m])
    def categorical(self, w):
        W = 0.0
        for x in w:
            W = W + x
        u = self.uniform01() * W
        acc = 0.0
        for i, x in enumerate(w):
            acc = acc + x
            if u < acc:
                return i
        return len(w) - 1


def tv_exe_001_003():
    # Key derivation, raw outputs, keys per purpose, distribution transforms.
    import math, struct, json, sys

    def hx(v):
        return '%016x' % v

    def fbits(x):
        return struct.unpack('<Q', struct.pack('<d', x))[0]

    out = {}
    # --- TV-EXE-001: key derivation and raw outputs (the three cases of TV-EXE-001)
    cases = [(1, 0, 1, 0, 0), (1, 1, 1, 0, 0), (20261023, 0, 3, 5, 7)]
    rows = []
    for c in cases:
        k = derive_key(*c)
        s = Stream(k)
        o = [s.next() for _ in range(3)]
        s2 = Stream(k)
        u = s2.uniform01()
        rows.append({'in': c, 'key': hx(k), 'out': [hx(x) for x in o], 'u01_first': repr(u), 'u01_first_hex': u.hex()})
    out['TV-EXE-001'] = rows
    out['splitmix_seed0_first'] = hx(Stream(0).next())
    out['mix64_0'] = hx(mix64(0))
    out['mix64_1'] = hx(mix64(1))
    out['mix64_gamma'] = hx(mix64(GAMMA))

    # --- TV-EXE-002: keys for each purpose code with realistic entities
    master = 0x0123456789ABCDEF
    run = 7
    p_cases = [
        ('SCENARIO', 1, 3, 2),
        ('SCENARIO-GLOBAL', 1, (1 << 32) + 0, 0),
        ('TRAJECTORY', 2, 3, 0),
        ('RCS', 3, 3, 41),
        ('RX-NOISE', 4, 12345000, (2 << 16) + 9),
        ('PHASE', 5, 3, 12345000),
        ('PLUGIN', 6, 1, 0),
        ('FALSE-ALARM', 8, 12345000, 2),
        ('CUE', 9, 3, 0),
        ('EVAL', 10, 4, 999),
        ('EVAL-CAMPAIGN', 10, 4, 999),
    ]
    rows = []
    for name, p, e, i in p_cases:
        r = M64 if name == 'EVAL-CAMPAIGN' else run
        k = derive_key(master, r, p, e, i)
        s = Stream(k)
        rows.append({'name': name, 'purpose': p, 'run': hx(r), 'entity': e, 'index': i, 'key': hx(k), 'out0': hx(s.next()), 'out1': hx(s.next())})
    out['TV-EXE-002'] = {'master': hx(master), 'run': run, 'rows': rows}

    # --- TV-EXE-003: distribution transforms (stream key = derive_key(1, 0, 99, 0, j))
    def stream_t(j):
        return Stream(derive_key(1, 0, 99, 0, j))
    res = {}
    s = stream_t(0); res['uniform01'] = [s.uniform01().hex() for _ in range(4)]; res['uniform01_dec'] = None
    s = stream_t(0); res['uniform01_dec'] = [repr(s.uniform01()) for _ in range(4)]
    s = stream_t(1); res['uniform_int_-3_5'] = [s.uniform_int(-3, 5) for _ in range(8)]; res['uniform_int_draws'] = s.draws
    s = stream_t(2); res['uniform_int_-2^62_2^62'] = [s.uniform_int(-(1 << 62), (1 << 62)) for _ in range(4)]; res['uniform_int_big_draws'] = s.draws
    s = stream_t(3); res['normal'] = [repr(s.normal()) for _ in range(4)]; res['normal_draws'] = s.draws
    s = stream_t(4); res['exponential'] = [repr(s.exponential()) for _ in range(4)]
    s = stream_t(5); g = [s.gamma(2.0) for _ in range(4)]; res['gamma2'] = [repr(x) for x in g]; res['gamma2_draws'] = s.draws
    s = stream_t(6); g = [s.gamma(0.5) for _ in range(4)]; res['gamma0.5'] = [repr(x) for x in g]; res['gamma0.5_draws'] = s.draws
    s = stream_t(7); res['bernoulli_0.3'] = [int(s.bernoulli(0.3)) for _ in range(16)]
    s = stream_t(8); res['phase'] = [repr(s.phase()) for _ in range(2)]
    s = stream_t(9); res['binomial_445_0.01'] = [s.binomial(445, 0.01) for _ in range(4)]; res['binomial_draws'] = s.draws
    s = stream_t(10); res['choose_sorted_69_3'] = s.choose_sorted(69, 3); res['choose_draws'] = s.draws
    s = stream_t(11); cn = s.complex_normal(); res['complex_normal'] = [repr(cn[0]), repr(cn[1])]
    s = stream_t(12); res['categorical_[0.5,0.25,0.25]'] = [s.categorical([0.5, 0.25, 0.25]) for _ in range(8)]
    out['TV-EXE-003'] = res

    # --- moment record of 3.5.6 and gamma(2) draws per sample of 3.5.3 (not a TV): normal on derive_key(1, 0, 99, 2, 0),
    #     gamma(2) on derive_key(1, 0, 99, 1, 0), 200 000 samples each, sample variance with n - 1
    s = Stream(derive_key(1, 0, 99, 2, 0))
    N = 200000
    zs = [s.normal() for _ in range(N)]
    m = sum(zs) / N; v = sum((z - m) ** 2 for z in zs) / (N - 1)
    s = Stream(derive_key(1, 0, 99, 1, 0))
    gs = [s.gamma(2.0) for _ in range(N)]
    gm = sum(gs) / N; gv = sum((x - gm) ** 2 for x in gs) / (N - 1)
    ndraw = s.draws
    out['sanity'] = {'normal_mean': m, 'normal_var': v, 'gamma2_mean': gm, 'gamma2_var': gv, 'gamma2_next_per_sample': ndraw / N}

    # --- injectivity along last coordinate (sanity): 2^20 indices, no duplicate keys
    seen = set()
    for i in range(1 << 20):
        seen.add(derive_key(5, 0, 4, 1000, i))
    out['index_injective_2^20'] = (len(seen) == (1 << 20))

    json.dump(out, open(out_path('tv_rng.json'), 'w'), indent=1)
    print('wrote', out_path('tv_rng.json'))

def tv_exe_016():
    # Moment and Kolmogorov-Smirnov checks of the distribution transforms (REQ-EXE-015).
    import math, json, sys
    import numpy as np
    from scipy import stats

    M64 = (1 << 64) - 1
    G = 0x9E3779B97F4A7C15
    def mix64(z):
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & M64
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & M64
        return z ^ (z >> 31)
    def derive_key(M, r, p, e, j):
        h0 = mix64((M + G) & M64)
        h1 = mix64(h0 ^ ((r + G) & M64))
        h2 = mix64(h1 ^ ((p + 2 * G) & M64))
        h3 = mix64(h2 ^ ((e + 3 * G) & M64))
        return mix64(h3 ^ ((j + 4 * G) & M64))
    assert '%016x' % derive_key(1, 0, 1, 0, 0) == '4191251fb5850703'
    assert '%016x' % derive_key(20261023, 0, 3, 5, 7) == '77f099f33dd1355d'

    def raw(K, n0, cnt):
        # outputs x_{n0+1} .. x_{n0+cnt} of the stream with key K (vectorised EQ-03-013)
        with np.errstate(over='ignore'):
            idx = np.arange(n0 + 1, n0 + cnt + 1, dtype=np.uint64)
            z = np.uint64(K) + idx * np.uint64(G)
            z = (z ^ (z >> np.uint64(30))) * np.uint64(0xBF58476D1CE4E5B9)
            z = (z ^ (z >> np.uint64(27))) * np.uint64(0x94D049BB133111EB)
            return z ^ (z >> np.uint64(31))
    def u01(x):
        return (x >> np.uint64(11)).astype(np.float64) * 2.0 ** -53
    # scalar stream for the rejection samplers
    class Stream:
        def __init__(self, K): self.K = K; self.n = 0; self.buf = None; self.pos = 0
        def next(self):
            if self.buf is None or self.pos >= len(self.buf):
                self.buf = raw(self.K, self.n, 1 << 20).tolist(); self.n += 1 << 20; self.pos = 0
            v = self.buf[self.pos]; self.pos += 1; return v
        def uniform01(self): return (self.next() >> 11) * 2.0 ** -53
        def normal(self):
            u1 = 1.0 - self.uniform01(); u2 = self.uniform01()
            return math.sqrt(-2.0 * math.log(u1)) * math.cos(TWO_PI * u2)
        def gamma(self, a):
            if a < 1:
                g = self.gamma(a + 1.0); u = 1.0 - self.uniform01()
                return g * u ** (1.0 / a)
            d = a - 1.0 / 3.0; c = 1.0 / math.sqrt(9.0 * d)
            while True:
                while True:
                    x = self.normal(); v = 1.0 + c * x
                    if v > 0.0: break
                v = v * v * v
                u = 1.0 - self.uniform01()
                if u < 1.0 - 0.0331 * x * x * x * x: return d * v
                if math.log(u) < 0.5 * x * x + d * (1.0 - v + math.log(v)): return d * v
    TWO_PI = float.fromhex('0x1.921fb54442d18p+2')
    INV_SQRT2 = float.fromhex('0x1.6a09e667f3bcdp-1')

    n = 10 ** 6
    def key(d): return derive_key(1, 0, 99, 100 + d, 0)

    def s_uniform01(d):
        return u01(raw(key(d), 0, n))
    def s_uniform(d, a, b):
        return a + (b - a) * u01(raw(key(d), 0, n))
    def s_uniform_int(d, lo, hi):
        R = hi - lo + 1; theta = ((1 << 64) - R) % R
        st = Stream(key(d)); out = np.empty(n, dtype=np.int64)
        for i in range(n):
            while True:
                x = st.next()
                if x >= theta: break
            out[i] = lo + x % R
        return out
    def s_normal(d):
        x = raw(key(d), 0, 2 * n); u = u01(x)
        u1 = 1.0 - u[0::2]; u2 = u[1::2]
        return np.sqrt(-2.0 * np.log(u1)) * np.cos(TWO_PI * u2)
    def s_complex_normal(d):
        x = raw(key(d), 0, 4 * n); u = u01(x)
        a = np.sqrt(-2.0 * np.log(1.0 - u[0::4])) * np.cos(TWO_PI * u[1::4])
        b = np.sqrt(-2.0 * np.log(1.0 - u[2::4])) * np.cos(TWO_PI * u[3::4])
        return a * INV_SQRT2, b * INV_SQRT2
    def s_exponential(d):
        return -np.log(1.0 - u01(raw(key(d), 0, n)))
    def s_gamma(d, a):
        st = Stream(key(d)); return np.array([st.gamma(a) for _ in range(n)])
    def s_bernoulli(d, p):
        return (u01(raw(key(d), 0, n)) < p).astype(np.float64)
    def s_phase(d):
        return TWO_PI * u01(raw(key(d), 0, n))
    def s_binomial(d, N, p):
        out = np.empty(n); K = key(d); ch = 10000
        for c0 in range(0, n, ch):
            u = u01(raw(K, c0 * N, ch * N)).reshape(ch, N)
            out[c0:c0 + ch] = (u < p).sum(axis=1)
        return out
    def s_categorical(d, w):
        u = u01(raw(key(d), 0, n))
        W = 0.0
        for wi in w: W = W + wi
        uu = u * W
        out = np.full(n, len(w) - 1, dtype=np.int64); done = np.zeros(n, dtype=bool)
        acc = 0.0
        for i, wi in enumerate(w):
            acc = acc + wi
            hit = (~done) & (uu < acc)
            out[hit] = i; done |= hit
        return out, int((~done).sum())

    pi = math.pi
    rows = [
     (1, 'uniform01', lambda: s_uniform01(1), 0.5, 1/12, 1/80, stats.uniform(0, 1)),
     (2, 'uniform(-2,3)', lambda: s_uniform(2, -2.0, 3.0), 0.5, 25/12, 625/80, stats.uniform(-2, 5)),
     (3, 'uniform_int(-3,5)', lambda: s_uniform_int(3, -3, 5), 1.0, 80/12, 236/3, None),
     (4, 'normal', lambda: s_normal(4), 0.0, 1.0, 3.0, stats.norm(0, 1)),
     (5, 'complex_normal', None, 0.0, 0.5, 0.75, stats.norm(0, math.sqrt(0.5))),
     (6, 'exponential', lambda: s_exponential(6), 1.0, 1.0, 9.0, stats.expon()),
     (7, 'gamma(2)', lambda: s_gamma(7, 2.0), 2.0, 2.0, 24.0, stats.gamma(2.0)),
     (8, 'gamma(0.5)', lambda: s_gamma(8, 0.5), 0.5, 0.5, 3.75, stats.gamma(0.5)),
     (9, 'bernoulli(0.3)', lambda: s_bernoulli(9, 0.3), 0.3, 0.21, 0.0777, None),
     (10, 'phase', lambda: s_phase(10), pi, (2*pi)**2/12, (2*pi)**4/80, stats.uniform(0, 2*pi)),
     (11, 'binomial(445,0.01)', lambda: s_binomial(11, 445, 0.01), 4.45, 4.4055, 4.4055*(1+3*443*0.0099), None),
     (12, 'categorical([0.5,0.25,0.25])', None, 0.75, 0.6875, 0.76953125, None),
    ]
    res = []
    def check(d, name, xs, mu, s2, mu4, dist):
        xs = np.asarray(xs, dtype=np.float64)
        m = float(np.sum(xs)) / n
        v = float(np.sum((xs - m) ** 2)) / (n - 1)
        zm = (m - mu) / math.sqrt(s2 / n)
        zv = (v - s2) / math.sqrt((mu4 - s2 * s2) / n)
        r = dict(d=d, call=name, mean=m, var=v, z_mean=zm, z_var=zv, pass_moments=abs(zm) <= 3.2905 and abs(zv) <= 3.2905)
        if dist is not None:
            Dn = stats.kstest(xs, dist.cdf).statistic
            r['sqrtn_D'] = math.sqrt(n) * Dn; r['pass_ks'] = r['sqrtn_D'] <= 1.9495
        res.append(r); print(r, flush=True)
    for d, name, f, mu, s2, mu4, dist in rows:
        if d == 5:
            a, b = s_complex_normal(5)
            check(5, 'complex_normal re', a, mu, s2, mu4, dist); check(5, 'complex_normal im', b, mu, s2, mu4, dist)
        elif d == 12:
            xs, fb = s_categorical(12, [0.5, 0.25, 0.25]); print('categorical fallback count', fb)
            check(12, name, xs, mu, s2, mu4, dist)
        else:
            check(d, name, f(), mu, s2, mu4, dist)
    print('max |z|:', max(max(abs(r['z_mean']), abs(r['z_var'])) for r in res))
    print('KS range:', min(r['sqrtn_D'] for r in res if 'sqrtn_D' in r), max(r['sqrtn_D'] for r in res if 'sqrtn_D' in r))
    print('all pass:', all(r['pass_moments'] and r.get('pass_ks', True) for r in res))
    json.dump(res, open(out_path('tv_exe_016.json'), 'w'), indent=1, default=lambda o: o.item())

    # uniform(a,b) with u = 1 - 2^-53: how often is the result exactly b?
    rg = np.random.default_rng(7); cnt = 0; N = 100000; umax = 1.0 - 2.0 ** -53
    for _ in range(N):
        a = float(rg.uniform(-1e3, 1e3)); b = a + float(rg.uniform(0, 1e3))
        if a + (b - a) * umax == b: cnt += 1
    print('uniform(a,b) == b at u = 1-2^-53: %d of %d (%.3f)' % (cnt, N, cnt / N))
    # categorical fallback: random positive weights, u = 1 - 2^-53 must still hit a category
    fails = 0
    for _ in range(200000):
        k = int(rg.integers(1, 8)); w = [float(x) for x in rg.exponential(1.0, k) * rg.choice([1e-300, 1e-3, 1, 1e3, 1e300])]
        if rg.random() < 0.3: w[int(rg.integers(0, k))] = 0.0
        W = 0.0
        for wi in w: W = W + wi
        if not (W > 0 and math.isfinite(W)): continue
        uu = umax * W; acc = 0.0; hit = None
        for i, wi in enumerate(w):
            acc = acc + wi
            if uu < acc: hit = i; break
        if hit is None: fails += 1
    print('categorical fallback reached with W > 0 finite:', fails)

def uniform_end_value():
    # uniform(a, b) = a + (b - a) * u can return b.
    import math, random, struct
    import numpy as np
    from scipy import stats

    def ulp_hex(x): return float.hex(x)
    U_MAX = 1.0 - 2.0 ** -53

    # 1. uniform(a, b) = a + (b - a) * u can return b
    print('uniform(1,2) at u = 1-2^-53 ->', 1.0 + (2.0 - 1.0) * U_MAX, '== 2.0:', 1.0 + (2.0 - 1.0) * U_MAX == 2.0)
    print('uniform(0,1) at u = 1-2^-53 ->', ulp_hex(0.0 + 1.0 * U_MAX))

def categorical_domain():
    # fl(u W) < W for every uniform01 value u when 2^-1022 < W < inf.
    import math, random, struct
    import numpy as np
    from scipy import stats

    def ulp_hex(x): return float.hex(x)
    U_MAX = 1.0 - 2.0 ** -53

    # 2. categorical: fl(u*W) < W for every uniform01 value u iff ... ; worst case is u = 1-2^-53
    def ok(W): return U_MAX * W < W
    cases = {'2^-1022': 2.0 ** -1022, 'nextafter(2^-1022, inf)': np.nextafter(2.0 ** -1022, np.inf),
             'largest subnormal': np.nextafter(2.0 ** -1022, 0.0), 'smallest subnormal': 5e-324,
             '2^-1021': 2.0 ** -1021, '1.0': 1.0, '2^1023': 2.0 ** 1023, 'DBL_MAX': np.finfo(float).max}
    for k, W in cases.items(): print('  fl(u_max*W) < W for W = %-24s: %s' % (k, ok(float(W))))
    rng = random.Random(20261029); bad_normal = 0; n_norm = 0
    for e in range(-1022, 1024):
        for _ in range(200):
            m = 1.0 + rng.random()
            W = math.ldexp(m, e)
            if math.isinf(W): continue
            n_norm += 1
            if W > 2.0 ** -1022 and not ok(W): bad_normal += 1
    pow2_bad = [e for e in range(-1021, 1024) if not ok(math.ldexp(1.0, e))]
    sub_bad = sum(1 for i in range(1, 2000) if not ok(i * 5e-324))
    print('  normal W > 2^-1022 sampled: %d, failures: %d; powers of two 2^-1021..2^1023 failing: %s; subnormal multiples failing (of 1999): %d'
          % (n_norm, bad_normal, pow2_bad, sub_bad))
    # fallback reachability check by direct simulation of the pseudocode with u = u_max
    def categorical(w, u):
        W = 0.0
        for x in w: W = W + x
        uu = u * W; acc = 0.0
        for i, x in enumerate(w):
            acc = acc + x
            if uu < acc: return i
        return len(w) - 1, 'fallback'
    print('  categorical([2^-1022], u_max):', categorical([2.0 ** -1022], U_MAX))
    print('  categorical([1e-310, 0.0], u_max):', categorical([1e-310, 0.0], U_MAX))

def ks_and_normal_quantiles():
    # KS critical value and the 99.9 % two-sided normal quantile.
    import math, random, struct
    import numpy as np
    from scipy import stats

    def ulp_hex(x): return float.hex(x)
    U_MAX = 1.0 - 2.0 ** -53

    # 4. KS critical value (asymptotic Kolmogorov distribution, alpha = 0.001)
    print('kstwobign.ppf(0.999) =', stats.kstwobign.ppf(0.999))
    # 99.9 % two-sided normal quantile
    print('norm.ppf(0.9995) =', stats.norm.ppf(0.9995))

def tv016_moments():
    # Closed-form fourth central moments used in TV-EXE-016.
    import math, random, struct
    import numpy as np
    from scipy import stats

    def ulp_hex(x): return float.hex(x)
    U_MAX = 1.0 - 2.0 ** -53

    # 5. theoretical 4th central moments used in TV-EXE-016
    print('uniform_int(-3,5): var', (81 - 1) / 12, 'mu4', (81 - 1) * (3 * 81 - 7) / 240, '236/3 =', 236 / 3)
    n, p = 445, 0.01; q = 1 - p
    print('binomial mu4 closed form', n * p * q * (1 + 3 * (n - 2) * p * q))

SECTIONS = [tv_exe_001_003, tv_exe_016, uniform_end_value, categorical_domain, ks_and_normal_quantiles, tv016_moments]

if __name__ == '__main__':
    for fn in SECTIONS:
        print('=== ' + fn.__name__, flush=True)
        fn()
