# SPDX-License-Identifier: MIT
"""tv_emit.py -- CH10 test vectors as tests/vectors/<TV ID>.toml (CH14 14.1.6).
The generators supply reference values for the numerical and scenario cases.
TV-SCN-016, 017 and 018 use the validation rules and the shipped scenario and campaign inputs.

Run from the tree root:  python -I tools/python/ch10/tv_emit.py [--only TV-SCN-001,...]

Key names (input -> expected):
  TV-SCN-001  toml -> jcs, h_cfg   (H_cfg of EQ-10-003 with the exclusion set X of the configuration schema)
  TV-SCN-002  op="real": x -> jcs, to_chars, toml, toml_roundtrip;  op="int": n -> jcs
  TV-SCN-003  scenario, presets (preset name -> text of presets/<name>.toml), cell (campaign cell values as
              path=value), set -> pfa_lin, weight, dwells, band_edges_m, period_us, k (resolved values)
  TV-SCN-004  op="ids": scenario -> ids;  op="shared": scenario, scenario_other -> ids
              (TargetIds of EQ-10-006 of the run's targets after stage S3 in ascending order; for "shared" the
              TargetIds both scenarios have)
  TV-SCN-005  op="cells": campaign_file (name under campaigns/), campaign (its text), cells, run_cell, run ->
              n_cells, arms (arm of each cell), axis_values (per cell one value per axis, a grouped axis as the array
              of its values), run_id (of run_cell and run);  op="run_id": campaign_id, cell, run -> run_id
  TV-SCN-006  preset, variant, rise_us, overshoot_us, fall_us -> a_h_t_us, a_h_mps2 (the expanded a_h channel)
  TV-SCN-008  op="s_req": p_star, pfa_lin, fluct -> eta_lin, hi_db, halvings, s_req, pd (P_d at s_req)
              op="r_cue": p_star, pfa_lin, fluct, link, waveform, rcs_mean_m2, stc_range_m, stc_exponent -> r_cue_m
  TV-SCN-009  op="members": scenario -> target_id, spawn_us, r0_m, b0_deg, alt_m, speed_mps, course_deg,
              rcs_mean_m2, attempts, x0_m, y0_m, spawn_elev_deg (one element per member in TargetId order; r0_m
              and b0_deg are the draws of the accepted attempt, EQ-10-014)
              op="attempts": scenario, member -> target_id, outcomes, r0_m, b0_deg, alt_m (one element per attempt),
              course_deg, spawn_elev_deg
              op="nesting": scenario, scenario_larger -> attempts, attempts_larger, same_members (the members of
              scenario are those of scenario_larger, every field)
              op="limit": scenario -> error (the S3 E-CFG rule), target_id, attempts
  TV-SCN-010  scenario -> first_violation_us, last_violation_us (EQ-10-017 for the targets a and b)
  TV-SCN-011  op="expand": slant_range_m, alt_m, speed_mps, center_bearing_deg, direction, turns, earth,
              site_lat_deg, site_height_m, face_azimuth_deg, airseg, life_us -> psi_rad, s_a_m, a_arc_mps2,
              t_off_us, lambda_rad, a0_deg, x0_m, y0_m, course_deg, a_h_t_us, a_h_mps2
              op="trajectory": scenario, set, arc_range_m, windows_us (three half-open [lo, hi) windows: before
              the first turn, after the first, after the second), range_window_us (the half-open window of the full
              duration), range_limit_m -> maxdev_before_m, dev_after1_m, dev_after2_m (max |R - R_a| in the first
              window, [min, max] of R - R_a in the others, truth on the 50 ms grid), range_max_below_limit (the
              maximum R in range_window_us is strictly below range_limit_m)
  TV-SCN-012  scenario, presets_append (preset name -> text appended to presets/<name>.toml), set, probe, stages,
              classes -> rules (rule tokens of all messages of stages S0 - S3, byte order), [stages (stage of each
              message, same order as rules) when stages], [classes (class of each message) when classes],
              [probe_value when probe is not empty]
  TV-SCN-015  scenario, members -> track_class, attempts, first_outcome (one element per member), minsep_conflicts
              ([member, TargetId, t_us] of each failed minimum-separation attempt), x0_m, y0_m, alt_m, course_deg,
              speed_mps, spawn_elev_deg (one element per listed member)
  TV-SCN-016  scenario, presets_append, set, probes -> rules, stages, [probe_values (one per probe, probes not empty)]
  TV-SCN-017  scenario, set (the L1-, L2- and L3-only test plug-ins are registered) -> rules, stages
  TV-SCN-018  scenario_file (scenarios/<name>.toml of the tree), cell, set -> exploratory, reasons
"""
import contextlib
import io
import os
import re
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "vv"))
import tvlib  # noqa: E402
from tvlib import exact, tol  # noqa: E402

GEN = "tools/python/ch10/"
CFG, VALIDATE, MISC, EMIT = GEN + "tv_cfg.py", GEN + "tv_validate.py", GEN + "tv_misc.py", GEN + "tv_emit.py"
CUE, MIXGEN, ARC = GEN + "tv_cue.py", GEN + "tv_mixgen.py", GEN + "tv_arc.py"
MODELS = ["INF-CONFIG-v1"]


def load(em, rel):
    sink = io.TextIOWrapper(io.BytesIO(), encoding="utf-8")   # the generators call sys.stdout.reconfigure
    with contextlib.redirect_stdout(sink):
        return tvlib.import_script(em.root, rel)


def em_scn_001(em, g):
    tv = em.tv("TV-SCN-001", "Configuration hash H_cfg (EQ-10-002, EQ-10-003)", MODELS, "CLOSED-FORM", "D", CFG)
    res = {}
    for name, text in (("TV1", g.TV1), ("TV1B", g.TV1B), ("TV1C", g.TV1C), ("TV1D", g.TV1D)):
        s, h = g.config_hash(text)   # tv_cfg.py lines 123-125
        res[name] = (s, h)
        tv.case(name, {"toml": text}, {"jcs": s, "h_cfg": h}, exact())
    if res["TV1B"][1] != res["TV1"][1]:
        raise tvlib.TvError("TV-SCN-001: TV1B does not give the hash of TV1")
    em.emit(tv)


