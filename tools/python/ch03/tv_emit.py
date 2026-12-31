# SPDX-License-Identifier: MIT
"""tv_emit.py -- CH03 test vectors TV-EXE-001 .. TV-EXE-016 as tests/vectors/<TV ID>.toml (CH14 14.1.6).

The inputs select the reference calculations below. The time conversions use exact
rational arithmetic for rounding ties away from zero.

Run from the tree root:  python -I tools/python/ch03/tv_emit.py [--only TV-EXE-001,...]

Key names (input -> expected), per TV:
  TV-EXE-001  op="derive": master, run, purpose, entity, index -> key, x, u01_first
              op="mix64":  z -> y
  TV-EXE-002  master, run, purpose, entity, index -> key, x
  TV-EXE-003  master, run, purpose, entity, index, call, count [, lo, hi, shape, p, n, m] -> values, draws
              boundary rows: key (the stream's initial state), call, count, lo, hi -> values, draws
  TV-EXE-004  insert_t_us, insert_kind, insert_target -> t_us, cls, rank, target, seq, kind
  TV-EXE-005  t_end_us, t_dwell_us, run_until_us (fixed scenario of CH03 3.3.7) -> t_us, action, key
  TV-EXE-006  op="sha256": text, repeat -> sha256
              op="framing": target_id, t_us, p_m, v_mps -> truth_len, truth_stream, h_truth, h_timeline, h_meas,
                            h_track, h_eval, h_result, h_result16
              op="negzero":  target_id, t_us, p_m, v_mps, p_m_neg, v_mps_neg -> same_bytes
  TV-EXE-007  op="sec": t_us -> t_s ; op="us": x_s -> prod, rounded, accepted ; op="grid": t, t0, h -> ceil, floor
  TV-EXE-008  pfa, k -> eta
  TV-EXE-009  fluct, m, k, pfa, snr_db -> pd
  TV-EXE-010  fluct, m, k, pfa, snr_db -> n_tr, pd
  TV-EXE-011  q_per_s, dt_s -> row0 [, s]
  TV-EXE-012  s_mat, nu -> l_mat, s_inv_nu, nis, ln_det_s
  TV-EXE-013  f, a, b, tol -> x, evaluations
  TV-EXE-014  c -> row_to_col
  TV-EXE-015  x -> sqrt_x
  TV-EXE-016  master, run, purpose, entity, index, call, part, n [, lo, hi, shape, p, trials], mu, sigma2,
              mu4, ks -> z_mean, z_var, moments_pass [, sqrtn_d, ks_pass]
"""
import ast
import contextlib
import fractions
import io
import json
import math
import os
import re
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "vv"))
import tvlib  # noqa: E402
from tvlib import U64, exact, tol  # noqa: E402

GEN = "tools/python/ch03/"


def hexu(s):
    return U64(int(s, 16))


def em_001_002(em, rng):
    tv = em.tv("TV-EXE-001", "Key derivation and raw SplitMix64 outputs", ["INF-RNG-v1"], "CLOSED-FORM", "D",
               GEN + "tv_rng.py")
    for r in rng["TV-EXE-001"]:
        m, run, p, e, j = r["in"]
        u = float(r["u01_first"])
        if u.hex() != r["u01_first_hex"]:
            raise tvlib.TvError("tv_rng.json u01_first and its hex disagree")
        x = [hexu(v) for v in r["out"]]
        tv.case("(%d, %d, %d, %d, %d)" % (m, run, p, e, j),
                    {"op": "derive", "master": U64(m), "run": U64(run), "purpose": p, "entity": U64(e),
                     "index": U64(j)},
                    {"key": hexu(r["key"]), "x": x, "u01_first": u}, exact())
    gamma = U64(0x9E3779B97F4A7C15)  # CH03 EQ-03-013 increment, input of the third reference value
    for z, key in [(U64(0), "mix64_0"), (U64(1), "mix64_1"), (gamma, "mix64_gamma")]:
        y = hexu(rng[key])
        tv.case("mix64(0x%016x)" % z, {"op": "mix64", "z": z}, {"y": y}, exact())
    if rng["splitmix_seed0_first"] != rng["mix64_gamma"]:
        raise tvlib.TvError("tv_rng.json: first output of state 0 differs from mix64(gamma)")
    em.emit(tv)

    tv = em.tv("TV-EXE-002", "Stream keys of every purpose code", ["INF-RNG-v1"], "CLOSED-FORM", "D",
               GEN + "tv_rng.py")
    t2 = rng["TV-EXE-002"]
    master = hexu(t2["master"])
    for r in t2["rows"]:
        x = [hexu(r["out0"]), hexu(r["out1"])]
        tv.case(r["name"], {"master": master, "run": hexu(r["run"]), "purpose": r["purpose"],
                                "entity": U64(r["entity"]), "index": U64(r["index"])},
                    {"key": hexu(r["key"]), "x": x}, exact())
    em.emit(tv)


