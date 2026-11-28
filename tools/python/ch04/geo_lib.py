# SPDX-License-Identifier: MIT
# geo_lib.py -- binary64 reference implementation of the CH04 transforms.
# Formulas follow the EQ-04-nnn numbering of 04_coordinates_earth.md.
# Pure Python floats (IEEE binary64). math.* functions are used for sin/cos/atan2/sqrt.
import math

# INF-CONST-v1
C_MPS = 299792458.0
A = 6378137.0
INV_F = 298.257223563
OMEGA = 7.292115e-5
F = 1.0 / INV_F
E2 = F * (2.0 - F)          # EQ-04-001
B_AX = A * (1.0 - F)        # EQ-04-001
PI = math.pi
D2R = PI / 180.0   # K_d2r: deg -> rad multiplier


def deg(x):
    return x / D2R


def wrap_pi(x):
    """EQ-04-011: wrap to (-pi, pi] using IEEE remainder."""
    y = math.remainder(x, 2.0 * PI)
    if y == -PI:
        y = PI
    return y


# ---------- LLA <-> ECEF ----------
def lla2ecef(phi, lam, h):
    """EQ-04-002, EQ-04-003"""
    s = math.sin(phi)
    c = math.cos(phi)
    N = A / math.sqrt(1.0 - E2 * s * s)
    X = (N + h) * c * math.cos(lam)
    Y = (N + h) * c * math.sin(lam)
    Z = (N * (1.0 - E2) + h) * s
    return (X, Y, Z)


def ecef2lla_vermeille(X, Y, Z):
    """EQ-04-004 (Vermeille closed form, as written in the spec)."""
    e4 = E2 * E2
    a2 = A * A
    p = (X * X + Y * Y) / a2
    q = (1.0 - E2) * Z * Z / a2
    r = (p + q - e4) / 6.0
    s = e4 * p * q / (4.0 * r * r * r)
    t = math.cbrt(1.0 + s + math.sqrt(s * (2.0 + s)))
    u = r * (1.0 + t + 1.0 / t)
    v = math.sqrt(u * u + e4 * q)
    w = E2 * (u + v - q) / (2.0 * v)
    k = math.sqrt(u + v + w * w) - w
    rho = math.sqrt(X * X + Y * Y)
    D = k * rho / (k + E2)
    phi = 2.0 * math.atan2(Z, D + math.sqrt(D * D + Z * Z))
    lam = 0.0 if (X == 0.0 and Y == 0.0) else math.atan2(Y, X)
    h = (k + E2 - 1.0) / k * math.sqrt(D * D + Z * Z)
    return (phi, lam, h, r)


# ---------- ECEF <-> ENU ----------
def R_EN(phi, lam):
    """EQ-04-005 rows = east, north, up unit vectors in ECEF."""
    sp, cp = math.sin(phi), math.cos(phi)
    sl, cl = math.sin(lam), math.cos(lam)
    return [[-sl, cl, 0.0],
            [-sp * cl, -sp * sl, cp],
            [cp * cl, cp * sl, sp]]


def matvec(M, v):
    return [(M[i][0] * v[0] + M[i][1] * v[1]) + M[i][2] * v[2] for i in range(3)]


def matTvec(M, v):
    return [(M[0][j] * v[0] + M[1][j] * v[1]) + M[2][j] * v[2] for j in range(3)]


def ecef2enu(pe, site):
    phi, lam, h = site
    ps = lla2ecef(phi, lam, h)
    R = R_EN(phi, lam)
    d = [pe[0] - ps[0], pe[1] - ps[1], pe[2] - ps[2]]
    return matvec(R, d)


def enu2ecef(pn, site):
    phi, lam, h = site
    ps = lla2ecef(phi, lam, h)
    R = R_EN(phi, lam)
    d = matTvec(R, pn)
    return [ps[0] + d[0], ps[1] + d[1], ps[2] + d[2]]


# ---------- ENU <-> BE ----------
def enu2be(p, alpha_f):
    """EQ-04-009"""
    x, y, z = p
    rho = math.sqrt(x * x + y * y)
    r = math.sqrt((x * x + y * y) + z * z)
    az = math.atan2(x, y)
    B = wrap_pi(az - alpha_f)
    E = math.atan2(z, rho)
    return (r, B, E)


def be2enu(r, B, E, alpha_f):
    """EQ-04-010"""
    A_ = B + alpha_f
    cE = math.cos(E)
    return (r * cE * math.sin(A_), r * cE * math.cos(A_), r * math.sin(E))


# ---------- FACE / UV ----------
def R_FE(alpha_f, e_b):
    """EQ-04-013 rows = x_f (right), y_f (normal), z_f (face-up) in ENU."""
    sa, ca = math.sin(alpha_f), math.cos(alpha_f)
    se, ce = math.sin(e_b), math.cos(e_b)
    return [[ca, -sa, 0.0],
            [ce * sa, ce * ca, se],
            [-se * sa, -se * ca, ce]]


def enu2face(p, alpha_f, e_b):
    return matvec(R_FE(alpha_f, e_b), p)


def face2uvw(pf):
    """EQ-04-014"""
    x, y, z = pf
    r = math.sqrt((x * x + y * y) + z * z)
    return (x / r, z / r, y / r)  # u, v, w


def be2uvw(B, E, e_b):
    """EQ-04-015"""
    cE, sE = math.cos(E), math.sin(E)
    cB, sB = math.cos(B), math.sin(B)
    ce, se = math.cos(e_b), math.sin(e_b)
    u = cE * sB
    v = sE * ce - cE * cB * se
    w = sE * se + cE * cB * ce
    return (u, v, w)