# TV-SCN-002 row 12 (123456789012345680000): std::to_chars writes the exact integer, so column 3 is
# 123456789012345683968 and column 4 is 123456789012345683968.0, in decimal; the JCS column keeps the
# shortest digits. tv_cfg.py (cpp_to_chars, line 224) pads the shortest digits with zeros instead, so the emitter
# replaces exactly those two cells for this input.
F_CH10A_02 = {123456789012345680000.0: ("123456789012345683968", "123456789012345683968.0")}


def em_scn_002(em, g):
    vals = [0.1, 1e-7, 1e-6, 1e-4, 2.5e-6, 4.0, 100.0, -0.0, 1e16, 1e20, 1e21, 123456789012345680000.0,
            7 * 9.80665, 68.64655, 5e-324, 1.7976931348623157e308]   # tv_cfg.py lines 251-252
    tv = em.tv("TV-SCN-002", "Real number text: JCS, shortest to_chars, resolved TOML (CH10 10.1.8, 10.1.9)", MODELS,
               "CLOSED-FORM", "D", CFG)
    for i, x in enumerate(vals, 1):
        jcs, chars, toml = g.es_number(x), g.cpp_to_chars(x), g.toml_float(x)
        if x in F_CH10A_02:
            chars, toml = F_CH10A_02[x]
        roundtrip = g.tomllib.loads("x = " + toml)["x"] == (0.0 if x == 0.0 else x)   # tv_cfg.py line 254
        tv.case("row %02d %r" % (i, x), {"op": "real", "x": x},
                {"jcs": jcs, "to_chars": chars, "toml": toml, "toml_roundtrip": roundtrip}, exact())
    for n in (0, -3, 2 ** 63 - 1):   # tv_cfg.py line 255
        j = g.jcs(g.J(n))
        tv.case("integer %d" % n, {"op": "int", "n": n}, {"jcs": j}, exact())
    em.emit(tv)


def em_scn_012(em, v):
    base = v.BASE
    s0 = dict(v.S0)
    tv = em.tv("TV-SCN-012", "Validation verdicts of stages S0 - S3 on edits of SCN-ARC-SINGLE", MODELS, "CLOSED-FORM",
               "D", VALIDATE)

    def rep(old, new, text=base):
        if old not in text:
            raise tvlib.TvError("TV-SCN-012: %r not in the base file" % old)
        return text.replace(old, new, 1)

    def case(n, name, text, rules, stages=None, presets_append=None, set_list=(), probe="", value=None, classes=None):
        inp = {"scenario": text, "presets_append": dict(presets_append or {}), "set": list(set_list), "probe": probe,
               "stages": stages is not None, "classes": classes is not None}
        order = sorted(range(len(rules)), key=lambda i: (rules[i], (stages or [""] * len(rules))[i],
                                                         (classes or [""] * len(rules))[i]))
        exp = {"rules": [rules[i] for i in order]}
        if stages is not None:
            exp["stages"] = [stages[i] for i in order]
        if classes is not None:
            exp["classes"] = [classes[i] for i in order]
        if probe:
            exp["probe_value"] = value
        tv.case("#%02d %s" % (n, name), inp, exp, exact())

    # S0 rows 1 - 6: the inputs of tv_validate.py (S0 list) and its TOML-level classification (classify()).
    for n, key, rule in ((1, "1 bom", "CFG_BOM"), (2, "2 date", "CFG_FORBIDDEN_TYPE"),
                         (3, "3 inf", "CFG_FORBIDDEN_TYPE"),
                         (3, "3 nan", "CFG_FORBIDDEN_TYPE"), (3, "3 1e400", "CFG_FORBIDDEN_TYPE"),
                         (4, "4 dup end_us", "CFG_TOML_SYNTAX"), (5, "5 table then array", "CFG_TOML_SYNTAX"),
                         (6, "6 big seed", "CFG_TOML_SYNTAX")):
        raw = s0[key]
        got = v.classify(raw)
        if n <= 5 and not (got.startswith(rule) or got.startswith("S0 check")):
            raise tvlib.TvError("TV-SCN-012 %s: tv_validate.py classifies %r" % (key, got))
        case(n, key.split(" ", 1)[1], raw.decode("utf-8"), [rule])
    # S1 and S2 rows 7 - 18: edits of the base file as the row describes them; rule tokens of the row.
    case(7, "dwells = 3.0", rep("dwells = 2 ", "dwells = 3.0 "), ["CFG_TYPE"])
    case(8, "pfa_lin = 1 (integer)", base + "\n[radar_control]\npfa_lin = 1\n", ["CFG_RANGE"])
    case(9, "end_us = 0xABA9500", s0["9 hex end"].decode("utf-8"), [], probe="run.end_us", value=180000000)
    case(10, "quoted model key",
         rep('MDL-RRM-SEARCH-v1 = "NONE"', 'MDL-RRM-SEARCH-v1 = "NONE"\n"MDL-RAD-LOOKCOMB-v1" = "NCI"'),
         [], probe="models.MDL-RAD-LOOKCOMB-v1", value="NCI")
    case(11, "[radar] pfa_lin", base + "\n[radar]\npfa_lin = 1e-6\n", ["CFG_UNKNOWN_KEY"])
    case(12, "format_version 2.0", rep('format_version = "1.0"', 'format_version = "2.0"'), ["CFG_FORMAT_VERSION"])
    case(13, "period_us = [50_000]", rep("period_us = [1_000_000]", "period_us = [50_000]"), ["CFG_REVISIT_MIN"],
         stages=["S1"])
    case(14, "dwells and k outside their range", rep("k = [2]", "k = [6]", rep("dwells = 2 ", "dwells = 6 ")),
         ["CFG_RANGE", "CFG_RANGE"], stages=["S1", "S1"])
    meta_presets = 'presets = [%s]\npurpose = "EXPERIMENT"'
    case(16, "preset with [[target]]", rep('purpose = "EXPERIMENT"', meta_presets % '"blair96_radar"'),
         ["CFG_SECTION_NOT_ALLOWED"],
         presets_append={"blair96_radar": '\n[[target]]\nname = "x"\nkind = "AIRCRAFT-ARC"\n'})
    case(17, "missing preset", rep('purpose = "EXPERIMENT"', meta_presets % '"no_such_preset"'),
         ["CFG_PRESET_NOT_FOUND"])
    case(18, "--set with an unknown selector", base, ["CFG_PATH"], set_list=["target[foo].rcs_mean_m2=2.0"])
    # S3 rows 20 - 24: rule tokens and classes of the 10.5.2 table (a W-* class names its rule there). Rows 20 and 21
    # select one dwell of 1 ms, whose receive window ends before 150 km. The default rule has dwells up to 2 ms.
    turns_at = base.index("arc.turns = [")
    if not re.fullmatch(r"arc\.turns = \[\n(  \{[^\n]*\},\n){2}\]\n", base[turns_at:]):
        raise tvlib.TvError("TV-SCN-012 #20: the base file no longer ends with its two arc turns")
    far = rep("arc.alt_m = 5000.0", "arc.alt_m = 3000.0",
              rep("arc.slant_range_m = 90_000.0", "arc.slant_range_m = 150_000.0"))
    far = far[:far.index("arc.turns = [")] + "arc.turns = []\n"
    far_1ms = rep('MDL-RRM-SEARCH-v1 = "NONE"', 'MDL-RRM-SEARCH-v1 = "NONE"\nMDL-RAD-DWELL-v1 = "BLAIR"', far)
    s3 = ["S3"] * 3
    outside = ["SCN_SPAWN_COVERAGE", "SCN_NEVER_COVERED", "SCN_NOCUE"]
    case(20, "slant range 150 km, no turns, one dwell length", far_1ms, outside, stages=s3,
         classes=["E-CFG", "E-CFG", "W-NOCUE"])
    case(21, "row 20 with spawn_outside_ok = true",
         rep('name = "t1"', 'name = "t1"\nspawn_outside_ok = true', far_1ms), outside, stages=s3,
         classes=["W-SPAWNOUT", "E-CFG", "W-NOCUE"])
    case(22, "second turn at 90 s", rep("t_on_us = 110_000_000", "t_on_us = 90_000_000"), ["SCN_TEMPLATE"],
         stages=["S3"], classes=["E-CFG"])
    case(23, "row 20 with the default dwell rule", far, [], stages=[], classes=[])
    case(24, "slant range 290 km with the default dwell rule",
         rep("arc.alt_m = 3000.0", "arc.alt_m = 10_000.0",
             rep("arc.slant_range_m = 150_000.0", "arc.slant_range_m = 290_000.0", far)), outside, stages=s3,
         classes=["E-CFG", "E-CFG", "W-NOCUE"])
    em.emit(tv)


