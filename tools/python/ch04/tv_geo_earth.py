# SPDX-License-Identifier: MIT
# tv_geo_earth.py -- test vectors for CH04 Earth model, LOS, FOV, range window, rotation.
import sys, math, os
sys.dont_write_bytecode = True  # no __pycache__ under tools/ (appendix F F.4.6)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import geo_lib as g
import mpmath as mp
mp.mp.dps = 50

print('== Gauss sphere radii ==')
for lat in [0.0, 37.0, 45.0, 60.0, 90.0]:
    M, N, RG = g.radii(lat * g.D2R)
    print(f'lat {lat:5.1f}: M={M:.6f} N={N:.6f} RG={RG:.6f}')

# ---- curvature drop flat vs sphere at 135 km ----
print('\n== curvature drop (flat vs sphere) ==')
M, N, RG = g.radii(0.0)
for d in [60e3, 100e3, 120e3, 135e3, 150e3]:
    drop_RG = RG - math.sqrt(RG * RG - d * d)
    drop_6371 = 6371000.0 - math.sqrt(6371000.0**2 - d * d)
    print(f'd={d/1e3:.0f} km: drop(RG lat0)={drop_RG:.3f} m, drop(6371km)={drop_6371:.3f} m, '
          f'elev diff atan(drop/d)={math.degrees(math.atan2(drop_RG, d)):.4f} deg, psi/2={math.degrees(d/(2*RG)):.4f} deg')
print('ratio 0.6075/1.59 =', math.degrees(135e3 / (2 * RG)) / 1.59)

# ---- sphere vs ellipsoid drop at 135 km (exact on ellipsoid) ----
print('\n== sphere vs ellipsoid surface drop at horizontal distance d ==')

def ell_drop(lat, az, d, hs=0.0):
    site = (lat * g.D2R, 0.0, hs)
    ps = g.lla2ecef(*site)
    R = g.R_EN(site[0], site[1])
    # find delta such that ENU (d sin az, d cos az, -delta-hs?) lies on ellipsoid (h=0)
    def hgt(delta):
        pn = [d * math.sin(az * g.D2R), d * math.cos(az * g.D2R), -delta]
        pe = g.enu2ecef(pn, site)
        return g.ecef2lla_vermeille(*pe)[2]
    lo, hi = 0.0, 5000.0
    for _ in range(200):
        mid = 0.5 * (lo + hi)
        if hgt(mid) > 0.0:
            lo = mid
        else:
            hi = mid
    return 0.5 * (lo + hi)

for lat in [0.0, 37.0, 60.0]:
    M, N, RG = g.radii(lat * g.D2R)
    for d in [135e3]:
        dsph = RG - math.sqrt(RG * RG - d * d)
        drops = [ell_drop(lat, az, d) for az in range(0, 360, 5)]   # azimuth 0-355 deg in 5 deg steps (CH04 4.2.5)
        dev = max(abs(x - dsph) for x in drops)
        spread = max(drops) - min(drops)
        print(f'lat {lat}: sphere drop {dsph:.3f} m; ellipsoid drop min {min(drops):.3f} max {max(drops):.3f}; '
              f'max|ell-sph| = {dev:.3f} m; spread(max-min) = {spread:.3f} m')

# ellipsoidal height vs Gauss-sphere height for a point at ground distance 135 km, altitude 30 km
print('\n== h_G vs h_ell for targets ==')
for lat in [0.0, 37.0, 60.0]:
    M, N, RG = g.radii(lat * g.D2R)
    site = (lat * g.D2R, 0.0, 0.0)
    worst = 0
    for az in range(0, 360, 15):
        for hgt in [0.0, 10000.0, 30000.0, 100000.0]:
            pn = g.point_on_sphere_enu(135e3, hgt, az * g.D2R, 0.0, RG)
            pe = g.enu2ecef(pn, site)
            hell = g.ecef2lla_vermeille(*pe)[2]
            worst = max(worst, abs(hell - hgt))
    print(f'lat {lat}: max |h_ell - h_G| over az, h in {{0,10,30,100}} km at s=135 km: {worst:.3f} m')

# ---- c_G in ENU and ECEF ----
print('\n== Gauss sphere centre ==')
for (lat, lon, hs) in [(0.0, 0.0, 0.0), (37.0, 127.0, 50.0)]:
    M, N, RG = g.radii(lat * g.D2R)
    P0 = g.lla2ecef(lat * g.D2R, lon * g.D2R, 0.0)
    Rm = g.R_EN(lat * g.D2R, lon * g.D2R)
    nup = Rm[2]
    cG = [P0[i] - RG * nup[i] for i in range(3)]
    cG_enu = g.ecef2enu(cG, (lat * g.D2R, lon * g.D2R, hs))
    print(f'site ({lat},{lon},{hs}): RG={RG:.6f}  c_G ECEF=({cG[0]:.6f}, {cG[1]:.6f}, {cG[2]:.6f})  c_G ENU={[f"{v:.6f}" for v in cG_enu]}  |c_G|={math.sqrt(sum(v*v for v in cG)):.3f}')

