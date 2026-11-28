# SPDX-License-Identifier: MIT
# gen_schema_crosscheck.py -- variant manifests for the CH02 TST-ARC-018 comparison (REQ-ARC-033) of the own schema
# checker (src/core/serial/schema.cpp) with Python jsonschema 4.23.0.
#
# Bases: the TV-LOG-006 sample manifest and the TV-LOG-010 sample campaign manifest (this folder). Variants, chosen
# with a fixed seed: deleted members or elements, values of another JSON type, unknown members added to objects, and
# LF appended to token-like strings (the pattern pre-check of CH02 2.8.7). Python applies the same control-character
# pre-check as the C++ checker, inside the pattern keyword (ADR-0123). Output, one JSON object per line:
#   {"base": "<file>", "op": "delete"|"replace"|"add", "path": "<JSON Pointer>", "value": <value>, "valid": <bool>}
# Run: python -I gen_schema_crosscheck.py <this folder>     (Python 3.12.7, jsonschema 4.23.0)
import copy, json, os, random, re, sys
from importlib.metadata import version
import jsonschema
from jsonschema import Draft202012Validator, validators

assert version('jsonschema') == '4.23.0', version('jsonschema')
HERE = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.abspath(__file__))
_pattern = Draft202012Validator.VALIDATORS['pattern']


def pattern_with_precheck(validator, patrn, instance, schema):
    if validator.is_type(instance, 'string') and any(ord(c) < 0x20 for c in instance):
        yield jsonschema.ValidationError('control character in a pattern-checked string')
        return
    yield from _pattern(validator, patrn, instance, schema)


Checker = validators.extend(Draft202012Validator, {'pattern': pattern_with_precheck})


def load(name):
    with open(os.path.join(HERE, name), encoding='utf-8') as f:
        return json.load(f)


def esc(token):
    return str(token).replace('~', '~0').replace('/', '~1')


def locations(doc, path=''):
    yield path, doc
    if isinstance(doc, dict):
        for k, v in doc.items():
            yield from locations(v, path + '/' + esc(k))
    elif isinstance(doc, list):
        for i, v in enumerate(doc):
            yield from locations(v, path + '/' + str(i))


def resolve(doc, path):
    parts = [p.replace('~1', '/').replace('~0', '~') for p in path.split('/')[1:]]
    for p in parts[:-1]:
        doc = doc[int(p)] if isinstance(doc, list) else doc[p]
    last = parts[-1]
    return doc, (int(last) if isinstance(doc, list) else last)


def apply(doc, op, path, value=None):
    d = copy.deepcopy(doc)
    parent, key = resolve(d, path)
    if op == 'delete':
        del parent[key]
    else:  # replace, add
        parent[key] = value
    return d


def other_type(v):
    if isinstance(v, bool): return 'true'
    if isinstance(v, (int, float)): return '12345'
    if isinstance(v, str): return 12345
    if v is None: return 0
    if isinstance(v, list): return {}
    return []


TOKEN = re.compile(r'^[A-Za-z0-9._:/+-]+$')
rng = random.Random(20261111)
out = []
for base, schema_file, n in (('tv_log_006_manifest.json', 'manifest.schema.json', 150),
                             ('tv_log_010_campaign_manifest.json', 'campaign_manifest.schema.json', 80)):
    doc = load(base)
    checker = Checker(load(schema_file))
    assert checker.is_valid(doc), base
    locs = [(p, v) for p, v in locations(doc) if p]
    objects = [(p, v) for p, v in locations(doc) if isinstance(v, dict)]
    tokens = [(p, v) for p, v in locs if isinstance(v, str) and TOKEN.match(v)]
    cases = []
    for _ in range(n):
        kind = rng.choice(['delete', 'delete', 'replace', 'replace', 'add'])
        if kind == 'add':
            p, _o = rng.choice(objects)
            cases.append(('add', p + '/zz_unknown', 1))
        else:
            p, v = rng.choice(locs)
            cases.append(('delete', p, None) if kind == 'delete' else ('replace', p, other_type(v)))
    for p, v in rng.sample(tokens, 5):
        cases.append(('replace', p, v + '\n'))
    for op, p, v in cases:
        valid = checker.is_valid(apply(doc, op, p, v))
        out.append({'base': base, 'op': op, 'path': p, 'value': v, 'valid': valid})

with open(os.path.join(HERE, 'schema_crosscheck.jsonl'), 'w', encoding='utf-8', newline='\n') as f:
    for row in out:
        f.write(json.dumps(row, ensure_ascii=True) + '\n')
print('variants', len(out), 'valid', sum(r['valid'] for r in out), 'invalid', sum(not r['valid'] for r in out))
