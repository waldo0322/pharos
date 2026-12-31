# SPDX-License-Identifier: MIT
# tv_arc.py -- CH10 MDL-SCN-ARC-v1.
#   TV-SCN-011: AIRCRAFT-ARC expansion (EQ-10-008 - EQ-10-012, Algorithm 10.3 operation order) for the input of
#               10.3.4 (R_a = 90 km and 125 km, h_a = 5 000 m, v_a = 280 m/s, CW, turns 3 g TOWARD at 40 s and
#               5 g AWAY at 110 s, L = 180 s, LATERAL, TIME) and the properties of the expanded trajectory, found by
#               integrating CH05 EQ-05-009 (a_t = q = 0) with SciPy DOP853 (rtol 1e-12) and reading it on the 20 Hz grid.
#   10.3.4 bullets: one 90 deg TOWARD turn (slant range at 60, 120, 180 s), the arc term superposed during a 3 g TURN
#               (EQ-10-007, end time EQ-05-018), and the maximum slant range of 3 g and 5 g AWAY turns at 133 km.
# Run: python -I tools/python/ch10/tv_arc.py   (writes tv_arc_out.json next to this file)
import json, math, os, sys
from fractions import Fraction
sys.dont_write_bytecode = True  # no __pycache__ under tools/
import numpy as np
from scipy.integrate import solve_ivp
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ch10lib import gauss_radius, sphere_point, enu_to_rbe, G0

K_D2R = math.pi / 180.0
RISE_US, FALL_US = 1_900_000, 3_500_000          # target_model.aircraft.rise_us, fall_us (CH05 TIME defaults)
RMAX8 = 135865.9419656                             # waveform 8 receive-window upper edge (CH04 EQ-04-037)


def llround(x):
    q = abs(Fraction(x))
    n = math.floor(q + Fraction(1, 2))
    return n if x >= 0 else -n


def sec(us):
    return float(us) / 1e6                          # EQ-03-003: one division


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]


def norm(a):
    return math.sqrt((a[0] * a[0] + a[1] * a[1]) + a[2] * a[2])


def fold(x):
    if x >= 360.0:
        x = x - 360.0
    if x < 0.0:
        x = x + 360.0
    return x


def expand_arc(R_a, h_a, v_a, B_c_deg, direction, turns, L_us, lat_deg=0.0, h_s=0.0, af_deg=0.0, variant='LATERAL'):
    """Algorithm 10.3 (CURVED-SPHERE). turns: list of (t_on_us, n_g, angle_deg, side)."""
    d = 1.0 if direction == 'CW' else -1.0
    lat = lat_deg * K_D2R
    RG = gauss_radius(lat)
    a = RG + h_a
    b = RG + h_s
    c = ((a * a + b * b) - R_a * R_a) / ((2.0 * a) * b)
    assert -1.0 < c < 1.0
    psi = math.acos(c)
    s_a = RG * psi
    rho_a = a * math.sin(psi)
    a_arc = d * (((v_a * v_a) * math.cos(psi)) / rho_a)
    ramps = sec(RISE_US + FALL_US) / 2.0
    tl = []
    for (t_on, n_g, ang, side) in turns:
        a_pl = n_g * G0 if variant == 'LATERAL' else G0 * math.sqrt(n_g * n_g - 1.0)
        sigma = d if side == 'TOWARD' else -d
        theta = ang * K_D2R
        P = llround(((theta * v_a - (sigma * a_arc + a_pl) * ramps) / a_pl) * 1e6)
        t_off = (t_on + RISE_US) + P
        D = (t_off + FALL_US) - t_on
        tl.append(dict(t_on=t_on, t_off=t_off, D=D, P=P, sigma=sigma, a_pl=a_pl))
    lam = (v_a * sec(L_us - sum(t['D'] for t in tl))) / rho_a
    A0 = (af_deg + B_c_deg) * K_D2R - d * (lam / 2.0)
    x0 = s_a * math.sin(A0)
    y0 = s_a * math.cos(A0)
    s = math.sqrt(x0 * x0 + y0 * y0)
    A = math.atan2(x0, y0)
    psi0 = s / RG
    p0 = sphere_point(s, A, h_a, RG, h_s)                       # EQ-04-024
    q = (p0[0], p0[1], p0[2] + (RG + h_s))
    nq = norm(q)
    u0 = (q[0] / nq, q[1] / nq, q[2] / nq)
    k = (0.0, math.cos(lat), math.sin(lat))
    ek = cross(k, u0)
    ne = norm(ek)
    e0 = (ek[0] / ne, ek[1] / ne, ek[2] / ne)
    n0 = cross(u0, e0)
    eout = (math.cos(psi0) * math.sin(A), math.cos(psi0) * math.cos(A), -math.sin(psi0))
    co = cross(eout, u0)
    eh = (d * co[0], d * co[1], d * co[2])
    chi0 = math.atan2(dot(eh, e0), dot(eh, n0))
    course = fold(chi0 / K_D2R)
    bp = [(0, a_arc)]
    for t in tl:
        bp += [(t['t_on'], a_arc), (t['t_on'] + RISE_US, t['sigma'] * t['a_pl']), (t['t_off'], t['sigma'] * t['a_pl']),
               (t['t_off'] + FALL_US, a_arc)]
    bp2 = [bp[0]]
    for p in bp[1:]:
        if p[0] != bp2[-1][0]:
            bp2.append(p)
    return dict(psi=psi, s_a=s_a, rho_a=rho_a, a_arc=a_arc, turns=tl, lam=lam, A0_deg=A0 / K_D2R, x0=x0, y0=y0,
                course_deg=course, a_h=bp2, RG=RG, h_a=h_a, v_a=v_a, lat=lat, h_s=h_s)


