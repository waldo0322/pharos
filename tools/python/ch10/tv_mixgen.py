# SPDX-License-Identifier: MIT
# tv_mixgen.py -- CH10 TV-SCN-009 (MDL-SCN-MIXGEN-v1 aircraft member sampling of 10.4.1 with the CH10 TargetId blocks,
# the ground point of CH05 5.11.2, spawn acceptance and the redraw bundles S and M of 10.4.2), TV-SCN-010
# (MDL-SCN-MINSEP-v1 predicate, EQ-10-017) and TV-SCN-015 (the redraws of a 20-member aircraft group).
# Aircraft groups of kind AIRCRAFT with maneuver NONE: level straight flight at constant speed (CH05 EQ-05-009 with
# a_t = a_h = q = 0), a great circle at constant height on CURVED-SPHERE and a straight line on FLAT.
# Every member uses the group's single track_class; parameter index 7 is reserved and draws nothing (10.4.1).
# The minimum-separation window of a pair ends at the earlier t_stop (EQ-05-059; t_stop = T_end without life_us).
# Run: python -I tools/python/ch10/tv_mixgen.py  (prints the TV-SCN-009, 010 and 015 values as JSON)
import json
import math
import os
import sys
from fractions import Fraction
sys.dont_write_bytecode = True  # no __pycache__ under tools/
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ch10lib import DR, TD, TD_LONGEST, beamwidth_1w, beamwidth_1w_exact, coverage, enu_to_rbe, gauss_radius, \
    sphere_point, stream, wrap_pi

KD2R = math.pi / 180.0
EB = 15.0 * KD2R
GRID_US = 50000                        # scenario.check_grid_us (10.2.3)
REDRAW_LIMIT = 100                     # scenario.redraw_limit (10.2.3)
T_END_US = 180000000                   # run.end_us of the TV-SCN-009 input


def norm(v):
    return math.sqrt((v[0] * v[0] + v[1] * v[1]) + v[2] * v[2])


def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def scal(s, a):
    return (s * a[0], s * a[1], s * a[2])


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]


def rot(k, th, w):
    c, s = math.cos(th), math.sin(th)
    kw = cross(k, w)
    kd = dot(k, w)
    return (w[0] * c + kw[0] * s + k[0] * kd * (1 - c), w[1] * c + kw[1] * s + k[1] * kd * (1 - c),
            w[2] * c + kw[2] * s + k[2] * kd * (1 - c))


class Geo:
    """Site at latitude lat_deg, height hs, face azimuth 0; earth CURVED-SPHERE (line of sight SPHERICAL) or FLAT
    (line of sight NONE); coverage with the receive window of the dwell length td."""

    def __init__(self, earth, lat_deg=0.0, hs=0.0, td=TD_LONGEST):
        self.earth = earth
        self.td = td
        self.hs = hs
        lat = lat_deg * KD2R
        self.RG = gauss_radius(lat)
        self.cG = (0.0, 0.0, -(self.RG + hs))
        self.k = (0.0, math.cos(lat), math.sin(lat))

    def spawn_point(self, R0, B0_deg, h0, af_deg=0.0):
        # 10.4.1 operation order of CH05 EQ-05-063; on CURVED-SPHERE the ground point is mapped by EQ-05-012
        a0 = (af_deg + B0_deg) * KD2R
        if self.earth == 'FLAT':
            d = h0 - self.hs
            s0 = math.sqrt(R0 * R0 - d * d)
            x0, y0 = s0 * math.sin(a0), s0 * math.cos(a0)
            return (x0, y0), (x0, y0, h0 - self.hs)
        a = self.RG + h0
        b = self.RG + self.hs
        c = ((a * a + b * b) - R0 * R0) / ((2.0 * a) * b)
        s0 = self.RG * math.acos(c)
        x0, y0 = s0 * math.sin(a0), s0 * math.cos(a0)
        s = math.sqrt(x0 * x0 + y0 * y0)
        A = math.atan2(x0, y0)
        return (x0, y0), sphere_point(s, A, h0, self.RG, self.hs)

    def straight(self, p0, course_deg, v):
        chi = course_deg * KD2R
        if self.earth == 'FLAT':
            vv = (v * math.sin(chi), v * math.cos(chi), 0.0)
            return lambda t: add(p0, scal(t, vv))
        q = sub(p0, self.cG)
        r = norm(q)
        u = scal(1.0 / r, q)
        ku = cross(self.k, u)
        e = scal(1.0 / norm(ku), ku)
        n = cross(u, e)
        eh = add(scal(math.sin(chi), e), scal(math.cos(chi), n))
        w = scal(v / r, cross(u, eh))
        wn = norm(w)
        wk = scal(1.0 / wn, w)
        return lambda t: add(self.cG, rot(wk, wn * t, q))

    def cover(self, p, wf=8):
        return coverage(p, wf, earth='CURVED-SPHERE' if self.earth != 'FLAT' else 'FLAT-NONE', RG=self.RG,
                        hs=self.hs, td=self.td)[0]