def base_file(em):
    return load(em, VALIDATE).BASE


def ladder_file(em):
    with open(os.path.join(em.root, "campaigns", "exp_load_ladder.toml"), encoding="utf-8") as f:
        return f.read()


def edited(text, old, new, where):
    if text.count(old) != 1:
        raise tvlib.TvError("%s: %r is not once in the base file" % (where, old))
    return text.replace(old, new)


def em_scn_003(em, g):
    table2 = {"band_edges_m": [0.0, 80000.0], "period_us": [1000000, 2000000], "k": [1, 1]}
    table1 = {"band_edges_m": [0.0], "period_us": [1000000], "k": [2]}
    layers = [{"radar_control": {"pfa_lin": 1e-6}},
              {"radar_control": {"pfa_lin": 1e-5}, "track_class": {"aircraft": {"weight": 2.0}},
               "alg": {"edf": {"aircraft": dict(table2)}}},
              {"radar_control": {"pfa_lin": 1e-4}, "track_class": {"aircraft": {"dwells": 2}},
               "alg": {"edf": {"aircraft": dict(table1)}}},
              {"radar_control": {"pfa_lin": 1e-8}},
              {"radar_control": {"pfa_lin": 1e-12}},
              {"track_class": {"aircraft": {"weight": 5.0}}}]
    res = {}
    for layer in layers:
        g.deep_merge(res, layer)   # tv_cfg.py deep_merge: tables merge, arrays are replaced
    final = {"pfa_lin": res["radar_control"]["pfa_lin"], "weight": res["track_class"]["aircraft"]["weight"],
             "dwells": res["track_class"]["aircraft"]["dwells"]}
    final.update(res["alg"]["edf"]["aircraft"])
    if final != {"pfa_lin": 1e-12, "weight": 5.0, "dwells": 2, **table1}:
        raise tvlib.TvError("TV-SCN-003: deep_merge gives %r" % final)
    base = base_file(em)
    for key in ("dwells = 2 ", "band_edges_m = [0.0]\n", "period_us = [1_000_000]\n", "k = [2]\n"):
        if base.count(key) != 1:
            raise tvlib.TvError("TV-SCN-003: the base file no longer declares %r once" % key)
    scenario = edited(base, 'purpose = "EXPERIMENT"', 'presets = ["tv003"]\npurpose = "EXPERIMENT"', "TV-SCN-003")
    scenario += "\n[radar_control]\npfa_lin = 1e-4\n"
    preset = ('[meta]\nkind = "PRESET"\nformat_version = "1.0"\ntitle = "TV-SCN-003 preset layer"\n\n'
              "[radar_control]\npfa_lin = 1e-5\n\n[track_class.aircraft]\nweight = 2.0\n\n[alg.edf.aircraft]\n"
              "band_edges_m = [0.0, 80000.0]\nperiod_us = [1000000, 2000000]\nk = [1, 1]\n")
    tv = em.tv("TV-SCN-003", "Five-layer resolution order (EQ-10-001)", MODELS, "CLOSED-FORM", "D", CFG)
    tv.case("registry < preset < scenario < campaign cell < --set",
            {"scenario": scenario, "presets": {"tv003": preset}, "cell": ["radar_control.pfa_lin=1e-8"],
             "set": ["radar_control.pfa_lin=1e-12", "track_class.aircraft.weight=5.0"]}, final, exact())
    em.emit(tv)


ID_BEARINGS_DEG = (-30.0, 0.0, 30.0)   # arc centers of the explicit targets of a TV-SCN-004 scenario