def uv2be(u, v, e_b):
    """EQ-04-016 (front hemisphere w >= 0)"""
    w = math.sqrt(1.0 - u * u - v * v)
    ce, se = math.cos(e_b), math.sin(e_b)
    sE = v * ce + w * se
    hc = w * ce - v * se          # cos E cos B
    B = math.atan2(u, hc)
    E = math.atan2(sE, math.sqrt(u * u + hc * hc))
    return (B, E, w)


# ---------- Jacobians ----------
def jac_be_wrt_enu(p):
    """EQ-04-031"""
    x, y, z = p
    rho2 = x * x + y * y
    rho = math.sqrt(rho2)
    r2 = rho2 + z * z
    r = math.sqrt(r2)
    return [[x / r, y / r, z / r],
            [y / rho2, -x / rho2, 0.0],
            [-x * z / (r2 * rho), -y * z / (r2 * rho), rho / r2]]


def jac_enu_wrt_be(r, B, E, alpha_f):
    """EQ-04-032"""
    A_ = B + alpha_f
    sA, cA = math.sin(A_), math.cos(A_)
    sE, cE = math.sin(E), math.cos(E)
    return [[cE * sA, r * cE * cA, -r * sE * sA],
            [cE * cA, -r * cE * sA, -r * sE * cA],
            [sE, 0.0, r * cE]]


def rates(p, v):
    """EQ-04-033: range rate, bearing rate, elevation rate."""
    x, y, z = p
    vx, vy, vz = v
    rho2 = x * x + y * y
    rho = math.sqrt(rho2)
    r2 = rho2 + z * z
    r = math.sqrt(r2)
    rdot = ((x * vx + y * vy) + z * vz) / r
    Bdot = (y * vx - x * vy) / rho2
    Edot = (rho2 * vz - z * (x * vx + y * vy)) / (r2 * rho)
    return (rdot, Bdot, Edot)


def jac_be_wrt_uv(u, v, alpha_f, e_b):
    """EQ-04-035: d(B,E)/d(u,v) through d_enu = R_FE^T (u, w, v)."""
    w = math.sqrt(1.0 - u * u - v * v)
    R = R_FE(alpha_f, e_b)
    d = matTvec(R, [u, w, v])
    du = matTvec(R, [1.0, -u / w, 0.0])
    dv = matTvec(R, [0.0, -v / w, 1.0])
    de, dn, dup = d
    h2 = de * de + dn * dn
    gB = [dn / h2, -de / h2, 0.0]
    gE = [0.0, 0.0, 1.0 / math.sqrt(h2)]   # 1/sqrt(1-d_u^2) = 1/cosE = 1/sqrt(h2)
    dot = lambda a, b: (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]
    return [[dot(gB, du), dot(gB, dv)], [dot(gE, du), dot(gE, dv)]]


# ---------- Gauss sphere ----------
def radii(phi):
    """EQ-04-002, EQ-04-021"""
    s = math.sin(phi)
    W2 = 1.0 - E2 * s * s
    N = A / math.sqrt(W2)
    M = A * (1.0 - E2) / (W2 * math.sqrt(W2))
    RG = math.sqrt(M * N)
    return M, N, RG


def sphere_coords_enu(p, h_s, RG):
    """EQ-04-023: height above Gauss sphere and central angle from ENU."""
    x, y, z = p
    zc = z + (RG + h_s)
    rho = math.sqrt(x * x + y * y)
    dc = math.sqrt((x * x + y * y) + zc * zc)
    hG = dc - RG
    psi = math.atan2(rho, zc)
    return hG, psi


def horizon_angle(h, rho_e):
    """EQ-04-029: central angle to horizon for height h above sphere radius rho_e."""
    return math.atan2(math.sqrt(h * (2.0 * rho_e + h)), rho_e)


def k_eff(RG, dndh):
    """EQ-04-028"""
    return 1.0 / (1.0 + RG * dndh)


def los_visible(p, h_s, RG, variant, dndh=-39e-9):
    """EQ-04-030"""
    if variant == 'NONE':
        return True
    hG, psi = sphere_coords_enu(p, h_s, RG)
    if hG < 0.0:
        return False
    if variant == 'SPHERICAL':
        rho_e = RG
        psi_e = psi
    else:
        k = k_eff(RG, dndh)
        rho_e = k * RG
        psi_e = psi / k
    return psi_e <= horizon_angle(h_s, rho_e) + horizon_angle(hG, rho_e)


def point_on_sphere_enu(s_arc, h, az, h_s, RG):
    """EQ-04-024: ENU of a point at arc distance s_arc (on sphere RG), height h, azimuth az."""
    psi = s_arc / RG
    rr = RG + h
    x = rr * math.sin(psi) * math.sin(az)
    y = rr * math.sin(psi) * math.cos(az)
    z = rr * math.cos(psi) - (RG + h_s)
    return (x, y, z)


# ---------- FOV / range window ----------
EPS_A = 1e-9


def fov_angles(B, E, e_b, bmax, ebmax):
    """EQ-04-036: angular FOV with boundary tolerance EPS_A"""
    return abs(B) <= bmax + EPS_A and abs(E - e_b) <= ebmax + EPS_A


def range_window(tau_s, td_s):
    """EQ-04-037"""
    rmin = (C_MPS * tau_s) * 0.5
    rmax = (C_MPS * (td_s - tau_s)) * 0.5
    return rmin, rmax