def minsep_ok(pa, pb, wfa=8, wfb=8, two_way=False):
    """EQ-10-017 at one grid time for two covered targets: True when MS holds there, and the predicate values."""
    ra, Ba, Ea = enu_to_rbe(pa)
    rb, Bb, Eb = enu_to_rbe(pb)
    if two_way:
        tb = max(beamwidth_1w_exact(Ba, 4), beamwidth_1w_exact(Bb, 4))
        te = max(beamwidth_1w_exact(Ea - EB, 4), beamwidth_1w_exact(Eb - EB, 4))
    else:
        tb = max(beamwidth_1w(Ba), beamwidth_1w(Bb))
        te = max(beamwidth_1w(Ea - EB), beamwidth_1w(Eb - EB))
    db = abs(wrap_pi(Ba - Bb))
    de = abs(Ea - Eb)
    dr = abs(ra - rb)
    thr_r = 2.0 * max(DR[wfa - 1], DR[wfb - 1])
    ang = (db >= tb) or (de >= te)
    rng = dr >= thr_r
    return ang or rng, dict(db=db, tb=tb, de=de, te=te, dr=dr, thr_r=thr_r)


# The TV-SCN-009 group (10.4.6 input).
GROUP = dict(spawn_us=(0, 60000000), slant_range_m=(20000.0, 100000.0), bearing_max_deg=60.0,
             alt_m=(790.0, 4570.0), speed_mps=(251.0, 457.0), course_spread_deg=45.0,
             rcs_set_m2=[4.0, 2.0, 1.5, 1.7, 1.2, 1.9], min_elev_deg=0.5, waveform=8)


def round_half_away(x):
    q = abs(Fraction(x))
    n = math.floor(q + Fraction(1, 2))
    return n if x >= 0 else -n


class RedrawLimit(Exception):
    """SCN_REDRAW_LIMIT: every one of the REDRAW_LIMIT attempts failed (10.4.2)."""

    def __init__(self, tid, log):
        super().__init__('SCN_REDRAW_LIMIT target %d' % tid)
        self.tid = tid
        self.log = log


