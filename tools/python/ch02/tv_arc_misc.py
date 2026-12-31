# SPDX-License-Identifier: MIT
# tv_arc_misc.py -- CH02 test vectors TV-ARC-003 .. TV-ARC-008 (rules of CH02 written as executable reference code)
# TV-ARC-006 uses the host plugin API 1.0 (CH08 8.6.5); the not-in-registry row uses the
# reserved extension prefix (ALG-EXT-NEW-v1, as in the CH02 table).
# Usage: python -I tools/python/ch02/tv_arc_misc.py
import re

# ---------------------------------------------------------------- TV-ARC-003 exit code (EQ-02-003)
def exit_code(mode, internal_error, cfg_errors, statuses, interrupted=False, verify_failed=False,
              gui_script_failed=False):
    """mode: GUI or CLI; cfg_errors: command-level E-CFG count; statuses: status of every run of the plan after this invocation, including runs finished earlier. The lines of EQ-02-003 in order."""
    if internal_error: return 1
    if cfg_errors > 0: return 2
    if gui_script_failed: return 4
    if mode == 'GUI': return 0
    if interrupted: return 5
    if 'REJECTED' in statuses: return 2
    if any(s.startswith('ABORT_') for s in statuses): return 3
    if verify_failed: return 4
    return 0

cases3 = [
    ('CLI all OK', 'CLI', False, 0, ['OK'] * 3, False, False),
    ('CLI one ABORT_NUMERIC', 'CLI', False, 0, ['OK', 'ABORT_NUMERIC', 'OK'], False, False),
    ('CLI one REJECTED and one ABORT_IO', 'CLI', False, 0, ['REJECTED', 'ABORT_IO'], False, False),
    ('CLI bad --set before any run', 'CLI', False, 1, [], False, False),
    ('CLI internal error after ABORT_PLUGIN', 'CLI', True, 0, ['ABORT_PLUGIN'], False, False),
    ('CLI interrupted, one ABORT_RESOURCE', 'CLI', False, 0, ['OK', 'ABORT_RESOURCE'], True, False),
    ('CLI --verify mismatch', 'CLI', False, 0, [], False, True),
    ('CLI resume, nothing left, all OK', 'CLI', False, 0, ['OK'] * 4, False, False),
    ('GUI with ABORT_USER run', 'GUI', False, 0, ['ABORT_USER'], False, False),
]
print('TV-ARC-003')
for name, md, ie, ce, st, it, vf in cases3:
    print(f'  {name:40s} -> {exit_code(md, ie, ce, st, it, vf)}')

# ---------------------------------------------------------------- TV-ARC-004 triple buffer (EQ-02-004, Algorithm 2.6)
FRESH = 4
class TB:
    def __init__(self):
        self.s = 1            # middle index 1, not fresh
        self.w = 0            # writer (engine) back buffer
        self.f = 2            # reader (GUI) front buffer
        self.buf = [0, 0, 0]  # snapshot sequence number stored in each buffer
    def publish(self, seq):
        self.buf[self.w] = seq
        old = self.s; self.s = self.w | FRESH      # atomic exchange (acq_rel)
        self.w = old & 3
    def acquire(self):
        if (self.s & FRESH) == 0:                  # atomic load (acquire)
            return self.buf[self.f], False
        old = self.s; self.s = self.f              # atomic exchange (acq_rel); clears FRESH
        self.f = old & 3
        return self.buf[self.f], True
    def state(self):
        return (self.w, self.s & 3, 1 if self.s & FRESH else 0, self.f)

tb = TB()
ops = ['P1', 'P2', 'A', 'A', 'P3', 'A', 'P4', 'P5', 'P6', 'A', 'A', 'P7', 'A']
print('TV-ARC-004  initial (w,m,F,f) =', tb.state())
for op in ops:
    if op[0] == 'P':
        tb.publish(int(op[1:])); res = ''
    else:
        seq, new = tb.acquire(); res = f'seq={seq} new={int(new)}'
    st = tb.state()
    assert sorted([st[0], st[1], st[3]]) == [0, 1, 2]
    print(f'  {op:3s} -> (w,m,F,f)={st} {res}')

# ---------------------------------------------------------------- TV-ARC-005 boundary field names (rule 2.2a.1)
SUFFIX = {'us': '_us', 's': '_s', 'm': '_m', 'm/s': '_mps', 'm/s2': '_mps2', 'rad': '_rad',
          'rad/s': '_radps', 'dB': '_db', 'dBsm': '_dbsm', 'm2': '_m2', 'm3/s2': '_m3ps2',
          'Hz': '_hz', 'J': '_j', 'W': '_w', 'kg/m2': '_kgpm2', '-': None}
