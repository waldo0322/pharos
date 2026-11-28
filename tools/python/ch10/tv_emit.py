# SPDX-License-Identifier: MIT
"""tv_emit.py -- CH10 test vectors as tests/vectors/<TV ID>.toml (CH14 14.1.6).
Now: TV-SCN-001 .. 006, 008 .. 012, 015 .. 018. TV-SCN-007 is not written: CH10 marks its reference values as
pending (open item U-14); this emitter stops when that mark is gone, so that the vector is added then.

The generators tv_cfg.py, tv_validate.py, tv_misc.py, tv_cue.py, tv_mixgen.py and tv_arc.py are imported; a main()
that writes a file next to its script is not run. TV-SCN-001 and 002 take the generator's inputs (TV1, TV1B, TV1C,
TV1D; the TV-SCN-002 value list) and functions (config_hash, es_number, cpp_to_chars, toml_float, jcs, J). TV-SCN-012
takes the S0 inputs of tv_validate.py and its base file SCN-ARC-SINGLE, which must equal the file printed in CH10
10.7.6; the expected rule tokens of the other rows are the rules of the chapter, as the TV text says, written here
as literals and checked against the row cells (rows 20 - 22 also against the class column of the 10.5.2 table).
TV-SCN-003 takes its five layers from the CH10 10.1.4 text and merges them with deep_merge of tv_cfg.py; TV-SCN-004
takes the TargetIds from assign_ids of tv_misc.py, TV-SCN-005 the cells and run IDs of its campaign part and
TV-SCN-006 its T1 breakpoints. TV-SCN-008 takes eta1, sreq and rcue of tv_cue.py; TV-SCN-009, 010 and 015 the
members, attempts and violation times of tv_mixgen.py; TV-SCN-011 expand_arc, simulate and properties of tv_arc.py.
Their scenario inputs are the 10.7.6 base file with the edits the TV text names; those of TV-SCN-004 hold copies of
its target and groups with the TV-SCN-009 group fields, since CH10 gives only the counts. TV-SCN-015 is written from
tv_mixgen.py (CH10 10.9.1 names the unit test that checks the same group as its source). TV-SCN-016, 017 and 018 hold
expectations defined by the chapter rules (CH14 14.1.6: their generator is this emitter): the inputs are the rows
of their tables, the rule tokens and stages are literals checked against the row cells. Every printed text, hash
and rule token is compared with the emitted value, every table must have the number of rows the emitter writes, and
every printed row or list compared field by field must have the number of fields it is compared with (tools/vv/tvlib.py
paired). The chapter text read is docs/10_scenarios.md.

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

CH = "10_scenarios.md"
GEN = "tools/python/ch10/"
CFG, VALIDATE, MISC, EMIT = GEN + "tv_cfg.py", GEN + "tv_validate.py", GEN + "tv_misc.py", GEN + "tv_emit.py"
CUE, MIXGEN, ARC = GEN + "tv_cue.py", GEN + "tv_mixgen.py", GEN + "tv_arc.py"
MODELS = ["INF-CONFIG-v1"]


def load(em, rel):
    sink = io.TextIOWrapper(io.BytesIO(), encoding="utf-8")   # the generators call sys.stdout.reconfigure
    with contextlib.redirect_stdout(sink):
        return tvlib.import_script(em.root, rel)


def ticked(cell):
    s = cell.strip()
    if not (s.startswith("`") and s.endswith("`")):
        raise tvlib.TvError("cell %r is not one code span" % cell)
    return s[1:-1]


def same(em, printed, value, where):
    if printed != value:
        raise tvlib.TvError("%s: spec prints %r, generator gives %r" % (where, printed, value))
    em.spot_count += 1


def code_blocks(lines, lang):
    out, cur = [], None
    for ln in lines:
        if cur is None and ln.strip() == "```" + lang:
            cur = []
        elif cur is not None and ln.strip() == "```":
            out.append("\n".join(cur) + "\n")
            cur = None
        elif cur is not None:
            cur.append(ln)
    return out


def em_scn_001(em, doc, g):
    sec = doc.section(r"^\*\*TV-SCN-001\*\*", end=r"^\*\*TV-SCN-002\*\*")   # TV1B starts with a comment line
    blocks = code_blocks(sec, "toml")
    same(em, blocks[0], g.TV1, "TV-SCN-001 TV1 input")
    same(em, blocks[1], g.TV1B, "TV-SCN-001 TV1B input")
    tv = em.tv("TV-SCN-001", "Configuration hash H_cfg (EQ-10-002, EQ-10-003)", MODELS, "CLOSED-FORM", "D", CFG)
    res = {}
    for name, text in (("TV1", g.TV1), ("TV1B", g.TV1B), ("TV1C", g.TV1C), ("TV1D", g.TV1D)):
        s, h = g.config_hash(text)   # tv_cfg.py lines 123-125
        res[name] = (s, h)
        tv.case(name, {"toml": text}, {"jcs": s, "h_cfg": h}, exact())
    text = "\n".join(sec)
    same(em, code_blocks(sec, "text")[0].strip(), res["TV1"][0], "TV-SCN-001 JCS")
    same(em, re.search(r"Expected \$H\$: `([0-9a-f]{64})`", text).group(1), res["TV1"][1], "TV-SCN-001 H")
    if res["TV1B"][1] != res["TV1"][1]:
        raise tvlib.TvError("TV-SCN-001: TV1B does not give the hash of TV1")
    same(em, re.search(r"TV1C: .*`([0-9a-f]{64})`", text).group(1), res["TV1C"][1], "TV-SCN-001 TV1C")
    same(em, re.search(r"TV1D: .*`([0-9a-f]{64})`", text).group(1), res["TV1D"][1], "TV-SCN-001 TV1D")
    em.emit(tv)


# TV-SCN-002 row 12 (123456789012345680000): std::to_chars writes the exact integer, so column 3 is
# 123456789012345683968 and column 4 is 123456789012345683968.0, as CH10 prints them; the JCS column keeps the
# shortest digits. tv_cfg.py (cpp_to_chars, line 224) pads the shortest digits with zeros instead, so the emitter
# replaces exactly those two cells before comparing them with the table.
F_CH10A_02 = {123456789012345680000.0: ("123456789012345683968", "123456789012345683968.0")}


def em_scn_002(em, doc, g):
    sec = doc.section(r"^\*\*TV-SCN-002\*\*", end=r"^### ")
    rows = doc.tables(sec)[0][1:]
    vals = [0.1, 1e-7, 1e-6, 1e-4, 2.5e-6, 4.0, 100.0, -0.0, 1e16, 1e20, 1e21, 123456789012345680000.0,
            7 * 9.80665, 68.64655, 5e-324, 1.7976931348623157e308]   # tv_cfg.py lines 251-252
    if len(rows) != len(vals):
        raise tvlib.TvError("TV-SCN-002: %d spec rows, %d generator values" % (len(rows), len(vals)))
    tv = em.tv("TV-SCN-002", "Real number text: JCS, shortest to_chars, resolved TOML (CH10 10.1.8, 10.1.9)", MODELS,
               "CLOSED-FORM", "D", CFG)
    for i, (x, row) in enumerate(zip(vals, rows), 1):
        jcs, chars, toml = g.es_number(x), g.cpp_to_chars(x), g.toml_float(x)
        if x in F_CH10A_02:
            chars, toml = F_CH10A_02[x]
        same(em, [ticked(c) for c in row[1:4]], [jcs, chars, toml], "TV-SCN-002 row %d" % i)
        roundtrip = g.tomllib.loads("x = " + toml)["x"] == (0.0 if x == 0.0 else x)   # tv_cfg.py line 254
        tv.case("row %02d %r" % (i, x), {"op": "real", "x": x},
                {"jcs": jcs, "to_chars": chars, "toml": toml, "toml_roundtrip": roundtrip}, exact())
    ints = re.search(r"Integer → JSON: (.*)\.$", "\n".join(sec), re.M).group(1)
    printed = dict(re.findall(r"(−?\S+?) → `(\"[^`]*\")`", ints))
    for n in (0, -3, 2 ** 63 - 1):   # tv_cfg.py line 255
        j = g.jcs(g.J(n))
        tv.case("integer %d" % n, {"op": "int", "n": n}, {"jcs": j}, exact())
        key = {0: "0", -3: "−3", 2 ** 63 - 1: "$2^{63}-1$"}[n]
        same(em, printed[key], j, "TV-SCN-002 integer %d" % n)
    em.emit(tv)


def em_scn_012(em, doc, v):
    base = v.BASE
    printed = code_blocks(doc.section(r"^### 10\.7\.6 SCN-ARC-SINGLE", end=r"^#{2,6} "), "toml")  # "# " is a comment
    same(em, printed[0], base, "TV-SCN-012 base file")
    s0 = dict(v.S0)
    rows = {int(r[0]): r for r in doc.tables(doc.section(r"^\*\*TV-SCN-012\*\*"))[0][1:]}
    if sorted(rows) != list(range(1, 15)) + [16, 17, 18, 20, 21, 22]:
        raise tvlib.TvError("TV-SCN-012: the table has the rows %s, the emitter writes 1 - 14, 16 - 18, 20 - 22"
                            % sorted(rows))
    tv = em.tv("TV-SCN-012", "Validation verdicts of stages S0 - S3 on edits of SCN-ARC-SINGLE", MODELS, "CLOSED-FORM",
               "D", VALIDATE)

    def rep(old, new, text=base):
        if old not in text:
            raise tvlib.TvError("TV-SCN-012: %r not in the base file" % old)
        return text.replace(old, new, 1)

    def case(n, name, text, rules, stages=None, presets_append=None, set_list=(), probe="", value=None, classes=None,
             cell_tokens=None):
        cell = rows[n][2]
        for r in set(cell_tokens or rules):
            if r not in cell:
                raise tvlib.TvError("TV-SCN-012 #%d: %s not in the row %r" % (n, r, cell))
        if not rules and not cell.startswith("Pass"):
            raise tvlib.TvError("TV-SCN-012 #%d: the row is no pass: %r" % (n, cell))
        em.spot_count += 1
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
    # S3 rows 20 - 22: rule tokens and classes of the 10.5.2 table (a W-* class names its rule there).
    rule_rows = {re.match(r"`(\w+)`", r[0]).group(1): r
                 for r in doc.tables(doc.section(r"^### 10\.5\.2 Rule list"))[0][1:]}
    for rule, cls in (("SCN_SPAWN_COVERAGE", "E-CFG, or `W-SPAWNOUT` with `spawn_outside_ok = true`"),
                      ("SCN_NEVER_COVERED", "E-CFG"), ("SCN_NOCUE", "W-NOCUE"), ("SCN_TEMPLATE", "E-CFG")):
        if rule_rows[rule][1] != cls or rule_rows[rule][2] != "S3":
            raise tvlib.TvError("TV-SCN-012: the 10.5.2 row of %s is %r" % (rule, rule_rows[rule][:3]))
        em.spot_count += 1
    turns_at = base.index("arc.turns = [")
    if not re.fullmatch(r"arc\.turns = \[\n(  \{[^\n]*\},\n){2}\]\n", base[turns_at:]):
        raise tvlib.TvError("TV-SCN-012 #20: the base file no longer ends with its two arc turns")
    far = rep("arc.alt_m = 5000.0", "arc.alt_m = 3000.0",
              rep("arc.slant_range_m = 90_000.0", "arc.slant_range_m = 150_000.0"))
    far = far[:far.index("arc.turns = [")] + "arc.turns = []\n"
    s3 = ["S3"] * 3
    case(20, "slant range 150 km, no turns", far, ["SCN_SPAWN_COVERAGE", "SCN_NEVER_COVERED", "SCN_NOCUE"], stages=s3,
         classes=["E-CFG", "E-CFG", "W-NOCUE"],
         cell_tokens=["SCN_SPAWN_COVERAGE", "SCN_NEVER_COVERED", "W-NOCUE", "S3"])
    case(21, "row 20 with spawn_outside_ok = true", rep('name = "t1"', 'name = "t1"\nspawn_outside_ok = true', far),
         ["SCN_SPAWN_COVERAGE", "SCN_NEVER_COVERED", "SCN_NOCUE"], stages=s3,
         classes=["W-SPAWNOUT", "E-CFG", "W-NOCUE"], cell_tokens=["W-SPAWNOUT", "SCN_NEVER_COVERED", "W-NOCUE"])
    case(22, "second turn at 90 s", rep("t_on_us = 110_000_000", "t_on_us = 90_000_000"), ["SCN_TEMPLATE"],
         stages=["S3"], classes=["E-CFG"])
    for n, token in ((20, "`arc.slant_range_m = 150_000.0`, `arc.alt_m = 3000.0`, `arc.turns = []`"),
                     (21, "`spawn_outside_ok = true`"), (22, "`t_on_us = 90_000_000`")):
        if token not in rows[n][1]:
            raise tvlib.TvError("TV-SCN-012 #%d: the input cell no longer names %s" % (n, token))
        em.spot_count += 1
    # [INFO] of #22 and #20: the first turn ends at t_off,1 + tau_f (tv_validate.py, from tv_arc.py), and without
    # turns the truth slant range stays within 2e-8 m of 150 000 m on the 50 ms grid.
    text = "\n".join(doc.section(r"^\*\*TV-SCN-012\*\*", end=r"^\*\*TV-SCN-016\*\*"))
    turns = [(t["t_on_us"], t["n_g"], t["angle_deg"], t["side"])
             for t in tvlib.tomllib.loads(base)["target"][0]["arc"]["turns"]]
    ex = v.expand_arc(90_000.0, 5000.0, 280.0, 0.0, "CW", turns, 180_000_000)
    em.spot(re.search(r"\$t_\{off,1\}\+\\tau_f\$ = ([0-9 ]+) µs", text).group(1), ex["turns"][0]["t_off"] + v.FALL_US,
            "TV-SCN-012 #22 first turn end")
    ranges = [s[1] for s in v.simulate(v.expand_arc(150_000.0, 3000.0, 280.0, 0.0, "CW", [], 180_000_000), 180_000_000)]
    if ("differs from 150 000 m by less than 2×10⁻⁸ m" not in text or
            max(abs(r - 150_000.0) for r in ranges) >= 2e-8):
        raise tvlib.TvError("TV-SCN-012 #20: the truth slant range is not within 2e-8 m of 150 000 m")
    em.spot_count += 1
    if not rows[14][2].startswith("Two S1 `CFG_RANGE` messages") or "X1 and X2" not in rows[14][2]:
        raise tvlib.TvError("TV-SCN-012 #14: the row no longer names two S1 CFG_RANGE and no X1, X2")
    if "blair96_radar" not in rows[16][1] or "no_such_preset" not in rows[17][1]:
        raise tvlib.TvError("TV-SCN-012 #16, #17: the rows no longer name the presets blair96_radar, no_such_preset")
    em.spot_count += 2
    em.emit(tv)


def base_file(em, doc):
    """SCN-ARC-SINGLE as CH10 10.7.6 prints it (the base input of TV-SCN-012, 016 and 017)."""
    return code_blocks(doc.section(r"^### 10\.7\.6 SCN-ARC-SINGLE", end=r"^#{2,6} "), "toml")[0]


def edited(text, old, new, where):
    if text.count(old) != 1:
        raise tvlib.TvError("%s: %r is not once in the base file" % (where, old))
    return text.replace(old, new)


def table_rows(doc, head, n, where):
    rows = doc.tables(doc.section(head))[0][1:]
    if len(rows) != n:
        raise tvlib.TvError("%s: the table has %d rows, the emitter writes %d" % (where, len(rows), n))
    return rows


def em_scn_003(em, doc, g):
    line = doc.lines[doc.find(r"^- \*\*TV-SCN-003\*\*")]
    for token in (r"registry \$P_\{fa\}\$, `radar_control.pfa_lin` = \$10\^\{-6\}\$ → preset \$10\^\{-5\}\$ → "
                  r"scenario \$10\^\{-4\}\$ → campaign arm \$10\^\{-8\}\$ → `--set` \$10\^\{-12\}\$ gives final "
                  r"\$10\^\{-12\}\$",
                  r"preset declare `track_class.aircraft.weight = 2.0` and a two-band `alg.edf.aircraft` table: "
                  r"`band_edges_m = \[0.0, 80000.0\]`, `period_us = \[1000000, 2000000\]`, `k = \[1, 1\]`",
                  r"scenario declare `track_class.aircraft.dwells = 2` and a one-band table, `\[0.0\]`, `\[1000000\]`, "
                  r"`\[2\]`, and let the second `--set` assign `weight = 5.0`",
                  r"The final values are `weight = 5.0`, `dwells = 2`, and `alg.edf.aircraft = \{band_edges_m = "
                  r"\[0.0\], period_us = \[1000000\], k = \[2\]\}`"):
        if not re.search(token, line):
            raise tvlib.TvError("TV-SCN-003: the CH10 10.1.4 text no longer reads %r" % token)
    em.spot_count += 4
    # The five layers of the text (the registry layer holds the default of radar_control.pfa_lin).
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
    em.spot_count += 6
    base = base_file(em, doc)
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


def id_ranges(text):
    """The TargetIds of a CH10 text such as '0, 1, 2, 65536 – 65585, 131072 – 131081'."""
    out = []
    for part in text.split(","):
        m = re.fullmatch(r"\s*(\d+)(?:\s*–\s*(\d+))?\s*", part)
        if not m:
            raise tvlib.TvError("TV-SCN-004: id list part %r" % part)
        lo = int(m.group(1))
        out += list(range(lo, int(m.group(2) or lo) + 1))
    return out


ID_BEARINGS_DEG = (-30.0, 0.0, 30.0)   # arc centres of the explicit targets of a TV-SCN-004 scenario


def ids_scenario(em, base, group, explicit, counts):
    """A TV-SCN-004 scenario: the 10.7.6 base file with `explicit` copies of its arc target (names t1, t2, ..., arc
    centres ID_BEARINGS_DEG, no declared id, so S2 gives them their file index) and one aircraft group with the
    fields `group` per count (group_scenario). CH10 10.3.6 gives only the counts."""
    target = base[base.index("[[target]]"):]
    s = group_scenario(em, base, 1101, [("g%d" % g, n, group) for g, n in enumerate(counts)])
    for i in range(explicit):
        t = edited(target, 'name = "t1"', 'name = "t%d"' % (i + 1), "TV-SCN-004 target")
        s += "\n" + edited(t, "arc.center_bearing_deg = 0.0", "arc.center_bearing_deg = %r" % ID_BEARINGS_DEG[i],
                           "TV-SCN-004 target")
    return s


def em_scn_004(em, doc, misc, mg, base):
    sec = "\n".join(doc.section(r"^\*\*TV-SCN-004\*\*", end=r"^#{2,6} "))
    m1 = re.search(r"- Input: 3 explicit targets and two groups with `count` 50 and 10\. Expected TargetIds: "
                   r"([0-9,– ]+), (\d+) in total\.", sec)
    m2 = re.search(r"- Input: one group with `count` 50 versus 100\. Expected intersection of the two ID sets: "
                   r"([0-9– ]+), containing (\d+) IDs\.", sec)
    if not m1 or not m2:
        raise tvlib.TvError("TV-SCN-004: the input lines of CH10 10.3.6 no longer read as expected")
    ids = misc.assign_ids(3, [50, 10])   # tv_misc.py assign_ids (EQ-10-006)
    shared = sorted(set(misc.assign_ids(0, [50])) & set(misc.assign_ids(0, [100])))
    same(em, id_ranges(m1.group(1)), ids, "TV-SCN-004 ids")
    em.spot(m1.group(2), len(ids), "TV-SCN-004 count")
    same(em, id_ranges(m2.group(1)), shared, "TV-SCN-004 shared ids")
    em.spot(m2.group(2), len(shared), "TV-SCN-004 shared count")
    tv = em.tv("TV-SCN-004", "TargetId blocks (EQ-10-006)", MODELS, "CLOSED-FORM", "D", MISC)
    tv.case("3 explicit targets, groups of 50 and 10",
            {"op": "ids", "scenario": ids_scenario(em, base, mg.GROUP, 3, [50, 10])}, {"ids": ids}, exact())
    tv.case("one group, count 50 versus 100",
            {"op": "shared", "scenario": ids_scenario(em, base, mg.GROUP, 0, [50]),
             "scenario_other": ids_scenario(em, base, mg.GROUP, 0, [100])}, {"ids": shared}, exact())
    em.emit(tv)


SUPERSCRIPT = str.maketrans("⁰¹²³⁴⁵⁶⁷⁸⁹⁻", "0123456789-")


def printed_number(text):
    """A CH10 number text such as '−7.045130419849066', '89 148.2', '+14.2', '1.4×10⁻⁸' or '4.150×10⁻⁵' as a
    spot-check text (spaces, signs and powers of ten normalized)."""
    s = text.strip().replace("−", "-").replace(" ", "").lstrip("+")
    m = re.fullmatch(r"(-?[0-9.]+)×10([⁻⁰¹²³⁴⁵⁶⁷⁸⁹]+)", s)
    return "%se%s" % (m.group(1), m.group(2).translate(SUPERSCRIPT)) if m else s


def search(pattern, text, where):
    m = re.search(pattern, text)
    if not m:
        raise tvlib.TvError("%s: the chapter text no longer matches %r" % (where, pattern))
    return m


def em_scn_005(em, doc, misc):
    sec = "\n".join(doc.section(r"^\*\*TV-SCN-005\*\*", end=r"^#{2,6} "))
    head = doc.lines[doc.find(r"^### 10\.7\.12 Load ladder")]
    name = search(r"`campaigns/(\w+)\.toml`", head, "TV-SCN-005").group(1)
    text = code_blocks(doc.section(r"^### 10\.7\.12 Load ladder", end=r"^#{2,6} "), "toml")[0]
    # CH10 uses the original arm labels in both its campaign and its printed cells.
    renamed = {"EDF": "Static-EDF", "EDF-WMDD": "Static-WMDD"}
    for old, new in renamed.items():
        text = text.replace(f'[[arm]]\nname = "{old}"', f'[[arm]]\nname = "{new}"')
    camp = tvlib.tomllib.loads(text)
    dims = [[a["name"] for a in camp["arm"]]] + [ax["values"] for ax in camp["axis"]]
    if [d[1] for d in misc.dims] != dims:
        raise tvlib.TvError("TV-SCN-005: the dimensions of tv_misc.py differ from the 10.7.12 campaign file")
    em.spot_count += 1
    o = misc.out["TV-SCN-005"]   # tv_misc.py TV-SCN-005 lines
    cells = {0: o["cell0"], 1: o["cell1"], o["cell"]: o["example_values"], 89: o["cell89"]}
    printed = re.findall(r"[Cc]ell (\d+) = \(`([^`]+)`, \[`([^`]+)`, (\d+)\], (\d+)\)", sec)
    if [int(p[0]) for p in printed] != sorted(cells):
        raise tvlib.TvError("TV-SCN-005: the chapter names the cells %s" % [p[0] for p in printed])
    for c, arm, variant, dpf, n in printed:
        same(em, [renamed.get(arm, arm), [variant, int(dpf)], int(n)], cells[int(c)], "TV-SCN-005 cell %s" % c)
    em.spot(search(r"Expected: \$N_c\$ = (\d+)", sec, "TV-SCN-005").group(1), o["n_cells"], "TV-SCN-005 N_c")
    m = search(r"Cell (\d+), run (\d+) has run ID `([^`]+)`", sec, "TV-SCN-005")
    em.spot(m.group(1), o["cell"], "TV-SCN-005 run cell")
    same(em, m.group(3), o["run_id"], "TV-SCN-005 run ID")
    run = int(m.group(2))
    if o["run_id"] != "%s/c%05d/r%05d" % (camp["campaign"]["id"], o["cell"], run):
        raise tvlib.TvError("TV-SCN-005: the run ID of tv_misc.py is not that of cell %d, run %d" % (o["cell"], run))
    m = search(r"Input: cell (\d+), run (\d+)\. Expected run ID: `([^`]+)`", sec, "TV-SCN-005")
    same(em, m.group(3), o["run_id_large"], "TV-SCN-005 run ID of the large input")
    tv = em.tv("TV-SCN-005", "Campaign cell indices and run IDs (EQ-10-020, EQ-10-021)", ["INF-CAMPAIGN-v1:STANDARD"],
               "CLOSED-FORM", "D", MISC)
    order = sorted(cells)
    tv.case("%s.toml cells and run ID" % name,
            {"op": "cells", "campaign_file": name, "campaign": text, "cells": order, "run_cell": o["cell"], "run": run},
            {"n_cells": o["n_cells"], "arms": [cells[c][0] for c in order],
             "axis_values": [cells[c][1:] for c in order],
             "run_id": o["run_id"]}, exact())
    tv.case("cell %s, run %s" % (m.group(1), m.group(2)),
            {"op": "run_id", "campaign_id": o["run_id_large"].split("/")[0], "cell": int(m.group(1)),
             "run": int(m.group(2))}, {"run_id": o["run_id_large"]}, exact())
    em.emit(tv)


def em_scn_006(em, doc, misc):
    text = "\n".join(doc.section(r"^\*\*TV-SCN-006\*\*", end=r"^#{2,6} "))
    for token in (r"\$\\tau_r\$ = 1 900 000 µs, \$\\tau_o\$ = 1 500 000 µs, \$\\tau_f\$ = 3 500 000 µs",
                  r"\$g_0\$ = 9\.80665"):
        search(token, text, "TV-SCN-006 input")
    if (misc.tau_r, misc.tau_o, misc.tau_f, misc.g0) != (1900000, 1500000, 3500000, 9.80665):
        raise tvlib.TvError("TV-SCN-006: tv_misc.py uses other transition times or g0")
    em.spot_count += 2
    bp = misc.out["TV-SCN-006"]["a_h_breakpoints"]   # tv_misc.py TV-SCN-006 line
    turns = search(r"T1 has left turns at 2 g over ([0-9 ]+)–([0-9 ]+) µs and 3 g over ([0-9 ]+)–([0-9 ]+) µs",
                   doc.lines[doc.find(r"^- Each row defines one target")], "TV-SCN-006 turns")
    for printed, (t, _) in zip(turns.groups(), (bp[0], bp[3], bp[5], bp[8])):
        em.spot(printed, t, "TV-SCN-006 turn time")
    rows = table_rows(doc, r"^\*\*TV-SCN-006\*\*", 10, "TV-SCN-006")
    for row, (t, v) in tvlib.paired(rows, bp, "TV-SCN-006 breakpoints"):
        em.spot(row[0], t, "TV-SCN-006 time")
        em.spot(row[1], v, "TV-SCN-006 value")
        same(em, ticked(row[2]), float(v).hex(), "TV-SCN-006 bits at %d" % t)
    tv = em.tv("TV-SCN-006", "Blair T1 lateral-acceleration channel (CH10 10.3.2, EQ-10-007)",
               ["MDL-TGT-BLAIR6-v1:RECON-FIG"], "CLOSED-FORM", "D", MISC)
    tv.case("T1, RECON-FIG", {"preset": "T1", "variant": "RECON-FIG", "rise_us": misc.tau_r,
                              "overshoot_us": misc.tau_o, "fall_us": misc.tau_f},
            {"a_h_t_us": [t for t, _ in bp], "a_h_mps2": [float(v) for _, v in bp]}, exact())
    em.emit(tv)


def em_scn_007(em, doc):
    """TV-SCN-007 stays unwritten while CH10 marks its reference values as awaiting regeneration (10.9.1 row status
    "regeneration pending U-14", the status the coverage test of tests/unit/tv exempts, and the 10.5.4 head)."""
    row = next(r for r in table_rows(doc, r"^### 10\.9\.1 Test vectors", 16, "10.9.1") if r[0] == "TV-SCN-007")
    head = doc.lines[doc.find(r"^\*\*TV-SCN-007\*\*")]
    if "regeneration pending U-14" not in row[1] or "**Regeneration pending:**" not in head:
        raise tvlib.TvError("TV-SCN-007: CH10 no longer marks its values as pending; add the vector to this emitter")
    print("TV-SCN-007: reference values pending in the specification (%s); no file written" % row[1])


TOL_RCUE = tol(rel=1e-9)   # CH10 10.3.8 TV-SCN-008: relative 1e-9 (std::pow, std::exp are approximate functions)


def em_scn_008(em, doc, cue):
    text = "\n".join(doc.section(r"^\*\*TV-SCN-008\*\*", end=r"^#{2,6} "))
    where = "TV-SCN-008"
    eta = cue.eta1(1e-6)
    S, hi, it = cue.sreq(0.9, 1e-6, 2.0)
    pd = cue.pd_n5(S, eta, 2.0)
    search(r"- Input: SW3, \$P_\{fa\}=10\^\{-6\}\$", text, where)
    em.spot(search(r"\$\\eta_1\$ = ([0-9.]+)", text, where).group(1), eta, "TV-SCN-008 eta_1")
    m = search(r"\$p\^\\ast\$ = ([0-9.]+), \$w_s\$ = (\d+)", text, where)
    em.spot(m.group(1), 0.9, "TV-SCN-008 p*")
    em.spot(m.group(2), 8, "TV-SCN-008 waveform")
    same(em, search(r"`PUBLISHED` constant `([^`]+)`", text, where).group(1), cue.OMEGA0.hex(), "TV-SCN-008 Omega_0")
    em.spot(search(r"\$R_\{stc\}\$ = ([0-9 ]+) m", text, where).group(1), cue.RSTC, "TV-SCN-008 R_stc")
    m = search(r"Expected \$\\bar S_\{req\}\$ = ([0-9.]+), from `hi` = ([0-9.]+) dB after (\d+) divisions", text, where)
    em.spot(m.group(1), S, "TV-SCN-008 S_req")
    em.spot(m.group(2), hi, "TV-SCN-008 hi")
    em.spot(m.group(3), it, "TV-SCN-008 divisions")
    em.spot(search(r"Detection probability there is (\d+\.\d+)", text, where).group(1), pd, "TV-SCN-008 P_d")
    search(r"Tolerance: relative \$10\^\{-9\}\$", text, where)
    if "closed form below CH03 TV-EXE-009 give the same `hi`" not in text or cue.closed_form_hi(0.9, 1e-6) != hi:
        raise tvlib.TvError("TV-SCN-008: the SW3 k = 1 closed form does not give the same hi")
    em.spot_count += 1
    table = doc.tables(doc.section(r"^\*\*TV-SCN-008\*\*", end=r"^#{2,6} "))[0]   # header: mean RCS; row: R_cue
    if len(table) != 2:
        raise tvlib.TvError("TV-SCN-008: the cue-range table has %d rows, the emitter reads 2" % len(table))
    sigmas = [float(x) for x in table[0][1:]]
    if sigmas != cue.SIGMAS:
        raise tvlib.TvError("TV-SCN-008: the table's mean RCS values %r differ from tv_cue.py" % sigmas)
    for printed, sig in tvlib.paired(table[1][1:], sigmas, "TV-SCN-008 R_cue row"):
        em.spot(printed, cue.rcue(sig, 8, S), "TV-SCN-008 R_cue %r" % sig)
    S5, hi5, _ = cue.sreq(0.5, 1e-6, 2.0)
    m = search(r"\$p\^\\ast\$ = 0\.5, `hi` = ([0-9.]+) dB and the 1 m² cue range is "
               r"\$R_\{cue\}\$ = ([0-9 .]+) m", text, where)
    em.spot(m.group(1), hi5, "TV-SCN-008 hi at p* = 0.5")
    em.spot(m.group(2), cue.rcue(1.0, 8, S5), "TV-SCN-008 R_cue at p* = 0.5")
    m = search(r"row 6's value, ([0-9.]+) µs from MDL-RAD-WAVEFORM-v1, gives \$R_\{cue\}\$ = ([0-9 .]+) m at "
               r"\$p\^\\ast\$ = 0\.9 and 1 m²", text, where)
    em.spot(m.group(1), cue.TAU_E[5] * 1e6, "TV-SCN-008 tau_e of row 6")
    em.spot(m.group(2), cue.rcue(1.0, 6, S), "TV-SCN-008 R_cue of row 6")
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

    for sig in sigmas:
        r_case("R_cue, p* = 0.9, waveform 8, %r m2" % sig, 0.9, S, 8, sig)
    r_case("R_cue, p* = 0.5, waveform 8, 1.0 m2", 0.5, S5, 8, 1.0)
    r_case("R_cue, p* = 0.9, waveform 6 (function level), 1.0 m2", 0.9, S, 6, 1.0)
    em.emit(tv)


def number_list(text):
    """'[0, 60 000 000]' or '45' of a CH10 input line as numbers (int when no decimal point)."""
    def num(s):
        s = s.replace(" ", "")
        return float(s) if "." in s else int(s)
    s = text.strip()
    return [num(x) for x in s[1:-1].split(",")] if s.startswith("[") else num(s)


def group_scenario(em, base, seed, groups, flat=False, e_min=0.5):
    """The 10.7.6 base file without its target, with master seed `seed`, scenario.min_elev_deg and the groups
    (name, count, group fields of tv_mixgen.py); flat adds the preset blair96_geometry (FLAT, line of sight NONE)."""
    s = edited(base, "master_seed = 1101", "master_seed = %d" % seed, "group scenario")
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
    em.spot_count += 1
    return s


TOL_MEMBER = tol(rel=1e-12)   # CH10 10.4.6 TV-SCN-009: exact times, floating-point relative 1e-12


def member_tolerance(keys):
    return {k: exact() if k in ("target_id", "spawn_us", "attempts", "outcomes") else TOL_MEMBER for k in keys}


def em_scn_009(em, doc, mg, base):
    where = "TV-SCN-009"
    line = doc.lines[doc.find(r"^- Input: \$M\$ = 20261023")]
    M = int(search(r"\$M\$ = (\d+)", line, where).group(1))
    r = int(search(r"\$r\$ = (\d+)", line, where).group(1))
    fields = dict(re.findall(r"`(\w+)` = (\[[^\]]*\]|[0-9.]+)", line))
    G = mg.GROUP
    for key in ("spawn_us", "slant_range_m", "bearing_max_deg", "alt_m", "speed_mps", "course_spread_deg",
                "rcs_set_m2"):
        want = list(G[key]) if isinstance(G[key], (list, tuple)) else G[key]
        if number_list(fields[key]) != want:
            raise tvlib.TvError("TV-SCN-009: %s is %s in the chapter, %r in tv_mixgen.py" % (key, fields[key], G[key]))
        em.spot_count += 1
    em.spot(search(r"\$E_\{min\}\$ = ([0-9.]+)°", line, where).group(1), G["min_elev_deg"], "TV-SCN-009 E_min")
    em.spot(search(r"waveform (\d+)", line, where).group(1), G["waveform"], "TV-SCN-009 waveform")
    em.spot(search(r"`run\.end_us` = ([0-9 ]+);", line, where).group(1), mg.T_END_US, "TV-SCN-009 T_end")
    for token in ("`maneuver` = `NONE`", "minimum separation `ONE-WAY` `REDRAW`", "cue `PD-LEVEL`, $p^\\ast$ = 0.9",
                  "site latitude, longitude, and height 0; $\\alpha_f$ = 0"):
        if token not in line:
            raise tvlib.TvError("TV-SCN-009: the input line no longer names %s" % token)
    if base.count("end_us = 180_000_000\n") != 1:
        raise tvlib.TvError("TV-SCN-009: the base file no longer ends the run at 180 s")
    em.spot_count += 5
    curved, flat = mg.Geo("CURVED-SPHERE"), mg.Geo("FLAT")
    acc = {"CURVED-SPHERE": mg.group(M, r, 0, 3, curved, G), "FLAT": mg.group(M, r, 0, 3, flat, G)}
    t1, t2 = doc.tables(doc.section(r"^\*\*TV-SCN-009\*\*", end=r"^\*\*TV-SCN-010\*\*"))[:2]
    if len(t1) != 4 or len(t2) != 4:
        raise tvlib.TvError("TV-SCN-009: the tables have %d and %d rows, the emitter writes 3"
                            % (len(t1) - 1, len(t2) - 1))
    for row, a, b in zip(t1[1:], acc["CURVED-SPHERE"], acc["FLAT"]):
        values = [a["id"], a["spawn_us"], a["R0"], a["B0_deg"], a["h0"], a["v0"], a["course_deg"], a["rcs"],
                  a["attempts"]]
        if [b[k] for k in ("id", "spawn_us", "R0", "B0_deg", "h0", "v0", "course_deg", "rcs", "attempts")] != values:
            raise tvlib.TvError("TV-SCN-009: the sampled values of %d depend on the earth variant" % a["id"])
        for cell, x in tvlib.paired(row, values, "TV-SCN-009 member %d" % a["id"]):
            em.spot(printed_number(cell), x, "TV-SCN-009 %d" % a["id"])
    for row, a, b in zip(t2[1:], acc["CURVED-SPHERE"], acc["FLAT"]):
        xc, yc = row[1].split(",")
        xf, yf = row[3].split(",")
        for cell, x in ((row[0], a["id"]), (xc, a["x0"]), (yc, a["y0"]), (row[2], a["E0_deg"]), (xf, b["x0"]),
                        (yf, b["y0"]), (row[4], b["E0_deg"])):
            em.spot(printed_number(cell), x, "TV-SCN-009 %d ground point" % a["id"])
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
                {"op": "members", "scenario": group_scenario(em, base, M, [("ac", 3, G)], flat=geo_flat)}, exp,
                member_tolerance(member_keys))
    # Redraw example: group ordinal 1 (group 0 has count 0), slant_range_m = [20 000, 150 000], CURVED-SPHERE.
    text = "\n".join(doc.section(r"^- Redraw example:", end=r"^- The source"))
    m = search(r"`slant_range_m` = (\[[^\]]*\])", text, where)
    wide = dict(G, slant_range_m=tuple(float(x) for x in number_list(m.group(1))))
    red = mg.group(M, r, 1, 1, curved, wide)[0]
    first = red["log"][0]
    nums = re.findall(r"\$R_0\$ = ([0-9.]+) m, \$B_0\$ = (−?[0-9.]+)°, and \$h_0\$ = ([0-9.]+) m", text)
    if len(nums) != 2 or red["attempts"] != 2 or first["reason"] != "SPAWN":
        raise tvlib.TvError("TV-SCN-009 redraw example: %d printed attempts, generator %r" % (len(nums), red["log"]))
    drawn = ((first["R0"], first["B0_deg"], first["h0"]), (red["R0"], red["B0_deg"], red["h0"]))
    for printed, values in zip(nums, drawn):
        for p, x in zip(printed, values):
            em.spot(printed_number(p), x, "TV-SCN-009 redraw example")
    em.spot(printed_number(search(r"Elevation (−?[0-9.]+)° fails", text, where).group(1)), first["elev_deg"],
            "TV-SCN-009 redraw elevation")
    em.spot(search(r"accepted at spawn elevation ([0-9.]+)°", text, where).group(1), red["E0_deg"],
            "TV-SCN-009 redraw accepted elevation")
    em.spot(search(r"`course_deg` = ([0-9.]+)\.", text, where).group(1), red["course_deg"], "TV-SCN-009 redraw course")
    em.spot(search(r"TargetId (\d+)", text, where).group(1), red["id"], "TV-SCN-009 redraw TargetId")
    keys = ("target_id", "outcomes", "r0_m", "b0_deg", "alt_m", "course_deg", "spawn_elev_deg")
    tv.case("redraw example, TargetId %d" % red["id"],
            {"op": "attempts", "scenario": group_scenario(em, base, M, [("g0", 0, G), ("ac", 1, wide)]), "member": 0},
            dict(zip(keys, (red["id"], [first["reason"], "ACCEPTED"], [first["R0"], red["R0"]],
                            [first["B0_deg"], red["B0_deg"]], [first["h0"], red["h0"]], red["course_deg"],
                            red["E0_deg"]))), member_tolerance(keys))
    # 10.4.5 nesting: the first 8 of 20 members equal the 8-member result; no member of either needs a redraw.
    n8, n20 = mg.group(M, r, 0, 8, curved, G), mg.group(M, r, 0, 20, curved, G)
    same_members = all(mg.public(a) == mg.public(b) for a, b in zip(n8, n20))
    nest = doc.lines[doc.find(r"script check that the first 8 members of a 20-member TV-SCN-009 group")]
    if "bit-identical to the 8-member result" not in nest or not same_members:
        raise tvlib.TvError("TV-SCN-009: the 8-member group is not the start of the 20-member group")
    doc.find(r"^- The source's 8-member and 20-member cases required no minimum-separation redraws\.$")
    if any(x["attempts"] != 1 for x in n8 + n20):
        raise tvlib.TvError("TV-SCN-009: the 8- and 20-member groups are not drawn without redraws")
    em.spot_count += 2
    tv.case("count 8 and count 20, CURVED-SPHERE",
            {"op": "nesting", "scenario": group_scenario(em, base, M, [("ac", 8, G)]),
             "scenario_larger": group_scenario(em, base, M, [("ac", 20, G)])},
            {"attempts": [x["attempts"] for x in n8], "attempts_larger": [x["attempts"] for x in n20],
             "same_members": same_members}, exact())
    # REQ-SCN-014: the one-member group with slant_range_m = [140 000, 150 000] never spawns inside the coverage.
    req = "\n".join(doc.section(r"^REQ-SCN-014 ", end=r"^```"))
    m = search(r"one-member group with slant_range_m = (\[[^\]]*\]) must produce (SCN_REDRAW_LIMIT)", req, where)
    far = dict(G, slant_range_m=tuple(float(x) for x in number_list(m.group(1))))
    em.spot(search(r"\$N_\{rd\}\$ = (\d+) attempts per member", "\n".join(doc.lines), where).group(1), mg.REDRAW_LIMIT,
            "TV-SCN-009 redraw limit")
    try:
        mg.group(M, r, 0, 1, curved, far)
        raise tvlib.TvError("TV-SCN-009: tv_mixgen.py accepts a member of the group %r" % (far["slant_range_m"],))
    except mg.RedrawLimit as e:
        limit = {"error": m.group(2), "target_id": e.tid, "attempts": len(e.log)}
    tv.case("one member, slant_range_m = %s" % m.group(1).replace(" ", ""),
            {"op": "limit", "scenario": group_scenario(em, base, M, [("ac", 1, far)])}, limit, exact())
    em.emit(tv)


def em_scn_010(em, doc, mg, base):
    where = "TV-SCN-010"
    text = "\n".join(doc.section(r"^\*\*TV-SCN-010\*\* Two crossing", end=r"^#{2,6} "))
    search(r"- Input: `FLAT`, line of sight `NONE`, site height 0, `BLAIR-PI` beamwidth table, waveform 8, "
           r"\$n_r\$ = 2\.", text, where)
    printed = re.findall(r"Target (\w) spawns at 0 at (?:ENU )?\(([^)]*)\) m, course (\d+)°, speed (\d+) m/s", text)
    if [p[0] for p in printed] != [t[0] for t in mg.TV010]:
        raise tvlib.TvError("TV-SCN-010: the chapter names the targets %s" % [p[0] for p in printed])
    for (name, pos, course, speed), (_, p0, c0, v0) in zip(printed, mg.TV010):
        same(em, [float(printed_number(x)) for x in pos.split(",")] + [float(course), float(speed)],
             list(p0) + [c0, v0], "TV-SCN-010 target %s" % name)
    res = mg.tv_scn_010()
    rows = table_rows(doc, r"^\*\*TV-SCN-010\*\* Two crossing", 2, where)
    for row in rows:
        v = res[ticked(row[0])]
        em.spot(row[1].replace(" µs", ""), v["first_violation_us"], "TV-SCN-010 %s first" % row[0])
        em.spot(row[2].replace(" µs", ""), v["last_violation_us"], "TV-SCN-010 %s last" % row[0])
    line = doc.lines[doc.find(r"^- At the first `ONE-WAY` violation:")]
    d = res["ONE-WAY"]["detail_at_first"]
    m = search(r"= ([0-9.]+) rad < \$\\theta_b\$ = ([0-9.]+) rad; \$\\lvert\\delta E\\rvert\$ = "
               r"([0-9.×⁻⁰¹²³⁴⁵⁶⁷⁸⁹]+) rad < "
               r"\$\\theta_e\$ = ([0-9.]+) rad; \$\\lvert\\delta r\\rvert\$ = ([0-9.]+) m < (\d+) m\. At time 0, "
               r"\$\\lvert\\delta B\\rvert\$ = ([0-9.]+) rad", line, where)
    for p, x in zip(m.groups(), (d["db"], d["tb"], d["de"], d["te"], d["dr"], d["thr_r"], res["at_t0"]["db"])):
        em.spot(printed_number(p), x, "TV-SCN-010 predicate values")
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


def em_scn_011(em, doc, arc, base):
    where = "TV-SCN-011"
    text = "\n".join(doc.section(r"^\*\*TV-SCN-011\*\*", end=r"^#{2,6} "))
    line = doc.lines[doc.find(r"^- Input: `CURVED-SPHERE`; site latitude")]
    for token in ("`CURVED-SPHERE`; site latitude 0°; $h_s$ = 0; $\\alpha_f$ = 0;", "$B_c$ = 0; `CW`;",
                  "`LATERAL`; default `TIME` transitions"):
        if token not in line:
            raise tvlib.TvError("TV-SCN-011: the input line no longer names %s" % token)
    R_a = float(printed_number(search(r"\$R_a\$ = ([0-9 ]+) m", line, where).group(1)))
    h_a = float(printed_number(search(r"\$h_a\$ = ([0-9 ]+) m", line, where).group(1)))
    v_a = float(search(r"\$v_a\$ = (\d+) m/s", line, where).group(1))
    L = int(printed_number(search(r"\$L\$ = ([0-9 ]+) µs", line, where).group(1)))
    turns = [(int(printed_number(t)), float(n), float(a), side)
             for t, n, a, side in re.findall(r"\(([0-9 ]+) µs, (\d+) g, (\d+)°, `(\w+)`\)", line)]
    arc_el = tvlib.tomllib.loads(base)["target"][0]["arc"]
    if ([arc_el[k] for k in ("slant_range_m", "alt_m", "speed_mps", "center_bearing_deg", "direction")]
            != [R_a, h_a, v_a, 0.0, "CW"] or
            [(t["t_on_us"], t["n_g"], t["angle_deg"], t["side"]) for t in arc_el["turns"]] != turns):
        raise tvlib.TvError("TV-SCN-011: the arc of the 10.7.6 base file is not the TV input")
    em.spot_count += 2
    ex = {R: arc.expand_arc(R, h_a, v_a, 0.0, "CW", turns, L) for R in (R_a, 125000.0)}
    rows = {r[0]: r[1] for r in table_rows(doc, r"^\*\*TV-SCN-011\*\*", 9, where)}
    e = ex[R_a]
    for key, value in (("$\\psi_a$ (rad)", e["psi"]), ("$s_a$ (m)", e["s_a"]), ("$a_{arc}$ (m/s²)", e["a_arc"]),
                       ("$\\Lambda_a$ (rad)", e["lam"]), ("$A_0$ (deg)", e["A0_deg"]),
                       ("`segments.course_deg`", e["course_deg"])):
        em.spot(printed_number(rows[key]), value, "TV-SCN-011 %s" % key)
    t_off = [t["t_off"] for t in e["turns"]]
    for p, x in tvlib.paired(rows["$t_{off,1}$, $t_{off,2}$ (µs)"].split(","), t_off, "TV-SCN-011 t_off"):
        em.spot(p, x, "TV-SCN-011 t_off")
    for p, x in tvlib.paired(rows["`segments.x0_m`, `segments.y0_m`"].split(","), (e["x0"], e["y0"]),
                             "TV-SCN-011 x0, y0"):
        em.spot(printed_number(p), x, "TV-SCN-011 x0, y0")
    a_h = tvlib.tomllib.loads("x = " + rows["`segments.a_h`"])["x"]
    same(em, a_h, [[t, v] for t, v in e["a_h"]], "TV-SCN-011 segments.a_h")
    m = search(r"for 125 km, these are ([0-9 ]+) and ([0-9 ]+) µs", text, where)
    for p, t in tvlib.paired(m.groups(), ex[125000.0]["turns"], "TV-SCN-011 t_off at 125 km"):
        em.spot(p, t["t_off"], "TV-SCN-011 t_off at 125 km")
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
    rows_props = doc.tables(doc.section(r"^- Expected trajectory properties", end=r"^- Acceptance"))[0][1:]
    if len(rows_props) != 6:
        raise tvlib.TvError("TV-SCN-011: the property table has %d rows, the emitter reads 6" % len(rows_props))
    acc_line = doc.lines[doc.find(r"^- Acceptance: range deviation before the first turn")]
    for token in ("range deviation before the first turn ≤ 10⁻³ m",
                  "arc-interval deviations within ±1 m of the listed ranges",
                  "waveform 8's receive-window upper bound (CH04 EQ-04-037)"):
        if token not in acc_line:
            raise tvlib.TvError("TV-SCN-011: the acceptance line no longer reads %r" % token)
    # The strict receive-window inequality of the acceptance line, for the 125 km column; 10.3.4 states that the
    # 90 km column is within the receive window as well. The bound is the printed one, which the generator's
    # waveform 8 bound rounds to.
    limit_text = search(r"maximum range in the 125 km column < ([0-9 ]+\.[0-9]+) m", acc_line, where).group(1)
    range_limit = float(printed_number(limit_text))
    em.spot(printed_number(limit_text), arc.RMAX8, "TV-SCN-011 receive-window bound")
    search(r"Maximum slant range during the 5 g `AWAY` turn is [0-9 .]+ m at 90 km and [0-9 .]+ m at 125 km, both "
           r"within the receive window", text, where)
    fall = arc.FALL_US
    for col, R in ((1, R_a), (2, 125000.0)):
        x = ex[R]
        pr = arc.properties(x, arc.simulate(x, L), R, L)
        em.spot(printed_number(rows_props[0][col].replace(" m", "")), pr["maxdev_before_m"], "TV-SCN-011 before")
        for i, key in ((1, "dev_after1_m"), (2, "dev_after2_m")):
            lo, hi = rows_props[i][col].replace(" m", "").split("…")
            em.spot(printed_number(lo), pr[key][0], "TV-SCN-011 %s" % key)
            em.spot(printed_number(hi), pr[key][1], "TV-SCN-011 %s" % key)
        lo, hi = rows_props[3][col].replace(" m", "").split(",")
        em.spot(printed_number(lo), pr["R_min_m"], "TV-SCN-011 minimum range")
        em.spot(printed_number(hi), pr["R_max_m"], "TV-SCN-011 maximum range")
        lo, hi = rows_props[4][col].replace("°", "").split("…")
        em.spot(printed_number(lo), pr["B_min_deg"], "TV-SCN-011 bearing")
        em.spot(printed_number(hi), pr["B_max_deg"], "TV-SCN-011 bearing")
        em.spot(printed_number(rows_props[5][col].replace(" m", "")), pr["alt_dev_max_m"], "TV-SCN-011 altitude")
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


def em_scn_015(em, doc, mg, base):
    where = "TV-SCN-015"
    line = doc.lines[doc.find(r"^\*\*TV-SCN-015\*\*")]
    m = search(r"resolves a group of (\d+) aircraft with master seed (\d+)\. Member (\d+) fails the spawn check on its "
               r"first attempt\. Member (\d+) fails minimum separation from TargetId (\d+) at (\d+) µs\. Both are "
               r"accepted on their second attempt\. Every other member is accepted on its first attempt\. The test "
               r"checks the class `(\w+)` for all members and the exact position, course, speed and spawn elevation "
               r"for the two redrawn members\.", line, where)
    count, seed, m_s, m_m, conflict, t_us = (int(x) for x in m.groups()[:6])
    cls = m.group(7)
    acc = mg.group(seed, 0, 0, count, mg.Geo("CURVED-SPHERE"), mg.GROUP)
    attempts = [x["attempts"] for x in acc]
    if attempts != [2 if i in (m_s, m_m) else 1 for i in range(count)]:
        raise tvlib.TvError("TV-SCN-015: tv_mixgen.py gives the attempts %s" % attempts)
    first = [x["log"][0]["reason"] if x["log"] else "ACCEPTED" for x in acc]
    hit = acc[m_m]["log"][0]
    if first[m_s] != "SPAWN" or first[m_m] != "MINSEP" or (hit["with"], hit["t_us"]) != (conflict, t_us):
        raise tvlib.TvError("TV-SCN-015: tv_mixgen.py gives the first attempts %r and %r" % (acc[m_s]["log"], hit))
    em.spot_count += 4
    tv = em.tv("TV-SCN-015", "Group-member redraws after spawn and minimum-separation failures (10.4.2)",
               ["MDL-SCN-MIXGEN-v1:BLAIR-SPEC"], "CLOSED-FORM", "D", MIXGEN)
    redrawn = [acc[m_s], acc[m_m]]
    # Every member takes the group's track_class (10.4.1); the group declares none, so it is the default aircraft.
    tv.case("group of %d, master seed %d" % (count, seed),
            {"scenario": group_scenario(em, base, seed, [("ac", count, mg.GROUP)]), "members": [m_s, m_m]},
            {"track_class": [cls] * count, "attempts": attempts, "first_outcome": first,
             "minsep_conflicts": [[m_m, conflict, t_us]], "x0_m": [x["x0"] for x in redrawn],
             "y0_m": [x["y0"] for x in redrawn], "alt_m": [x["h0"] for x in redrawn],
             "course_deg": [x["course_deg"] for x in redrawn], "speed_mps": [x["v0"] for x in redrawn],
             "spawn_elev_deg": [x["E0_deg"] for x in redrawn]}, exact())
    em.emit(tv)


def rule_cell(em, cell, rules, stages, where):
    """The rule tokens and stages of a CH10 table cell such as 'S1 `CFG_RANGE`' or 'One S2 `CFG_PLUGIN`: ...'."""
    for r, st in zip(rules, stages):
        if not re.search(r"\b%s\b `%s`" % (st, r), cell):
            raise tvlib.TvError("%s: %s %s not in the row %r" % (where, st, r, cell))
    em.spot_count += 1


def em_scn_016(em, doc):
    base = base_file(em, doc)
    rows = table_rows(doc, r"^\*\*TV-SCN-016\*\*", 9, "TV-SCN-016")
    tv = em.tv("TV-SCN-016", "Single-waveform rule and default look combination", MODELS, "CLOSED-FORM", "D", EMIT)

    def case(n, name, text, rules=(), stages=(), presets_append=None, probes=(), values=()):
        cell = rows[n - 1][2]
        if int(rows[n - 1][0]) != n:
            raise tvlib.TvError("TV-SCN-016: row %r is not #%d" % (rows[n - 1][0], n))
        if rules:
            rule_cell(em, cell, rules, stages, "TV-SCN-016 #%d" % n)
        elif not cell.startswith("Pass"):
            raise tvlib.TvError("TV-SCN-016 #%d: the row is no pass: %r" % (n, cell))
        for p, v in zip(probes, values):
            if "`%s` = %s" % (p, '"%s"' % v if isinstance(v, str) else v) not in cell:
                raise tvlib.TvError("TV-SCN-016 #%d: %s = %r not in the row %r" % (n, p, v, cell))
            em.spot_count += 1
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
    for n, token in ((3, "`id = 7`"), (4, "`waveform_id = 8`"), (5, "`waveform_id = 8`"), (6, "`waveform_id = 8`"),
                     (7, "`id = 8`"), (8, '`radar_control.policy_may_change = ["PULSE"]`'),
                     (9, '`MDL-RAD-WAVEFORM-v1 = "SELECT"`'), (2, '`meta.presets = ["blair96_radar"]`')):
        if token not in rows[n - 1][1]:
            raise tvlib.TvError("TV-SCN-016 #%d: the input cell no longer names %s" % (n, token))
        em.spot_count += 1
    em.emit(tv)


# The test plug-ins of TV-SCN-017 (CH08 TV-RRM-027: one taking L1 only, one L2 only, one L3 only); ALG-EXT- IDs are
# test inputs (00 0.6.5).
TEST_PLUGINS = {"L1 test": "ALG-EXT-TL1-v1", "L2 test": "ALG-EXT-TL2-v1", "L3 test": "ALG-EXT-TL3-v1"}


def em_scn_017(em, doc):
    base = base_file(em, doc)
    sec = doc.section(r"^\*\*TV-SCN-017\*\*")
    if not any('`radar_control.policy_may_change = ["K", "SHED", "REJECT"]`' in ln for ln in sec):
        raise tvlib.TvError("TV-SCN-017: the base input line no longer names policy_may_change = [K, SHED, REJECT]")
    rows = table_rows(doc, r"^\*\*TV-SCN-017\*\*", 8, "TV-SCN-017")
    scenario = base + '\n[radar_control]\npolicy_may_change = ["K", "SHED", "REJECT"]\n'
    edf_keys = len(re.findall(r"^(band_edges_m|period_us|k) = ", base.split("[alg.edf.aircraft]\n")[1].split("\n\n")[0],
                              re.M))
    if edf_keys != 3:
        raise tvlib.TvError("TV-SCN-017: the alg.edf.aircraft table of the base file has %d keys" % edf_keys)
    tv = em.tv("TV-SCN-017", "Layer rules of policy.plugins (CFG_PLUGIN)", MODELS, "CLOSED-FORM", "D", EMIT)
    for row in rows:
        n = int(row[0])
        if n == 5:   # ALG-QRAM-v1 is after the first paper and non-normative for v1 (the row says so)
            if "non-normative for v1" not in row[2]:
                raise tvlib.TvError("TV-SCN-017 #5: the row is no longer marked non-normative")
            continue
        names = [x.strip() for x in row[1].split(",")]
        ids = [TEST_PLUGINS.get(x, x) for x in names]
        rules, stages = [], []
        if row[2].startswith("One S2 `CFG_PLUGIN`"):
            rules, stages = ["CFG_PLUGIN"], ["S2"]
        elif not row[2].startswith("Pass"):
            raise tvlib.TvError("TV-SCN-017 #%d: result %r" % (n, row[2]))
        if "ALG-EDF-v1" not in ids:
            # Cases without ALG-EDF-v1: W-CFGINACTIVE (CFG_INACTIVE_KEY, S2) for each key of the base file's
            # alg.edf.aircraft table (10.2.4, 10.1.4: one message per declared inactive key).
            rules += ["CFG_INACTIVE_KEY"] * edf_keys
            stages += ["S2"] * edf_keys
        rule_cell(em, row[2], [r for r in rules if r == "CFG_PLUGIN"], ["S2"] * rules.count("CFG_PLUGIN"),
                  "TV-SCN-017 #%d" % n)
        tv.case("#%d %s" % (n, ", ".join(names)),
                {"scenario": scenario, "set": ["policy.plugins=[%s]" % ", ".join('"%s"' % x for x in ids)]},
                {"rules": sorted(rules), "stages": [st for _, st in sorted(zip(rules, stages))]}, exact())
    if "Cases 3–6 omit ALG-EDF-v1, so also emit `W-CFGINACTIVE`" not in "\n".join(sec):
        raise tvlib.TvError("TV-SCN-017: the W-CFGINACTIVE note of cases 3-6 is gone")
    em.spot_count += 1
    em.emit(tv)


def em_scn_018(em, doc):
    rows = table_rows(doc, r"^\*\*TV-SCN-018\*\*", 3, "TV-SCN-018")
    for row in rows:
        if row[2] != "Not exploratory; no reasons":
            raise tvlib.TvError("TV-SCN-018 #%s: expected %r" % (row[0], row[2]))
    camp = tvlib.tomllib.loads(code_blocks(doc.section(r"^### 10\.7\.12 Load ladder", end=r"^#{2,6} "), "toml")[0])
    rho_axis = next(a for a in camp["axis"] if a["name"] == "rho_s")
    n_axis = next(a for a in camp["axis"] if a["name"] == "n")
    if n_axis["values"] != list(range(50, 501, 50)) or len(rho_axis["values"]) != 3:
        raise tvlib.TvError("TV-SCN-018: the 10.7.12 axes are no longer n = 50 .. 500 and three rho_s rows")
    em.spot_count += 3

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
        rho_set = tvlib.paired(rho_axis["keys"], rho, "TV-SCN-018 rho_s keys %s and row %s" % (rho_axis["keys"], rho))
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
    doc = em.doc(CH)
    if em.wants("TV-SCN-001") or em.wants("TV-SCN-002"):
        g = load(em, CFG)
        if em.wants("TV-SCN-001"):
            em_scn_001(em, doc, g)
        if em.wants("TV-SCN-002"):
            em_scn_002(em, doc, g)
    if em.wants("TV-SCN-003"):
        em_scn_003(em, doc, load(em, CFG))
    base = base_file(em, doc)
    if em.wants("TV-SCN-004"):
        em_scn_004(em, doc, load(em, MISC), load(em, MIXGEN), base)
    if em.wants("TV-SCN-005"):
        em_scn_005(em, doc, load(em, MISC))
    if em.wants("TV-SCN-006"):
        em_scn_006(em, doc, load(em, MISC))
    if em.wants("TV-SCN-007"):
        em_scn_007(em, doc)
    if em.wants("TV-SCN-008"):
        em_scn_008(em, doc, load(em, CUE))
    if em.wants("TV-SCN-009"):
        em_scn_009(em, doc, load(em, MIXGEN), base)
    if em.wants("TV-SCN-010"):
        em_scn_010(em, doc, load(em, MIXGEN), base)
    if em.wants("TV-SCN-011"):
        em_scn_011(em, doc, load(em, ARC), base)
    if em.wants("TV-SCN-012"):
        em_scn_012(em, doc, load(em, VALIDATE))
    if em.wants("TV-SCN-015"):
        em_scn_015(em, doc, load(em, MIXGEN), base)
    if em.wants("TV-SCN-016"):
        em_scn_016(em, doc)
    if em.wants("TV-SCN-017"):
        em_scn_017(em, doc)
    if em.wants("TV-SCN-018"):
        em_scn_018(em, doc)
    em.finish()


if __name__ == "__main__":
    main()
