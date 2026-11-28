# SPDX-License-Identifier: MIT
# tv_ctmc.py -- 2-mode CTMC closed form with expm1 (EQ-03-031) and the SW0 large-SNR cut (EQ-03-035).
import math, json, sys
import numpy as np
from scipy import linalg, stats
out = {}
rows = []
for q12, q21, dt in [(0.2, 0.5, 0.5), (0.2, 0.5, 3.0), (1e-6, 2e-6, 0.1), (0.0, 0.0, 1.0), (5.0, 1.0, 10.0)]:
    sg = q12 + q21
    if sg == 0.0:
        P = [[1.0, 0.0], [0.0, 1.0]]
    else:
        g = -math.expm1(-sg * dt)
        a = (q12 / sg) * g; b = (q21 / sg) * g
        P = [[1.0 - a, a], [b, 1.0 - b]]
    ref = linalg.expm(np.array([[-q12, q12], [q21, -q21]]) * dt)
    rows.append({'q12': q12, 'q21': q21, 'dt_s': dt, 'Pi': [[repr(x) for x in r] for r in P], 'maxabs_vs_expm': float(np.max(np.abs(np.array(P) - ref)))})
out['ctmc2'] = rows
# SW0 NCI miss probability at Xbar = 700 for the largest threshold used (k=6, Pfa=1e-12, eta=41.6097)
eta = 41.60970307872526
out['sw0_miss_X700_k6'] = float(stats.ncx2.cdf(2 * eta, 12, 1400.0))
out['sw0_miss_X700_k6_logcdf'] = float(stats.ncx2.logcdf(2 * eta, 12, 1400.0)) if hasattr(stats.ncx2, 'logcdf') else None
json.dump(out, sys.stdout, indent=1)