def em_003(em, rng, ref):
    tv = em.tv("TV-EXE-003", "Distribution transforms of INF-RNG-v1", ["INF-RNG-v1"], "CLOSED-FORM", "D",
               GEN + "tv_rng.py")
    res = rng["TV-EXE-003"]
    exact_real = exact()
    s13 = ref.Stream(ref.derive_key(1, 0, 99, 0, 13))   # row 13: tv_rng.py Stream.uniform on the CH03 inputs
    row13 = [s13.uniform(-2.0, 3.0) for _ in range(4)]
    approx = {"values": tol(rel=1e-14, basis="APPROX-FN"), "draws": exact()}  # CH03 3.5.6: log, cos, pow
    flt = lambda key: [float(v) for v in res[key]]  # noqa: E731
    # (j, call, count, parameters, values, tolerance, generator draw key or None)
    spec = [
        (0, "uniform01", 4, {}, [float.fromhex(h) for h in res["uniform01"]], exact_real, None),
        (1, "uniform_int", 8, {"lo": -3, "hi": 5}, res["uniform_int_-3_5"], exact(), "uniform_int_draws"),
        (2, "uniform_int", 4, {"lo": -(1 << 62), "hi": 1 << 62}, res["uniform_int_-2^62_2^62"], exact(),
         "uniform_int_big_draws"),
        (3, "normal", 4, {}, flt("normal"), approx, "normal_draws"),
        (4, "exponential", 4, {}, flt("exponential"), approx, None),
        (5, "gamma", 4, {"shape": 2.0}, flt("gamma2"), approx, "gamma2_draws"),
        (6, "gamma", 4, {"shape": 0.5}, flt("gamma0.5"), approx, "gamma0.5_draws"),
        (8, "phase", 2, {}, flt("phase"), exact_real, None),
        (9, "binomial", 4, {"n": 445, "p": 0.01}, res["binomial_445_0.01"], exact(), "binomial_draws"),
        (10, "choose_sorted", 1, {"n": 69, "m": 3}, res["choose_sorted_69_3"], exact(), "choose_draws"),
        (11, "complex_normal", 1, {}, flt("complex_normal"), approx, None),
        (13, "uniform", 4, {"lo": -2.0, "hi": 3.0}, row13, exact_real, None),
    ]
    if [float.fromhex(h) for h in res["uniform01"]] != [float(v) for v in res["uniform01_dec"]]:
        raise tvlib.TvError("tv_rng.json uniform01 hex and decimal disagree")
    for j, call, count, par, values, t, dkey in spec:
        if dkey is not None:
            draws = res[dkey]
        else:
            s = ref.Stream(ref.derive_key(1, 0, 99, 0, j))
            fn = {"uniform01": s.uniform01, "exponential": s.exponential, "phase": s.phase,
                  "complex_normal": s.complex_normal, "uniform": lambda: s.uniform(par["lo"], par["hi"])}[call]
            for _ in range(count):
                fn()
            draws = s.draws
        inp = {"master": U64(1), "run": U64(0), "purpose": 99, "entity": U64(0), "index": U64(j), "call": call,
               "count": count}
        inp.update(par)
        tv.case("j=%d %s" % (j, call), inp, {"values": values, "draws": draws}, t)
    # Each key is the stream state before the boundary draw.
    for lo, hi, key in [
        (0, 2, U64(0x61c8864680b583eb)),
        (0, 2, U64(0xf8364607e9c949bd)),
        (-3, 5, U64(0x9cd9f015db4e58b7)),
        (-3, 5, U64(0xf4077b0dbebc73c0)),
        (0, 5, U64(0x8692f6950ca2a279)),
        (0, 5, U64(0xbb7f855425049b55)),
        (1, 6, U64(0x8692f6950ca2a279)),
        (1, 6, U64(0xbb7f855425049b55)),
        (-4611686018427387904, 4611686018427387904, U64(0xea81f8e8c877763a)),
        (-4611686018427387904, 4611686018427387904, U64(0x0d4f88b4067761bd)),
    ]:
        s = ref.Stream(key)
        result = s.uniform_int(lo, hi)
        tv.case("boundary uniform_int(%d, %d) key %016x" % (lo, hi, key),
                {"key": key, "call": "uniform_int", "count": 1, "lo": lo, "hi": hi},
                {"values": [result], "draws": s.draws}, exact())
    em.emit(tv)


