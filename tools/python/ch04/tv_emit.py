# SPDX-License-Identifier: MIT
"""tv_emit.py -- CH04 test vectors TV-GEO-001 .. TV-GEO-015, 017, 018, 020 .. 023 as tests/vectors/<TV ID>.toml
(CH14 14.1.6).

The CH04 generators (tv_geo_frames.py, tv_geo_earth.py, tv_geo_extra.py, tv_geo_checks.py, tv_geo_fovcheck.py)
print their tables with a fixed number of digits only. To get the full binary64 value this emitter imports them
(their output is discarded) and evaluates, for the inputs they use, the same functions and expressions their print
statements evaluate: the binary64 reference module geo_lib.py, the mpmath oracles of tv_geo_frames.py, the own
binary64 code of tv_geo_checks.py and tv_geo_fovcheck.py. Each mirrored expression names its generator line.

Run from the tree root:  python -I tools/python/ch04/tv_emit.py [--only TV-GEO-001,...]

Key names (input -> expected), per TV (angles in deg where the chapter tables give deg):
  001  lat_deg, lon_deg, h_m -> p_ecef_m
  002  p_ecef_m -> lat_deg, lon_deg, h_m | error
  003  op="site_ecef": site_lat_deg, site_lon_deg, site_h_m -> p_ecef_m
       op="enu": site_*, lat_deg, lon_deg, h_m -> p_enu_m
  004  op="RBE" | "RBE_ONLY": p_enu_m, face_az_deg -> range_m, b_rad, e_rad [, p_back_m] | error
  005  b_deg, e_deg, tilt_deg -> u, v, w, b_back_rad, e_back_rad
  006  p_enu_m -> jac, central_diff_ok | error
  007  range_m, b_deg, e_deg, face_az_deg -> jac
  008  op="RATE": p_enu_m, v_enu_mps -> range_rate, central_diff_ok
       op="ZENITH": p_enu_m, v_enu_mps -> range_rate
  009  u, v, face_az_deg, tilt_deg -> jac, central_diff_ok
  010  lat_deg, lon_deg, h_m -> m_m, n_m, rg_m, c_enu_m
  011  site_h_m, p_enu_m, dndh_perm -> visible_spherical, visible_effective
  012  site_h_m, h_t_m, dndh_perm -> s_h_spherical_m, s_h_effective_m
  013  b_rad, e_rad, tilt_deg -> inside
  014  tau_e_s, t_d_s -> r_min_m, r_max_m
  015  lat_deg, d_m, az_step_deg, h_az_step_deg, heights_m, north_south -> sphere_drop_m, ell_drop_min_m,
       ell_drop_max_m, max_dev_m, spread_m, max_h_err_m [, drop_north_m, drop_south_m when north_south]
  017  x_rad -> wrapped_rad
  018  x_deg -> x_rad
  020  bt_deg, et_deg, bh_deg, eh_deg -> d_b_deg, d_e_deg, gamma_deg
  021  h_t_m, slant_m -> flat_e_deg, arc_m, curved_e_deg
  022  lat_deg, lon_deg, h_m, p_enu_m -> h_g_m, psi_rad, e_hat, n_hat
  023  p_enu_m, tau_e_s, margin_m -> inside, reason
"""
import contextlib
import io
import math
import os
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "vv"))
import tvlib  # noqa: E402
from tvlib import exact, tol  # noqa: E402

GEN = "tools/python/ch04/"
FRAMES, EARTH, EXTRA, CHECKS, FOVCHECK = (GEN + n for n in ("tv_geo_frames.py", "tv_geo_earth.py", "tv_geo_extra.py",
                                                             "tv_geo_checks.py", "tv_geo_fovcheck.py"))
FN = "APPROX-FN"


def load(em, rel):
    with contextlib.redirect_stdout(io.StringIO()):
        return tvlib.import_script(em.root, rel)


def error_case(tv, name, inp, token):
    # Expected rule token of the CH04 4.4.5 domain table, printed in the TV text (hand-derived, CH14 14.1.6).
    tv.case(name, inp, {"error": token}, exact())


