# SPDX-License-Identifier: MIT
"""tv_emit.py -- CH04 test vectors TV-GEO-001 .. TV-GEO-015, 017, 018, 020 .. 023 as tests/vectors/<TV ID>.toml
(CH14 14.1.6).

The CH04 generators (tv_geo_frames.py, tv_geo_earth.py, tv_geo_extra.py, tv_geo_checks.py, tv_geo_fovcheck.py)
print their tables with a fixed number of digits only. To get the full binary64 value this emitter imports them
(their output is discarded) and evaluates, for the inputs they use, the same functions and expressions their print
statements evaluate: the binary64 reference module geo_lib.py, the mpmath oracles of tv_geo_frames.py, the own
binary64 code of tv_geo_checks.py and tv_geo_fovcheck.py. Each mirrored expression names its generator line.
Every printed number of the CH04 4.7.2 tables (docs/04_coordinates_earth.md) is spot-checked against the
emitted value. Table rows paired with generator cases, and printed rows or cells compared field by field, must have
exactly the number of items they are compared with (tools/vv/tvlib.py paired).
SPEC-GAP: TV-GEO-012 d_h columns and the TV-GEO-014 boundary decisions are not printed by any generator.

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
import re
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "vv"))
import tvlib  # noqa: E402
from tvlib import exact, tol  # noqa: E402

CH = "04_coordinates_earth.md"
GEN = "tools/python/ch04/"
FRAMES, EARTH, EXTRA, CHECKS, FOVCHECK = (GEN + n for n in ("tv_geo_frames.py", "tv_geo_earth.py", "tv_geo_extra.py",
                                                             "tv_geo_checks.py", "tv_geo_fovcheck.py"))
FN = "APPROX-FN"


def load(em, rel):
    with contextlib.redirect_stdout(io.StringIO()):
        return tvlib.import_script(em.root, rel)


def head(n):
    return r"^\*\*TV-GEO-%03d\*\*" % n


def nums(cell):
    return tvlib.numbers(cell)


def spot_all(em, cell, values, where):
    printed = nums(cell)
    if len(printed) != len(values):
        raise tvlib.TvError("%s: %d printed numbers in %r, %d values" % (where, len(printed), cell, len(values)))
    for p, v in zip(printed, values):
        em.spot(p, v, where)


def error_case(tv, name, inp, token):
    # Expected rule token of the CH04 4.4.5 domain table, printed in the TV text (hand-derived, CH14 14.1.6).
    tv.case(name, inp, {"error": token}, exact())


def em_frames(em, doc, g, tvf, tvc, tvfc):
    import mpmath as mp
    t = em.tv("TV-GEO-001", "LLA to ECEF", ["MDL-GEO-FRAMES-v1"], "ORACLE", "D", FRAMES)
    for row, (la, lo, h) in tvlib.paired(doc.table(head(1)), tvf.pts, "TV-GEO-001 rows"):
        p = [float(v) for v in tvf.lla2ecef_mp(mp.radians(la), mp.radians(lo), h)]  # tv_geo_frames.py line 55
        t.case("(%g, %g, %g)" % (la, lo, h), {"lat_deg": la, "lon_deg": lo, "h_m": h}, {"p_ecef_m": p},
               tol(abs=1e-6, basis=FN))
        spot_all(em, ", ".join(row[:3]), [la, lo, h], "TV-GEO-001 input")
        spot_all(em, ", ".join(row[3:]), p, "TV-GEO-001 ECEF")
    em.emit(t)

    t = em.tv("TV-GEO-002", "ECEF to LLA (Vermeille)", ["MDL-GEO-FRAMES-v1"], "ORACLE", "D", FRAMES)
    for row, (x, y, z) in tvlib.paired(doc.table(head(2)), tvf.ecef_cases, "TV-GEO-002 rows"):
        pm = tvf.ecef2lla_mp(x, y, z)  # tv_geo_frames.py line 83
        exp = {"lat_deg": float(mp.degrees(pm[0])), "lon_deg": float(mp.degrees(pm[1])), "h_m": float(pm[2])}
        t.case("(%r, %r, %r)" % (x, y, z), {"p_ecef_m": [x, y, z]}, exp,
               {"lat_deg": tol(abs=1e-9, basis=FN), "lon_deg": tol(abs=1e-9, basis=FN), "h_m": tol(abs=1e-6, basis=FN)})
        spot_all(em, ", ".join(row[:3]), [x, y, z], "TV-GEO-002 input")
        spot_all(em, ", ".join(row[3:]), list(exp.values()), "TV-GEO-002 LLA")
    error_case(t, "(1000, 0, 0) inside the core", {"p_ecef_m": [1000.0, 0.0, 0.0]}, "GEO_ECEF_CORE")
    em.emit(t)

    t = em.tv("TV-GEO-003", "ECEF and ENU", ["MDL-GEO-FRAMES-v1"], "ORACLE", "D", FRAMES)
    rows = doc.table(head(3))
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
    for row, (name, inp, exp) in tvlib.paired(rows, cases, "TV-GEO-003 rows"):
        t.case(name, inp, exp, tol(abs=1e-6, basis=FN))
        spot_all(em, row[0], [inp["site_lat_deg"], inp["site_lon_deg"], inp["site_h_m"]], "TV-GEO-003 site")
        if inp["op"] == "enu" and "itself" not in row[1]:
            spot_all(em, row[1], [inp["lat_deg"], inp["lon_deg"], inp["h_m"]], "TV-GEO-003 target")
        spot_all(em, row[2], list(exp.values())[0], "TV-GEO-003 output")
    em.emit(t)

    t = em.tv("TV-GEO-004", "ENU and range, bearing, elevation", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    rows = doc.table(head(4))
    for row, (p, af) in tvlib.paired(rows, tvf.cases, "TV-GEO-004 rows"):
        af_deg = float(nums(row[1])[0])
        if af_deg * g.D2R != af:
            raise tvlib.TvError("TV-GEO-004: alpha_f %r deg is not the generator's %r rad" % (af_deg, af))
        r, b, e = g.enu2be(p, af)  # tv_geo_frames.py line 129
        t.case("%r alpha_f %g" % (p, af_deg), {"op": "RBE", "p_enu_m": list(p), "face_az_deg": af_deg},
               {"range_m": r, "b_rad": b, "e_rad": e, "p_back_m": list(p)},
               {"range_m": tol(abs=1e-6, basis=FN), "b_rad": tol(abs=1e-12, basis=FN),
                "e_rad": tol(abs=1e-12, basis=FN), "p_back_m": tol(abs=1e-6, basis=FN)})
        spot_all(em, row[0], list(p), "TV-GEO-004 ENU")
        for cell, v in tvlib.paired(row[2:5], [r, b, e], "TV-GEO-004 rbe"):
            em.spot(cell, v, "TV-GEO-004 rbe")
        spot_all(em, row[5], [math.degrees(b), math.degrees(e)], "TV-GEO-004 deg")
    for p in [(0.0, 0.0, 5000.0), (-0.0, -0.0, 5000.0), (0.0, -0.0, 5000.0), (-0.0, 0.0, 5000.0)]:
        r, b, e = tvc.enu2rbe(tvc.s0, p)  # tv_geo_checks.py line 239
        t.case("zenith %s" % repr(p), {"op": "RBE_ONLY", "p_enu_m": list(p), "face_az_deg": 0.0},
               {"range_m": r, "b_rad": b, "e_rad": e}, exact())
    note = next(ln for ln in doc.section(head(4)) if ln.startswith("- Additional check on the zenith axis"))
    spot_all(em, note.split(" m give ")[1].split(", bit for bit")[0], [5000.0, 0.0, math.pi / 2], "TV-GEO-004 zenith")
    error_case(t, "(0.3, 0.4, 0) below r_min", {"op": "RBE_ONLY", "p_enu_m": [0.3, 0.4, 0.0], "face_az_deg": 0.0},
               "GEO_R_MIN")
    em.emit(t)

    t = em.tv("TV-GEO-005", "Bearing and elevation to UV", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    eb = 15.0 * g.D2R
    for row in doc.table(head(5)):
        bd, ed = float(nums(row[0])[0]), float(nums(row[1])[0])
        u, v, w = g.be2uvw(bd * g.D2R, ed * g.D2R, eb)  # tv_geo_frames.py lines 136-138
        t.case("B %g E %g" % (bd, ed), {"b_deg": bd, "e_deg": ed, "tilt_deg": 15.0},
               {"u": u, "v": v, "w": w, "b_back_rad": bd * g.D2R, "e_back_rad": ed * g.D2R},
               {"u": tol(abs=1e-12, basis=FN), "v": tol(abs=1e-12, basis=FN), "w": tol(abs=1e-12, basis=FN),
                "b_back_rad": tol(abs=1e-12, basis=FN), "e_back_rad": tol(abs=1e-12, basis=FN)})
        spot_all(em, ", ".join(row[2:]), [u, v, w], "TV-GEO-005")
    em.emit(t)

    t = em.tv("TV-GEO-006", "Measurement Jacobian of range, bearing, elevation", ["MDL-GEO-FRAMES-v1"],
              "CLOSED-FORM", "D", FRAMES)
    for row in doc.table(head(6)):
        p = tuple(float(x) for x in nums(row[0]))
        j = [list(r) for r in g.jac_be_wrt_enu(p)]  # tv_geo_frames.py line 186
        t.case("ENU %r" % (p,), {"p_enu_m": list(p)}, {"jac": j, "central_diff_ok": True},
               {"jac": tol(rel=1e-10, basis=FN), "central_diff_ok": exact()})
        for cell, r in tvlib.paired(row[1:], j, "TV-GEO-006 rows of the Jacobian"):
            spot_all(em, cell, r, "TV-GEO-006")
    error_case(t, "zenith", {"p_enu_m": [0.0, 0.0, 5000.0]}, "GEO_ZENITH")
    em.emit(t)

    t = em.tv("TV-GEO-007", "Inverse Jacobian of ENU in range, bearing, elevation", ["MDL-GEO-FRAMES-v1"],
              "CLOSED-FORM", "D", FRAMES)
    for row in doc.table(head(7)):
        r, bd, ed, ad = (float(x) for x in nums(row[0]))
        j = [list(x) for x in g.jac_enu_wrt_be(r, bd * g.D2R, ed * g.D2R, ad * g.D2R)]  # line 190
        t.case("(%g, %g, %g, %g)" % (r, bd, ed, ad), {"range_m": r, "b_deg": bd, "e_deg": ed, "face_az_deg": ad},
               {"jac": j}, tol(rel=1e-10, basis=FN))
        for cell, rr in tvlib.paired(row[1:], j, "TV-GEO-007 rows of the Jacobian"):
            spot_all(em, cell, rr, "TV-GEO-007")
    em.emit(t)

    t = em.tv("TV-GEO-008", "Range rate", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    p, v = (30000.0, 80000.0, 5000.0), (-200.0, -250.0, 10.0)
    rdot = g.rates(p, v)[0]  # tv_geo_frames.py line 196, first component
    t.case("range rate", {"op": "RATE", "p_enu_m": list(p), "v_enu_mps": list(v)},
           {"range_rate": rdot, "central_diff_ok": True},
           {"range_rate": tol(rel=1e-12, basis=FN), "central_diff_ok": exact()})
    line = doc.section(head(8))[0]
    spot_all(em, line.split("Expected:")[1].split("Tolerance")[0], [rdot], "TV-GEO-008 range rate")
    pz, vz = (0.0, 0.0, 5000.0), (10.0, 0.0, -100.0)  # tv_geo_fovcheck.py line 154
    rz = tvfc.range_rate(pz, vz)
    t.case("zenith", {"op": "ZENITH", "p_enu_m": list(pz), "v_enu_mps": list(vz)}, {"range_rate": rz}, exact())
    note = next(ln for ln in doc.section(head(8)) if ln.startswith("- Additional check"))
    spot_all(em, note.split("`range_rate` =")[1].split("m/s")[0], [rz], "TV-GEO-008 zenith")
    em.emit(t)

    t = em.tv("TV-GEO-009", "Jacobian of bearing, elevation in UV", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    for row in doc.table(head(9)):
        u, v, ad = (float(x) for x in nums(row[0]))
        j = [list(x) for x in g.jac_be_wrt_uv(u, v, ad * g.D2R, eb)]  # tv_geo_frames.py line 204
        t.case("(%g, %g, %g)" % (u, v, ad), {"u": u, "v": v, "face_az_deg": ad, "tilt_deg": 15.0},
               {"jac": j, "central_diff_ok": True}, {"jac": tol(rel=1e-10, basis=FN), "central_diff_ok": exact()})
        spot_all(em, ", ".join(row[1:]), [j[0][0], j[0][1], j[1][0], j[1][1]], "TV-GEO-009")
    em.emit(t)

    t = em.tv("TV-GEO-017", "Azimuth folding wrap_pi", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", FRAMES)
    xs = [math.pi, -math.pi, 3 * math.pi, -190 * g.D2R]  # tv_geo_frames.py line 212
    for row, x in tvlib.paired(doc.table(head(17)), xs, "TV-GEO-017 rows"):
        y = g.wrap_pi(x)
        t.case("wrap(%s)" % row[0].strip("$"), {"x_rad": x}, {"wrapped_rad": y}, exact())
        em.spot(row[1], y, "TV-GEO-017")
    em.emit(t)


def em_earth(em, doc, g, tge):
    t = em.tv("TV-GEO-010", "Radii of curvature and the Gauss sphere centre in ENU", ["MDL-GEO-EARTH-v1"],
              "CLOSED-FORM", "D", EARTH)
    for row in doc.table(head(10)):
        lat, lon, hs = (float(x) for x in nums(row[0]))
        m, n, rg = g.radii(lat * g.D2R)  # tv_geo_earth.py line 12
        p0 = g.lla2ecef(lat * g.D2R, lon * g.D2R, 0.0)  # tv_geo_earth.py lines 74-78
        nup = g.R_EN(lat * g.D2R, lon * g.D2R)[2]
        cg = [p0[i] - rg * nup[i] for i in range(3)]
        cg_enu = list(g.ecef2enu(cg, (lat * g.D2R, lon * g.D2R, hs)))
        t.case("site (%g, %g, %g)" % (lat, lon, hs), {"lat_deg": lat, "lon_deg": lon, "h_m": hs},
               {"m_m": m, "n_m": n, "rg_m": rg, "c_enu_m": cg_enu}, tol(abs=1e-6, basis=FN))
        spot_all(em, ", ".join(row[1:]), [m, n, rg] + cg_enu, "TV-GEO-010")
    em.emit(t)

    _, _, rg0 = g.radii(0.0)
    k = g.k_eff(rg0, -39e-9)  # tv_geo_earth.py lines 74-75
    em_011(em, doc)

    t = em.tv("TV-GEO-012", "Horizon arc distance", ["MDL-GEO-LOS-v1"], "CLOSED-FORM", "D", EARTH)
    for row in doc.table(head(12)):
        hs, ht = float(nums(row[0])[0]), float(nums(row[1])[0])
        sg = rg0 * (g.horizon_angle(hs, rg0) + g.horizon_angle(ht, rg0))  # tv_geo_earth.py lines 80-81
        se = k * rg0 * (g.horizon_angle(hs, k * rg0) + g.horizon_angle(ht, k * rg0))
        t.case("h_s %g h_t %g" % (hs, ht), {"site_h_m": hs, "h_t_m": ht, "dndh_perm": -39e-9},
               {"s_h_spherical_m": sg, "s_h_effective_m": se}, tol(abs=1e-3, basis=FN))
        em.spot(row[2], sg, "TV-GEO-012 SPHERICAL")
        em.spot(row[3], se, "TV-GEO-012 EFFECTIVE-EARTH")
    em.emit(t)

    t = em.tv("TV-GEO-013", "Angular field of view at its limits", ["MDL-GEO-FOV-v1"], "CLOSED-FORM", "D", EARTH)
    eb, bm = 15 * g.D2R, 60 * g.D2R
    points = [(bd, ed, dl) for bd, ed in [(60.0, 15.0), (-60.0, 15.0), (0.0, 75.0), (0.0, -45.0)]
              for dl in [-1e-6, 0.0, 1e-6]]  # tv_geo_earth.py lines 143-147
    for row, (bd, ed, dl) in tvlib.paired(doc.table(head(13)), points, "TV-GEO-013 rows"):
        b = bd * g.D2R + (dl if bd != 0 else 0.0) * (1 if bd > 0 else -1)
        e = ed * g.D2R + (dl if bd == 0 else 0.0) * (1 if ed > 15 else -1)
        inside = g.fov_angles(b, e, eb, bm, bm)
        t.case("B %s E %s" % (row[0], row[1]), {"b_rad": b, "e_rad": e, "tilt_deg": 15.0}, {"inside": inside},
               exact())
        if {"Inside": True, "Outside": False}[row[2]] != inside:
            raise tvlib.TvError("TV-GEO-013: spec %s, generator %s" % (row, inside))
        em.spot_count += 1
    em.emit(t)

    t = em.tv("TV-GEO-014", "Receive range window per waveform", ["MDL-GEO-FOV-v1"], "CLOSED-FORM", "D", EARTH)
    taus_us = [1.35, 2.25, 4.05, 5.85, 11.70, 23.40, 46.8, 93.6]  # tv_geo_earth.py lines 153-158
    td = 1000 / 1e6
    wf_rows = doc.tables(doc.section(r"^### 4\.5\.2 "))[0][1:]
    for i, (row, tu) in enumerate(tvlib.paired(wf_rows, taus_us, "TV-GEO-014 waveform rows"), 1):
        rmin, rmax = g.range_window(tu / 1e6, td)
        t.case("waveform %d" % i, {"tau_e_s": tu / 1e6, "t_d_s": td}, {"r_min_m": rmin, "r_max_m": rmax},
               tol(abs=1e-4, basis="EXACT"))
        em.spot(row[1], tu, "TV-GEO-014 tau")
        em.spot(row[2], rmin, "TV-GEO-014 R_min")
        em.spot(row[3], rmax, "TV-GEO-014 R_max")
    em.emit(t)

    em_015(em, doc, g, tge)

    t = em.tv("TV-GEO-021", "Geometry of the source target 1 (information)", ["MDL-GEO-EARTH-v1"], "CLOSED-FORM", "D",
              EARTH)
    flat = math.degrees(math.atan2(1260.0, 80000.0))  # tv_geo_earth.py lines 123-133 (bisection result: mid)
    p = g.point_on_sphere_enu(tge.mid, 1260.0, 0.0, 0.0, rg0)
    curved = math.degrees(g.enu2be(p, 0.0)[2])
    t.case("h 1260 m, slant 80 km", {"h_t_m": 1260.0, "slant_m": 80000.0},
           {"flat_e_deg": flat, "arc_m": tge.mid, "curved_e_deg": curved},
           {"flat_e_deg": tol(abs=1e-6, basis=FN), "arc_m": tol(abs=1e-3, basis="NUMERICAL"),
            "curved_e_deg": tol(abs=1e-6, basis=FN)})
    line = doc.section(head(21))[0]
    em.spot(nums(line.split("Flat-Earth elevation")[1].split("=")[1])[0], flat, "TV-GEO-021 flat")
    em.spot(nums(line.split("arc distance")[1])[0], tge.mid, "TV-GEO-021 arc")
    em.spot(nums(line.split("gives elevation")[1])[0], curved, "TV-GEO-021 curved")
    em.emit(t)


def em_015(em, doc, g, tge):
    """TV-GEO-015: the 4.2.5 table from tv_geo_earth.py lines 46-68 (ell_drop is the generator's bisection)."""
    t = em.tv("TV-GEO-015", "Curvature drop and the Gauss-sphere approximation bound", ["MDL-GEO-EARTH-v1"],
              "CLOSED-FORM", "D", EARTH)
    sec = doc.section(r"^### 4\.2\.5 ")
    rows = doc.tables(sec)[0][1:]
    north_south = re.search(r"At latitude 37°, the northward and southward values are ([0-9.]+) m and ([0-9.]+) m",
                            "\n".join(sec))
    d, heights = 135e3, [0.0, 10000.0, 30000.0, 100000.0]
    for row, lat in tvlib.paired(rows, [0.0, 37.0, 60.0], "TV-GEO-015 rows"):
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
            em.spot(north_south.group(1), drops[0], "TV-GEO-015 north")
            em.spot(north_south.group(2), drops[36], "TV-GEO-015 south")
        t.case("site latitude %g deg" % lat,
               {"lat_deg": lat, "d_m": d, "az_step_deg": 5, "h_az_step_deg": 15, "heights_m": heights,
                "north_south": lat == 37.0}, exp, tol(abs=1e-2, basis="NUMERICAL"))
        em.spot(nums(row[0])[0], lat, "TV-GEO-015 latitude")
        spot_all(em, ", ".join(row[1:]), [dsph, min(drops), max(drops), exp["max_dev_m"], exp["spread_m"], worst],
                 "TV-GEO-015 lat %g" % lat)
    em.emit(t)


def em_011(em, doc):
    # SPEC-GAP: CH04 names tv_geo_earth.py, but the printed ENU column is the recompute of tv_geo_checks.py section
    # C (arc distances rounded to mm as printed, row 10 x = 23515.74439 m); tv_geo_earth.py's unrounded arcs give
    # points up to 0.6 mm away. The TV follows the printed table, so its generator is tv_geo_checks.py.
    tvc = sys.modules["tv_geo_checks"]
    t = em.tv("TV-GEO-011", "Line of sight over the Gauss sphere", ["MDL-GEO-LOS-v1"], "CLOSED-FORM", "D", CHECKS)
    for row in doc.table(head(11)):
        hs, hg, sarc = (float(x) for x in tvlib.numbers(row[0] + ", " + row[1] + ", " + row[2]))
        st = tvc.s0 if hs == 0.0 else tvc.s10  # tv_geo_checks.py lines 155-162
        p = tvc.sphere2enu(st, sarc, 30 * tvc.K, hg)
        vs, ve = tvc.los(st, p), tvc.los(st, p, "EFFECTIVE-EARTH")
        t.case("h_s %g h_G %g s %.3f" % (hs, hg, sarc), {"site_h_m": hs, "p_enu_m": p, "dndh_perm": -3.9e-8},
               {"visible_spherical": vs, "visible_effective": ve}, exact())
        spot_all(em, row[3], p, "TV-GEO-011 ENU")
        if [row[4] == "T", row[5] == "T"] != [vs, ve]:
            raise tvlib.TvError("TV-GEO-011: spec %s %s, generator %s %s" % (row[4], row[5], vs, ve))
        em.spot_count += 5
    em.emit(t)


def em_extra(em, doc, g, tve):
    t = em.tv("TV-GEO-018", "Degree to radian conversion", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D", EXTRA)
    for row in doc.table(head(18)):
        d = float(nums(row[0])[0])
        rad = d * (math.pi / 180.0)  # tv_geo_extra.py line 23
        t.case("%g deg" % d, {"x_deg": d}, {"x_rad": rad}, exact())
        em.spot(row[1], rad, "TV-GEO-018")
    em.emit(t)

    t = em.tv("TV-GEO-020", "Off-axis angles of a target from the beam", ["MDL-GEO-FRAMES-v1"], "CLOSED-FORM", "D",
              EXTRA)
    # tv_geo_extra.py lines 72-77: gamma from the unit vectors; the axis offsets 0.8 and 0.5 deg are printed there.
    gam = math.degrees(tve.gam)
    t.case("(1.0, 3.5) vs (0.2, 3.0)", {"bt_deg": 1.0, "et_deg": 3.5, "bh_deg": 0.2, "eh_deg": 3.0},
           {"d_b_deg": 0.8, "d_e_deg": 0.5, "gamma_deg": gam}, tol(abs=1e-9, basis=FN))
    line = doc.section(head(20))[0]
    spot_all(em, line.split("Inputs:")[1].split("Expected:")[0], [1.0, 3.5, 0.2, 3.0], "TV-GEO-020 input")
    spot_all(em, line.split("Expected:")[1].split("Tolerance")[0], [0.8, 0.5, gam], "TV-GEO-020")
    em.emit(t)


def em_checks(em, doc, tvc):
    t = em.tv("TV-GEO-022", "Gauss sphere coordinates and the local basis", ["MDL-GEO-EARTH-v1"], "CLOSED-FORM", "D",
              CHECKS)
    for row in doc.table(head(22)):
        args = tuple(float(x) for x in nums(row[0]))
        p = tuple(float(x) for x in nums(row[1]))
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
        spot_all(em, ", ".join(row[2:]), [h_g, psi] + e + n, "TV-GEO-022")
    em.emit(t)

    t = em.tv("TV-GEO-023", "Coverage result and reason order", ["MDL-GEO-FOV-v1"], "CLOSED-FORM", "D", CHECKS)
    tau8 = 93.6 / 1e6
    sec = doc.section(head(23))
    rows = doc.tables(sec)[0][1:]
    k = tvc.K
    # Rows (r, B, E) of the CH04 4.7.2 table in its order, then the ENU row; the function and site are those of
    # tv_geo_checks.py lines 189-192 (coverage of s0, waveform 8, margin 0).
    rbe = [(100000.0, 70.0, 5.0), (140000.0, 70.0, 5.0), (100000.0, 70.0, -1.0), (140000.0, 0.0, -1.0),
           (100000.0, 0.0, -1.0), (100000.0, 0.0, 1.0), (10000.0, 0.0, 5.0)]
    if len(rows) != len(rbe) + 1:
        raise tvlib.TvError("TV-GEO-023: the table has %d rows, the emitter writes %d" % (len(rows), len(rbe) + 1))
    for row, (r, bd, ed) in tvlib.paired(rows[:len(rbe)], rbe, "TV-GEO-023 rows"):
        p = tvc.rbe2enu(tvc.s0, r, bd * k, ed * k)
        inside, reason = tvc.coverage(tvc.s0, p, tau8, 0.0)
        t.case("(%g, %g, %g)" % (r, bd, ed), {"p_enu_m": p, "tau_e_s": tau8, "margin_m": 0.0},
               {"inside": inside, "reason": reason}, exact())
        spot_all(em, row[0], [r / 1000.0, bd, ed], "TV-GEO-023 input")
        _check_cov(row[1], inside, reason)
    inside, reason = tvc.coverage(tvc.s0, [0.3, 0.4, 0.0], tau8, 0.0)  # tv_geo_checks.py line 193
    t.case("ENU (0.3, 0.4, 0)", {"p_enu_m": [0.3, 0.4, 0.0], "tau_e_s": tau8, "margin_m": 0.0},
           {"inside": inside, "reason": reason}, exact())
    spot_all(em, rows[len(rbe)][0], [0.3, 0.4, 0.0], "TV-GEO-023 ENU input")
    _check_cov(rows[len(rbe)][1], inside, reason)
    em.spot_count += 8
    # Margin checks of the bullet below the table: inputs m_r, B, E and the ranges from the text, decisions by the
    # same coverage function.
    note = next(ln for ln in sec if ln.startswith("- Margin checks"))
    m = re.search(r"\$m_r\$ = (\d+) m, \$B\$ = (\d+), \$E\$ = (\d+)°", note)
    margin, bd, ed = float(m.group(1)), float(m.group(2)), float(m.group(3))
    for part in note.split(":", 1)[1].split(" The bounds")[0].split(";"):
        ranges, verdict = part.split(" give", 1)
        v = re.search(r"\((true|false), `([A-Z_]+)`\)", verdict)
        for r in (float(x.replace(" ", "")) for x in nums(ranges.replace("$r$ =", ""))):
            p = tvc.rbe2enu(tvc.s0, r, bd * k, ed * k)
            inside, reason = tvc.coverage(tvc.s0, p, tau8, margin)
            t.case("margin %g, r %g" % (margin, r), {"p_enu_m": p, "tau_e_s": tau8, "margin_m": margin},
                   {"inside": inside, "reason": reason}, exact())
            if (v.group(1) == "true", v.group(2)) != (inside, reason):
                raise tvlib.TvError("TV-GEO-023 margin r %g: spec %s, generator %s %s" % (r, verdict, inside, reason))
            em.spot_count += 1
    em.emit(t)


def _check_cov(cell, inside, reason):
    want_inside = cell.startswith("true")
    want_reason = re.search(r"`([A-Z_]+)`", cell).group(1)
    if (want_inside, want_reason) != (inside, reason):
        raise tvlib.TvError("TV-GEO-023: spec %s, generator %s %s" % (cell, inside, reason))


def main():
    em = tvlib.Emitter("ch04")
    doc = em.doc(CH)
    g = load(em, GEN + "geo_lib.py")
    tvc = load(em, CHECKS)
    tvfc = load(em, FOVCHECK)
    if any(em.wants("TV-GEO-%03d" % i) for i in (1, 2, 3, 4, 5, 6, 7, 8, 9, 17)):
        em_frames(em, doc, g, load(em, FRAMES), tvc, tvfc)
    if any(em.wants("TV-GEO-%03d" % i) for i in (10, 11, 12, 13, 14, 15, 21)):
        em_earth(em, doc, g, load(em, EARTH))
    if any(em.wants("TV-GEO-%03d" % i) for i in (18, 20)):
        em_extra(em, doc, g, load(em, EXTRA))
    if any(em.wants("TV-GEO-%03d" % i) for i in (22, 23)):
        em_checks(em, doc, tvc)
    em.finish()


if __name__ == "__main__":
    main()