def em_016(em, folder):
    with open(os.path.join(folder, "tv_exe_016.json"), encoding="utf-8") as f:
        rec = json.load(f)
    tv = em.tv("TV-EXE-016", "Moments and Kolmogorov-Smirnov checks of the distribution transforms",
               ["INF-RNG-v1"], "CLOSED-FORM", "D", GEN + "tv_rng.py")
    calls = {1: ("uniform01", {}), 2: ("uniform", {"lo": -2.0, "hi": 3.0}), 3: ("uniform_int", {"lo": -3, "hi": 5}),
             4: ("normal", {}), 5: ("complex_normal", {}), 6: ("exponential", {}), 7: ("gamma", {"shape": 2.0}),
             8: ("gamma", {"shape": 0.5}), 10: ("phase", {}), 11: ("binomial", {"trials": 445, "p": 0.01})}
    # Mean, variance, fourth central moment and applicability of the KS check.
    moments = {
        1: (0.5, 1/12, 1/80, True),
        2: (0.5, 25/12, 625/80, True),
        3: (1.0, 20/3, 236/3, False),
        4: (0.0, 1.0, 3.0, True),
        5: (0.0, 0.5, 0.75, True),
        6: (1.0, 1.0, 9.0, True),
        7: (2.0, 2.0, 24.0, True),
        8: (0.5, 0.5, 3.75, True),
        10: (math.pi, math.pi**2 / 3, math.pi**4 / 5, True),
        11: (4.45, 4.4055, 62.369104050000004, False),
    }
    for r in rec:
        d = r["d"]
        if d not in calls:  # tv_rng.py also records rows d = 9 and 12, which CH03 3.5.7 does not list
            continue
        call, par = calls[d]
        mu, s2, mu4, ks = moments[d]
        n = 1000000
        if (abs(r["mean"] - r["z_mean"] * (s2 / n) ** 0.5 - mu) > 1e-12
                or abs(r["var"] - r["z_var"] * ((mu4 - s2 * s2) / n) ** 0.5 - s2) > 1e-12):
            raise tvlib.TvError("TV-EXE-016 d=%d: CH03 moments differ from those of tv_rng.py" % d)
        part = r["call"].split()[-1] if call == "complex_normal" else ""
        inp = {"master": U64(1), "run": U64(0), "purpose": 99, "entity": U64(100 + d), "index": U64(0),
               "call": call, "part": part, "n": 1000000, "mu": mu, "sigma2": s2, "mu4": mu4, "ks": ks}
        inp.update(par)
        # The record statistics depend on the summation order (tv_rng.py sums pairwise with NumPy): sequential
        # summation of n terms errs by at most (n - 1) u relative to the sum of magnitudes, about 1e-7 in z here;
        # NUMERICAL basis = 10 times that bound. The decisions of REQ-EXE-015 are exact.
        stat_tol = tol(abs=1e-6, basis="NUMERICAL")
        exp = {"z_mean": r["z_mean"], "z_var": r["z_var"], "moments_pass": bool(r["pass_moments"])}
        t = {"z_mean": stat_tol, "z_var": stat_tol, "moments_pass": exact()}
        if ks:
            exp["sqrtn_d"] = r["sqrtn_D"]
            exp["ks_pass"] = bool(r["pass_ks"])
            t["sqrtn_d"] = stat_tol
            t["ks_pass"] = exact()
        tv.case("d=%d %s" % (d, r["call"]), inp, exp, t)
    em.emit(tv)


