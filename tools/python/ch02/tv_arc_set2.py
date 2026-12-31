# SPDX-License-Identifier: MIT
# tv_arc_set2.py -- CH02 test vectors, second set: TV-ARC-001 (escaped label, hashes unchanged), TV-ARC-003 (all rows
#   of EQ-02-003), TV-ARC-005 (suffix set restricted to sfx(u) and _lin), TV-ARC-007 (with target sim_serial),
#   TV-ARC-009 run memory (EQ-02-007, S_snap of CH13 TV-GUI-007) and TV-ARC-010 (the commands and options of
#   2.5.1 - 2.5.2).
# Independent calculation of the architecture examples.
# Usage: python -I tools/python/ch02/tv_arc_set2.py [<out_file>]
import hashlib, math, re, sys, tomllib
from decimal import Decimal
from fractions import Fraction

sys.stdout.reconfigure(encoding='utf-8')

out = []
def p(*a):
    s = ' '.join(str(x) for x in a); out.append(s); print(s)

# ------------------------------------------------------------------ JCS and J (CH10 EQ-10-002, RFC 8785)
def num(x):
    if x == 0.0: return '0'
    sg = '-' if x < 0 else ''
    d = Decimal(repr(abs(x))).normalize(); t = d.as_tuple()
    s = ''.join(map(str, t.digits)); k = len(s); n = k + t.exponent
    if k <= n <= 21: r = s + '0' * (n - k)
    elif 0 < n <= 21: r = s[:n] + '.' + s[n:]
    elif -6 < n <= 0: r = '0.' + '0' * (-n) + s
    else:
        e = n - 1; r = (s if k == 1 else s[0] + '.' + s[1:]) + 'e' + ('+' if e >= 0 else '-') + str(abs(e))
    return sg + r
def jstr(s):
    o = ['"']
    for ch in s:
        c = ord(ch)
        if ch in '"\\': o.append('\\' + ch)
        elif c < 0x20: o.append({8: r'\b', 9: r'\t', 10: r'\n', 12: r'\f', 13: r'\r'}.get(c, r'\u%04x' % c))
        else: o.append(ch)
    return ''.join(o) + '"'
def J(v):
    if isinstance(v, bool): return v
    if isinstance(v, int): return str(v)
    if isinstance(v, float): return v
    if isinstance(v, dict): return {k: J(x) for k, x in v.items()}
    if isinstance(v, list): return [J(x) for x in v]
    return v
def jcs(v):
    if v is True: return 'true'
    if v is False: return 'false'
    if v is None: return 'null'
    if isinstance(v, str): return jstr(v)
    if isinstance(v, float): return num(v)
    if isinstance(v, list): return '[' + ','.join(jcs(x) for x in v) + ']'
    ks = sorted(v, key=lambda k: k.encode('utf-16-be'))
    return '{' + ','.join(jstr(k) + ':' + jcs(v[k]) for k in ks) + '}'

p('== TV-ARC-001 (label escaped)')
base = '''[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-TV-ARC"
resolution = "CONFIG"

[run]
master_seed = 9007199254740993
index = 7
end_us = 60_000_000

[models]
MDL-RAD-LOOKCOMB-v1 = "NCI"

[radar_control]
pfa_lin = 1e-06

[logging]
level = "L1"

[track_class.aircraft]
dwells = 3
weight = 2.0
band_edges_m = [0.0, 80000.0]
label = "LABEL"
'''
raw = '\uD56D\uACF5\uAE30'
forms = {r'A (\u escapes)': base.replace('"LABEL"', r'"\uD56D\uACF5\uAE30"'),
         r'A2 (\U escapes)': base.replace('"LABEL"', r'"\U0000D56D\U0000ACF5\U0000AE30"'),
         'old A (raw UTF-8)': base.replace('"LABEL"', '"' + raw + '"')}
hs = {}
for n, txt in forms.items():
    tree = tomllib.loads(txt); b = jcs(J(tree)).encode('utf-8'); h = hashlib.sha256(b).hexdigest(); hs[n] = h
    p(f'  {n:18s} bytes={len(b)} h_cfg={h}')
