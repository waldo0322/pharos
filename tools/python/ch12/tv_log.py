#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""PHAROS specification, chapter 12: generator of the test vectors TV-LOG-001 - TV-LOG-004 and TV-LOG-006 - TV-LOG-011.

Usage (repository root):  python -I tools/python/ch12/tv_log.py <out_dir>

Every sample value is data in this file. The script reads no other input (no chapter text, no earlier
vector file) and uses the Python standard library only. It writes
  <out_dir>/tests/vectors/TV-LOG-nnn.toml   (CH14 14.1.6 vector files)
  <out_dir>/tv_log_blocks.md                (the tables and text blocks quoted in CH12)
Repository location: tools/python/ch12/tv_log.py. Independent check: tools/python/ch12/check_tv_log.py.
The Korean table headings and sample texts of the blocks are written as Unicode escapes (appendix F F.10.4 rule 2).
"""
import hashlib, math, os, struct, sys
from decimal import Decimal

# --------------------------------------------------------------------------- serialisation (CH12 12.2)

def sha(b):
    return hashlib.sha256(b if isinstance(b, bytes) else b.encode('utf-8')).hexdigest()


def _shortest(x):
    """Shortest round trip decimal digits D and exponent q with |x| = D * 10^q (Python repr is shortest)."""
    _, digits, exp = Decimal(repr(abs(x))).as_tuple()
    ds = ''.join(map(str, digits)).lstrip('0')
    t = len(ds) - len(ds.rstrip('0'))
    return ds.rstrip('0'), exp + t


def txt(x):
    """EQ-12-001: text of a finite binary64 (std::to_chars without a format argument)."""
    x = float(x)
    if math.isnan(x) or math.isinf(x):
        raise ValueError('E-NUM')
    if x == 0.0:
        return '0'
    s = '-' if x < 0 else ''
    ds, q = _shortest(x)
    if q >= 0:
        F = str(int(abs(x)))                      # exact integer value (12.2.2)
    else:
        n = len(ds)
        F = ds[:n + q] + '.' + ds[n + q:] if -q < n else '0.' + '0' * (-q - n) + ds
    e = q + len(ds) - 1
    E = ds[0] + ('.' + ds[1:] if len(ds) > 1 else '') + 'e' + ('-' if e < 0 else '+') + '%02d' % abs(e)
    return s + (F if len(F) <= len(E) else E)


def toml_txt(x):
    """12.2.4: TOML float text."""
    t = txt(x)
    return t if ('.' in t or 'e' in t) else t + '.0'


def es_num(x):
    """RFC 8785 sec. 3.2.2.3 (ECMAScript Number to String)."""
    x = float(x)
    if x == 0.0:
        return '0'
    s = '-' if x < 0 else ''
    ds, q = _shortest(x)
    k = len(ds); n = q + k
    if k <= n <= 21:
        r = ds + '0' * (n - k)
    elif 0 < n <= 21:
        r = ds[:n] + '.' + ds[n:]
    elif -6 < n <= 0:
        r = '0.' + '0' * (-n) + ds
    else:
        e = n - 1
        r = ds[0] + ('.' + ds[1:] if k > 1 else '') + 'e' + ('-' if e < 0 else '+') + str(abs(e))
    return s + r


def jstr(s):
    out = ['"']
    for ch in s:
        o = ord(ch)
        if ch == '"': out.append('\\"')
        elif ch == '\\': out.append('\\\\')
        elif o == 8: out.append('\\b')
        elif o == 9: out.append('\\t')
        elif o == 10: out.append('\\n')
        elif o == 12: out.append('\\f')
        elif o == 13: out.append('\\r')
        elif o < 0x20: out.append('\\u%04x' % o)
        else: out.append(ch)
    out.append('"')
    return ''.join(out)


def u16key(k):
    return k.encode('utf-16-be')


def jcs(v):
    """RFC 8785 canonical JSON (12.7.3)."""
    if v is None: return 'null'
    if v is True: return 'true'
    if v is False: return 'false'
    if isinstance(v, str): return jstr(v)
    if isinstance(v, int): return str(v)
    if isinstance(v, float): return es_num(v)
    if isinstance(v, list): return '[' + ','.join(jcs(x) for x in v) + ']'
    if isinstance(v, dict):
        return '{' + ','.join(jstr(k) + ':' + jcs(v[k]) for k in sorted(v, key=u16key)) + '}'
    raise TypeError(type(v))


def pretty(v, ind=0):
    """12.2.3 writer: two-space indent, one member or element per line, ': ', EQ-12-001 numbers.
    Member order is the order of the Python dict (schema order, or UTF-16 order for data-named maps)."""
    sp = '  ' * ind
    if isinstance(v, dict):
        if not v: return '{}'
        return '{\n' + ',\n'.join(sp + '  ' + jstr(k) + ': ' + pretty(x, ind + 1) for k, x in v.items()) + '\n' + sp + '}'
    if isinstance(v, list):
        if not v: return '[]'
        return '[\n' + ',\n'.join(sp + '  ' + pretty(x, ind + 1) for x in v) + '\n' + sp + ']'
    if v is None: return 'null'
    if v is True: return 'true'
    if v is False: return 'false'
    if isinstance(v, int): return str(v)
    if isinstance(v, float): return txt(v)
    if isinstance(v, str): return jstr(v)
    raise TypeError(type(v))


def deep_sort(v):
    """Sort data-named maps by UTF-16 code units, recursively (12.2.3)."""
    if isinstance(v, dict):
        return {k: deep_sort(v[k]) for k in sorted(v, key=u16key)}
    if isinstance(v, list):
        return [deep_sort(x) for x in v]
    return v


def csv_cell(v):
    if v is None: return ''
    if v is True: return '1'
    if v is False: return '0'
    if isinstance(v, int): return str(v)
    if isinstance(v, float): return txt(v)
    return v


def csv_text(cols, rows):
    out = ','.join(cols) + '\n'
    for r in rows:
        assert len(r) == len(cols), (cols[:3], len(r), len(cols))
        out += ','.join(csv_cell(v) for v in r) + '\n'
    return out


def example_hash(text):
    """Format-example hash: SHA-256 of an ASCII label (the label is named in CH12)."""
    return sha(text.encode('ascii'))

# --------------------------------------------------------------------------- TV-LOG-001 (12.2.2)

TV001 = [
    ('0000000000000000', '0'), ('8000000000000000', '−0'), ('3fb999999999999a', '0.1'), ('4059000000000000', '100'),
    ('3e7ad7f29abcaf48', '1e−7'), ('4341c37937e08000', '1e16'), ('0000000000000001', '5e−324'),
    ('7fefffffffffffff', '\uCD5C\uB300 \uC720\uD55C\uAC12'), ('40c3880000000000', '10⁴'), ('40f86a0000000000', '10⁵'),
    ('3f50624dd2f1a9fc', '0.001'), ('3f1a36e2eb1c432d', '0.0001'), ('40fe240c9fbe76c9', '123456.789'),
    ('c004000000000000', '−2.5'), ('4132d68700000000', '1234567'), ('3eb92a737110e454', '1.5e−6'),
    ('402ba18a998fffa0', '$-\\ln10^{-6}$'), ('4340000000000000', '$2^{53}$'), ('430c6bf526340000', '10¹⁵'),
    ('3fd5555555555555', '1/3'), ('0010000000000000', '\uCD5C\uC18C \uC815\uADDC\uC218'), ('441ac53a7e04bcda', '1.2345678901234568e20'),
    ('43b0000000000010', '$2^{60}+2^{12}$'), ('4480f0cf064dd592', '10²²'), ('bf201f31f46ed246', '−0.000123'),
    ('3f91df46a2529d39', 'π/180'), ('3fa999999999999a', '0.05'), ('41b1de784a000000', '299792458'),
    ('410095cee147ae14', '135865.86'), ('3f90624dd2f1a9fc', '0.016'), ('415854a640000000', '6378137'),
]


def f_of_hex(h):
    return struct.unpack('>d', bytes.fromhex(h))[0]

# --------------------------------------------------------------------------- TV-LOG-002 (12.7.3)

TV002_INPUT = {
    'run': {'master_seed': '20261023', 'index': '7'},
    'radar': {'dwell_time_us': '1000', 'pfa': 1e-06, 'pattern': {'angle_arg': 'BE-SEPARABLE'}},
    'logging': {'level': 'L1', 'detail_runs_per_cell': '2'},
    'target': [{'rcs_mean_m2': 1.0, 'cue_range_m': 135000.0, 'name': 'Aé"x'}],
    'evaluation': {'lost': {'bw_source': 'MODEL'}, 'misassoc_count': '3'},
    'z_float_examples': [1e21, 1e20, 1e-7, 0.000001, 100.0, -0.0, 5e-324, 0.1, 123456.789],
}


def prune(obj, keys):
    """EQ-12-013 prune: delete the leaves whose path is in keys ('a.b' or 'a.*'), then empty objects."""
    def rec(o, path):
        if isinstance(o, dict):
            out = {}
            for k, v in o.items():
                p = path + [k]
                d = '.'.join(p)
                if d in keys or any(d.startswith(x[:-1]) for x in keys if x.endswith('.*')):
                    continue
                w = rec(v, p)
                if isinstance(w, dict) and not w and isinstance(v, dict):
                    continue
                out[k] = w
            return out
        return o
    return rec(obj, [])

# --------------------------------------------------------------------------- TV-LOG-003 records (12.8.3)

LAYOUT = {   # (stream, record) -> (rec code, [(field, type)]); types u8 u16 u32 i32 u64 i64 f64 str f64[n] i64[n] f64[@f]
    ('truth', 'SAMPLE'): (1, [('target_id', 'u32'), ('t_us', 'i64'), ('p_enu_m', 'f64[3]'), ('v_enu_mps', 'f64[3]'),
                              ('a_enu_mps2', 'f64[3]')]),
    ('truth', 'SPAWN'): (2, [('target_id', 'u32'), ('t_us', 'i64'), ('class', 'u16'), ('rcs_mean_m2', 'f64'),
                             ('p_enu_m', 'f64[3]'), ('v_enu_mps', 'f64[3]')]),
    ('timeline', 'DWELL'): (1, [('start_us', 'i64'), ('end_us', 'i64'), ('task_kind', 'u16'), ('track_id', 'u32'),
                                ('job_id', 'u64'), ('idx', 'u8'), ('k', 'u8'), ('waveform', 'u8'), ('combine', 'u16'),
                                ('b_hat_rad', 'f64'), ('e_hat_rad', 'f64'), ('r_hat_m', 'f64'), ('gate_half_m', 'f64'),
                                ('threshold_lin', 'f64')]),
    ('timeline', 'JOB'): (2, [('t_us', 'i64'), ('job_id', 'u64'), ('task_kind', 'u16'), ('track_id', 'u32'),
                              ('state', 'u16'), ('end_cause', 'u16'), ('release_us', 'i64'), ('deadline_us', 'i64'),
                              ('start_us', 'i64'), ('end_us', 'i64'), ('k', 'u8'), ('clamped', 'u8')]),
    ('meas', 'DET'): (1, [('det_id', 'u64'), ('start_us', 'i64'), ('idx', 'u8'), ('k_int', 'u8'), ('bin', 'i32'),
                          ('snr_lin', 'f64'), ('range_m', 'f64'), ('b_rad', 'f64'), ('e_rad', 'f64'), ('r_b_lin', 'f64'),
                          ('r_e_lin', 'f64'), ('sigma_r_m', 'f64'), ('sigma_b_rad', 'f64'), ('sigma_e_rad', 'f64'),
                          ('rho_be', 'f64'), ('t_meas_us', 'i64'), ('angle_src', 'u16'), ('domain_warn', 'u8'),
                          ('provenance', 'u32'), ('merged', 'u8'), ('false_alarm', 'u8'), ('n_contrib', 'u8')]),
    ('meas', 'TRUTH_ROW'): (2, [('start_us', 'i64'), ('idx', 'u8'), ('target_id', 'u32'), ('t_truth_us', 'i64'),
                                ('range_m', 'f64'), ('b_rad', 'f64'), ('e_rad', 'f64'), ('vr_mps', 'f64'), ('bin', 'i32'),
                                ('rcs_m2', 'f64'), ('snr_mean_lin', 'f64'), ('snr_inst_lin', 'f64'), ('sigma_lin', 'f64'),
                                ('pointing_loss_db', 'f64'), ('scan_gain_db', 'f64'), ('doppler_loss_db', 'f64'),
                                ('illum', 'u32'), ('has_obs', 'u8'), ('obs_snr_lin', 'f64')]),
    ('track', 'UPDATE'): (2, [('track_id', 'u32'), ('t_post_us', 'i64'), ('det_id', 'u64'), ('opportunistic', 'u8'),
                              ('x', 'f64[6]'), ('P_ut', 'f64[21]'), ('n_modes', 'u8'), ('mu', 'f64[@n_modes]'),
                              ('has_p', 'u8'), ('p_exist', 'f64'), ('nis', 'f64')]),
    ('track', 'MISS'): (3, [('track_id', 'u32'), ('t_us', 'i64'), ('job_id', 'u64'), ('has_p', 'u8'), ('p_exist', 'f64'),
                            ('pd_hat_used', 'f64'), ('cons_miss', 'i32')]),
    ('track', 'INIT_STATE'): (6, [('track_id', 'u32'), ('t_post_us', 'i64'), ('x', 'f64[6]'), ('P_ut', 'f64[21]')]),
    ('eval', 'EVENT'): (1, [('t_us', 'i64'), ('t_evt_us', 'i64'), ('kind', 'u16'), ('target_id', 'u32'), ('track_id', 'u32'),
                            ('cause', 'u16'), ('sub', 'u16'), ('sub_cov', 'u16'), ('axes', 'u8'), ('has_err', 'u8'),
                            ('dr_m', 'f64'), ('db_rad', 'f64'), ('de_rad', 'f64'), ('thb_rad', 'f64'), ('the_rad', 'f64'),
                            ('dn', 'f64'), ('swap_to', 'u32')]),
    ('eval', 'TARGET'): (2, [('target_id', 'u32'), ('class', 'u16'), ('class_id', 'str'), ('weight', 'f64'),
                             ('decl_waveform', 'u8'), ('rcs_mean_m2', 'f64'), ('t_spawn_us', 'i64'), ('t_end_us', 'i64'),
                             ('end_reason', 'u16'), ('t_cue_us', 'i64'), ('t_in_us', 'i64'), ('t_out_g_us', 'i64'),
                             ('out_reason', 'u16'), ('state', 'u16'), ('cause', 'u16'), ('sub', 'u16'), ('sub_cov', 'u16'),
                             ('t_evt_us', 'i64'), ('primary_track_id', 'u32'), ('t_conf_us', 'i64'), ('t_mis_us', 'i64'),
                             ('n_swap', 'i32'), ('t_f1_us', 'i64'), ('t_del_us', 'i64'), ('del_reason', 'u16'),
                             ('lambda_del_us', 'i64'), ('lambda_vis_us', 'i64'), ('waste_time_us', 'i64'),
                             ('waste_energy_j', 'f64'), ('tc', 'f64'), ('n_acc', 'i64'), ('sse_pos_m2', 'f64'),
                             ('sse_vel_m2ps2', 'f64'), ('n_man', 'u8'), ('sse_pos_man_m2', 'f64[@n_man]'),
                             ('n_acc_man', 'i64[@n_man]'), ('n_pt', 'i64'), ('sse_ptr_m2', 'f64'), ('sse_ptx_m2', 'f64'),
                             ('sum_nu', 'f64'), ('sum_ploss_db', 'f64'), ('sum_nees3', 'f64'), ('sum_nees6', 'f64'),
                             ('n_nees', 'i64'), ('sum_nis', 'f64'), ('n_nis', 'i64'), ('n_looks', 'i64'), ('energy_j', 'f64'),
                             ('radar_time_s', 'f64'), ('has_cost', 'u8'), ('e_bar_jps', 'f64'), ('t_bar', 'f64'), ('c1', 'f64'),
                             ('c2', 'f64'), ('t_samp_s', 'f64'),
                             ('n_dl_miss', 'i32'), ('n_pl', 'i32'), ('sse_vel_man_m2ps2', 'f64[@n_man]'),
                             ('t_ref_us', 'i64'), ('covexit_residual_us', 'i64'), ('tc_any', 'f64'),
                             ('n_grid_cov', 'i64'), ('n_lowelev', 'i64'), ('sse_acc_m2ps4', 'f64'), ('n_grid', 'i64'),
                             ('sse_pos_grid_m2', 'f64'), ('sse_vel_grid_m2ps2', 'f64'), ('sse_acc_grid_m2ps4', 'f64'),
                             ('n_man_on', 'i32'), ('n_man_undet', 'i32'), ('sum_lambda_man_us', 'i64'), ('n_norow', 'i32')]),
    ('eval', 'METRIC'): (3, [('e', 'u32'), ('metric', 'str'), ('group', 'str'), ('form', 'u16'), ('defined', 'u8'),
                             ('a', 'f64'), ('b', 'f64'), ('y', 'f64'), ('n', 'i64')]),
    ('eval', 'QUANT'): (4, [('e', 'u32'), ('n_pairs', 'u32'), ('pairs', 'pairs')]),
}
FMT = {'u8': '<B', 'u16': '<H', 'u32': '<I', 'i32': '<i', 'u64': '<Q', 'i64': '<q'}


def f64b(x):
    return b'\x00' * 8 if x == 0 else struct.pack('<d', x)     # -0.0 is encoded as +0.0


def encode(stream, name, v):
    code, fields = LAYOUT[(stream, name)]
    b = struct.pack('<H', code)
    for f, t in fields:
        x = v[f]
        if t in FMT: b += struct.pack(FMT[t], x)
        elif t == 'f64': b += f64b(x)
        elif t == 'str':
            e = x.encode('utf-8'); b += struct.pack('<I', len(e)) + e
        elif t == 'pairs':
            assert len(x) == v['n_pairs']
            for val, cnt in x: b += f64b(val) + struct.pack('<Q', cnt)
        elif t.startswith('f64[') or t.startswith('i64['):
            n = t[4:-1]
            n = v[n[1:]] if n.startswith('@') else int(n)
            assert len(x) == n, (f, len(x), n)
            for y in x: b += f64b(y) if t[0] == 'f' else struct.pack('<q', y)
        else:
            raise ValueError(t)
    return b


def frame(b):
    return struct.pack('<I', len(b)) + b


def stream_bytes(name, recs):
    return frame(('%s/1' % name).encode('ascii')) + b''.join(frame(r) for r in recs)


Z3 = [0.0, 0.0, 0.0]
# Waveform 8 tracking gate of the sample (CH06 6.6, EQ-06-011, EQ-06-038): bin spacing 90 m, gate half length 775 m,
# GATE-RELATIVE gives J = rd[775/90] = 9 and 2J + 1 = 19 bins; a target at the gate centre (j = 0) has bin index b = J.
DR_W8 = 90.0
GATE_J_W8 = int(math.floor(775.0 / DR_W8 + 0.5))
N_BINS_GATE_W8 = 2 * GATE_J_W8 + 1
GATE_BIN_W8 = GATE_J_W8
SIGMA_R_W8 = DR_W8 / math.sqrt(12.0)                 # sigma_R = dr / sqrt(12), one division of binary64 values
P_INIT =[2500.0, 0, 0, 0, 0, 0, 2500.0, 0, 0, 0, 0, 2500.0, 0, 0, 0, 10000.0, 0, 0, 10000.0, 0, 10000.0]
P_UPD = [100.0, 0, 0, 10.0, 0, 0, 100.0, 0, 0, 10.0, 0, 400.0, 0, 0, 20.0, 25.0, 0, 0, 25.0, 0, 25.0]
NOERR = dict(axes=0, has_err=0, dr_m=0.0, db_rad=0.0, de_rad=0.0, thb_rad=0.0, the_rad=0.0, dn=0.0, swap_to=0xFFFFFFFF)
TARGET0 = dict(
    target_id=0, **{'class': 1}, class_id='aircraft', weight=1.0, decl_waveform=8, rcs_mean_m2=1.0, t_spawn_us=0,
    t_end_us=4000000, end_reason=3, t_cue_us=1000000, t_in_us=0, t_out_g_us=4000000, out_reason=6, state=2, cause=0,
    sub=19, sub_cov=0, t_evt_us=4000000, primary_track_id=1, t_conf_us=1001000, t_mis_us=-1, n_swap=0, t_f1_us=-1,
    t_del_us=4000000, del_reason=10, lambda_del_us=-1, lambda_vis_us=-1, waste_time_us=0, waste_energy_j=0.0,
    tc=0.74975, n_acc=2, sse_pos_m2=1.125, sse_vel_m2ps2=0.5, n_man=2, sse_pos_man_m2=[0.0, 0.0], n_acc_man=[0, 0],
    n_pt=2, sse_ptr_m2=84.5, sse_ptx_m2=60.5, sum_nu=0.0064, sum_ploss_db=0.125, sum_nees3=0.025, sum_nees6=0.04,
    n_nees=2, sum_nis=0.8333333333333334, n_nis=2, n_looks=3, energy_j=468.0, radar_time_s=0.005, has_cost=1,
    e_bar_jps=117.0, t_bar=0.00125, c1=118.25, c2=242.0, t_samp_s=1.3333333333333333,
    n_dl_miss=0, n_pl=2, sse_vel_man_m2ps2=[0.0, 0.0],
    t_ref_us=1000000, covexit_residual_us=-1, tc_any=0.74975, n_grid_cov=80, n_lowelev=0,
    sse_acc_m2ps4=0.03125, n_grid=59, sse_pos_grid_m2=88.5, sse_vel_grid_m2ps2=14.75, sse_acc_grid_m2ps4=0.921875,
    n_man_on=0, n_man_undet=0, sum_lambda_man_us=0, n_norow=0)

RECORDS = [   # (stream, record, description in the CH12 table, field values), in stream order
    ('truth', 'SPAWN', '\uD45C\uC801 0, $t$ = 0, AIRCRAFT, RCS 1, $\\mathbf p$ = (10000, 60000, 3000), $\\mathbf v$ = (−150, 0, 0)',
     dict(target_id=0, t_us=0, **{'class': 1}, rcs_mean_m2=1.0, p_enu_m=[10000.0, 60000.0, 3000.0], v_enu_mps=[-150.0, 0.0, 0.0])),
    ('truth', 'SAMPLE', '\uD45C\uC801 0, $t$ = 0, \uC704\uC640 \uAC19\uC740 $\\mathbf p$, $\\mathbf v$, $\\mathbf a$ = 0',
     dict(target_id=0, t_us=0, p_enu_m=[10000.0, 60000.0, 3000.0], v_enu_mps=[-150.0, 0.0, 0.0], a_enu_mps2=Z3)),
    ('truth', 'SAMPLE', '\uD45C\uC801 0, $t$ = 50 000, $\\mathbf p$ = (9992.5, 60000, 3000)',
     dict(target_id=0, t_us=50000, p_enu_m=[9992.5, 60000.0, 3000.0], v_enu_mps=[-150.0, 0.0, 0.0], a_enu_mps2=Z3)),
    ('timeline', 'DWELL', '2 000 000–2 001 000, TRACK, \uD2B8\uB799 1, job 2, $i$ = 0, $k$ = 2, \uD30C\uD615 8, BLAIR-OR, (0.1625, 0.0495, 61010), 775, $-\\ln10^{-6}$',
     dict(start_us=2000000, end_us=2001000, task_kind=1, track_id=1, job_id=2, idx=0, k=2, waveform=8, combine=1,
          b_hat_rad=0.1625, e_hat_rad=0.0495, r_hat_m=61010.0, gate_half_m=775.0, threshold_lin=13.815510557964274)),
    ('timeline', 'DWELL', '\uAC19\uC740 look\uC758 $i$ = 1',
     dict(start_us=2001000, end_us=2002000, task_kind=1, track_id=1, job_id=2, idx=1, k=2, waveform=8, combine=1,
          b_hat_rad=0.1625, e_hat_rad=0.0495, r_hat_m=61010.0, gate_half_m=775.0, threshold_lin=13.815510557964274)),
    ('timeline', 'JOB', '$t$ = 2 002 000, job 2, DONE, $r_j$ = 2 000 000, $d_j$ = 3 000 000, $s_j$ = 2 000 000, $f_j$ = 2 002 000',
     dict(t_us=2002000, job_id=2, task_kind=1, track_id=1, state=1, end_cause=0, release_us=2000000, deadline_us=3000000,
          start_us=2000000, end_us=2002000, k=2, clamped=0)),
    ('meas', 'DET', '\uAC80\uCD9C 2, bin 9, $\\Re$ = 52.75, $r$ = 61005, \uCD9C\uCC98 \uD45C\uC801 0',
     dict(det_id=2, start_us=2000000, idx=0, k_int=1, bin=GATE_BIN_W8, snr_lin=52.75, range_m=61005.0, b_rad=0.16245,
          e_rad=0.04952, r_b_lin=0.0125, r_e_lin=-0.004, sigma_r_m=SIGMA_R_W8, sigma_b_rad=0.00075, sigma_e_rad=0.0008,
          rho_be=0.0, t_meas_us=2000000, angle_src=1, domain_warn=0, provenance=0, merged=0, false_alarm=0, n_contrib=1)),
    ('meas', 'TRUTH_ROW', 'dwell 0, \uD45C\uC801 0, RCS 0.8125, $\\bar\\Re$ = 58.5, $\\Sigma$ = 0.9921875, $L_p$ = 0.0625 dB, has_obs = 1',
     dict(start_us=2000000, idx=0, target_id=0, t_truth_us=2000000, range_m=61003.5, b_rad=0.16241, e_rad=0.04949,
          vr_mps=-24.5, bin=GATE_BIN_W8, rcs_m2=0.8125, snr_mean_lin=58.5, snr_inst_lin=46.25, sigma_lin=0.9921875,
          pointing_loss_db=0.0625, scan_gain_db=-0.125, doppler_loss_db=0.0, illum=1, has_obs=1,
          obs_snr_lin=52.75)),
    ('track', 'INIT_STATE', '\uD2B8\uB799 1, $t_{post}$ = 1 000 000, $\\mathbf x$ = (9852, 60004, 2996, −148, 1, 0), $\\mathbf P$ \uB300\uAC01 (2500, 2500, 2500, 10000, 10000, 10000)',
     dict(track_id=1, t_post_us=1000000, x=[9852.0, 60004.0, 2996.0, -148.0, 1.0, 0.0], P_ut=[float(p) for p in P_INIT])),
    ('track', 'UPDATE', '\uD2B8\uB799 1, $t_{post}$ = 2 000 000, \uAC80\uCD9C 2, \uBAA8\uB4DC 2\uAC1C(0.9, 0.1), `has_p` = 1, $p$ = 0.995',
     dict(track_id=1, t_post_us=2000000, det_id=2, opportunistic=0, x=[9850.25, 60010.5, 2995.0, -149.5, 0.25, -0.125],
          P_ut=[float(p) for p in P_UPD], n_modes=2, mu=[0.9, 0.1], has_p=1, p_exist=0.995, nis=1.25)),
    ('track', 'MISS', '\uD2B8\uB799 1, $t$ = 3 002 000, job 3, `has_p` = 1, $p$ = 0.9, $\\hat P_D$ = 0.85, \uC5F0\uC18D miss 1',
     dict(track_id=1, t_us=3002000, job_id=3, has_p=1, p_exist=0.9, pd_hat_used=0.85, cons_miss=1)),
    ('eval', 'EVENT', 'EVAL_COV_ENTER, \uD45C\uC801 0, t = 0',
     dict(t_us=0, t_evt_us=0, kind=1, target_id=0, track_id=0, cause=0, sub=0, sub_cov=0, **NOERR)),
    ('eval', 'EVENT', 'EVAL_PRIMARY, \uD45C\uC801 0, \uD2B8\uB799 1, t = 1 001 000',
     dict(t_us=1001000, t_evt_us=1001000, kind=2, target_id=0, track_id=1, cause=0, sub=0, sub_cov=0, **NOERR)),
    ('eval', 'EVENT', 'EVAL_CENSOR, \uD45C\uC801 0, \uD2B8\uB799 1, SCENARIO_END, t = 4 000 000',
     dict(t_us=4000000, t_evt_us=4000000, kind=6, target_id=0, track_id=1, cause=0, sub=19, sub_cov=0, **NOERR)),
    ('eval', 'TARGET', '\uD45C\uC801 0, CENSORED, \uD3C9\uAC00 0–4 000 000, \uC8FC \uD2B8\uB799 1, \uD074\uB798\uC2A4 \uC774\uB984 `aircraft`, $t_{ref}$ = 1 000 000, \uACA9\uC790 \uD45C\uBCF8 59', TARGET0),
    ('eval', 'METRIC', 'FAIL_FRAC RATIO', dict(e=1, metric='FAIL_FRAC', group='ALL', form=1, defined=1, a=0.0, b=1.0, y=0.0, n=1)),
    ('eval', 'METRIC', 'RMSE_POS_M RMS', dict(e=10, metric='RMSE_POS_M', group='ALL', form=2, defined=1, a=1.125, b=2.0, y=0.0, n=2)),
    ('eval', 'METRIC', 'LATENESS_Q0_US QUANT', dict(e=28, metric='LATENESS_Q0_US', group='ALL', form=4, defined=1, a=0.0, b=0.0, y=0.0, n=2)),
    ('eval', 'METRIC', 'N_TARGETS COUNT', dict(e=0, metric='N_TARGETS', group='ALL', form=5, defined=1, a=0.0, b=0.0, y=0.0, n=1)),
    ('eval', 'QUANT', 'e = 28, (−998 000, 2)', dict(e=28, n_pairs=1, pairs=[[-998000.0, 2]])),
]
FIXED_LEN = {('truth', 'SAMPLE'): 86, ('truth', 'SPAWN'): 72, ('timeline', 'DWELL'): 77, ('timeline', 'JOB'): 62,
             ('meas', 'DET'): 122, ('meas', 'TRUTH_ROW'): 128, ('track', 'MISS'): 43, ('track', 'INIT_STATE'): 230,
             ('eval', 'EVENT'): 88}
ORDER = ['truth', 'timeline', 'meas', 'track', 'eval']


def tv003():
    enc = []
    for s, n, d, v in RECORDS:
        b = encode(s, n, v)
        if (s, n) in FIXED_LEN: assert len(b) == FIXED_LEN[(s, n)], (s, n, len(b))
        if n == 'UPDATE': assert len(b) == 257 + 8 * v['n_modes']
        if n == 'TARGET': assert len(b) == 449 + len(v['class_id'].encode()) + 24 * v['n_man']
        if n == 'METRIC': assert len(b) == 49 + len(v['metric']) + len(v['group'])
        if n == 'QUANT': assert len(b) == 10 + 16 * v['n_pairs']
        enc.append((s, n, d, b))
    st = {}; cat = b''
    for s in ORDER:
        recs = [b for ss, n, d, b in enc if ss == s]
        sb = stream_bytes(s, recs); h = sha(sb)
        st[s] = (len(recs), len(sb), h); cat += bytes.fromhex(h)
    return enc, st, sha(cat)

# --------------------------------------------------------------------------- TV-LOG-004 CSV (12.3 - 12.6)

def cov_cols(prefix=''):
    return [prefix + 'cov_%d%d' % (a, b) for a in range(6) for b in range(a, 6)]


COLS = {
    'events.csv': ['run', 't_us', 'event', 'qclass', 'source', 'target_id', 'track_id', 'job_id', 'det_id', 'reason', 'code',
                   'i1', 'i2', 'f1', 'f2', 'f3', 'tag'],
    'dwells.csv': ['run', 'start_us', 'end_us', 'idx', 'k', 'look_start_us', 'task_kind', 'track_id', 'job_id', 'waveform',
                   'combine', 'b_hat_rad', 'e_hat_rad', 'r_hat_m', 'gate_half_m', 'threshold_lin', 'energy_j', 'n_bins_gate',
                   'n_bins_computed', 'n_det', 'n_rows', 'row', 'truth_target_id', 'truth_bound', 'truth_in_gate',
                   'truth_gate_reason', 'truth_t_us', 'truth_range_m', 'truth_b_rad', 'truth_e_rad', 'truth_vr_mps',
                   'truth_bin', 'truth_rcs_m2', 'truth_snr_mean_lin', 'truth_snr_inst_lin', 'truth_sigma_lin',
                   'truth_pointing_loss_db', 'truth_scan_gain_db', 'truth_doppler_loss_db', 'truth_illum',
                   'truth_obs_snr_lin', 'truth_bin_det', 'truth_det_id', 'truth_n_contrib', 'truth_merged'],
    'detections.csv': ['run', 'det_id', 'start_us', 'idx', 'look_start_us', 'job_id', 'task_kind', 'track_id', 'k_int', 'bin',
                       'range_m', 'snr_lin', 'r_e_lin', 'r_b_lin', 'e_rad', 'b_rad', 'sigma_e_rad', 'sigma_b_rad', 'rho_be',
                       'sigma_r_m', 't_meas_us', 'angle_src', 'domain_warn', 'assoc', 'assoc_track_id', 'truth_provenance',
                       'truth_merged', 'truth_false_alarm', 'truth_n_contrib'],
    'looks.csv': (['run', 'job_id', 'task_kind', 'track_id', 'look_no', 'job_state', 'end_cause', 't_req_us', 'release_req_us',
                   'release_us', 'deadline_us', 'start_us', 'end_us', 't_term_us', 'lateness_us', 'start_delay_us',
                   'interval_us', 'rel_deadline_us', 'k', 'clamped', 'next_release_us', 'next_deadline_us', 'next_k',
                   'next_waveform', 'n_decisions', 'wf0', 'wf1', 'wf2', 'wf3', 'wf4', 'wf5', 'combine', 'aim_t_us', 'aim_r_m',
                   'aim_b_rad', 'aim_e_rad', 'threshold_lin', 'detected', 'n_det_assigned', 'det_id', 'y0_lin', 'y1_lin',
                   'y2_lin', 'y3_lin', 'y4_lin', 'y5_lin', 'snr_lin', 'nis', 'nis_dim', 'meas_t_us', 'meas_r_m', 'meas_b_rad',
                   'meas_e_rad', 'sigma_r_m', 'sigma_b_rad', 'sigma_e_rad', 'rho_be', 'innov_r_m', 'innov_b_rad',
                   'innov_e_rad', 't_post_us', 'x_e_m', 'x_n_m', 'x_u_m', 'v_e_mps', 'v_n_mps', 'v_u_mps'] + cov_cols()
                  + ['mu_0', 'mu_1', 'mu_2', 'p_exist', 'pd_hat_used', 'cons_miss', 'n_opp_updates', 'deleted',
                     'delete_reason', 'truth_target_id', 'truth_aim_r_m', 'truth_aim_b_rad', 'truth_aim_e_rad',
                     'aim_err_r_m', 'aim_err_b_rad', 'aim_err_e_rad', 'aim_err_cross_m', 'aim_err_b_bw', 'aim_err_e_bw',
                     'truth_t_us', 'truth_p_e_m', 'truth_p_n_m', 'truth_p_u_m', 'truth_v_e_mps', 'truth_v_n_mps',
                     'truth_v_u_mps', 'truth_a_mps2', 'est_err_pos_m', 'est_err_vel_mps', 'nees3', 'nees6', 'f1_pre_ok',
                     'f1_lost', 'man0', 'man1', 'man2', 'man3']),
    'updates.csv': (['run', 't_us', 'track_id', 'job_id', 'det_id', 'n_det', 'opportunistic', 't_post_us', 'nis', 'nis_dim',
                     'innov_r_m', 'innov_b_rad', 'innov_e_rad', 'innov_cov_00', 'innov_cov_01', 'innov_cov_02',
                     'innov_cov_11', 'innov_cov_12', 'innov_cov_22', 'x_e_m', 'x_n_m', 'x_u_m', 'v_e_mps', 'v_n_mps',
                     'v_u_mps'] + cov_cols()
                    + ['mu_0', 'mu_1', 'mu_2', 'p_exist', 'truth_target_id', 'truth_p_e_m', 'truth_p_n_m', 'truth_p_u_m',
                       'truth_v_e_mps', 'truth_v_n_mps', 'truth_v_u_mps', 'est_err_pos_m', 'est_err_vel_mps', 'nees3',
                       'nees6']),
    'tracks.csv': ['run', 'track_id', 'init_cause', 't_create_us', 't_confirm_us', 't_end_us', 'end_reason', 'end_status',
                   'n_looks', 'n_hits', 'n_misses', 'n_opp', 'n_cancelled', 'n_discarded', 'max_cons_miss',
                   'max_interval_us', 'mean_interval_us', 'beam_us', 'energy_j', 'p_exist_end', 'bind_target_id',
                   'track_role', 't_mis_us', 'n_swap', 'target_state', 'target_cause', 'target_sub', 'target_t_evt_us',
                   'rmse_pos_m', 'rmse_vel_mps', 'n_err', 'class_id'],
    'targets.csv': ['run', 'target_id', 'class', 'class_id', 'weight', 'decl_waveform', 'rcs_mean_m2', 't_spawn_us', 't_end_us',
                    'end_reason', 't_cue_us', 't_in_us', 't_out_g_us', 'out_reason', 'state', 'cause', 'sub', 'sub_cov',
                    't_evt_us', 'primary_track_id', 't_conf_us', 't_mis_us', 'n_swap', 't_f1_us', 't_del_us', 'del_reason',
                    'lambda_del_us', 'lambda_vis_us', 'waste_time_us', 'waste_energy_j', 'tc', 'n_acc', 'sse_pos_m2',
                    'sse_vel_m2ps2', 'sse_pos_man0_m2', 'sse_pos_man1_m2', 'sse_pos_man2_m2', 'sse_pos_man3_m2',
                    'n_acc_man0', 'n_acc_man1', 'n_acc_man2', 'n_acc_man3', 'n_pt', 'sse_ptr_m2', 'sse_ptx_m2', 'sum_nu',
                    'sum_ploss_db', 'sum_nees3', 'sum_nees6', 'n_nees', 'sum_nis', 'n_nis', 'n_looks', 'energy_j',
                    'radar_time_s', 'e_bar_jps', 't_bar', 'c1', 'c2', 't_samp_s', 'n_dl_miss',
                    'n_pl', 'sse_vel_man0_m2ps2', 'sse_vel_man1_m2ps2', 'sse_vel_man2_m2ps2', 'sse_vel_man3_m2ps2',
                    't_ref_us', 'covexit_residual_us', 'tc_any', 'n_grid_cov', 'n_lowelev', 'sse_acc_m2ps4',
                    'n_grid', 'sse_pos_grid_m2', 'sse_vel_grid_m2ps2', 'sse_acc_grid_m2ps4', 'n_man_on', 'n_man_undet',
                    'sum_lambda_man_us', 'n_norow'],
    'truth.csv': ['run', 't_us', 'target_id', 'p_e_m', 'p_n_m', 'p_u_m', 'v_e_mps', 'v_n_mps', 'v_u_mps', 'a_e_mps2',
                  'a_n_mps2', 'a_u_mps2', 'range_m', 'b_rad', 'e_rad', 'in_cov', 'rcs_mean_m2'],
    'grid_err.csv': ['run', 'target_id', 't_us', 't_rel_us', 'track_id', 'e2_pos_m2', 'e2_vel_m2ps2', 'e2_acc_m2ps4'],
    'gospa.csv': ['run', 't_us', 'gospa_m', 'loc_m', 'miss_m', 'false_m', 'n_tracks', 'n_truth', 'n_assigned'],
    'summary.csv': ['run', 'status', 'result_hash16', 'e', 'metric', 'group', 'form', 'a', 'b', 'y', 'value', 'n'],
    'eval_events.csv': ['run', 't_us', 't_evt_us', 'kind', 'target_id', 'track_id', 'cause', 'sub', 'sub_cov', 'axes', 'dr_m',
                        'db_rad', 'de_rad', 'thb_rad', 'the_rad', 'dn', 'swap_to'],
    'quant.csv': ['run', 'e', 'value', 'count'],
}
COL_COUNT = {'events.csv': 17, 'dwells.csv': 45, 'detections.csv': 29, 'looks.csv': 125, 'updates.csv': 61,
             'tracks.csv': 32, 'targets.csv': 80, 'truth.csv': 17, 'grid_err.csv': 8, 'gospa.csv': 9, 'summary.csv': 12,
             'eval_events.csv': 17, 'quant.csv': 4}
CSV_FILES = ['events.csv', 'dwells.csv', 'detections.csv', 'looks.csv', 'updates.csv', 'tracks.csv', 'targets.csv',
             'truth.csv', 'grid_err.csv', 'gospa.csv', 'summary.csv', 'eval_events.csv', 'quant.csv']

TOK = {   # 12.8.2 codes -> CSV tokens
    'class': {1: 'AIRCRAFT'}, 'truth_end_reason': {1: 'DECLARED_END', 3: 'SCENARIO_END'},
    'out_reason': {1: 'FOV_ANGLE', 2: 'RANGE_WINDOW', 3: 'EARTH_BLOCK', 4: 'TRUTH_END', 6: 'SCENARIO_END'},
    'eval_state': {1: 'FAILED', 2: 'CENSORED', 3: 'EXCLUDED'},
    'cause': {0: 'NONE', 1: 'F0', 2: 'F1', 3: 'F2A', 4: 'F2B', 5: 'F3'},
    'sub': {0: None, 1: 'INIT_FAIL', 2: 'NOT_CONFIRMED', 3: 'GRID', 4: 'PREPOINT', 5: 'TERM', 6: 'END', 7: 'UPDATE',
            8: 'MISASSOC', 9: 'SHED', 10: 'REJECT', 11: 'EXISTENCE', 12: 'COUNT_K', 13: 'SCORE', 14: 'NO_UPDATE',
            15: 'COVARIANCE', 16: 'COVERAGE', 17: 'TRUTH_END', 19: 'SCENARIO_END',
            20: 'COVEXIT_PRED', 21: 'NO_COVERAGE', 22: 'NO_CUE', 23: 'SHORT', 24: 'COVERAGE_EXIT', 25: 'PREUPDATE'},
    'cov_reason': {0: None, 1: 'FOV_ANGLE', 2: 'RANGE_WINDOW', 3: 'EARTH_BLOCK'},
    'track_end_reason': {0: None, 1: 'EXISTENCE', 2: 'COUNT_K', 3: 'SCORE', 4: 'NO_UPDATE', 5: 'COVARIANCE',
                         6: 'COVERAGE_EXIT', 7: 'SHED', 8: 'REJECT', 9: 'INIT_FAIL', 10: 'SCENARIO_END'},
    'eval_kind': {1: 'EVAL_COV_ENTER', 2: 'EVAL_PRIMARY', 3: 'EVAL_MISASSOC', 4: 'EVAL_SWAP', 5: 'EVAL_FAIL',
                  6: 'EVAL_CENSOR', 7: 'EVAL_EXCLUDE'},
    'form': {1: 'RATIO', 2: 'RMS', 3: 'MEAN', 4: 'QUANT', 5: 'COUNT'},
}
RUN = 7


def tnone(t):
    return None if t == -1 else t


def target_row(v):
    """targets.csv row of an eval/1 TARGET record (12.6.2, 12.8.3 'values that are absent')."""
    nm = v['n_man']
    man = lambda a: [a[k] if k < nm else None for k in range(4)]
    cost = v['has_cost'] == 1
    return ([RUN, v['target_id'], TOK['class'][v['class']], v['class_id'], v['weight'], v['decl_waveform'], v['rcs_mean_m2'],
             v['t_spawn_us'], v['t_end_us'], TOK['truth_end_reason'][v['end_reason']], tnone(v['t_cue_us']),
             tnone(v['t_in_us']), tnone(v['t_out_g_us']), TOK['out_reason'][v['out_reason']], TOK['eval_state'][v['state']],
             TOK['cause'][v['cause']], TOK['sub'][v['sub']], TOK['cov_reason'][v['sub_cov']], tnone(v['t_evt_us']),
             v['primary_track_id'] or None, tnone(v['t_conf_us']), tnone(v['t_mis_us']), v['n_swap'], tnone(v['t_f1_us']),
             tnone(v['t_del_us']), TOK['track_end_reason'][v['del_reason']], tnone(v['lambda_del_us']),
             tnone(v['lambda_vis_us']), v['waste_time_us'], v['waste_energy_j'], v['tc'], v['n_acc'], v['sse_pos_m2'],
             v['sse_vel_m2ps2']] + man(v['sse_pos_man_m2']) + man(v['n_acc_man'])
            + [v['n_pt'], v['sse_ptr_m2'], v['sse_ptx_m2'], v['sum_nu'], v['sum_ploss_db'], v['sum_nees3'], v['sum_nees6'],
               v['n_nees'], v['sum_nis'], v['n_nis'], v['n_looks'], v['energy_j'], v['radar_time_s']]
            + ([v['e_bar_jps'], v['t_bar'], v['c1'], v['c2']] if cost else [None] * 4)
            + [v['t_samp_s'] if (cost and v['n_looks'] > 0) else None, v['n_dl_miss'], v['n_pl']]
            + man(v['sse_vel_man_m2ps2'])
            + [tnone(v['t_ref_us']), tnone(v['covexit_residual_us']), v['tc_any'], v['n_grid_cov'],
               v['n_lowelev'], v['sse_acc_m2ps4'], v['n_grid'], v['sse_pos_grid_m2'], v['sse_vel_grid_m2ps2'],
               v['sse_acc_grid_m2ps4'], v['n_man_on'], v['n_man_undet'], v['sum_lambda_man_us'], v['n_norow']])


def event_row(v):
    def err(x): return x if v['has_err'] else None
    return [RUN, v['t_us'], v['t_evt_us'], TOK['eval_kind'][v['kind']], v['target_id'], v['track_id'] or None,
            TOK['cause'][v['cause']], TOK['sub'][v['sub']], TOK['cov_reason'][v['sub_cov']], None if not v['axes'] else v['axes'],
            err(v['dr_m']), err(v['db_rad']), err(v['de_rad']), err(v['thb_rad']), err(v['the_rad']), err(v['dn']),
            None if v['swap_to'] == 0xFFFFFFFF else v['swap_to']]


def summary_row(v, hash16, quant_values):
    form = TOK['form'][v['form']]
    if form in ('RATIO', 'RMS'):
        val = v['a'] / v['b'] if form == 'RATIO' else math.sqrt(v['a'] / v['b'])
        return [RUN, 'OK', hash16, v['e'], v['metric'], v['group'], form, v['a'], v['b'], None, val, v['n']]
    if form == 'QUANT':
        return [RUN, 'OK', hash16, v['e'], v['metric'], v['group'], form, None, None, None, quant_values[v['e']], v['n']]
    if form == 'COUNT':
        return [RUN, 'OK', hash16, None, v['metric'], v['group'], form, None, None, None, float(v['n']), v['n']]
    return [RUN, 'OK', hash16, v['e'], v['metric'], v['group'], form, None, None, v['y'], v['y'], v['n']]


TRUTH_ROWS = [   # truth.csv rows: SAMPLE values of TV-LOG-003 and their BE values (format example values)
    [RUN, 0, 0, 10000.0, 60000.0, 3000.0, -150.0, 0.0, 0.0, 0.0, 0.0, 0.0, 60901.559914340454, 0.16514867741462683,
     0.04927976550977994, True, 1.0],
    [RUN, 50000, 0, 9992.5, 60000.0, 3000.0, -150.0, 0.0, 0.0, 0.0, 0.0, 0.0, 60900.32886815965, 0.1650270533282518,
     0.04928076246375795, True, 1.0],
]
GOSPA_C_M = 2000.0     # cut-off of the gospa.csv format sample


def csv_files(H):
    hash16 = H[:16]
    rows = {}
    rows['events.csv'] = [
        [RUN, 0, 'RUN_START', None, 'ENGINE', None, None, None, None, None, None, None, None, None, None, None, 'SCN-BLAIR-T1'],
        [RUN, 0, 'TRUTH_SPAWN', 1, 'TARGET_SIM', 0, None, None, None, None, None, None, None, 1.0, None, None, 'AIRCRAFT'],
        [RUN, 1000000, 'TRACK_INIT', 5, 'TRACK_MGMT', None, 1, None, None, 'CUE', None, 0, None, None, None, None, None],
        [RUN, 4000000, 'SCENARIO_END', 9, 'ENGINE', None, None, None, None, None, None, 1, 1, None, None, None, None],
        [RUN, 4000000, 'TRACK_DELETE', None, 'TRACK_MGMT', None, 1, None, None, 'SCENARIO_END', None, 1, None, 0.9, 18.25,
         0.0012, None],
        [RUN, 4000000, 'RUN_END', None, 'ENGINE', None, None, None, None, 'OK', None, None, None, None, None, None, None]]
    rows['dwells.csv'] = [
        [RUN, 2000000, 2001000, 0, 2, 2000000, 'TRACK', 1, 2, 8, 'BLAIR-OR', 0.1625, 0.0495, 61010.0, 775.0,
         13.815510557964274, 93.6, N_BINS_GATE_W8, 1, 1, 1, 0, 0, True, True, None, 2000000, 61003.5, 0.16241, 0.04949, -24.5,
         GATE_BIN_W8, 0.8125, 58.5, 46.25, 0.9921875, 0.0625, -0.125, 0.0, 1, 52.75, True, 2, 1, False]]
    rows['detections.csv'] = [
        [RUN, 2, 2000000, 0, 2000000, 2, 'TRACK', 1, 1, GATE_BIN_W8, 61005.0, 52.75, -0.004, 0.0125, 0.04952, 0.16245, 0.0008,
         0.00075, 0.0, SIGMA_R_W8, 2000000, 'MONOPULSE', False, 'OWN', 1, 0, False, False, 1]]
    upd = [9850.25, 60010.5, 2995.0, -149.5, 0.25, -0.125]
    rows['looks.csv'] = [
        [RUN, 2, 'TRACK', 1, 2, 'DONE', None, 1001000, 2000000, 2000000, 3000000, 2000000, 2002000, 2002000, -998000, 0,
         1000000, 1000000, 2, False, 3000000, 4000000, 2, 8, 0, 8, 8, None, None, None, None, 'BLAIR-OR', 2000000, 61010.0,
         0.1625, 0.0495, 13.815510557964274, True, 1, 2, 52.75, None, None, None, None, None, 52.75, 1.25, 3, 2000000,
         61005.0, 0.16245, 0.04952, SIGMA_R_W8, 0.00075, 0.0008, 0.0, -5.0, -5e-05, 2e-05, 2000000] + upd
        + [float(p) for p in P_UPD]
        + [0.9, 0.1, None, 0.995, 0.85, 0, 0, False, None, 0, 61003.5, 0.16241, 0.04949, 6.5, 9e-05, 1e-05, 5.5, 0.0032,
           0.00036, 2000000, 9850.0, 60010.0, 2995.5, -150.0, 0.0, 0.0, 0.0, 0.75, 0.5, 0.0125, 0.02, True, False, False,
           False, None, None]]
    rows['updates.csv'] = [
        [RUN, 2002000, 1, 2, 2, 1, False, 2000000, 1.25, 3, -5.0, -5e-05, 2e-05, 142.1875, 0.0, 0.0, 6.25e-07, 0.0, 7.5e-07]
        + upd + [float(p) for p in P_UPD]
        + [0.9, 0.1, None, 0.995, 0, 9850.0, 60010.0, 2995.5, -150.0, 0.0, 0.0, 0.75, 0.5, 0.0125, 0.02]]
    rows['tracks.csv'] = [
        [RUN, 1, 'CUE', 1000000, 1001000, 4000000, 'SCENARIO_END', 'CONFIRMED', 3, 2, 1, 0, 1, 0, 1, 1000000, 1000000.0,
         5000, 468.0, 0.9, 0, 'PRIMARY', None, 0, 'CENSORED', 'NONE', 'SCENARIO_END', 4000000, 0.75, 0.5, 2, 'aircraft']]
    rows['targets.csv'] = [target_row(v) for s, n, d, v in RECORDS if n == 'TARGET']
    rows['truth.csv'] = TRUTH_ROWS
    e2 = (1.5, 0.25, 0.015625)
    rows['grid_err.csv'] = [[RUN, 0, t, t - TARGET0['t_in_us'], 1, e2[0], e2[1], e2[2]] for t in (1050000, 1100000)]
    g_miss = math.sqrt(GOSPA_C_M ** 2 / 2.0)
    g_loc = math.sqrt(e2[0])
    rows['gospa.csv'] = [[RUN, 0, g_miss, 0.0, g_miss, 0.0, 0, 1, 0], [RUN, 1050000, g_loc, g_loc, 0.0, 0.0, 1, 1, 1]]
    qv = {v['e']: v['pairs'][0][0] for s, n, d, v in RECORDS if n == 'QUANT'}
    rows['summary.csv'] = [summary_row(v, hash16, qv) for s, n, d, v in RECORDS if n == 'METRIC']
    rows['eval_events.csv'] = [event_row(v) for s, n, d, v in RECORDS if n == 'EVENT']
    rows['quant.csv'] = [[RUN, v['e'], val, cnt] for s, n, d, v in RECORDS if n == 'QUANT' for val, cnt in v['pairs']]
    out = {}
    for f in CSV_FILES:
        assert len(COLS[f]) == COL_COUNT[f], f
        out[f] = csv_text(COLS[f], rows[f])
    return out


def envelope(rows):
    r = [x[12] for x in rows]; b = [x[13] for x in rows]; e = [x[14] for x in rows]
    K = math.pi / 180.0                                  # K_d2r (CH04 EQ-04-012): one rounding of pi/180
    outside = []
    if min(r) < 20000.0 or max(r) > 120000.0: outside.append('RANGE')
    if min(e) < 2.0 * K or max(e) > 80.0 * K: outside.append('ELEV')
    if min(b) < -60.0 * K or max(b) > 60.0 * K: outside.append('BEARING')
    return {'range_m': [min(r), max(r)], 'elev_rad': [min(e), max(e)], 'bearing_rad': [min(b), max(b)], 'outside': outside}

# --------------------------------------------------------------------------- TV-LOG-006 manifest (12.7)

ETA = ['0x402ba18a998fffa0', '0x4030b03c584ea13b', '0x403321112a99bdca', '0x403559b78c2be8c8', '0x40376e7851aeed6c']
TOOL = {'name': 'PHAROS', 'spec_version': '1.0.0',
        'code': {'tag': 'v1.0.0', 'commit': '0123456789abcdef0123456789abcdef01234567', 'dirty': False}}
BUILD = {'config': 'Release', 'msc_full_ver': '194435228', 'windows_sdk': '10.0.26100.0', 'crt_link': 'STATIC',
         'compile_options': '/std:c++20 /permissive- /utf-8 /W4 /EHsc /fp:precise /Zc:__cplusplus /O2 /Ob2 /MT',
         'cmake_version': '3.31.6-msvc6', 'generator': 'Ninja', 'exe_sha256': example_hash('executable example')}


MODEL_ORDER = ['id', 'version', 'variant', 'title', 'role', 'result_impact', 'status', 'basis', 'deviations',
               'adr', 'deviations_run', 'citations', 'equations', 'validation', 'approx', 'params', 'params_changed',
               'card_params', 'class', 'experimental_values', 'validation_values', 'reference_changed']

# PRM records of appendix E (E.3.0 summary table) for the items of the sample and the document-level PRMs:
# (id, models, applies_when) with applies_when = [(model, variants)] or None (no condition: the rows whose E.3.0
# condition column says "always").
PRM_RECORDS = [
    ('PRM-001', [], None),
    ('PRM-013', [], None),
    ('PRM-516', ['MDL-TGT-RCSFLUCT-v1', 'MDL-RAD-LOOKCOMB-v1'], None),
    ('PRM-601', ['MDL-RAD-LINK-v1'], [('MDL-RAD-LINK-v1', ['PUBLISHED'])]),
    ('PRM-602', ['MDL-RAD-LINK-v1'], [('MDL-RAD-LINK-v1', ['PUBLISHED'])]),
    ('PRM-619', ['MDL-RRM-PFA-v1', 'MDL-RAD-DETECT-v1'], None),
    ('PRM-622', ['MDL-RAD-LOOKCOMB-v1'], [('MDL-RAD-LOOKCOMB-v1', ['NCI'])]),
]


def run_prm(U):
    """Appendix E Algorithm E.2 (EQ-E-015) for variant-only conditions: U maps item ID -> variant of the run."""
    out = {m: [] for m in U}
    for pid, models, aw in sorted(PRM_RECORDS, key=lambda r: int(r[0][4:])):
        if not models: continue
        for m in models:
            if m not in U: continue
            if aw is None: out[m].append(pid); continue
            for wm, variants in aw:
                if wm != m: continue
                if variants and U[m] not in variants: continue
                out[m].append(pid); break
    return out


DEVIATIONS_DOC = [p for p, models, aw in sorted(PRM_RECORDS, key=lambda r: int(r[0][4:])) if not models]


def model(**kw):
    kw['params'] = deep_sort(kw['params'])
    kw['deviations_run'] = []                            # filled by Algorithm E.2 below (manifest())
    kw.setdefault('experimental_values', [])             # 12.7.2: enumeration values of the item's keys by class;
    kw.setdefault('validation_values', [])               # the sample's params hold no enumeration key
    kw.setdefault('reference_changed', [])               # params_changed of layer REFERENCE (the sample has none)
    return {k: kw[k] for k in MODEL_ORDER}


MODELS = [
    model(id='ALG-EDF-v1', version=1, variant='STATIC', title='Static periodic requests with NP-EDF dispatch', role='CONTROL',
          result_impact='RESULT', status='ACTIVE', basis='DESIGN', deviations=[],
          adr=['ADR-0011', 'ADR-0092', 'ADR-9010'], citations=['jeffay1991nonpreemptive'], equations=['EQ-09-001', 'EQ-09-004'],
          validation={'tv': ['TV-ALG-001'], 'tst': ['TST-ALG-006']}, approx='none',
          params={'alg.edf.aircraft.band_edges_m': [0.0], 'alg.edf.aircraft.k': ['2'],
                  'alg.edf.aircraft.period_us': ['1000000']},
          params_changed=[], card_params=[], **{'class': 'STANDARD'}),
    model(id='MDL-RAD-LINK-v1', version=1, variant='PUBLISHED', title='Radar equation and compressed-pulse SNR', role='WORLD',
          result_impact='RESULT', status='ACTIVE', basis='SOURCE', deviations=['PRM-601', 'PRM-602'],
          adr=['ADR-0006'], citations=['blair1996tr, eq. (2.1)-(2.8)', 'blair1996tr, tab. 2.1'],
          equations=['EQ-06-%03d' % k for k in range(1, 10)], validation={'tv': ['TV-RAD-001', 'TV-RAD-002'], 'tst': []},
          approx='variants differ by 0.17 dB', params={'radar.omega0_db': 257.6, 'radar.pt_w': 1e+06}, params_changed=[],
          card_params=['radar.omega0_db'], **{'class': 'STANDARD'}),
    model(id='MDL-RAD-LOOKCOMB-v1', version=1, variant='BLAIR-OR', title='Combining of dwells within a look', role='WORLD',
          result_impact='RESULT', status='ACTIVE', basis='DESIGN', deviations=['PRM-516', 'PRM-622'],
          adr=['ADR-0049', 'ADR-9015'],
          citations=['blair1996tr, p. 2-1', 'shnidman2002required, eq. (1)-(7)', 'barton2005universal'],
          equations=['EQ-06-059', 'EQ-06-060'], validation={'tv': ['TV-RAD-017', 'TV-RAD-025', 'TV-RAD-026'], 'tst': []},
          approx='exact chi-square Pd', params={}, params_changed=[], card_params=[], **{'class': 'VALIDATION'}),
    model(id='MDL-RRM-PFA-v1', version=1, variant='DECLARED', title='False-alarm probability (common constant)', role='CONTROL',
          result_impact='RESULT', status='ACTIVE', basis='DESIGN', deviations=['PRM-619'],
          adr=['ADR-0042'], citations=['blair1996tr, p. 2-7'], equations=['EQ-08-028'],
          validation={'tv': ['TV-RAD-015'], 'tst': ['TST-RRM-016']}, approx='none',
          params={'radar_control.pfa_lin': 1e-06}, params_changed=[], card_params=['radar_control.pfa_lin'],
          **{'class': 'STANDARD'}),
]
RUN_PRM = run_prm({m['id']: m['variant'] for m in MODELS})     # models[].deviations_run (Algorithm E.2, ascending IDs)
PLUGIN_EDF = {'index': 0, 'alg_id': 'ALG-EDF-v1', 'variant': 'STATIC', 'short_name': 'EDF', 'layers': ['L1'],
              'api_required': '1.0', 'l2_mode': None, 'requires_may_change': [], 'decision_kinds': [], 'counters': [],
              'uses_rng': False, 'reads_class_meta': True, 'admission_release_rule': None}
SCHEMAS_CSV = ['detections', 'dwells', 'eval_events', 'events', 'gospa', 'grid_err', 'looks', 'quant', 'summary', 'targets',
               'tracks', 'truth', 'updates']
LOG_FILES = ['eval_events.csv', 'events.csv', 'quant.csv', 'summary.csv', 'targets.csv', 'tracks.csv']   # an L1 run

# plugins[].decision_kinds samples (12.7.7). First: the two decision kinds of ALG-QRAM-v1 (CH09 9.1.6) measured on the
# reference machine (MEASURED; values and report hash are format examples). Second: the two decision kinds of the test
# plugin ALG-EXT-TDEC-v1 (CH08 TV-RRM-026, declared WCETs 1000 and 4000 us) given the source kinds PUBLISHED and DESIGN.
# TEST-A has no published source, so its basis is the empty string (no basis given, CH08 8.13.2); the basis of TEST-B
# is the place that sets the value (DESIGN form CH[0-9]{2} \S.*). No citation is made up.
WCET_REPORT_SHA = example_hash('wcet report example')
DK_MEASURED = [{'name': n, 'wcet_us': w, 'source': 'MEASURED', 'basis': WCET_REPORT_SHA + ' reference-machine'}
               for n, w in (('QRAM-RECONFIG', '3000'), ('QRAM-ADMIT', '200'))]
DK_PUBLISHED = [{'name': 'TEST-A', 'wcet_us': '1000', 'source': 'PUBLISHED', 'basis': ''},
                {'name': 'TEST-B', 'wcet_us': '4000', 'source': 'DESIGN', 'basis': 'CH08 TV-RRM-026'}]


def exploratory_reasons(M):
    """Algorithm 12.3 on a manifest object (env not read)."""
    models = M['models']
    purpose = M['config']['resolved'].get('meta', {}).get('purpose')
    r = []
    if any(e['basis'] != 'SOURCE' and not e['deviations'] and not e['adr'] for e in models): r.append('UNDOCUMENTED_BASIS')
    if any(e['status'] == 'DEFERRED' for e in models): r.append('DEFERRED_ITEM')
    if M['flags']['allow_unknown_keys']: r.append('UNKNOWN_KEYS_ALLOWED')
    if M['flags']['oracle']: r.append('ORACLE')
    if M['flags']['plugin_lenient']: r.append('PLUGIN_LENIENT')
    if M['flags']['experimental_marks'] or any(e['class'] == 'EXPERIMENTAL' or e['experimental_values'] for e in models):
        r.append('EXPERIMENTAL_VARIANT')
    if M['flags']['reference_marks'] or any(e['reference_changed'] for e in models): r.append('REFERENCE_CHANGED')
    if (any(e['class'] == 'VALIDATION' or e['validation_values'] for e in models)
            and purpose not in ('VALIDATION', 'TEST')):
        r.append('VALIDATION_VARIANT')
    return r


def manifest(csv, st, H):
    files = []
    for f in LOG_FILES:
        b = csv[f].encode('utf-8')
        files.append({'path': f, 'schema': '1.0', 'rows': csv[f].count('\n') - 1, 'bytes': len(b), 'sha256': sha(b),
                      'sha256_content': sha(b)})
    resolved = deep_sort(TV002_INPUT)
    cell = {k: v for k, v in TV002_INPUT.items() if k not in ('run', 'logging')}
    hres = sha(jcs(prune(TV002_INPUT, {'logging.*'})))
    M = {
        '$schema': 'urn:x-pharos:manifest:1.0', 'tool': TOOL, 'build': BUILD,
        'run': {'status': 'OK', 'mode': 'RUN', 'policy_name': 'EDF', 'scenario_id': 'SCN-BLAIR-T1', 'master_seed': '20261023',
                'run_index': 7, 'run_id': 'SCN-BLAIR-T1/s20261023-r00007', 'campaign': None, 'stop': None},
        'flags': {'exploratory': None, 'exploratory_reasons': None, 'oracle': False, 'plugin_lenient': False,
                  'allow_unknown_keys': False, 'experimental_marks': [], 'reference_marks': []},
        'registry': {'hash': example_hash('registry example'), 'n_entries': 102, 'deviations_doc': DEVIATIONS_DOC},
        'plugin_api': '1.0',                                         # host plugin API of CH08 8.6.5
        'schemas': {'csv': {k: '1.0' for k in SCHEMAS_CSV}, 'streams': deep_sort({s: 1 for s in ORDER})},
        'config': {'hash': sha(jcs(TV002_INPUT)), 'hash_result_keys': hres, 'hash_cell': sha(jcs(cell)),
                   'hash_scenario': example_hash('scenario hash example'), 'resolved': resolved,
                   'files': [{'path': 'config.resolved.toml', 'sha256': example_hash('config text example')},
                             {'path': 'scenario.resolved.toml', 'sha256': example_hash('scenario text example')},
                             {'path': 'scenarios/scn_blair_t1.toml', 'sha256': example_hash('scenario file example')}]},
        'scenario': {'load': {'max': 0.002, 'mean': 0.002, 't_max_us': '0', 'q10': 0.002, 'q50': 0.002, 'q90': 0.002,
                              'n_cov': [None, None, None]},
                     'groups': [], 'truth_envelope': envelope(TRUTH_ROWS)},
        'models': [dict(m, deviations_run=RUN_PRM[m['id']]) for m in sorted(MODELS, key=lambda m: m['id'].encode('ascii'))],
        'plugins': [PLUGIN_EDF],
        'logmeta': {'tracker_modes': ['CV', 'CT'], 'track_class_source': 'SCENARIO_PROVIDED_NO_CLASSIFIER'},
        'rng': {'draws': [{'purpose': 3, 'name': 'RCS', 'streams': 720, 'draws': 1440},
                          {'purpose': 4, 'name': 'RX-NOISE', 'streams': 3600, 'draws': 43200},
                          {'purpose': 5, 'name': 'PHASE', 'streams': 3600, 'draws': 3600},
                          {'purpose': 9, 'name': 'CUE', 'streams': 1, 'draws': 2}]},
        'tables': {'eta_k': [{'k': k + 1, 'pfa': 1e-06, 'eta_hex': ETA[k]} for k in range(5)]},
        'log': {'level': 'L1', 'files': files},
        'validation': [],
        'results': {'variant': 'SHA256-RECORDS', 'result_hash': H, 'result_hash16': H[:16],
                    'streams': {s: {'major': 1, 'records': st[s][0], 'digest': st[s][2]} for s in ORDER}},
        'env': {'cpu_model': 'example CPU string', 'fma3_enable_ret': 0, 'mxcsr_start': '0x1f80', 'mxcsr_end': '0x1f80',
                'threads': 1, 'os': 'Windows 10.0.26100', 'wall_start_utc': '2026-10-23T00:00:00Z',
                'wall_end_utc': '2026-10-23T00:00:02Z', 'wall_s': 2.25, 'perf': {}},
    }
    reasons = exploratory_reasons(M)
    M['flags']['exploratory'] = bool(reasons)
    M['flags']['exploratory_reasons'] = reasons
    M['manifest_digest'] = digest(M)
    return M


def digest(M):
    return sha(jcs({k: v for k, v in M.items() if k not in ('env', 'manifest_digest')}))

# --------------------------------------------------------------------------- TV-LOG-008 model card (12.9)

AREA_RANK = ['INF', 'GEO', 'TGT', 'RAD', 'TRK', 'RRM', 'PLN', 'EVL', 'SCN', 'VV', 'ALG']
AREA_TAIL = ['DOC', 'SYS', 'ARC', 'EXE', 'LOG', 'GUI', 'EXP', 'PUB']        # 00 0.6.1 order of the remaining areas
PRM = {'RANGE': 'PRM-402', 'ELEV': 'PRM-402', 'BEARING': 'PRM-402'}


def area(i):
    p = i.split('-')
    return p[0] if p[0] in ('ALG', 'INF') else p[1]


def rank(m):
    a = area(m['id'])
    return (AREA_RANK.index(a) if a in AREA_RANK else len(AREA_RANK) + AREA_TAIL.index(a), m['id'].encode('ascii'))


def value_text(v):
    if isinstance(v, bool): return 'true' if v else 'false'
    if isinstance(v, float): return txt(v)
    if isinstance(v, int): return str(v)
    if isinstance(v, list): return '[' + ', '.join(value_text(x) for x in v) + ']'
    return v


def wcet_cell(p):
    return '; '.join('%s=%s (%s)' % (d['name'], d['wcet_us'], d['source']) for d in p['decision_kinds'])


def envelope_line(env):
    if env is None: return '- Source target envelope: -'
    if not env['outside']: return '- Source target envelope: inside'
    return '- Source target envelope: outside ' + ', '.join('%s (%s)' % (a, PRM[a]) for a in env['outside'])


def premises_line(reg):
    d = reg['deviations_doc']
    return '- Document-level premises: ' + (', '.join(d) if d else '-')


def card_rows(M):
    mrows = []
    for m in sorted(M['models'], key=rank):
        keys = sorted(set(m['card_params']) | set(m['params_changed']), key=lambda k: k.encode('ascii'))
        kp = '; '.join(k + '=' + value_text(m['params'][k]) + ('*' if k in m['params_changed'] else '') for k in keys)
        mrows.append([m['id'], m['title'], m['role'], m['variant'], kp, ', '.join(m['equations']),
                      '; '.join(m['citations']), m['basis'], ', '.join(m['deviations_run']), 
                      ', '.join(m['validation']['tv'] + m['validation']['tst']), m['approx']])
    prows = []
    for p in M['plugins']:
        prows.append([str(p['index']), p['alg_id'], p['variant'], ', '.join(p['layers']), p['l2_mode'] or '',
                      ', '.join(p['requires_may_change']), wcet_cell(p), 'yes' if p['reads_class_meta'] else 'no',
                      'yes' if p['uses_rng'] else 'no'])
    fill = lambda r: [c if c not in ('', None) else '-' for c in r]
    return [fill(r) for r in mrows], [fill(r) for r in prows]


MH = ['ID', 'Description', 'Role', 'Variant', 'Key parameters', 'Equations', 'Source', 'Basis', 'Deviations', 'Evidence',
      'Approximation bound']
PH = ['Index', 'ALG ID', 'Variant', 'Layers', 'L2 mode', 'Requires may change', 'Declared WCET (us)', 'Class metadata', 'RNG']


def md_cell(c):
    return c.replace('\\', '\\\\').replace('|', '\\|')


def md_line(cells):
    return '| ' + ' | '.join(md_cell(c) for c in cells) + ' |'


def card_md(M, w_registry=False):
    t = M['tool']; c = t['code']
    pm = M['config']['resolved'].get('radar_control', {}).get('policy_may_change') or []
    cm = [p['short_name'] for p in M['plugins'] if p['reads_class_meta']]
    L = ['# Model card: %s s%s-r%05d' % (M['run']['scenario_id'], M['run']['master_seed'], M['run']['run_index']), '',
         '- Tool: %s, specification %s, code %s (commit %s, %s)' % (t['name'], t['spec_version'], c['tag'] or 'untagged',
                                                                    c['commit'][:12], 'dirty' if c['dirty'] else 'clean'),
         '- Policy: %s' % M['run']['policy_name'],
         '- Registry hash: %s; configuration hash (result keys): %s' % (
             M['registry']['hash'][:16], M['config']['hash_result_keys'][:16]),
         '- Result hash: %s; status: %s' % (M['results']['result_hash16'] if M['results'] else '-', M['run']['status']),
         '- Standard options only: yes' if not M['flags']['exploratory'] else
         '- Standard options only: no (%s)' % ', '.join(M['flags']['exploratory_reasons']),
         '- Flags: oracle=%d, plugin_lenient=%d' % (M['flags']['oracle'], M['flags']['plugin_lenient']),
         '- Policy may change: %s' % (', '.join(pm) if pm else '-'),
         envelope_line(M['scenario']['truth_envelope']),
         premises_line(M['registry']),
         '- Class metadata read by: %s' % (', '.join(cm) if cm else '-')]
    if w_registry:
        L.append('- Warning: W-REGISTRY (registry of this executable differs from the manifest)')
    L.append('')
    mrows, prows = card_rows(M)
    L += [md_line(MH), '|' + '---|' * len(MH)] + [md_line(r) for r in mrows] + ['']
    L += [md_line(PH), '|' + '---|' * len(PH)] + [md_line(r) for r in prows]
    return '\n'.join(L) + '\n'


TEX_ESC = [('\\', '\\textbackslash{}'), ('&', '\\&'), ('%', '\\%'), ('$', '\\$'), ('#', '\\#'), ('_', '\\_'), ('{', '\\{'),
           ('}', '\\}'), ('~', '\\textasciitilde{}'), ('^', '\\textasciicircum{}')]


def tex_cell(c):
    out = []
    for ch in c:
        for a, b in TEX_ESC:
            if ch == a: out.append(b); break
        else: out.append(ch)
    return ''.join(out)


def card_tex(M):
    mrows, prows = card_rows(M)
    L = ['\\begin{longtable}{@{}p{2.6cm}p{3.0cm}lp{1.6cm}p{2.8cm}p{1.8cm}p{2.6cm}lp{1.4cm}p{1.8cm}p{2.2cm}@{}}', '\\toprule',
         ' & '.join(MH) + ' \\\\', '\\midrule', '\\endhead']
    L += [' & '.join(tex_cell(c) for c in r) + ' \\\\' for r in mrows]
    L += ['\\bottomrule', '\\end{longtable}', '\\begin{longtable}{@{}rp{2.4cm}lllp{2.4cm}p{3.0cm}ll@{}}', '\\toprule',
          ' & '.join(PH) + ' \\\\', '\\midrule', '\\endhead']
    L += [' & '.join(tex_cell(c) for c in r) + ' \\\\' for r in prows]
    L += ['\\bottomrule', '\\end{longtable}']
    return '\n'.join(L) + '\n'

# --------------------------------------------------------------------------- TV-LOG-007 folders and DONE (12.1)

TV007 = [('campaign', 'SAMPLE-CAMP-1', 12, 7), ('campaign', 'SAMPLE-CAMP-1', 0, 0), ('campaign', 'SAMPLE-CAMP-1', 123456, 1000),
         ('single', 'SCN-BLAIR-T1', 20261023, 7)]


def folder(kind, ident, a, b):
    return '%s/c%05d/r%05d' % (ident, a, b) if kind == 'campaign' else '%s/s%d-r%05d' % (ident, a, b)

# --------------------------------------------------------------------------- TV-LOG-009 campaign (12.10)

CAMP_ID = 'SAMPLE-CAMP-1'                       # campaign ID of TV-LOG-007, 009, 010 (no ID family prefix, CH00 0.6.1a)
CAMP_FAILS = {(0, 0): 2, (0, 1): 1, (0, 2): 3, (1, 0): 5, (1, 2): 4}      # failed targets of 50 per OK run
CAMP_STATUS = {(1, 1): 'ABORT_NUMERIC'}
CODE_STATUS = {'OK': 1, 'REJECTED': 2, 'ABORT_PLUGIN': 3, 'ABORT_NUMERIC': 4, 'ABORT_RESOURCE': 5, 'ABORT_IO': 6, 'ABORT_USER': 7}
ARMS = {0: 'EDF', 1: 'EDF-WMDD'}
BATCH_COLS = {
    'batch_runs.csv': ['cell', 'run', 'stage', 'status', 'exploratory', 'result_hash16', 'e', 'metric', 'group', 'form', 'a', 'b',
                       'y', 'value', 'n'],
    'batch_cells.csv': ['cell', 'arm', 'row_kind', 'e', 'metric', 'group', 'form', 'estimate', 'ci_lo', 'ci_hi', 'ci_method',
                        'ci_level', 'n_runs', 'n_targets', 'n_samples', 'n_ok', 'n_abort', 'n_rejected', 'stage_max',
                        'decision', 'exploratory', 'search_share_low'],
    'batch_pairs.csv': ['hypothesis', 'cell_a', 'cell_b', 'e', 'metric', 'form', 'n_common', 'n_surv', 'diff', 'ci_lo', 'ci_hi',
                        'ci_method', 'ci_level', 'p', 'exploratory', 'r_ab', 'n_abort', 'comparable'],
    'batch_capacity.csv': ['cap', 'arm', 'e', 'criterion', 'n', 'cell', 'estimate', 'decision', 'stage', 'n_star_pt',
                           'n_star_cons', 'below_grid_pt', 'below_grid_cons', 'above_grid_pt', 'above_grid_cons'],
    'batch_timeseries.csv': ['cell', 't_rel_us', 'n_runs', 'rmse_pos_m', 'rmse_vel_mps', 'rmse_acc_mps2'],
}
BATCH_FILES = ['batch_capacity.csv', 'batch_cells.csv', 'batch_pairs.csv', 'batch_runs.csv', 'batch_timeseries.csv']


def tv009():
    plan = [(c, r) for c in (0, 1) for r in (0, 1, 2)]
    rho = []; runs = []
    for c, r in plan:
        st = CAMP_STATUS.get((c, r), 'OK')
        h = sha(('run %d %d' % (c, r)).encode('ascii'))
        rec = struct.pack('<IIBH', c, r, 1, CODE_STATUS[st]) + bytes.fromhex(h)
        rho.append(rec)
        if st == 'OK':
            a = float(CAMP_FAILS[(c, r)])
            runs.append([c, r, 1, st, False, h[:16], 1, 'FAIL_FRAC', 'ALL', 'RATIO', a, 50.0, None, a / 50.0, 50])
        else:
            runs.append([c, r, 1, st, False, h[:16], 1, 'FAIL_FRAC', 'ALL', 'RATIO', None, None, None, None, 0])
    sb = frame(b'campaign/1') + b''.join(frame(x) for x in rho)
    Hc = sha(sb)
    cells = []
    for c in (0, 1):
        ok = [x for x in runs if x[0] == c and x[3] == 'OK']
        a = 0.0; b = 0.0; n = 0
        for x in ok: a += x[10]; b += x[11]; n += x[14]
        n_abort = sum(1 for x in runs if x[0] == c and x[3].startswith('ABORT_'))
        # search_share_low: no search share is declared (rho_s = 0), so it is false (12.10.3 column 22)
        cells.append([c, ARMS[c], 'DESC', 1, 'FAIL_FRAC', 'ALL', 'RATIO', a / b, None, None, 'NONE', None, len(ok), int(b), n,
                      len(ok), n_abort, 0, 1, None, False, False])
    files = {'batch_runs.csv': csv_text(BATCH_COLS['batch_runs.csv'], runs),
             'batch_cells.csv': csv_text(BATCH_COLS['batch_cells.csv'], cells)}
    for f in ('batch_pairs.csv', 'batch_capacity.csv', 'batch_timeseries.csv'):
        files[f] = csv_text(BATCH_COLS[f], [])
    return rho[0], len(sb), Hc, files, runs


def campaign_manifest(Hc, files, runs):
    counts = {k: 0 for k in CODE_STATUS}
    for x in runs: counts[x[3]] += 1
    C = {
        '$schema': 'urn:x-pharos:campaign-manifest:1.0', 'tool': TOOL, 'build': BUILD,
        'campaign': {'id': CAMP_ID, 'file_sha256': example_hash('campaign file example'),
                     'def_hash': example_hash('campaign definition example'),
                     'base_files': [{'path': 'scenarios/scn_arc_single.toml', 'sha256': example_hash('base scenario example')}],
                     'master_seed': '20261023', 'cell_kind': 'LOOK', 'run_index_base': 0, 'runs_per_cell': 3, 'runs_total': 3,
                     'log_level': 'L1', 'detail_runs_per_cell': 2, 'axes': [],
                     'arms': [{'name': 'EDF', 'set': [{'key': 'policy.plugins', 'value': ['ALG-EDF-v1']}]},
                              {'name': 'EDF-WMDD', 'set': [{'key': 'policy.plugins', 'value': ['ALG-EDF-v1', 'ALG-WMDD-v1']}]}],
                     't1_double': 'OFF'},
        'cells': [{'cell': c, 'arm': ARMS[c], 'values': {}, 'config_hash': example_hash('cell %d configuration example' % c),
                   'excluded': False, 'n_stage1': 3, 'n_stage2': 0, 'decision': None, 'n_rejected': 0} for c in (0, 1)],
        'stage2': None,
        'counts': counts,
        'excluded': [{'cell': x[0], 'run': x[1], 'status': x[3]} for x in runs if x[3] != 'OK'],
        'exploratory': False, 'exploratory_reasons': [],
        'warnings': [{'code': 'W-ABORTED', 'cell': 1,
                      'message': 'W-ABORTED campaign:c1 n_abort = 1: stopped runs are excluded from aggregation'}],
        'campaign_hash': Hc,
        'batch_files': [{'path': f, 'rows': files[f].count('\n') - 1, 'sha256': sha(files[f].encode('utf-8'))}
                        for f in BATCH_FILES],
        'env': {'threads': 1, 'cpu_model': 'example CPU string', 'os': 'Windows 10.0.26100',
                'wall_start_utc': '2026-10-23T00:00:00Z', 'wall_end_utc': '2026-10-23T00:00:30Z', 'wall_s': 30.5,
                'finalize_failures': []},
    }
    C['manifest_digest'] = digest(C)
    return C

# --------------------------------------------------------------------------- TV-LOG-011 class rows (12.10.4)

# targets.csv rows (only the fields this vector uses): run, target_id, class_id, weight, state, n_acc, sse_pos_m2.
# Configuration: evaluation.acc.sample_set = MAINTAINED. One cell, two OK runs.
TV011 = [
    (0, 0, 'aircraft', 1.0, 'CENSORED', 4, 100.0),
    (0, 1, 'aircraft', 1.0, 'FAILED', 3, 900.0),
    (0, 2, 'aircraft_w2', 2.0, 'CENSORED', 5, 50.0),
    (1, 0, 'aircraft', 1.0, 'CENSORED', 2, 40.0),
    (1, 1, 'aircraft', 1.0, 'CENSORED', 6, 60.0),
    (1, 2, 'aircraft_w2', 2.0, 'FAILED', 1, 10.0),
]
TV011_METRICS = [(1, 'FAIL_FRAC', 'RATIO'), (8, 'W_SUCCESS_SUM', 'MEAN'), (10, 'RMSE_POS_M', 'RMS')]
TV011_ARM = 'EDF'                                                          # arm of cell 0 (TV-LOG-009)


def per_target(e, row):
    """CH11 11.12 table: (in the row set, a_i, b_i) for one targets.csv row (MAINTAINED)."""
    run, tid, cls, w, state, n, sse = row
    if e == 1: return True, (1.0 if state == 'FAILED' else 0.0), 1.0
    if e == 8: return True, (w if state == 'CENSORED' else 0.0), None
    if e == 10: return state == 'CENSORED', sse, float(n)
    raise ValueError(e)


def tv011():
    out = []
    for group, sel in [('ALL', lambda r: True)] + [('CLASS:' + c, (lambda c: lambda r: r[2] == c)(c))
                                                   for c in sorted({r[2] for r in TV011}, key=lambda s: s.encode('ascii'))]:
        for e, tok, form in TV011_METRICS:
            A = 0.0; B = 0.0; ys = []; n_samples = 0; n_targets = 0
            for run in (0, 1):
                rows = [r for r in TV011 if r[0] == run and sel(r)]
                n_targets += len(rows)
                a_r = 0.0; b_r = 0.0; terms = 0
                for r in sorted(rows, key=lambda r: r[1]):
                    inset, a_i, b_i = per_target(e, r)
                    if not inset: continue
                    a_r += a_i; terms += 1
                    if b_i is not None: b_r += b_i
                if form == 'MEAN':
                    if rows: ys.append(a_r); n_samples += 1
                else:
                    A += a_r; B += b_r
                    n_samples += terms if form == 'RATIO' else int(b_r)
            if form == 'MEAN':
                s = 0.0
                for y in ys: s += y
                est = s / len(ys)
            elif form == 'RATIO':
                est = A / B
            else:
                est = math.sqrt(A / B)
            out.append([0, TV011_ARM, 'DESC', e, tok, group, form, est, None, None, 'NONE', None, 2, n_targets, n_samples, 2,
                        0, 0, 1, None, False, False])
    return csv_text(BATCH_COLS['batch_cells.csv'], out), out

# --------------------------------------------------------------------------- output

def toml_str(s):
    return jstr(s)


def toml_val(v):
    if isinstance(v, bool): return 'true' if v else 'false'
    if isinstance(v, int): return str(v)
    if isinstance(v, float): return toml_txt(v)
    if isinstance(v, str):
        if '\n' in v:
            assert "'''" not in v
            return "'''\n" + v + "'''"
        return toml_str(v)
    if isinstance(v, list): return '[' + ', '.join(toml_val(x) for x in v) + ']'
    raise TypeError(type(v))


def tv_file(tv_id, title, models, cases, script_sha):
    L = ['[meta]', 'id = %s' % toml_str(tv_id), 'format_version = "1.0"', 'title = %s' % toml_str(title),
         'models = %s' % toml_val(models), 'evidence = "CLOSED-FORM"', 'tag = "D"', '',
         '[meta.generator]', 'script = "tools/python/ch12/tv_log.py"', 'script_sha256 = %s' % toml_str(script_sha), '',
         '[meta.generator.env]', 'python = "3.12.7"']
    for name, inp, exp in cases:
        L += ['', '[[case]]', 'name = %s' % toml_str(name), '', '[case.input]']
        L += ['%s = %s' % (k, toml_val(v)) for k, v in inp.items()]
        L += ['', '[case.expected]']
        L += ['%s = %s' % (k, toml_val(v)) for k, v in exp.items()]
        L += ['', '[case.tolerance]', 'mode = "EXACT"']
    return '\n'.join(L) + '\n'


def main(out):
    me = open(os.path.abspath(__file__), 'rb').read()
    script_sha = sha(me)
    vec = os.path.join(out, 'tests', 'vectors'); os.makedirs(vec, exist_ok=True)
    B = []                                                   # markdown blocks for CH12
    TV = {}
    # 001
    rows = []
    for h, label in TV001:
        x = f_of_hex(h)
        rows.append((h, label, txt(x), toml_txt(x), es_num(x)))
    B.append('## TV-LOG-001\n\n| \uC785\uB825(binary64 16\uC9C4) | \uAC12 | CSV·JSON | TOML | JCS |\n|---|---|---|---|---|\n'
             + ''.join('| `%s` | %s | `%s` | `%s` | `%s` |\n' % r for r in rows))
    TV['TV-LOG-001'] = ('Shortest round-trip number text for CSV, JSON, TOML and JCS', ['INF-SERIAL-v1:STANDARD'],
                        [('row %02d' % i, {'binary64_hex': h}, {'csv_json': c, 'toml': t, 'jcs': j})
                         for i, (h, l, c, t, j) in enumerate(rows)])
    # 002
    j = jcs(TV002_INPUT)
    full = sha(j); hres = sha(jcs(prune(TV002_INPUT, {'logging.*'})))
    alt = dict(TV002_INPUT); alt['logging'] = dict(TV002_INPUT['logging'], level='L3')
    assert sha(jcs(alt)) != full and sha(jcs(prune(alt, {'logging.*'}))) == hres
    B.append('## TV-LOG-002\n\n| \uD56D\uBAA9 | \uAE30\uB300\uAC12 |\n|---|---|\n| JCS \uCD9C\uB825(UTF-8 %d\uBC14\uC774\uD2B8) | `%s` |\n| SHA-256(\uC804\uCCB4) | `%s` |\n'
             '| h_res | `%s` |\n' % (len(j.encode()), j, full, hres))
    TV['TV-LOG-002'] = ('JCS canonical form, configuration hash and result-key hash', ['INF-MANIFEST-v1:JSON-2020-12'],
                        [('sample object', {'json': pretty(TV002_INPUT) + '\n'},
                          {'jcs': j, 'jcs_bytes': len(j.encode()), 'sha256_full': full, 'hash_result_keys': hres})])
    # 003
    enc, st, H = tv003()
    t = '## TV-LOG-003\n\n| \uC2A4\uD2B8\uB9BC | \uB808\uCF54\uB4DC | \uC8FC\uC694 \uAC12 | \uAE38\uC774 | \uB808\uCF54\uB4DC \uBC14\uC774\uD2B8(16\uC9C4) |\n|---|---|---|---|---|\n'
    t += ''.join('| `%s` | `%s` | %s | %d | `%s` |\n' % (s, n, d, len(b), b.hex()) for s, n, d, b in enc)
    t += '\n| \uC2A4\uD2B8\uB9BC | \uB808\uCF54\uB4DC \uC218 | \uC2A4\uD2B8\uB9BC \uBC14\uC774\uD2B8 \uC218(\uBA38\uB9AC\uC640 \uD2C0 \uD3EC\uD568) | \uC2A4\uD2B8\uB9BC \uD574\uC2DC |\n|---|---|---|---|\n'
    t += ''.join('| `%s` | %d | %d | `%s` |\n' % (s, st[s][0], st[s][1], st[s][2]) for s in ORDER)
    t += '\nH = `%s`\n' % H
    miss = [b for s, n, d, b in enc if n == 'MISS'][0]
    t += '\nMISS = `%s`\n' % miss.hex()
    B.append(t)
    TV['TV-LOG-003'] = ('Sample hash records, stream digests and result hash', ['INF-HASH-v2:SHA256-RECORDS'],
                        [('records', {'records_hex': [b.hex() for s, n, d, b in enc]},
                          dict({'result_hash': H}, **{'%s_digest' % s: st[s][2] for s in ORDER},
                               **{'%s_records' % s: st[s][0] for s in ORDER}))])
    # 004
    csv = csv_files(H)
    t = '## TV-LOG-004\n\n'
    for f in CSV_FILES:
        t += '`%s`\n\n```text\n%s```\n\n' % (f, csv[f])
    t += '| \uD30C\uC77C | \uC704 \uB0B4\uC6A9\uC758 SHA-256 |\n|---|---|\n' + ''.join('| `%s` | `%s` |\n' % (f, sha(csv[f].encode())) for f in CSV_FILES)
    B.append(t)
    TV['TV-LOG-004'] = ('Sample CSV rows of the same sample', ['INF-SERIAL-v1:STANDARD'],
                        [(f, {'file': f}, {'content': csv[f], 'sha256': sha(csv[f].encode())}) for f in CSV_FILES])
    # 006
    M = manifest(csv, st, H)
    mtext = pretty(M) + '\n'
    mb = mtext.encode('utf-8')
    M8 = dict(M); M8['run'] = dict(M['run'], run_index=8)
    Menv = dict(M); Menv['env'] = dict(M['env'], cpu_model='other CPU', wall_s=9.0)
    assert digest(Menv) == M['manifest_digest'] and digest(M8) != M['manifest_digest']
    B.append('## TV-LOG-006\n\n| \uD56D\uBAA9 | \uAE30\uB300\uAC12 |\n|---|---|\n| \uD30C\uC77C \uD06C\uAE30 | %d \uBC14\uC774\uD2B8 |\n| \uD30C\uC77C SHA-256 | `%s` |\n'
             '| manifest_digest | `%s` |\n| config.hash_cell | `%s` |\n\n```json\n%s```\n'
             % (len(mb), sha(mb), M['manifest_digest'], M['config']['hash_cell'], mtext))
    dk = '```json\n%s\n```\n\n```json\n%s\n```\n\n| \uD310 | Declared WCET \uCE78 |\n|---|---|\n| \uCE21\uC815\uAC12 \uD310 | `%s` |\n| \uCD9C\uCC98 \uC0C1\uC218·\uC124\uACC4\uAC12 \uD310 | `%s` |\n' % (
        pretty(DK_MEASURED), pretty(DK_PUBLISHED), wcet_cell({'decision_kinds': DK_MEASURED}),
        wcet_cell({'decision_kinds': DK_PUBLISHED}))
    B.append('## TV-LOG-006 decision_kinds\n\n' + dk)
    TV['TV-LOG-006'] = ('Sample run manifest, summary hash and schema check', ['INF-MANIFEST-v1:JSON-2020-12'],
                        [('manifest', {'json_file': 'manifest.json'},
                          {'content': mtext, 'bytes': len(mb), 'sha256': sha(mb), 'manifest_digest': M['manifest_digest'],
                           'hash_cell': M['config']['hash_cell']}),
                         ('decision kinds MEASURED', {'json': pretty(DK_MEASURED) + '\n'},
                          {'card_cell': wcet_cell({'decision_kinds': DK_MEASURED})}),
                         ('decision kinds PUBLISHED and DESIGN', {'json': pretty(DK_PUBLISHED) + '\n'},
                          {'card_cell': wcet_cell({'decision_kinds': DK_PUBLISHED})})])
    # 007
    done = 'status=OK\nresult_hash=%s\nmanifest_sha256=%s\n' % (H, sha(mb))
    B.append('## TV-LOG-007\n\n' + ''.join('| %s | `%s` |\n' % (x, folder(*x)) for x in TV007)
             + '\nDONE %d bytes `%s`\n\n```text\n%s```\n' % (len(done), sha(done.encode()), done))
    TV['TV-LOG-007'] = ('Run folder names and the DONE file', ['INF-CAMPAIGN-v1:STANDARD'],
                        [('folder %d' % i, {'kind': k, 'id': a, 'cell_or_seed': c, 'run': r}, {'folder': folder(k, a, c, r)})
                         for i, (k, a, c, r) in enumerate(TV007)]
                        + [('DONE', {'manifest': 'TV-LOG-006'}, {'content': done, 'sha256': sha(done.encode())})])
    # 008
    md = card_md(M); tex = card_tex(M); mdw = card_md(M, True)
    Mo = dict(M); Mo['scenario'] = dict(M['scenario'], truth_envelope=dict(M['scenario']['truth_envelope'],
                                                                          outside=['RANGE', 'ELEV']))
    mdo = card_md(Mo)
    B.append('## TV-LOG-008\n\n| \uD56D\uBAA9 | \uAE30\uB300\uAC12 |\n|---|---|\n| md | `%s` |\n| tex | `%s` |\n| md W-REGISTRY | `%s` |\n'
             '| md outside RANGE, ELEV | `%s` |\n\n```text\n%s```\n\n```text\n%s```\n\noutside line: `%s`\n'
             % (sha(md.encode()), sha(tex.encode()), sha(mdw.encode()), sha(mdo.encode()), md, tex,
                envelope_line(Mo['scenario']['truth_envelope'])))
    TV['TV-LOG-008'] = ('Model card Markdown and LaTeX from the sample manifest', ['INF-MODELCARD-v1:STANDARD'],
                        [('card', {'manifest': 'TV-LOG-006'},
                          {'model_card_md': md, 'md_sha256': sha(md.encode()), 'tex_sha256': sha(tex.encode()),
                           'md_w_registry_sha256': sha(mdw.encode()), 'md_outside_range_elev_sha256': sha(mdo.encode())})])
    # 009
    rho0, nbytes, Hc, bfiles, runs = tv009()
    B.append('## TV-LOG-009\n\n| rho(0,0) | `%s` (%d) |\n| stream bytes | %d |\n| H_camp | `%s` |\n\n```text\nbatch_runs.csv\n%s\nbatch_cells.csv\n%s```\n'
             % (rho0.hex(), len(rho0), nbytes, Hc, bfiles['batch_runs.csv'], bfiles['batch_cells.csv']))
    TV['TV-LOG-009'] = ('Campaign hash and aggregation rows', ['INF-CAMPAIGN-v1:STANDARD'],
                        [('campaign', {'cells': 2, 'runs_per_cell': 3},
                          {'rho_0_0_hex': rho0.hex(), 'stream_bytes': nbytes, 'campaign_hash': Hc,
                           'batch_runs_csv': bfiles['batch_runs.csv'], 'batch_cells_csv': bfiles['batch_cells.csv']})])
    # 010
    C = campaign_manifest(Hc, bfiles, runs)
    ctext = pretty(C) + '\n'; cb = ctext.encode('utf-8')
    Cenv = dict(C); Cenv['env'] = dict(C['env'], threads=8, wall_s=4.0)
    assert digest(Cenv) == C['manifest_digest']
    B.append('## TV-LOG-010\n\n| \uD56D\uBAA9 | \uAE30\uB300\uAC12 |\n|---|---|\n| \uD30C\uC77C \uD06C\uAE30 | %d \uBC14\uC774\uD2B8 |\n| \uD30C\uC77C SHA-256 | `%s` |\n'
             '| manifest_digest | `%s` |\n\n' % (len(cb), sha(cb), C['manifest_digest'])
             + ''.join('| `%s` | %d | `%s` |\n' % (x['path'], x['rows'], x['sha256']) for x in C['batch_files'])
             + '\n```json\n%s```\n' % ctext)
    TV['TV-LOG-010'] = ('Sample campaign manifest of the TV-LOG-009 campaign', ['INF-CAMPAIGN-v1:STANDARD'],
                        [('campaign manifest', {'campaign': 'TV-LOG-009'},
                          {'content': ctext, 'bytes': len(cb), 'sha256': sha(cb), 'manifest_digest': C['manifest_digest']})])
    # 011
    t11, r11 = tv011()
    B.append('## TV-LOG-011\n\n```text\n%s```\n\n' % t11 + ''.join(
        '| %s | %d | %s |\n' % (r[5], r[3], repr(r[7])) for r in r11) + '\nsha256 `%s`\n' % sha(t11.encode()))
    TV['TV-LOG-011'] = ('Class rows of the cell aggregation', ['INF-CAMPAIGN-v1:STANDARD'],
                        [('class rows', {'targets': [list(map(str, r)) for r in TV011]},
                          {'batch_cells_csv': t11, 'sha256': sha(t11.encode())})])
    for k, (title, models, cases) in TV.items():
        open(os.path.join(vec, k + '.toml'), 'w', encoding='utf-8', newline='\n').write(tv_file(k, title, models, cases, script_sha))
    for f in CSV_FILES:
        open(os.path.join(out, f), 'w', encoding='utf-8', newline='').write(csv[f])
    open(os.path.join(out, 'manifest.json'), 'w', encoding='utf-8', newline='').write(mtext)
    open(os.path.join(out, 'campaign_manifest.json'), 'w', encoding='utf-8', newline='').write(ctext)
    open(os.path.join(out, 'model_card.md'), 'w', encoding='utf-8', newline='').write(md)
    open(os.path.join(out, 'tv_log_blocks.md'), 'w', encoding='utf-8', newline='\n').write('\n'.join(B))
    print('H =', H)
    for s in ORDER: print(' ', s, st[s])
    print('manifest', len(mb), sha(mb), M['manifest_digest'])
    print('campaign manifest', len(cb), sha(cb), C['manifest_digest'])
    print('script sha256', script_sha)


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else 'out')