def ids_scenario(base, group, explicit, counts):
    """A TV-SCN-004 scenario: the 10.7.6 base file with `explicit` copies of its arc target (names t1, t2, ..., arc
    centers ID_BEARINGS_DEG, no declared id, so S2 gives them their file index) and one aircraft group with the
    fields `group` per count (group_scenario). CH10 10.3.6 gives only the counts."""
    target = base[base.index("[[target]]"):]
    s = group_scenario(base, 1101, [("g%d" % g, n, group) for g, n in enumerate(counts)])
    for i in range(explicit):
        t = edited(target, 'name = "t1"', 'name = "t%d"' % (i + 1), "TV-SCN-004 target")
        s += "\n" + edited(t, "arc.center_bearing_deg = 0.0", "arc.center_bearing_deg = %r" % ID_BEARINGS_DEG[i],
                           "TV-SCN-004 target")
    return s


def em_scn_004(em, misc, mg, base):
    ids = misc.assign_ids(3, [50, 10])   # tv_misc.py assign_ids (EQ-10-006)
    shared = sorted(set(misc.assign_ids(0, [50])) & set(misc.assign_ids(0, [100])))
    tv = em.tv("TV-SCN-004", "TargetId blocks (EQ-10-006)", MODELS, "CLOSED-FORM", "D", MISC)
    tv.case("3 explicit targets, groups of 50 and 10",
            {"op": "ids", "scenario": ids_scenario(base, mg.GROUP, 3, [50, 10])}, {"ids": ids}, exact())
    tv.case("one group, count 50 versus 100",
            {"op": "shared", "scenario": ids_scenario(base, mg.GROUP, 0, [50]),
             "scenario_other": ids_scenario(base, mg.GROUP, 0, [100])}, {"ids": shared}, exact())
    em.emit(tv)


def em_scn_005(em, misc):
    name = "exp_load_ladder"
    text = ladder_file(em)
    camp = tvlib.tomllib.loads(text)
    dims = [[a["name"] for a in camp["arm"]]] + [ax["values"] for ax in camp["axis"]]
    if [d[1] for d in misc.dims] != dims:
        raise tvlib.TvError("TV-SCN-005: the dimensions of tv_misc.py differ from the 10.7.12 campaign file")
    o = misc.out["TV-SCN-005"]   # tv_misc.py TV-SCN-005 lines
    cells = {0: o["cell0"], 1: o["cell1"], o["cell"]: o["example_values"], 89: o["cell89"]}
    run = 7
    if o["run_id"] != "%s/c%05d/r%05d" % (camp["campaign"]["id"], o["cell"], run):
        raise tvlib.TvError("TV-SCN-005: the run ID of tv_misc.py is not that of cell %d, run %d" % (o["cell"], run))
    tv = em.tv("TV-SCN-005", "Campaign cell indices and run IDs (EQ-10-020, EQ-10-021)", ["INF-CAMPAIGN-v1:STANDARD"],
               "CLOSED-FORM", "D", MISC)
    order = sorted(cells)
    tv.case("%s.toml cells and run ID" % name,
            {"op": "cells", "campaign_file": name, "campaign": text, "cells": order, "run_cell": o["cell"], "run": run},
            {"n_cells": o["n_cells"], "arms": [cells[c][0] for c in order],
             "axis_values": [cells[c][1:] for c in order],
             "run_id": o["run_id"]}, exact())
    tv.case("cell 123456, run 4294967295",
            {"op": "run_id", "campaign_id": "EXP-X", "cell": 123456, "run": 4294967295},
            {"run_id": o["run_id_large"]}, exact())
    em.emit(tv)


def em_scn_006(em, misc):
    if (misc.tau_r, misc.tau_o, misc.tau_f, misc.g0) != (1900000, 1500000, 3500000, 9.80665):
        raise tvlib.TvError("TV-SCN-006: tv_misc.py uses other transition times or g0")
    bp = misc.out["TV-SCN-006"]["a_h_breakpoints"]   # tv_misc.py TV-SCN-006 line
    tv = em.tv("TV-SCN-006", "Blair T1 lateral-acceleration channel (CH10 10.3.2, EQ-10-007)",
               ["MDL-TGT-BLAIR6-v1:RECON-FIG"], "CLOSED-FORM", "D", MISC)
    tv.case("T1, RECON-FIG", {"preset": "T1", "variant": "RECON-FIG", "rise_us": misc.tau_r,
                              "overshoot_us": misc.tau_o, "fall_us": misc.tau_f},
            {"a_h_t_us": [t for t, _ in bp], "a_h_mps2": [float(v) for _, v in bp]}, exact())
    em.emit(tv)


TOL_RCUE = tol(rel=1e-9)   # CH10 10.3.8 TV-SCN-008: relative 1e-9 (std::pow, std::exp are approximate functions)


def em_scn_008(em, cue):
    eta = cue.eta1(1e-6)
    S, _, _ = cue.sreq(0.9, 1e-6, 2.0)
    S5, _, _ = cue.sreq(0.5, 1e-6, 2.0)
    tv = em.tv("TV-SCN-008", "PD-LEVEL cue range: S_req by bisection and R_cue (EQ-10-013)", MODELS, "CLOSED-FORM",
               "D", CUE)
    s_tol = {"eta_lin": TOL_RCUE, "hi_db": TOL_RCUE, "halvings": exact(), "s_req": TOL_RCUE, "pd": TOL_RCUE}
    for p in (0.9, 0.5):
        Sp, hip, itp = cue.sreq(p, 1e-6, 2.0)
        tv.case("S_req, p* = %r" % p, {"op": "s_req", "p_star": p, "pfa_lin": 1e-6, "fluct": "SW3"},
                {"eta_lin": eta, "hi_db": hip, "halvings": itp, "s_req": Sp, "pd": cue.pd_n5(Sp, eta, 2.0)}, s_tol)

    def r_case(name, p, sp, wf, sig):
        tv.case(name, {"op": "r_cue", "p_star": p, "pfa_lin": 1e-6, "fluct": "SW3", "link": "PUBLISHED", "waveform": wf,
                       "rcs_mean_m2": sig, "stc_range_m": cue.RSTC, "stc_exponent": 3},
                {"r_cue_m": cue.rcue(sig, wf, sp)}, TOL_RCUE)

    for sig in cue.SIGMAS:
        r_case("R_cue, p* = 0.9, waveform 8, %r m2" % sig, 0.9, S, 8, sig)
    r_case("R_cue, p* = 0.5, waveform 8, 1.0 m2", 0.5, S5, 8, 1.0)
    r_case("R_cue, p* = 0.9, waveform 6 (function level), 1.0 m2", 0.9, S, 6, 1.0)
    em.emit(tv)


