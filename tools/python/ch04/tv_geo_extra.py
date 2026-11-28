# SPDX-License-Identifier: MIT
# tv_geo_extra.py -- extra [D] numbers for CH04 (effective-earth elevation offset and horizon, tilt,
# deg->rad, local-basis domain).
import sys, os, math
sys.dont_write_bytecode = True  # no __pycache__ under tools/ (appendix F F.4.6)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import geo_lib as g
M, N, RG = g.radii(0.0)
k = g.k_eff(RG, -39e-9)
def elev(s, h, rho, hs=0.0):
    psi = s / rho
    x = (rho + h) * math.sin(psi); z = (rho + h) * math.cos(psi) - (rho + hs)
    return math.atan2(z, x)
for (s, h) in [(50e3, 1000.0), (100e3, 1000.0), (135e3, 1000.0), (135e3, 10000.0)]:
    Eg = elev(s, h, RG); Ee = elev(s, h, k * RG)
    print(f's={s/1e3:.0f} km h={h:.0f}: E_geo={math.degrees(Eg):.4f} deg E_eff={math.degrees(Ee):.4f} deg diff={math.degrees(Ee-Eg):.4f} deg ({(Ee-Eg)*1e3:.3f} mrad), approx psi/2(1-1/k)={math.degrees(s/RG/2*(1-1/k)):.4f}')
print('tilt psi at 135 km =', math.degrees(135e3 / RG), 'deg;', 135e3 / RG, 'rad')
for v in [251.0, 457.0]:
    print(f'v={v}: v^2/RG = {v*v/RG:.5f} m/s^2')
print('7g*sin(psi135)=', 7 * 9.80665 * math.sin(135e3 / RG))
for d in [60.0, 75.0, 15.0, 45.0, -45.0, 0.9, 140.0]:
    print(f'deg {d} -> rad {repr(d * (math.pi / 180.0))}  alt d*pi/180 {repr(d * math.pi / 180.0)}')
# EQ-04-025 domain |k x u| >= 1e-3 at the latitude limit 85 deg (MDL-GEO-FRAMES-v1), Gauss radius of that latitude
print('asin(1e-3) =', math.degrees(math.asin(1e-3)), 'deg')
for lat in [85.0]:
    phi = lat * g.D2R
    RGl = g.radii(phi)[2]
    kh = (0.0, math.cos(phi), math.sin(phi))
    th = (90.0 - lat) * g.D2R - math.asin(1e-3)
    print(f'site lat {lat}: R_G = {RGl:.3f} m; arc distance toward the pole where |k x u| = 1e-3: {RGl * th:.1f} m')
    for s_lim in [150e3, 200e3]:
        worst = 1.0
        psi = s_lim / RGl
        for az10 in range(0, 3600):
            az = az10 * 0.1 * g.D2R
            u = (math.sin(psi) * math.sin(az), math.sin(psi) * math.cos(az), math.cos(psi))
            cx = (kh[1] * u[2] - kh[2] * u[1], kh[2] * u[0] - kh[0] * u[2], kh[0] * u[1] - kh[1] * u[0])
            worst = min(worst, math.sqrt((cx[0] * cx[0] + cx[1] * cx[1]) + cx[2] * cx[2]))
        print(f'site lat {lat}: min |k x u| for arc distance <= {s_lim / 1e3:.0f} km = {worst:.4f}')
# EQ-04-028, EQ-04-029 over the allowed dn/dh range [-1.5e-7, 1.0e-7] (MDL-GEO-LOS-v1), site lat 0, h_s = 0
print(f'lat 0: SPHERICAL s_h(h_t = 1000 m) = {RG * g.horizon_angle(1000.0, RG):.1f} m')
for dndh in [-39e-9, 1.0e-7, -1.5e-7]:
    ke = g.k_eff(RG, dndh)
    sh = ke * RG * (g.horizon_angle(0.0, ke * RG) + g.horizon_angle(1000.0, ke * RG))
    print(f'lat 0, dn/dh = {dndh:+.2e} 1/m: k_e = {ke:.4f}; EFFECTIVE-EARTH s_h(h_t = 1000 m) = {sh:.1f} m')
for lat in [0.0, 85.0]:
    RGl = g.radii(lat * g.D2R)[2]
    print(f'lat {lat}: -1/R_G = {-1.0 / RGl:.4e} 1/m; k_e at dn/dh = -1.5e-7: {g.k_eff(RGl, -1.5e-7):.2f}')
# spawn elevation 0.5 deg (scenario.min_elev_deg, CH10) inside the waveform-8 window: LOS margin psi_h(h_G) - psi/k_e
rmin, rmax = g.range_window(93.6e-6, 1e-3)
worst = (1e9, 0.0, 0.0)
for idn in range(-150, 101):
    dndh = idn * 1e-9
    ke = g.k_eff(RG, dndh)
    for i in range(0, 2001):
        r = rmin + (rmax - rmin) * i / 2000.0
        hG, psi = g.sphere_coords_enu((0.0, r * math.cos(0.5 * g.D2R), r * math.sin(0.5 * g.D2R)), 0.0, RG)
        m = (g.horizon_angle(0.0, ke * RG) + g.horizon_angle(hG, ke * RG)) - psi / ke
        if m < worst[0]:
            worst = (m, dndh, r)
print(f'E = 0.5 deg, R_min..R_max, dn/dh in [-1.5e-7, 1.0e-7]: minimum LOS margin {worst[0] * 1e3:.2f} mrad '
      f'(dn/dh = {worst[1]:.2e}, r = {worst[2]:.1f} m)')
# BE of the Blair mapping example
XB, YB, ZB = 70000.0, 20000.0, 1260.0
for af in [0.0, 30.0]:
    a = af * g.D2R
    xE = XB * math.sin(a) - YB * math.cos(a); yN = XB * math.cos(a) + YB * math.sin(a)
    r, B, E = g.enu2be((xE, yN, ZB), a)
    print(f'af={af}: Blair ({XB},{YB},{ZB}) -> ENU ({xE:.6f},{yN:.6f},{ZB}) ; B={math.degrees(B):.9f} deg E={math.degrees(E):.9f} deg ; atan2(Y,X)={math.degrees(math.atan2(YB,XB)):.9f}')
# off-boresight 3D angle example
import itertools
def unit(B, E, af=0.0):
    p = g.be2enu(1.0, B, E, af); return p
dt = unit(1.0 * g.D2R, 3.5 * g.D2R); db = unit(0.2 * g.D2R, 3.0 * g.D2R)
diff = math.sqrt(sum((dt[i] - db[i]) ** 2 for i in range(3)))
gam = 2 * math.asin(diff / 2)
print('gamma example (Bt=1,Et=3.5 vs b=0.2,e=3.0):', math.degrees(gam), 'deg; axis db=0.8, de=0.5')