def ah_at(bp, t_us):
    if t_us <= bp[0][0]:
        return bp[0][1]
    for i in range(len(bp) - 1):
        t0, c0 = bp[i]
        t1, c1 = bp[i + 1]
        if t0 <= t_us < t1:
            return c0 + (c1 - c0) * (t_us - t0) / (t1 - t0)
    return bp[-1][1]


def simulate(ex, life_us, grid_us=50_000, a_h=None):
    """EQ-05-009 on the curvature sphere (a_t = q = 0), initial state EQ-05-012. Returns grid samples."""
    RG, h, v = ex['RG'], ex['h_a'], ex['v_a']
    cG = np.array([0.0, 0.0, -(RG + ex['h_s'])])
    ss = math.hypot(ex['x0'], ex['y0'])
    A = math.atan2(ex['x0'], ex['y0'])
    p0 = np.array(sphere_point(ss, A, h, RG, ex['h_s']))
    u = (p0 - cG) / np.linalg.norm(p0 - cG)
    k = np.array([0.0, math.cos(ex['lat']), math.sin(ex['lat'])])
    e0 = np.cross(k, u)
    e0 /= np.linalg.norm(e0)
    n0 = np.cross(u, e0)
    chi = ex['course_deg'] * K_D2R
    v0 = v * (math.sin(chi) * e0 + math.cos(chi) * n0)
    bp = ex['a_h'] if a_h is None else a_h

    def f(t, y):
        p = y[:3]
        vv = y[3:]
        qv = p - cG
        r = np.linalg.norm(qv)
        uu = qv / r
        sp = np.linalg.norm(vv)
        vh = vv - (vv @ uu) * uu
        ehh = vh / np.linalg.norm(vh)
        nr = np.cross(ehh, uu)
        sg = (vv @ uu) / sp
        cg = np.linalg.norm(vh) / sp
        ng = -sg * ehh + cg * uu
        acc = ah_at(bp, t * 1e6) * nr + (-(1.0 / r) * sp * sp * cg) * ng
        return np.concatenate([vv, acc])

    knots = sorted(set([0] + [b[0] for b in bp if 0 < b[0] < life_us] + [life_us]))
    grid = list(range(0, life_us + 1, grid_us))
    y = np.concatenate([p0, v0])
    out = []
    for i in range(len(knots) - 1):
        ta, tb = knots[i], knots[i + 1]
        te = [g for g in grid if ta <= g < tb] + ([tb] if i == len(knots) - 2 else [])
        sol = solve_ivp(f, (ta / 1e6, tb / 1e6), y, method='DOP853', rtol=1e-12, atol=1e-9, dense_output=True)
        for g in te:
            p = sol.sol(g / 1e6)[:3]
            rr, Bb, Ee = enu_to_rbe(tuple(p))
            alt = float(np.linalg.norm(p - cG) - RG)
            out.append((g, rr, Bb / K_D2R, Ee / K_D2R, alt))
        y = sol.y[:, -1]
    return out