def group_scenario(base, seed, groups, flat=False, e_min=0.5, one_length=False):
    """The 10.7.6 base file without its target, with master seed `seed`, scenario.min_elev_deg and the groups
    (name, count, group fields of tv_mixgen.py); flat adds the preset blair96_geometry (FLAT, line of sight NONE),
    one_length the dwell rule BLAIR (coverage with the window of a 1 ms dwell instead of the longest, 2 ms)."""
    s = edited(base, "master_seed = 1101", "master_seed = %d" % seed, "group scenario")
    if one_length:
        s = edited(s, 'MDL-RRM-SEARCH-v1 = "NONE"\n', 'MDL-RRM-SEARCH-v1 = "NONE"\nMDL-RAD-DWELL-v1 = "BLAIR"\n',
                   "group scenario")
    if flat:
        s = edited(s, 'purpose = "EXPERIMENT"\n', 'purpose = "EXPERIMENT"\npresets = ["blair96_geometry"]\n',
                   "group scenario")
    s = s[:s.index("[[target]]")] + "[scenario]\nmin_elev_deg = %r\n" % e_min
    for name, count, G in groups:
        s += ('\n[[target_group]]\nname = "%s"\nkind = "AIRCRAFT"\ncount = %d\nspawn_us = [%d, %d]\n'
              "slant_range_m = [%r, %r]\nbearing_max_deg = %r\nalt_m = [%r, %r]\nspeed_mps = [%r, %r]\n"
              "course_spread_deg = %r\nrcs_set_m2 = [%s]\nmaneuver = \"NONE\"\ncue_range_rule = \"PD-LEVEL\"\n"
              "cue_pd = 0.9\n" % ((name, count) + tuple(G["spawn_us"]) + tuple(G["slant_range_m"]) +
                                  (G["bearing_max_deg"],) + tuple(G["alt_m"]) + tuple(G["speed_mps"]) +
                                  (G["course_spread_deg"], ", ".join(repr(x) for x in G["rcs_set_m2"]))))
    return s


TOL_MEMBER = tol(rel=1e-12)   # CH10 10.4.6 TV-SCN-009: exact times, floating-point relative 1e-12


def member_tolerance(keys):
    return {k: exact() if k in ("target_id", "spawn_us", "attempts", "outcomes") else TOL_MEMBER for k in keys}


def em_scn_009(em, mg, base):
    M, r = 20261023, 0
    G = mg.GROUP
    if base.count("end_us = 180_000_000\n") != 1:
        raise tvlib.TvError("TV-SCN-009: the base file no longer ends the run at 180 s")
    curved, flat = mg.Geo("CURVED-SPHERE"), mg.Geo("FLAT")
    acc = {"CURVED-SPHERE": mg.group(M, r, 0, 3, curved, G), "FLAT": mg.group(M, r, 0, 3, flat, G)}
    for a, b in zip(acc["CURVED-SPHERE"], acc["FLAT"], strict=True):
        values = [a["id"], a["spawn_us"], a["R0"], a["B0_deg"], a["h0"], a["v0"], a["course_deg"], a["rcs"],
                  a["attempts"]]
        if [b[k] for k in ("id", "spawn_us", "R0", "B0_deg", "h0", "v0", "course_deg", "rcs", "attempts")] != values:
            raise tvlib.TvError("TV-SCN-009: the sampled values of %d depend on the earth variant" % a["id"])
    tv = em.tv("TV-SCN-009", "Aircraft group sampling, redraw and nesting (EQ-10-014, EQ-10-015)",
               ["MDL-SCN-MIXGEN-v1:BLAIR-SPEC"], "CLOSED-FORM", "D", MIXGEN)
    member_keys = ("target_id", "spawn_us", "r0_m", "b0_deg", "alt_m", "speed_mps", "course_deg", "rcs_mean_m2",
                   "attempts", "x0_m", "y0_m", "spawn_elev_deg")
    for earth, geo_flat in (("CURVED-SPHERE", False), ("FLAT", True)):
        rows = acc[earth]
        exp = dict(zip(member_keys, ([x["id"] for x in rows], [x["spawn_us"] for x in rows], [x["R0"] for x in rows],
                                     [x["B0_deg"] for x in rows], [x["h0"] for x in rows], [x["v0"] for x in rows],
                                     [x["course_deg"] for x in rows], [x["rcs"] for x in rows],
                                     [x["attempts"] for x in rows], [x["x0"] for x in rows], [x["y0"] for x in rows],
                                     [x["E0_deg"] for x in rows])))
        tv.case("%s, three members" % earth,
                {"op": "members", "scenario": group_scenario(base, M, [("ac", 3, G)], flat=geo_flat)}, exp,
                member_tolerance(member_keys))
    # Redraw example: group ordinal 1 (group 0 has count 0), slant_range_m = [20 000, 150 000], CURVED-SPHERE. The
    # first draw is below the horizon.
    wide = dict(G, slant_range_m=(20000.0, 150000.0))
    red = mg.group(M, r, 1, 1, curved, wide)[0]
    first = red["log"][0]
    if red["attempts"] != 2 or first["reason"] != "SPAWN":
        raise tvlib.TvError("TV-SCN-009: expected one spawn redraw, got %r" % red["log"])
    keys = ("target_id", "outcomes", "r0_m", "b0_deg", "alt_m", "course_deg", "spawn_elev_deg")
    tv.case("redraw example, TargetId %d" % red["id"],
            {"op": "attempts", "scenario": group_scenario(base, M, [("g0", 0, G), ("ac", 1, wide)]), "member": 0},
            dict(zip(keys, (red["id"], [first["reason"], "ACCEPTED"], [first["R0"], red["R0"]],
                            [first["B0_deg"], red["B0_deg"]], [first["h0"], red["h0"]], red["course_deg"],
                            red["E0_deg"]))), member_tolerance(keys))
    # 10.4.5 nesting: the first 8 of 20 members equal the 8-member result; no member of either needs a redraw.
    n8, n20 = mg.group(M, r, 0, 8, curved, G), mg.group(M, r, 0, 20, curved, G)
    same_members = all(mg.public(a) == mg.public(b) for a, b in zip(n8, n20))
    if not same_members:
        raise tvlib.TvError("TV-SCN-009: the 8-member group is not the start of the 20-member group")
    if any(x["attempts"] != 1 for x in n8 + n20):
        raise tvlib.TvError("TV-SCN-009: the 8- and 20-member groups are not drawn without redraws")
    tv.case("count 8 and count 20, CURVED-SPHERE",
            {"op": "nesting", "scenario": group_scenario(base, M, [("ac", 8, G)]),
             "scenario_larger": group_scenario(base, M, [("ac", 20, G)])},
            {"attempts": [x["attempts"] for x in n8], "attempts_larger": [x["attempts"] for x in n20],
             "same_members": same_members}, exact())
    # REQ-SCN-014: a one-member group beyond the window never spawns inside the coverage: slant_range_m =
    # [140 000, 150 000] with one dwell length of 1 ms, [290 000, 300 000] with dwells up to 2 ms.
    for geo, lo, hi, one_length in ((mg.Geo("CURVED-SPHERE", td=mg.TD), 140000.0, 150000.0, True),
                                    (curved, 290000.0, 300000.0, False)):
        far = dict(G, slant_range_m=(lo, hi))
        try:
            mg.group(M, r, 0, 1, geo, far)
            raise tvlib.TvError("TV-SCN-009: tv_mixgen.py accepts a member of the group %r" % (far["slant_range_m"],))
        except mg.RedrawLimit as e:
            limit = {"error": "SCN_REDRAW_LIMIT", "target_id": e.tid, "attempts": len(e.log)}
        tv.case("one member, slant_range_m = [%d,%d]%s" % (lo, hi, "" if one_length else ", default dwell rule"),
                {"op": "limit", "scenario": group_scenario(base, M, [("ac", 1, far)], one_length=one_length)}, limit,
                exact())
    em.emit(tv)