def em_004_005(em):
    text, _ = em.run(GEN + "tv_eventq.py")
    lines = text.split("\n")
    i = lines.index("TV-EXE-004")
    rows = []
    for ln in lines[i + 1:]:
        m = re.match(r"^(\d+) (\(.*\))$", ln)
        if not m:
            break
        rows.append(ast.literal_eval(m.group(2)))  # (t, class, rank, target, name, seq)
    tv = em.tv("TV-EXE-004", "Static processing order of the event queue", ["INF-EVENTQ-v1"], "CLOSED-FORM", "D",
               GEN + "tv_eventq.py")
    ins = sorted(rows, key=lambda r: r[5])  # insertion i received seq i (CH03 3.3.6)
    tv.case("14 events", {"insert_t_us": [r[0] for r in ins], "insert_kind": [r[4] for r in ins],
                          "insert_target": [r[3] for r in ins]},
            {"t_us": [r[0] for r in rows], "cls": [r[1] for r in rows], "rank": [r[2] for r in rows],
             "target": [r[3] for r in rows], "seq": [r[5] for r in rows], "kind": [r[4] for r in rows]}, exact())
    em.emit(tv)

    i = lines.index("TV-EXE-005")
    log = []
    for ln in lines[i + 1:]:
        m = re.match(r"^\d+ (\d+) (\S+) (\S+)", ln)
        if not m:
            break
        log.append((int(m.group(1)), m.group(2), m.group(3)))
    left = ast.literal_eval(next(ln for ln in lines if ln.startswith("left in queue")).split(":", 1)[1].strip())
    steps = ast.literal_eval(next(ln for ln in lines if ln.startswith("steps per instant")).split(":", 1)[1].strip())
    tv = em.tv("TV-EXE-005", "One-instant processing loop, dispatch and idle hook", ["INF-EVENTQ-v1"],
               "CLOSED-FORM", "D", GEN + "tv_eventq.py")
    # The scenario (initial queue, handler rules) is the fixed one of CH03 3.3.7; the binding implements it.
    # The queue left after 1 011 000 us and the per-instant step counts are not compared (CH03 3.3.7 notes).
    if not left or not steps:
        raise tvlib.TvError("TV-EXE-005: generator output incomplete")
    tv.case("CH03 3.3.7 scenario", {"t_end_us": 2000000, "t_dwell_us": 1000, "run_until_us": 1011000},
            {"t_us": [r[0] for r in log], "action": [r[1] for r in log], "key": [r[2] for r in log]}, exact())
    em.emit(tv)


