# SPDX-License-Identifier: MIT
# tv_hash.py -- INF-HASH-v2 framing test vectors (CH03 sec. 3.8). Record fields are illustrative;
# CH12 sec. 12.8 fixes the real field lists. This TV checks only the framing rules.
import hashlib, struct, json, sys

def sha(b):
    return hashlib.sha256(b).hexdigest()

out = {}
out['sha256_empty'] = sha(b'')
out['sha256_abc'] = sha(b'abc')
out['sha256_448bit'] = sha(b'abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq')
out['sha256_million_a'] = sha(b'a' * 1000000)

def f64(x):
    if x != x or x in (float('inf'), float('-inf')):
        raise ValueError('non-finite')
    if x == 0.0:
        x = 0.0  # -0.0 -> +0.0
    return struct.pack('<d', x)

def u32(v): return struct.pack('<I', v)
def i64(v): return struct.pack('<q', v)

def frame(payload):
    return u32(len(payload)) + payload

def header(name, ver):
    s = (name + '/' + ver).encode('ascii')
    return frame(s)

# illustrative truth record: TargetId u32, t_us i64, p[3] f64, v[3] f64
def truth_rec(tid, t, p, v):
    b = u32(tid) + i64(t) + b''.join(f64(x) for x in p) + b''.join(f64(x) for x in v)
    return frame(b)

recs = [truth_rec(0, 0, (1000.0, -2000.5, 3000.25), (-150.0, 0.0, -0.0)),
        truth_rec(1, 50000, (0.1, 0.2, 0.3), (1e-300, -1e300, 5e-324))]
stream_truth = header('truth', '1') + b''.join(recs)
H = {}
H['truth'] = hashlib.sha256(stream_truth).digest()
for name in ['timeline', 'meas', 'track', 'eval']:
    H[name] = hashlib.sha256(header(name, '1')).digest()
R = hashlib.sha256(b''.join(H[n] for n in ['truth', 'timeline', 'meas', 'track', 'eval'])).hexdigest()
out['framing'] = {
    'truth_stream_bytes_hex': stream_truth.hex(),
    'truth_stream_len': len(stream_truth),
    'H_truth': H['truth'].hex(),
    'H_timeline_empty': H['timeline'].hex(),
    'H_meas_empty': H['meas'].hex(),
    'H_track_empty': H['track'].hex(),
    'H_eval_empty': H['eval'].hex(),
    'result_hash': R,
    'result_hash_16': R[:16],
}
# -0.0 normalisation check: record with +0.0 must give same bytes
a = truth_rec(0, 0, (0.0, 0.0, 0.0), (0.0, 0.0, 0.0))
b = truth_rec(0, 0, (-0.0, -0.0, -0.0), (-0.0, 0.0, -0.0))
out['negzero_same'] = (a == b)
json.dump(out, sys.stdout, indent=1)
