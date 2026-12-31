# SPDX-License-Identifier: MIT
# tv_validate.py -- CH10 TV-SCN-012 helper with the base scenario SCN-ARC-SINGLE (scenarios/scn_arc_single.toml).
#   * S0 rows 1-6 (and the three inputs of row 3): TOML 1.0 level classification with Python tomllib (BOM, date/time,
#     inf/nan/1e400, duplicate key, table then array of tables, 64-bit overflow).
#   * the base file and the inputs of rows 9, 10, 19 - 22 parse as TOML 1.0;
#   * row 22: end of the first turn of SCN-ARC-SINGLE (t_off,1 + tau_f, EQ-10-010) and the second-turn start used;
#   * rows 20 and 23: with arc.turns = [] the arc slant range stays at 150 000 m, outside the receive window of
#     waveform 8 with a 1 ms dwell (135 865.9 m, CH04 EQ-04-037) and inside the one with a 2 ms dwell (285 762.2 m);
#   * row 24: the same at 290 000 m, outside both.
# Rules beyond S0 are expected outcomes of the chapter rules, not computed here.
# Run: python -I tools/python/ch10/tv_validate.py
import datetime, json, math, os, sys, tomllib
sys.dont_write_bytecode = True  # no __pycache__ under tools/
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tv_arc import expand_arc, simulate, FALL_US

sys.stdout.reconfigure(encoding='utf-8')

BASE = '''# SPDX-License-Identifier: MIT
# scenarios/scn_arc_single.toml -- SCN-ARC-SINGLE
# One aircraft on a constant-slant-range arc at 90 km: a 3 g turn toward the radar,
# then a 5 g turn away from it. Look combining and RCS fluctuation keep their registry defaults.
[meta]
kind = "SCENARIO"
format_version = "1.0"
id = "SCN-ARC-SINGLE"
title = "Single aircraft on a constant-range arc (R = 90 km, k = 2, T = 1 s)"
purpose = "EXPERIMENT"

[run]
master_seed = 1101
end_us = 180_000_000

[models]
MDL-RRM-SEARCH-v1 = "NONE"

[track_class.aircraft]
dwells = 2                  # used when the policy requests k = 0

[alg.edf.aircraft]
band_edges_m = [0.0]
period_us = [1_000_000]
k = [2]

[[target]]
name = "t1"
kind = "AIRCRAFT-ARC"
spawn_us = 0
rcs_mean_m2 = 1.0
cue_range_rule = "DECLARED"  # the registry default is PD-LEVEL
cue_range_m = 200_000.0
arc.slant_range_m = 90_000.0
arc.alt_m = 5000.0
arc.speed_mps = 280.0
arc.center_bearing_deg = 0.0
arc.direction = "CW"
arc.turns = [
  { t_on_us = 40_000_000, n_g = 3.0, angle_deg = 360.0, side = "TOWARD" },
  { t_on_us = 110_000_000, n_g = 5.0, angle_deg = 360.0, side = "AWAY" },
]
'''

S0 = [
    ('1 bom', b'\xef\xbb\xbf' + BASE.encode()),
    ('2 date', BASE.replace('purpose = "EXPERIMENT"', 'purpose = "EXPERIMENT"\nwhen = 2026-10-23').encode()),
    ('3 inf', BASE.replace('[run]', '[radar_control]\npfa_lin = inf\n\n[run]').encode()),
    ('3 nan', BASE.replace('[run]', '[radar_control]\npfa_lin = nan\n\n[run]').encode()),
    ('3 1e400', BASE.replace('[run]', '[radar_control]\npfa_lin = 1e400\n\n[run]').encode()),
    ('4 dup end_us', BASE.replace('end_us = 180_000_000', 'end_us = 180_000_000\nend_us = 180_000_000').encode()),
    ('5 table then array', (BASE.replace('[[target]]', '[target]\nx = 1\n\n[[target]]')).encode()),
    ('6 big seed', BASE.replace('master_seed = 1101', 'master_seed = 9223372036854775808').encode()),
    ('9 hex end', BASE.replace('end_us = 180_000_000', 'end_us = 0xABA9500').encode()),
    ('10 quoted key', BASE.replace('MDL-RRM-SEARCH-v1 = "NONE"', '"MDL-RRM-SEARCH-v1" = "NONE"').encode()),
]


def classify(raw):
    if raw.startswith(b'\xef\xbb\xbf'):
        return 'CFG_BOM'
    try:
        d = tomllib.loads(raw.decode('utf-8'))
    except tomllib.TOMLDecodeError as e:
        return 'CFG_TOML_SYNTAX (%s)' % e
    bad = []

    def walk(v):
        if isinstance(v, (datetime.date, datetime.time, datetime.datetime)):
            bad.append('date/time')
        elif isinstance(v, float) and not math.isfinite(v):
            bad.append('non-finite float %r' % v)
        elif isinstance(v, int) and not (-2 ** 63 <= v < 2 ** 63):
            bad.append('int outside 64 bits (tomllib accepts it)')
        elif isinstance(v, dict):
            for x in v.values():
                walk(x)
        elif isinstance(v, list):
            for x in v:
                walk(x)
    walk(d)
    return ('S0 check: ' + ', '.join(bad)) if bad else 'TOML OK'


def main():
    out = {}
    for name, raw in S0:
        out[name] = classify(raw)
    base = tomllib.loads(BASE)
    turns = [(t['t_on_us'], t['n_g'], t['angle_deg'], t['side']) for t in base['target'][0]['arc']['turns']]
    ex = expand_arc(90_000.0, 5000.0, 280.0, 0.0, 'CW', turns, 180_000_000)
    end1 = ex['turns'][0]['t_off'] + FALL_US
    out['22'] = dict(first_turn_end_us=end1, second_t_on_us=90_000_000, violates=90_000_000 < end1)
    r20 = tomllib.loads(BASE.replace('arc.slant_range_m = 90_000.0', 'arc.slant_range_m = 150_000.0')
                        .replace('arc.alt_m = 5000.0', 'arc.alt_m = 3000.0')
                        .replace('arc.turns = [\n  { t_on_us = 40_000_000, n_g = 3.0, angle_deg = 360.0, side = "TOWARD" },\n'
                                 '  { t_on_us = 110_000_000, n_g = 5.0, angle_deg = 360.0, side = "AWAY" },\n]', 'arc.turns = []'))
    assert r20['target'][0]['arc']['turns'] == []
    ex20 = expand_arc(150_000.0, 3000.0, 280.0, 0.0, 'CW', [], 180_000_000)
    s20 = simulate(ex20, 180_000_000)
    rr = [s[1] for s in s20]
    out['20'] = dict(R_min=min(rr), R_max=max(rr), outside_rx=all(x > 135865.9419656 for x in rr))
    out['23'] = dict(inside_rx_2ms=all(14030.2869144 < x < 285762.1709656 for x in rr))
    r24 = [s[1] for s in simulate(expand_arc(290_000.0, 10000.0, 280.0, 0.0, 'CW', [], 180_000_000), 180_000_000)]
    out['24'] = dict(R_min=min(r24), R_max=max(r24), outside_rx_2ms=all(x > 285762.1709656 for x in r24))
    for k, v in out.items():
        print(k, v)
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'tv_validate_out.json'), 'w', encoding='utf-8') as fh:
        json.dump(out, fh, indent=1, ensure_ascii=False)
    return 0


if __name__ == '__main__':
    sys.exit(main())
