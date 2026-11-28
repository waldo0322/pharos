# SPDX-License-Identifier: MIT
"""tv_unit_data.py -- the CH12 sample files that the unit tests of the logs, manifest and serial units read.

tv_log.py is the generator of every CH12 vector (CH12 12.12.1); this script imports it, takes its own sample values
and results (RECORDS, tv003, csv_files with the typed rows it hands to csv_text, manifest, the two decision_kinds
samples, card_md, card_tex, tv009, campaign_manifest) and writes them in the forms the unit tests read. It computes
no value itself.

Run from the tree root:  python -I tools/python/ch12/tv_unit_data.py [<tree root>]

Files (all relative to the tree root):
  tests/unit/{logs,manifest}/data/tv_log_003_records.txt     TV-LOG-003 records: <stream> <record> <hex>, table order
  tests/unit/{logs,serial}/data/tv_log_004_cells.txt         TV-LOG-004 typed cells: "#H <file>" and the column
                                                             names, then one line per row (N absent, B0/B1,
                                                             I<decimal>, F<binary64 bits>, S<token>), tab-separated
  tests/unit/{logs,serial}/data/tv_log_004/<file>.csv        the 13 TV-LOG-004 blocks
  tests/unit/manifest/data/tv_log_004/<file>.csv             the six files of the L1 run of TV-LOG-006 and truth.csv
  tests/unit/{logs,manifest,serial}/data/tv_log_006_manifest.json
  tests/unit/{manifest,serial}/data/tv_log_006_dk_{measured,published}.json
  tests/unit/manifest/data/tv_log_008_model_card.{md,tex}
  tests/unit/{manifest,serial}/data/tv_log_010_campaign_manifest.json
After the TV-LOG-006 and TV-LOG-010 samples change, rerun tests/unit/serial/data/gen_schema_crosscheck.py.
"""
import contextlib
import importlib.util
import io
import os
import struct
import sys

sys.dont_write_bytecode = True

HERE = os.path.dirname(os.path.abspath(__file__))
MANIFEST_CSV = ['eval_events.csv', 'events.csv', 'quant.csv', 'summary.csv', 'targets.csv', 'tracks.csv', 'truth.csv']


def load_generator():
    spec = importlib.util.spec_from_file_location('tv_log', os.path.join(HERE, 'tv_log.py'))
    mod = importlib.util.module_from_spec(spec)
    with contextlib.redirect_stdout(io.StringIO()):
        spec.loader.exec_module(mod)
    return mod


def typed_rows(L, H):
    """csv_files(H) of tv_log.py with the (columns, rows) it hands to csv_text, file by file."""
    seen = []
    original = L.csv_text

    def capture(cols, rows):
        seen.append((list(cols), [list(r) for r in rows]))
        return original(cols, rows)

    L.csv_text = capture
    try:
        texts = L.csv_files(H)
    finally:
        L.csv_text = original
    assert len(seen) == len(L.CSV_FILES)
    return texts, dict(zip(L.CSV_FILES, seen))


def cell(v):
    if v is None:
        return 'N'
    if v is True or v is False:
        return 'B1' if v else 'B0'
    if isinstance(v, int):
        return 'I%d' % v
    if isinstance(v, float):
        return 'F' + struct.pack('>d', 0.0 if v == 0.0 else v).hex()
    return 'S' + v


def write(root, rel, text):
    path = os.path.join(root, *rel.split('/'))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w', encoding='utf-8', newline='') as f:
        f.write(text)
    print('wrote ' + rel)


def main(root):
    L = load_generator()
    enc, st, H = L.tv003()
    records = ('# TV-LOG-003 record bytes of CH12 12.8.5, in table order: <stream> <record> <hex> (no frame length)\n'
               + ''.join('%s %s %s\n' % (s, n, b.hex()) for s, n, d, b in enc))
    texts, typed = typed_rows(L, H)
    cells = ''
    for f in L.CSV_FILES:
        cols, rows = typed[f]
        cells += '#H ' + f + '\t' + '\t'.join(cols) + '\n'
        cells += ''.join(f + '\t' + '\t'.join(cell(v) for v in r) + '\n' for r in rows)
    M = L.manifest(texts, st, H)
    mtext = L.pretty(M) + '\n'
    rho0, nbytes, Hc, bfiles, runs = L.tv009()
    C = L.campaign_manifest(Hc, bfiles, runs)
    ctext = L.pretty(C) + '\n'
    for unit in ('logs', 'manifest'):
        write(root, 'tests/unit/%s/data/tv_log_003_records.txt' % unit, records)
    for unit in ('logs', 'serial'):
        write(root, 'tests/unit/%s/data/tv_log_004_cells.txt' % unit, cells)
        for f in L.CSV_FILES:
            write(root, 'tests/unit/%s/data/tv_log_004/%s' % (unit, f), texts[f])
    for f in MANIFEST_CSV:
        write(root, 'tests/unit/manifest/data/tv_log_004/%s' % f, texts[f])
    for unit in ('logs', 'manifest', 'serial'):
        write(root, 'tests/unit/%s/data/tv_log_006_manifest.json' % unit, mtext)
    for unit in ('manifest', 'serial'):
        write(root, 'tests/unit/%s/data/tv_log_006_dk_measured.json' % unit, L.pretty(L.DK_MEASURED) + '\n')
        write(root, 'tests/unit/%s/data/tv_log_006_dk_published.json' % unit, L.pretty(L.DK_PUBLISHED) + '\n')
        write(root, 'tests/unit/%s/data/tv_log_010_campaign_manifest.json' % unit, ctext)
    write(root, 'tests/unit/manifest/data/tv_log_008_model_card.md', L.card_md(M))
    write(root, 'tests/unit/manifest/data/tv_log_008_model_card.tex', L.card_tex(M))


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.dirname(HERE))))