# ---- horizon ranges ----
print('\n== horizon (arc distance) ==')
M, N, RG = g.radii(0.0)
k = g.k_eff(RG, -39e-9)
print(f'lat0 RG={RG:.4f} k={k:.10f} kRG={k*RG:.4f}')
M37, N37, RG37 = g.radii(37.0 * g.D2R)
print(f'lat37 RG={RG37:.4f} k={g.k_eff(RG37,-39e-9):.10f}; k(6371000)={g.k_eff(6371000.0,-39e-9):.10f}')
for hs in [0.0, 10.0]:
    for ht in [100.0, 1000.0, 3000.0, 10000.0]:
        sg = RG * (g.horizon_angle(hs, RG) + g.horizon_angle(ht, RG))
        se = k * RG * (g.horizon_angle(hs, k * RG) + g.horizon_angle(ht, k * RG))
        print(f'h_s={hs:5.1f} h_t={ht:7.1f}: SPHERICAL s_h={sg:.3f} m  EFFECTIVE s_h={se:.3f} m  approx sqrt(2Rh)={math.sqrt(2*RG*ht)+math.sqrt(2*RG*hs):.1f}')

print('\n== LOS cases (site lat 0, h_s as given, az 30 deg) ==')
cases = []
for hs in [0.0, 10.0]:
    for ht in [100.0, 1000.0]:
        sg = RG * (g.horizon_angle(hs, RG) + g.horizon_angle(ht, RG))
        se = k * RG * (g.horizon_angle(hs, k * RG) + g.horizon_angle(ht, k * RG))
        for s, tag in [(sg - 100.0, 'sg-100'), (sg + 100.0, 'sg+100'), (se - 100.0, 'se-100'), (se + 100.0, 'se+100')]:
            p = g.point_on_sphere_enu(s, ht, 30.0 * g.D2R, hs, RG)
            vS = g.los_visible(p, hs, RG, 'SPHERICAL')
            vE = g.los_visible(p, hs, RG, 'EFFECTIVE-EARTH')
            r, B, E = g.enu2be(p, 0.0)
            hG, psi = g.sphere_coords_enu(p, hs, RG)
            print(f'h_s={hs} h_t={ht} s={s:.3f} ({tag}): ENU=({p[0]:.3f},{p[1]:.3f},{p[2]:.3f}) r={r:.3f} E={math.degrees(E):.6f}deg hG={hG:.6f} psi={psi:.9e} SPH={vS} EFF={vE}')
# aircraft 1.26 km at 80 km (Blair target 1 numbers) flat vs curved elevation
print('\n== Blair target 1 example ==')
print('flat elev atan(1260/80000) =', math.degrees(math.atan2(1260.0, 80000.0)))
p = g.point_on_sphere_enu(80000.0, 1260.0, 0.0, 0.0, RG)
print('curved (ground arc 80 km, h 1260, lat0 RG, h_s 0): ENU', p, ' BE', [math.degrees(v) if i else v for i, v in enumerate(g.enu2be(p, 0.0))])
r80 = 80000.0
# slant range 80 km
# find s such that r=80 km
lo, hi = 70000.0, 80000.0
for _ in range(100):
    mid = 0.5 * (lo + hi)
    if g.enu2be(g.point_on_sphere_enu(mid, 1260.0, 0.0, 0.0, RG), 0.0)[0] < 80000.0:
        lo = mid
    else:
        hi = mid
p = g.point_on_sphere_enu(mid, 1260.0, 0.0, 0.0, RG)
print('curved slant 80 km: s=', mid, ' E=', math.degrees(g.enu2be(p, 0.0)[2]))

# ---- range window ----
print('\n== range window per waveform (t_d = 1000 us) ==')
taus_us = [1.35, 2.25, 4.05, 5.85, 11.70, 23.40, 46.8, 93.6]
td = 1000 / 1e6
for i, t in enumerate(taus_us, 1):
    tau = t / 1e6
    rmin, rmax = g.range_window(tau, td)
    print(f'wf {i}: tau={t} us  R_min={rmin:.4f} m  R_max={rmax:.4f} m')
print('c t_d/2 =', g.C_MPS * td * 0.5, ' echo2 upper wf8 =', g.C_MPS * td * 0.5 + g.range_window(93.6e-6, td)[1])
print('c=3e8 values wf8:', 3e8 * 93.6e-6 / 2, 3e8 * (td - 93.6e-6) / 2)

# FOV boundaries
print('\n== FOV boundary (bmax=ebmax=60 deg, e_b=15 deg) ==')
eb = 15 * g.D2R; bm = 60 * g.D2R
for (Bd, Ed) in [(60.0, 15.0), (-60.0, 15.0), (0.0, 75.0), (0.0, -45.0)]:
    for dl in [-1e-6, 0.0, 1e-6]:
        B = Bd * g.D2R + (dl if Bd != 0 else 0.0) * (1 if Bd > 0 else -1)
        E = Ed * g.D2R + (dl if Bd == 0 else 0.0) * (1 if Ed > 15 else -1)
        print(f'B={math.degrees(B):.9f} E={math.degrees(E):.9f} -> inside={g.fov_angles(B, E, eb, bm, bm)}')
# binary64 value of 60 deg etc
print('60*D2R =', repr(60 * g.D2R), ' 75*D2R-15*D2R =', repr(75 * g.D2R - 15 * g.D2R), ' |E-eb|<=? ', abs(75 * g.D2R - 15 * g.D2R) <= 60 * g.D2R)
print('(-45 - 15)*: ', abs(-45 * g.D2R - 15 * g.D2R) <= 60 * g.D2R)

# ---- Earth rotation bounds ----
print('\n== rotation ==')
w = g.OMEGA
for v in [251.0, 457.0, 2000.0, 3000.0]:
    print(f'v={v}: |2 w x v| <= {2*w*v:.5f} m/s^2; displacement over 2 s = {0.5*2*w*v*4:.4f} m, 4 s = {0.5*2*w*v*16:.4f} m')
print('centrifugal w^2 * 150 km =', w * w * 150e3)
