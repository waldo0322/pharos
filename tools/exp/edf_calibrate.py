# SPDX-License-Identifier: MIT
"""EXP-CAL: shared static period tables (CH15 15.3.4, INF-EDFCAL-v1).

Usage (standard library only, Python 3.11 or later; run from any folder):
  python -I -B tools/exp/edf_calibrate.py <edfcal.toml> --out <DIR>

Reads the calibration settings (`[edfcal]`, `[[edfcal.table]]`) and, for every table entry in file order, resolves the
entry's world from registry defaults, presets in meta.presets order, the scenario and the entry's `set` overrides
(CH10 INF-CONFIG-v1, merge stage S2). A resolved scenario skips preset lookup and uses BLAIR if the dwell rule
remains unspecified after the overrides.
The period uses broadside sum-channel power and detection probability. The monopulse angle conversion is never read.
No simulation is run. For each class of the entry it derives, per range band, the design range (EQ-15-038), the
design SNR and the look-detection probability (EQ-15-039, INF-NUM-v1 N5) and the band period (EQ-15-040), and writes
  <DIR>/<file>                                     the table preset (CH15 15.3.4, table-file format)
  <DIR>/results/EXP-CAL/calibration_<name>.csv     one row per class and band
  <DIR>/results/EXP-CAL/calibration_<name>.json    provenance of the table
`file` and `world_scenario` are relative to the repository root, the tree that holds this tool; `world_scenario` is a
relative path of the host platform naming a file inside that tree. Registry defaults come from that tree's
schemas/config.schema.toml. Every output is computed and checked before the first file is written, so an error writes
nothing.

The world is resolved only as far as EQ-15-038 - EQ-15-040 need it: the merge of the layers and class inheritance of
the declared dwell count. The tool computes only for a world the simulator accepts in the values it reads. Every `set`
entry and every value taken from the world (a layer's declaration or a registry default) passes the S1 rules of its
schema element (CH10 10.1.1, 10.1.7: type, enum, range, length, pattern; CH10 10.1.3: paths and selectors) and the S2
rules that concern it: the [models] variants (CFG_MODEL_ID), the three fixed columns of the waveform table
radar.waveform.dr_m, n_sub and tau_e_s (CH10 10.1.7, CH06 6.3), class inheritance (CH10 10.2.5), X1 for every used
class, X27, X29 and X30 (CH10 10.5.2a), presets without targets (CH10 10.1.4), the search grid of radar.dwell_time_us
(CFG_SEARCH_GRID, CH08 8.3.2 and 8.8.1) and the combination rules
2 and 17 of the fluctuation and look-combination variants (CFG_COMBINATION, CH10 10.5.2). A world that breaks one of
them is refused with EDFCAL_FILE, the CH10 rule token in the text. The other S1 - S3 rules of the world files are the
simulator's (pharos.exe --validate); the world scenarios are standard files that pass them.

Exit codes: 0 done; 2 E-CFG (EDFCAL_FILE, EDFCAL_GRID; CH15 15.1.12); 1 E-NUM (a series or an iteration beyond its
INF-NUM-v1 limit, or an EQ-15-039 value that is not a positive finite binary64 number; CH03 3.10) or an output that
cannot be written.
"""
import argparse
import copy
import hashlib
import math
import pathlib
import re
import shutil
import subprocess
import sys
import tomllib

sys.dont_write_bytecode = True

REPO_ROOT = pathlib.Path(__file__).resolve().parents[2]
SCHEMA_REL = "schemas/config.schema.toml"
RECORD_DIR = "results/EXP-CAL"

EDFCAL_FILE = "EDFCAL_FILE"
EDFCAL_GRID = "EDFCAL_GRID"

# Constants of the specification (binary64 values as the C++ constants of src/core/constants.hpp).
PI = math.pi                                                # pi_d (CH04 4.1.1)
HALF_PI = 0.5 * PI                                          # exact
KAPPA = 0.25 * PI                                           # pi/4, BLAIR-PI (EQ-06-017), exact
K_D2R = PI / 180.0                                          # EQ-04-012
C_MPS = 299792458.0                                         # const.c_mps (INF-CONST-v1)
OMEGA0_PUBLISHED = float.fromhex("0x1.7ccb513534a81p+85")   # MDL-RAD-LINK-v1 PUBLISHED, 10^25.76 (CH06 6.2)
K0_JPK = 1.38e-23                                           # radar.k0_jpk, source table 2.1 (CH06 6.2)
FOUR_PI_CUBED = 1984.4                                      # radar.four_pi_cubed_lin, source table 2.1 (CH06 6.2)
AF_ZERO = 1e-9                                              # |psi_2| below it: array factor 1 (CH06 6.4.2)
CS_BROADSIDE = 1.0                                          # c_s(0) (EQ-06-028, EQ-15-039)
LINK_INPUTS = ("radar.pt_w", "radar.gain_lin", "radar.wavelength_m", "radar.prop_factor_lin",
               "radar.loss_tot_lin", "radar.t0_k", "radar.noise_figure_lin")

DELTA_T_US = 10000                                          # delta_T (EQ-15-040)
TARGET_PERIOD_MAX_US = 10000000                             # target_period_us upper bound (CH15 15.3.4)
DEFAULT_BAND_EDGES_M = (0.0, 20000.0, 40000.0, 60000.0, 80000.0, 100000.0, 120000.0)
BAND_COUNT_MAX = 16
DESIGN_RCS_MAX_M2 = 1000.0

ETA_REL_TOL = 1e-14                                         # num.eta.rel_tol (CH03 3.10)
ETA_MAX_ITER = 100                                          # num.eta.max_iter
ETA_BRACKET_STEPS = 1000                                    # bracket search limit of eta (CH03 3.10.4)
P_TERM_TOL = 1e-17                                          # term test of P(m, x) (CH03 3.10.4)
SERIES_TAIL_TOL = 1e-17                                     # num.series.tail_tol
SERIES_MAX_TERMS = 100000                                   # num.series.max_terms
SW0_X_MAX = 700.0                                           # SW0 cut (CH03 3.10.5)
BLAIR_OR_N1_TOL = 1e-20                                     # N_1 of the BLAIR-OR scan table (CH03 3.10.5)
BLAIR_OR_NTR_TOL = 1e-17                                    # N_tr of the BLAIR-OR scan table

FLUCTUATION = {"SW0": (0, ""), "SW1": (1, "scan"), "SW3": (2, "scan"), "SW2": (1, "pulse"), "SW4": (2, "pulse")}

SETTINGS_KEYS = ("band_edges_m", "table")
ENTRY_KEYS = ("file", "world_scenario", "set", "classes", "design_rcs_m2", "target_period_us")
ENTRY_REQUIRED = ("file", "world_scenario", "classes", "design_rcs_m2", "target_period_us")
FILE_RE = re.compile(r"presets/std_edf_cal_([a-z0-9_]+)\.toml")
CLASS_RE = re.compile(r"[a-z][a-z0-9_]{0,31}")
SEGMENT_RE = re.compile(r"([A-Za-z0-9_-]+)(?:\[([A-Za-z][A-Za-z0-9_-]{0,31})\])?")
SELECTABLE = ("target", "target_group")
INT64_MIN, INT64_MAX = -(1 << 63), (1 << 63) - 1
FLOAT_INT_MAX = 1 << 53
INT_TEXT_RE = re.compile(r"[+-]?[0-9]+")
LEN_RE = re.compile(r"([0-9]+)-([0-9]+)")
UNRANGED_TYPES = ("breakpoints", "macro-list", "turn-list")
NO_DUPLICATES = ("meta.presets", "radar_control.policy_may_change")     # CH10 10.2.2, CH08 8.6.3
# The fixed columns of the CH06 6.3 waveform table: an element other than the registry value is CFG_RANGE (CH10 10.1.7).
FIXED_WAVEFORM_KEYS = ("radar.waveform.dr_m", "radar.waveform.n_sub", "radar.waveform.tau_e_s")
PULSE_FLUCTUATION = ("SW2", "SW4")                          # pulse-to-pulse fluctuation (CH05 5.8.2)
ALG_ID_RE = re.compile(r"ALG-([A-Z][A-Z0-9]*(?:-[A-Z0-9]+)*)-v[1-9][0-9]{0,17}")