def properties(ex, samples, R_a, L_us):
    t = np.array([s[0] for s in samples])
    R = np.array([s[1] for s in samples])
    B = np.array([s[2] for s in samples])
    E = np.array([s[3] for s in samples])
    alt = np.array([s[4] for s in samples])
    tu1, tu2 = ex['turns'][0], ex['turns'][1]
    w1 = t <= tu1['t_on']
    w2 = (t >= tu1['t_off'] + FALL_US) & (t < tu2['t_on'])
    w3 = (t >= tu2['t_off'] + FALL_US) & (t <= L_us)
    life = t < L_us                                   # truth life [t_spawn, t_end)
    return dict(maxdev_before_m=float(np.max(np.abs(R[w1] - R_a))),
                dev_after1_m=[float(np.min(R[w2] - R_a)), float(np.max(R[w2] - R_a))],
                dev_after2_m=[float(np.min(R[w3] - R_a)), float(np.max(R[w3] - R_a))],
                R_min_m=float(R.min()), R_max_m=float(R.max()),
                B_min_deg=float(B.min()), B_max_deg=float(B.max()),
                E_min_deg_life=float(E[life].min()), E_max_deg_life=float(E[life].max()),
                E_min_deg_all=float(E.min()), E_max_deg_all=float(E.max()),
                R_min_life=float(R[life].min()), R_max_life=float(R[life].max()),
                alt_dev_max_m=float(np.max(np.abs(alt - ex['h_a']))),
                n_samples=int(len(t)), n_life=int(life.sum()))


