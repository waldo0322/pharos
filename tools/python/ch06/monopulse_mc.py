# SPDX-License-Identifier: MIT
# Paired detected-sample bearing errors for CH06 §6.8.2 and §6.14.
# Uses EQ-06-016–020, 027, 047–051, 084 and 088–090 for one dwell.
import sys
from pathlib import Path

import numpy as np
from scipy.interpolate import CubicSpline

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from monopulse_reference import beamwidth, edges, ratio, slope


def detected(cell, db, true_ratio, fluctuating):
    rng = np.random.Generator(np.random.PCG64(np.random.SeedSequence([20261120, cell])))
    power = 10**(db/10)
    left = 200_000
    batches = []
    while left:
        size = max(4096, int(left * 1.06))
        instant = rng.gamma(2, power/2, size) if fluctuating else power
        phase = rng.uniform(0, 2*np.pi, size)
        signal = np.sqrt(2*instant) * np.exp(1j * phase)
        # Draw both difference channels to preserve the independent cell streams.
        noise = rng.standard_normal((3, 2, size))
        samples = noise[:, 0] + 1j * noise[:, 1]
        total = signal + samples[0]
        observed = 0.5 * abs(total)**2
        keep = np.flatnonzero(observed > -np.log(1e-6))[:left]
        raw = ((true_ratio * signal[keep] + samples[1, keep]) / total[keep]).real
        batches.append((observed[keep], raw))
        left -= len(keep)
    return tuple(np.concatenate(column) for column in zip(*batches))


def compare(cell, pointing_deg, offset, db, fluctuating):
    p = np.deg2rad(pointing_deg)
    x = p + offset
    eta = ratio(x, p)
    observed, raw = detected(cell, db, eta, fluctuating)
    correction = 1 + 0.5 / observed
    measured = raw * correction
    # Interpolate a starting angle, then refine with the pattern and its derivative.
    grid = np.linspace(*edges(p), 4097)
    clipped = np.clip(measured, -2, 2)
    root = CubicSpline(ratio(grid, p), grid)(clipped)
    root -= (ratio(root, p) - clipped) / slope(root, p)
    local_slope = slope(root, p)
    cal = root + (measured - clipped) / local_slope
    linear_slope = 48 * np.cos(p)
    linear = p + measured / linear_slope
    beta = np.sqrt(1 + np.clip(raw, -2, 2)**2 / (4*observed))
    for name, angle, gradient in (("SIGNAL", linear, linear_slope), ("CAL", cal, local_slope)):
        error = angle - x
        sigma = correction * beta / (gradient * np.sqrt(2*observed))
        print(f"{cell:2d} {name:6s} {1000*error.mean():+.8f} "
              f"{1000*error.std(ddof=1)/np.sqrt(len(error)):.8f} {(error/sigma).std(ddof=1):.6f}")
    remainder = cal - x - (measured - eta) / slope(x, p)
    print(f"   inverse curvature remainder {1000*remainder.mean():+.8f} mrad")


if __name__ == "__main__":
    half_width = beamwidth(np.deg2rad(45), 4) / 2
    print("Cell, variant, mean error (mrad), standard error (mrad), normalized SD (BLAIR-249)")
    # Stream indices in the pointing / offset / SNR grid. SW3 uses mean SNR.
    compare(25, 45, half_width, 15, False)
    compare(29, 45, half_width, 50, False)
    compare(85, 45, half_width, 15, True)
    compare(90, 0, np.deg2rad(0.5), 40, False)