TABLE_TITLE = "Shared static period table: table {name}"
TABLE_DESCRIPTION = "Calibration record: " + RECORD_DIR + "/calibration_{name}.json"
TABLE_KEYS = ("band_edges_m", "period_us", "k")
PERIOD_RANGE_US = (100000, 10000000)                        # CH09 9.2.3
TABLE_K_RANGE = (1, 5)                                      # CH09 9.2.3
CSV_COLUMNS = ("class", "band", "lower_edge_m", "far_edge_m", "snr_db", "p_look", "T_us", "k")


class CfgError(Exception):
    """E-CFG of the tool, with its rule token (CH15 15.1.12)."""

    def __init__(self, token, text):
        super().__init__("%s %s" % (token, text))
        self.token = token


class NumError(Exception):
    """E-NUM: a series or an iteration beyond its INF-NUM-v1 limit."""


# ------------------------------------------------------------------------------------------------ numeric text

def num_text(x):
    """CSV and JSON text of a finite binary64 value (CH12 EQ-12-001)."""
    if not math.isfinite(x):
        raise NumError("NONFINITE value %r cannot be written" % x)
    if x == 0.0:
        return "0"
    mant, _, exp = repr(abs(x)).partition("e")
    whole, _, frac = mant.partition(".")
    if frac == "0":
        frac = ""
    q = (int(exp) if exp else 0) - len(frac)
    digits = (whole + frac).lstrip("0")
    d = digits.rstrip("0")
    q += len(digits) - len(d)
    n = len(d)
    if q >= 0:
        fix = str(int(abs(x)))
    elif n + q > 0:
        fix = d[:n + q] + "." + d[n + q:]
    else:
        fix = "0." + "0" * (-(n + q)) + d
    e = q + n - 1
    sci = d[0] + ("." + d[1:] if n > 1 else "") + "e" + ("-" if e < 0 else "+") + "%02d" % abs(e)
    text = fix if len(fix) <= len(sci) else sci
    return "-" + text if x < 0.0 else text


def toml_float(x):
    """TOML text of a real value (CH12 12.2.4)."""
    t = num_text(x)
    return t if ("." in t or "e" in t) else t + ".0"


def toml_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def json_string(s):
    """JSON string (CH12 12.2.3, RFC 8785 3.2.2.2)."""
    out = ['"']
    for ch in s:
        o = ord(ch)
        if ch == '"':
            out.append('\\"')
        elif ch == "\\":
            out.append("\\\\")
        elif ch in "\b\t\n\f\r":
            out.append({"\b": "\\b", "\t": "\\t", "\n": "\\n", "\f": "\\f", "\r": "\\r"}[ch])
        elif o < 0x20:
            out.append("\\u%04x" % o)
        else:
            out.append(ch)
    out.append('"')
    return "".join(out)


def json_value(v, depth=0):
    """JSON text, two-space indentation, one member or element per line (CH12 12.2.3)."""
    pad = "  " * depth
    if isinstance(v, dict):
        if not v:
            return "{}"
        items = list(v.items())
        lines = ["{"]
        for i, (key, x) in enumerate(items):
            lines.append(pad + "  " + json_string(key) + ": " + json_value(x, depth + 1)
                         + ("," if i + 1 < len(items) else ""))
        lines.append(pad + "}")
        return "\n".join(lines)
    if isinstance(v, list):
        if not v:
            return "[]"
        lines = ["["]
        for i, x in enumerate(v):
            lines.append(pad + "  " + json_value(x, depth + 1) + ("," if i + 1 < len(v) else ""))
        lines.append(pad + "]")
        return "\n".join(lines)
    if v is None:
        return "null"
    if isinstance(v, bool):
        return "true" if v else "false"
    if isinstance(v, int):
        if abs(v) >= FLOAT_INT_MAX:
            return json_string(str(v))
        return str(v)
    if isinstance(v, float):
        return num_text(v)
    if isinstance(v, str):
        return json_string(v)
    raise CfgError(EDFCAL_FILE, "value %r has no JSON form" % (v,))


def sha256_hex(data):
    return hashlib.sha256(data).hexdigest()


# ------------------------------------------------------------------------------------- INF-NUM-v1 N4 and N5

def p_lower(m, x):
    """P(m, x) = 1 - Q(m, x), integer m >= 1, 0 <= x <= 700 (EQ-03-033)."""
    tau = math.exp(-x)
    for i in range(1, m + 1):
        tau = tau * x / i
    s = 1.0
    w = 1.0
    ell = 0
    while True:
        ell += 1
        w = w * x / (m + ell)
        if w < P_TERM_TOL * s:
            break
        s = s + w
    return tau * s


def _eta_terms(k, x):
    """(ln Q(k, x), t_{k-1}, S) with t_0 = 1, t_i = t_{i-1} x / i, S = sum of t_i (CH03 3.10.4)."""
    t = 1.0
    s = 1.0
    for i in range(1, k):
        t = t * x / i
        s = s + t
    return -x + math.log(s), t, s


def eta(k, y):
    """Q^{-1}(k, y): the NCI threshold eta_k for y = P_fa (EQ-03-034)."""
    ln_p = math.log(y)

    def g(x):
        return _eta_terms(k, x)[0] - ln_p

    lo = -ln_p
    if g(lo) == 0.0:
        return lo
    hi = lo + k
    steps = 0
    while g(hi) >= 0.0:
        hi = hi + k
        steps += 1
        if steps >= ETA_BRACKET_STEPS:
            raise NumError("ETA bracket of k = %d, y = %r not found" % (k, y))
    x = 0.5 * (lo + hi)
    for _ in range(ETA_MAX_ITER):
        lq, t, s = _eta_terms(k, x)
        gx = lq - ln_p
        if gx == 0.0:
            return x
        if gx > 0.0:
            lo = x
        else:
            hi = x
        xn = x - gx / (-t / s)
        if abs(xn - x) <= ETA_REL_TOL * xn:
            return xn
        if not (lo < xn < hi):
            xn = 0.5 * (lo + hi)
        x = xn
    raise NumError("ETA iteration of k = %d, y = %r did not converge" % (k, y))


def _series_sum(m_first, eta_value, first, step):
    """Sum over increasing j of w_j P(m_first + j, eta), including the first term with P < 1e-17 (CH03 3.10.5)."""
    total = 0.0
    w = first
    j = 0
    while True:
        p = p_lower(m_first + j, eta_value)
        total = total + w * p
        if p < SERIES_TAIL_TOL:
            return total
        w = step(w, j)
        j += 1
        if j >= SERIES_MAX_TERMS:
            raise NumError("PD-MIXTURE-SERIES exceeded num.series.max_terms")


def _poisson_sum(m_first, eta_value, x):
    return _series_sum(m_first, eta_value, math.exp(-x), lambda w, j: w * x / (j + 1))


def _negbin_sum(m_first, eta_value, m, a, x):
    varpi = x / (m + x)
    return _series_sum(m_first, eta_value, math.pow(m / (m + x), a), lambda w, j: w * varpi * (j + a) / (j + 1))


def _blair_or_scan_miss(k, snr, m, eta_value):
    """P_miss of BLAIR-OR with scan fluctuation and equal mean SNR (EQ-03-038, EQ-03-039)."""
    n_lo = math.floor(eta_value) + 1
    n = n_lo
    while not p_lower(1 + n, eta_value) < BLAIR_OR_N1_TOL:
        n += 1
        if n - n_lo >= SERIES_MAX_TERMS:
            raise NumError("BLAIR-OR table: N_1 beyond num.series.max_terms")
    n1 = 1 + n
    size = k * n1
    p1 = [p_lower(1 + a, eta_value) for a in range(size)]
    d = list(p1)
    for ell in range(2, k + 1):
        inv = 1.0 / ell
        rho = inv / (1.0 - inv)
        nxt = []
        for nn in range(size):
            beta = math.pow(1.0 - inv, nn)
            total = 0.0
            for a in range(nn + 1):
                total = total + (beta * p1[a]) * d[nn - a]
                beta = beta * (nn - a) / (a + 1) * rho
            nxt.append(total)
        d = nxt
    n_tr = next((i for i, v in enumerate(d) if v < BLAIR_OR_NTR_TOL), size)
    x = float(k) * snr
    varpi = x / (m + x)
    w = math.pow(m / (m + x), m)
    miss = 0.0
    for i in range(n_tr):
        miss = miss + d[i] * w
        w = w * varpi * (i + m) / (i + 1)
    return miss