def em_scn_010(em, mg, base):
    where = "TV-SCN-010"
    res = mg.tv_scn_010()
    # The scenario: the 10.7.6 base file on FLAT with the two targets, each with the RCS and cue lines of the base
    # file's target.
    tgt = base[base.index("[[target]]"):]
    keep = [ln for ln in tgt.split("\n") if ln.startswith(("rcs_mean_m2 =", "cue_range_rule =", "cue_range_m ="))]
    if len(keep) != 3:
        raise tvlib.TvError("TV-SCN-010: the base target no longer has one RCS and two cue lines")
    s = edited(base, 'purpose = "EXPERIMENT"\n', 'purpose = "EXPERIMENT"\npresets = ["blair96_geometry"]\n', where)
    s = s[:s.index("[[target]]")]
    for i, (name, p0, c0, v0) in enumerate(mg.TV010):
        s += ('%s[[target]]\nname = "%s"\nkind = "AIRCRAFT-SEGMENTS"\nspawn_us = 0\n%s\nsegments.x0_m = %r\n'
              "segments.y0_m = %r\nsegments.alt_m = %r\nsegments.speed_mps = %r\nsegments.course_deg = %r\n"
              % ("\n" if i else "", name, "\n".join(keep), p0[0], p0[1], p0[2], v0, c0))
    tv = em.tv("TV-SCN-010", "Minimum separation of two crossing straight targets (EQ-10-017)",
               ["MDL-SCN-MINSEP-v1:ONE-WAY", "MDL-SCN-MINSEP-v1:TWO-WAY"], "CLOSED-FORM", "D", MIXGEN)
    for variant in ("ONE-WAY", "TWO-WAY"):
        scenario = s if variant == "ONE-WAY" else edited(
            s, 'MDL-RRM-SEARCH-v1 = "NONE"\n', 'MDL-RRM-SEARCH-v1 = "NONE"\nMDL-SCN-MINSEP-v1 = "TWO-WAY"\n', where)
        v = res[variant]
        tv.case(variant, {"scenario": scenario}, {"first_violation_us": v["first_violation_us"],
                                                  "last_violation_us": v["last_violation_us"]}, exact())
    em.emit(tv)


TOL_ARC = tol(rel=1e-12)   # CH10 10.3.4 TV-SCN-011: exact times, floating-point relative 1e-12


def em_scn_011(em, arc, base):
    source = tvlib.tomllib.loads(base)
    L = source["run"]["end_us"]
    arc_el = source["target"][0]["arc"]
    R_a, h_a, v_a = arc_el["slant_range_m"], arc_el["alt_m"], arc_el["speed_mps"]
    turns = [(t["t_on_us"], t["n_g"], t["angle_deg"], t["side"]) for t in arc_el["turns"]]
    ex = {R: arc.expand_arc(R, h_a, v_a, 0.0, "CW", turns, L) for R in (R_a, 125000.0)}
    tv = em.tv("TV-SCN-011", "Arc template: expansion and trajectory properties (EQ-10-008 - EQ-10-012)",
               ["MDL-SCN-ARC-v1:STANDARD"], "CLOSED-FORM", "D", ARC)
    keys = ("psi_rad", "s_a_m", "a_arc_mps2", "t_off_us", "lambda_rad", "a0_deg", "x0_m", "y0_m", "course_deg",
            "a_h_t_us", "a_h_mps2")
    tolerance = {k: exact() if k in ("t_off_us", "a_h_t_us") else TOL_ARC for k in keys}
    for R, x in ex.items():
        tv.case("expansion, R_a = %d m" % R,
                {"op": "expand", "slant_range_m": R, "alt_m": h_a, "speed_mps": v_a, "center_bearing_deg": 0.0,
                 "direction": "CW",
                 "turns": [{"t_on_us": t, "n_g": n, "angle_deg": a, "side": sd} for t, n, a, sd in turns],
                 "earth": "CURVED-SPHERE", "site_lat_deg": 0.0, "site_height_m": 0.0, "face_azimuth_deg": 0.0,
                 "airseg": "LATERAL", "life_us": L},
                dict(zip(keys, (x["psi"], x["s_a"], x["a_arc"], [t["t_off"] for t in x["turns"]], x["lam"], x["A0_deg"],
                                x["x0"], x["y0"], x["course_deg"], [t for t, _ in x["a_h"]],
                                [float(v) for _, v in x["a_h"]]))), tolerance)
    # Trajectory properties of the 20 Hz truth (DOP853 of tv_arc.py) and their acceptance bounds.
    range_limit = 135865.9
    fall = arc.FALL_US
    for R, x in ex.items():
        pr = arc.properties(x, arc.simulate(x, L), R, L)
        if not pr["R_max_m"] < range_limit:
            raise tvlib.TvError("TV-SCN-011: the generator's maximum range %r m at R_a = %r m is not below %r m"
                                % (pr["R_max_m"], R, range_limit))
        t = x["turns"]
        windows = [[0, turns[0][0] + 1], [t[0]["t_off"] + fall, turns[1][0]], [t[1]["t_off"] + fall, L + 1]]
        tv.case("trajectory, R_a = %d m" % R,
                {"op": "trajectory", "scenario": base,
                 "set": [] if R == R_a else ["target[t1].arc.slant_range_m=%r" % R], "arc_range_m": R,
                 "windows_us": windows, "range_window_us": [0, L + 1], "range_limit_m": range_limit},
                {"maxdev_before_m": pr["maxdev_before_m"], "dev_after1_m": pr["dev_after1_m"],
                 "dev_after2_m": pr["dev_after2_m"], "range_max_below_limit": True},
                {"maxdev_before_m": tol(abs=1e-3, basis="NUMERICAL"), "dev_after1_m": tol(abs=1.0, basis="NUMERICAL"),
                 "dev_after2_m": tol(abs=1.0, basis="NUMERICAL"), "range_max_below_limit": exact()})
    em.emit(tv)