ALL_SUFFIXES = ['_us', '_s', '_m', '_km', '_mps', '_mps2', '_rad', '_radps', '_deg', '_db', '_dbsm',
                '_m2', '_m3ps2', '_hz', '_j', '_w', '_kgpm2', '_lin']
NAME_RE = re.compile(r'^[a-z][a-z0-9]*(_[a-z0-9]+)*$')

def unit_suffix_of(name):
    best = None
    for s in ALL_SUFFIXES:
        if name.endswith(s) and len(name) > len(s):
            if best is None or len(s) > len(best): best = s
    return best

def check_field(name, ftype, unit):
    if not NAME_RE.match(name): return 'FAIL(name)'
    if unit in ('deg', 'km'): return 'FAIL(unit not allowed in boundary types)'
    suf = unit_suffix_of(name)
    if ftype == 'Time':
        return 'PASS' if (unit == 'us' and suf == '_us') else 'FAIL(Time needs _us)'
    if ftype in ('double', 'Vec', 'Mat'):
        if unit == '-':
            return 'PASS' if suf in (None, '_lin') else 'FAIL(dimensionless with unit suffix)'
        want = SUFFIX.get(unit)
        return 'PASS' if suf == want else f'FAIL(expects {want})'
    # integers, enums, bools, ids
    if unit != '-': return 'FAIL(non-real field with unit)'
    return 'PASS' if suf in (None,) else 'FAIL(non-real field with unit suffix)'

cases5 = [('range_m', 'double', 'm'), ('range', 'double', 'm'), ('t_meas_us', 'Time', 'us'),
          ('t_meas', 'Time', 'us'), ('snr_lin', 'double', '-'), ('rho_be', 'double', '-'),
          ('b_hat_rad', 'double', 'rad'), ('b_hat', 'double', 'rad'), ('b_deg', 'double', 'deg'),
          ('pointing_loss_db', 'double', 'dB'), ('snr_db', 'double', '-'), ('vr_mps', 'double', 'm/s'),
          ('p_ecef_m', 'Vec', 'm'), ('a_ecef_mps2', 'Vec', 'm/s2'), ('energy_j', 'double', 'J'),
          ('n_bins_gate', 'uint16', '-'), ('look_k', 'uint8', '-'), ('gate_half_m', 'double', 'm'),
          ('tau_e_s', 'double', 's'), ('Range_m', 'double', 'm')]
print('TV-ARC-005')
for c in cases5:
    print(f'  {c[0]:18s} {c[1]:7s} {c[2]:5s} -> {check_field(*c)}')

# ---------------------------------------------------------------- TV-ARC-006 plugin registration (2.7a)
HOST = (1, 0)   # SIM_PLUGIN_API_MAJOR.SIM_PLUGIN_API_MINOR (CH08 8.6.5)
ALG_RE = re.compile(r'^ALG-[A-Z0-9]+(-[A-Z0-9]+)*-v[1-9][0-9]{0,17}$')
def reg_check(alg_id, api, registry_ids, table_ids):
    if not ALG_RE.fullmatch(alg_id): return 'BUILD-FAIL(bad ALG ID)'
    if api[0] != HOST[0]: return 'BUILD-FAIL(static_assert API MAJOR)'
    if table_ids.count(alg_id) > 1: return 'BUILD-FAIL(duplicate ALG ID)'
    if alg_id not in registry_ids: return 'BUILD-FAIL(ALG ID not in registry)'
    if api[1] > HOST[1]: return 'E-CFG when selected (CFG_PLUGIN)'
    return 'OK'
reg = ['ALG-EDF-v1', 'ALG-WMDD-v1', 'ALG-EXT-DEMO-v1']
cases6 = [('ALG-EDF-v1', (1, 0), ['ALG-EDF-v1']), ('ALG-EDF-v1', HOST, ['ALG-EDF-v1']),
          ('ALG-EXT-DEMO-v1', (HOST[0], HOST[1] + 1), ['ALG-EXT-DEMO-v1']), ('ALG-WMDD-v1', (2, 0), ['ALG-WMDD-v1']),
          ('ALG-WMDD-v1', HOST, ['ALG-WMDD-v1', 'ALG-WMDD-v1']), ('ALG-EXT-NEW-v1', (1, 0), ['ALG-EXT-NEW-v1']),
          ('ALG-edf-v1', (1, 0), ['ALG-edf-v1'])]
print('TV-ARC-006')
for a, api, tbl in cases6:
    print(f'  {a:16s} api={api[0]}.{api[1]} -> {reg_check(a, api, reg, tbl)}')