def look_pd(snr, k, pfa, fluctuation, combination):
    """Look-detection probability of k dwells of equal mean SNR (INF-NUM-v1 N5, EQ-03-035 - EQ-03-039)."""
    m, kind = FLUCTUATION[fluctuation]
    if combination == "NCI":
        eta_k = eta(k, pfa)
        x = 0.0
        for _ in range(k):
            x = x + snr
        if m == 0:
            if x > SW0_X_MAX:
                return 1.0
            return 1.0 - _poisson_sum(k, eta_k, x)
        if kind == "scan":
            return 1.0 - _negbin_sum(k, eta_k, float(m), float(m), x)
        return 1.0 - _negbin_sum(k, eta_k, float(m), float(k * m), snr)
    eta_1 = -math.log(pfa)
    if m == 0:
        mu = 0.0 if snr > SW0_X_MAX else _poisson_sum(1, eta_1, snr)
        miss = 1.0
        for _ in range(k):
            miss = miss * mu
        return 1.0 - miss
    if kind == "pulse":
        mu = _negbin_sum(1, eta_1, float(m), float(m), snr)
        miss = 1.0
        for _ in range(k):
            miss = miss * mu
        return 1.0 - miss
    return 1.0 - _blair_or_scan_miss(k, snr, float(m), eta_1)


def llround(x):
    """std::llround: nearest integer, halves away from zero."""
    r = math.floor(abs(x))
    if abs(x) - r >= 0.5:
        r += 1
    return -r if x < 0.0 else r


def band_period_us(target_period_us, p, t_min_us):
    """EQ-15-040."""
    n = llround(float(target_period_us) * p / float(DELTA_T_US))
    return min(target_period_us, max(t_min_us, DELTA_T_US * n))


# ------------------------------------------------------------------------------------------- radar model

def stc_powers(r, r_stc, exponent):
    """The products that form G_stc (EQ-06-002), the power as left-associated products; the last one is G_stc."""
    if r >= r_stc or exponent == 0:
        return [1.0]
    q = r / r_stc
    powers = [q]
    for _ in range(exponent - 1):
        powers.append(powers[-1] * q)
    return powers


def axis_voltage(x_t, x_p, n_elem, norm_const):
    """V(x_t, x_p) of BLAIR-PI (EQ-06-016 - EQ-06-018)."""
    st = math.sin(x_t)
    psi1 = KAPPA * st
    psi2 = HALF_PI * (st - math.sin(x_p))
    n = float(n_elem)
    af = 1.0 if abs(psi2) < AF_ZERO else math.sin(n * psi2) / (n * math.sin(psi2))
    br = math.sin(psi1 + HALF_PI) / (psi1 + HALF_PI) + math.sin(psi1 - HALF_PI) / (psi1 - HALF_PI)
    return (PI / (4.0 * norm_const)) * af * br


def axis_sum(x_t, x_p, squint0_rad, n_elem, norm_const):
    """S_a(x_t, x_p) (EQ-06-019, EQ-06-020)."""
    sq = squint0_rad / math.cos(x_p)
    return axis_voltage(x_t, x_p + sq, n_elem, norm_const) + axis_voltage(x_t, x_p - sq, n_elem, norm_const)


def broadside_sum(world):
    """Sigma_bs(0) = S_e(0, 0) S_b(0, 0) (EQ-06-021 - EQ-06-023). UNIT-BORESIGHT divides S_a by S_0 = S_a(0, 0). The
    GAUSS pattern keeps the BLAIR-PI beam-centre gain (CH06 6.4.6) and UV-EXACT gives the same axis arguments at
    broadside, so neither changes the value."""
    if world.get("radar.pattern.norm") == "UNIT-BORESIGHT":
        return 1.0
    n_elem = world.get("radar.n_elem")
    norm_const = world.get_float("radar.pattern.norm_const_lin")
    try:
        s0 = axis_sum(0.0, 0.0, world.get_float("radar.pattern.squint0_deg") * K_D2R, n_elem, norm_const)
    except ZeroDivisionError:
        raise NumError("%s: Sigma_bs(0) (EQ-06-016 - EQ-06-023) divides by 0 with radar.n_elem = %d and "
                       "radar.pattern.norm_const_lin = %s" % (world.what, n_elem, num_text(norm_const)))
    return s0 * s0


def link_constant(world):
    """Omega_0 of the world's MDL-RAD-LINK-v1 variant (EQ-06-006, CH06 6.2)."""
    values = [world.get_float(k) for k in LINK_INPUTS]
    if world.get("models.MDL-RAD-LINK-v1") == "PUBLISHED" and \
            values == [float(world.schema.default(k)) for k in LINK_INPUTS]:
        return OMEGA0_PUBLISHED
    pt, gain, lam, prop, ltot, t0, fn = values
    num = ((((pt * gain) * gain) * lam) * lam) * prop * prop * prop * prop
    den = ((((FOUR_PI_CUBED * ltot) * K0_JPK) * t0) * fn)
    if den == 0.0:
        raise NumError("%s: the denominator of Omega_0 (EQ-06-006) is 0" % world.what)
    return num / den


def positive_finite(x, what):
    """x when it is a positive finite binary64 value; E-NUM otherwise (CH03 3.10)."""
    if not (math.isfinite(x) and x > 0.0):
        raise NumError("%s is %r, not a positive finite binary64 value (EQ-15-039)" % (what, x))
    return x


def _normal(x):
    return math.isfinite(x) and abs(x) >= sys.float_info.min


def _scaled(x):
    """x > 0 as (m, e), x = m 2^e with 0.5 <= m < 1."""
    return math.frexp(x)


def _scaled_mul(a, b):
    m, e = math.frexp(a[0] * b[0])
    return m, e + a[1] + b[1]


def _scaled_div(a, b):
    m, e = math.frexp(a[0] / b[0])
    return m, e + a[1] - b[1]


def design_snr_scaled(omega0, tau_e, sigma, r, r_stc, e_stc, s_bs):
    """design_snr with every factor held as a mantissa in [0.5, 1) and a separate power of two. The products and the
    quotient of mantissas round as the binary64 operations do in the normal range, so this gives the same value wherever
    the ordinary evaluation's intermediates are normal, and no intermediate underflows or overflows. Only the final
    scaling rounds into the subnormal range or overflows (+inf)."""
    sr = _scaled(r)
    g = _scaled(1.0)
    if r < r_stc and e_stc != 0:
        q = _scaled_div(sr, _scaled(r_stc))
        g = q
        for _ in range(e_stc - 1):
            g = _scaled_mul(g, q)
    x = _scaled_mul(_scaled_mul(_scaled_mul(_scaled(omega0), _scaled(tau_e)), _scaled(sigma)), g)
    x = _scaled_div(x, _scaled_mul(_scaled_mul(_scaled_mul(sr, sr), sr), sr))
    for f in (s_bs, s_bs, s_bs, s_bs, CS_BROADSIDE, CS_BROADSIDE):
        x = _scaled_mul(x, _scaled(f))
    try:
        return math.ldexp(x[0], x[1])
    except OverflowError:
        return math.inf


def design_snr(omega0, tau_e, sigma, r, r_stc, e_stc, s_bs):
    """Design SNR at broadside (EQ-15-039; G_stc of EQ-06-002, EQ-06-007 order, then Sigma^4 c_s^2) for positive
    inputs. The ordinary binary64 evaluation when all its intermediates are normal numbers; otherwise, for instance
    when R^4 or G_stc underflows at a tiny far edge, design_snr_scaled."""
    gains = stc_powers(r, r_stc, e_stc)
    r_powers = [r * r]
    r_powers.append(r_powers[-1] * r)
    r_powers.append(r_powers[-1] * r)
    steps = [omega0 * tau_e]
    steps.append(steps[-1] * sigma)
    steps.append(steps[-1] * gains[-1])
    steps.append(steps[-1] / r_powers[-1] if r_powers[-1] != 0.0 else math.inf)
    for f in (s_bs, s_bs, s_bs, s_bs, CS_BROADSIDE, CS_BROADSIDE):
        steps.append(steps[-1] * f)
    if all(_normal(x) for x in gains + r_powers + steps):
        return steps[-1]
    return design_snr_scaled(omega0, tau_e, sigma, r, r_stc, e_stc, s_bs)


