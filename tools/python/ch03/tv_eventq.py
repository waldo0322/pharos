# SPDX-License-Identifier: MIT
# tv_eventq.py -- reference model of INF-EVENTQ-v1 (CH03 3.3).
# TV-EXE-004 (static order, distinct first three key components, 1000 random insertion orders),
# TV-EXE-005 (one-instant processing loop, dispatch, idle hook) and the steps per instant,
# and the queue memory at the default engine.event_queue_max.
# Generation environment: Python 3.12.7, NumPy 1.26.4, SciPy 1.13.1, mpmath 1.3.0 (CH03 3.11.1).
# Each section prints its own block.

def tv_exe_004_005():
    # Rules: key (t, class, 2^48*rank + target, seq), seq from 1; LOOK_END target TrackId for TRACK/INIT/CONFIRM,
    # JobId for SEARCH (CH08 Algorithm 8.5); PROCESS_INSTANT (a) drain and ctrl, (b) DISPATCH when the beam is FREE,
    # (c) on_beam_idle once per idle period; L2 key (0, 0) for all jobs -> order (deadline, release, JobId) (EQ-08-013).
    import random, bisect

    KEY = {  # name: (class, rank)
     'TRUTH_SPAWN': (1, 0), 'TRUTH_END': (1, 2), 'LOOK_END': (2, 0), 'EVAL_TICK': (3, 0),
     'HOOK_LOOK_COMPLETE': (4, 0), 'HOOK_TRACK_DELETED': (4, 1), 'HOOK_TRACK_CONFIRMED': (4, 2), 'HOOK_JOB_DISCARDED': (4, 3),
     'CUE': (5, 0), 'TRACK_INIT': (5, 1), 'TRACK_CONFIRM': (5, 2),
     'RESERVED_BLOCK_END': (6, 0), 'OVERHEAD_END': (6, 1), 'RESERVED_BLOCK_START': (6, 2), 'FRAME_BOUNDARY': (6, 3),
     'TM_TICK': (6, 4), 'PLUGIN_TIMER': (6, 5), 'JOB_RELEASE': (7, 0), 'JOB_EXPIRE': (7, 1), 'DWELL_START': (8, 0),
     'SCENARIO_END': (9, 0)}

    class Queue:
        def __init__(self):
            self.items = []   # sorted list of (key, name, target, payload)
            self.seq = 0
        def put(self, t, name, target, payload=None):
            self.seq += 1
            c, r = KEY[name]
            key = (t, c, (r << 48) + target, self.seq)
            bisect.insort(self.items, (key, name, target, payload))
            return self.seq
        def pop(self):
            return self.items.pop(0)
        def tmin(self):
            return self.items[0][0][0]

    # ---------------- TV-EXE-004: order and distinctness of the first three key components
    ins = [(1000000, 'SCENARIO_END', 0), (1000000, 'JOB_RELEASE', 12), (1000000, 'CUE', 3), (1000000, 'TM_TICK', 0),
           (1000000, 'EVAL_TICK', 0), (1000000, 'CUE', 1), (1000000, 'LOOK_END', 2), (999999, 'PLUGIN_TIMER', 0),
           (1000000, 'TRUTH_END', 4), (1000000, 'TRUTH_SPAWN', 9), (1000000, 'PLUGIN_TIMER', 0), (1000000, 'JOB_RELEASE', 11),
           (1000000, 'RESERVED_BLOCK_END', 0), (1000000, 'RESERVED_BLOCK_START', 0)]
    q = Queue()
    for t, n, g in ins: q.put(t, n, g)
    ref = []
    while q.items:
        k, n, g, _ = q.pop(); ref.append((k[0], k[1], k[2] >> 48, g, n, k[3]))
    print('TV-EXE-004')
    for i, r in enumerate(ref, 1): print(i, r)
    first3 = [(r[0], r[1], (KEY[r[4]][1] << 48) + r[3]) for r in ref]
    print('first three components distinct:', len(set(first3)) == len(first3))
    rng = random.Random(20261023)
    ok = True
    for trial in range(1000):
        perm = ins[:]; rng.shuffle(perm)
        q = Queue()
        for t, n, g in perm: q.put(t, n, g)
        got = []
        while q.items:
            k, n, g, _ = q.pop(); got.append((k[0], k[1], k[2] >> 48, g, n))
        if got != [r[:5] for r in ref]: ok = False
    print('1000 random insertions give same (t, class, rank, target, name) order:', ok)

    # ---------------- TV-EXE-005
    def tv005():
        q = Queue(); log = []
        st = dict(beam='LOOK', idle_called=False, next_track=4, next_job=10, first_timer=True, first_idle=True)
        jobs = {9: dict(kind='TRACK', track=2, k=2)}
        READY = []
        q.put(1000000, 'LOOK_END', 2, ('job', 9))
        q.put(1000000, 'EVAL_TICK', 0)
        q.put(1000000, 'CUE', 3)
        q.put(1000000, 'CUE', 1)
        q.put(1000000, 'TM_TICK', 0)
        q.put(1000000, 'PLUGIN_TIMER', 0, ('L1', 'tag0'))
        q.put(2000000, 'SCENARIO_END', 0)
        steps_per_instant = {}

        def lookend_target(J):
            j = jobs[J]
            return j['track'] if j['kind'] in ('TRACK', 'INIT', 'CONFIRM') else J

        def handle(t, name, tgt, pl):
            if name == 'LOOK_END':
                J = pl[1]; st['beam'] = 'FREE'
                j = jobs[J]
                if J == 9:
                    a = q.put(t, 'HOOK_LOOK_COMPLETE', 2); b = q.put(t, 'HOOK_TRACK_DELETED', 2)
                    return 'track 2 deleted; hooks seq %d, %d' % (a, b)
                if j['kind'] == 'TRACK':
                    a = q.put(t, 'HOOK_LOOK_COMPLETE', j['track'])
                    return 'HOOK_LOOK_COMPLETE(%d) seq %d' % (j['track'], a)
                return 'host job, target = TrackId %d' % tgt
            if name in ('EVAL_TICK', 'TM_TICK'):
                a = q.put(t + 50000, name, 0); return 'next seq %d' % a
            if name == 'CUE':
                tid = st['next_track']; st['next_track'] += 1
                a = q.put(t, 'TRACK_INIT', tid); return 'target %d -> TrackId %d (seq %d)' % (tgt, tid, a)
            if name == 'TRACK_INIT':
                J = st['next_job']; st['next_job'] += 1
                jobs[J] = dict(kind='INIT', track=tgt, k=2, r=t, d=t + 200000)
                a = q.put(t, 'JOB_RELEASE', J, ('job', J)); return 'host JobId %d (JOB_RELEASE seq %d)' % (J, a)
            if name == 'PLUGIN_TIMER':
                if st['first_timer']:
                    st['first_timer'] = False
                    J = st['next_job']; st['next_job'] += 1
                    jobs[J] = dict(kind='TRACK', track=3, k=2, r=t, d=t + 100000)
                    a = q.put(t, 'JOB_RELEASE', J, ('job', J)); return 'track 3 JobId %d d=%d (seq %d)' % (J, t + 100000, a)
                return 'no request (layer %s)' % pl[0]
            if name == 'JOB_RELEASE':
                READY.append(pl[1]); return 'READY'
            if name == 'DWELL_START':
                return ''
            return ''

        def dispatch(t):
            E = sorted(READY)
            if not E: return None
            J = min(E, key=lambda J: (0.0, 0.0, jobs[J]['d'], jobs[J]['r'], J))   # EQ-08-013 with key (0,0)
            READY.remove(J)
            for i in range(jobs[J]['k']): q.put(t + i * 1000, 'DWELL_START', i, ('dwell', J, i))
            q.put(t + jobs[J]['k'] * 1000, 'LOOK_END', lookend_target(J), ('job', J))
            st['beam'] = 'LOOK'; st['idle_called'] = False
            return J

        first = False
        while q.items and q.tmin() <= 1011000:
            t = q.tmin(); steps = 0; ctrl = first
            while True:
                while q.items and q.tmin() == t:
                    k, n, g, pl = q.pop(); steps += 1
                    eff = handle(t, n, g, pl)
                    log.append((t, n, '%d/%d/%d/%d' % (k[1], k[2] >> 48, g, k[3]), eff))
                    if k[1] in (2, 4, 5, 6, 7): ctrl = True
                if not ctrl: break
                if st['beam'] == 'FREE':
                    res = dispatch(t); steps += 1
                    if res is not None:
                        log.append((t, 'dispatch', '-', 'JobId %d' % res)); continue
                    if not st['idle_called']:
                        st['idle_called'] = True; steps += 1
                        eff = ''
                        if st['first_idle']:
                            st['first_idle'] = False
                            a = q.put(t + 5000, 'PLUGIN_TIMER', 0, ('L2', 'tag1')); eff = 'timer %d (seq %d)' % (t + 5000, a)
                        log.append((t, 'on_beam_idle', '-', eff)); continue
                break
            steps_per_instant[t] = steps
        rest = [(k[0], n, '%d/%d/%d/%d' % (k[1], k[2] >> 48, g, k[3])) for k, n, g, _ in q.items]
        return log, rest, steps_per_instant

    log, rest, spi = tv005()
    print('TV-EXE-005')
    for i, r in enumerate(log, 1): print(i, *r)
    print('left in queue after 1 011 000:', rest)
    print('steps per instant:', spi)

def queue_memory():
    # engine.event_queue_max default: queue bytes at the limit, 64 B per QueueItem (CH02 EQ-02-007).
    import math, random, struct
    import numpy as np
    from scipy import stats

    def ulp_hex(x): return float.hex(x)
    U_MAX = 1.0 - 2.0 ** -53

    # 6. engine.event_queue_max default (CH03 3.3, INF-EVENTQ-v1): queue memory at the limit, 64 B per QueueItem (CH02 EQ-02-007)
    for e in (22, 24):
        b = 64 * 2 ** e
        print('N_Q = 2^%d = %d: queue bytes %d (%.4g B, %.0f MiB), share of 1.0e9 B target %.1f%%' % (e, 2 ** e, b, b, b / 2 ** 20, 100 * b / 1e9))
    print('with the CH02 2.11.5 example run (100.07 MiB): %.4g B' % (64 * 2 ** 22 + 100.07 * 2 ** 20))

SECTIONS = [tv_exe_004_005, queue_memory]

if __name__ == '__main__':
    for fn in SECTIONS:
        print('=== ' + fn.__name__, flush=True)
        fn()