def em_006(em):
    out = em.run_json(GEN + "tv_hash.py")
    tv = em.tv("TV-EXE-006", "SHA-256 and the record framing of INF-HASH-v2", ["INF-HASH-v2"], "CLOSED-FORM", "D",
               GEN + "tv_hash.py")
    messages = [
        ("empty", "", 1, "sha256_empty"), ("abc", "abc", 1, "sha256_abc"),
        ("448 bit", "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 1, "sha256_448bit"),
        ("a x 10^6", "a", 1000000, "sha256_million_a"),
        ("x x 55", "x", 55, None), ("x x 56", "x", 56, None), ("x x 64", "x", 64, None)]
    for name, text, rep, key in messages:
        h = out[key] if key is not None else quiet_import(em, GEN + "tv_hash.py").sha((text * rep).encode("ascii"))
        tv.case(name, {"op": "sha256", "text": text, "repeat": rep}, {"sha256": h}, exact())
    fr = out["framing"]
    # The two illustrative truth records of CH03 3.8.4 (inputs; tv_hash.py keeps them in its code).
    recs = {"target_id": [0, 1], "t_us": [0, 50000],
            "p_m": [[1000.0, -2000.5, 3000.25], [0.1, 0.2, 0.3]],
            "v_mps": [[-150.0, 0.0, -0.0], [1e-300, -1e300, 5e-324]]}
    exp = {"truth_len": fr["truth_stream_len"], "truth_stream": fr["truth_stream_bytes_hex"],
           "h_truth": fr["H_truth"], "h_timeline": fr["H_timeline_empty"], "h_meas": fr["H_meas_empty"],
           "h_track": fr["H_track_empty"], "h_eval": fr["H_eval_empty"], "h_result": fr["result_hash"],
           "h_result16": fr["result_hash_16"]}
    tv.case("framing", dict({"op": "framing"}, **recs), exp, exact())
    tv.case("-0.0 encodes as +0.0", {"op": "negzero", "target_id": 0, "t_us": 0, "p_m": [0.0, 0.0, 0.0], "v_mps": [0.0, 0.0, 0.0],
                                     "p_m_neg": [-0.0, -0.0, -0.0], "v_mps_neg": [-0.0, 0.0, -0.0]},
            {"same_bytes": bool(out["negzero_same"])}, exact())
    em.emit(tv)


def em_007(em):
    t = em.run_json(GEN + "tv_time.py")
    g = em.run_json(GEN + "tv_misc.py")
    tv = em.tv("TV-EXE-007", "Time conversion and the integer grid", ["INF-TIME-v1"], "CLOSED-FORM", "D",
               GEN + "tv_time.py")
    for tus in (1, 3, 1000, 50000, 100000, 123456789, 180000000, (1 << 51) - 1):
        r = t["examples_us_to_s"][str(tus)]
        ts = float.fromhex(r["div"])
        tv.case("sec(%d)" % tus, {"op": "sec", "t_us": tus}, {"t_s": ts}, exact())
    seconds = (0.1, 0.25, 1e-6, 5e-7, 1.5e-6, 2.5e-6, -2.5e-6, 1.0000005,
               6638003586.689139, 5392659153.427057, 4611686018427.387, 4611686018427.388)
    for i, xs in enumerate(seconds):
        if i < 8:   # tv_time.py examples_s_to_us
            r = t["examples_s_to_us"][repr(xs)]
            prod, rounded = float.fromhex(r["prod_hex"]), r["llround"]
        else:       # final four rows (CH03 3.11.1): EQ-03-004, y = fl(x 10^6), llround exact (ties away from 0)
            prod = xs * 1e6
            rounded = llround_exact(prod)
        accepted = -0.5 < prod < 2.0 ** 62   # the test of to_us (CH03 3.1.2)
        tv.case("us(%r)" % xs, {"op": "us", "x_s": xs}, {"prod": prod, "rounded": rounded,
                                                        "accepted": accepted}, exact())
    grid = {(r["t"], r["t0"], r["h"]): r for r in g["grid"]}
    points = [(0, 0), (1, 0), (50000, 0), (1234567, 0), (1234567, 3000), (2999, 3000),
              (-1, 0), (-50001, 0), (10, -50000)]
    for i, (a, t0) in enumerate(points):
        h = 50000
        if i < 6:   # tv_misc.py grid
            r = grid[(a, t0, h)]
            ceil_v, floor_v = r["ceil"], r["floor"]
        else:       # final three rows (CH03 3.11.1): tv_misc.py grid_ceil / grid_floor on the CH03 inputs
            misc = quiet_import(em, GEN + "tv_misc.py")
            ceil_v, floor_v = misc.grid_ceil(a, t0, h), misc.grid_floor(a, t0, h)
        tv.case("grid(%d, %d, %d)" % (a, t0, h), {"op": "grid", "t": a, "t0": t0, "h": h},
                {"ceil": ceil_v, "floor": floor_v}, exact())
    em.emit(tv)


def llround_exact(y):
    """C llround of a binary64: the nearest integer, ties away from zero, in exact rational arithmetic."""
    q = abs(fractions.Fraction(y))
    n = math.floor(q + fractions.Fraction(1, 2))
    return n if y >= 0 else -n


_IMPORTED = {}


def quiet_import(em, rel):
    """Import a generator once, with the JSON it prints at import discarded."""
    if rel not in _IMPORTED:
        with contextlib.redirect_stdout(io.StringIO()):
            _IMPORTED[rel] = tvlib.import_script(em.root, rel)
    return _IMPORTED[rel]


def em_008_013(em):
    _, folder = em.run(GEN + "tv_num.py", ["--out", "{out}"])
    with open(os.path.join(folder, "tv_num.json"), encoding="utf-8") as f:
        num = json.load(f)
    text = em.run(GEN + "tv_num.py", ["--out", "{out}"])[0]

    tv = em.tv("TV-EXE-008", "Threshold eta_k by N4 (Q inverse)", ["INF-NUM-v1"], "CLOSED-FORM", "D",
               GEN + "tv_num.py")
    ks = list(range(1, 6))
    pfa_keys = {float(p): p for p in num["eta"]}
    for pfa in (1e-4, 1e-5, 1e-6, 1e-8, 1e-12):
        e = num["eta"][pfa_keys[pfa]]
        eta = [float(e[str(k)]["eta"]) for k in ks]
        tv.case("Pfa=%g" % pfa, {"pfa": pfa, "k": ks}, {"eta": eta}, tol(rel=4e-16, basis="APPROX-FN"))
    em.emit(tv)

    tv = em.tv("TV-EXE-009", "NCI detection probability by N5", ["INF-NUM-v1"], "CLOSED-FORM", "D",
               GEN + "tv_num.py")
    kinds = {"SW0": ("SW0", 1), "SW1": ("SCAN", 1), "SW3": ("SCAN", 2), "SW2": ("PULSE", 1), "SW4": ("PULSE", 2)}
    pd = {(r["kind"], r["m"], r["k"], r["snr_db_per_dwell"]): float(r["pd_series"]) for r in num["pd_series"]}
    for label, (kind, m) in kinds.items():
        for k in {"SW2": (5,), "SW4": (2, 5)}.get(label, (1, 2, 5)):
            vals = [pd[(kind, m, k, 10.0)], pd[(kind, m, k, 20.0)]]
            tv.case("%s k=%d" % (label, k), {"fluct": kind, "m": m, "k": k, "pfa": 1e-6, "snr_db": [10.0, 20.0]},
                    {"pd": vals}, tol(abs=1e-13, basis="NUMERICAL"))
    em.emit(tv)

    tv = em.tv("TV-EXE-011", "Matrix exponential of CTMC generators by N3", ["INF-NUM-v1"], "ORACLE", "D",
               GEN + "tv_num.py")
    exact_rows = [ln for ln in text.split("\n") if "row0 exact-rounded" in ln]
    with open(os.path.join(folder, "tv_num.json"), encoding="utf-8") as f:
        expm = json.load(f)["expm"]
    two_mode = em.run_json(GEN + "tv_ctmc.py")["ctmc2"]
    qs = [[[-r["q12"], r["q12"]], [r["q21"], -r["q21"]]] for r in two_mode[:3]] + [e["Q"] for e in expm[2:]]
    dts = [r["dt_s"] for r in two_mode[:3]] + [e["dt"] for e in expm[2:]]
    if len(qs) != len(exact_rows):
        raise tvlib.TvError("TV-EXE-011: %d generator matrices, %d exact rows" % (len(qs), len(exact_rows)))
    for ln, q, dt in zip(exact_rows, qs, dts, strict=True):
        m = re.match(r"^n=(\d) dt=(\S+) s=(\S+) row0 exact-rounded (\[[^\]]*\])", ln)
        n, s = int(m.group(1)), m.group(3)
        if n != len(q) or float(m.group(2)) != dt:
            raise tvlib.TvError("TV-EXE-011: generator rows out of order")
        row0 = [float(v) for v in ast.literal_eval(m.group(4))]
        exp = {"row0": row0}
        t = {"row0": tol(abs=1e-15, basis="NUMERICAL")}
        if s != "-":
            exp["s"] = int(s)
            t["s"] = exact()
        tv.case("n=%d dt=%g" % (n, dt), {"q_per_s": q, "dt_s": dt}, exp, t)
    em.emit(tv)

    ch = num["chol"]
    tv = em.tv("TV-EXE-012", "Cholesky factor, NIS and ln det S by N1", ["INF-NUM-v1"], "CLOSED-FORM", "D",
               GEN + "tv_num.py")
    lmat = [[float.fromhex(h) for h in r] for r in ch["L"]]
    xs = [float.fromhex(h) for h in ch["x_hex"]]
    nis = float.fromhex(ch["nis_hex"])
    tv.case("CH03 3.10.6 S, nu", {"s_mat": ch["S"], "nu": ch["nu"]},
            {"l_mat": lmat, "s_inv_nu": xs, "nis": nis, "ln_det_s": float(ch["logdet"])},
            {"l_mat": exact(), "s_inv_nu": exact(), "nis": exact(), "ln_det_s": tol(rel=1e-15, basis="APPROX-FN")})
    em.emit(tv)

    fm = num["fmin"]
    tv = em.tv("TV-EXE-013", "Bounded minimisation fmin by N6", ["INF-NUM-v1"], "CLOSED-FORM", "D",
               GEN + "tv_num.py")
    for f, a, b, key in [("QUARTIC_PLUS_X", 0.0, 4.0, "f1"), ("COS_PLUS_TENTH_X", 2.0, 5.0, "f2")]:
        x = float(fm[key + "_xmin"])
        tv.case(f, {"f": f, "a": a, "b": b, "tol": 1e-10}, {"x": x, "evaluations": fm[key + "_nf"]},
                {"x": tol(abs=1e-12, basis="NUMERICAL"), "evaluations": exact()})
    em.emit(tv)


def em_010(em):
    out = em.run_json(GEN + "tv_blairor.py")
    tv = em.tv("TV-EXE-010", "BLAIR-OR detection probability and N_tr by N5", ["INF-NUM-v1"], "CLOSED-FORM", "D",
               GEN + "tv_blairor.py")
    by = {(r["m"], r["k"], r["snr_db"]): r for r in out["tv"]}
    for label, m, k in [("SW1(scan)", 1, 2), ("SW1(scan)", 1, 5), ("SW3(scan)", 2, 2), ("SW3(scan)", 2, 5)]:
        r10, r20 = by[(m, k, 10.0)], by[(m, k, 20.0)]
        if r10["nD"] != r20["nD"] or r10["pfa"] != 1e-6:
            raise tvlib.TvError("TV-EXE-010: N_tr or Pfa differs between the SNR points")
        vals = [float(r10["pd_series"]), float(r20["pd_series"])]
        tv.case("%s k=%d" % (label, k), {"fluct": "SCAN", "m": m, "k": k, "pfa": 1e-6, "snr_db": [10.0, 20.0]},
                {"n_tr": r10["nD"], "pd": vals}, {"n_tr": exact(), "pd": tol(abs=1e-13, basis="NUMERICAL")})
    em.emit(tv)


def em_014(em):
    out = em.run_json(GEN + "tv_misc.py")
    tv = em.tv("TV-EXE-014", "Minimum-cost assignment by N10 Munkres", ["INF-NUM-v1"], "CLOSED-FORM", "D",
               GEN + "tv_misc.py")
    for i, r in enumerate(out["munkres_tv"]):
        tv.case("matrix %d (%dx%d)" % (i + 1, len(r["C"]), len(r["C"])), {"c": r["C"]},
                {"row_to_col": r["assign_row_to_col"]}, exact())
    em.emit(tv)


def em_015(em):
    out = em.run_json(GEN + "tv_sqrt.py")
    tv = em.tv("TV-EXE-015", "Correct rounding of std::sqrt", ["INF-NUM-v1"], "CLOSED-FORM", "D",
               GEN + "tv_sqrt.py")
    by = {float.fromhex(r["x_hex"]): r for r in out["tv"]}
    for x in (2.0, 0.1, 1234.5678, 5e-324, sys.float_info.max, 0.9999999999999999):
        r = by[x]
        y = float.fromhex(r["sqrt_hex"])
        tv.case("sqrt(%s)" % r["x_hex"], {"x": x}, {"sqrt_x": y}, exact())
    em.emit(tv)


def main():
    em = tvlib.Emitter("ch03")
    if any(em.wants("TV-EXE-%03d" % i) for i in (1, 2, 3, 16)):
        _, folder = em.run(GEN + "tv_rng.py", ["--out", "{out}"])
        with open(os.path.join(folder, "tv_rng.json"), encoding="utf-8") as f:
            rng = json.load(f)
        ref = tvlib.import_script(em.root, GEN + "tv_rng.py")
        if em.wants("TV-EXE-001") or em.wants("TV-EXE-002"):
            em_001_002(em, rng)
        if em.wants("TV-EXE-003"):
            em_003(em, rng, ref)
        if em.wants("TV-EXE-016"):
            em_016(em, folder)
    if em.wants("TV-EXE-004") or em.wants("TV-EXE-005"):
        em_004_005(em)
    if em.wants("TV-EXE-006"):
        em_006(em)
    if em.wants("TV-EXE-007"):
        em_007(em)
    if any(em.wants("TV-EXE-%03d" % i) for i in (8, 9, 11, 12, 13)):
        em_008_013(em)
    if em.wants("TV-EXE-010"):
        em_010(em)
    if em.wants("TV-EXE-014"):
        em_014(em)
    if em.wants("TV-EXE-015"):
        em_015(em)
    em.finish()


if __name__ == "__main__":
    main()