# ---------------------------------------------------------------------------------------------- schema

def is_int(v):
    return isinstance(v, int) and not isinstance(v, bool)


class Schema:
    """Elements of schemas/config.schema.toml: paths with `*` for a class name, defaults, types, files."""

    def __init__(self, root):
        path = root / SCHEMA_REL
        try:
            data = tomllib.loads(path.read_bytes().decode("utf-8"))
        except (OSError, UnicodeDecodeError, tomllib.TOMLDecodeError) as exc:
            raise CfgError(EDFCAL_FILE, "%s cannot be read (%s)" % (SCHEMA_REL, exc))
        self.elements = [(tuple(e["path"].split(".")), e) for e in data.get("element", [])]
        self.standard_classes = {cv["class"] for _, e in self.elements for cv in e.get("class_values", [])}

    def element(self, names):
        names = tuple(names)
        for segs, e in self.elements:
            if len(segs) == len(names) and all(s == "*" or s == n for s, n in zip(segs, names)):
                return e
        return None

    def default(self, path, cls=None):
        e = self.element(path.split("."))
        if e is None or "default" not in e:
            raise CfgError(EDFCAL_FILE, "%s has no registry default" % path)
        for cv in e.get("class_values", []):
            if cv["class"] == cls:
                return cv["default"]
        return e["default"]


def type_issue(type_text, v):
    """None for a value of the schema type, else CFG_TYPE or CFG_ENUM (CH10 10.1.1 type rules, 10.1.7 type grammar);
    types without element rules (table, breakpoints, macro-list, turn-list, set-list, any) are taken as they are."""
    if type_text.startswith("enum{") and type_text.endswith("}"):
        if not isinstance(v, str):
            return "CFG_TYPE"
        return None if v in [t.strip() for t in type_text[5:-1].split(",")] else "CFG_ENUM"
    if type_text.startswith("array<") and type_text.endswith(">"):
        if not isinstance(v, list):
            return "CFG_TYPE"
        inner = type_text[6:-1]
        return None if inner == "any" else next((t for t in (type_issue(inner, x) for x in v) if t), None)
    if type_text == "int64":
        ok = is_int(v) and INT64_MIN <= v <= INT64_MAX
    elif type_text == "float64":
        ok = isinstance(v, float) and math.isfinite(v) or is_int(v) and abs(v) <= FLOAT_INT_MAX
    elif type_text == "bool":
        ok = isinstance(v, bool)
    elif type_text == "string":
        ok = isinstance(v, str)
    else:
        ok = True
    return None if ok else "CFG_TYPE"


def _range_number(text):
    text = text.strip()
    return int(text) if INT_TEXT_RE.fullmatch(text) else float(text)


def in_range(text, x):
    """x within a schema range (CH10 10.1.7 range grammar: "", a number, an interval or a set of numbers)."""
    if text == "":
        return True
    if text[0] == "{":
        return any(x == _range_number(t) for t in text[1:-1].split(","))
    if text[0] in "[(":
        lo, hi = (_range_number(t) for t in text[1:-1].split(","))
        return (lo <= x if text[0] == "[" else lo < x) and (x <= hi if text[-1] == "]" else x < hi)
    return x == _range_number(text)


def _leaves(v, kinds):
    """Values of the given Python types in v, through arrays and tables."""
    if isinstance(v, list):
        return [x for item in v for x in _leaves(item, kinds)]
    if isinstance(v, dict):
        return [x for item in v.values() for x in _leaves(item, kinds)]
    return [v] if isinstance(v, kinds) and not isinstance(v, bool) else []


def element_range(e, cls):
    """The range of element e, the class-specific one of class cls for a track_class.* key (CH10 10.2.5)."""
    for cv in e.get("class_values", []):
        if cv["class"] == cls and "range" in cv:
            return cv["range"]
    return e.get("range", "")


def value_problem(e, v, cls=None):
    """The rules of schema element e for value v (CH10 10.1.1, 10.1.7, 10.5.2): None, or (rule token, text). A
    [models] variant outside the item's variants is CFG_MODEL_ID (CH10 10.1.6)."""
    issue = type_issue(e["type"], v)
    if issue:
        return ("CFG_MODEL_ID" if issue == "CFG_ENUM" and e.get("scope") == "MODELS" else issue,
                "not a value of type %s" % e["type"])
    rng = element_range(e, cls)
    if e["type"] not in UNRANGED_TYPES and not all(in_range(rng, x) for x in _leaves(v, (int, float))):
        return "CFG_RANGE", "value outside %s" % rng
    span = LEN_RE.fullmatch(e.get("len", ""))
    if span and isinstance(v, (list, str)) and not int(span.group(1)) <= len(v) <= int(span.group(2)):
        return "CFG_RANGE", "length %d outside %s" % (len(v), span.group(0))
    if "pattern" in e and not all(re.fullmatch(e["pattern"], s) for s in _leaves(v, str)):
        return "CFG_RANGE", "value does not match %s" % e["pattern"]
    if e.get("hash") and not all(" " <= c <= "~" for s in _leaves(v, str) for c in s):
        return "CFG_RANGE", "a hashed string holds characters outside U+0020 - U+007E (CH10 10.1.9)"
    if e["path"] in NO_DUPLICATES and isinstance(v, list) and len(set(v)) != len(v):
        return "CFG_RANGE", "an element is listed twice"
    return None


def refusal(where, path, v, problem):
    """E-CFG EDFCAL_FILE of a world value that breaks a CH10 rule (CH15 15.1.12)."""
    token, text = problem
    return CfgError(EDFCAL_FILE, "%s: %s = %r: %s (%s)" % (where, path, v, text, token))


def split_path(text):
    """Configuration path (CH10 10.1.3) as (name, selector or None) pairs: a selector only on target and
    target_group, whose elements only a selector chooses (CFG_PATH)."""
    out = []
    for seg in text.split("."):
        m = SEGMENT_RE.fullmatch(seg)
        if m is None:
            raise CfgError(EDFCAL_FILE, "set path %r is not a configuration path (CH10 10.1.3)" % text)
        out.append((m.group(1), m.group(2)))
    for i, (name, sel) in enumerate(out):
        if sel is not None and (i != 0 or name not in SELECTABLE):
            raise CfgError(EDFCAL_FILE, "set path %r: a selector addresses only target and target_group" % text)
    if out[0][0] in SELECTABLE and out[0][1] is None:
        raise CfgError(EDFCAL_FILE, "set path %r: elements of %s are chosen with a selector (CH10 10.1.3, CFG_PATH)"
                       % (text, out[0][0]))
    return out


def check_set_entry(schema, key, value, where):
    """One `set` entry: campaign.set syntax (CH10 10.8.1) and the rules of its schema element."""
    segs = split_path(key)
    names = [n for n, _ in segs]
    if names[0] == "meta" or key in ("run.master_seed", "run.index"):
        raise CfgError(EDFCAL_FILE, "set path %s cannot be overridden (CH10 10.8.1)" % key)
    e = schema.element(names)
    if e is None or "CAMPAIGN-SET" not in e.get("files", []):
        raise CfgError(EDFCAL_FILE, "set path %s is not a configuration key of campaign.set syntax" % key)
    problem = value_problem(e, value, names[1] if names[0] == "track_class" else None)
    if problem:
        raise refusal(where, key, value, problem)


# -------------------------------------------------------------------------------------------- settings

class Entry:
    def __init__(self, index, file, name, world_scenario, sets, classes, design_rcs_m2, target_period_us):
        self.index = index
        self.file = file
        self.name = name
        self.world_scenario = world_scenario
        self.sets = sets
        self.classes = classes
        self.design_rcs_m2 = design_rcs_m2
        self.target_period_us = target_period_us


class Settings:
    def __init__(self, raw, band_edges, entries):
        self.raw = raw
        self.band_edges = band_edges
        self.entries = entries


