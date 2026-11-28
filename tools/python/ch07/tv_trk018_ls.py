# SPDX-License-Identifier: MIT
"""tv_trk018_ls.py -- EQ-07-037 least-squares initialisation (CH07 7.7.3) in 50-digit arithmetic for the TV-TRK-018
cases of tests/unit/tracker/test_init.cpp: the four-fix case of the CH07 TV-TRK-018 table (the cue and three fixes)
and the two cases with the cue and n_init = 8 fixes within init_max_looks = 12 looks (the defaults of 7.7.4).

Conversion g_BE^-1 and Jacobian of EQ-07-005 with alpha_f = 0, y = (r cos e sin b, r cos e cos b, r sin e); constant
velocity about t_ref = the time of the last fix; the velocity prior 1 / (f_v v_max)^2 on the three velocity axes with
v_max = 457 m/s and f_v = 1. Measurement covariances: the cue R_cue = diag(90^2 / 12, 0.03875^2 / 12, 0.03875^2 / 12),
a fix R = diag(90^2 / 12, (1.5e-3)^2, (1.5e-3)^2). Look n (1 - 12) has t_s = 500 + 100 000 (n - 1) us; looks 1 - 3 are
the fixes of the CH07 table, looks 4 - 12 hold the target of that table, p0 = (30 000, 94 000, 3 000) m at t = 0 and
v = (-200, -150, 0) m/s, with fixed range and angle errors (rounded to 0.5 m and 1e-6 rad).

Prints x (ENU m, m/s at t_ref) and the square roots of the diagonal of P to 17 significant digits.

Run: python -I -B tools/python/ch07/tv_trk018_ls.py   (mpmath; the Python of CH14 14.1.6)
"""
import sys

import mpmath as mp

mp.mp.dps = 50
sys.stdout.reconfigure(encoding="utf-8")

CUE = (0, ("98653.5", "0.32111", "0.03290"))
LOOKS = [  # (t_s us, (r m, b rad, e rad)) of looks 1 - 12
    (500, ("98669.0", "0.308812", "0.030522")), (100500, ("98641.0", "0.309950", "0.029201")),
    (200500, ("98626.0", "0.310281", "0.030803")), (300500, ("98612.5", "0.309618", "0.029501")),
    (400500, ("98600.5", "0.307360", "0.030202")), (500500, ("98645.5", "0.308797", "0.030383")),
    (600500, ("98563.0", "0.308656", "0.028240")), (700500, ("98535.0", "0.303299", "0.031007")),
    (800500, ("98558.5", "0.306926", "0.032072")), (900500, ("98540.0", "0.307286", "0.028685")),
    (1000500, ("98537.5", "0.308576", "0.032836")), (1100500, ("98507.0", "0.308589", "0.031083")),
]
S_CUE = mp.mpf("0.03875")
R_CUE = [mp.mpf(90) ** 2 / 12, S_CUE ** 2 / 12, S_CUE ** 2 / 12]
R_FIX = [mp.mpf(90) ** 2 / 12, mp.mpf("1.5e-3") ** 2, mp.mpf("1.5e-3") ** 2]
V_MAX = mp.mpf(457)
F_V = mp.mpf(1)


def conversion(z):
    r, b, e = (mp.mpf(v) for v in z)
    ce, se, cb, sb = mp.cos(e), mp.sin(e), mp.cos(b), mp.sin(b)
    y = mp.matrix([[r * ce * sb], [r * ce * cb], [r * se]])
    jac = mp.matrix([[ce * sb, r * ce * cb, -r * se * sb],
                     [ce * cb, -r * ce * sb, -r * se * cb],
                     [se, 0, r * ce]])
    return y, jac


def least_squares(fixes):
    """fixes: [(t_us, z, R diagonal)]; returns x and P at t_ref = the last fix time."""
    t_ref = mp.mpf(fixes[-1][0]) / 10 ** 6
    lam = mp.zeros(6, 6)
    eta = mp.zeros(6, 1)
    for t_us, z, r_diag in fixes:
        y, jac = conversion(z)
        c_inv = (jac * mp.diag(r_diag) * jac.T) ** -1
        tau = mp.mpf(t_us) / 10 ** 6 - t_ref
        a = mp.zeros(3, 6)
        for i in range(3):
            a[i, i] = 1
            a[i, i + 3] = tau
        lam += a.T * c_inv * a
        eta += a.T * c_inv * y
    for i in range(3, 6):
        lam[i, i] += 1 / (F_V * V_MAX) ** 2
    p = lam ** -1
    return p * eta, p


def show(name, look_numbers):
    fixes = [(CUE[0], CUE[1], R_CUE)] + [(LOOKS[n - 1][0], LOOKS[n - 1][1], R_FIX) for n in look_numbers]
    x, p = least_squares(fixes)
    print("%s: t_ref %d us" % (name, fixes[-1][0]))
    print("  x  " + " ".join(mp.nstr(x[i], 17) for i in range(6)))
    print("  sd " + " ".join(mp.nstr(mp.sqrt(p[i, i]), 17) for i in range(6)))


if __name__ == "__main__":
    show("four fixes (CH07 TV-TRK-018 table)", [1, 2, 3])
    show("A: looks 1 - 8", [1, 2, 3, 4, 5, 6, 7, 8])
    show("B: looks 1 - 3, 8 - 12", [1, 2, 3, 8, 9, 10, 11, 12])