p('  label code points', [hex(ord(c)) for c in raw], 'UTF-8', raw.encode('utf-8').hex(' ').upper())
p('  all equal:', len(set(hs.values())) == 1)
p('  doc A hash      9a11a3e5b8950b719755c6b281a1e8f3d7eee93bf2d5d0bf96dd43aadf98ef3b matches:',
  hs[r'A (\u escapes)'] == '9a11a3e5b8950b719755c6b281a1e8f3d7eee93bf2d5d0bf96dd43aadf98ef3b')
for n, mod, exp in [('B', ('9007199254740993', '9007199254740992'), '160b9f1fe82977c9185a89a855ed8a07dd22ee220becac7fdda518ad285fd4ce'),
                    ('C', ('dwells = 3', 'dwells = 3.0'), 'bdfd55b235cc173975e5b9036947126cbe5e18937fce993c147a77db4f1d6a1f')]:
    txt = forms[r'A (\u escapes)'].replace(*mod)
    h = hashlib.sha256(jcs(J(tomllib.loads(txt))).encode()).hexdigest()
    p(f'  {n} {h} matches doc: {h == exp}')

# ------------------------------------------------------------------ TV-ARC-003 (EQ-02-003)
p('== TV-ARC-003')
def exit_code(mode, internal, cmd_cfg, states, user_int, verify_fail):
    if internal: return 1
    if cmd_cfg: return 2
    if mode.startswith('GUI') and 'step timeout' in mode: return 4
    if mode.startswith('GUI'): return 0
    if user_int: return 5
    if 'REJECTED' in states: return 2
    if any(s.startswith('ABORT_') for s in states): return 3
    if verify_fail: return 4
    return 0
rows = [('CLI', 0, 0, ['OK'] * 3, 0, 0, 0), ('CLI', 0, 0, ['OK', 'ABORT_NUMERIC', 'OK'], 0, 0, 3),
        ('CLI', 0, 0, ['REJECTED', 'ABORT_IO'], 0, 0, 2), ('CLI', 0, 1, [], 0, 0, 2),
        ('CLI', 1, 0, ['ABORT_PLUGIN'], 0, 0, 1), ('CLI', 0, 0, ['OK', 'ABORT_RESOURCE'], 1, 0, 5),
        ('CLI', 0, 0, [], 0, 1, 4), ('CLI(resume, none left)', 0, 0, ['OK'] * 4, 0, 0, 0),
        ('GUI', 0, 0, ['ABORT_USER'], 0, 0, 0), ('GUI(--gui-script, syntax error)', 0, 1, [], 0, 0, 2),
        # rows with resume, aggregation check and --gui-script step timeout
        ('CLI(resume, RESUME_MISMATCH)', 0, 1, ['OK'] * 4, 0, 0, 2),
        ('CLI(hash mismatch before aggregation)', 1, 0, ['OK'] * 4, 0, 0, 1),
        ('GUI(--gui-script, step timeout)', 0, 0, ['ABORT_USER'], 0, 0, 4)]
bad = 0
for r in rows:
    got = exit_code(*r[:6]); bad += got != r[6]
    p(f'  {r[0]:40s} internal={r[1]} cmdcfg={r[2]} states={r[3]} int={r[4]} vfail={r[5]} -> {got} (doc {r[6]})')
p('  rows', len(rows), 'mismatches', bad)

# ------------------------------------------------------------------ TV-ARC-005 (EQ-02-008)
p('== TV-ARC-005')
SFX = {'us': '_us', 's': '_s', 'm': '_m', 'mps': '_mps', 'mps2': '_mps2', 'rad': '_rad', 'radps': '_radps',
       'db': '_db', 'dbsm': '_dbsm', 'm2': '_m2', 'm3ps2': '_m3ps2', 'hz': '_hz', 'j': '_j', 'w': '_w', 'kgpm2': '_kgpm2'}
CAND = sorted(set(SFX.values()) | {'_lin'}, key=len, reverse=True)
OLD = sorted(['_us', '_s', '_m', '_km', '_mps', '_mps2', '_mps3', '_rad', '_radps', '_deg', '_db', '_dbsm', '_m2', '_m3ps2',
              '_m2ps4', '_rad2ps2', '_hz', '_j', '_w', '_k', '_jpk', '_prad', '_perm', '_per_s', '_kgpm2', '_lin'], key=len, reverse=True)