def turn_window_max(ex, samples, j):
    tu = ex['turns'][j]
    sel = [s[1] for s in samples if tu['t_on'] <= s[0] <= tu['t_off'] + FALL_US]
    return max(sel), min(sel)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    out = {}
    L = 180_000_000
    turns = [(40_000_000, 3.0, 360.0, 'TOWARD'), (110_000_000, 5.0, 360.0, 'AWAY')]
    for R_a in (90_000.0, 125_000.0):
        ex = expand_arc(R_a, 5000.0, 280.0, 0.0, 'CW', turns, L)
        smp = simulate(ex, L)
        pr = properties(ex, smp, R_a, L)
        mx = [turn_window_max(ex, smp, j) for j in range(2)]
        rec = {kk: vv for kk, vv in ex.items() if kk not in ('a_h', 'turns')}
        rec['turns'] = ex['turns']
        rec['a_h'] = [[tt, float(vv)] for tt, vv in ex['a_h']]
        rec['a_h_repr'] = '[' + ', '.join('[%d, %r]' % (tt, vv) for tt, vv in ex['a_h']) + ']'
        rec['props'] = pr
        rec['turn_window_range_max_min_m'] = mx
        rec['template'] = dict(
            P_positive=all(t['P'] > 0 for t in ex['turns']),
            gap_ok=ex['turns'][1]['t_on'] >= ex['turns'][0]['t_off'] + FALL_US,
            end_ok=ex['turns'][1]['t_off'] + FALL_US <= L,
            fov_ok=abs(0.0) + ex['lam'] / (2.0 * K_D2R) <= 60.0,
            fov_half_deg=ex['lam'] / (2.0 * K_D2R),
            away_max_range_m=mx[1][0], away_ok=mx[1][0] <= RMAX8,
            a_pl_le_limit=all(t['a_pl'] <= 68.64655 for t in ex['turns']))
        out['R=%d' % R_a] = rec
    # one 90 deg TOWARD turn (3 g at 40 s) under the TV-SCN-011 conditions (90 km)
    ex90 = expand_arc(90_000.0, 5000.0, 280.0, 0.0, 'CW', [(40_000_000, 3.0, 90.0, 'TOWARD')], L)
    s90 = simulate(ex90, L)
    d90 = {s[0]: s[1] for s in s90}
    out['turn90'] = dict(t_off=ex90['turns'][0]['t_off'], end_us=ex90['turns'][0]['t_off'] + FALL_US,
                         R_60s=d90[60_000_000], R_120s=d90[120_000_000], R_180s=d90[180_000_000],
                         monotone_after_turn=all(s90[i + 1][1] <= s90[i][1] for i in range(len(s90) - 1)
                                                 if s90[i][0] >= ex90['turns'][0]['t_off'] + FALL_US))
    # arc term superposed during a 3 g TURN (EQ-10-007), TURN end time from EQ-05-018 (|dchi| = 2 pi, v_on = 280)
    exs = expand_arc(90_000.0, 5000.0, 280.0, 0.0, 'CW', [(40_000_000, 3.0, 360.0, 'TOWARD')], L)
    a_pl = 3.0 * G0
    t_on = 40_000_000
    t_off18 = t_on + llround(((2.0 * math.pi * 280.0) / a_pl - (FALL_US - RISE_US) / 2e6) * 1e6)
    aarc = exs['a_arc']
    bps = [(0, aarc), (t_on, aarc), (t_on + RISE_US, aarc + a_pl), (t_off18, aarc + a_pl), (t_off18 + FALL_US, aarc)]
    ss_ = simulate(exs, L, a_h=bps)
    end = t_off18 + FALL_US
    g_end = next(s for s in ss_ if s[0] >= end)
    g_40 = next(s for s in ss_ if s[0] >= end + 40_000_000)
    rep = [s for s in simulate(exs, L) if s[0] >= exs['turns'][0]['t_off'] + FALL_US]
    out['superpose'] = dict(t_off_eq05018=t_off18, end_us=end, grid_end_us=g_end[0], dR_end_m=g_end[1] - 90_000.0,
                            grid_40_us=g_40[0], dR_40_m=g_40[1] - 90_000.0,
                            replacement_dR_end_m=rep[0][1] - 90_000.0,
                            replacement_t_off=exs['turns'][0]['t_off'])
    # AWAY excursion examples at 133 km (h 5 000 m, 280 m/s), one turn at 40 s
    aw = {}
    for ng in (3.0, 5.0):
        exa = expand_arc(133_000.0, 5000.0, 280.0, 0.0, 'CW', [(40_000_000, ng, 360.0, 'AWAY')], L)
        sa = simulate(exa, L)
        mx, mn = turn_window_max(exa, sa, 0)
        aw['%.0fg' % ng] = dict(t_off=exa['turns'][0]['t_off'], max_range_m=mx, min_range_m=mn,
                                closed_form_m=133_000.0 + 2.0 * 280.0 ** 2 / (ng * G0), exceeds=mx > RMAX8)
    out['away133'] = aw
    with open(os.path.join(here, 'tv_arc_out.json'), 'w', encoding='utf-8') as fh:
        json.dump(out, fh, indent=1)
    r90 = out['R=90000']
    p = r90['props']
    print('TV-SCN-011 90 km: psi %r s_a %r a_arc %r t_off %d %d lam %r A0 %r x0 %r y0 %r course %r'
          % (r90['psi'], r90['s_a'], r90['a_arc'], r90['turns'][0]['t_off'], r90['turns'][1]['t_off'], r90['lam'],
             r90['A0_deg'], r90['x0'], r90['y0'], r90['course_deg']))
    print('  a_h', r90['a_h_repr'])
    for key in ('R=90000', 'R=125000'):
        p = out[key]['props']
        print(key, 't_off', [t['t_off'] for t in out[key]['turns']], 'D', [t['D'] for t in out[key]['turns']],
              'before %.3g' % p['maxdev_before_m'], 'after1 %.1f..%.1f' % tuple(p['dev_after1_m']),
              'after2 %.1f..%.1f' % tuple(p['dev_after2_m']), 'R %.1f %.1f' % (p['R_min_m'], p['R_max_m']),
              'B %.2f %.2f' % (p['B_min_deg'], p['B_max_deg']), 'E(life) %.4f %.4f' % (p['E_min_deg_life'], p['E_max_deg_life']),
              'alt %.2g' % p['alt_dev_max_m'], 'template', out[key]['template'])
    print('turn90', out['turn90'])
    print('superpose', out['superpose'])
    print('away133', out['away133'])
    return 0


if __name__ == '__main__':
    sys.exit(main())