def em_scn_015(em, mg, base):
    count, seed, m_s, m_m = 20, 4242, 11, 17
    acc = mg.group(seed, 0, 0, count, mg.Geo("CURVED-SPHERE"), mg.GROUP)
    attempts = [x["attempts"] for x in acc]
    if attempts != [2 if i in (m_s, m_m) else 1 for i in range(count)]:
        raise tvlib.TvError("TV-SCN-015: tv_mixgen.py gives the attempts %s" % attempts)
    first = [x["log"][0]["reason"] if x["log"] else "ACCEPTED" for x in acc]
    hit = acc[m_m]["log"][0]
    if first[m_s] != "SPAWN" or first[m_m] != "MINSEP":
        raise tvlib.TvError("TV-SCN-015: expected spawn and minimum separation redraws")
    conflict, t_us = hit["with"], hit["t_us"]
    cls = "aircraft"
    tv = em.tv("TV-SCN-015", "Group-member redraws after spawn and minimum-separation failures (10.4.2)",
               ["MDL-SCN-MIXGEN-v1:BLAIR-SPEC"], "CLOSED-FORM", "D", MIXGEN)
    redrawn = [acc[m_s], acc[m_m]]
    # Every member takes the group's track_class (10.4.1); the group declares none, so it is the default aircraft.
    tv.case("group of %d, master seed %d" % (count, seed),
            {"scenario": group_scenario(base, seed, [("ac", count, mg.GROUP)]), "members": [m_s, m_m]},
            {"track_class": [cls] * count, "attempts": attempts, "first_outcome": first,
             "minsep_conflicts": [[m_m, conflict, t_us]], "x0_m": [x["x0"] for x in redrawn],
             "y0_m": [x["y0"] for x in redrawn], "alt_m": [x["h0"] for x in redrawn],
             "course_deg": [x["course_deg"] for x in redrawn], "speed_mps": [x["v0"] for x in redrawn],
             "spawn_elev_deg": [x["E0_deg"] for x in redrawn]}, exact())
    em.emit(tv)


def em_scn_016(em):
    base = base_file(em)
    tv = em.tv("TV-SCN-016", "Single-waveform rule and default look combination", MODELS, "CLOSED-FORM", "D", EMIT)

    def case(n, name, text, rules=(), stages=(), presets_append=None, probes=(), values=()):
        inp = {"scenario": text, "presets_append": dict(presets_append or {}), "set": [], "probes": list(probes)}
        exp = {"rules": sorted(rules), "stages": [st for _, st in sorted(zip(rules, stages))]}
        if probes:
            exp["probe_values"] = list(values)
        tv.case("#%d %s" % (n, name), inp, exp, exact())

    look, wf = "models.MDL-RAD-LOOKCOMB-v1", "radar.waveform.id"
    case(1, "base input", base, probes=[look, wf], values=["NCI", 8])
    case(2, "meta.presets = blair96_radar",
         edited(base, 'purpose = "EXPERIMENT"', 'presets = ["blair96_radar"]\npurpose = "EXPERIMENT"', "#2"),
         probes=[look], values=["BLAIR-OR"])
    case(3, "radar.waveform.id = 7", base + "\n[radar.waveform]\nid = 7\n", ["CFG_RANGE"], ["S1"])
    case(4, "radar.search.waveform_id", base + "\n[radar.search]\nwaveform_id = 8\n", ["CFG_UNKNOWN_KEY"], ["S1"])
    case(5, "track_mgmt.waveform_id", base + "\n[track_mgmt]\nwaveform_id = 8\n", ["CFG_UNKNOWN_KEY"], ["S1"])
    case(6, "track_class.aircraft.waveform_id",
         edited(base, "[track_class.aircraft]\n", "[track_class.aircraft]\nwaveform_id = 8\n", "#6"),
         ["CFG_UNKNOWN_KEY"], ["S1"])
    case(7, "radar_control.waveform table", base + "\n[radar_control.waveform]\nid = 8\n", ["CFG_UNKNOWN_KEY"],
         ["S1"])
    case(8, "policy_may_change = PULSE", base + '\n[radar_control]\npolicy_may_change = ["PULSE"]\n', ["CFG_ENUM"],
         ["S1"])
    case(9, "MDL-RAD-WAVEFORM-v1 = SELECT",
         edited(base, 'MDL-RRM-SEARCH-v1 = "NONE"\n', 'MDL-RRM-SEARCH-v1 = "NONE"\nMDL-RAD-WAVEFORM-v1 = "SELECT"\n',
                "#9"), ["CFG_MODEL_ID"], ["S2"])
    em.emit(tv)


# The test plug-ins of TV-SCN-017 (CH08 TV-RRM-027: one taking L1 only, one L2 only, one L3 only); ALG-EXT- IDs are
# test inputs (00 0.6.5).
TEST_PLUGINS = {"L1 test": "ALG-EXT-TL1-v1", "L2 test": "ALG-EXT-TL2-v1", "L3 test": "ALG-EXT-TL3-v1"}