def suf(n, cand):
    for c in cand:
        if n.endswith(c) and len(n) > len(c): return c
    return ''
REAL = {'double', 'Vec<3>'}
def ok(n, tau, u, cand=CAND):
    if not re.fullmatch(r'[a-z][a-z0-9]*(_[a-z0-9]+)*', n): return False
    if u in ('deg', 'km'): return False
    s = suf(n, cand)
    if tau == 'Time': return s == '_us' and u == 'us'
    if tau in REAL and u != '-': return s == SFX.get(u, None)
    if tau in REAL: return s in ('', '_lin')
    return s == '' and u == '-'
tv5 = [('range_m', 'double', 'm', True), ('range', 'double', 'm', False), ('t_meas_us', 'Time', 'us', True),
       ('t_meas', 'Time', 'us', False), ('snr_lin', 'double', '-', True), ('rho_be', 'double', '-', True),
       ('b_hat_rad', 'double', 'rad', True), ('b_hat', 'double', 'rad', False), ('b_deg', 'double', 'deg', False),
       ('pointing_loss_db', 'double', 'db', True), ('snr_db', 'double', '-', False), ('vr_mps', 'double', 'mps', True),
       ('p_ecef_m', 'Vec<3>', 'm', True), ('a_ecef_mps2', 'Vec<3>', 'mps2', True), ('energy_j', 'double', 'j', True),
       ('n_bins_gate', 'uint16_t', '-', True), ('look_k', 'uint8_t', '-', True), ('gate_half_m', 'double', 'm', True),
       ('tau_e_s', 'double', 's', True), ('Range_m', 'double', 'm', False),
       ('rate_per_s', 'double', '-', None)]   # new row; expected value computed below
bad = 0
for n, t, u, e in tv5:
    new, old = ok(n, t, u), ok(n, t, u, OLD)
    flag = '' if e is None else ('' if new == e else '  <-- MISMATCH')
    if e is not None and new != e: bad += 1
    p(f'  {n:18s} {t:9s} {u:5s} new={new!s:5s} (suf {suf(n, CAND) or "-":6s}) old-rule={old!s:5s} (suf {suf(n, OLD) or "-"}){flag}')
p('  rows', len(tv5), 'mismatches against the document', bad)

# ------------------------------------------------------------------ TV-ARC-007 (2.1.3 with sim_serial)
p('== TV-ARC-007 (with sim_serial)')
ALLOWED = {'sim_api': set(), 'sim_base': {'sim_api'}, 'sim_serial': {'sim_base', 'sim_api', 'tomlplusplus'},
           'sim_core': {'sim_serial', 'sim_base', 'sim_api', 'tomlplusplus'},
           'sim_world': {'sim_core', 'sim_base', 'sim_api'}, 'sim_control': {'sim_core', 'sim_base', 'sim_api'},
           'sim_plugins': {'sim_base', 'sim_api'}, 'sim_eval': {'sim_world', 'sim_core', 'sim_base', 'sim_api'},
           'sim_log': {'sim_core', 'sim_base', 'sim_api', 'sim_platform'}, 'sim_platform': set(),
           'sim_app': {'sim_world', 'sim_control', 'sim_plugins', 'sim_eval', 'sim_log', 'sim_core', 'sim_serial', 'sim_base',
                       'sim_api', 'sim_platform'},
           'sim_gui': {'sim_app', 'imgui', 'implot', 'sim_platform'}, 'pharos': {'sim_app', 'sim_gui'},
           'sim_regtool': {'sim_serial', 'sim_base', 'sim_api'}}
def clos(E):
    r = {}
    for a in E:
        seen, st = set(), list(E[a])
        while st:
            b = st.pop()
            if b in seen: continue
            seen.add(b); st.extend(E.get(b, ()))
        r[a] = seen
    return r
CL = clos(ALLOWED)
def check(E, inc=()):
    v = [f'{a}->{b}' for a in sorted(E) for b in sorted(E[a]) if b not in ALLOWED.get(a, set())]
    for a, b in inc:
        a2 = 'sim_plugins' if a.startswith('sim_plugin_') else a
        if b.startswith('sim_') and b != a2 and b not in CL[a2]: v.append(f'{a}=>{b}')
    c = clos(E); cyc = sorted(a for a in E if a in c[a])
    return v, cyc