def sample_member(M, r, tid, geo, G, accepted, t_end_us=T_END_US, redraw_limit=REDRAW_LIMIT):
    """Algorithm 10.2 for one member of an AIRCRAFT group with maneuver NONE (EQ-10-014, EQ-10-015)."""
    st = {j: stream(M, r, 1, tid, j) for j in range(7)}
    u = lambda j: st[j].uniform01()
    lin = lambda lo, hi, x: lo + (hi - lo) * x
    t_a, t_b = G['spawn_us']
    spawn = round_half_away(lin(float(t_a), float(t_b), u(0)))
    R0 = lin(G['slant_range_m'][0], G['slant_range_m'][1], u(1))
    B0 = lin(-G['bearing_max_deg'], G['bearing_max_deg'], u(2))
    h0 = lin(G['alt_m'][0], G['alt_m'][1], u(3))
    v0 = lin(G['speed_mps'][0], G['speed_mps'][1], u(4))
    dchi = lin(-G['course_spread_deg'], G['course_spread_deg'], u(5))
    K = len(G['rcs_set_m2'])
    irc = min(int(math.floor(u(6) * K)), K - 1)
    attempts = 1
    log = []
    while True:
        xy, p0 = geo.spawn_point(R0, B0, h0)
        r0, Bq, Eq = enu_to_rbe(p0)
        ok_cov = geo.cover(p0, G['waveform'])
        ok_el = Eq >= G['min_elev_deg'] * KD2R
        reason = None
        chi = ((0.0 + B0) + 180.0) + dchi
        if chi >= 360.0:
            chi = chi - 360.0
        elif chi < 0.0:
            chi = chi + 360.0
            if chi == 360.0:
                chi = 0.0
        if not (ok_cov and ok_el):
            reason = 'SPAWN'
            log.append({'attempt': attempts, 'reason': 'SPAWN', 'cov': ok_cov, 'elev_deg': Eq / KD2R, 'R0': R0,
                        'B0_deg': B0, 'h0': h0, 'range_m': r0})
        else:
            traj = geo.straight(p0, chi, v0)
            for other in accepted:
                t0 = max(spawn, other['spawn_us'])
                t1 = min(t_end_us, other['t_stop_us'])
                m = -(-t0 // GRID_US)
                hit = None
                while GRID_US * m < t1:
                    t = GRID_US * m
                    pa = traj((t - spawn) / 1e6)
                    pb = other['traj']((t - other['spawn_us']) / 1e6)
                    if geo.cover(pa) and geo.cover(pb):
                        ok, _ = minsep_ok(pa, pb)
                        if not ok:
                            hit = (other['id'], t)
                            break
                    m += 1
                if hit:
                    reason = 'MINSEP'
                    log.append({'attempt': attempts, 'reason': 'MINSEP', 'with': hit[0], 't_us': hit[1]})
                    break
            if reason is None:
                return dict(id=tid, spawn_us=spawn, R0=R0, B0_deg=B0, h0=h0, v0=v0, course_deg=chi,
                            rcs=G['rcs_set_m2'][irc], type_index=irc, x0=xy[0], y0=xy[1], E0_deg=Eq / KD2R,
                            attempts=attempts, log=log, traj=traj, t_stop_us=t_end_us)
        attempts += 1
        if attempts > redraw_limit:
            raise RedrawLimit(tid, log)
        R0 = lin(G['slant_range_m'][0], G['slant_range_m'][1], u(1))
        B0 = lin(-G['bearing_max_deg'], G['bearing_max_deg'], u(2))
        h0 = lin(G['alt_m'][0], G['alt_m'][1], u(3))
        if reason == 'MINSEP':
            dchi = lin(-G['course_spread_deg'], G['course_spread_deg'], u(5))


def group(M, r, g, count, geo, G):
    """The members m = 0 .. count - 1 of group ordinal g (TargetId (g + 1) 2^16 + m), each checked against the
    members accepted before it."""
    acc = []
    for m in range(count):
        acc.append(sample_member(M, r, (g + 1) * 65536 + m, geo, G, acc))
    return acc


def public(mem):
    return {k: v for k, v in mem.items() if k != 'traj'}


# The two targets of TV-SCN-010 (10.5 input): name, spawn position in ENU (m), course (deg), speed (m/s); spawn at 0.
TV010 = [('a', (-5000.0, 60000.0, 3000.0), 90.0, 250.0), ('b', (5000.0, 60050.0, 3000.0), 270.0, 250.0)]


def tv_scn_010():
    """Two crossing straight-line targets on FLAT, line of sight NONE: first and last grid time violating EQ-10-017
    for ONE-WAY and TWO-WAY, and the predicate values at the first ONE-WAY violation and at time 0."""
    geo = Geo('FLAT')
    (_, pa0, ca, va), (_, pb0, cb, vb) = TV010
    ta = geo.straight(pa0, ca, va)
    tb = geo.straight(pb0, cb, vb)
    out = {}
    for name, two_way in (('ONE-WAY', False), ('TWO-WAY', True)):
        first = last = detail = None
        for m in range(0, 801):
            t = GRID_US * m
            ok, info = minsep_ok(ta(t / 1e6), tb(t / 1e6), two_way=two_way)
            if not ok:
                if first is None:
                    first, detail = t, info
                last = t
        out[name] = dict(first_violation_us=first, last_violation_us=last, detail_at_first=detail)
    out['at_t0'] = minsep_ok(pa0, pb0)[1]
    return out


def main():
    M, r = 20261023, 0
    out = {}
    for earth in ('CURVED-SPHERE', 'FLAT'):
        out['TV-SCN-009/' + earth] = [public(x) for x in group(M, r, 0, 3, Geo(earth), GROUP)]
    geo = Geo('CURVED-SPHERE')
    n8 = group(M, r, 0, 8, geo, GROUP)
    n20 = group(M, r, 0, 20, geo, GROUP)
    out['n8_attempts'] = [x['attempts'] for x in n8]
    out['n20_attempts'] = [x['attempts'] for x in n20]
    out['nested_8_of_20'] = all(public(n8[m]) == public(n20[m]) for m in range(8))
    wide = dict(GROUP, slant_range_m=(20000.0, 150000.0))
    out['TV-SCN-009/redraw'] = public(group(M, r, 1, 1, geo, wide)[0])
    for name, g, lo, hi in (('redraw_limit, 1 ms', Geo('CURVED-SPHERE', td=TD), 140000.0, 150000.0),
                            ('redraw_limit, 2 ms', geo, 290000.0, 300000.0)):
        far = dict(GROUP, slant_range_m=(lo, hi))
        try:
            group(M, r, 0, 1, g, far)
            out['TV-SCN-009/' + name] = None
        except RedrawLimit as e:
            out['TV-SCN-009/' + name] = dict(target=e.tid, attempts=len(e.log))
    out['TV-SCN-010'] = tv_scn_010()
    out['TV-SCN-015'] = [public(x) for x in group(4242, 0, 0, 20, geo, GROUP)]
    json.dump(out, sys.stdout, indent=1)
    print()
    return 0


if __name__ == '__main__':
    sys.exit(main())