# ---------------------------------------------------------------- TV-ARC-007 target dependency rule (2.1.3)
ALLOWED = {
    'sim_api': set(),
    'sim_base': {'sim_api'},
    'sim_core': {'sim_base', 'sim_api', 'tomlplusplus'},
    'sim_world': {'sim_core', 'sim_base', 'sim_api'},
    'sim_control': {'sim_core', 'sim_base', 'sim_api'},
    'sim_plugins': {'sim_base', 'sim_api'},
    'sim_eval': {'sim_world', 'sim_core', 'sim_base', 'sim_api'},
    'sim_log': {'sim_core', 'sim_base', 'sim_api', 'sim_platform'},
    'sim_platform': set(),
    'sim_app': {'sim_world', 'sim_control', 'sim_plugins', 'sim_eval', 'sim_log', 'sim_core', 'sim_base',
                'sim_api', 'sim_platform'},
    'sim_gui': {'sim_app', 'imgui', 'implot', 'sim_platform'},
    'sim_exe': {'sim_app', 'sim_gui'},
}
def closure(edges):
    out = {}
    for a in edges:
        seen, st = set(), list(edges[a])
        while st:
            b = st.pop()
            if b in seen: continue
            seen.add(b); st.extend(edges.get(b, ()))
        out[a] = seen
    return out
def dep_check(edges):
    viol = []
    for a, bs in sorted(edges.items()):
        for b in sorted(bs):
            if b not in ALLOWED.get(a, set()): viol.append(f'{a}->{b}')
    # cycles
    cl = closure(edges)
    cyc = sorted(a for a in edges if a in cl[a])
    return viol, cyc
base = {k: set(v) for k, v in ALLOWED.items()}
g1 = {k: set(v) for k, v in ALLOWED.items()}
g2 = {k: set(v) for k, v in ALLOWED.items()}; g2['sim_control'].add('sim_world')
g3 = {k: set(v) for k, v in ALLOWED.items()}; g3['sim_plugins'].add('sim_core')
g4 = {k: set(v) for k, v in ALLOWED.items()}; g4['sim_eval'].add('sim_control')
g5 = {k: set(v) for k, v in ALLOWED.items()}; g5['sim_core'].add('sim_log'); g5['sim_log'].add('sim_core')
print('TV-ARC-007')
for n, g in [('as declared', g1), ('control->world', g2), ('plugins->core', g3), ('eval->control', g4),
             ('core->log', g5)]:
    v, c = dep_check(g)
    print(f'  {n:16s} violations={v} cycles={c}')

# ---------------------------------------------------------------- TV-ARC-008 compile options (2.10.5, EQ-02-010)
REQ_COMMON = ['/std:c++20', '/permissive-', '/utf-8', '/W4', '/EHsc', '/fp:precise', '/Zc:__cplusplus']
REQ_REL = ['/O2', '/MT']
FORBID_EXACT = {'/fp:fast', '/fp:contract', '/fp:strict', '/fp:except', '/Qpar', '/Qfast_transcendentals',
                '/MD', '/MDd', '/openmp', '/openmp:llvm', '/openmp:experimental', '/GL'}
FORBID_PREFIX = ['/arch:', '/favor:']
def canon(tokens):
    out = []
    for t in tokens:
        t = t.strip()
        if not t: continue
        if t.startswith('-'): t = '/' + t[1:]
        if t.startswith('/D') or t.startswith('/I') or t.startswith('/external:I'): continue   # defines and paths are not options
        out.append(t)
    return out
def flags_check(tokens, config):
    t = canon(tokens)
    forb = [x for x in t if x in FORBID_EXACT or any(x.startswith(p) for p in FORBID_PREFIX)]
    req = REQ_COMMON + (REQ_REL if config == 'Release' else [])
    missing = [x for x in req if x not in t]
    return ' '.join(t), missing, forb
good = ['/DWIN32', '/D_WINDOWS', '/std:c++20', '/permissive-', '/utf-8', '/W4', '/EHsc', '/fp:precise',
        '/Zc:__cplusplus', '/O2', '/Ob2', '/DNDEBUG', '/MT']
cases8 = [('release ok', good, 'Release'), ('dash form', [x.replace('/', '-', 1) for x in good], 'Release'),
          ('fp:fast added', good + ['/fp:fast'], 'Release'), ('arch AVX2', good + ['/arch:AVX2'], 'Release'),
          ('MD runtime', [x if x != '/MT' else '/MD' for x in good], 'Release'),
          ('debug ok', [x for x in good if x not in ('/O2', '/Ob2', '/DNDEBUG', '/MT')] + ['/Od', '/MTd', '/Zi', '/RTC1'], 'Debug')]
print('TV-ARC-008')
for n, f, c in cases8:
    s, m, fb = flags_check(f, c)
    print(f'  {n:14s} missing={m} forbidden={fb}')
    if n in ('release ok', 'dash form'): print('     canonical:', s)