def g(**add):
    e = {k: set(x) for k, x in ALLOWED.items()}
    for a, b in add.items(): e[a].add(b)
    return e
for n, e, inc in [('as declared', g(), ()), ('+ control->world', g(sim_control='sim_world'), ()),
                  ('+ plugins->core', g(sim_plugins='sim_core'), ()), ('+ eval->control', g(sim_eval='sim_control'), ()),
                  ('+ core->log', g(sim_core='sim_log'), ()), ('as declared + gui TU includes core header', g(), (('sim_gui', 'sim_core'),))]:
    v, c = check(e, inc); p(f'  {n:45s} violations={v} cycles={c}')
p('  CLOSURE[sim_control] =', sorted(CL['sim_control'])); p('  CLOSURE[sim_plugins] =', sorted(CL['sim_plugins']))
p('  library targets (2.0.1 count):', len([t for t in ALLOWED if t not in ('pharos', 'sim_regtool')]))

# ------------------------------------------------------------------ TV-ARC-009 run memory (EQ-02-007)
p('== TV-ARC-009 run memory')
MiB = 2 ** 20
Ntgt, Ntrk, Tend_s, h_s, Nq, nf, bf, Njob = 300, 300, 200.0, 0.05, 2000, 13, MiB, 300 + 600 + 10   # track + search cell + host jobs (CH13 TV-GUI-007)
cols = {'DWELL': 22, 'DWELL_TRUTH': 46, 'DET': 29, 'LOOK': 126, 'EVENT': 17, 'TRUTH': 17, 'EVAL': 17}
Nring = {'DWELL': 8192, 'DWELL_TRUTH': 16384, 'DET': 8192, 'LOOK': 8192, 'EVENT': 16384, 'TRUTH': 8192, 'EVAL': 4096}
b = {q: 8 * c for q, c in cols.items()}
p('  b_q =', b)
grid = Ntgt * (round(Tend_s / h_s) + 1) * 72
trk = Ntrk * (2 * 56 * 8 + 2048)
q = 64 * Nq
logb = nf * bf
fixed = 256 + 400 * Ntrk + 160 * Ntgt + 128 * Njob
ring = sum(Nring[x] * b[x] for x in cols) + 1024 * 80 + 262144   # OCC ring and string area (CH13 13.3b.4)
S = fixed + ring
snap = 3 * S
tot = grid + trk + q + logb + snap
def r2(x): return f'{math.floor(Fraction(x) * 100 + Fraction(1, 2)) / 100:.2f}'
for n, v in [('truth grid', grid), ('tracks', trk), ('event queue', q), ('log buffers', logb), ('snapshots', snap)]:
    p(f'  {n:12s} {v:>11d} B = {r2(v / MiB)} MiB')
p(f'  S_snap fixed {fixed} B, rings+OCC+strings {ring} B, slot {S} B, three slots {snap} B')
p(f'  total {tot} B = {r2(tot / MiB)} MiB')
arch = 2**18 * 176 + 2**17 * 368 + 2**18 * 1000 + 2**19 * 136 + 2**17 * 136 + 2**17 * 232 + 2**17 * 136
p(f'  render archive max {arch} B = {r2(arch / MiB)} MiB ; B_run + archive = {tot + arch} B = {r2((tot + arch) / MiB)} MiB '
  f'= {(tot + arch) / 1e9:.4f} GB (<= 1.0e9: {tot + arch <= 1e9})')
p(f'  N_Q queue 64 * 4194304 = {64 * 4194304} B = {64 * 4194304 / MiB:.0f} MiB')
p(f'  grid rounds T_end/Delta_E = 200 s / 0.05 s = {200 / 0.05:.0f}')

# ------------------------------------------------------------------ TV-ARC-010 (2.5.3)
p('== TV-ARC-010')
CMD = {'--run': 'path', '--campaign': 'path', '--replay': 'path', '--gui-script': 'path', '--validate': 'path',
       '--model-card': 'path', '--verify': 'bundle', '--list': 'kind', '--version': None, '--help': None}
OPT = {'--set': 'setexpr', '--allow-unknown-keys': None, '--seed': (0, 2**63 - 1), '--run-index': (0, 2**32 - 1),
       '--out': 'path', '--threads': (1, 256), '--rerun-aborted': None, '--verify-done': None, '--overwrite': None}