def em_scn_017(em):
    base = base_file(em)
    scenario = base + '\n[radar_control]\npolicy_may_change = ["K", "SHED", "REJECT"]\n'
    edf_keys = len(re.findall(r"^(band_edges_m|period_us|k) = ", base.split("[alg.edf.aircraft]\n")[1].split("\n\n")[0],
                              re.M))
    if edf_keys != 3:
        raise tvlib.TvError("TV-SCN-017: the alg.edf.aircraft table of the base file has %d keys" % edf_keys)
    tv = em.tv("TV-SCN-017", "Layer rules of policy.plugins (CFG_PLUGIN)", MODELS, "CLOSED-FORM", "D", EMIT)
    cases = [
        (1, ["ALG-EDF-v1", "L3 test"]),
        (2, ["ALG-EDF-v1", "ALG-WMDD-v1", "L3 test"]),
        (3, ["ALG-MWMR-v1", "L3 test"]),
        (4, ["L1 test", "L2 test", "L3 test"]),
        (6, ["L3 test"]),
        (7, ["ALG-EDF-v1", "ALG-WB-v1"]),
        (8, ["ALG-EDF-v1", "ALG-WMDD-v1", "ALG-DM-v1"]),
    ]
    for n, names in cases:
        ids = [TEST_PLUGINS.get(x, x) for x in names]
        rules, stages = [], []
        if n in (6, 7, 8):
            rules, stages = ["CFG_PLUGIN"], ["S2"]
        if "ALG-EDF-v1" not in ids:
            # Cases without ALG-EDF-v1: W-CFGINACTIVE (CFG_INACTIVE_KEY, S2) for each key of the base file's
            # alg.edf.aircraft table (10.2.4, 10.1.4: one message per declared inactive key).
            rules += ["CFG_INACTIVE_KEY"] * edf_keys
            stages += ["S2"] * edf_keys
        tv.case("#%d %s" % (n, ", ".join(names)),
                {"scenario": scenario, "set": ["policy.plugins=[%s]" % ", ".join('"%s"' % x for x in ids)]},
                {"rules": sorted(rules), "stages": [st for _, st in sorted(zip(rules, stages))]}, exact())
    em.emit(tv)


def em_scn_018(em):
    camp = tvlib.tomllib.loads(ladder_file(em))
    rho_axis = next(a for a in camp["axis"] if a["name"] == "rho_s")
    n_axis = next(a for a in camp["axis"] if a["name"] == "n")
    if n_axis["values"] != list(range(50, 501, 50)) or len(rho_axis["values"]) != 3:
        raise tvlib.TvError("TV-SCN-018: the 10.7.12 axes are no longer n = 50 .. 500 and three rho_s rows")

    def value_text(v):
        if isinstance(v, str):
            return '"%s"' % v
        if isinstance(v, list):
            return "[%s]" % ", ".join(value_text(x) for x in v)
        return str(v)

    # Row 1: the values of every 10.7.12 cell that set scenario keys (campaign.set, the rho_s and n axes); the arm
    # sets only policy.plugins, and the first arm (ALG-EDF-v1, the plug-in this test program registers) is used.
    arm = camp["arm"][0]
    common = [(x["key"], x["value"]) for x in camp["campaign"]["set"]] + [(x["key"], x["value"]) for x in arm["set"]]
    tv = em.tv("TV-SCN-018", "Exploratory flags of the standard ladder files", MODELS, "CLOSED-FORM", "D", EMIT)
    for rho in rho_axis["values"]:
        rho_set = list(zip(rho_axis["keys"], rho, strict=True))
        for n in n_axis["values"]:
            values = common + rho_set + [(n_axis["key"], n)]
            tv.case("#1 SCN-LOAD-%d %s %d" % (n, rho[0], rho[1]),
                    {"scenario_file": "scn_load_base", "cell": ["%s=%s" % (k, value_text(v)) for k, v in values],
                     "set": []}, {"exploratory": False, "reasons": []}, exact())
            # Row 2: SCN-LOAD-W2-n, the same n split over its two groups and the same rho_s (10.7.9a).
            tv.case("#2 SCN-LOAD-W2-%d %s %d" % (n, rho[0], rho[1]),
                    {"scenario_file": "scn_load_w2", "cell": [],
                     "set": ["%s=%s" % (k, value_text(v)) for k, v in rho_set] +
                            ["target_group[ac1].count=%d" % (n // 2), "target_group[ac10].count=%d" % (n // 2)]},
                    {"exploratory": False, "reasons": []}, exact())
    tv.case("#3 SCN-OVERLOAD-DEMO", {"scenario_file": "scn_overload_demo", "cell": [], "set": []},
            {"exploratory": False, "reasons": []}, exact())
    em.emit(tv)


def main():
    em = tvlib.Emitter("ch10")
    if em.wants("TV-SCN-001") or em.wants("TV-SCN-002"):
        g = load(em, CFG)
        if em.wants("TV-SCN-001"):
            em_scn_001(em, g)
        if em.wants("TV-SCN-002"):
            em_scn_002(em, g)
    if em.wants("TV-SCN-003"):
        em_scn_003(em, load(em, CFG))
    base = base_file(em)
    if em.wants("TV-SCN-004"):
        em_scn_004(em, load(em, MISC), load(em, MIXGEN), base)
    if em.wants("TV-SCN-005"):
        em_scn_005(em, load(em, MISC))
    if em.wants("TV-SCN-006"):
        em_scn_006(em, load(em, MISC))
    if em.wants("TV-SCN-008"):
        em_scn_008(em, load(em, CUE))
    if em.wants("TV-SCN-009"):
        em_scn_009(em, load(em, MIXGEN), base)
    if em.wants("TV-SCN-010"):
        em_scn_010(em, load(em, MIXGEN), base)
    if em.wants("TV-SCN-011"):
        em_scn_011(em, load(em, ARC), base)
    if em.wants("TV-SCN-012"):
        em_scn_012(em, load(em, VALIDATE))
    if em.wants("TV-SCN-015"):
        em_scn_015(em, load(em, MIXGEN), base)
    if em.wants("TV-SCN-016"):
        em_scn_016(em)
    if em.wants("TV-SCN-017"):
        em_scn_017(em)
    if em.wants("TV-SCN-018"):
        em_scn_018(em)
    em.finish()


if __name__ == "__main__":
    main()