def _float_value(v, what):
    if isinstance(v, float):
        return v
    if is_int(v) and abs(v) <= FLOAT_INT_MAX:
        return float(v)
    raise CfgError(EDFCAL_FILE, "%s: %r is not a float64 value" % (what, v))


def tree_file(text):
    """The file of the tree named by `text`, a relative path of the host platform below the repository root, or
    None (CH15 15.3.4 world_scenario: relative to the repository root)."""
    if not isinstance(text, str) or not text:
        return None
    rel = pathlib.Path(text)
    if rel.is_absolute() or rel.drive or rel.root:
        return None
    path = REPO_ROOT / rel
    try:
        return path if path.resolve().is_relative_to(REPO_ROOT.resolve()) and path.is_file() else None
    except (OSError, ValueError):
        return None


def parse_settings(path, schema):
    """[edfcal] and [[edfcal.table]] (CH15 15.3.4 field tables); E-CFG EDFCAL_FILE otherwise."""
    try:
        raw = path.read_bytes()
    except OSError as exc:
        raise CfgError(EDFCAL_FILE, "%s cannot be read (%s)" % (path, exc))
    try:
        doc = tomllib.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, tomllib.TOMLDecodeError) as exc:
        raise CfgError(EDFCAL_FILE, "%s is not a TOML 1.0 file (%s)" % (path.name, exc))
    extra = sorted(set(doc) - {"edfcal"})
    if extra:
        raise CfgError(EDFCAL_FILE, "top-level key or table %s other than [edfcal] and [[edfcal.table]]" % extra[0])
    edfcal = doc.get("edfcal")
    if not isinstance(edfcal, dict):
        raise CfgError(EDFCAL_FILE, "no [[edfcal.table]] entry")
    unknown = sorted(set(edfcal) - set(SETTINGS_KEYS))
    if unknown:
        raise CfgError(EDFCAL_FILE, "edfcal.%s is not a field of [edfcal]" % unknown[0])
    edges = edfcal.get("band_edges_m", list(DEFAULT_BAND_EDGES_M))
    if not isinstance(edges, list):
        raise CfgError(EDFCAL_FILE, "edfcal.band_edges_m is not an array of float64")
    band_edges = [_float_value(v, "edfcal.band_edges_m") for v in edges]
    tables = edfcal.get("table")
    if not isinstance(tables, list) or not tables or not all(isinstance(t, dict) for t in tables):
        raise CfgError(EDFCAL_FILE, "edfcal.table is not a non-empty array of tables ([[edfcal.table]])")
    entries = []
    seen = set()
    for i, t in enumerate(tables):
        where = "edfcal.table[%d]" % i
        unknown = sorted(set(t) - set(ENTRY_KEYS))
        if unknown:
            raise CfgError(EDFCAL_FILE, "%s.%s is not a field of [[edfcal.table]]" % (where, unknown[0]))
        missing = [k for k in ENTRY_REQUIRED if k not in t]
        if missing:
            raise CfgError(EDFCAL_FILE, "%s.%s is required" % (where, missing[0]))
        file = t["file"]
        m = FILE_RE.fullmatch(file) if isinstance(file, str) else None
        if m is None:
            raise CfgError(EDFCAL_FILE, "%s.file %r is not presets/std_edf_cal_<name>.toml" % (where, file))
        if file in seen:
            raise CfgError(EDFCAL_FILE, "%s.file %s: duplicate file" % (where, file))
        seen.add(file)
        world = t["world_scenario"]
        if tree_file(world) is None:
            raise CfgError(EDFCAL_FILE, "%s.world_scenario %r is not a relative path of an existing file of the tree"
                           % (where, world))
        sets = t.get("set", [])
        if not isinstance(sets, list):
            raise CfgError(EDFCAL_FILE, "%s.set is not an array of {key, value}" % where)
        keys = set()
        for s in sets:
            if not isinstance(s, dict) or set(s) != {"key", "value"} or not isinstance(s["key"], str):
                raise CfgError(EDFCAL_FILE, "%s.set element %r is not {key, value}" % (where, s))
            if s["key"] in keys:
                raise CfgError(EDFCAL_FILE, "%s.set: duplicate path %s" % (where, s["key"]))
            keys.add(s["key"])
            check_set_entry(schema, s["key"], s["value"], where + ".set")
        classes = t["classes"]
        if not isinstance(classes, list) or not classes or \
                not all(isinstance(c, str) and CLASS_RE.fullmatch(c) for c in classes):
            raise CfgError(EDFCAL_FILE, "%s.classes is not a non-empty array of class names" % where)
        if len(set(classes)) != len(classes):
            raise CfgError(EDFCAL_FILE, "%s.classes lists a class twice" % where)
        rcs = _float_value(t["design_rcs_m2"], where + ".design_rcs_m2")
        if not (0.0 < rcs <= DESIGN_RCS_MAX_M2):
            raise CfgError(EDFCAL_FILE, "%s.design_rcs_m2 %r is outside (0, 1000]" % (where, rcs))
        period = t["target_period_us"]
        if not is_int(period):
            raise CfgError(EDFCAL_FILE, "%s.target_period_us %r is not an int64 value" % (where, period))
        entries.append(Entry(i, file, m.group(1), world, sets, classes, rcs, period))
    return Settings(raw, band_edges, entries)


# ------------------------------------------------------------------------------------------------ world

def _read_toml(path, kind, what):
    try:
        raw = path.read_bytes()
        doc = tomllib.loads(raw.decode("utf-8"))
    except (OSError, UnicodeDecodeError, tomllib.TOMLDecodeError) as exc:
        raise CfgError(EDFCAL_FILE, "%s cannot be read as TOML 1.0 (%s)" % (what, exc))
    meta = doc.get("meta")
    if not isinstance(meta, dict) or meta.get("kind") != kind:
        raise CfgError(EDFCAL_FILE, "%s is not a %s file (meta.kind)" % (what, kind))
    return raw, doc


def _merge(base, over):
    for key, v in over.items():
        if isinstance(v, dict) and isinstance(base.get(key), dict):
            _merge(base[key], v)
        else:
            base[key] = copy.deepcopy(v)


def _assign(tree, key, value):
    node = tree
    segs = split_path(key)
    for i, (name, sel) in enumerate(segs):
        last = i + 1 == len(segs)
        if sel is not None:
            hits = [e for e in node.get(name, []) if isinstance(e, dict) and e.get("name") == sel]
            if len(hits) != 1:
                raise CfgError(EDFCAL_FILE, "set path %s: selector [%s] matches %d elements" % (key, sel, len(hits)))
            if last:
                raise CfgError(EDFCAL_FILE, "set path %s names an array element, not a value" % key)
            node = hits[0]
            continue
        if last:
            node[name] = copy.deepcopy(value)
        else:
            nxt = node.get(name)
            if nxt is None:
                nxt = {}
                node[name] = nxt
            elif not isinstance(nxt, dict):
                raise CfgError(EDFCAL_FILE, "set path %s passes through the value %s (CFG_PATH)" % (key, name))
            node = nxt


