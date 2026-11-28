# SPDX-License-Identifier: MIT
# CH06 reference pattern, beamwidths, and linear and calibrated angular errors.
# Implements EQ-06-016–020, 027, 048–050 and 088–089 for one antenna axis.
import numpy as np
from scipy.optimize import brentq


def channels(angle, pointing, squint_deg=0.9):
    squint = np.deg2rad(squint_deg) / np.cos(pointing)
    sine = np.sin(angle)
    element = np.sinc(sine / 4 + 0.5) + np.sinc(sine / 4 - 0.5)

    def voltage(steer):
        phase = (sine - np.sin(steer)) / 2
        array = np.sinc(55 * phase) / np.sinc(phase)
        array = np.where(abs(np.pi * phase) < 1e-9, 1.0, array)
        return np.pi / (4 * 1.43) * element * array

    plus = voltage(pointing + squint)
    minus = voltage(pointing - squint)
    return plus + minus, plus - minus


def ratio(angle, pointing, squint_deg=0.9):
    total, difference = channels(angle, pointing, squint_deg)
    return difference / total


def slope(angle, pointing):
    # Complex-step derivative at a real angle within its pattern branch.
    return ratio(angle + 1e-20j, pointing).imag / 1e-20


def beamwidth(pointing, exponent):
    center = channels(pointing, pointing)[0]

    def crossing(offset):
        return (channels(pointing + offset, pointing)[0] / center)**exponent - 0.5

    return brentq(crossing, 0, 0.1, xtol=1e-15) - brentq(crossing, -0.1, 0, xtol=1e-15)


def edges(pointing):
    span = 2.5 * np.deg2rad(0.9) / np.cos(pointing)
    return tuple(brentq(lambda x: ratio(x, pointing) - sign * 2, *sorted((pointing, pointing + sign * span)),
                        xtol=1e-15) for sign in (-1, 1))


def inverse(observed, pointing):
    lo, hi = edges(pointing)
    if abs(observed) >= 2:
        edge = hi if observed > 0 else lo
        return edge + (observed - np.sign(observed) * 2) / slope(edge, pointing)
    return brentq(lambda x: ratio(x, pointing) - observed, lo, hi, xtol=1e-15)


def bracket_margins():
    """Locate each ratio edge and the first subsequent sum null on the pointing grid."""
    p = np.deg2rad(np.linspace(-64.2, 64.2, 12841))
    squint = np.deg2rad(0.9) / np.cos(p)
    distances, gaps, probes = [], [], []
    for sign in (-1, 1):
        def crossing(distance, find_null):
            total, diff = channels(p + sign * squint * distance, p)
            return -total if find_null else sign * diff - 2 * total

        roots = []
        for find_null in (False, True):
            low = np.zeros_like(p) if not find_null else roots[0].copy()
            high = low.copy()
            # Walk outwards from the previous crossing in quarter squints.
            for _ in range(64):
                pending = crossing(high, find_null) < 0
                if not np.any(pending):
                    break
                low[pending] = high[pending]
                high[pending] += 0.25
            else:
                raise ArithmeticError("missing crossing")
            if not find_null:
                probes.append(int(np.max(high) * 4))
            for _ in range(45):
                mid = (low + high) / 2
                below = crossing(mid, find_null) < 0
                low, high = np.where(below, mid, low), np.where(below, high, mid)
            roots.append((low + high) / 2)
        distances.append(roots[0])
        gaps.append(roots[1] - roots[0])
    for maximum_degrees in (60, 64.2):
        inside = abs(p) <= np.deg2rad(maximum_degrees) + 1e-14
        offsets = np.asarray(distances)[:, inside]
        clearance = np.asarray(gaps)[:, inside]
        print(f"Within {maximum_degrees} deg: edge distance {offsets.min():.6f} to {offsets.max():.6f}"
              f" squints, minimum gap to sum null {clearance.min():.6f} squints")
    print(f"Maximum number of quarter-squint probes on the full grid: {max(probes)}")


def main():
    print(f"Broadside sum {channels(0, 0)[0]:.12f}, origin slope {slope(0, 0):.8f} rad^-1")
    for degrees in (0, 20, 40, 60):
        p = np.deg2rad(degrees)
        width = beamwidth(p, 2)
        secant = (ratio(p + width / 2, p) - ratio(p - width / 2, p)) / width
        lo, hi = edges(p)
        print(f"{degrees} deg: secant {secant:.8f}, edges {np.rad2deg(lo):.6f} {np.rad2deg(hi):.6f} deg,"
              f" slopes {slope(lo,p):.4f} {slope(hi,p):.4f} rad^-1")
    print("Broadside offset (deg), linear and calibrated error (mrad)")
    for degrees in (0.1, 0.3, 0.5, 0.8, 1.1):
        x = np.deg2rad(degrees)
        raw = ratio(x, 0)
        print(f"{degrees:.1f} {1000*(raw/48-x):+.9f} {1000*(inverse(raw,0)-x):+.9f}")
    print("Zero offset: pointing (rad), ratio, linear and calibrated error (mrad)")
    for p in sorted([0, -1, 1, *np.deg2rad([-60, -40, -20, 20, 40, 60])]):
        raw = ratio(p, p)
        print(f"{p:+.9f} {raw:+.12f} {1000*raw/(48*np.cos(p)):+.9f} {1000*(inverse(raw,p)-p):+.9f}")
    x = np.deg2rad(0.5)
    raw = ratio(x, 0)
    print("Broadside 0.5 deg, raw / 40 dB corrected inverse error (rad):",
          inverse(raw, 0) - x, inverse(raw * (1 + 0.5/10000), 0) - x)
    for lo, hi in ((1.9, 2.0), (2.3, 2.4)):
        root = brentq(lambda d: ratio(np.deg2rad(d), 0, squint_deg=1.2) - 1.72, lo, hi)
        print(f"Non-reference squint 1.2 deg, ratio 1.72: root {root:.8f} deg")
    bracket_margins()


if __name__ == "__main__":
    main()
