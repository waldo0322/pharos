<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 04 Coordinates, Earth models and geometry

Describes PHAROS v1.1.0.

## 4.0 Scope and reading guide

This chapter defines the coordinate frames PHAROS uses to locate a target, the Earth models that determine its altitude and horizon, and the **coverage test** that decides whether the radar can see a point.

A *look* is one observation job. It consists of one or more *dwells*, each a transmit-and-receive interval. At each dwell start the sensor tests the true position of each live target selected by the [echo model](06_radar_sensor_model.md#mdl-rad-multitgt-v1). The target must lie within the antenna's [angular field of view](#eq-04-036), its echo must fit in the [receive window](#eq-04-037) and Earth must leave the [line of sight](#eq-04-030) clear. To contribute an echo, a target in coverage must also pass the [range-gate test](06_radar_sensor_model.md#mdl-rad-range-v1) for that dwell. The *range gate* is the interval of distances the dwell examines.

A *track* is an estimate of a target's position and motion. The track manager tests coverage at the track's predicted position. The evaluator makes its own coverage decision using *truth*, the simulated target state against which it scores the track. [Chapter 05](05_target_models.md) describes how targets move and [chapter 06](06_radar_sensor_model.md) how echoes become measurements.

| Coordinates | Origin or reference | Axes or components | Use |
|---|---|---|---|
| LLA (latitude, longitude, altitude) | WGS 84 ellipsoid | Geodetic latitude, longitude, ellipsoidal height | Specify the radar site. |
| ECEF (Earth-centered, Earth-fixed) | Ellipsoid center | Equator at zero longitude, equator at 90° east, north pole | Express truth in global Cartesian coordinates. |
| ENU (east, north, up) | Antenna phase center (radar location) | East, north, ellipsoid normal | Express target motion and track estimates in one fixed frame. |
| BE (bearing, elevation) | Phase center | Horizontal angle from the face direction, vertical angle from the site horizontal | Point the beam and report measurements. `Rbe` adds slant range first. |
| FACE | Phase center | Right, forward along the face normal, up the face | Resolve a direction along the tilted array axes. |
| UV | Unit sphere in FACE | Right and up direction cosines | Supply the experimental pattern coordinates. `Uvw` adds the forward component last. |

The [geometry registry](../../registry/geo.toml) groups these rules into four models. Start with [frames](#mdl-geo-frames-v1) for coordinate conversions or [Earth](#mdl-geo-earth-v1) for the reference surface used to measure altitude. The [line-of-sight model](#mdl-geo-los-v1) supplies the last test in [coverage](#mdl-geo-fov-v1).

To follow a call from the code, see [4.1.10](#4110-coordinate-use-by-module) for transforms, [4.4.5](#445-domains-and-singularities) for exceptions and [4.5.3](#453-coverage-test-and-callers) for coverage decisions. [Section 4.7.2](#472-test-vectors) indexes the tests. [CH00 0.10](00_document_guide.md#010-evidence-tags-and-evidence-types) defines the evidence tags.

### 4.0.1 Symbols

**Site and position**

| Symbol | Meaning | Unit |
|---|---|---|
| $`a,b,f,e^2`$ | WGS 84 semimajor and semiminor axes, flattening and squared first eccentricity | m, m, —, — |
| $`\varphi,\lambda,h`$ | Geodetic latitude, longitude and ellipsoidal height. Subscript $`s`$ denotes the site. | rad, rad, m |
| $`M,N`$ | Meridional and prime vertical radii of curvature | m |
| $`\mathbf P=(X,Y,Z)^\top,\ \mathbf P_s`$ | ECEF position and site position | m |
| $`\mathbf p=(x,y,z)^\top`$ | ENU position | m |
| $`\mathbf R_{EN},\mathbf R_{FE}`$ | Matrices taking ECEF vectors to ENU and ENU vectors to FACE | — |
| $`\rho,r,\dot r`$ | Horizontal distance in ENU, slant range and range rate | m, m, m/s |

**Radar directions**

| Symbol | Meaning | Unit |
|---|---|---|
| $`\alpha,\alpha_f,e_b`$ | Azimuth, face-normal azimuth and face tilt | rad |
| $`B,E`$ | Bearing and elevation of a direction, the true angles when comparing target and beam | rad |
| $`\hat B,\hat E`$ | Commanded bearing and elevation | rad |
| $`\mathbf d_t,\mathbf d_b`$ | Unit directions to the target and along the commanded beam, in ENU | — |
| $`u,v,w`$ | Direction cosines along FACE right, up and forward | — |
| $`\theta_0,\gamma`$ | Separation from the face normal and from the commanded beam, respectively | rad |

**Earth and coverage**

| Symbol | Meaning | Unit |
|---|---|---|
| $`R_G,h_G,s,\psi`$ | Curvature-sphere radius, height above that sphere, surface arc from the site footpoint and corresponding central angle | m, m, m, rad |
| $`k_e,\psi_h`$ | Effective radius factor and horizon angle at the sphere center | —, rad |
| $`B_{\max},\bar E_{\max},\varepsilon_a`$ | Limits on the two scan axes and their angular tolerance | rad |
| $`t_d,\tau_e`$ | Dwell length for the coverage test and pulse duration | s |
| $`R_{\min},R_{\max},m_r`$ | Lower and upper slant-range limits and inward margin at each end | m |

## 4.1 Coordinate systems (MDL-GEO-FRAMES-v1)

The site fixes two rotations. The first expresses Earth-fixed vectors along the local east, north and up axes. The second resolves local vectors along the antenna face axes. To convert between ENU and radar angles, the sensor and tracker need only the face azimuth.

### 4.1.1 Common conventions

ECEF, ENU and FACE are right-handed. Use column vectors, meters and radians. A `_deg` suffix denotes degrees.

Use binary64 arithmetic and round after each operation. Do not fuse a multiplication and an addition into a single operation. Follow parentheses and evaluate operations of equal precedence from left to right.
For a three-component dot product, start with the first product and compute $`(a_1b_1+a_2b_2)+a_3b_3`$. Use this order for each row of a matrix, or each column when applying its transpose. Starting with zero can change the sign of a zero result. Take the vector length as the square root of the dot product with itself. The cross product is $`(a_2b_3-a_3b_2,\ a_3b_1-a_1b_3,\ a_1b_2-a_2b_1)`$.

Use `std::sqrt`, `std::cbrt` and `std::atan2` for square roots, real cube roots and two-argument inverse tangents. In $`\mathrm{atan2}(y,x)`$ the first argument is the component along the sine axis.

<a id="eq-04-011"></a>
**EQ-04-011 Azimuth wrapping** [A] to give both signs of a half-turn one value (ADR-0401)

```math
y=\mathrm{remainder}(x,2\pi_d),\qquad
\mathrm{wrap}(x)=
\begin{cases}
\pi_d & y=-\pi_d,\\
y & \text{otherwise}.
\end{cases}
```

Here $`x`$ is an angle in radians and $`\pi_d`$ is `3.141592653589793`. The function `wrap_pi` applies `std::remainder` with divisor $`2\pi_d`$ and maps $`-\pi_d`$ to $`\pi_d`$, so every finite result lies in $`(-\pi_d,\pi_d]`$. Negative zero retains its sign. Infinity and NaN (not a number) give NaN without an exception.

Wrap the longitude and bearing returned by a transform. When the tracker subtracts a prediction from a measurement to form an *innovation*, wrap the bearing difference and subtract the elevations directly.

<a id="eq-04-012"></a>
**EQ-04-012 Degree conversion** [A] to share one rounded scale between conversion directions (ADR-0401)

```math
K_{\mathrm{d2r}}=\pi_d/180,\qquad
x_{\mathrm{rad}}=x_{\mathrm{deg}}K_{\mathrm{d2r}},\qquad
x_{\mathrm{deg}}=x_{\mathrm{rad}}/K_{\mathrm{d2r}}.
```

Both conversions use [`K_D2R`](../../src/core/constants.hpp) (`0.017453292519943295`), computed by one division. `deg_to_rad` multiplies by it and `rad_to_deg` divides by it.

### 4.1.2 WGS-84 ellipsoid constants

The [physical constants](00_document_guide.md#08a-inf-const-v1-physical-constants) supply $`a=6{,}378{,}137.0`$ m and inverse flattening $`f^{-1}=298.257223563`$ from [NIMA (2000)](C_references.md#nima2000wgs84), table 3.1 [P].

<a id="eq-04-001"></a>
**EQ-04-001 Derived constants** [D]

```math
f=1/f^{-1},\qquad e^2=f(2-f),\qquad b=a(1-f).
```

Compute $`f`$ first. The resulting squared eccentricity is `0.0066943799901413165` and the semiminor axis is `6356752.314245179` m.

<a id="eq-04-002"></a>
**EQ-04-002 Radii of curvature** [D]

```math
s_\varphi=\sin\varphi,\qquad
\chi^2=1-e^2 s_\varphi s_\varphi,\qquad \chi=\sqrt{\chi^2},
\qquad N=\frac{a}{\chi},\qquad M=\frac{a(1-e^2)}{\chi^2\chi}.
```

At latitude $`\varphi`$, $`N`$ is the east–west radius of curvature and $`M`$ the north–south radius. Keep the computed $`\chi^2`$ for the denominator of $`M`$. The function `curvature_radii` returns $`(M,N)`$.
At the equator, $`\sqrt{MN}=b`$. At either pole, $`M=N=a/\sqrt{1-e^2}`$ [D].

### 4.1.3 ECEF and LLA

Geodetic latitude is the angle of the ellipsoid normal above the equatorial plane, positive north. Longitude increases eastward. Use $`\varphi\in[-\pi/2,\pi/2]`$ and $`\lambda\in(-\pi,\pi]`$. Height $`h`$ is measured along the normal.

<a id="eq-04-003"></a>
**EQ-04-003 LLA to ECEF** [D]

```math
\begin{aligned}
X&=((N+h)\cos\varphi)\cos\lambda,\\
Y&=((N+h)\cos\varphi)\sin\lambda,\\
Z&=(N(1-e^2)+h)\sin\varphi.
\end{aligned}
```

Use $`N`$ at the input latitude from [EQ-04-002](#eq-04-002). `lla_to_ecef` checks the height before evaluating the trigonometric functions ([4.4.5](#445-domains-and-singularities)).

<a id="eq-04-004"></a>
**EQ-04-004 ECEF to LLA, closed form attributed to [Vermeille (2002)](C_references.md#vermeille2002direct)** [B] + [D]

```math
\varphi=2\,\mathrm{atan2}(Z,D+S),\qquad
\lambda=\begin{cases}0 & X=Y=0,\\
\mathrm{wrap}(\mathrm{atan2}(Y,X)) & \text{otherwise},\end{cases}
\qquad h=\frac{k_V+e^2-1}{k_V}S.
```

The following steps define the auxiliary lengths $`D,S`$, the dimensionless factor $`k_V`$ and their evaluation order (INF-NUM-v1 N8). `e2` denotes $`e^2`$. The result is latitude and longitude in radians and height in meters.

```text
ecef_to_lla(X, Y, Z)
    a2 = a * a
    e4 = e2 * e2
    s2 = X * X + Y * Y
    pV = s2 / a2
    qV = ((1 - e2) * Z * Z) / a2
    rV = (pV + qV - e4) / 6
    if !(rV > 0) then throw DomainError(GEO_ECEF_CORE)
    sV = (e4 * pV * qV) / (4 * rV * rV * rV)
    tV = cbrt(1 + sV + sqrt(sV * (2 + sV)))
    uV = rV * (1 + tV + 1 / tV)
    vV = sqrt(uV * uV + e4 * qV)
    wV = (e2 * (uV + vV - qV)) / (2 * vV)
    kV = sqrt(uV + vV + wV * wV) - wV
    rho = sqrt(s2)
    D = (kV * rho) / (kV + e2)
    S = sqrt(D * D + Z * Z)
    lat = 2 * atan2(Z, D + S)
    lon = 0 if X == 0 and Y == 0 else wrap_pi(atan2(Y, X))
    h = ((kV + e2 - 1) / kV) * S
    return (lat, lon, h)
```

Use `!(rV > 0)` so that the check rejects NaN as well as nonpositive values. The excluded region extends about 42.70 km from Earth's center along the equator and 42.84 km along the polar axis [D]. On the polar axis both signs of zero give longitude zero. For negative $`X`$ and $`Y=-0`$, wrapping takes the longitude from $`-\pi_d`$ to $`\pi_d`$.

**Accuracy.** For [200,000 sampled points](../../tests/unit/geo/geo_measure.hpp) at heights from −10 to 1,500 km, the round trip from [EQ-04-003](#eq-04-003) through [EQ-04-004](#eq-04-004) gave maximum errors of about 4.04 nm in height, 2.83 nm along the meridian and 1.41 nm along the parallel [D]. For [REQ-GEO-003](#req-geo-003), subtract the input angles from the returned angles and express the differences as $`|\Delta\varphi|a`$ and $`|\mathrm{wrap}(\Delta\lambda)|a\cos\varphi`$ at the input latitude.

### 4.1.4 ENU

The ENU origin is the antenna phase center. Its ECEF position $`\mathbf P_s`$ follows from [EQ-04-003](#eq-04-003) at $`(\varphi_s,\lambda_s,h_s)`$. The site latitude and longitude set the orientation of the local axes.

<a id="eq-04-005"></a>
**EQ-04-005 ECEF to ENU rotation** [D]

```math
\mathbf R_{EN}=
\begin{bmatrix}
-\sin\lambda_s & \cos\lambda_s & 0\\
-\sin\varphi_s\cos\lambda_s & -\sin\varphi_s\sin\lambda_s & \cos\varphi_s\\
\cos\varphi_s\cos\lambda_s & \cos\varphi_s\sin\lambda_s & \sin\varphi_s
\end{bmatrix}.
```

The rows are east, north and up unit vectors in ECEF. The ENU horizontal plane passes through the phase center and is perpendicular to the third row.

<a id="eq-04-006"></a>
**EQ-04-006 ECEF to ENU** [D]

```math
\mathbf p=\mathbf R_{EN}(\mathbf P-\mathbf P_s),\qquad
\dot{\mathbf p}=\mathbf R_{EN}\dot{\mathbf P},\qquad
\ddot{\mathbf p}=\mathbf R_{EN}\ddot{\mathbf P}.
```

Subtract the site position component by component before rotating. A single dot denotes velocity in m/s and a double dot denotes acceleration in m/s². Because the [site is fixed in ECEF](#461-site-fixed-enu-and-time-independent-transforms), the translation drops out for both derivatives.

<a id="eq-04-007"></a>
**EQ-04-007 ENU to ECEF** [D]

```math
\mathbf P=\mathbf P_s+\mathbf R_{EN}^{\top}\mathbf p,\qquad
\dot{\mathbf P}=\mathbf R_{EN}^{\top}\dot{\mathbf p},\qquad
\ddot{\mathbf P}=\mathbf R_{EN}^{\top}\ddot{\mathbf p}.
```

For the reverse transform, complete the transposed product before adding $`\mathbf P_s`$.

### 4.1.5 BE

**Azimuth** increases from north toward east. **Bearing** increases in the same direction and takes the azimuth of the face normal as zero [A] to center the scan on the face (ADR-0401).
**Elevation** lies in $`[-\pi/2,\pi/2]`$ and is positive above the ENU horizontal. The face tilt sets the center of the elevation scan.
[Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-5 and eqs. (2.45)–(2.46), give the face direction and the bearing and elevation measurement convention [P].

<a id="eq-04-008"></a>
**EQ-04-008 Unit direction vector** [D]

```math
\alpha=B+\alpha_f,\qquad
\mathbf d(\alpha,E)=(\cos E\sin\alpha,\ \cos E\cos\alpha,\ \sin E)^\top.
```

`dir_enu` adds face azimuth to bearing before computing the ENU components.

<a id="eq-04-009"></a>
**EQ-04-009 ENU to range, bearing and elevation** [D]

```math
\begin{aligned}
s_2&=x^2+y^2,\qquad \rho=\sqrt{s_2},\qquad r=\sqrt{s_2+z^2},\\
\alpha&=\begin{cases}0&s_2=0,\\\mathrm{atan2}(x,y)&\text{otherwise},\end{cases}\\
B&=\mathrm{wrap}(\alpha-\alpha_f),\qquad E=\mathrm{atan2}(z,\rho).
\end{aligned}
```

Slant range $`r`$ is the straight-line distance from the phase center. The function `enu_to_rbe` checks $`r\ge 1`$ m before forming the angles.
Pass **east first** to `atan2`. On the vertical axis, fixing the azimuth at zero removes dependence on the signs of zero in $`x`$ and $`y`$. The bearing there is $`\mathrm{wrap}(-\alpha_f)`$.

<a id="eq-04-010"></a>
**EQ-04-010 Range, bearing and elevation to ENU** [D]

```math
\alpha=B+\alpha_f,\qquad r_c=r\cos E,\qquad
\mathbf p=(r_c\sin\alpha,\ r_c\cos\alpha,\ r\sin E)^\top.
```

Form the horizontal projection $`r_c`$ once.

For example, take a target due east on the horizontal, with $`x>0`$ and $`y=z=0`$. If the face points 30° east of north, the azimuth is 90°, the bearing is 60° and the elevation is 0° [D].

### 4.1.6 FACE and UV

Look outward along the face normal from behind the antenna. The first FACE axis points right, toward increasing bearing. The second points along the normal and the third points up the face. The origin is the ENU origin.

<a id="eq-04-013"></a>
**EQ-04-013 FACE basis and ENU to FACE rotation** [D]

```math
\mathbf R_{FE}=
\begin{bmatrix}
\cos\alpha_f&-\sin\alpha_f&0\\
\cos e_b\sin\alpha_f&\cos e_b\cos\alpha_f&\sin e_b\\
-\sin e_b\sin\alpha_f&-\sin e_b\cos\alpha_f&\cos e_b
\end{bmatrix}.
```

The rows are the FACE unit axes in ENU. Row two is $`\mathbf d(\alpha_f,e_b)^\top`$. Row three is the cross product of the first two.

<a id="eq-04-014"></a>
**EQ-04-014 FACE coordinates and direction cosines** [D]

```math
\mathbf p_f=\mathbf R_{FE}\mathbf p,\qquad
(u,v,w)=\left(\frac{p_{f,1}}{r},\frac{p_{f,3}}{r},\frac{p_{f,2}}{r}\right).
```

The function `enu_to_uvw` computes and checks $`r`$ from the ENU components as in [EQ-04-009](#eq-04-009) **before** rotating. Dividing the FACE coordinates $`\mathbf p_f`$ by range gives the projections of the unit direction along right, forward and up, in the order $`(u,w,v)`$. The return type `Uvw` places the two in-face components together as $`(u,v,w)`$.

<a id="eq-04-015"></a>
**EQ-04-015 BE to UV** [D]

```math
\begin{aligned}
u&=\cos E\sin B,\\
v&=\sin E\cos e_b-\cos E\cos B\sin e_b,\\
w&=\sin E\sin e_b+\cos E\cos B\cos e_b.
\end{aligned}
```

Applying [EQ-04-013](#eq-04-013) to [EQ-04-008](#eq-04-008) cancels $`\alpha_f`$. Thus `rbe_to_uvw` needs only the two angles and the tilt terms $`\sin e_b`$ and $`\cos e_b`$ from the third column of $`\mathbf R_{FE}`$. Both forward conversions retain the sign of $`w`$.

<a id="eq-04-016"></a>
**EQ-04-016 UV to BE** [D]

```math
\begin{aligned}
A&=(1-u^2)-v^2,\qquad w=\sqrt{A},\\
c_h&=w\cos e_b-v\sin e_b,\qquad s_E=v\cos e_b+w\sin e_b,\\
B&=\mathrm{wrap}(\mathrm{atan2}(u,c_h)),\qquad
E=\mathrm{atan2}\!\left(s_E,\sqrt{u^2+c_h^2}\right).
\end{aligned}
```

Given only $`(u,v)`$, `uv_to_be` reconstructs a direction in front of the face. Check $`A\ge 10^{-12}`$ before taking the positive root. Using the same stored tilt terms gives $`c_h=\cos E\cos B`$ and $`s_E=\sin E`$. To recover a front-face position, supply the range as well and apply [EQ-04-010](#eq-04-010) to the returned pair.

### 4.1.7 Broadside, off-normal, and off-boresight angles

**Broadside** is the direction of the face normal. [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-7, treat displacement from broadside separately in bearing and elevation [P]. The **off-normal** angle combines both axes. The **off-boresight** angle instead measures separation from the direction of the commanded beam.

<a id="eq-04-017"></a>
**EQ-04-017 Axis-specific broadside angles and the off-normal angle, source eqs. (2.18)–(2.21) for the axes** [P] + [D]

```math
\beta_b=B,\qquad \beta_e=E-e_b,\qquad
\theta_0=\mathrm{atan2}\!\left(\sqrt{u^2+v^2},w\right).
```

The offsets $`\beta_b,\beta_e`$ describe the two scan axes separately. For the commanded beam, replace $`B,E`$ by $`\hat B,\hat E`$. The function `off_normal_rad` returns the combined angle. For `PROJECTED` scan loss, compute the cosine of this angle directly from the commanded angles ([EQ-06-028](06_radar_sensor_model.md#eq-06-028)).

For example, at bearing 60° and elevation −45°, both axis offsets have magnitude 60° for a 15° tilt. The off-normal angle is about 80.88° [D]. The angular field of view in [4.5.1](#451-angular-field-of-view) accepts this direction.

<a id="eq-04-018"></a>
**EQ-04-018 Off-boresight angles** [D]

```math
\begin{aligned}
\delta_b&=\mathrm{wrap}(B-\hat B),\qquad \delta_e=E-\hat E,\\
q&=0.5\left\lVert\mathbf d_t-\mathbf d_b\right\rVert,\qquad
\gamma=2\arcsin(\min(1,q)).
\end{aligned}
```

The function `off_axis` returns the signed differences $`(\delta_b,\delta_e)`$ from beam to target. To compute the angular separation $`\gamma`$, form the target and beam unit vectors $`\mathbf d_t,\mathbf d_b`$ with `dir_enu`. The function `off_boresight_rad` uses half the length of their difference, $`q`$, and replaces it by 1 only if `q > 1`. Rounding can put opposite directions just above this limit.

The evaluator uses truth minus estimate for track errors. For **pointing errors** it uses command minus truth, wrapping only the bearing difference. At true range $`r`$, the transverse pointing error is $`r\gamma`$ in meters.

### 4.1.8 Blair pattern factors and `UV-EXACT`

The [antenna pattern](06_radar_sensor_model.md#mdl-rad-pattern-v1) uses a pair of coordinates for each direction. The setting `radar.pattern.angle_arg` selects the same rule for the target and the commanded beam.

<a id="eq-04-019"></a>
**EQ-04-019 Pattern-factor pairs, [Blair and Watson (1996)](C_references.md#blair1996tr), eqs. (2.18)–(2.21) for `BE-SEPARABLE`** [P] + [A] to represent the tilted face in `UV-EXACT` (ADR-0063)

```math
(\xi_b,\xi_e)(B,E)=
\begin{cases}
(\sin B,\sin(E-e_b)) & \text{BE-SEPARABLE},\\
(u,v) & \text{UV-EXACT}.
\end{cases}
```

The factors $`\xi_b,\xi_e`$ describe a direction before beam offsets. Use $`(B,E)`$ for the target and $`(\hat B,\hat E)`$ for the beam. The default `BE-SEPARABLE` treats bearing and elevation independently, while experimental `UV-EXACT` uses the direction cosines in [EQ-04-015](#eq-04-015).
The pattern uses the corresponding axis angles in [EQ-06-015](06_radar_sensor_model.md#eq-06-015) and [EQ-06-026](06_radar_sensor_model.md#eq-06-026).

For example, with $`B=60^\circ`$ and $`E=e_b=15^\circ`$, the default pair is approximately $`(0.8660,0)`$ and the UV pair is $`(0.8365,0.1250)`$ [D]. With $`B=0`$ the two pairs coincide.
For a small change in bearing $`\Delta B`$ at fixed elevation, [EQ-04-008](#eq-04-008) gives an angular separation of about $`\cos E\,|\Delta B|`$. At 60° elevation this is half the bearing change. The separable bearing factor omits this elevation dependence [D].

### 4.1.9 Mapping the Blair figure coordinates

The six [Blair presets](05_target_models.md#mdl-tgt-blair6-v1) already use the mapped axes. The following conversion gives ENU coordinates for the flat benchmark with zero face azimuth and zero site height.

<a id="eq-04-020"></a>
**EQ-04-020 Blair figure coordinates to ENU** [A] to put the forward axis along north and preserve handedness (ADR-0402)

```math
x=-Y_B,\qquad y=X_B,\qquad z=Z_B\qquad(\alpha_f=0).
```

Here $`(X_B,Y_B,Z_B)`$ are the figure coordinates expressed in meters. The horizontal map is a quarter-turn. In [Blair and Watson (1996)](C_references.md#blair1996tr), figs. 4.1–4.2, the approximate starting positions in the figure plane are (73, 29.5) and (45.5, −43) km. The mapping gives bearings near −22° and +43°, both within the ±60° sector on p. 4-1 [D].

For example, the [preset table](../../src/world/target/blair6.cpp) gives T1 an initial east coordinate of −29,460 m, north coordinate of 72,940 m and altitude of 1,260 m. With `FLAT` and a site height of 0 m, as in the [benchmark preset](../../presets/blair96_geometry.toml), these are the initial ENU coordinates. On `CURVED-SPHERE` the first two specify a ground point and the third is height above the sphere ([4.2.3](#423-positions-relative-to-the-curvature-sphere)).

For `target.kind = "BLAIR-PRESET"`, a nonzero `site.face_azimuth_deg` gives `E-CFG` (`CFG_COMBINATION`). [CH05 5.3.2](05_target_models.md#eq-05-022) explains the warning for using a preset on `CURVED-SPHERE`.

### 4.1.10 Coordinate use by module

The table shows which modules use each transform. [Section 4.5.3](#453-coverage-test-and-callers) gives the timing and consequences of each coverage call.

| Module and phase | Input | Transform and use |
|---|---|---|
| [Scenario setup](../../src/world/scenario/env.cpp) | Site settings in degrees and meters | [Site construction](#446-function-declarations-c20) converts the angles and sets up the transforms and coverage settings. |
| [Target placement and motion](../../src/world/target/aircraft_seg.cpp) | Ground distance, azimuth, altitude and local vertical | `sphere_to_enu` places a curved-Earth start. `local_basis` gives the axes for heading. |
| [Scenario sampling](../../src/world/scenario/truth_grid.cpp) | ENU truth at grid times | `enu_to_rbe` supplies ranges and angles. The separation test uses `wrap_pi` on the bearing difference and subtracts elevations directly. |
| [Truth queries](../../src/world/target/target_sim.cpp) | Native ENU state | `query_enu` supplies local components. `query` calls `enu_to_ecef` on position and `rot_enu_to_ecef` on velocity and acceleration. |
| [Cue generation](../../src/world/target/cue.cpp) (initial search report) | True position and trial search measurement | `enu_to_rbe` gives true range and angles. `rbe_to_enu` supplies the trial position for line of sight. |
| [Pointing](../../src/control/rrm/pointing.cpp) | Predicted ENU position and velocity | `enu_to_rbe` and `range_rate` give the aim and range rate. `fov_angle_inside` tests the scan axes. |
| [Sensor](../../src/world/radar/radar_sensor.cpp) | Dwell truth, beam direction and measured angles | `enu_to_rbe` and `range_rate` supply target geometry. The UV path calls `rbe_to_uvw` for the pattern and `uv_to_be` and `jac_be_wrt_uv` for the measurement. |
| [Tracker](../../src/control/tracker/measurement.cpp) | Cue or measurement, then predicted ENU position | Initiation uses `rbe_to_enu` and `jac_enu_wrt_rbe`. Prediction into measurement space uses `enu_to_rbe` and `jac_rbe_wrt_enu`. |
| [Track manager](../../src/control/trackmgmt/track_manager.cpp) | Predicted or updated ENU position | `enu_to_rbe` supplies range and angles for detection probability, the covariance limit and track records. |
| [Evaluator](../../src/eval/lost.cpp) | Truth, estimate or beam command | `enu_to_rbe`, `off_axis`, `dir_enu` and `off_boresight_rad` give the coordinates and separations in [EQ-04-018](#eq-04-018). |
| [Recorder](../../src/app/world_records.cpp) | Sampled ENU truth | `enu_to_rbe` supplies radar coordinates for truth and dwell records. `range_rate` supplies `truth_vr_mps` in dwell records. |
| [Display](../../src/gui/display/coords.cpp) | ENU position and face azimuth | The default plan view plots $`(r\sin\alpha,r\cos\alpha)`$ with $`\alpha=B+\alpha_f`$ from `enu_to_rbe`. Ground mode plots $`(x,y)`$. B-scope and C-scope pair bearing with slant range and elevation, respectively. |
| [Frame checks](../../tests/unit/geo/test_frames.cpp) and [Earth checks](../../tests/unit/geo/test_earth.cpp) | Reference positions, vectors and sites | `ecef_to_lla` recovers geodetic coordinates, `ecef_to_enu` and `rot_ecef_to_enu` check local transforms, `enu_to_uvw` checks the angle path and `sphere_center_ecef` locates the sphere center. |

<a id="mdl-geo-frames-v1"></a>
### MDL-GEO-FRAMES-v1 Coordinate definitions and transforms

The following settings locate and orient the antenna. The default location avoids identifying a particular region [A] (ADR-0048). Changing a site setting from its default marks the run [exploratory](00_document_guide.md#07-parameter-tables) with `REFERENCE_CHANGED` (ADR-9026).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `site.lat_deg` | $`\varphi_s`$ | Site latitude | deg | `float64` | 0.0 | [-85, 85] | Leave room for the local basis near the poles (ADR-0401) | [A] | `REFERENCE` |
| `site.lon_deg` | $`\lambda_s`$ | Site longitude | deg | `float64` | 0.0 | (-180, 180] | Use one representative per meridian (ADR-0048) | [A] | `REFERENCE` |
| `site.height_m` | $`h_s`$ | Phase-center height above the ellipsoid | m | `float64` | 0.0 | [0, 10000] | Put the reference site on the surface (ADR-0048) | [A] | `REFERENCE` |
| `site.face_azimuth_deg` | $`\alpha_f`$ | Face-normal azimuth from north toward east | deg | `float64` | 0.0 | (-180, 180] | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-5 | [P] | `REFERENCE` |
| `site.face_tilt_deg` | $`e_b`$ | Face-normal elevation | deg | `float64` | 15.0 | 15.0 (fixed) | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-5, eq. (2.23) | [P] | `REFERENCE` |

**Record of MDL-GEO-FRAMES-v1** ([registry](../../registry/geo.toml))

| Field | Specification |
|---|---|
| Variants | `WGS84` (default, only variant) uses ellipsoidal site coordinates for both Earth models [P] + [D]. |
| Domain and errors | [4.4.5](#445-domains-and-singularities) lists the conditions and `DomainError` rules in check order. [4.4.6](#446-function-declarations-c20) gives the `E-NUM` handling. |
| Numerical method | INF-NUM-v1 N8 ([EQ-04-004](#eq-04-004)) and N12 ([EQ-04-011](#eq-04-011)). |
| Deviations | PRM-406 fixes the coordinate signs and figure rotation. |
| Code | [geo.hpp](../../include/pharos/geo.hpp), [geo_internal.hpp](../../src/core/geo/geo_internal.hpp), [errors.hpp](../../src/core/geo/errors.hpp), [frames.cpp](../../src/core/geo/frames.cpp), [geo_types.hpp](../../include/pharos/geo_types.hpp) |
| Tests | [TV-GEO-001](#tv-geo-001), [TV-GEO-002](#tv-geo-002), [TV-GEO-003](#tv-geo-003), [TV-GEO-004](#tv-geo-004), [TV-GEO-005](#tv-geo-005), [TV-GEO-006](#tv-geo-006), [TV-GEO-007](#tv-geo-007), [TV-GEO-008](#tv-geo-008), [TV-GEO-009](#tv-geo-009), [TV-GEO-017](#tv-geo-017), [TV-GEO-018](#tv-geo-018), [TV-GEO-020](#tv-geo-020). Acceptance checks in [4.1.11](#4111-requirements). |
| Sources | [NIMA (2000)](C_references.md#nima2000wgs84), table 3.1. [Vermeille (2002)](C_references.md#vermeille2002direct) [B]. [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-5 and figs. 4.1–4.6. |

### 4.1.11 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-geo-001"></a>REQ-GEO-001 | ECEF, ENU and FACE shall be right-handed. | For each rotation, the determinant equals 1 and the cross product of the first two rows equals the third, within `1e-14` per value. | [test_frames.cpp](../../tests/unit/geo/test_frames.cpp) `[TST-GEO-001]` checks ENU at 5° intervals in latitude (−85° to 85°) and longitude (−175° to 180°) and FACE at 5° intervals in azimuth (−175° to 180°) at 15° tilt. |
| <a id="req-geo-002"></a>REQ-GEO-002 | The LLA to ECEF transform shall evaluate [EQ-04-003](#eq-04-003) in the specified order. | Seven points, at most `1e-6` m per component. | [test_frames.cpp](../../tests/unit/geo/test_frames.cpp) `[TST-GEO-002]` checks the outputs. |
| <a id="req-geo-003"></a>REQ-GEO-003 | The ECEF to LLA transform shall follow the operation order in [EQ-04-004](#eq-04-004). | Six points within `1e-9` deg and `1e-6` m. Each of the three [round-trip errors](#413-ecef-and-lla) is at most 1 µm. The core case raises `GEO_ECEF_CORE`. | [test_frames.cpp](../../tests/unit/geo/test_frames.cpp) `[TST-GEO-003]` checks the outputs and the exception. |
| <a id="req-geo-004"></a>REQ-GEO-004 | ENU shall originate at the phase center and use [EQ-04-005](#eq-04-005) through [EQ-04-007](#eq-04-007). | ENU components, footpoint $`(0,0,-h_s)`$ and position round trips within `1e-6` m per component. | [test_frames.cpp](../../tests/unit/geo/test_frames.cpp) `[TST-GEO-004]` |
| <a id="req-geo-005"></a>REQ-GEO-005 | Returned longitudes and bearings shall use [EQ-04-011](#eq-04-011). | Bit agreement for [TV-GEO-017](#tv-geo-017) and bearing error at most `1e-12` rad for [TV-GEO-004](#tv-geo-004). | [test_frames.cpp](../../tests/unit/geo/test_frames.cpp) `[TST-GEO-005]` for wrapping and bearing, `[TST-GEO-003]` for longitude. |
| <a id="req-geo-006"></a>REQ-GEO-006 | The sensor, tracker, pointing calculation and evaluator shall use the shared BE and UV transforms and Jacobians they need from `src/core/geo`. | One definition per shared function. | Not tested in the public suite. |
| <a id="req-geo-007"></a>REQ-GEO-007 | Site construction shall convert each site angle from degrees once using [EQ-04-012](#eq-04-012). | One conversion per angle. Five reference values agree bit for bit. | [test_frames.cpp](../../tests/unit/geo/test_frames.cpp) `[TST-GEO-007]` checks only the conversion function. The number of conversions at site construction is not tested in the public suite. |

## 4.2 Earth models and truth coordinates (MDL-GEO-EARTH-v1)

The Earth model sets the reference for a target's altitude and local horizontal. Above a curved surface, a target can maintain constant altitude while its ENU $`z`$ coordinate changes. The radar measures range and elevation from the phase center in either model.

### 4.2.1 Variants and truth-coordinate rules

Use `models.MDL-GEO-EARTH-v1` to select the surface. The default `CURVED-SPHERE` fits a sphere to the ellipsoid at the site (ADR-0020), while `FLAT` uses a plane. The choice determines which [line-of-sight variants](#431-variants) are available.
The [rules for exploratory runs](00_document_guide.md#07-parameter-tables) apply to both selectors.

**Truth coordinates.** On either surface the target model computes truth in site ENU and derives the ECEF view with [EQ-04-007](#eq-04-007). Use the ENU view directly for local coordinates because a round trip through ECEF can change the last bits [D]. [CH05 5.1](05_target_models.md#eq-05-001) defines the two queries and [CH05 5.1a.4](05_target_models.md#51a4-altitude-check) the check for negative altitude.

### 4.2.2 `CURVED-SPHERE`: the Gaussian curvature sphere

<a id="eq-04-021"></a>
**EQ-04-021 Gaussian radius of curvature** [D]

```math
R_G=\sqrt{M(\varphi_s)N(\varphi_s)}.
```

At the site latitude the sphere and ellipsoid have the same Gaussian curvature $`1/(MN)`$. For either Earth model, `make_site` multiplies the two radii from [EQ-04-002](#eq-04-002) and takes one square root.
For example, at 0°, 37° and 60° latitude, $`R_G`$ is approximately 6,356,752.314, 6,372,202.224 and 6,388,829.252 m, respectively [D].

<a id="eq-04-022"></a>
**EQ-04-022 Curvature-sphere center** [D]

```math
\mathbf c_G^{\mathrm{ECEF}}=\mathbf P_0-R_G\hat{\mathbf n}_s,\qquad
\mathbf c_G^{\mathrm{ENU}}=(0,0,-(R_G+h_s))^\top.
```

The site footpoint $`\mathbf P_0`$ is the point on the ellipsoid directly below the antenna. Compute it with [EQ-04-003](#eq-04-003) at $`(\varphi_s,\lambda_s,0)`$. The sphere touches the ellipsoid there, so `sphere_center_ecef` subtracts $`R_G`$ times the outward unit normal $`\hat{\mathbf n}_s`$ from the footpoint. Use the third row of $`\mathbf R_{EN}`$ as a column for this normal.

### 4.2.3 Positions relative to the curvature sphere

<a id="eq-04-023"></a>
**EQ-04-023 ENU to curvature-sphere coordinates** [D]

```math
\begin{aligned}
z_c&=z+(R_G+h_s),\qquad \mathbf q=(x,y,z_c)^\top,\\
s_2&=x^2+y^2,\qquad d_c=\sqrt{s_2+z_c^2},\\
h_G&=d_c-R_G,\qquad
\psi=\mathrm{atan2}(\sqrt{s_2},z_c),\qquad
\hat{\mathbf u}=\mathbf q/d_c.
\end{aligned}
```

The vector $`\mathbf q`$ runs from the sphere center to the target and $`d_c`$ is its length. The function `enu_to_sphere` returns height $`h_G`$ above the sphere, the angle $`\psi`$ between site up and target up, and the target's outward unit vector $`\hat{\mathbf u}`$. The surface arc between the site and target footpoints has length $`s=R_G\psi`$.

<a id="eq-04-024"></a>
**EQ-04-024 Curvature-sphere coordinates to ENU** [D]

```math
\begin{aligned}
\psi&=s/R_G,\qquad R_t=R_G+h_G,\qquad r_s=R_t\sin\psi,\\
x&=r_s\sin\alpha,\qquad y=r_s\cos\alpha,\qquad
z=R_t\cos\psi-(R_G+h_s).
\end{aligned}
```

To place a target, `sphere_to_enu` takes the **surface arc** $`s`$, azimuth $`\alpha`$ and height $`h_G`$. The intermediate $`R_t`$ is the target's distance from the sphere center and $`r_s`$ is its horizontal distance from the site axis.

Initial ground coordinates $`(x_0,y_0)`$ specify the arc length and azimuth on a map centered at the site ([EQ-05-012](05_target_models.md#eq-05-012)). The resulting ENU coordinates $`(x,y)`$ can therefore differ from $`(x_0,y_0)`$.

For arc trajectories and generated targets, [EQ-05-063](05_target_models.md#eq-05-063) converts the initial slant range to $`s`$. For example, at the equator with both heights zero, a 200 km slant range corresponds to about 200,008.25 m of surface arc [D].

<a id="eq-04-025"></a>
**EQ-04-025 Local basis at a point on the curvature sphere** [A] to reference headings to the Earth axis away from the site (ADR-0404)

```math
\hat{\mathbf k}=(0,\cos\varphi_s,\sin\varphi_s)^\top,\qquad
\mathbf c=\hat{\mathbf k}\times\hat{\mathbf u},\qquad
\hat{\mathbf e}=\mathbf c/\lVert\mathbf c\rVert,\qquad
\hat{\mathbf n}=\hat{\mathbf u}\times\hat{\mathbf e}.
```

To measure course at the target, `local_basis` constructs local east $`\hat{\mathbf e}`$ and north $`\hat{\mathbf n}`$ from the supplied up vector $`\hat{\mathbf u}`$. Take the Earth-axis direction $`\hat{\mathbf k}`$ from column three of $`\mathbf R_{EN}`$ and [check the length](#445-domains-and-singularities) of $`\mathbf c`$ before dividing by it. Return east, north and up as rows in site ENU. Course increases from local north toward local east.

### 4.2.4 `FLAT`

<a id="eq-04-026"></a>
**EQ-04-026 Flat Earth** [D]

```math
z_{\mathrm{ground}}=-h_s,\qquad
h_{\mathrm{flat}}=z+h_s,\qquad
(\hat{\mathbf e},\hat{\mathbf n},\hat{\mathbf u})=
((1,0,0),(0,1,0),(0,0,1)).
```

On `FLAT` the ground is a plane $`h_s`$ below the antenna. The local axes everywhere equal the site axes, so initial ground coordinates $`(x_0,y_0)`$ and altitude $`h_0`$ give the ENU position $`(x_0,y_0,h_0-h_s)`$.
For a slant-range input, [EQ-05-063](05_target_models.md#eq-05-063) gives the horizontal distance.

The [benchmark geometry preset](../../presets/blair96_geometry.toml) combines `FLAT` with the line-of-sight variant `NONE`, which treats every point as visible ([4.3.1](#431-variants)). Any scenario can use this pair. Unless the scenario purpose is `VALIDATION` or `TEST`, the selection marks the run [exploratory](00_document_guide.md#07-parameter-tables) (`VALIDATION_VARIANT`).

### 4.2.5 Rationale and approximation error

**Why curvature matters.** Compare the reference sphere with its tangent plane at the site footpoint, $`z=-h_s`$. At horizontal distance $`\rho`$ the sphere surface drops below this plane by $`\delta`$. With site and target on the surface, $`\Delta E`$ denotes the magnitude of the change in elevation relative to the flat case.

<a id="eq-04-027"></a>
**EQ-04-027 Curvature drop and elevation difference** [D]

```math
\delta(\rho)=R_G-\sqrt{R_G^2-\rho^2},\qquad
\Delta E=\mathrm{atan2}(\delta,\rho)\simeq\frac{\rho}{2R_G}.
```

The approximation applies when $`\rho\ll R_G`$. For example, at the equator with $`\rho=135`$ km, the drop is about 1,433.7 m and the first-order elevation difference is 0.6084° [D].

**How closely the sphere fits WGS 84.** At 135 km the height difference was less than 5 m in every sample [D]. At 286 km, just beyond the farthest complete echo of the default longest dwell, it reached 21.62 m at latitude 0° [D]. The table compares the two surfaces at three site latitudes, longitude 0° and site height 0 m. The drop columns give the depths below the site plane at 135 km of horizontal distance. The last column gives the largest $`|h-h_G|`$ at 135 km of surface arc for sphere heights of 0, 10, 30 and 100 km.

| Latitude | Sphere drop (m) | Ellipsoid drop, min to max (m) | Largest absolute drop difference (m) | Spread (m) | Largest absolute height difference (m) |
|---|---|---|---|---|---|
| 0° | 1433.677 | 1428.869 to 1438.500 | 4.823 | 9.631 | 4.821 |
| 37° | 1430.200 | 1427.136 to 1433.369 | 3.169 | 6.234 | 3.168 |
| 60° | 1426.477 | 1425.277 to 1427.767 | 1.290 | 2.490 | 1.290 |

The extrema are over the azimuths sampled in [TV-GEO-015](#tv-geo-015). The spread is the difference between the largest and smallest ellipsoid drops.

**Tilt of the local horizontal.** At a 135 km arc from an equatorial site, [EQ-04-024](#eq-04-024) gives a tilt of $`135{,}000/R_G`$ rad, about 1.217°. An acceleration of $`7g_0`$ in that local horizontal can therefore have a site-up component of magnitude $`7g_0\sin\psi`$, about 1.46 m/s², with $`g_0=9.80665`$ m/s² [D]. At a 286 km arc the two values are about 2.578° and 3.09 m/s² [D].

<a id="mdl-geo-earth-v1"></a>
### MDL-GEO-EARTH-v1 Earth models and truth coordinates

**Record of MDL-GEO-EARTH-v1** ([registry](../../registry/geo.toml))

| Field | Specification |
|---|---|
| Variants | `CURVED-SPHERE` (default) uses [EQ-04-023](#eq-04-023) for altitude [P] + [D]. `FLAT` (`VALIDATION`) uses [EQ-04-026](#eq-04-026). |
| Domain and errors | [Site limits](#req-geo-011), [local basis near a pole](#445-domains-and-singularities) (`E-NUM`, `GEO_BASIS_POLE`) and [negative altitude](05_target_models.md#51a4-altitude-check) (`E-CFG`, `SCN_ALT_NEG`). |
| Deviations | PRM-401 specifies the Earth surface and radar height for the benchmark. |
| Code | [geo.hpp](../../include/pharos/geo.hpp), [geo_internal.hpp](../../src/core/geo/geo_internal.hpp), [earth.cpp](../../src/core/geo/earth.cpp), [frames.cpp](../../src/core/geo/frames.cpp) |
| Tests | [TV-GEO-010](#tv-geo-010), [TV-GEO-015](#tv-geo-015), [TV-GEO-021](#tv-geo-021), [TV-GEO-022](#tv-geo-022) |
| Sources | [NIMA (2000)](C_references.md#nima2000wgs84), table 3.1, for the ellipsoid. [Blair and Watson (1996)](C_references.md#blair1996tr), figs. 4.1–4.6, for the plotted coordinates [P]. [Crouse (2015)](C_references.md#crouse2015simulating), abstract, for motion over a curved Earth [B]. |

### 4.2.6 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-geo-008"></a>REQ-GEO-008 | [MDL-GEO-EARTH-v1](#mdl-geo-earth-v1) shall default to `CURVED-SPHERE`. | The default applies when the selector is omitted. | [test_files.cpp](../../tests/unit/config/test_files.cpp) `[config][files]` checks the resolved choice for `SCN-ARC-SINGLE`. |
| <a id="req-geo-009"></a>REQ-GEO-009 | Under `CURVED-SPHERE`, target altitude shall be the height in [EQ-04-023](#eq-04-023). | For level flight at 2,000 m and 300 m/s, altitude drift is at most `1e-6` m at the sampled times. | [test_aircraft_seg.cpp](../../tests/unit/targets/test_aircraft_seg.cpp) `[TV-TGT-006]` checks closed-form and grid solutions at 3,001 instants per case, every 200 ms on a 600 s great circle and every 20 ms on a 60 s turn. [test_earth.cpp](../../tests/unit/geo/test_earth.cpp) `[geo][earth]` checks placement every 50 m over 180 km. |
| <a id="req-geo-010"></a>REQ-GEO-010 | `FLAT` shall require `NONE` and `NONE` shall require `FLAT`. | Exactly the three pairs in [4.3.1](#431-variants) are accepted. | [test_rule_inputs.cpp](../../tests/unit/config/test_rule_inputs.cpp) `[combo]` rejects `FLAT` with `SPHERICAL` and `CURVED-SPHERE` with `NONE`. [test_files.cpp](../../tests/unit/config/test_files.cpp) `[config][files]` checks `FLAT` with `NONE`. The full set of pairs is not tested together in the public suite. |
| <a id="req-geo-011"></a>REQ-GEO-011 | Site inputs shall satisfy the [five site ranges](#mdl-geo-frames-v1) and the preset restriction in [4.1.9](#419-mapping-the-blair-figure-coordinates). | `E-CFG` for a range violation (`CFG_RANGE`) or forbidden face azimuth (`CFG_COMBINATION`). | [test_rule_inputs.cpp](../../tests/unit/config/test_rule_inputs.cpp) `[combo]` checks the preset with 0° and 10°. The full set of boundaries is not tested in the public suite. |

## 4.3 Line of sight (MDL-GEO-LOS-v1)

The line-of-sight test, `los_visible`, determines whether Earth blocks the path from the antenna to an ENU position. [Coverage](#eq-04-038) uses it after the angular and range tests. The target model also tests the trial direction of a [cue](05_target_models.md#mdl-tgt-cue-v1), the initial simulated search report, at its rounded range.

### 4.3.1 Variants

Select `models.MDL-GEO-LOS-v1` together with the Earth model. Configuration validation accepts the following pairs. Any other pairing of these variants gives `E-CFG` (`CFG_COMBINATION`).

| Earth | Line of sight | Test |
|---|---|---|
| `CURVED-SPHERE` | `SPHERICAL` | Test the straight path on the site's curvature sphere [D]. |
| `CURVED-SPHERE` | `EFFECTIVE-EARTH` | Change the radius for the visibility calculation, keeping the ground arc and heights. |
| `FLAT` | `NONE` | Always visible [A] to omit Earth blockage in the planar benchmark (ADR-0403). |

### 4.3.2 Equations

<a id="eq-04-028"></a>
**EQ-04-028 Effective Earth radius factor, [MathWorks (2026)](C_references.md#mw-effearthradius), `effearthradius`** [P]

```math
k_e=\frac{1}{1+R_G\,dn/dh}.
```

Here $`dn/dh`$ is the height gradient of refractive index in inverse meters. Use the site's $`R_G`$ [A] to start the refraction calculation from the same surface as the geometric test (ADR-0403). For `EFFECTIVE-EARTH`, `make_geo_config` computes the factor once. For the other variants it sets the factor to 1.
The [allowed gradient range](#mdl-geo-los-v1) keeps the denominator positive. Even the polar radius of curvature from [EQ-04-002](#eq-04-002) is less than $`6.40\times10^6`$ m [D]. For example, at latitude 0° with the default gradient, $`k_e`$ is about 1.329634 and the effective radius is about 8,452,154 m [D].

<a id="eq-04-029"></a>
**EQ-04-029 Horizon central angle and distances, [MathWorks (2026)](C_references.md#mw-horizonrange), `horizonrange` for the slant distance** [D]

```math
d_h=\sqrt{H(2R+H)},\qquad
\psi_h(H;R)=\mathrm{atan2}(d_h,R),\qquad
s_h=R\,\psi_h(H;R).
```

For height $`H\ge 0`$ above a sphere of radius $`R`$, the ray to the horizon is tangent to the sphere. Its straight-line length $`d_h`$ and the radius to the tangent point form the legs of a right triangle. `horizon_angle_rad` returns the angle at the center, $`\psi_h`$. The corresponding surface arc is $`s_h`$.

<a id="eq-04-030"></a>
**EQ-04-030 Line-of-sight test** [D]

```math
L(\mathbf p)=
\begin{cases}
\mathrm{true} & \text{NONE},\\
\mathrm{false} & \text{LOS}\ne\text{NONE}\ \land\ h_G<0,\\
\left[\psi/\kappa\le\psi_h(h_s;\kappa R_G)+\psi_h(h_G;\kappa R_G)\right] & \text{otherwise}.
\end{cases}
```

Here LOS denotes the selected line-of-sight variant. For `SPHERICAL` use $`\kappa=1`$ and for `EFFECTIVE-EARTH` use $`\kappa=k_e`$. Obtain $`h_G`$ and $`\psi`$ from [EQ-04-023](#eq-04-023). Dividing the central angle by $`\kappa`$ preserves the ground arc because $`R_G\psi=(\kappa R_G)(\psi/\kappa)`$.

The line of sight extends to the separation at which the two horizons meet, so the limit is the sum of their central angles. **Tangency counts as visible.**

### 4.3.3 Pseudocode

```text
los_visible(cfg, p)
    if cfg.los == NONE then return true
    (hG, psi, _) = enu_to_sphere(cfg.site, p)
    if hG < 0 then return false
    kappa = 1 if cfg.los == SPHERICAL else cfg.k_eff
    radius = kappa * cfg.site.rg_m
    limit = horizon_angle_rad(cfg.site.lla.h_m, radius)
          + horizon_angle_rad(hG, radius)
    return (psi / kappa) <= limit

horizon_angle_rad(H, R)
    if !(H >= 0) then throw DomainError(GEO_HORIZON_H)
    return atan2(sqrt(H * (2 * R + H)), R)
```

The [pairing check](#431-variants) takes place during configuration, so `los_visible` can return immediately for `NONE` without computing a height.

### 4.3.4 Scope of refraction

The default `SPHERICAL` uses straight paths for both visibility and measurement [A] to keep the two calculations consistent (ADR-0038). `EFFECTIVE-EARTH` changes **visibility only**. The sensor, pointing calculation and evaluator still use [EQ-04-009](#eq-04-009) without correcting range or elevation for refraction.

For example, at an equatorial site at zero height, a target 1,000 m above the sphere at 120 km of **surface arc** lies beyond the geometric horizon but within the effective horizon. The table gives the maximum visible arc distance at this site using the default gradient for `EFFECTIVE-EARTH` [D]. The angular and range limits still apply.

| Target height (m) | Geometric limit (km) | Effective limit (km) |
|---|---|---|
| 790 | 100.2 | 115.6 |
| 1,000 | 112.7 | 130.0 |
| 1,260 | 126.6 | 145.9 |
| 3,000 | 195.3 | 225.2 |

<a id="mdl-geo-los-v1"></a>
### MDL-GEO-LOS-v1 Line-of-sight test

The gradient applies only to `EFFECTIVE-EARTH`. If explicitly supplied for another variant, it is omitted from the resolved configuration with `W-CFGINACTIVE` (`CFG_INACTIVE_KEY`).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `geo.los.dndh_perm` | $`dn/dh`$ | Refractive-index gradient with height | m⁻¹ | `float64` | -3.9e-8 | [-1.5e-7, 1.0e-7] | [MathWorks (2026)](C_references.md#mw-effearthradius), `effearthradius` | [P] | `REFERENCE · experimental` |

**Record of MDL-GEO-LOS-v1** ([registry](../../registry/geo.toml))

| Field | Specification |
|---|---|
| Variants | `SPHERICAL` (default) uses $`R_G`$. `EFFECTIVE-EARTH` (`EXPERIMENTAL`) uses $`k_eR_G`$ in [EQ-04-030](#eq-04-030). `NONE` (`VALIDATION`) bypasses the test. |
| Domain and errors | [Incompatible pair](#431-variants) (`E-CFG`, `CFG_COMBINATION`) or [invalid horizon height](#445-domains-and-singularities) (`E-NUM`, `GEO_HORIZON_H`). |
| Deviations | PRM-404 confines refraction to the visibility decision. |
| Code | [geo.hpp](../../include/pharos/geo.hpp), [los.cpp](../../src/core/geo/los.cpp), [coverage.cpp](../../src/core/geo/coverage.cpp) |
| Tests | [TV-GEO-011](#tv-geo-011), [TV-GEO-012](#tv-geo-012) |
| Sources | [MathWorks (2026)](C_references.md#mw-effearthradius), `effearthradius`. [Doerry (2013)](C_references.md#doerry2013earth) for method attribution [B]. [MathWorks (2026)](C_references.md#mw-horizonrange), `horizonrange`, for the horizon slant distance. |

### 4.3.5 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-geo-012"></a>REQ-GEO-012 | Visibility shall follow [EQ-04-030](#eq-04-030) in the order of [4.3.3](#433-pseudocode). | All 16 cases agree exactly for `SPHERICAL` and `EFFECTIVE-EARTH`. Horizon arcs within `1e-3` m and slant distances at zero site height within `1e-6` m. | [test_los_fov.cpp](../../tests/unit/geo/test_los_fov.cpp) `[TST-GEO-012]` |
| <a id="req-geo-013"></a>REQ-GEO-013 | Sensor geometry shall use the same uncorrected range and angles with `SPHERICAL` and `EFFECTIVE-EARTH`. | Bit-identical geometric $`(r,B,E)`$ at identical visible positions with the same site. | Not tested in the public suite. |

## 4.4 Transforms and Jacobians

A transform changes coordinates. Its **Jacobian**, the matrix of first partial derivatives, describes how small changes in the input affect the output. The tracker uses this matrix to convert a covariance, which describes the uncertainty of an estimate, to the new coordinates. Rows follow the output order and columns follow the input order. [Section 4.1.10](#4110-coordinate-use-by-module) identifies the callers.

### 4.4.1 Transform summary

The functions in `sim::geo` use meters for position, radians for angles and seconds for durations. `Site` supplies the origin and orientation. `GeoConfig` adds the coverage settings. A function marked *internal* is available to simulator and test code. See [4.4.5](#445-domains-and-singularities) for the domain checks and [4.4.6](#446-function-declarations-c20) for the policy interface.

| Function | Inputs | Return value |
|---|---|---|
| `wrap_pi`, `deg_to_rad`, `rad_to_deg` | One angle in the input unit | Wrapped radians or the converted angle ([EQ-04-011](#eq-04-011), [EQ-04-012](#eq-04-012)) |
| `curvature_radii`, *internal* | Latitude | $`(M,N)`$ in m |
| `lla_to_ecef`, `ecef_to_lla`, *internal* | `Lla` or ECEF position | ECEF position or `Lla`, respectively |
| `ecef_to_enu`, `enu_to_ecef`, *internal* | Site and position in the named input frame | Translated and rotated position in the other frame |
| `rot_ecef_to_enu`, `rot_enu_to_ecef`, *internal* | Site and vector | Rotated vector with unchanged units |
| `dir_enu` | Site, bearing and elevation | Unit ENU direction |
| `enu_to_rbe`, `rbe_to_enu` | Site and ENU position or `Rbe` | `Rbe` or ENU position, respectively |
| `enu_to_uvw`, `rbe_to_uvw` | Site and either ENU position or the two angles alone | Signed `Uvw` |
| `uv_to_be` | Site, $`u,v`$ | $`(B,E)`$ in rad |
| `off_normal_rad` | `Uvw` | $`\theta_0`$ |
| `off_axis` | Site (unused), target bearing and elevation, beam bearing and elevation | `OffAxis` with $`(\delta_b,\delta_e)`$ |
| `off_boresight_rad` | Two unit ENU directions | $`\gamma`$ |
| `sphere_center_ecef`, *internal* | Site | Center in ECEF |
| `enu_to_sphere` | Site and ENU position | `SphereCoords` with $`(h_G,\psi,\hat{\mathbf u})`$ |
| `sphere_to_enu`, *internal* | Site, arc distance, azimuth, sphere height | ENU position |
| `local_basis`, *internal* | Site and outward unit vector in ENU | Matrix of local axes in row order east, north, up |
| `horizon_angle_rad` | Height and sphere radius | Central angle to the horizon |
| `los_visible` | Configuration and ENU position | Visibility Boolean |
| `fov_angle_inside` | Configuration, bearing and elevation | Angular acceptance Boolean |
| `range_window_m` | Configuration and pulse duration | Unadjusted pair $`(R_{\min},R_{\max})`$ |
| `coverage` | Configuration, ENU position, pulse duration and margin in m | `Coverage` with `inside` and `reason` ([4.5.3](#453-coverage-test-and-callers)) |

### 4.4.2 Measurement Jacobians

For a predicted ENU position, the tracker needs the uncertainty in range, bearing and elevation. The display uses the two angular rows of the same Jacobian to draw a bearing–elevation ellipse.

<a id="eq-04-031"></a>
**EQ-04-031 Measurement Jacobian** [D]

```math
\mathbf H_p=\frac{\partial(r,B,E)}{\partial(x,y,z)}
=\begin{bmatrix}
x/r & y/r & z/r\\
y/\rho^2 & -x/\rho^2 & 0\\
-(xz)/(r^2\rho) & -(yz)/(r^2\rho) & \rho/r^2
\end{bmatrix}.
```

`jac_rbe_wrt_enu` takes the ENU position alone. The face azimuth is a constant offset and drops out of the derivative. The first row is dimensionless and the angular rows are in rad/m.
Compute $`\rho^2=x^2+y^2`$, $`\rho=\sqrt{\rho^2}`$, $`r^2=\rho^2+z^2`$ and $`r=\sqrt{r^2}`$ in that order. [Check](#445-domains-and-singularities) range first and then horizontal distance. Use the saved squared values in the matrix and form $`r^2\rho`$ once.

<a id="eq-04-032"></a>
**EQ-04-032 Inverse measurement Jacobian** [D]

```math
\mathbf J=\frac{\partial(x,y,z)}{\partial(r,B,E)}
=\begin{bmatrix}
\cos E\sin\alpha & r\cos E\cos\alpha & -r\sin E\sin\alpha\\
\cos E\cos\alpha & -r\cos E\sin\alpha & -r\sin E\cos\alpha\\
\sin E & 0 & r\cos E
\end{bmatrix}.
```

`jac_enu_wrt_rbe` takes the site and `Rbe`. Compute $`\alpha=B+\alpha_f`$ first. The first column is dimensionless and the other two are in m/rad.
When starting a track, the [tracker](../../src/control/tracker/measurement.cpp) applies [EQ-04-010](#eq-04-010) to the measurement and computes its ENU covariance as $`(\mathbf J\mathbf R)\mathbf J^\top`$, where $`\mathbf R`$ is the measurement covariance in range, bearing and elevation order (EQ-07-005).

### 4.4.3 Range rate

The sensor, pointing calculation and recorder use the radial component of ENU velocity. It is positive for increasing slant range.

<a id="eq-04-033"></a>
**EQ-04-033 Range rate** [D]

```math
\dot r=\frac{(xv_x+yv_y)+zv_z}{r}.
```

The function `range_rate` takes position $`\mathbf p`$ in meters and velocity $`(v_x,v_y,v_z)`$ in m/s and returns m/s. Compute range as in [EQ-04-031](#eq-04-031) but apply only the range check. At the zenith the result is $`v_z`$, even though the bearing derivative is singular.

### 4.4.4 UV-to-BE Jacobian

For `UV-EXACT`, the sensor converts uncertainty in two measured axis angles to bearing and elevation uncertainty ([EQ-06-053](06_radar_sensor_model.md#eq-06-053)). The Jacobian `jac_be_wrt_uv` gives the derivative with respect to the intermediate direction cosines.

<a id="eq-04-035"></a>
**EQ-04-035 UV to BE Jacobian** [D]

```math
\begin{aligned}
\mathbf d&=\mathbf R_{FE}^{\top}(u,w,v)^\top,\\
\mathbf d_u&=\mathbf R_{FE}^{\top}(1,-u/w,0)^\top,\qquad
\mathbf d_v=\mathbf R_{FE}^{\top}(0,-v/w,1)^\top,\\
h_2&=d_E^2+d_N^2,\qquad c=\sqrt{h_2},\\
\mathbf g_B&=(d_N/h_2,-d_E/h_2,0)^\top,\qquad
\mathbf g_E=(0,0,1/c)^\top,\\
\mathbf J_{BE,UV}&=\frac{\partial(B,E)}{\partial(u,v)}
=\begin{bmatrix}
\mathbf g_B^\top\mathbf d_u & \mathbf g_B^\top\mathbf d_v\\
\mathbf g_E^\top\mathbf d_u & \mathbf g_E^\top\mathbf d_v
\end{bmatrix}.
\end{aligned}
```

Given the site and $`(u,v)`$, check $`A`$ and form $`w`$ as in [EQ-04-016](#eq-04-016). Compute the three transposed products in the order shown. Here $`d_E,d_N`$ are the east and north components of the unit direction $`\mathbf d`$, and $`c`$ is its horizontal length. Check $`c`$ before forming the gradients $`\mathbf g_B,\mathbf g_E`$.
The direction derivatives $`\mathbf d_u,\mathbf d_v`$ lie in the tangent plane of the unit sphere. Along this plane $`d_U=\sin E`$ gives the elevation derivative through the up component alone. The four dot products return radians per unit direction cosine.

The sensor moves a measured pair inward if it is too close to the disk edge, then scales the Jacobian columns by the derivatives of $`u`$ and $`v`$ with respect to their axis angles ([CH06 6.8.3](06_radar_sensor_model.md#683-converting-uv-exact-measured-angles)).

### 4.4.5 Domains and singularities

Each row gives the **condition for proceeding**. Test the condition and negate the result so that NaN fails the check. On the first failure, the function throws `sim::geo::DomainError` with the indicated rule. [Section 4.4.6](#446-function-declarations-c20) explains when this stops the run.

| Function | Required condition, in order | Rule on failure |
|---|---|---|
| `lla_to_ecef`, including inside `make_site` | $`-10^5\le h\le 10^8`$ m | `GEO_LLA_HEIGHT` |
| `ecef_to_lla` | `rV > 0` in [EQ-04-004](#eq-04-004) | `GEO_ECEF_CORE` |
| `enu_to_rbe`, `enu_to_uvw`, `jac_rbe_wrt_enu`, `range_rate` | $`r\ge 1`$ m | `GEO_R_MIN` |
| `jac_rbe_wrt_enu` only, after the range check | $`\rho\ge 10^{-6}r`$ | `GEO_ZENITH` |
| `uv_to_be`, `jac_be_wrt_uv` | `(1 - u*u) - v*v >= 1e-12` | `GEO_UV_EDGE` |
| `jac_be_wrt_uv` only, after the UV check | $`\sqrt{h_2}\ge 10^{-6}`$ | `GEO_ZENITH` |
| `local_basis` | $`\lVert\hat{\mathbf k}\times\hat{\mathbf u}\rVert\ge 10^{-3}`$ | `GEO_BASIS_POLE` |
| `horizon_angle_rad` | $`H\ge 0`$ m | `GEO_HORIZON_H` |

The range and zenith thresholds are [internal constants](../../src/core/geo/detail.hpp) labeled `geo.num.r_min_m` and `geo.num.cos_e_min_lin`. Neither is a configuration key. The inverse functions `rbe_to_enu` and `jac_enu_wrt_rbe` apply neither check.

For example, at $`(0,0,0.5)`$ m the forward measurement Jacobian fails the range check. At $`(0,0,5000)`$ m the position converts to angles and the range rate exists, but the Jacobian fails the horizontal distance check. A zenith direction can likewise pass `uv_to_be` and fail `jac_be_wrt_uv`. Within the [angular field](#451-angular-field-of-view), the upper elevation limit keeps $`\rho/r`$ above 0.25 [D]. A predicted track position can lie outside this field.

**Before conversion.** For $`r<1`$ m, [coverage](#eq-04-038) returns `RANGE_WINDOW` and pointing substitutes a 1 m aim along the face normal with zero range rate. If the range is NaN, `r < 1` is false, so both proceed to `enu_to_rbe` and raise `GEO_R_MIN`.

The evaluator treats a submeter estimate as having undefined direction and uses only range to test for loss. The display helpers for coordinates and Jacobians catch geometry exceptions and return an empty optional.

### 4.4.6 Function declarations (C++20)

**For policy authors.** [geo.hpp](../../include/pharos/geo.hpp) declares the callable functions and [geo_types.hpp](../../include/pharos/geo_types.hpp) their value types. [plugin_api.hpp](../../include/pharos/plugin_api.hpp) includes both. These functions keep no state and return results by value. Use `ctx.radar().geo()` for a read-only reference to the geometry, which stays fixed for the run.

To check coverage for a track, call `predict_pos_cov` and pass its ENU position to [`coverage`](#eq-04-038) only if the status is `PlanStatus::OK`. For a track hidden from the policy layer the host returns `NO_TRACK` and NaN position components. For a visible live track the prediction itself can throw a [domain error](#445-domains-and-singularities) because it evaluates [EQ-04-009](#eq-04-009) and [EQ-04-031](#eq-04-031) before any coverage test.

**For simulator code.** [geo_internal.hpp](../../src/core/geo/geo_internal.hpp) declares the remaining functions. During scenario resolution, `make_site` takes `Lla`, face azimuth and tilt, with angles in radians and height in meters. It stores the site coordinates, ECEF position, both rotations, face angles and $`R_G`$. Then `make_geo_config` adds the Earth and line-of-sight variants, the effective radius factor, both scan limits and their tolerance, and the longest dwell length in seconds, used for coverage tests not tied to one look.

**Errors.** A [`DomainError`](../../src/core/geo/errors.hpp) that escapes a [guarded plug-in call](08_resource_management.md#86b-errors) or reaches the run boundary stops the run with `E-NUM` (`ABORT_NUMERIC`). The exception carries only the rule. The error report adds the required condition and the time in µs. For a guarded call the host reports source `PLUGIN` and the call time. The run boundary uses the current engine time, −1 before the first instant and the run end time during the run-end stage.

Plug-in factories run outside the guard. A geometry error that escapes a factory during the [startup check](08_resource_management.md#865-determinism-registration-and-versions) ends startup with `E-RES SELF_CHECK`. If the factory throws the same error during run construction, the run stops with `E-RES PLUGIN_META`.

## 4.5 Field of view and coverage (MDL-GEO-FOV-v1)

Coverage determines whether an ENU position meets the radar's scan, timing and visibility limits. The sensor requires it of every target that contributes an echo to a *range bin*, one of the distance intervals used for [range measurement](06_radar_sensor_model.md#mdl-rad-range-v1). The commanded direction, range gate and detection threshold play no part in the coverage decision.

### 4.5.1 Angular field of view

The antenna can point its beam within a rectangle in bearing and elevation. [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 1-4 and 4-1, place targets within ±60° in bearing [P]. The report treats the two scan axes separately on p. 2-7 and plots the response over ±60° in figs. 2.1–2.2 and 2.4 [P].

<a id="eq-04-036"></a>
**EQ-04-036 Angular field-of-view test** [P] + [A] to keep both scan axes within the plotted angular span (ADR-0401)

```math
F(B,E)=
\bigl[|B|\le B_{\max}+\varepsilon_a\bigr]\ \land\
\bigl[|E-e_b|\le\bar E_{\max}+\varepsilon_a\bigr].
```

The function `fov_angle_inside` tests the supplied angles without wrapping them. Both limits $`B_{\max}`$ and $`\bar E_{\max}`$ are 60° converted by [EQ-04-012](#eq-04-012). The 15° tilt $`e_b`$ therefore gives a nominal elevation interval of **−45° through 75°**, including both endpoints.

Add the fixed tolerance $`\varepsilon_a=10^{-9}`$ rad to each limit [A] to admit nominal boundary values after conversion. Its label `geo.fov.eps_rad` denotes an internal constant. For example, `deg_to_rad(75) - deg_to_rad(15)` gives `1.0471975511965979` in binary64, slightly above `deg_to_rad(60)` at `1.0471975511965976` [D].

**Commanded direction.** [Pointing](../../src/control/rrm/pointing.cpp) limits the beam command to the same field one axis at a time. It tests bearing with elevation set to $`e_b`$ and elevation with bearing set to zero, so each call decides one axis. Keep a passing axis unchanged. For a failing bearing use `copysign(B_max, B)` and for a failing elevation use `e_b + copysign(Eb_max, E - e_b)`. Range and range rate stay as predicted (EQ-08-011). A command that reaches the sensor outside [EQ-04-036](#eq-04-036) stops the run with `E-RES` (`SENSOR_CMD`).

### 4.5.2 Range window

A dwell transmits one pulse of duration $`\tau_e`$. At slant range $`r`$ the echo starts at $`2r/c`$ and ends at $`2r/c+\tau_e`$, measured from dwell start. Here $`c=299{,}792{,}458`$ m/s is the [speed of light](00_document_guide.md#08a-inf-const-v1-physical-constants).
To keep the full echo in one dwell [A], the **receive window** admits a range only if the echo arrives after transmission has finished and fits in the time left. Arrival exactly at the end of transmission and completion exactly at dwell end are allowed (ADR-0021, ADR-9014).
PHAROS drops an echo that extends into a later dwell. It does not simulate its appearance there at an ambiguous range (second-time-around echo, PRM-405).

<a id="eq-04-037"></a>
**EQ-04-037 Range window, timing from [Richards (2014)](C_references.md#richards2014fundamentals), secs. 3.1.1 and 3.1.3, eq. (3.9)** [D]

```math
\begin{aligned}
R_{\min}&=(c\tau_e)\,0.5,\qquad R_{\max}=(c(t_d-\tau_e))\,0.5,\\
W(r;\tau_e,m_r)&=\bigl[R_{\min}+m_r\le r\le R_{\max}-m_r\bigr].
\end{aligned}
```

For the dwell length $`t_d`$ in seconds, divide the applicable [duration in µs](06_radar_sensor_model.md#mdl-rad-dwell-v1) by `1e6`. For an actual look use the length of its dwells, $`t_{d,J}`$. For *potential coverage*, a test not tied to one look, use the longest dwell, $`t_{\max}`$. Under `BLAIR`, `radar.dwell_time_us` supplies both values. The function `range_window_m` returns the bounds before applying the margin. Subtract the pulse duration before multiplying by $`c`$ and multiply by 0.5 last. Move both bounds inward by the caller's margin $`m_r`$ in meters. Use no tolerance in either comparison.

**Empty window.** The function returns the bounds even if they are reversed. A nonempty interval requires $`R_{\min}+m_r\le R_{\max}-m_r`$, or $`t_d\ge 2\tau_e+4m_r/c`$ in real arithmetic [D]. The run uses $`m_r=0`$ and a 93.6 µs pulse. The range allowance `radar.dwell_margin_m` enters only [dwell selection](06_radar_sensor_model.md#eq-06-092). The shortest dwell must therefore last at least 187.2 µs, or 188 whole microseconds. The [configuration check](10_scenarios.md#1015-resolution-stages) rejects durations outside 1 to 1,000,000 µs in stage S1 (`E-CFG CFG_RANGE`) and durations from 1 through 187 µs in stage S2 (`E-CFG CFG_CROSS_KEY`, [rule X29](10_scenarios.md#1052a-cross-key-rules-cfg_cross_key-s2)).
For example, at 150 µs with this pulse, the latest allowed echo start is 56.4 µs, before transmission ends. No range passes [D].

**Reference windows.** A configured run uses [waveform 8](06_radar_sensor_model.md#mdl-rad-waveform-v1) (ADR-0018). The table gives the range bounds for all eight pulse lengths at the default shortest dwell of 1,000 µs and zero margin [D]. Pulse lengths and the reference dwell are from [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and 2-3 and table 2.2 [P].

| Waveform | Pulse (µs) | $`R_{\min}`$ (m) | $`R_{\max}`$ (m) |
|---|---|---|---|
| 1 | 1.35 | 202.3599 | 149,693.8691 |
| 2 | 2.25 | 337.2665 | 149,558.9625 |
| 3 | 4.05 | 607.0797 | 149,289.1493 |
| 4 | 5.85 | 876.8929 | 149,019.3361 |
| 5 | 11.70 | 1,753.7859 | 148,142.4431 |
| 6 | 23.40 | 3,507.5718 | 146,388.6572 |
| 7 | 46.8 | 7,015.1435 | 142,881.0855 |
| 8 | 93.6 | 14,030.2870 | 135,865.9420 |

With waveform 8 the other default lengths, 1.5 and 2 ms, extend the upper bound to 210,814.0565 and 285,762.1710 m, respectively [D]. The lower bound stays the same.

Using $`3\times10^8`$ m/s in place of $`c`$ would give a waveform 8 minimum of 14,040 m [D]. All built-in callers of `coverage` use zero margin. The track manager's margin, `track_mgmt.coverage_range_margin_m`, is an internal constant.

### 4.5.3 Coverage test and callers

The function `coverage(cfg, p_enu_m, tau_e_s, margin_m)` returns a Boolean and the reason for the **first failure**. For finite physical inputs, all four conditions must hold.

<a id="eq-04-038"></a>
**EQ-04-038 Coverage** [D]

```math
C(\mathbf p;\tau_e,m_r)=
[r\ge 1\,\mathrm{m}]\land F(B,E)\land W(r;\tau_e,m_r)\land L(\mathbf p).
```

Here $`F`$, $`W`$ and $`L`$ are the [angular test](#eq-04-036), [receive window](#eq-04-037) and [line-of-sight test](#eq-04-030). The site, scan limits, dwell length and visibility settings come from `cfg`. Use the following evaluation order, including the early return before the angle conversion.

```text
coverage(cfg, p, tau, margin)
    (x, y, z) = p
    if sqrt((x*x + y*y) + z*z) < 1 then return (false, RANGE_WINDOW)
    (r, B, E) = enu_to_rbe(cfg.site, p)
    if !fov_angle_inside(cfg, B, E) then return (false, FOV_ANGLE)
    (lo, hi) = range_window_m(cfg, tau)
    if r < lo + margin or r > hi - margin then return (false, RANGE_WINDOW)
    if !los_visible(cfg, p) then return (false, EARTH_BLOCK)
    return (true, NONE)
```

For example, with the default site, waveform 8 and a 1 ms dwell, a point at 140 km, bearing 70° and elevation 5° fails both angle and range. The result is `FOV_ANGLE`. At the same range with bearing 0° and elevation −1° the point is below the sphere, but `RANGE_WINDOW` takes precedence over `EARTH_BLOCK` [D].

**Callers.** Each time below identifies the position tested, even if processing occurs later. The sensor uses the pulse duration of the dwell waveform. Other callers use the configured waveform.
The sensor, the evaluator checking neighbors and the dwell recorder use the window of the look. All other full coverage tests below use the longest dwell, including those for external cues and predicted exits. Trial cue directions skip the window test.

The evaluator scores a target using its *primary track*. *Exposure* starts when the evaluator admits the target for scoring.

| Caller | Time | Position tested | Effect of failure |
|---|---|---|---|
| [Sensor](../../src/world/radar/radar_sensor.cpp) | Each dwell start, in ascending target ID order | Truth of live targets selected by the [echo model](06_radar_sensor_model.md#mdl-rad-multitgt-v1), except a valid range outside the [range gate](06_radar_sensor_model.md#mdl-rad-range-v1) | Skip the target. Only a covered target in the range gate contributes an echo. |
| [Cue eligibility](../../src/world/target/cue.cpp) | Multiples of 50,000 µs at or after spawn and before stop | True position | Continue to the next grid time. A cue requires coverage and a range at or below the cue range $`R_{\mathrm{cue}}`$. |
| [Trial cue direction](../../src/world/target/cue.cpp) | At cue time | Trial angles and rounded range | Test only the angles and line of sight. Reject a failing pair. |
| [Explicit spawn](../../src/world/scenario/s3_checks.cpp) | Exact spawn time | Initial position | Report `E-CFG` or, if `spawn_outside_ok` is true, `W-SPAWNOUT` (`SCN_SPAWN_COVERAGE`). |
| [Group generation](../../src/world/scenario/generator.cpp) | Each candidate's spawn time | Candidate's initial position | Reject the attempt. A covered candidate must also meet the minimum elevation. |
| [Scenario checks](../../src/world/scenario/truth_grid.cpp) | Same grid as cue eligibility (internal constant `scenario.check_grid_us`) | Sampled truth | Skip separation checks involving the sample. An explicit target without `GROUP` origin needs at least one covered sample ([CH05 5.10](05_target_models.md#510-domain-and-error-rules)). |
| [Track manager](../../src/control/trackmgmt/track_manager.cpp) | End of a confirmed track's own look | Combined mean position predicted to look end | Return `COVERAGE_EXIT` before the selected deletion rule and covariance check. A tentative track follows the initiation or confirmation step instead. |
| [Track management tick](../../src/control/trackmgmt/deletion.hpp) | Every 50,000 µs starting at 50,000 µs, skipping a track whose look is running | Combined mean predicted to the tick, including for a tentative track | End the track with `COVERAGE_EXIT`. For a tentative track this is the only tick deletion check. |
| [Track termination record](../../src/control/trackmgmt/track_manager.cpp) | At termination for `COVERAGE_EXIT` | Recomputed prediction at that time | Record the coverage reason. Leave the predicted range, bearing and elevation empty if the predicted range is below 1 m. |
| [Evaluator at cue](../../src/eval/evaluator.cpp) | Cue timestamp | Live truth of the cued target | Record cue time, warn `W-CUEOUTCOV` and skip entry. Covered truth can open the scoring interval. |
| [Evaluator on the grid](../../src/eval/evaluator.cpp) | Every 50,000 µs from zero, before run end | Live truth while exposure has not ended | Before entry, wait. After entry, process the grid decision and end exposure at the first later uncovered tick. |
| [Evaluator checking neighbors](../../src/eval/evaluator.cpp) | First dwell start of a look for a track | Other live targets within 775 m of the commanded range ([metric 88](11_evaluation_metrics.md#crowded-looks)) | Exclude the neighbor before comparing its bearing and elevation with the command. |
| [Evaluator at a scoring decision](../../src/eval/judge.cpp) | Grid time or applicable event | Truth of the target being scored | With a primary track, end scoring without a failure (*censoring*, reason `COVERAGE`). Without one, decide when exposure ends. |
| [Truth recorder](../../src/app/world_records.cpp) | Each evaluation tick, before evaluation | Each live target's ENU state | Write false in `truth.csv` column `in_cov`. Leave `range_m`, `b_rad` and `e_rad` empty if the range is below 1 m. |
| [Dwell recorder](../../src/app/world_records.cpp) | Dwell start, reconstructed at look close | Bound target missing from that dwell's contributor rows, if alive | Map the failed test to `truth_gate_reason` in `dwells.csv`. Passing coverage here gives `RANGE_GATE`. |

[CH05 5.9.2](05_target_models.md#mdl-tgt-cue-v1) defines the cue range $`R_{\mathrm{cue}}`$ and the trial directions. [CH10 10.4.2](10_scenarios.md#1042-acceptance-checks-and-redraws-eq-10-015) gives the acceptance rules for generated targets.

The [model guide](../model_guide.md#39-what-the-evaluator-records) lists the scoring instants ([CH11](11_evaluation_metrics.md)). At each, the evaluator checks coverage before testing the position error. A predicted track exit does not establish that the target has left coverage.

**Reason codes.** The [record codes](../../src/core/records/codes.hpp) for coverage and dwell gates differ, so map failures by token. The coverage codes also apply to the corresponding exposure-exit tokens. Code 0 means that no test failed.

| Token | Meaning | `CoverageReason` and coverage records | Dwell gate reason |
|---|---|---|---|
| `NOT_ALIVE` | Target outside its lifetime | — | 1 |
| `FOV_ANGLE` | Outside the angular field | 1 | 2 |
| `RANGE_WINDOW` | Outside the receive window or closer than 1 m | 2 | 4 |
| `EARTH_BLOCK` | Blocked by Earth | 3 | 3 |
| `RANGE_GATE` | In coverage but outside the look's range gate | — | 5 |

The function `coverage_reason_token` returns `NONE` for code 0 and an empty string for an unknown coverage code.

An in-gate contributor has an empty reason cell. If the target bound to the look's track is missing from the dwell's contributors, check its lifetime first. The binding still counts when this look ends the track. If the target is alive, apply the dwell recorder rule above and populate range, angles and range rate only when the squared ENU range is at least 1 m².

### 4.5.5 Relation to elevation ranges in the source

The target envelopes reported by [Blair and Watson (1996)](C_references.md#blair1996tr) differ between p. 1-4 (20–100 km, 2°–30°) and p. 4-1 (20–120 km, 2°–80°) [P]. [Blair et al. (1998)](C_references.md#blair1998benchmark), pp. 1099 and 1107, give 2°–80° with the two different range intervals [P].

PHAROS uses the [scan limits](#eq-04-036) and [receive window](#eq-04-037) for coverage. Either reported elevation envelope would exclude T1 at the [start of the flat benchmark](05_target_models.md#538-differences-from-the-source) [D].

For example, [TV-GEO-021](#tv-geo-021) compares the two Earth models at T1's altitude of 1,260 m. The flat calculation uses 80 km of horizontal distance and gives an elevation of 0.90°. The curved calculation uses 80 km of slant range and gives 0.54°. Both are below 2° [D].

A point with a clear path can still fail the lower scan limit. For example, at an equatorial site 1,000 m high, take a point 1,000 m away at bearing 0° and elevation −60°. Its sphere height is about 134 m and it has line of sight. The pulse of waveform 1 admits this range, but coverage returns `FOV_ANGLE` [D].

<a id="mdl-geo-fov-v1"></a>
### MDL-GEO-FOV-v1 Field of view and range window

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `geo.fov.b_max_deg` | $`B_{\max}`$ | Bearing limit on either side of the face | deg | `float64` | 60.0 | 60.0 (fixed) | [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 1-4 and 4-1 | [P] | `REFERENCE` |
| `geo.fov.eb_max_deg` | $`\bar E_{\max}`$ | Elevation offset limit about the tilt | deg | `float64` | 60.0 | 60.0 (fixed) | Match the plotted scan span in [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-7 and figs. 2.1–2.2 and 2.4 (ADR-0401) | [A] | `REFERENCE` |

**Record of MDL-GEO-FOV-v1** ([registry](../../registry/geo.toml))

| Field | Specification |
|---|---|
| Variants | `BROADSIDE60` (default, only variant) combines the rectangular angular field with the range and visibility tests. |
| Domain and errors | [Command outside the field](#451-angular-field-of-view) (`E-RES`, `SENSOR_CMD`), [dwell outside the schema range or too short for a full echo](#452-range-window) (`E-CFG`, `CFG_RANGE` or `CFG_CROSS_KEY`) and [near-site rejection](#eq-04-038) (`RANGE_WINDOW`). |
| Numerical method | [EQ-04-009](#eq-04-009) uses INF-NUM-v1 N12 to wrap the bearing. |
| Deviations | PRM-402 separates coverage from the target envelopes. PRM-403 requires a full echo. PRM-405 omits echoes from earlier dwells. PRM-407 excludes side lobes from outside the field. PRM-603 retains published bin widths while the window uses the exact speed of light. PRM-626 cuts off the signal abruptly at the field boundary. |
| Code | [geo.hpp](../../include/pharos/geo.hpp), [geo_internal.hpp](../../src/core/geo/geo_internal.hpp), [coverage.cpp](../../src/core/geo/coverage.cpp) |
| Tests | [TV-GEO-013](#tv-geo-013), [TV-GEO-014](#tv-geo-014), [TV-GEO-023](#tv-geo-023) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 1-4, 2-1, 2-3, 2-7 and 4-1, table 2.2. [Blair et al. (1998)](C_references.md#blair1998benchmark), pp. 1099 and 1107. [Richards (2014)](C_references.md#richards2014fundamentals), secs. 3.1.1 and 3.1.3, eq. (3.9). |

### 4.5.6 Requirements

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-geo-014"></a>REQ-GEO-014 | The angular test shall use [EQ-04-036](#eq-04-036) and include the boundaries. | All 12 cases agree at the four edges and `1e-6` rad to either side. | [test_los_fov.cpp](../../tests/unit/geo/test_los_fov.cpp) `[TST-GEO-014]` |
| <a id="req-geo-015"></a>REQ-GEO-015 | Coverage shall require the range window in [EQ-04-037](#eq-04-037). | For each of eight pulses at bearing 0°, elevation 15° and `NONE`, test 1 mm below and above each bound. In increasing range order the decisions are outside, inside, inside, outside. | [test_los_fov.cpp](../../tests/unit/geo/test_los_fov.cpp) `[TST-GEO-015]` |
| <a id="req-geo-016"></a>REQ-GEO-016 | The sensor, evaluator and track manager shall use the same function for [EQ-04-038](#eq-04-038). | One implementation. Exact decisions and reasons for the 12 cases of [TV-GEO-023](#tv-geo-023). | [test_los_fov.cpp](../../tests/unit/geo/test_los_fov.cpp) `[geo][fov][tv]` checks coverage. [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor]` compares decisions and reasons at five positions for waveforms 1 and 8. [test_basic.cpp](../../tests/unit/tracker/test_basic.cpp) `[TV-TRK-020]` checks nine predicted positions. The three callers together are not tested in the public suite. |

## 4.6 Earth rotation and time

### 4.6.1 Site-fixed ENU and time-independent transforms

Both ECEF and site ENU measure motion relative to Earth. The rotation in [EQ-04-005](#eq-04-005) and the translation in [EQ-04-006](#eq-04-006) stay constant throughout a run, so the transforms need no time argument [D].

### 4.6.5 Omitted effects

PHAROS treats the Earth-fixed frame as inertial [A] to express motion and observations in the same fixed axes (ADR-0501). There is no Coriolis term or correction for Earth rotation during propagation. Heights use the reference surfaces in [4.2.1](#421-variants-and-truth-coordinate-rules) without a geoid or terrain correction. See the [model guide](../model_guide.md#what-is-modeled-simplified-and-not-modeled) for the scope of the propagation model.

For example, a point on the equator at zero height rotating at $`7.292115\times10^{-5}`$ rad/s would move about 0.465 m in the shortest default dwell of 1 ms [D]. This is the displacement of the site in an inertial frame.

## 4.7 Domains and test vectors

### 4.7.1 Domain summary

Use the [function domains](#445-domains-and-singularities) to distinguish a numerical error from a negative decision. In particular, coverage can reject a near-site point before angle conversion, and [reversed range bounds](#452-range-window) reject every finite range. With the [flat Earth pairing](#431-variants), `NONE` bypasses only the last test in [EQ-04-038](#eq-04-038).

### 4.7.2 Test vectors

Each ID links to the vector's inputs and expected outputs. For omitted settings, the [geometry binding](../../tests/harness/bindings/bind_geo.cpp) uses site latitude and longitude 0°, height 0 m, face azimuth 0°, tilt 15°, a 1,000 µs dwell, `CURVED-SPHERE`, `SPHERICAL` line of sight and a refractive-index gradient of $`-3.9\times10^{-8}`$ m⁻¹. [TV-GEO-011](#tv-geo-011) and [TV-GEO-012](#tv-geo-012) compare both line-of-sight models for the sphere.

The last column identifies the [test runner](../../tests/unit/tv/test_tv_vectors.cpp), [acceptance tags](../../tests/unit/tv/tv_test_util.hpp) and separate unit checks. Tolerances are absolute unless marked relative. The [comparator](../../tests/harness/tv/compare.cpp) rejects nonfinite values and accepts errors up to and including the limit. For a relative tolerance, multiply the tolerance by the absolute expected value. Exact comparison accepts either sign of zero.

For the central differences in [TV-GEO-006](#tv-geo-006) and [TV-GEO-009](#tv-geo-009), the *difference ratio* is the largest absolute entry error divided by the largest absolute analytic entry. The unit checks compare entries individually.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-geo-001"></a>[TV-GEO-001](../../tests/vectors/TV-GEO-001.toml) | LLA to ECEF at seven points | `1e-6` m | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-002]` |
| <a id="tv-geo-002"></a>[TV-GEO-002](../../tests/vectors/TV-GEO-002.toml) | ECEF to LLA at six points and the core exception | `1e-9` deg, `1e-6` m, exact rule | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-003]` |
| <a id="tv-geo-003"></a>[TV-GEO-003](../../tests/vectors/TV-GEO-003.toml) | Site ECEF and translated ENU coordinates. The unit test checks velocity rotations. | `1e-6` m. The unit test uses `1e-9` m/s per component, `1e-12` m/s on return. | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-004]`. [test_frames.cpp](../../tests/unit/geo/test_frames.cpp) `[geo][frames][tv][TST-GEO-004]` |
| <a id="tv-geo-004"></a>[TV-GEO-004](../../tests/vectors/TV-GEO-004.toml) | ENU to `Rbe`, reverse positions where supplied, signed-zero input at zenith and `GEO_R_MIN` | `1e-6` m, `1e-12` rad, exact rule | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-005]` |
| <a id="tv-geo-005"></a>[TV-GEO-005](../../tests/vectors/TV-GEO-005.toml) | BE to `Uvw` and recovered angles. The unit test compares the FACE and BE paths and checks the off-normal angle. | `1e-12` for cosines, `1e-12` rad. The unit test uses `1e-12` for cosines, `1e-6` deg for angle. | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]`. [test_frames.cpp](../../tests/unit/geo/test_frames.cpp) `[geo][frames][tv]` |
| <a id="tv-geo-006"></a>[TV-GEO-006](../../tests/vectors/TV-GEO-006.toml) | [EQ-04-031](#eq-04-031), central differences with step 1 m and `GEO_ZENITH` | Relative `1e-10`, difference ratio `1e-6`, exact rule. Unit check per entry of the central difference, relative `1e-6` or absolute `1e-15` for zero entries of [EQ-04-031](#eq-04-031). | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]`. [test_uv_jacobians.cpp](../../tests/unit/geo/test_uv_jacobians.cpp) `[geo][jacobian][tv]` |
| <a id="tv-geo-007"></a>[TV-GEO-007](../../tests/vectors/TV-GEO-007.toml) | [EQ-04-032](#eq-04-032) for two measurement triples. The unit test checks $`\mathbf J\mathbf H_p`$ against the identity. | Relative `1e-10`. The unit test uses `1e-12` per entry. | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]`. [test_uv_jacobians.cpp](../../tests/unit/geo/test_uv_jacobians.cpp) `[geo][jacobian][tv]` |
| <a id="tv-geo-008"></a>[TV-GEO-008](../../tests/vectors/TV-GEO-008.toml) | Range rate, central difference at ±1 ms and the vertical velocity component at zenith | Relative `1e-12` for rate, relative `1e-8` for difference, exact zenith rate | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]` |
| <a id="tv-geo-009"></a>[TV-GEO-009](../../tests/vectors/TV-GEO-009.toml) | [EQ-04-035](#eq-04-035) and central differences with step `1e-5` and wrapped bearing difference | Relative `1e-10`, difference ratio `1e-6`. Unit check per entry of the central difference, relative `1e-6`. | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]`. [test_uv_jacobians.cpp](../../tests/unit/geo/test_uv_jacobians.cpp) `[geo][jacobian][tv]` |
| <a id="tv-geo-010"></a>[TV-GEO-010](../../tests/vectors/TV-GEO-010.toml) | Three curvature radii and the ENU sphere center. The unit test checks the ECEF sphere center. | `1e-6` m for both | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]`. [test_earth.cpp](../../tests/unit/geo/test_earth.cpp) `[geo][earth][tv]` |
| <a id="tv-geo-011"></a>[TV-GEO-011](../../tests/vectors/TV-GEO-011.toml) | Sixteen visibility cases under `SPHERICAL` and `EFFECTIVE-EARTH`, with targets about 100 m of arc on either side of each horizon | Exact decisions | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-012]` |
| <a id="tv-geo-012"></a>[TV-GEO-012](../../tests/vectors/TV-GEO-012.toml) | Horizon arcs for both radii | `1e-3` m | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-012]` |
| <a id="tv-geo-013"></a>[TV-GEO-013](../../tests/vectors/TV-GEO-013.toml) | Twelve angular boundary cases | Exact decisions | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-014]` |
| <a id="tv-geo-014"></a>[TV-GEO-014](../../tests/vectors/TV-GEO-014.toml) | Both range bounds for all eight pulses | `1e-4` m | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-015]` |
| <a id="tv-geo-015"></a>[TV-GEO-015](../../tests/vectors/TV-GEO-015.toml) | Drop and height statistics in [4.2.5](#425-rationale-and-approximation-error) at azimuth steps of 5° and 15°, respectively, including north and south drops at 37° | `0.01` m | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]` |
| <a id="tv-geo-017"></a>[TV-GEO-017](../../tests/vectors/TV-GEO-017.toml) | Four azimuth wraps | Exact | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-005]` |
| <a id="tv-geo-018"></a>[TV-GEO-018](../../tests/vectors/TV-GEO-018.toml) | Five conversions from degrees to radians | Exact | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine][TST-GEO-007]` |
| <a id="tv-geo-020"></a>[TV-GEO-020](../../tests/vectors/TV-GEO-020.toml) | Blair angular offsets and off-boresight angle. The unit test compares 200,000 directions with their opposites. | `1e-9` deg. The unit test requires agreement within `1e-6` rad of $`\pi`$. | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]`. [test_frames.cpp](../../tests/unit/geo/test_frames.cpp) `[geo][frames][tv]` |
| <a id="tv-geo-021"></a>[TV-GEO-021](../../tests/vectors/TV-GEO-021.toml) | Flat and curved elevations in [4.5.5](#455-relation-to-elevation-ranges-in-the-source) and the curved arc found by 100 bisections over 70–80 km. The unit test also checks the curved arc. | `1e-6` deg, `1e-3` m. The unit test uses `5e-4` m. | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]`. [test_earth.cpp](../../tests/unit/geo/test_earth.cpp) `[geo][earth][tv]` |
| <a id="tv-geo-022"></a>[TV-GEO-022](../../tests/vectors/TV-GEO-022.toml) | Sphere height, central angle and local east and north components. The unit test checks the local basis on either side of the pole guard. | `1e-6` m, `1e-12` rad, `1e-12` for components. The unit test expects success or `GEO_BASIS_POLE`. | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]`. [test_earth.cpp](../../tests/unit/geo/test_earth.cpp) `[geo][earth][tv]` |
| <a id="tv-geo-023"></a>[TV-GEO-023](../../tests/vectors/TV-GEO-023.toml) | Eight coverage cases including overlapping failures and a submeter point, plus four margin cases. The unit test checks four reason codes and tokens, two invalid codes and three empty-window decisions. | Exact decisions, codes and tokens | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][GEO][engine]`. [test_los_fov.cpp](../../tests/unit/geo/test_los_fov.cpp) `[geo][fov][tv]` |

## 4.8 Open items

The list of open review questions has no public text.