class World:
    """Declarations of layers 2 - 4 of one entry's world, with registry defaults for undeclared keys. Every value it
    gives passes the rules of its schema element (value_problem)."""

    def __init__(self, schema, entry):
        self.schema = schema
        self.what = entry.world_scenario
        path = REPO_ROOT / entry.world_scenario
        self.raw, scenario = _read_toml(path, "SCENARIO", entry.world_scenario)
        resolved = scenario["meta"].get("resolution") in ("CONFIG", "FULL")
        presets = scenario["meta"].get("presets", [])
        self.check("meta.presets", presets)
        tree = {}
        for p in ([] if resolved else presets):
            preset = self._preset(path, p, entry.world_scenario)
            held = [s for s in SELECTABLE if s in preset]
            if held:
                raise CfgError(EDFCAL_FILE, "%s: preset %s holds %s; only the scenario declares targets and target "
                               "groups (CFG_SECTION_NOT_ALLOWED, CH10 10.1.4)" % (self.what, p, held[0]))
            _merge(tree, {k: v for k, v in preset.items() if k != "meta"})
        _merge(tree, {k: v for k, v in scenario.items() if k != "meta"})
        for s in entry.sets:
            _assign(tree, s["key"], s["value"])
        self.tree = tree
        if resolved and self.declared("models.MDL-RAD-DWELL-v1") is None:
            _assign(tree, "models.MDL-RAD-DWELL-v1", "BLAIR")

    @staticmethod
    def _preset(scenario_path, name, what):
        """presets/<name>.toml beneath the scenario's folder, then beneath the root (CH10 10.1.2)."""
        places = []
        for folder in (scenario_path.parent, REPO_ROOT):
            p = folder / "presets" / (name + ".toml")
            if p.is_file() and all(p.resolve() != q.resolve() for q in places):
                places.append(p)
        if not places:
            raise CfgError(EDFCAL_FILE, "%s: preset %s not found (CFG_PRESET_NOT_FOUND)" % (what, name))
        if len(places) == 2 and places[0].read_bytes() != places[1].read_bytes():
            raise CfgError(EDFCAL_FILE, "%s: preset %s is ambiguous (CFG_PRESET_AMBIGUOUS)" % (what, name))
        return _read_toml(places[0], "PRESET", "preset " + name)[1]

    def check(self, path, v, cls=None, shown=None):
        """The rules of the schema element of path for the world value v, the range of class cls for a class key."""
        e = self.schema.element(path.split("."))
        if e is None:
            raise CfgError(EDFCAL_FILE, "%s has no element in %s" % (path, SCHEMA_REL))
        problem = value_problem(e, v, cls)
        if problem:
            raise refusal(self.what, shown or path, v, problem)

    def declared(self, path):
        """The declaration of path in layers 2 - 4, or None; a value where the path needs a table is CFG_TYPE."""
        node = self.tree
        names = path.split(".")
        for i, name in enumerate(names):
            if not isinstance(node, dict):
                raise refusal(self.what, ".".join(names[:i]), node, ("CFG_TYPE", "not a table"))
            if name not in node:
                return None
            node = node[name]
        return node

    def get(self, path):
        """The resolved value of path: its declaration, else its registry default."""
        v = self.declared(path)
        if v is None:
            v = self.schema.default(path)
        self.check(path, v)
        return v

    def get_float(self, path):
        return float(self.get(path))

    def required(self, path, rule_text):
        """The declaration of a key without registry default that the selected variant requires (CFG_REQUIRED)."""
        v = self.declared(path)
        if v is None:
            raise refusal(self.what, path, None, ("CFG_REQUIRED", "key must be declared with %s" % rule_text))
        self.check(path, v)
        return v

    def check_waveform_table(self):
        """The fixed columns of the CH06 6.3 waveform table (MDL-RAD-WAVEFORM-v1): an element other than the registry
        value is CFG_RANGE (CH10 10.1.7)."""
        for path in FIXED_WAVEFORM_KEYS:
            column = self.get(path)
            for i, (x, fixed) in enumerate(zip(column, self.schema.default(path), strict=True)):
                if x != fixed:
                    shown = str(fixed) if is_int(fixed) else toml_float(fixed)
                    text = "element %d differs from the fixed value %s (CH06 6.3)" % (i, shown)
                    raise refusal(self.what, path, column, ("CFG_RANGE", text))

    def tau_e(self, waveform):
        """tau_e of the waveform (MDL-RAD-WAVEFORM-v1); check_waveform_table judges the column."""
        return float(self.get("radar.waveform.tau_e_s")[waveform - 1])

    def check_search_grid(self, t_d):
        """CFG_SEARCH_GRID of the dwell time t_d = radar.dwell_time_us (CH08 8.16.3; CH10 10.5.2). SCHEDULED: T_f / n_s
        is an integer and T_s = T_f / n_s > C_s = t_d + t_sw (EQ-08-024), the first failed condition at search.frame_us
        (CH08 8.8.1); the third condition rho_s = n_s C_s / T_f < 1 (EQ-08-025) follows from these two in integers.
        RESERVED: B_s and P_s are multiples of t_d and B_s < P_s (CH08 8.3.2)."""
        variant = self.get("models.MDL-RRM-SEARCH-v1")
        t_sw = self.get("radar.beam_switch_us")
        if variant == "RESERVED":
            b_s = self.required("search.block_us", "MDL-RRM-SEARCH-v1 = RESERVED")
            p_s = self.required("search.block_period_us", "MDL-RRM-SEARCH-v1 = RESERVED")
            if b_s % t_d != 0:
                where, v, text = "search.block_us", b_s, "B_s is not a multiple of t_d = %d us" % t_d
            elif b_s >= p_s:
                where, v, text = "search.block_us", b_s, "B_s is not shorter than P_s"
            elif p_s % t_d != 0:
                where, v, text = "search.block_period_us", p_s, "P_s is not a multiple of t_d = %d us" % t_d
            else:
                return
            raise refusal(self.what, where, v, ("CFG_SEARCH_GRID", "RESERVED: %s (CH08 8.3.2)" % text))
        if variant != "SCHEDULED":
            return
        n_s = self.required("search.dwells_per_frame", "MDL-RRM-SEARCH-v1 = SCHEDULED")
        t_f = self.required("search.frame_us", "MDL-RRM-SEARCH-v1 = SCHEDULED")
        c_s = t_d + t_sw
        if t_f % n_s != 0:
            text = "T_f / n_s is not an integer (n_s = %d, CH08 8.8.1)" % n_s
        elif t_f // n_s <= c_s:
            text = ("T_s = T_f / n_s = %d us is not longer than C_s = t_d + t_sw = %d us (CH08 8.8.1)"
                    % (t_f // n_s, c_s))
        else:
            return
        raise refusal(self.what, "search.frame_us", t_f, ("CFG_SEARCH_GRID", text))

    def check_dwell_limits(self, t_d):
        """X27, X29 and X30 of CH10 10.5.2a: an initiation look fits radar.max_dwells_per_look, a dwell is long enough
        to receive an echo, and with a length by range the shortest dwell is not longer than the longest."""
        init, k_max = self.get("track_mgmt.init_dwells"), self.get("radar.max_dwells_per_look")
        if init > k_max:
            raise refusal(self.what, "track_mgmt.init_dwells", init,
                          ("CFG_CROSS_KEY X27", "more than radar.max_dwells_per_look = %d" % k_max))
        if t_d < 188:
            raise refusal(self.what, "radar.dwell_time_us", t_d,
                          ("CFG_CROSS_KEY X29", "shorter than twice the 93.6 us pulse, so no echo can be received"))
        if self.get("models.MDL-RAD-DWELL-v1") == "BY-RANGE":
            longest = self.get("radar.dwell_max_us")
            if t_d > longest:
                raise refusal(self.what, "radar.dwell_time_us", t_d,
                              ("CFG_CROSS_KEY X30", "the shortest dwell is longer than radar.dwell_max_us = %d us. Raise "
                               "radar.dwell_max_us, or select models.MDL-RAD-DWELL-v1 = \"BLAIR\" for one length of "
                               "all dwells" % longest))

    def k_max_cfg(self, dwells):
        """k_max,cfg of CH07 7.6.7 item 1 (CH10 10.5.2 rule 17): radar.max_dwells_per_look when
        radar_control.policy_may_change includes K (the default). Otherwise take the largest of the used classes'
        dwells, the elements of alg.<name>.<class>.k of the listed plug-ins for those classes and, unless
        confirmation is IMMEDIATE, track_mgmt.init_dwells."""
        if "K" in self.get("radar_control.policy_may_change"):
            return self.get("radar.max_dwells_per_look")
        k = max(dwells.values(), default=0)
        for plugin in self.get("policy.plugins"):
            m = ALG_ID_RE.fullmatch(plugin)
            if m is None:
                continue
            short = m.group(1).lower().replace("-", "_")
            for cls in dwells:
                path = "alg.%s.%s.k" % (short, cls)
                if self.schema.element(path.split(".")) is None:
                    continue
                ks = self.declared(path)
                if ks is not None:
                    self.check(path, ks, cls)
                    k = max([k] + ks)
        if self.get("models.MDL-TRK-CONFIRM-v1") != "IMMEDIATE":
            k = max(k, self.get("track_mgmt.init_dwells"))
        return k

    def check_combinations(self, fluctuation, combination, dwells):
        """CFG_COMBINATION rules of CH10 10.5.2 on the fluctuation and look-combination variants: 2, pulse-to-pulse
        fluctuation with MDL-TGT-RCSCORR-v1:OU-GRID (CH05 5.8.2); 17, MDL-TRK-ASSOC-v1:IPDA-PDA with BLAIR-OR and
        k_max,cfg >= 2 (CH07 7.6.7)."""
        if fluctuation in PULSE_FLUCTUATION and self.get("models.MDL-TGT-RCSCORR-v1") == "OU-GRID":
            raise refusal(self.what, "models.MDL-TGT-RCSCORR-v1", "OU-GRID",
                          ("CFG_COMBINATION", "OU-GRID cannot be combined with pulse-to-pulse fluctuation"))
        if combination == "BLAIR-OR" and self.get("models.MDL-TRK-ASSOC-v1") == "IPDA-PDA":
            k = self.k_max_cfg(dwells)
            if k >= 2:
                raise refusal(self.what, "models.MDL-TRK-ASSOC-v1", "IPDA-PDA",
                              ("CFG_COMBINATION", "IPDA-PDA cannot be combined with BLAIR-OR when the maximum dwell "
                               "count for this check is at least two (here %d). Set radar.max_dwells_per_look = 1, "
                               "or omit K from radar_control.policy_may_change and keep all dwell counts at one." % k))

    def used_classes(self):
        """Classes referenced by targets and groups through track_class, in reference order (CH10 10.2.4, 10.2.5)."""
        out = []
        for array in SELECTABLE:
            elements = self.declared(array)
            if elements is None:
                continue
            if not isinstance(elements, list) or not all(isinstance(t, dict) for t in elements):
                raise refusal(self.what, array, elements, ("CFG_TYPE", "not an array of tables"))
            for i, t in enumerate(elements):
                c = t.get("track_class")
                if c is None:
                    c = self.schema.default(array + ".track_class")
                self.check(array + ".track_class", c, shown="%s[%s].track_class" % (array, t.get("name", i)))
                if c not in out:
                    out.append(c)
        return out

    def class_table(self, cls):
        """The declared table track_class.<cls>, or None."""
        own = self.declared("track_class." + cls)
        if own is not None and not isinstance(own, dict):
            raise refusal(self.what, "track_class." + cls, own, ("CFG_TYPE", "not a table"))
        return own

    def class_known(self, cls):
        return cls in self.schema.standard_classes or self.class_table(cls) is not None

    def class_dwells(self, cls):
        """track_class.<cls>.dwells after inheritance (CH10 10.2.5): the class's declaration, else its parent's, else
        the registry class value of the parent or the class. `inherit` names the standard class or another declared
        class without `inherit`, not the class itself; a child's declaration also keeps a standard parent's range
        (CFG_RANGE)."""
        own = self.class_table(cls) or {}
        parent = own.get("inherit")
        if parent is not None:
            key = "track_class.%s.inherit" % cls
            self.check(key, parent)
            ptable = self.class_table(parent)
            if parent == cls:
                reason = "a class cannot inherit from itself"
            elif ptable is None and parent not in self.schema.standard_classes:
                reason = "parent class %s is neither standard nor declared" % parent
            elif ptable is not None and "inherit" in ptable:
                reason = "parent class %s has a parent of its own; inheritance has one level" % parent
            else:
                reason = None
            if reason:
                raise refusal(self.what, key, parent, ("CFG_RANGE", reason + " (CH10 10.2.5)"))
        path = "track_class.%s.dwells" % cls
        if "dwells" in own:
            k = own["dwells"]
            self.check(path, k, cls)
            if parent in self.schema.standard_classes:
                self.check(path, k, parent)
            return k
        source = cls if parent is None else parent
        path = "track_class.%s.dwells" % source
        decl = (self.class_table(source) or {}).get("dwells")
        k = self.schema.default(path, source) if decl is None else decl
        self.check(path, k, source)
        return k

    def declared_dwells(self):
        """{class: k_decl} of every used class (CH10 10.2.5): an undeclared nonstandard class is SCN_TRACK_CLASS, and
        X1 keeps track_class.<class>.dwells <= radar.max_dwells_per_look (CH10 10.5.2a), so k_decl lies in the
        MDL-RAD-DWELL-v1 range [1, min(5, radar.max_dwells_per_look)] of CH15 15.3.4."""
        k_max = self.get("radar.max_dwells_per_look")
        out = {}
        for cls in self.used_classes():
            if not self.class_known(cls):
                raise CfgError(EDFCAL_FILE, "%s: track class %s is not declared (SCN_TRACK_CLASS, CH10 10.2.5)"
                               % (self.what, cls))
            k = self.class_dwells(cls)
            if k > k_max:
                raise CfgError(EDFCAL_FILE, "%s: track_class.%s.dwells %d is outside the MDL-RAD-DWELL-v1 range "
                               "[1, %d] of radar.max_dwells_per_look (CFG_CROSS_KEY X1)" % (self.what, cls, k, k_max))
            out[cls] = k
        return out


# ------------------------------------------------------------------------------------------- Algorithm 15.1

class ClassRows:
    def __init__(self, cls, k, rows):
        self.cls = cls
        self.k = k
        self.rows = rows        # (band, lower_edge_m, far_edge_m, snr, p_look, T_us)


def check_grid(edges, rrx):
    if not 1 <= len(edges) <= BAND_COUNT_MAX:
        raise CfgError(EDFCAL_GRID, "edfcal.band_edges_m has %d values; 1 - 16 allowed" % len(edges))
    if not all(math.isfinite(e) for e in edges) or edges[0] != 0.0:
        raise CfgError(EDFCAL_GRID, "edfcal.band_edges_m does not start at 0")
    if any(not a < b for a, b in zip(edges, edges[1:])):
        raise CfgError(EDFCAL_GRID, "edfcal.band_edges_m does not increase strictly")
    if not edges[-1] < rrx:
        raise CfgError(EDFCAL_GRID, "edfcal.band_edges_m last value %s reaches the receive-window upper range %s m"
                       % (num_text(edges[-1]), num_text(rrx)))


def calibrate(entry, edges, schema):
    """EDF_CALIBRATE(t) of Algorithm 15.1: (world, class rows)."""
    world = World(schema, entry)
    t_min = max(PERIOD_RANGE_US[0], world.get("radar.min_set_interval_us"))
    if not t_min <= entry.target_period_us <= TARGET_PERIOD_MAX_US:
        raise CfgError(EDFCAL_FILE, "edfcal.table[%d].target_period_us %d is outside [%d, %d]"
                       % (entry.index, entry.target_period_us, t_min, TARGET_PERIOD_MAX_US))
    waveform = world.get("radar.waveform.id")
    world.check_waveform_table()
    tau_e = world.tau_e(waveform)
    t_d = world.get("radar.dwell_time_us")
    world.check_dwell_limits(t_d)
    world.check_search_grid(t_d)
    rrx = (C_MPS * (t_d / 1e6 - tau_e)) * 0.5
    pfa = world.get_float("radar_control.pfa_lin")
    fluctuation = world.get("models.MDL-TGT-RCSFLUCT-v1")
    combination = world.get("models.MDL-RAD-LOOKCOMB-v1")
    if fluctuation not in FLUCTUATION or combination not in ("NCI", "BLAIR-OR"):
        raise CfgError(EDFCAL_FILE, "%s: no N5 form for %s with %s" % (entry.world_scenario, fluctuation, combination))
    omega0 = positive_finite(link_constant(world), "%s: Omega_0" % entry.world_scenario)
    s_bs = positive_finite(broadside_sum(world), "%s: Sigma_bs(0)" % entry.world_scenario)
    r_stc = world.get_float("radar.stc.range_m")
    e_stc = world.get("radar.stc.exponent")
    dwells = world.declared_dwells()
    world.check_combinations(fluctuation, combination, dwells)
    out = []
    for cls in entry.classes:
        if cls not in dwells:
            raise CfgError(EDFCAL_FILE, "class %s is not in the world of %s" % (cls, entry.file))
        k = dwells[cls]
        check_grid(edges, rrx)
        rows = []
        for j, lower in enumerate(edges):
            far = edges[j + 1] if j + 1 < len(edges) else rrx
            snr = positive_finite(design_snr(omega0, tau_e, entry.design_rcs_m2, far, r_stc, e_stc, s_bs),
                                  "%s, class %s, band %d: the design SNR at %s m" % (entry.file, cls, j, num_text(far)))
            p = look_pd(snr, k, pfa, fluctuation, combination)
            rows.append((j, lower, far, snr, p, band_period_us(entry.target_period_us, p, t_min)))
        out.append(ClassRows(cls, k, rows))
    return world, waveform, out


def table_text(entry, edges, class_rows):
    """Table preset bytes (CH15 15.3.4 table-file format)."""
    lines = ["# SPDX-License-Identifier: MIT",
             "# %s -- shared static period table (CH15 15.3.4)" % entry.file,
             "# Written by tools/exp/edf_calibrate.py (INF-EDFCAL-v1). Do not edit by hand.",
             "[meta]",
             'kind = "PRESET"',
             'format_version = "1.0"',
             "title = " + toml_string(TABLE_TITLE.format(name=entry.name)),
             "description = " + toml_string(TABLE_DESCRIPTION.format(name=entry.name))]
    for c in class_rows:
        lines += ["",
                  "[alg.edf.%s]" % c.cls,
                  "band_edges_m = [" + ", ".join(toml_float(e) for e in edges) + "]",
                  "period_us = [" + ", ".join(str(r[5]) for r in c.rows) + "]",
                  "k = [" + ", ".join(str(c.k) for _ in c.rows) + "]"]
    return "\n".join(lines) + "\n"


def check_table(text, name):
    """Table-file format (CH15 15.3.4): [meta] and alg.edf.<class>.{band_edges_m, period_us, k} only, lengths equal
    to the boundary count, values in CH09 9.2.3; E-CFG EDFCAL_FILE otherwise."""
    try:
        doc = tomllib.loads(text)
    except tomllib.TOMLDecodeError as exc:
        raise CfgError(EDFCAL_FILE, "table %s is not TOML 1.0 (%s)" % (name, exc))
    if sorted(doc) != ["alg", "meta"]:
        raise CfgError(EDFCAL_FILE, "table %s: top-level keys %s, not [meta] and [alg.edf.<class>]" % (name, sorted(doc)))
    meta = doc["meta"]
    expected = {"kind": "PRESET", "format_version": "1.0", "title": TABLE_TITLE.format(name=name),
                "description": TABLE_DESCRIPTION.format(name=name)}
    if meta != expected or list(meta) != list(expected):
        raise CfgError(EDFCAL_FILE, "table %s: [meta] is not kind, format_version, title, description of table %s"
                       % (name, name))
    alg = doc["alg"]
    if list(alg) != ["edf"] or not isinstance(alg["edf"], dict) or not alg["edf"]:
        raise CfgError(EDFCAL_FILE, "table %s: [alg] holds other keys than alg.edf.<class>" % name)
    for cls, t in alg["edf"].items():
        where = "table %s, alg.edf.%s" % (name, cls)
        if not CLASS_RE.fullmatch(cls) or not isinstance(t, dict) or sorted(t) != sorted(TABLE_KEYS):
            raise CfgError(EDFCAL_FILE, "%s: keys other than band_edges_m, period_us, k" % where)
        edges, periods, ks = t["band_edges_m"], t["period_us"], t["k"]
        if not (isinstance(edges, list) and all(isinstance(e, float) and math.isfinite(e) for e in edges)
                and 1 <= len(edges) <= BAND_COUNT_MAX and edges[0] == 0.0
                and all(a < b for a, b in zip(edges, edges[1:]))):
            raise CfgError(EDFCAL_FILE, "%s.band_edges_m is not 0 = e_0 < e_1 < ... (1 - 16 values)" % where)
        for key, values, (lo, hi) in (("period_us", periods, PERIOD_RANGE_US), ("k", ks, TABLE_K_RANGE)):
            if not (isinstance(values, list) and len(values) == len(edges)
                    and all(is_int(v) and lo <= v <= hi for v in values)):
                raise CfgError(EDFCAL_FILE, "%s.%s: %d integers in [%d, %d] required" % (where, key, len(edges), lo, hi))


def csv_text(class_rows):
    """calibration_<name>.csv (CH15 15.3.4; CH12 INF-SERIAL-v1)."""
    lines = [",".join(CSV_COLUMNS)]
    for c in class_rows:
        for band, lower, far, snr, p, t_us in c.rows:
            lines.append(",".join([c.cls, str(band), num_text(lower), num_text(far), num_text(10.0 * math.log10(snr)),
                                   num_text(p), str(t_us), str(c.k)]))
    return "\n".join(lines) + "\n"


def code_identity():
    """(tag or None, commit) of the tree (CH02 2.10.2): git when the root holds .git, else SOURCE_COMMIT, else
    40 zeros without tag."""
    commit, tag = "", None
    git = shutil.which("git") if (REPO_ROOT / ".git").exists() else None
    if git:
        def run(*args):
            r = subprocess.run([git, "-C", str(REPO_ROOT), *args], capture_output=True, text=True)
            return r.stdout.strip() if r.returncode == 0 else ""
        commit = run("rev-parse", "HEAD")
        tag = run("describe", "--tags", "--exact-match", "HEAD") or None
    elif (REPO_ROOT / "SOURCE_COMMIT").is_file():
        lines = (REPO_ROOT / "SOURCE_COMMIT").read_text(encoding="utf-8").splitlines()
        commit = lines[0].strip() if lines else ""
        tag = lines[1].strip() if len(lines) > 1 and lines[1].strip() else None
    if not re.fullmatch(r"[0-9a-f]{40}", commit):
        commit, tag = "0" * 40, None
    return tag, commit


def record_json(entry, edges, settings_raw, world, waveform, class_rows, table_bytes, identity):
    """calibration_<name>.json (CH15 15.3.4 record fields, in table order)."""
    tag, commit = identity
    record = {
        "table_file": entry.file,
        "table_sha256": sha256_hex(table_bytes),
        "world_scenario": entry.world_scenario,
        "world_scenario_sha256": sha256_hex(world.raw),
        "set": [{"key": s["key"], "value": s["value"]} for s in entry.sets],
        "waveform": waveform,
        "classes": [{"class": c.cls, "k": c.k} for c in class_rows],
        "edfcal": {"band_edges_m": list(edges)},
        "edfcal_sha256": sha256_hex(settings_raw),
        "design_rcs_m2": entry.design_rcs_m2,
        "target_period_us": entry.target_period_us,
        "tool": {"code_tag": tag, "code_commit": commit},
    }
    return json_value(record) + "\n"


def build_outputs(settings_path):
    """{relative output path: bytes} of every entry, in file order."""
    schema = Schema(REPO_ROOT)
    settings = parse_settings(settings_path, schema)
    identity = code_identity()
    outputs = {}
    for entry in settings.entries:
        world, waveform, class_rows = calibrate(entry, settings.band_edges, schema)
        text = table_text(entry, settings.band_edges, class_rows)
        check_table(text, entry.name)
        table_bytes = text.encode("utf-8")
        outputs[entry.file] = table_bytes
        outputs["%s/calibration_%s.csv" % (RECORD_DIR, entry.name)] = csv_text(class_rows).encode("utf-8")
        outputs["%s/calibration_%s.json" % (RECORD_DIR, entry.name)] = record_json(
            entry, settings.band_edges, settings.raw, world, waveform, class_rows, table_bytes, identity).encode("utf-8")
    return outputs


def main(argv=None):
    ap = argparse.ArgumentParser(description="EXP-CAL: shared static period tables (CH15 15.3.4, INF-EDFCAL-v1)")
    ap.add_argument("settings", help="calibration settings, e.g. experiments/exp_cal/edfcal.toml")
    ap.add_argument("--out", required=True, help="output root: tables at <file>, records under results/EXP-CAL/")
    args = ap.parse_args(argv)
    try:
        outputs = build_outputs(pathlib.Path(args.settings))
    except CfgError as exc:
        print("E-CFG %s" % exc, file=sys.stderr)
        return 2
    except NumError as exc:
        print("E-NUM %s" % exc, file=sys.stderr)
        return 1
    out = pathlib.Path(args.out)
    try:
        for rel, data in outputs.items():
            dest = out / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
            print("wrote %s" % rel)
    except OSError as exc:
        print("E-IO %s" % exc, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