def em_frames(em, g, tvf, tvc, tvfc):
    import mpmath as mp
    t = em.tv("TV-GEO-001", "LLA to ECEF", ["MDL-GEO-FRAMES-v1"], "ORACLE", "D", FRAMES)
    for la, lo, h in tvf.pts:
        p = [float(v) for v in tvf.lla2ecef_mp(mp.radians(la), mp.radians(lo), h)]  # tv_geo_frames.py line 55
        t.case("(%g, %g, %g)" % (la, lo, h), {"lat_deg": la, "lon_deg": lo, "h_m": h}, {"p_ecef_m": p},
               tol(abs=1e-6, basis=FN))
    em.emit(t)

    t = em.tv("TV-GEO-002", "ECEF to LLA (Vermeille)", ["MDL-GEO-FRAMES-v1"], "ORACLE", "D", FRAMES)
    for x, y, z in tvf.ecef_cases:
        pm = tvf.ecef2lla_mp(x, y, z)  # tv_geo_frames.py line 83
        exp = {"lat_deg": float(mp.degrees(pm[0])), "lon_deg": float(mp.degrees(pm[1])), "h_m": float(pm[2])}
        t.case("(%r, %r, %r)" % (x, y, z), {"p_ecef_m": [x, y, z]}, exp,
               {"lat_deg": tol(abs=1e-9, basis=FN), "lon_deg": tol(abs=1e-9, basis=FN), "h_m": tol(abs=1e-6, basis=FN)})
    error_case(t, "(1000, 0, 0) inside the core", {"p_ecef_m": [1000.0, 0.0, 0.0]}, "GEO_ECEF_CORE")
    em.emit(t)

    t = em.tv("TV-GEO-003", "ECEF and ENU", ["MDL-GEO-FRAMES-v1"], "ORACLE", "D", FRAMES)
    site = {"site_lat_deg": 37.0, "site_lon_deg": 127.0, "site_h_m": 50.0}
    site0 = {"site_lat_deg": 0.0, "site_lon_deg": 0.0, "site_h_m": 0.0}
    # tv_geo_frames.py lines 96 (ps), 108 (pnm, mp oracle), 113 (foot), 118 and 120 (site 0)
    cases = [("site ECEF", dict(site, op="site_ecef"), {"p_ecef_m": list(tvf.ps)}),
             ("LLA (37.5, 127.8, 9000)", dict(site, op="enu", lat_deg=37.5, lon_deg=127.8, h_m=9000.0),
              {"p_enu_m": [float(v) for v in tvf.pnm]}),
             ("foot point", dict(site, op="enu", lat_deg=37.0, lon_deg=127.0, h_m=0.0),
              {"p_enu_m": list(g.ecef2enu(tvf.foot, tvf.site))}),
             ("site 0, LLA (0, 1, 0)", dict(site0, op="enu", lat_deg=0.0, lon_deg=1.0, h_m=0.0),
              {"p_enu_m": list(g.ecef2enu(tvf.pt0, tvf.site0))}),
             ("site 0, LLA (1, 0, 0)", dict(site0, op="enu", lat_deg=1.0, lon_deg=0.0, h_m=0.0),
              {"p_enu_m": list(g.ecef2enu(tvf.pt0b, tvf.site0))})]
    for name, inp, exp in cases:
        t.case(name, inp, exp, tol(abs=1e-6, basis=FN))
    em.emit(t)

    t = em.tv("TV-GEO-004", "ENU and range, bearing, elevation", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    for (p, af), af_deg in zip(tvf.cases, (0.0, 0.0, 30.0, 170.0, 0.0), strict=True):
        if af_deg * g.D2R != af:
            raise tvlib.TvError("TV-GEO-004: alpha_f %r deg is not the generator's %r rad" % (af_deg, af))
        r, b, e = g.enu2be(p, af)  # tv_geo_frames.py line 129
        t.case("%r alpha_f %g" % (p, af_deg), {"op": "RBE", "p_enu_m": list(p), "face_az_deg": af_deg},
               {"range_m": r, "b_rad": b, "e_rad": e, "p_back_m": list(p)},
               {"range_m": tol(abs=1e-6, basis=FN), "b_rad": tol(abs=1e-12, basis=FN),
                "e_rad": tol(abs=1e-12, basis=FN), "p_back_m": tol(abs=1e-6, basis=FN)})
    for p in [(0.0, 0.0, 5000.0), (-0.0, -0.0, 5000.0), (0.0, -0.0, 5000.0), (-0.0, 0.0, 5000.0)]:
        r, b, e = tvc.enu2rbe(tvc.s0, p)  # tv_geo_checks.py line 239
        t.case("zenith %s" % repr(p), {"op": "RBE_ONLY", "p_enu_m": list(p), "face_az_deg": 0.0},
               {"range_m": r, "b_rad": b, "e_rad": e}, exact())
    error_case(t, "(0.3, 0.4, 0) below r_min", {"op": "RBE_ONLY", "p_enu_m": [0.3, 0.4, 0.0], "face_az_deg": 0.0},
               "GEO_R_MIN")
    em.emit(t)

    t = em.tv("TV-GEO-005", "Bearing and elevation to UV", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    eb = 15.0 * g.D2R
    for bd, ed in [(60.0, 15.0), (0.0, 15.0), (0.0, 0.0), (60.0, 0.0), (-60.0, 75.0), (60.0, -45.0), (30.0, 40.0)]:
        u, v, w = g.be2uvw(bd * g.D2R, ed * g.D2R, eb)  # tv_geo_frames.py lines 136-138
        t.case("B %g E %g" % (bd, ed), {"b_deg": bd, "e_deg": ed, "tilt_deg": 15.0},
               {"u": u, "v": v, "w": w, "b_back_rad": bd * g.D2R, "e_back_rad": ed * g.D2R},
               {"u": tol(abs=1e-12, basis=FN), "v": tol(abs=1e-12, basis=FN), "w": tol(abs=1e-12, basis=FN),
                "b_back_rad": tol(abs=1e-12, basis=FN), "e_back_rad": tol(abs=1e-12, basis=FN)})
    em.emit(t)

    t = em.tv("TV-GEO-006", "Measurement Jacobian of range, bearing, elevation", ["MDL-GEO-FRAMES-v1"],
              "CLOSED-FORM", "D", FRAMES)
    for p in [(30000.0, 80000.0, 5000.0), (-60000.0, 50000.0, 12000.0), (5000.0, 20000.0, 70000.0)]:
        j = [list(r) for r in g.jac_be_wrt_enu(p)]  # tv_geo_frames.py line 186
        t.case("ENU %r" % (p,), {"p_enu_m": list(p)}, {"jac": j, "central_diff_ok": True},
               {"jac": tol(rel=1e-10, basis=FN), "central_diff_ok": exact()})
    error_case(t, "zenith", {"p_enu_m": [0.0, 0.0, 5000.0]}, "GEO_ZENITH")
    em.emit(t)

    t = em.tv("TV-GEO-007", "Inverse Jacobian of ENU in range, bearing, elevation", ["MDL-GEO-FRAMES-v1"],
              "CLOSED-FORM", "D", FRAMES)
    for r, bd, ed, ad in [(90000.0, 20.0, 3.0, 0.0), (50000.0, -55.0, 60.0, 30.0)]:
        j = [list(x) for x in g.jac_enu_wrt_be(r, bd * g.D2R, ed * g.D2R, ad * g.D2R)]  # line 190
        t.case("(%g, %g, %g, %g)" % (r, bd, ed, ad), {"range_m": r, "b_deg": bd, "e_deg": ed, "face_az_deg": ad},
               {"jac": j}, tol(rel=1e-10, basis=FN))
    em.emit(t)

    t = em.tv("TV-GEO-008", "Range rate", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    p, v = (30000.0, 80000.0, 5000.0), (-200.0, -250.0, 10.0)
    rdot = g.rates(p, v)[0]  # tv_geo_frames.py line 196, first component
    t.case("range rate", {"op": "RATE", "p_enu_m": list(p), "v_enu_mps": list(v)},
           {"range_rate": rdot, "central_diff_ok": True},
           {"range_rate": tol(rel=1e-12, basis=FN), "central_diff_ok": exact()})
    pz, vz = (0.0, 0.0, 5000.0), (10.0, 0.0, -100.0)  # tv_geo_fovcheck.py line 154
    rz = tvfc.range_rate(pz, vz)
    t.case("zenith", {"op": "ZENITH", "p_enu_m": list(pz), "v_enu_mps": list(vz)}, {"range_rate": rz}, exact())
    em.emit(t)

    t = em.tv("TV-GEO-009", "Jacobian of bearing, elevation in UV", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    for u, v, ad in [(0.3, 0.1, 0.0), (-0.6, 0.5, 25.0)]:
        j = [list(x) for x in g.jac_be_wrt_uv(u, v, ad * g.D2R, eb)]  # tv_geo_frames.py line 204
        t.case("(%g, %g, %g)" % (u, v, ad), {"u": u, "v": v, "face_az_deg": ad, "tilt_deg": 15.0},
               {"jac": j, "central_diff_ok": True}, {"jac": tol(rel=1e-10, basis=FN), "central_diff_ok": exact()})
    em.emit(t)

    t = em.tv("TV-GEO-017", "Azimuth folding wrap_pi", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    xs = [math.pi, -math.pi, 3 * math.pi, -190 * g.D2R]  # tv_geo_frames.py line 212
    labels = [r"\pi_d", r"-\pi_d", r"3\pi_d", r"-190\,K_{d2r}"]
    for label, x in zip(labels, xs, strict=True):
        y = g.wrap_pi(x)
        t.case("wrap(%s)" % label, {"x_rad": x}, {"wrapped_rad": y}, exact())
    em.emit(t)


def em_earth(em, g, tge):
    t = em.tv("TV-GEO-010", "Radii of curvature and the Gauss sphere centre in ENU", ["MDL-GEO-EARTH-v1"],
              "CLOSED-FORM", "D", EARTH)
    for lat, lon, hs in [(0.0, 0.0, 0.0), (37.0, 127.0, 50.0), (60.0, 0.0, 0.0)]:
        m, n, rg = g.radii(lat * g.D2R)  # tv_geo_earth.py line 12
        p0 = g.lla2ecef(lat * g.D2R, lon * g.D2R, 0.0)  # tv_geo_earth.py lines 74-78
        nup = g.R_EN(lat * g.D2R, lon * g.D2R)[2]
        cg = [p0[i] - rg * nup[i] for i in range(3)]
        cg_enu = list(g.ecef2enu(cg, (lat * g.D2R, lon * g.D2R, hs)))
        t.case("site (%g, %g, %g)" % (lat, lon, hs), {"lat_deg": lat, "lon_deg": lon, "h_m": hs},
               {"m_m": m, "n_m": n, "rg_m": rg, "c_enu_m": cg_enu}, tol(abs=1e-6, basis=FN))
    em.emit(t)

    _, _, rg0 = g.radii(0.0)
    k = g.k_eff(rg0, -39e-9)  # tv_geo_earth.py lines 74-75
    em_011(em)

    t = em.tv("TV-GEO-012", "Horizon arc distance", ["MDL-GEO-LOS-v1"], "CLOSED-FORM", "D", EARTH)
    for hs in (0.0, 10.0):
        for ht in (100.0, 1000.0, 3000.0, 10000.0):
            sg = rg0 * (g.horizon_angle(hs, rg0) + g.horizon_angle(ht, rg0))  # tv_geo_earth.py lines 80-81
            se = k * rg0 * (g.horizon_angle(hs, k * rg0) + g.horizon_angle(ht, k * rg0))
            t.case("h_s %g h_t %g" % (hs, ht), {"site_h_m": hs, "h_t_m": ht, "dndh_perm": -39e-9},
                   {"s_h_spherical_m": sg, "s_h_effective_m": se}, tol(abs=1e-3, basis=FN))
    em.emit(t)

    t = em.tv("TV-GEO-013", "Angular field of view at its limits", ["MDL-GEO-FOV-v1"], "CLOSED-FORM", "D", EARTH)
    eb, bm = 15 * g.D2R, 60 * g.D2R
    points = [(bd, ed, dl) for bd, ed in [(60.0, 15.0), (-60.0, 15.0), (0.0, 75.0), (0.0, -45.0)]
              for dl in [-1e-6, 0.0, 1e-6]]  # tv_geo_earth.py lines 143-147
    labels = [
        "B 60° − Δ E 15°",
        "B 60° E 15°",
        "B 60° + Δ E 15°",
        "B −60° + Δ E 15°",
        "B −60° E 15°",
        "B −60° − Δ E 15°",
        "B 0° E 75° − Δ",
        "B 0° E 75°",
        "B 0° E 75° + Δ",
        "B 0° E −45° + Δ",
        "B 0° E −45°",
        "B 0° E −45° − Δ",
    ]
    for label, (bd, ed, dl) in zip(labels, points, strict=True):
        b = bd * g.D2R + (dl if bd != 0 else 0.0) * (1 if bd > 0 else -1)
        e = ed * g.D2R + (dl if bd == 0 else 0.0) * (1 if ed > 15 else -1)
        inside = g.fov_angles(b, e, eb, bm, bm)
        t.case(label, {"b_rad": b, "e_rad": e, "tilt_deg": 15.0}, {"inside": inside},
               exact())
    em.emit(t)

    t = em.tv("TV-GEO-014", "Receive range window per waveform", ["MDL-GEO-FOV-v1"], "CLOSED-FORM", "D", EARTH)
    taus_us = [1.35, 2.25, 4.05, 5.85, 11.70, 23.40, 46.8, 93.6]  # tv_geo_earth.py lines 153-158
    td = 1000 / 1e6
    for i, tu in enumerate(taus_us, 1):
        rmin, rmax = g.range_window(tu / 1e6, td)
        t.case("waveform %d" % i, {"tau_e_s": tu / 1e6, "t_d_s": td}, {"r_min_m": rmin, "r_max_m": rmax},
               tol(abs=1e-4, basis="EXACT"))
    em.emit(t)

    em_015(em, g, tge)

    t = em.tv("TV-GEO-021", "Geometry of the source target 1 (information)", ["MDL-GEO-EARTH-v1"], "CLOSED-FORM", "D",
              EARTH)
    # The flat value uses the 80 km slant range as the horizontal distance.
    flat = math.degrees(math.atan2(1260.0, 80000.0))
    # tv_geo_earth.py lines 115-123 (bisection result: mid)
    p = g.point_on_sphere_enu(tge.mid, 1260.0, 0.0, 0.0, rg0)
    curved = math.degrees(g.enu2be(p, 0.0)[2])
    t.case("h 1260 m, slant 80 km", {"h_t_m": 1260.0, "slant_m": 80000.0},
           {"flat_e_deg": flat, "arc_m": tge.mid, "curved_e_deg": curved},
           {"flat_e_deg": tol(abs=1e-6, basis=FN), "arc_m": tol(abs=1e-3, basis="NUMERICAL"),
            "curved_e_deg": tol(abs=1e-6, basis=FN)})
    em.emit(t)


def em_015(em, g, tge):
    """TV-GEO-015: the 4.2.5 table from tv_geo_earth.py lines 46-68 (ell_drop is the generator's bisection)."""
    t = em.tv("TV-GEO-015", "Curvature drop and the Gauss-sphere approximation bound", ["MDL-GEO-EARTH-v1"],
              "CLOSED-FORM", "D", EARTH)
    d, heights = 135e3, [0.0, 10000.0, 30000.0, 100000.0]
    for lat in (0.0, 37.0, 60.0):
        _, _, rg = g.radii(lat * g.D2R)
        dsph = rg - math.sqrt(rg * rg - d * d)
        drops = [tge.ell_drop(lat, az, d) for az in range(0, 360, 5)]
        site = (lat * g.D2R, 0.0, 0.0)
        worst = 0.0
        for az in range(0, 360, 15):
            for hgt in heights:
                pe = g.enu2ecef(g.point_on_sphere_enu(d, hgt, az * g.D2R, 0.0, rg), site)
                worst = max(worst, abs(g.ecef2lla_vermeille(*pe)[2] - hgt))
        exp = {"sphere_drop_m": dsph, "ell_drop_min_m": min(drops), "ell_drop_max_m": max(drops),
               "max_dev_m": max(abs(x - dsph) for x in drops), "spread_m": max(drops) - min(drops),
               "max_h_err_m": worst}
        if lat == 37.0:
            exp["drop_north_m"], exp["drop_south_m"] = drops[0], drops[36]
        t.case("site latitude %g deg" % lat,
               {"lat_deg": lat, "d_m": d, "az_step_deg": 5, "h_az_step_deg": 15, "heights_m": heights,
                "north_south": lat == 37.0}, exp, tol(abs=1e-2, basis="NUMERICAL"))
    em.emit(t)


def em_011(em):
    # tv_geo_checks.py section C uses arc distances rounded to millimeters. The unrounded distances
    # in tv_geo_earth.py give ENU points up to 0.6 mm away.
    tvc = sys.modules["tv_geo_checks"]
    t = em.tv("TV-GEO-011", "Line of sight over the Gauss sphere", ["MDL-GEO-LOS-v1"], "CLOSED-FORM", "D", CHECKS)
    for hs, hg, sarc in [
        (0.0, 100.0, 35555.768),
        (0.0, 100.0, 35755.768),
        (0.0, 100.0, 41014.646),
        (0.0, 100.0, 41214.646),
        (0.0, 1000.0, 112646.788),
        (0.0, 1000.0, 112846.788),
        (0.0, 1000.0, 129910.160),
        (0.0, 1000.0, 130110.160),
        (10.0, 100.0, 46831.178),
        (10.0, 100.0, 47031.178),
        (10.0, 100.0, 54016.297),
        (10.0, 100.0, 54216.297),
        (10.0, 1000.0, 123922.198),
        (10.0, 1000.0, 124122.198),
        (10.0, 1000.0, 142911.810),
        (10.0, 1000.0, 143111.810),
    ]:
        st = tvc.s0 if hs == 0.0 else tvc.s10  # tv_geo_checks.py lines 155-162
        p = tvc.sphere2enu(st, sarc, 30 * tvc.K, hg)
        vs, ve = tvc.los(st, p), tvc.los(st, p, "EFFECTIVE-EARTH")
        t.case("h_s %g h_G %g s %.3f" % (hs, hg, sarc), {"site_h_m": hs, "p_enu_m": p, "dndh_perm": -3.9e-8},
               {"visible_spherical": vs, "visible_effective": ve}, exact())
    em.emit(t)


def em_extra(em, g, tve):
    t = em.tv("TV-GEO-018", "Degree to radian conversion", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", EXTRA)
    for d in (60.0, 75.0, 15.0, -45.0, 0.9):
        rad = d * (math.pi / 180.0)  # tv_geo_extra.py line 23
        t.case("%g deg" % d, {"x_deg": d}, {"x_rad": rad}, exact())
    em.emit(t)

    t = em.tv("TV-GEO-020", "Off-axis angles of a target from the beam", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D",
              EXTRA)
    # tv_geo_extra.py lines 72-77: gamma from the unit vectors; the axis offsets 0.8 and 0.5 deg are printed there.
    gam = math.degrees(tve.gam)
    t.case("(1.0, 3.5) vs (0.2, 3.0)", {"bt_deg": 1.0, "et_deg": 3.5, "bh_deg": 0.2, "eh_deg": 3.0},
           {"d_b_deg": 0.8, "d_e_deg": 0.5, "gamma_deg": gam}, tol(abs=1e-9, basis=FN))
    em.emit(t)


def em_checks(em, tvc):
    t = em.tv("TV-GEO-022", "Gauss sphere coordinates and the local basis", ["MDL-GEO-EARTH-v1"], "CLOSED-FORM", "D",
              CHECKS)
    for args, p in [
        ((37.0, 127.0, 50.0), (80000.0, 60000.0, 3000.0)),
        ((60.0, 0.0, 0.0), (0.0, 135000.0, 0.0)),
        ((60.0, 0.0, 0.0), (-100000.0, -50000.0, 10000.0)),
    ]:
        s = tvc.Site(*args)  # tv_geo_checks.py lines 169-173
        h_g, psi, u = tvc.sphere(s, p)
        kh = [0.0, math.cos(s.phi), math.sin(s.phi)]
        c = tvc.cross(kh, u)
        cn = math.sqrt((c[0] * c[0] + c[1] * c[1]) + c[2] * c[2])
        e = [ci / cn for ci in c]
        n = tvc.cross(u, e)
        t.case("site %r ENU %r" % (args, p), {"lat_deg": args[0], "lon_deg": args[1], "h_m": args[2],
                                             "p_enu_m": list(p)},
               {"h_g_m": h_g, "psi_rad": psi, "e_hat": e, "n_hat": n},
               {"h_g_m": tol(abs=1e-6, basis=FN), "psi_rad": tol(abs=1e-12, basis=FN), "e_hat": tol(abs=1e-12, basis=FN),
                "n_hat": tol(abs=1e-12, basis=FN)})
    em.emit(t)

    t = em.tv("TV-GEO-023", "Coverage result and reason order", ["MDL-GEO-FOV-v1"], "CLOSED-FORM", "D", CHECKS)
    tau8 = 93.6 / 1e6
    k = tvc.K
    # Rows (r, B, E) of the CH04 4.7.2 table in its order, then the ENU row; the function and site are those of
    # tv_geo_checks.py lines 189-192 (coverage of s0, waveform 8, margin 0).
    rbe = [(100000.0, 70.0, 5.0), (140000.0, 70.0, 5.0), (100000.0, 70.0, -1.0), (140000.0, 0.0, -1.0),
           (100000.0, 0.0, -1.0), (100000.0, 0.0, 1.0), (10000.0, 0.0, 5.0)]
    for r, bd, ed in rbe:
        p = tvc.rbe2enu(tvc.s0, r, bd * k, ed * k)
        inside, reason = tvc.coverage(tvc.s0, p, tau8, 0.0)
        t.case("(%g, %g, %g)" % (r, bd, ed), {"p_enu_m": p, "tau_e_s": tau8, "margin_m": 0.0},
               {"inside": inside, "reason": reason}, exact())
    inside, reason = tvc.coverage(tvc.s0, [0.3, 0.4, 0.0], tau8, 0.0)  # tv_geo_checks.py line 193
    t.case("ENU (0.3, 0.4, 0)", {"p_enu_m": [0.3, 0.4, 0.0], "tau_e_s": tau8, "margin_m": 0.0},
           {"inside": inside, "reason": reason}, exact())
    margin, bd, ed = 775.0, 0.0, 5.0
    for r in (14800.0, 14810.0, 135090.0, 135095.0):
        p = tvc.rbe2enu(tvc.s0, r, bd * k, ed * k)
        inside, reason = tvc.coverage(tvc.s0, p, tau8, margin)
        t.case("margin %g, r %g" % (margin, r), {"p_enu_m": p, "tau_e_s": tau8, "margin_m": margin},
               {"inside": inside, "reason": reason}, exact())
    em.emit(t)


def main():
    em = tvlib.Emitter("ch04")
    g = load(em, GEN + "geo_lib.py")
    tvc = load(em, CHECKS)
    tvfc = load(em, FOVCHECK)
    if any(em.wants("TV-GEO-%03d" % i) for i in (1, 2, 3, 4, 5, 6, 7, 8, 9, 17)):
        em_frames(em, g, load(em, FRAMES), tvc, tvfc)
    if any(em.wants("TV-GEO-%03d" % i) for i in (10, 11, 12, 13, 14, 15, 21)):
        em_earth(em, g, load(em, EARTH))
    if any(em.wants("TV-GEO-%03d" % i) for i in (18, 20)):
        em_extra(em, g, load(em, EXTRA))
    if any(em.wants("TV-GEO-%03d" % i) for i in (22, 23)):
        em_checks(em, tvc)
    em.finish()


if __name__ == "__main__":
    main()