# applicability: option -> {command: 'R' (required) | 'O' (optional)}
APPLY = {'--set': {c: 'O' for c in ('--run', '--campaign', '--validate')},
         '--allow-unknown-keys': {c: 'O' for c in ('--run', '--campaign', '--validate')},
         '--seed': {'--run': 'O', '--validate': 'O'}, '--run-index': {'--run': 'O'},
         '--out': {'--run': 'R', '--campaign': 'R', '--verify': 'O'},
         '--threads': {'--campaign': 'O'}, '--rerun-aborted': {'--campaign': 'O'}, '--verify-done': {'--campaign': 'O'},
         '--overwrite': {'--run': 'O'}}
def parse(argv):
    cmds, opts, i = [], [], 0
    while i < len(argv):
        t = argv[i]
        if t in CMD:
            k = CMD[t]; cmds.append(t)
            if k == 'path':
                if i + 1 >= len(argv): return 'CLI_VALUE'
                i += 2; continue
            if k == 'kind':
                if i + 1 >= len(argv) or argv[i + 1] not in ('models', 'plugins'): return 'CLI_VALUE'
                i += 2; continue
            if k == 'bundle':
                if i + 1 < len(argv) and argv[i + 1] in ('smoke', 'vectors', 'golden', 'all'): i += 2; continue
                i += 1; continue
            i += 1; continue
        if t in OPT:
            k = OPT[t]; opts.append(t)
            if k is None: i += 1; continue
            if i + 1 >= len(argv): return 'CLI_VALUE'
            v = argv[i + 1]
            if isinstance(k, tuple):
                if not re.fullmatch(r'[0-9]+', v) or not (k[0] <= int(v) <= k[1]): return 'CLI_VALUE'
            i += 2; continue
        return 'CLI_UNKNOWN_OPTION'
    if len(cmds) != 1: return 'CLI_COMMANDS'
    c = cmds[0]
    if any(opts.count(o) > 1 for o in set(opts) if o != '--set'): return 'CLI_DUPLICATE'
    if any(c not in APPLY[o] for o in opts): return 'CLI_NOT_APPLICABLE'
    for o, m in APPLY.items():
        if m.get(c) == 'R' and o not in opts: return 'CLI_REQUIRED'
    return 'OK'
cases = {
 'CLI_COMMANDS': ['--seed 1', '--run a.toml --campaign c.toml --out o', '--run a.toml --run b.toml --out o', '--version --help'],
 'CLI_UNKNOWN_OPTION': ['--run a.toml --out o --fast', '--run a.toml --out=o', '-run a.toml --out o', '--list models extra'],
 'CLI_VALUE': ['--run a.toml --out o --seed -1', '--run a.toml --out o --seed 9223372036854775808',
               '--campaign c.toml --out o --threads 0', '--list scenarios'],
 'CLI_DUPLICATE': ['--run a.toml --out o --seed 1 --seed 2', '--run a.toml --out o --out p',
                   '--campaign c.toml --out o --threads 2 --threads 4', '--run a.toml --out o --overwrite --overwrite'],
 'CLI_NOT_APPLICABLE': ['--campaign c.toml --out o --seed 1', '--campaign c.toml --out o --overwrite',
                        '--run a.toml --out o --threads 2', '--version --out o'],
 'CLI_REQUIRED': ['--run a.toml', '--campaign c.toml', '--run a.toml --seed 3', '--campaign c.toml --threads 2'],
}
bad = n = 0
for exp, lst in cases.items():
    for a in lst:
        got = parse(a.split()); n += 1; bad += got != exp
        p(f'  {exp:20s} {got:20s} {a}')
passes = ['--run a.toml --out o --seed 9223372036854775807 --run-index 4294967295', '--verify',
          '--validate a.toml --seed 3', '--campaign c.toml --out o --threads 256 --rerun-aborted --verify-done']
for a in passes:
    got = parse(a.split()); bad += got != 'OK'
    p(f'  {"OK":20s} {got:20s} {a}')
p('  error cases', n, 'pass cases', len(passes), 'mismatches', bad)

if len(sys.argv) > 1:
    with open(sys.argv[1], 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(out) + '\n')
