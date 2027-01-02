<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 06 Radar sensor model

Describes PHAROS v1.1.0.

## 6.1 Scope and principles

A radar *look* is the observation made for one job. Each look consists of one or more transmit-and-receive intervals, or *dwells*. In each dwell the sensor examines a *range gate*, an interval around the predicted range divided into *range bins*. For each bin the receiver has three *channels*. The sum signal determines detection, and two difference signals help estimate direction.

The sensor takes one command per dwell and returns the measurements at look end. It processes the look in six steps.

1. **Command.** Read the beam direction, range gate, dwell length, waveform and threshold. Use the [dwell start](#mdl-rad-dwelltiming-v1) as the observation time for target motion.
2. **Targets.** Among the live targets selected by the [echo model](#mdl-rad-multitgt-v1), keep those in [coverage](04_coordinates_earth.md#eq-04-038) and in the [range gate](#mdl-rad-range-v1) at that instant. Assign each to one range bin.
3. **Echo strength.** Apply the [radar equation](#mdl-rad-link-v1) to the target's reflecting area. Account for the [antenna pattern](#mdl-rad-pattern-v1), [scan loss](#mdl-rad-scanloss-v1) and [Doppler mismatch](#mdl-rad-doppler-v1).
4. **Channel samples.** Within each bin, add the [complex echoes](#652-channel-samples) of all [contributors](#mdl-rad-multitgt-v1), then add receiver noise.
5. **Detection.** [Test the observed power](#mdl-rad-detect-v1) per bin, across the look or separately for each dwell. With [thermal false alarms](#mdl-rad-fa-v1) enabled, also sample detections in eligible empty bins.
6. **Measurement.** For each detection report [range](#mdl-rad-range-v1), [bearing and elevation](#mdl-rad-monopulse-v1), their uncertainties, observed power and a time tag.

### 6.1.1 Principles

The reference radar comes from [Blair and Watson (1996)](C_references.md#blair1996tr), sec. 2 [P]. The [model guide](../model_guide.md#what-is-modeled-simplified-and-not-modeled) describes the scope and simplifications.

A bin with a contributing target is *evaluated*: the sensor forms one complex sample per channel. When the look combines its dwells, a contribution in any dwell makes the sensor [evaluate that bin in every dwell](#653-random-number-use).

At `LOOK_END`, the sensor returns a [`LookReturn`](../../src/core/messages.hpp) with either combined measurements (noncoherent integration, `NCI`, the default) or separate measurements for each dwell (`BLAIR-OR`). It supplies simulated target data (*truth*) and detection origins separately in [`TruthSidecar`](../../src/world/radar/truth_sidecar.hpp). Section [6.13](#613-sensor-inputoutput-schemas-and-execution-procedure) gives the call sequence.

### 6.1.2 Model entries in this chapter

| Model | What it determines | Default | Section |
|---|---|---|---|
| [MDL-RAD-LINK-v1](#mdl-rad-link-v1) | Link signal-to-noise ratio (SNR) and voltage scale | `PUBLISHED` | [6.2](#62-radar-constants-and-link-budget-mdl-rad-link-v1-mdl-rad-stc-v1) |
| [MDL-RAD-STC-v1](#mdl-rad-stc-v1) | Short-range gain | `BLAIR` | [6.2](#62-radar-constants-and-link-budget-mdl-rad-link-v1-mdl-rad-stc-v1) |
| [MDL-RAD-WAVEFORM-v1](#mdl-rad-waveform-v1) | Pulse and bin dimensions | `BLAIR8` | [6.3](#63-waveforms-dwells-and-timing-mdl-rad-waveform-v1-mdl-rad-dwell-v1-mdl-rad-dwelltiming-v1) |
| [MDL-RAD-DWELL-v1](#mdl-rad-dwell-v1) | Look duration and spacing | `BY-RANGE` | [6.3](#63-waveforms-dwells-and-timing-mdl-rad-waveform-v1-mdl-rad-dwell-v1-mdl-rad-dwelltiming-v1) |
| [MDL-RAD-DWELLTIMING-v1](#mdl-rad-dwelltiming-v1) | Truth times and measurement tags | `SEQUENTIAL` | [6.3](#63-waveforms-dwells-and-timing-mdl-rad-waveform-v1-mdl-rad-dwell-v1-mdl-rad-dwelltiming-v1) |
| [MDL-RAD-PATTERN-v1](#mdl-rad-pattern-v1) | Voltage response, pointing loss and beamwidth | `BLAIR-PI` | [6.4](#64-antenna-pattern-mdl-rad-pattern-v1) |
| [MDL-RAD-SCANLOSS-v1](#mdl-rad-scanloss-v1) | Additional steering loss | `BLAIR` | [6.4a](#64a-scan-loss-mdl-rad-scanloss-v1) |
| [MDL-RAD-MONOPULSE-v1](#mdl-rad-monopulse-v1) | Channel samples and angle estimates | `BLAIR-CAL` | [6.5](#651-target-term), [6.8](#68-monopulse-angle-measurements-mdl-rad-monopulse-v1) |
| [MDL-RAD-RANGE-v1](#mdl-rad-range-v1) | Range gate, bins and range estimate | `GATE-RELATIVE` | [6.6](#66-range-gates-and-range-measurements-mdl-rad-range-v1) |
| [MDL-RAD-MULTITGT-v1](#mdl-rad-multitgt-v1) | Which echoes enter each bin and which target supplies the origin | `SUPERPOSE-ALL` | [6.6a](#66a-multiple-targets-within-the-beam-and-gate-mdl-rad-multitgt-v1) |
| [MDL-RAD-DOPPLER-v1](#mdl-rad-doppler-v1) | Response to range rate error | `MATCHED` | [6.6b](#66b-doppler-mdl-rad-doppler-v1) |
| [MDL-RAD-DETECT-v1](#mdl-rad-detect-v1) | Statistic and threshold | `BLAIR-IQ` | [6.7](#67-detection-mdl-rad-detect-v1-mdl-rad-fa-v1) |
| [MDL-RAD-FA-v1](#mdl-rad-fa-v1) | Sampled false alarms | `OFF` | [6.7](#67-detection-mdl-rad-detect-v1-mdl-rad-fa-v1) |
| [MDL-RAD-LOOKCOMB-v1](#mdl-rad-lookcomb-v1) | Decisions and measurements across dwells | `NCI` | [6.9](#69-combining-dwells-in-a-look-mdl-rad-lookcomb-v1) |
| [MDL-RAD-PDCALC-v1](#mdl-rad-pdcalc-v1) | Detection probability and required SNR | `EXACT` | [6.10](#610-analytical-detection-probability-mdl-rad-pdcalc-v1) |
| [MDL-RAD-ENERGY-v1](#mdl-rad-energy-v1) | Energy and beam time | `BLAIR` | [6.12](#612-energy-and-radar-time-mdl-rad-energy-v1) |

The [model bindings](../../src/app/bindings/model_bindings.cpp) give the tracker the same false-alarm and target echo settings, the resource manager the same dwell combination and the evaluator the same antenna pattern. [MDL-RAD-PDCALC-v1](#mdl-rad-pdcalc-v1) supplies an offline reference for detection probability.

### 6.1.3 Notation

| Symbol | Meaning | Unit |
|---|---|---|
| $`t_s`$, $`t_{d,J}`$ | First dwell start (`look_start_us`), duration of each dwell in look $`J`$ (also $`t_d`$) | µs |
| $`\tau_e`$, $`\tau_s`$ | Pulse and subpulse durations | s |
| $`\Delta r`$ | Bin spacing | m |
| $`k`$, $`i`$ | Dwell count, index from 0 through $`k-1`$ | — |
| $`t^{tr}_i`$ | Time at which dwell $`i`$ samples truth | µs |
| $`n`$ | Target ID | — |
| $`R_n,B_n,E_n`$ | True slant range, bearing and elevation in the [site frame](00_document_guide.md#09-time-and-coordinate-conventions) | m, rad, rad |
| $`\hat r,\hat B,\hat E`$ | Commanded gate center, bearing and elevation | m, rad, rad |
| $`e_b`$ | Face tilt above the horizontal | rad |
| $`\sigma,\bar\sigma`$ | Sampled and mean radar cross section (RCS) | m² |
| $`\bar\Re`$ | Mean link SNR at unit pattern gain | — |
| $`\Gamma`$ | Echo amplitude in units of the receiver noise standard deviation per component | — |
| $`c_s,c_d`$ | Voltage factors for scan loss and Doppler mismatch | — |
| $`\Sigma,\Delta_e,\Delta_b`$ | Sum, elevation-difference and bearing-difference voltage patterns | — |
| $`s,d_e,d_b`$ | Corresponding complex channel samples | — |
| $`j`$ | Range-bin number | — |
| $`\mathcal T_j`$ | Targets contributing to bin $`j`$ in a dwell | — |
| $`\Re`$ | Observed SNR including noise, one dwell | — |
| $`Z`$ | Sum of observed powers in a bin across dwells | — |
| $`\eta,\eta_k`$ | Threshold for one dwell and for a sum over $`k`$ dwells | — |
| $`P_{fa}`$ | Design false-alarm probability per bin decision | — |
| $`B_{rx}`$ | Receive-noise bandwidth ($`B_n`$ in the source) | Hz |

$`\sigma_r,\hat\sigma_b,\hat\sigma_e`$ are the standard deviations of the range, bearing and elevation measurements. SNR is a linear power ratio unless given in [dB](00_document_guide.md#08-units-and-numeric-notation).
Use binary64 for floating-point calculations. Follow the indicated grouping, multiplying successive factors from left to right. For example, evaluate $`R^4`$ in the link equation as `((R*R)*R)*R`.

## 6.2 Radar constants and link budget (MDL-RAD-LINK-v1, MDL-RAD-STC-v1)

<a id="mdl-rad-link-v1"></a>
### MDL-RAD-LINK-v1 Radar equation, post-compression SNR and $`K_0`$

The link budget sets the strength of one echo before the antenna pattern. The sensor uses the true range at each dwell start and the pulse duration of the commanded waveform. Three fields in a target's dwell record distinguish the stages.

| Field in `TruthRow` | What enters the value |
|---|---|
| `snr_mean_lin` | Mean RCS at $`t_s`$, even if the target first contributes later. The result $`\bar\Re`$ includes short-range gain. |
| `snr_inst_lin` | RCS sample for dwell $`i`$, with pattern, scan and Doppler factors. This is the target's own noiseless sum-channel power. |
| `obs_snr_lin` | Power after all echoes in the bin and receiver noise combine. Every contributor to the bin in that dwell gets the same value. |

**From received power to SNR.** The following source equation numbers refer to [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1–2-6.

<a id="eq-06-001"></a>
**EQ-06-001 Received power, source eq. (2.1)** [P]

```math
P_r=\frac{P_tG_tG_r\lambda^2 F_t^2 F_r^2\sigma_0}{(4\pi)^3 L_{tot}}\frac{G_{stc}(R)}{R^4}
```

Here $`P_r`$ and $`P_t`$ are received and peak transmit powers in watts. $`G_t,G_r`$ are the transmit and receive gains, $`F_t,F_r`$ the propagation factors, $`\lambda`$ the wavelength in meters and $`L_{tot}`$ the total loss factor. The target has RCS $`\sigma_0`$ in m² at range $`R`$ in meters. [Sensitivity time control](#mdl-rad-stc-v1) supplies the power gain $`G_{stc}`$.

<a id="eq-06-003"></a>
**EQ-06-003 Array gain, source eqs. (2.3)–(2.4)** [P]

```math
G=\frac{4\pi\varepsilon_A L_x L_y}{\lambda^2}=\pi\varepsilon_A N_xN_y
```

Aperture efficiency $`\varepsilon_A`$ scales the area of an array with side lengths $`L_x=N_x\lambda/2`$ and $`L_y=N_y\lambda/2`$. Each side has 55 elements at the reference settings. With efficiency 0.5, the gain is about 4751.66 [D].
The calculation uses `radar.gain_lin` for both gains, with the rounded value 4752 from table 2.1 as the default. Changing the element count alone leaves these gains unchanged.

<a id="eq-06-004"></a>
**EQ-06-004 Receiver noise power, source eq. (2.5)** [P]

```math
P_n=k_0 T_0 B_{rx} F_n
```

$`P_n`$ is in watts. $`k_0`$ is the benchmark value of Boltzmann's constant, $`T_0`$ the reference temperature and $`F_n`$ the linear noise figure.

<a id="eq-06-078"></a>
**EQ-06-078 Uncompressed SNR, source eq. (2.6)** [P]

```math
\Re^u=\frac{P_r}{P_n}=\frac{P_tG_tG_r\lambda^2 F_t^2 F_r^2\sigma_0}{(4\pi)^3 L_{tot} k_0 T_0 B_{rx} F_n}\frac{G_{stc}(R)}{R^4}
```

A pulse of duration $`\tau_e`$ carries a code of $`N_s`$ subpulses, each lasting $`\tau_s`$ seconds. Combining the subpulses in phase compresses the echo to $`\tau_s`$ and increases the SNR by a factor of $`N_s`$. This process is called *pulse compression*. Substituting $`B_{rx}=1/\tau_s`$ gives the post-compression SNR below.

<a id="eq-06-005"></a>
**EQ-06-005 Post-compression SNR, source eq. (2.7)** [P]

```math
\Re_{\mathrm{link}}=\frac{P_tG_tG_r\lambda^2 F_t^2 F_r^2\sigma_0}{(4\pi)^3 L_{tot}}\frac{N_s\tau_s}{k_0T_0F_n}\frac{G_{stc}(R)}{R^4}
```

Substitute the full pulse duration $`\tau_e=N_s\tau_s`$ and collect the radar constants in $`\Omega_0`$ (m²/s).

<a id="eq-06-006"></a>
**EQ-06-006 Link constant from linear inputs, source eqs. (2.7)–(2.8)** [D]

```math
\Omega_0=\frac{P_t G_t G_r\lambda^2 F_t^2 F_r^2}{(4\pi)^3 L_{tot} k_0 T_0 F_n}
```

**Choosing the constant.** With `PUBLISHED` and all seven inputs at their defaults (ADR-0002), use the [binary64 literal](../../src/core/constants.hpp) `0x1.7ccb513534a81p+85` for $`10^{25.76}`$ (257.6 dB). A call to `pow` with a binary64 exponent can round differently.
With `EXACT`, or if any of `pt_w`, `gain_lin`, `wavelength_m`, `prop_factor_lin`, `loss_tot_lin`, `t0_k` and `noise_figure_lin` under `radar` differs from its default, evaluate [EQ-06-006](#eq-06-006). For $`G=G_t=G_r`$, $`F=F_t=F_r`$ and the tabulated approximation $`f_{p3}=1984.4`$ to $`(4\pi)^3`$, perform one division after these products.

```math
\begin{aligned}
a&=((((P_t G)G)\lambda)\lambda)F F F F,\\
b&=(((f_{p3}L_{tot})k_0)T_0)F_n,\qquad \Omega_0=a/b.
\end{aligned}
```

At the reference inputs this gives `0x1.6e3c88bc28c07p+85` (257.4307 dB), 0.1693 dB below the published value [D]. For example, doubling only transmit power makes both variants use twice this calculated constant.

<a id="eq-06-007"></a>
**EQ-06-007 Mean link SNR, source eq. (2.8) for 1 m²** [P] + [D]

```math
\bar\Re=\Omega_0\tau_e\bar\sigma\frac{G_{stc}(R)}{R^4}
```

Linearity in $`\sigma_0`$ extends the reference case to the mean RCS $`\bar\sigma`$. Compute `((Omega0*tau_e)*mean_rcs)*gstc` and divide by `R*R*R*R`.

<a id="eq-06-008"></a><a id="eq-06-009"></a>
**EQ-06-008, EQ-06-009 Voltage scales, source eqs. (2.28) and (2.26)** [P]

```math
K_0=\sqrt{2\Omega_0},\qquad \Gamma=\frac{K_0\sqrt{\tau_e\sigma G_{stc}(R)}}{R^2}
```

Derive $`K_0`$ once from the run's $`\Omega_0`$. For each returning target use the dwell sample $`\sigma`$ in `(K0*sqrt((tau_e*sigma)*gstc))/(R*R)`. Half the squared amplitude equals the link SNR for that sample [D]. Zero RCS gives zero amplitude.
On the source's $`10\log_{10}K_0`$ scale (eq. (2.28)), `PUBLISHED` gives 130.3051 and `EXACT` gives 130.2205 [D]. The latter rounds to the printed 130.2. The default reproduces [table 2.2's SNRs](../validation.md#signal-strength-and-pointing) to their printed precision.
For example, [TV-RAD-017](#tv-rad-017) uses waveform 8, 100 km, a 1 m² mean RCS, [Swerling case 3](05_target_models.md#mdl-tgt-rcsfluct-v1) and $`P_{fa}=10^{-6}`$. At unit pattern gain the one-dwell detection probability is 0.900619 for `PUBLISHED` and 0.894231 for `EXACT` [D].

[`check_radar_config`](../../src/world/radar/config_check.cpp) checks the resolved settings before sensor construction. [CH00 0.7](00_document_guide.md#07-parameter-tables) explains the columns, inactive keys and when a change marks a run `REFERENCE_CHANGED` (ADR-9026).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar.pt_w` | $`P_t`$ | Peak transmit power | W | `float64` | 1000000.0 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.1 | [P] | `REFERENCE` |
| `radar.gain_lin` | $`G_t=G_r`$ | Broadside gain | — | `float64` | 4752.0 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.1, eq. (2.4) | [P] | `REFERENCE` |
| `radar.n_elem` | $`N_x=N_y`$ | Elements per side | — | `int64` | 55 | [1, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-2, eq. (2.22) | [P] | `REFERENCE` |
| `radar.wavelength_m` | $`\lambda`$ | Wavelength | m | `float64` | 0.075 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.1 | [P] | `REFERENCE` |
| `radar.prop_factor_lin` | $`F_t=F_r`$ | Propagation factor | — | `float64` | 1.0 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.1 | [P] | `REFERENCE` |
| `radar.loss_tot_lin` | $`L_{tot}`$ | Total loss factor | — | `float64` | 144.5 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.1 | [P] | `REFERENCE` |
| `radar.t0_k` | $`T_0`$ | Reference temperature | K | `float64` | 290.0 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.1 | [P] | `REFERENCE` |
| `radar.noise_figure_lin` | $`F_n`$ | Receiver noise figure | — | `float64` | 2.0 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.1 | [P] | `REFERENCE` |
| `radar.omega0_db` | $`\Omega_0`$ | Published value in dB for the record | dB | `float64` | 257.6 | 257.6 (fixed) | [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.8), p. 2-3 | [P] | `REFERENCE` |

The [internal constants](../../src/world/radar/radar_params.hpp) have no configuration keys.

| Constant | Symbol | Value | Source |
|---|---|---|---|
| `kApertureEffLin` | $`\varepsilon_A`$ | 0.5, for the derivation only | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-2 [P] |
| `kBoltzmannJpk` | $`k_0`$ | 1.38 × 10⁻²³ J/K | Table 2.1 [P] |
| `kFourPiCubedLin` | $`(4\pi)^3`$ | 1984.4 | Table 2.1 [P] |

**Record of MDL-RAD-LINK-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `PUBLISHED` (default) uses the literal at reference settings [P]. `EXACT` (experimental) always evaluates [EQ-06-006](#eq-06-006) [P] + [D]. |
| Domain and errors | The link assumes nonnegative RCS for targets in [coverage](04_coordinates_earth.md#eq-04-038). Run assembly reads `radar.omega0_db` only for `PUBLISHED`. The schema requires 257.6 for any explicit value (`E-CFG CFG_RANGE`). Under `EXACT` an explicit 257.6 is inactive and gives warning `CFG_INACTIVE_KEY`. |
| Deviations | PRM-601 uses the rounded dB constant (ADR-0006). PRM-602 keeps $`K_0`$ consistent with that choice. |
| Code | [link.cpp](../../src/world/radar/link.cpp) |
| Tests | [TV-RAD-001](#tv-rad-001), [TV-RAD-002](#tv-rad-002) |

<a id="mdl-rad-stc-v1"></a>
### MDL-RAD-STC-v1 Sensitivity-time-control gain

Sensitivity time control (STC) reduces echo power at short ranges. Both the mean SNR and the sampled voltage use the same power gain. Receiver noise stays fixed.

<a id="eq-06-002"></a>
**EQ-06-002 STC power gain, [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-2, eq. (2.2) for $`e=3`$** [P]

```math
G_{stc}(R)=\begin{cases}
1 & R\ge R_{stc}\ \text{or}\ e=0,\\
(R/R_{stc})^e & \text{otherwise}.
\end{cases}
```

$`R_{stc}`$ is the range where attenuation ends. A value of zero disables attenuation. Below that range, for positive $`e`$, divide once to get $`q=R/R_{stc}`$. Start at $`q`$ and multiply by $`q`$ another $`e-1`$ times. For fixed mean RCS and pulse duration, mean link SNR below $`R_{stc}`$ varies as $`R^{e-4}`$. At the defaults this gives $`1/R`$ below 30 km [D].

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar.stc.range_m` | $`R_{stc}`$ | End of short-range attenuation | m | `float64` | 30000.0 | [0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.2) | [P] | `REFERENCE` |
| `radar.stc.exponent` | $`e`$ | Power exponent | — | `int64` | 3 | [0, 8] | [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.2) | [P] | `REFERENCE` |

**Record of MDL-RAD-STC-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR` (default) applies the configured power law. |
| Domain and errors | Exponents outside 0 through 8 give `E-CFG CFG_RANGE`. |
| Code | [link.cpp](../../src/world/radar/link.cpp) |
| Tests | [TV-RAD-001](#tv-rad-001) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-001"></a>REQ-RAD-001 | The sensor shall compute mean dwell link SNR by [EQ-06-007](#eq-06-007) with the constant selected in [6.2](#62-radar-constants-and-link-budget-mdl-rad-link-v1-mdl-rad-stc-v1). | At 100 km and 1 m² with default inputs, `PUBLISHED` matches table 2.2 within 0.5 dB for waveforms 1–2 and 0.05 dB for 3–8. Both constants must match their specified bits. The `EXACT` value in dB agrees with 257.4307 within 0.0001 dB plus 0.00005 dB for rounding. | [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[TV-RAD-001]`, `[TV-RAD-002]` and `[REFERENCE]` for changed inputs. |
| <a id="req-rad-002"></a>REQ-RAD-002 | The sensor shall use [EQ-06-008](#eq-06-008) and [EQ-06-009](#eq-06-009) so that $`\Gamma^2/2`$ equals the link SNR for the same sample. | Relative error at most $`10^{-12}`$ on the test grid of eight ranges from 1 to 150 km, five RCS samples from 0.001 to 100 m², all eight waveforms and both link variants. | [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[REQ-RAD-002]`. |

## 6.3 Waveforms, dwells and timing (MDL-RAD-WAVEFORM-v1, MDL-RAD-DWELL-v1, MDL-RAD-DWELLTIMING-v1)

<a id="mdl-rad-waveform-v1"></a>
### MDL-RAD-WAVEFORM-v1 Eight Blair waveforms, derived values and the runtime waveform

The resource manager assigns waveform 8 to each job. It sends the sensor one `DwellCommand` per dwell for `TRACK`, `INIT` and `CONFIRM`. A `SEARCH` job occupies beam time without sending a sensor command.
The sensor accepts any of the eight waveform rows in `cmd.waveform`. The [command checks](#6131-boundary-types) require a common waveform for `NCI` so that all dwells use the same bin spacing and signal scale [A] (ADR-0049). Direct `BLAIR-OR` commands can select a different row for each dwell.

<a id="eq-06-010"></a>
**EQ-06-010 Pulse compression and bin spacing, [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-3** [P] + [D]

```math
\tau_s=\frac{\tau_e}{N_s},\qquad B_{rx}=\frac{1}{\tau_s},\qquad \Delta r=\tfrac12 c_{\rm tab}\,\tau_s
```

Divide the pulse duration in seconds by $`N_s`$ before taking the reciprocal for bandwidth in Hz. Read the bin spacing $`\Delta r`$ directly from the table. The spacing relation uses the rounded speed of light $`c_{\rm tab}=3\times10^8`$ m/s.

<a id="eq-06-011"></a>
**EQ-06-011 Standard deviation of uniform bin error** [D]

```math
\sigma_R=\frac{\Delta r}{\sqrt{12}}
```

This is the standard deviation in meters of an error uniform from $`-\Delta r/2`$ to $`\Delta r/2`$. Section [6.6](#66-range-gates-and-range-measurements-mdl-rad-range-v1) specifies which measurements use it.

**Waveform table.** The first five columns give source table 2.2 [P]. Both SNR columns use 100 km and 1 m². The calculated column uses `PUBLISHED` with default inputs [D].

| $`w`$ | $`\tau_e`$ (µs) | $`N_s`$ | $`\Delta r`$ (m) | Source $`\bar\Re_0`$ (dB) | Calculated (dB) |
|---|---|---|---|---|---|
| 1 | 1.35 | 9 | 22.5 | −1 | −1.0967 |
| 2 | 2.25 | 15 | 22.5 | 1 | 1.1218 |
| 3 | 4.05 | 27 | 22.5 | 3.7 | 3.6746 |
| 4 | 5.85 | 39 | 22.5 | 5.3 | 5.2716 |
| 5 | 11.70 | 78 | 22.5 | 8.3 | 8.2819 |
| 6 | 23.40 | 156 | 22.5 | 11.3 | 11.2922 |
| 7 | 46.8 | 78 | 90 | 14.3 | 14.3025 |
| 8 | 93.6 | 156 | 90 | 17.3 | 17.3128 |

**Derived values** [D]. The energy column uses 1 MW peak power ([6.12](#612-energy-and-radar-time-mdl-rad-energy-v1)). [Section 4.5.2](04_coordinates_earth.md#452-range-window) gives the receive window for each waveform.

| $`w`$ | $`\tau_s`$ (ns) | $`B_{rx}`$ (MHz) | $`\sigma_R`$ (m) | Energy (J) |
|---|---|---|---|---|
| 1 | 150 | 6.6667 | 6.4952 | 1.35 |
| 2 | 150 | 6.6667 | 6.4952 | 2.25 |
| 3 | 150 | 6.6667 | 6.4952 | 4.05 |
| 4 | 150 | 6.6667 | 6.4952 | 5.85 |
| 5 | 150 | 6.6667 | 6.4952 | 11.70 |
| 6 | 150 | 6.6667 | 6.4952 | 23.40 |
| 7 | 600 | 1.6667 | 25.9808 | 46.80 |
| 8 | 600 | 1.6667 | 25.9808 | 93.60 |

Index the fixed table at $`w-1`$. The three configuration arrays must reproduce the pulse duration, subpulse count and bin spacing columns.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar.waveform.tau_e_s` | $`\tau_e`$ | Pulse duration | s | `array<float64>` | [1.35e-6, 2.25e-6, 4.05e-6, 5.85e-6, 1.17e-5, 2.34e-5, 4.68e-5, 9.36e-5] | Length 8 | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.2 | [P] | `REFERENCE` |
| `radar.waveform.n_sub` | $`N_s`$ | Subpulse count | — | `array<int64>` | `[9, 15, 27, 39, 78, 156, 78, 156]` | Length 8 | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.2 | [P] | `REFERENCE` |
| `radar.waveform.dr_m` | $`\Delta r`$ | Bin spacing | m | `array<float64>` | `[22.5, 22.5, 22.5, 22.5, 22.5, 22.5, 90.0, 90.0]` | Length 8 | [Blair and Watson (1996)](C_references.md#blair1996tr), table 2.2 | [P] | `REFERENCE` |
| `radar.waveform.id` | $`w`$ | Waveform for every job | — | `int64` | 8 | 8 (fixed) | One waveform keeps pulse energy fixed across jobs (ADR-0018) | [A] | `REFERENCE` |

**Record of MDL-RAD-WAVEFORM-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR8` (default) retains all rows for reference calculations. |
| Domain and errors | A configured ID other than 8, an array length other than 8 (stage S1) or an element numerically different from its default (stage S2) gives `E-CFG CFG_RANGE`. A commanded ID outside 1–8 or `NCI` commands that differ in any field other than the [dwell key](#6131-boundary-types) give `E-RES SENSOR_CMD`. |
| Deviations | PRM-603 preserves the two light-speed conventions. PRM-004 fixes the waveform across jobs. |
| Code | [waveform.cpp](../../src/world/radar/waveform.cpp) |
| Tests | [TV-RAD-001](#tv-rad-001), [TV-RAD-003](#tv-rad-003), [TV-RRM-019](#tv-rrm-019), [TV-SCN-016](#tv-scn-016) |

<a id="mdl-rad-dwell-v1"></a>
### MDL-RAD-DWELL-v1 Dwell length, set size and set spacing

A look corresponds to a dwell set in [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and 5-1 [P]. Each dwell sends one coded pulse, then listens for the echo. A more distant target needs more time for the round trip. Listening longer costs antenna time but adds no transmitted energy or gain to the [link equation](#eq-06-007).

**The radar chooses the dwell length.** A policy cannot set it. For a fair comparison, keep the waveform, dwell rule, search load, sensor and tracker the same for every policy. A campaign with `campaign.arm_role = "POLICY"` [refuses arms that differ in a setting outside the policy](10_scenarios.md#1086-execution-and-resumption). Through the [plug-in interface](08_resource_management.md#inf-pluginapi-v1), a policy can set a tracking look's release, deadline and dwell count. Its layers and permissions determine whether it can also choose the next job, retry or give up. Every dwell in job $`J`$ lasts $`t_{d,J}`$ µs.

**Selection.** Under `BY-RANGE` (default), the host predicts the track's ENU position at the later of the effective release and the current time. Let $`R`$ be the norm of that position in meters. For `TRACK`, `INIT` and `CONFIRM`, allow time for the full echo from $`R+M`$, then round up in steps of $`\Delta`$ from the shortest duration $`t_{\min}`$ and cap the result at $`t_{\max}`$ [A]. The [job rules](08_resource_management.md#eq-08-001) specify when to repeat this calculation.

<a id="eq-06-092"></a>
**EQ-06-092 Dwell length from predicted slant range** [D] from the [receive window](04_coordinates_earth.md#eq-04-037) and the common timing settings [A]

```math
\begin{aligned}
D(R)&=\left(\frac{2(R+M)}{c}+\tau_e\right)10^6,\\
t_{d,J}&=\begin{cases}
t_{\max} & R\ \text{nonfinite or } D(R)\ge t_{\max},\\
t_{\min} & D(R)\le t_{\min},\\
\min\!\left(t_{\max},\,t_{\min}+\Delta
\left\lceil\frac{D(R)-t_{\min}}{\Delta}\right\rceil\right) & \text{otherwise}.
\end{cases}
\end{aligned}
```

Use binary64 with $`c=299{,}792{,}458`$ m/s and $`\tau_e=93.6\times10^{-6}`$ s. Check for nonfinite range first. Compute the round trip in seconds, add the pulse duration, then convert to µs. Test the cap before converting a step count to an integer. If the last step would overshoot the cap, use the cap. With equal limits skip prediction. The `BLAIR` variant always uses `radar.dwell_time_us` for both limits.

With the defaults, the two transitions occur at $`R_1`$ and $`R_2`$, the upper receive limits for 1 and 1.5 ms minus the margin, respectively. The table rounds distances to the nearest meter [D].

| Predicted slant range | Duration per dwell | Farthest complete echo |
|---|---:|---:|
| $`R\le R_1`$ (about 130.866 km) | 1.0 ms | 135.866 km |
| $`R_1\lt R\le R_2`$ (through about 205.814 km) | 1.5 ms | 210.814 km |
| $`R\gt R_2`$ | 2.0 ms | 285.762 km |

At an exact transition the shorter dwell suffices. Use [EQ-06-092](#eq-06-092) with unrounded inputs for comparisons. The lower receive limit stays at 14.030 km. The sensor tests the **true** range at each dwell start against that look's window. It discards an echo that runs past dwell end. It does not place the echo at a false range in a later dwell (second-time-around echo, PRM-405).

**Choice of defaults.** The shortest dwell comes from the published benchmark [P]. The step, maximum and margin are engineering choices [A] shared by all policies.

- The 500 µs step adds about 75 km of reach. Above the minimum, rounding up costs less than one step per dwell. A target moving radially at 600 m/s crosses that distance in about 125 s [D], although prediction errors near a boundary can change the length on successive looks.
- At long range [received power](#eq-06-007) falls with the inverse fourth power of true range. The 2 ms maximum ends reception at about 285.8 km to bound the cost of distant looks. Detection near this limit depends on the target and dwell count. At 281 km, a 10 m² target gives detection probabilities of 0.232 with one dwell and 0.771 with five. At 5 m², five give 0.485 [D]. These [detection probabilities](#eq-06-064) assume one occupied bin, mean cross sections as stated, `SW3`, `NCI`, the `PUBLISHED` link constant, unit pattern gain, no other loss and false-alarm probability $`10^{-6}`$.
- The 5 km margin adds 33.36 µs before rounding [D]. At 132 km it moves the dwell from 1 to 1.5 ms. Allowing 775 m for the far half of the default range gate leaves about 4.2 km for outward motion and prediction error, or about 7 s at 600 m/s with no other error. These 7 s run from the time for which the range is predicted to the start of the last dwell, so they include waiting, switching and the earlier dwells of the look. Above 280.762 km the cap cuts into the margin. The sensor checks the gate separately, so a delayed look can still yield no detection.

`SEARCH` uses the shortest dwell and reserved blocks use its time grid. Neither generates echoes. For potential coverage outside a look, use the longest dwell ([CH04 4.5.3](04_coordinates_earth.md#eq-04-038)).

<a id="eq-06-012"></a>
**EQ-06-012 Look end time** [D]

```math
t_{end}=t_s+k\,t_{d,J}
```

Multiply the dwell count $`k`$ by the selected duration in integer microseconds, then add the first dwell start $`t_s`$. In formulas for a single look, $`t_d`$ denotes $`t_{d,J}`$.
PHAROS also uses $`t_d`$ as the pulse repetition interval within the look [A] ([receive window](04_coordinates_earth.md#eq-04-037), ADR-0021, ADR-9014).
The resource manager enforces $`T_{min}`$ between job starts on the same track by constraining release times ([EQ-08-002](08_resource_management.md#eq-08-002)). Zero disables this spacing constraint.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar.dwell_time_us` | $`t_{\min}`$ | Shortest dwell, or fixed length for `BLAIR` | µs | `int64` | 1000 | [1, 1000000] | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-1, p. 6-1 | [P] | `REFERENCE` |
| `radar.dwell_step_us` | $`\Delta`$ | Step from the shortest dwell (`BY-RANGE`) | µs | `int64` | 500 | [1, 1000000] | Range spacing above | [A] | `REFERENCE` |
| `radar.dwell_max_us` | $`t_{\max}`$ | Longest dwell (`BY-RANGE`) | µs | `int64` | 2000 | [1, 1000000] | Antenna time limit above | [A] | `REFERENCE` |
| `radar.dwell_margin_m` | $`M`$ | Extra range for reception (`BY-RANGE`) | m | `float64` | 5000.0 | [0, 100000] | Gate and motion allowance above | [A] | `REFERENCE` |
| `radar.max_dwells_per_look` | $`k_{max}`$ | Dwell limit per look | — | `int64` | 5 | [1, 5] | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-1, p. 5-1 | [P] | `REFERENCE` |
| `radar.min_set_interval_us` | $`T_{min}`$ | Minimum start spacing on one track | µs | `int64` | 100000 | [0, 2147483647] | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-1 and [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), p. 191 | [P] | `REFERENCE` |

**Record of MDL-RAD-DWELL-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `BY-RANGE` (default) uses [EQ-06-092](#eq-06-092). `BLAIR` uses one length, as in the [benchmark preset](../../presets/blair96_radar.toml). Both are `STANDARD`. |
| Domain and errors | A value outside the ranges above gives `E-CFG CFG_RANGE`. S2 reports `E-CFG CFG_CROSS_KEY` if the shortest dwell exceeds the longest under `BY-RANGE`, the shortest dwell cannot fit a [full echo](04_coordinates_earth.md#452-range-window), the dwell count of a used class, an active EDF band or an initialization look exceeds $`k_{max}`$, or an active EDF band period falls below $`T_{min}`$. The sensor rejects $`k`$ outside $`1,\ldots,k_{max}`$ at look start or in a command with `E-RES SENSOR_CMD`. |
| Deviations | PRM-604 applies the benchmark's single-target interval per track. |
| Code | Duration selection in [dwell_rule.hpp](../../src/core/dwell_rule.hpp) and look timing in [dwell.cpp](../../src/world/radar/dwell.cpp) |
| Tests | [TV-RAD-006](#tv-rad-006), [TST-RAD-004](#tst-rad-004) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-003"></a>REQ-RAD-003 | The sensor shall charge the resolved $`t_d`$ per dwell independently of waveform. | For a 1,000 µs dwell, $`t_{end}-t_s=1000k`$ µs exactly for $`k=1,\ldots,5`$. | [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[REQ-RAD-003]` checks the timing helper, which takes no waveform argument. |
| <a id="req-rad-004"></a>REQ-RAD-004 | Configuration validation shall reject a maximum dwell count outside 1–5. | `CFG_RANGE` for 0, 6 and 7. Accept 1 and 5. | [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-004]` checks `check_radar_config`. |
| <a id="req-rad-036"></a>REQ-RAD-036 | Under `BY-RANGE` the dwell length shall follow [EQ-06-092](#eq-06-092). `BLAIR` shall give $`t_{min}`$ at every range. | Exact durations at the last range of each step and at the next representable range, for the default settings and for other steps, limits and margins. | [test_dwell_rule.cpp](../../tests/unit/base/test_dwell_rule.cpp) `[dwell_rule]` |
| <a id="req-rad-037"></a>REQ-RAD-037 | The sensor shall use the receive window of the open look for echoes, false alarms and time tags, whatever the look before it. | A target outside the window of its look gives no echo and one inside gives its echo, for looks of different duration in succession. | [test_look_window.cpp](../../tests/unit/radar/test_look_window.cpp) `[look_window]` |

<a id="mdl-rad-dwelltiming-v1"></a>
### MDL-RAD-DWELLTIMING-v1 Truth-evaluation times and measurement timestamps

PHAROS samples each dwell separately so motion during a look can change the returning targets and their bins [A] (ADR-0009). [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and B-5, treat the dwells as simultaneous for target motion [P].

<a id="eq-06-013"></a>
**EQ-06-013 Truth time at the start of dwell $`i`$** [A] to retain the effect of dispatch time on target position

```math
t^{tr}_i=t_s+i\,t_d,\qquad 0\le i\lt k
```

<a id="eq-06-014"></a>
**EQ-06-014 Measurement time tag** [A] to date a combined return at the mean sampling time

```math
t_{meas}=\begin{cases}
t^{tr}_i & \text{BLAIR-OR, dwell }i,\\
\left\lfloor\displaystyle\frac{1}{k}\sum_{i=0}^{k-1} t^{tr}_i\right\rfloor & \text{NCI}.
\end{cases}
```

For `Detection.t_meas_us` under `NCI`, start the sum at zero. Add each start in increasing $`i`$, including dwells without a contributor to that bin. Divide the integer sum by $`k`$ once.
For example, with two dwells of 1001 µs starting at 10,000 and 11,001 µs, the sum is 21,001 µs. The tag is 10,500 µs [D].

**Record of MDL-RAD-DWELLTIMING-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `SEQUENTIAL` (default) advances by one dwell length per sample. |
| Domain and errors | For [EQ-06-012](#eq-06-012) through [EQ-06-014](#eq-06-014) use [checked time arithmetic](00_document_guide.md#09-time-and-coordinate-conventions). Each multiplication operand must lie in $`[0,2^{31})`$, each addend and sum in $`[0,2^{62})`$. A violation gives `E-RES TIME_OVERFLOW`. |
| Deviations | PRM-606 separates the dwell instants. PRM-607 queries truth at microsecond resolution. |
| Code | [timing.cpp](../../src/world/radar/timing.cpp) |
| Tests | [TV-RAD-006](#tv-rad-006) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-005"></a>REQ-RAD-005 | The sensor shall sample each dwell's target position at [EQ-06-013](#eq-06-013). | Exact integer µs for $`k=1,2,3,5`$ in the helper and all three truth rows in the sensor case. | [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[TV-RAD-006]` and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-021]`. |
| <a id="req-rad-006"></a>REQ-RAD-006 | The sensor shall tag every detection by [EQ-06-014](#eq-06-014). | Exact integer µs for three `BLAIR-OR` detections and a four-dwell `NCI` detection with 1,000 µs dwells at $`t_s+1500`$ µs. | [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-021]` and `[REQ-RAD-022]`. [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[TV-RAD-006]` checks the `NCI` helper. |

## 6.4 Antenna pattern (MDL-RAD-PATTERN-v1)

<a id="mdl-rad-pattern-v1"></a>
### MDL-RAD-PATTERN-v1 Sum/difference voltage patterns, pointing loss and beamwidth

The antenna pattern maps a target direction and the commanded beam direction to three real voltage ratios. The sum pattern sets the transmitted voltage and the received sum response. The two difference patterns let the receiver estimate angular offsets ([6.8](#68-monopulse-angle-measurements-mdl-rad-monopulse-v1)).
The reference array has 55 elements on each side at half-wavelength spacing. Four beams point slightly to either side of the commanded direction. Their angular displacement is the *squint*. Source equation numbers in [6.4](#64-antenna-pattern-mdl-rad-pattern-v1) refer to [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and 2-5–2-9 [P].

#### 6.4.1 Axis arguments

Broadside is the direction normal to the array face. For each axis $`a`$, let $`x_t^a`$ be the target angle and $`x_p^a`$ the pointing angle in radians from broadside. Superscripts $`b`$ and $`e`$ denote the bearing and elevation axes.

<a id="eq-06-015"></a>
**EQ-06-015 Separable axes, source eqs. (2.16)–(2.21)** [P]

```math
x_t^b=B,\quad x_p^b=\hat B,\qquad x_t^e=E-e_b,\quad x_p^e=\hat E-e_b
```

`BE-SEPARABLE` uses the target's bearing $`B`$ directly because it is already relative to the face azimuth. Subtract the face tilt $`e_b`$ from both elevations. [Section 6.4.7](#647-axis-arguments-for-uv-exact) gives the other axis convention.

#### 6.4.2 Axis voltage pattern

For one axis, omit the superscript and write $`V`$ for the voltage at target argument $`x_t`$ when the beam is steered to $`x_p`$. Each side of the array has $`N`$ elements, and $`c_N`$ normalizes the voltage. The two squinted beams below use the same function with different steering arguments.

<a id="eq-06-016"></a>
**EQ-06-016 Axis voltage, source eqs. (2.16)–(2.17)** [P]

```math
\begin{aligned}
V(x_t,x_p)&=\frac{\pi}{4c_N}\,A(\psi_2)B(\psi_1),\\
A(\psi)&=\frac{\sin(N\psi)}{N\sin\psi},\\
B(\psi)&=\frac{\sin(\psi+\pi/2)}{\psi+\pi/2}+\frac{\sin(\psi-\pi/2)}{\psi-\pi/2}.
\end{aligned}
```

<a id="eq-06-017"></a>
**EQ-06-017 Element argument, correction to source eqs. (2.18) and (2.20)** [P] + [D]

```math
\psi_1=\kappa\sin x_t,\qquad\kappa=\pi/4
```

<a id="eq-06-018"></a>
**EQ-06-018 Array argument, source eqs. (2.19) and (2.21)** [P]

```math
\psi_2=\frac{\pi}{2}(\sin x_t-\sin x_p)
```

$`A`$ is the uniform-array factor and $`B(\psi)`$ is the element factor. The element factor's denominators stay away from zero because $`\lvert\psi_1\rvert\le\pi/4`$. Compute the sine of $`x_t`$ once. If $`\lvert\psi_2\rvert<10^{-9}`$, set $`A=1`$ to avoid division at the removable singularity [A]. At $`N=55`$ the leading omitted term $`(N^2-1)\psi_2^2/6`$ is at most $`5.04\times10^{-16}`$ [D]. Multiply the prefactor by $`A`$, then by $`B`$.

<a id="eq-06-019"></a>
**EQ-06-019 Squint on axis $`a`$, source eqs. (2.33)–(2.34)** [P]

```math
\theta_{sq}^a=\frac{\theta_{sq0}}{\cos x_p^a}
```

Convert the broadside squint $`\theta_{sq0}`$ from degrees with [EQ-04-012](04_coordinates_earth.md#eq-04-012) before dividing by the cosine. At the default 0.9°, this gives about 15.708 mrad at broadside [D].

<a id="eq-06-020"></a>
**EQ-06-020 Axis sums and differences from the squinted beams** [D]

```math
V_a^\pm=V(x_t^a,x_p^a\pm\theta_{sq}^a),\qquad S_a=V_a^++V_a^-,\quad D_a=V_a^+-V_a^-
```

Before multiplying axes, apply the [normalization in 6.4.3](#643-normalization) to both factors.

<a id="eq-06-021"></a>
**EQ-06-021 Two-axis patterns, factored from source eqs. (2.29), (2.31) and (2.36)–(2.39)** [D]

```math
\Sigma=S_eS_b,\qquad \Delta_e=D_eS_b,\qquad \Delta_b=S_eD_b
```

Each of the four beam voltages is a product $`V_e^\pm V_b^\pm`$ before normalization. Adding all four gives $`(V_e^++V_e^-)(V_b^++V_b^-)`$. Reversing the signs of the two terms with negative elevation squint gives $`(V_e^+-V_e^-)(V_b^++V_b^-)`$. Thus a single noiseless echo with nonzero sum has $`\Delta_e/\Sigma=D_e/S_e`$. The bearing ratio follows by exchanging axes.

**Voltage derivative for `BLAIR-CAL`.** At fixed pointing, differentiate each squinted voltage with respect to $`x=x_t`$. Then add or subtract the two derivatives in the same order as [EQ-06-020](#eq-06-020).

<a id="eq-06-091"></a>
**EQ-06-091 Target-angle derivative** [D]

```math
\frac{\partial V}{\partial x}=\frac{\pi}{4c_N}\cos x\left[\frac{\pi}{2}A'(\psi_2)B(\psi_1)+A(\psi_2)\kappa B'(\psi_1)\right]
```

For $`B'(\psi)`$, add $`(u\cos u-\sin u)/(u\,u)`$ at $`u=\psi+\pi/2`$ and $`u=\psi-\pi/2`$, in that order. Evaluate the bracket in [EQ-06-091](#eq-06-091) first. Multiply the prefactor by $`\cos x`$, then by the bracket.

For $`A'`$, put $`\psi=\psi_2`$. The middle branch avoids cancellation near zero.

```math
\begin{aligned}
n_2&=N\,N,\qquad p_2=\psi\,\psi,\\
c_1&=-(n_2-1)/3,\\
c_3&=(n_2-1)(3n_2-7)/90,\\
c_5&=-(n_2-1)(3n_2 n_2-18n_2+31)/2520.
\end{aligned}
```

```math
A'(\psi)=\begin{cases}
0 & \lvert\psi\rvert<10^{-9},\\
\psi[c_1+p_2(c_3+p_2c_5)] & 10^{-9}\le\lvert\psi\rvert<10^{-4},\\
\dfrac{N\cos(N\psi)\sin\psi-\sin(N\psi)\cos\psi}{(N\sin\psi)\sin\psi} & \text{otherwise}.
\end{cases}
```

In the last branch compute `sp = sin(psi)` and divide by `(N*sp)*sp`. In the first branch the element derivative still contributes.

#### 6.4.3 Normalization

Evaluate the unscaled sum $`S_0=S_a(0,0)`$ at zero target and pointing angles, including both squints. Use the same scale on both axes and define $`\Sigma_0`$ as the resulting two-axis sum at broadside with perfect pointing.

<a id="eq-06-022"></a>
**EQ-06-022 Per-axis normalization and broadside reference** [D]

```math
\begin{aligned}
\mathrm{scale}&=\begin{cases}1&\text{PUBLISHED},\\S_0&\text{UNIT-BORESIGHT},\end{cases}\\
(S_a,D_a)&\leftarrow(S_a/\mathrm{scale},D_a/\mathrm{scale}),\qquad
\Sigma_0=(S_0/\mathrm{scale})^2.
\end{aligned}
```

The source describes $`c_N=1.43`$ as normalizing the broadside voltage to unity (p. 2-6) [P]. With the reference array this gives $`S_0\approx1.0072858429`$ and `PUBLISHED` gives $`\Sigma_0\approx1.0146247693`$. The resulting two-way power exceeds the unit-pattern link value by $`40\log_{10}\Sigma_0\approx0.2522`$ dB [D].
The validation setting `UNIT-BORESIGHT` divides each factor separately by $`S_0`$ so $`\Sigma_0=1`$. This is equivalent in exact arithmetic to using $`c_N=1.43 S_0\approx1.440419`$ [D]. Scaling cancels in noiseless ratios, relative losses and beamwidths.
For the `PUBLISHED` link in [TV-RAD-017](#tv-rad-017), including the broadside power factor $`\Sigma_0^4`$ raises the one-dwell detection probability from 0.900619 to 0.9095 [D].

#### 6.4.4 Gain, pointing loss and steering gain

Evaluate the normalized pattern with the target on the commanded direction to get $`\Sigma_{bs}`$. This is the beam-center reference at the current steering angle. Use $`\Sigma_0`$ from [EQ-06-022](#eq-06-022) for the reference at broadside.

<a id="eq-06-023"></a>
**EQ-06-023 Two-way pattern gain and its components** [D]

```math
\begin{aligned}
g&=\Sigma^4,\qquad \Sigma_{bs}=S_e(x_p^e,x_p^e)S_b(x_p^b,x_p^b),\\
L_p&=-40\log_{10}\left\lvert\frac{\Sigma}{\Sigma_{bs}}\right\rvert,\qquad
G_{sc}=40\log_{10}\frac{\Sigma_{bs}}{\Sigma_0}.
\end{aligned}
```

The sum beam acts on both transmission and reception, giving $`\Sigma^2`$ in voltage and $`g`$ in power. The sensor records pointing loss $`L_p`$ in `pointing_loss_db` and steering gain $`G_{sc}`$ in `scan_gain_db`. Both are in dB. The [projection factor](#mdl-rad-scanloss-v1) is separate.
At beam center the squint grows as $`1/\cos x_p`$, keeping the combined array factor nearly constant over the reference scan. The two-way steering gain therefore follows the element factor $`B`$. For example, steering 60° on one axis gives $`G_{sc}\approx-0.767`$ dB, and steering 60° on both axes gives −1.534 dB [D].

**Why the factor of $`\pi`$?** Source eqs. (2.18) and (2.20) print $`\kappa=1/4`$, while the text on p. 2-8 gives a one-way loss of 0.4 dB at 60° [P]. Evaluating [EQ-06-016](#eq-06-016) through [EQ-06-023](#eq-06-023) with a single axis at 60° gives one-way steering gains of −0.0392 dB with the printed coefficient and −0.3835 dB with $`\pi/4`$ [D]. PHAROS uses the latter to reproduce the stated loss (ADR-0007).

#### 6.4.5 Beamwidth

A full beamwidth is the distance between the two half-power directions on one axis. Solve for each side separately because the offsets can differ. For a fixed pointing $`x_p`$, define the ratio $`v_\pm(\delta)=S_a(x_p\pm\delta,x_p)/S_a(x_p,x_p)`$ using the unscaled sums in [EQ-06-020](#eq-06-020).

<a id="eq-06-027"></a>
**EQ-06-027 One-way and two-way half-power widths** [D]

```math
\begin{aligned}
v_\pm(\delta_\pm)^2&=\tfrac12,& \theta^a_{1w}(x_p)&=\delta_++\delta_-,\\
v_\pm(\delta'_\pm)^4&=\tfrac12,& \theta^a_{2w}(x_p)&=\delta'_++\delta'_-.
\end{aligned}
```

**Root solver.** Each offset is positive. For power $`p=2`$ or $`4`$, compute the center sum once and process the positive side first.

1. Set `lo = 1e-6` and `hi = 0.1` in radians. For the selected sign evaluate $`f(\delta)=v_\pm(\delta)^p-0.5`$ at both ends. Form the power by successive multiplication. Require $`f(\mathrm{lo})>0`$ and $`f(\mathrm{hi})<0`$.
2. Return `hi` if `hi - lo <= 1e-13` rad. Otherwise, after 200 midpoint evaluations return `hi` with `numbound` set.
3. Set `mid = lo + 0.5*(hi - lo)`. If $`f(\mathrm{mid})>0`$, replace `lo` by `mid`. Otherwise replace `hi`. Repeat step 2.
4. Add the two returned offsets. The solver reports the logical OR of the two limit flags. Table construction stores only the width.

**Table construction.** Build the full one-way table first, then the two-way table. Each stores 601 binary64 widths in radians. For each power in turn visit indices $`i=0,\ldots,600`$ in order, solving at $`x_p=iH`$ with step $`H`$ equal to `0x1.c987103b761f5p-10` rad (0.1°). Multiply by the index at each node.
Both pattern variants and both axes use these `BLAIR-PI` widths.

**Lookup.** The [table reader](../../src/core/num/bw_table.hpp) gives control and the evaluator the same interpolation rule (ADR-0008, ADR-1105). For either table $`T`$, let $`a=\lvert x_p\rvert`$. At or beyond `0x1.0c152382d7365p+0` rad (60°), return `T[600]`. Otherwise form $`q=a/H`$, truncate toward zero and cap the index $`i`$ at 599. Use $`f=q-i`$ and return `T[i] + f*(T[i+1] - T[i])`.
At the 600 cell midpoints of the default two-way table, the largest absolute difference from direct bisection is about $`1.48\times10^{-7}`$ rad, in cell 599 [D] ([TV-RAD-038](#tv-rad-038)).

The reference widths below use [EQ-06-027](#eq-06-027) [D]. The source gives 2.4° one-way and 1.6° two-way at broadside, and 4.5° and 3.2° at 60° (pp. 2-1 and 2-7) [P].

| $`x_p`$ | One-way width | Two-way width |
|---|---|---|
| 0° | 2.224139° | 1.593696° |
| 15° | 2.302613° | 1.649916° |
| 30° | 2.568310° | 1.840247° |
| 45° | 3.145934° | 2.253855° |
| 60° | 4.452748° | 3.187699° |

#### 6.4.6 Comparison variant

`GAUSS` keeps the beam-center value from [EQ-06-023](#eq-06-023) and uses the broadside two-way table entry $`\theta_{2w,0}`$ to set the width of a Gaussian. Both difference patterns are zero, so their channels contain only receiver noise.

<a id="eq-06-024"></a>
**EQ-06-024 Gaussian sum voltage** [D]

```math
q_a=\frac{x_t^a-x_p^a}{\theta_{2w,0}/\cos x_p^a},\qquad Q=q_e q_e+q_b q_b,\qquad \Sigma_G=\Sigma_{bs}\exp(-\ln 2\,Q)
```

<a id="eq-06-087"></a>
**EQ-06-087 Gaussian pointing loss in dB** [D]

```math
L_p=\frac{40\ln2}{\ln10}\,Q
```

Reuse $`Q`$ in both equations. Multiply it by the negative of `LN_2` (`0x1.62e42fefa39efp-1`) for the exponential and by `K_GAUSS` (`0x1.8151824c7587fp+3`) for the loss.
This keeps the loss finite even if the voltage underflows. For example, with the beam at broadside, a target 55° away in bearing gives zero voltage in binary64 and a loss of about 14,341 dB ([TV-RAD-037](#tv-rad-037)). The target still contributes to the bin. Section [6.8.4](#684-variants) covers angle estimation at zero noiseless power.

Two-way pointing loss at broadside with only a bearing offset illustrates the change in shape [D].

| Offset | `BLAIR-PI` (dB) | `GAUSS` (dB) |
|---|---|---|
| 0.2° | 0.1851 | 0.1896 |
| 0.4° | 0.7439 | 0.7585 |
| 0.8° | 3.0348 | 3.0342 |
| 1.2° | 7.0771 | 6.8269 |
| 1.6° | 13.3337 | 12.1366 |

#### 6.4.7 Axis arguments for `UV-EXACT`

The experimental `UV-EXACT` setting uses the right and up direction cosines of the tilted face from [EQ-04-015](04_coordinates_earth.md#eq-04-015). Apply the transform separately to the target and to the command.

<a id="eq-06-026"></a>
**EQ-06-026 Axis angles from direction cosines** [D]

```math
\begin{aligned}
u&=\cos E\sin B,\qquad v=\sin E\cos e_b-\cos E\cos B\sin e_b,\\
x^b&=\arcsin u,\qquad x^e=\arcsin v.
\end{aligned}
```

For example, at $`B=60^\circ`$ and $`E=e_b=15^\circ`$, `BE-SEPARABLE` gives axis angles of 60° and 0°. With `UV-EXACT`, $`u\approx0.836516`$ and $`v=0.125`$, so the angles are 56.77° and 7.18° [D]. The pattern uses these axis angles throughout. Section [6.8.3](#683-converting-uv-exact-measured-angles) converts measured angles back to bearing and elevation.
This setting is independent of [scan loss](#mdl-rad-scanloss-v1).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar.pattern.norm_const_lin` | $`c_N`$ | Voltage normalization constant | — | `float64` | 1.43 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), eq. (2.16)–(2.17), p. 2-6 | [P] | `REFERENCE` |
| `radar.pattern.squint0_deg` | $`\theta_{sq0}`$ | Broadside squint | deg | `float64` | 0.9 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-7 | [P] | `REFERENCE` |
| `radar.pattern.angle_arg` | — | Axis convention | — | `enum{BE-SEPARABLE, UV-EXACT}` | BE-SEPARABLE | — | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-7 | [P] | `REFERENCE` |
| `radar.pattern.norm` | — | Axis scaling | — | `enum{PUBLISHED, UNIT-BORESIGHT}` | PUBLISHED | — | Keep the benchmark constant for reference comparisons (ADR-0061) | [A] | `REFERENCE` |

**Record of MDL-RAD-PATTERN-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR-PI` (default) forms all three voltage patterns [P] + [D]. `GAUSS` (experimental) approximates the sum pattern [D]. |
| Domain and errors | A command outside [EQ-04-036](04_coordinates_earth.md#eq-04-036) gives `E-RES SENSOR_CMD`. See the [monopulse record](#mdl-rad-monopulse-v1) for allowed pattern and conversion pairs (ADR-0063, ADR-9029). |
| Numerical method | If a half-power root is unbracketed at any node, S3 rejects the combination of array size, squint and normalization constant with `E-CFG CFG_COMBINATION`. The table builder reports the failing node and power internally (`RAD_BW_BRACKET`). |
| Deviations | PRM-608 distinguishes the published scale from unity. PRM-609 corrects the element argument. PRM-610 keeps the element equation, which gives only 0.51 dB of one-way loss at 90° [D]. The source states a 140° element beamwidth (p. 2-5) [P]. PRM-611 takes beamwidths from the pattern. |
| Code | [pattern.cpp](../../src/world/radar/pattern.cpp) |
| Tests | [TV-RAD-007](#tv-rad-007), [TV-RAD-008](#tv-rad-008), [TV-RAD-009](#tv-rad-009), [TV-RAD-010](#tv-rad-010), [TV-RAD-011](#tv-rad-011), [TV-RAD-012](#tv-rad-012), [TV-RAD-037](#tv-rad-037), [TV-RAD-038](#tv-rad-038) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-007"></a>REQ-RAD-007 | At default settings the sensor shall use `BLAIR-PI`, `BE-SEPARABLE` and `PUBLISHED` in [EQ-06-015](#eq-06-015) through [EQ-06-022](#eq-06-022). | Voltage relative error at most $`10^{-9}`$, absolute $`10^{-15}`$ for zero $`\Delta_e`$. Width error at most $`10^{-5}`$ degrees. One-way gain at 60° within 0.0001 dB of −0.3835 dB. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[TV-RAD-007]`, `[TV-RAD-008]`, `[TV-RAD-010]`. |
| <a id="req-rad-008"></a>REQ-RAD-008 | The sensor shall evaluate in-gate target directions in coverage without angular truncation. | First sidelobe peak in the 2.5°–4.5° search at 3.5105° ± 0.00005°, loss 42.1433 ± 0.001 dB. Retain the target when Gaussian voltage underflows. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[REQ-RAD-008]` and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[TV-RAD-037]`. |

## 6.4a Scan loss (MDL-RAD-SCANLOSS-v1)

<a id="mdl-rad-scanloss-v1"></a>
### MDL-RAD-SCANLOSS-v1 Scan loss

The beam-center gain in [EQ-06-023](#eq-06-023) already varies with steering. The scan-loss model supplies an additional voltage factor $`c_s`$ for the projected area of the antenna. Compute it **once per command**, using the commanded bearing and elevation for every target.

<a id="eq-06-028"></a>
**EQ-06-028 Projection onto the face normal** [D]

```math
\begin{aligned}
\cos\theta_0&=\mathbf d(\hat B+\alpha_f,\hat E)\cdot\mathbf d(\alpha_f,e_b)\\
&=(\cos\hat E\cos\hat B)\cos e_b+\sin\hat E\sin e_b,\\
c_s&=\begin{cases}1&\text{BLAIR},\\\cos\theta_0&\text{PROJECTED}.\end{cases}
\end{aligned}
```

$`\theta_0`$ is the angle between the commanded beam and the face normal. Both are unit vectors by [EQ-04-008](04_coordinates_earth.md#eq-04-008), with face azimuth $`\alpha_f`$. Geometrically this cosine is the normal component in [EQ-04-015](04_coordinates_earth.md#eq-04-015). Multiply the cosines in the order shown before adding the sine product. Use the actual tilt without clamping the result.
The factor multiplies both the sum and difference voltages. It cancels from a noiseless single-target ratio with nonzero denominator. For `PROJECTED` the two-way power multiplier is $`\cos^2\theta_0`$ [D], the exponent-2 form of the [MathWorks (2026)](C_references.md#mw-arrayscanloss) `arrayscanloss` cosine law [S].

**Example.** With tilt 15° and command (60°, 15°), the projection factor is 0.533494, so `PROJECTED` adds a further loss of about 5.46 dB [D]. At (60°, −45°) the same tilt gives 0.158494. Both commands satisfy the two separate 60° field-of-view limits.

**Record of MDL-RAD-SCANLOSS-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR` (default) uses the pattern alone [P]. `PROJECTED` (experimental) includes aperture projection [D] + [S]. |
| Code | [scanloss.cpp](../../src/world/radar/scanloss.cpp) |
| Tests | [TV-RAD-013](#tv-rad-013) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), eqs. (2.16)–(2.23), for the reference pattern. |

## 6.5 Channel voltages and I/Q samples (signal portion of MDL-RAD-MONOPULSE-v1)

Each evaluated bin in a dwell yields three complex samples for [detection](#mdl-rad-detect-v1) and [monopulse angle estimation](#mdl-rad-monopulse-v1). The real component is in phase (I) and the imaginary component is in quadrature (Q). In $`s=s_I+\mathrm{j}s_Q`$, upright $`\mathrm{j}`$ denotes the imaginary unit. Italic $`j`$ indexes a bin.

### 6.5.1 Target term

For one target $`n`$, take $`\Gamma_n`$ from [EQ-06-009](#eq-06-009), the scan factor $`c_s`$ from [EQ-06-028](#eq-06-028) and the Doppler factor $`c_{d,n}`$ from [EQ-06-041](#eq-06-041). The target's phase is common to all three channels in that dwell.

<a id="eq-06-029"></a>
**EQ-06-029 Complex echo before the pattern** [D]

```math
\alpha_n=\Gamma_n c_s c_{d,n}\exp(\mathrm{j}\phi_n)
```

<a id="eq-06-032"></a>
**EQ-06-032 Independent uniform reflection phase, [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-7** [P]

```math
\phi_n=2\pi u,\qquad 0\le u<1
```

Multiply the `uniform01` result $`u`$ by `TWO_PI`. Form `amp = (Gamma*cs)*cd`, then compute `amp*cos(phi)` and `amp*sin(phi)`. Scale both components by $`\Sigma_n`$ once for transmission. Multiply that pair separately by $`\Sigma_n`$, $`\Delta_{e,n}`$ and $`\Delta_{b,n}`$ for reception.
For the target's `snr_inst_lin` use the real product `v = (amp*Sigma)*Sigma` and store `0.5*(v*v)`. Keep `abs(v)` for origin selection. Neither calculation needs the rounded phase components.

### 6.5.2 Channel samples

Let $`\mathcal T_j`$ be the [contributors](#mdl-rad-multitgt-v1) to bin $`j`$ in this dwell. Start all six signal components at zero. Sum them component by component in increasing target ID order. Add the noise vector once after the last contribution. These source equations use zero jammer amplitude.

<a id="eq-06-030"></a>
**EQ-06-030 Sum sample, [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-6–2-7, eqs. (2.24)–(2.25)** [P] + [D]

```math
s=\sum_{n\in\mathcal T_j}\alpha_n\Sigma_n^2+w_{\Sigma I}+\mathrm{j}w_{\Sigma Q}
```

<a id="eq-06-031"></a>
**EQ-06-031 Difference samples, source eqs. (2.36)–(2.39)** [P] + [D]

```math
\begin{aligned}
d_e&=\sum_{n\in\mathcal T_j}\alpha_n\Sigma_n\Delta_{e,n}+w_{eI}+\mathrm{j}w_{eQ},\\
d_b&=\sum_{n\in\mathcal T_j}\alpha_n\Sigma_n\Delta_{b,n}+w_{bI}+\mathrm{j}w_{bQ}.
\end{aligned}
```

The six $`w`$ components are independent standard normals. The source specifies independent difference-channel and sum-channel noise (p. 2-8) [P].

<a id="eq-06-033"></a>
**EQ-06-033 Observed SNR, source eq. (2.35)** [P]

```math
\Re=\tfrac12\lvert s\rvert^2=\tfrac12(s_I s_I+s_Q s_Q)
```

Use the [complex arithmetic](../../src/world/radar/iq.hpp) above even if the signal is zero. Each noise component has variance one, so noise alone contributes mean power one. For a fixed noiseless sum $`\bar s`$, the conditional mean of $`\Re`$ is $`1+\lvert \bar s\rvert^2/2`$ [D].

### 6.5.3 Random-number use

Use [INF-RNG-v1](03_execution_semantics.md#inf-rng-v1). Each [stream key](../../src/core/rng/key.hpp) starts with master seed and run index. Separate streams let the sensor change which neighboring bins it evaluates without changing this bin's draws [A] (ADR-0014).

| Purpose | Entity | Index | One stream per | Raw draws per stream |
|---|---|---|---|---|
| 5 `PHASE` | Target ID | Dwell start in µs | Contributor in a dwell | 1 |
| 4 `RX-NOISE` | Dwell start in µs | $`2^{16}i+b`$ | Evaluated bin in a dwell | 12, or 14 for `SNR-GAUSS` |

Here $`b`$ is the zero-based position in the full gate, in increasing bin number (see [EQ-06-038](#eq-06-038)). The [gate size check](#662-parameters-variants-and-evidence) keeps the count below $`2^{16}`$ for waveform 8 (`E-CFG CFG_BIN_COUNT`).
For `BLAIR-OR` evaluate occupied bins in ascending order in each successive dwell. For `NCI` take the sorted union of occupied bins over the look. For each such bin evaluate **every dwell**, in order, including noise when $`\mathcal T_j`$ is empty. `DwellReturn.n_bins_computed` counts these evaluations in that dwell. [Sampled false alarms](#mdl-rad-fa-v1) use a separate stream and add nothing to this count.

Before summing the bin's contributions, draw the noise components $`w_{\Sigma I},w_{\Sigma Q},w_{eI},w_{eQ},w_{bI},w_{bQ}`$ in that order. With `SNR-GAUSS` draw $`w_R`$ immediately afterward, even before knowing whether the bin produces a detection. Each call to `normal` consumes two raw draws. With the same stream key, `GATE-RELATIVE` and `SNR-GAUSS` share the first six normals. Changing to `ABS-GRID` can change the bin position and thus the key.

RCS draws use purpose 3 and follow [MDL-TGT-RCSFLUCT-v1](05_target_models.md#mdl-tgt-rcsfluct-v1) and [MDL-TGT-RCSCORR-v1](05_target_models.md#mdl-tgt-rcscorr-v1). Independent draws represent changes of carrier frequency between looks while the link uses one wavelength [A] (ADR-0032).

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-009"></a>REQ-RAD-009 | The sensor shall form [EQ-06-030](#eq-06-030) and [EQ-06-031](#eq-06-031) with one noise vector per evaluated bin and dwell. | Two noiseless echoes give six components and power within $`10^{-6}`$ relative. The noise test pools 10 million and 100 million single-dwell bins for the mean of 1. This and the three-case exceedance test require a joint Bonferroni-adjusted $`p>0.01`$. | [test_monopulse.cpp](../../tests/unit/radar/test_monopulse.cpp) `[TV-RAD-024]` and [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-027]`. |
| <a id="req-rad-010"></a>REQ-RAD-010 | The sensor shall key phase and receiver noise by purposes 5 and 4 as in [6.5.3](#653-random-number-use). | Both keys match exactly. Relative errors are at most $`10^{-14}`$ for seven normals and $`10^{-12}`$ for phase. Four one-bin dwells with one contributor each use 4 phase draws and 48 receiver draws. Paired range modes use 12 or 14 receiver draws per evaluated bin and dwell. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[REQ-RAD-010]` checks one key per purpose and the draws. [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-010]` and `[REQ-RAD-034]` check counters. |

## 6.6 Range gates and range measurements (MDL-RAD-RANGE-v1)

<a id="mdl-rad-range-v1"></a>
### MDL-RAD-RANGE-v1 Range gates, bin sets, and range measurements

At dwell start the sensor tests the live targets selected by the [echo model](#mdl-rad-multitgt-v1) for coverage and range-gate membership. It assigns each accepted target to a bin. After detection it reports a range (`Detection.range_m`) and a standard deviation (`Detection.sigma_r_m`) for the bin.

**1. Which targets are in the gate?** Let $`\hat r`$ be the commanded range, $`h_g`$ the gate half-length, $`\Delta r`$ the bin spacing and $`R`$ the target's true slant range, all in meters. Build the gate's bin limits once per command. Apply the following tests to selected targets that pass coverage.

<a id="eq-06-034"></a>
**EQ-06-034 Relative gate, [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-5, eq. (2.14)** [P]

```math
\tilde r=R-\hat r,\qquad \text{inside}\iff\lvert\tilde r\rvert\le h_g
```

`GATE-RELATIVE` and `SNR-GAUSS` include both endpoints. Test the offset before dividing it by the spacing.
`ABS-GRID` anchors the grid at zero range so bin centers stay fixed when the prediction moves [A] (ADR-0023). Find the nearest bin first. Admit the target exactly when **that bin's center** belongs to the gate, using the integer limits in [EQ-06-038](#eq-06-038).

**2. Which bin?** Use the following rounding rule for either grid.

<a id="eq-06-036"></a>
**EQ-06-036 Nearest integer** [A] to resolve half-bin ties consistently (ADR-0023)

```math
\mathrm{rd}[x]=\mathrm{sign}(x)\left\lfloor\lvert x\rvert+\tfrac12\right\rfloor
```

Use `std::llround` on the binary64 quotient. Halfway cases round away from zero. The sign of zero gives bin zero. Apply the [integer domain checks](#662-parameters-variants-and-evidence) before conversion.

<a id="eq-06-035"></a>
**EQ-06-035 Relative bin and its center, source eq. (2.15)** [P]

```math
j=\mathrm{rd}[\tilde r/\Delta r],\qquad r=\hat r+j\,\Delta r
```

<a id="eq-06-037"></a>
**EQ-06-037 Absolute bin and its center** [D]

```math
j=\mathrm{rd}[R/\Delta r],\qquad r=j\,\Delta r
```

Here $`r`$ is the bin center as an absolute range. In the relative formula multiply before adding $`\hat r`$. Use the signed bin number $`j`$ to compute range and its zero-based position $`b`$ in the gate for the noise key.

<a id="eq-06-038"></a>
**EQ-06-038 Gate bin set and position** [D]

```math
\begin{aligned}
J&=\mathrm{rd}[h_g/\Delta r],\\
\mathcal J&=\begin{cases}
\{-J,\ldots,J\}&\text{relative grid},\\
\{\lceil(\hat r-h_g)/\Delta r\rceil,\ldots,\lfloor(\hat r+h_g)/\Delta r\rfloor\}&\text{absolute grid},
\end{cases}\\
b&=j-\min\mathcal J\qquad(j\in\mathcal J).
\end{aligned}
```

The relative set contains every bin reachable from a valid offset, even if its outer centers lie beyond the gate. For the absolute grid the set is empty when the lower limit exceeds the upper one. Compute the count as `j_max - j_min + 1`. Each accepted target enters just one bin, with no leakage to adjacent bins. A moving target can enter another bin on the next dwell ([6.14](#614-approximations-and-error-limits), item 29).
At $`h_g=775`$ m, 90 m spacing gives 19 relative bins and 17 or 18 absolute bins depending on alignment. At 22.5 m spacing the corresponding counts are 69 and 68 or 69 [D].

**3. Which range is reported?** For `GATE-RELATIVE` and `ABS-GRID` return the center from [EQ-06-035](#eq-06-035) or [EQ-06-037](#eq-06-037). For `SNR-GAUSS` return a noisy range around the selected target's position ([6.6.1](#661-snr-gauss-snr-dependent-range-accuracy-validation-variant)). A sampled false alarm has no target and always reports its bin center.

**4. Which standard deviation is reported?** Both variants that report the bin center return $`\Delta r/\sqrt{12}`$ m from [EQ-06-011](#eq-06-011), independent of SNR and dwell count. This is the uniform-error model for the tracker. The actual error for a given target and gate is deterministic. `SNR-GAUSS` uses [EQ-06-083](#eq-06-083) for every detection, including false alarms.

**Example at the gate edges** [D]. Set $`\hat r=100{,}000`$ m, $`h_g=775`$ m and $`\Delta r=90`$ m. The relative grid spans bins −9 through 9. The absolute grid spans bins 1103 through 1119. The table assumes one target in coverage and gives the range in meters if detected. In the `SNR-GAUSS` column, $`\epsilon`$ denotes the error drawn in [EQ-06-082](#eq-06-082) for a single dwell.

| True range (m) | `GATE-RELATIVE` | `SNR-GAUSS` | `ABS-GRID` |
|---|---|---|---|
| 99,225 | −9 → 99,190 | −9 → $`99{,}225+\epsilon`$ | 1103 → 99,270 |
| 99,955 | −1 → 99,910 | −1 → $`99{,}955+\epsilon`$ | 1111 → 99,990 |
| 100,030 | 0 → 100,000 | 0 → $`100{,}030+\epsilon`$ | 1111 → 99,990 |
| 100,045 | 1 → 100,090 | 1 → $`100{,}045+\epsilon`$ | 1112 → 100,080 |
| 100,775 | 9 → 100,810 | 9 → $`100{,}775+\epsilon`$ | 1120 outside |
| 100,775.001 | Outside | Outside | 1120 outside |

At 100,775 m the relative gate accepts the target even though its bin center is 35 m beyond the gate. At 100,030 m the default measurement minus prediction is zero, while measurement minus truth is −30 m. The reported standard deviation is about 25.98 m in both cases.

#### 6.6.1 `SNR-GAUSS`: SNR-dependent range accuracy (validation variant)

Use two evaluations of the same error law. **Generate** a target return with the noiseless power in the bin. **Report** uncertainty using the observed power available to control.

[Curry (2005)](C_references.md#curry2005performance), pp. 166–168, eqs. (8.2), (8.5) and (8.6), relates range resolution to bandwidth and combines SNR-dependent error, fixed random error and bias [P]. Use the waveform's tabulated $`\Delta r`$ as the resolution and zero bias. The coefficient $`k_R`$ scales the noise term. The fixed random component has standard deviation $`f_F\Delta r`$.

<a id="eq-06-079"></a>
**EQ-06-079 Noise term, source eq. (8.6) at $`k_R=1`$ before capping** [P]

```math
\sigma_{RN}(x)=\begin{cases}
\Delta r\min\left(\dfrac{k_R}{\sqrt{2x}},\dfrac1{\sqrt{12}}\right)&x>0,\\
\Delta r/\sqrt{12}&x\le0.
\end{cases}
```

Here $`x`$ is a linear signal-power estimate or the noiseless signal power. The cap limits the noise term to the uniform-bin standard deviation when a weak return crosses threshold [A] (ADR-9005). The two positive-input terms are equal at $`x=6k_R^2`$ (7.7815 dB for $`k_R=1`$) [D]. Compute both before taking the minimum. For nonpositive $`x`$, divide directly. At $`\Delta r=90`$ m and $`k_R=1`$, the positive branch at $`x=6`$ is one binary64 step above the direct quotient [D].

<a id="eq-06-080"></a>
**EQ-06-080 Total standard deviation, source eq. (8.5) with $`\sigma_{RB}=0`$** [P]

```math
\sigma_r(x)=\sqrt{\sigma_{RN}(x)^2+(f_F\Delta r)^2}
```

Form the two terms in meters, square each, add, then take the square root. The fixed component lies outside the cap.

<a id="eq-06-081"></a>
**EQ-06-081 Noiseless bin power** [D]

```math
x_{i,j}=\tfrac12\left\lvert\sum_{n\in\mathcal T_j}\alpha_n\Sigma_n^2\right\rvert^2,\qquad
X_j=\begin{cases}
x_{i,j}&\text{BLAIR-OR, dwell }i,\\
\displaystyle\sum_{i=0}^{k-1}x_{i,j}&\text{NCI}.
\end{cases}
```

Use the entire complex sum before adding noise, including constructive or destructive interference. For `NCI` start at zero and add the powers in increasing dwell order with no integration-loss factor.
Let $`n_j^*`$ be the [origin target](#eq-06-040). For `NCI` let $`\mathcal I`$ contain every dwell whose start falls in that target's lifetime. Use one origin even for a merged detection so the bin yields one range [A].

<a id="eq-06-082"></a>
**EQ-06-082 Measured range** [A] to center the combined result on the live samples of its origin

```math
r=\begin{cases}
R_{n_j^*}(t_i^{tr})+\sigma_r(X_j)w_R & \text{BLAIR-OR with a target},\\
\dfrac{1}{\lvert\mathcal I\rvert}\displaystyle\sum_{i\in\mathcal I} R_{n_j^*}(t_i^{tr})+\sigma_r(X_j)w_R & \text{NCI with a target},\\
\hat r+j\Delta r & \text{sampled false alarm}.
\end{cases}
```

For the combined range, sum the true ranges in increasing dwell order and divide once by the live count. Do not repeat the coverage or bin tests. For example, if a target moves from bin 0 to bin 1 in a three-dwell look and is alive throughout, its mean uses all three ranges even for a detection in bin 0. If it appears between starts 0 and 1, only starts 1 and 2 enter its mean.
Use the [seventh normal](#653-random-number-use) $`w_R`$ from the detecting dwell for `BLAIR-OR` and from dwell 0 for `NCI`, even if this bin first receives a target later. Add the error once. Keep $`j`$ unchanged and apply no clipping or second gate test.

<a id="eq-06-083"></a>
**EQ-06-083 Reported range uncertainty** [D]

```math
\hat x_j=\begin{cases}\Re-1&\text{BLAIR-OR},\\Z_j-k&\text{NCI},\end{cases}\qquad
\hat\sigma_{r,j}=\sigma_r(\hat x_j)
```

Subtract one unit of mean noise power per dwell from the observed statistic, where $`Z_j`$ is the sum for bin $`j`$. The result drives `sigma_r_m`. The reported value can differ from the scale that generated the error.
For example, [TV-RAD-036](#tv-rad-036) uses waveform 8, `BLAIR-OR` and `UNIT-BORESIGHT` for a 1 m² target at 100,000 m on broadside. In dwell 2 the noiseless power is 53.8612, the observed power is 61.2215 and the normal draw for range is $`w_R=0.424846988760873`$. The generated error has a standard deviation of 8.6714 m, so the measured range is 100,003.6840 m. The detection reports 8.2007 m [D].

#### 6.6.2 Parameters, variants, and evidence

**Gate size.** Require a finite positive half-length. A command whose `gate_half_m` differs from the configured value gives `E-RES SENSOR_CMD`. For waveform 8, reject $`h_g/\Delta r\ge32767.5`$ on a relative grid or $`2h_g/\Delta r\ge65535`$ on the absolute grid. The latter bounds the largest possible count $`\lfloor 2h_g/\Delta r\rfloor+1`$ over gate positions. A gate may extend beyond the receive window. [Coverage](04_coordinates_earth.md#eq-04-038) filters targets and [6.7](#mdl-rad-fa-v1) filters empty bin centers separately.

**Integer conversion.** Each value $`x`$ in the table must satisfy $`\lvert x\rvert<2^{31}-1/2`$ before conversion to a signed 32-bit bin number. This test also rejects nonfinite values.

| Grid | Once per command | Per target in coverage |
|---|---|---|
| Relative | $`h_g/\Delta r`$ before rounding | $`\tilde r/\Delta r`$ only after [EQ-06-034](#eq-06-034) passes |
| Absolute | Both limits in [EQ-06-038](#eq-06-038) after ceiling and floor | $`R/\Delta r`$ before rounding and testing membership |

Only `SNR-GAUSS` uses the two `snr_` keys below. The tracker defaults to `FIRST-DWELL`. Its experimental `ALL-DWELLS` option requires `SNR-GAUSS` ([CH07 MDL-TRK-MEAS-v1](07_tracker_track_management.md#mdl-trk-meas-v1)).

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar.range.track_gate_half_m` | $`h_g`$ | Gate half-length | m | `float64` | 775.0 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-5, eq. (2.14) | [P] | `REFERENCE` |
| `radar.range.snr_k_lin` | $`k_R`$ | Noise coefficient | — | `float64` | 1.0 | (0, 1] | [Curry (2005)](C_references.md#curry2005performance), eq. (8.6), p. 168 | [P] | `REFERENCE` |
| `radar.range.snr_fixed_frac_lin` | $`f_F`$ | Fixed error as a fraction of bin spacing | — | `float64` | 0.0 | [0, 0.1] | Zero isolates the SNR-dependent error (ADR-9005) | [A] | `REFERENCE` |

**Record of MDL-RAD-RANGE-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `GATE-RELATIVE` (default) centers the grid on the prediction. `ABS-GRID` (experimental) fixes it to the radar. `SNR-GAUSS` (validation) adds Gaussian range error on the relative grid. |
| Domain and errors | An invalid half-length or either `snr_` key outside its range gives `E-CFG CFG_RANGE`. Excessive bin count gives `E-CFG CFG_BIN_COUNT`. An incompatible tracker setting gives `E-CFG CFG_COMBINATION`. Failed integer checks give `E-NUM RAD_RANGE_BIN` at dwell start. |
| Random draws | `SNR-GAUSS` takes $`w_R`$ from [`RX-NOISE`](#653-random-number-use). No separate range stream. |
| Deviations | PRM-612 uses the ±775 m gate in source eq. (2.14) despite the approximate 1,575 m on p. 2-1. PRM-613 derives the bin count from spacing. PRM-614 follows the prediction-relative eq. (2.15). PRM-615 models quantization uncertainty as uniform. PRM-625 adds the SNR-dependent option. |
| Code | [range_gate.cpp](../../src/world/radar/range_gate.cpp) |
| Tests | [TV-RAD-004](#tv-rad-004), [TV-RAD-005](#tv-rad-005), [TV-RAD-032](#tv-rad-032), [TV-RAD-033](#tv-rad-033), [TV-RAD-034](#tv-rad-034), [TV-RAD-035](#tv-rad-035), [TV-RAD-036](#tv-rad-036), [TST-RAD-017](#tst-rad-017) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-011"></a>REQ-RAD-011 | The sensor shall include only targets admitted by the selected gate. | For the default grid, +775 m is inside and +775.001 m outside. The absolute grid excludes bin 1120 in the example. The sensor case places targets 1 mm to either side of the edge. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-005]` and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-011]`. |
| <a id="req-rad-012"></a>REQ-RAD-012 | The default range shall follow [EQ-06-035](#eq-06-035) and [EQ-06-036](#eq-06-036). | Exact bins and centers for accepted rows, including ±45 m mapping to ±1. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-005]`. |
| <a id="req-rad-032"></a>REQ-RAD-032 | `SNR-GAUSS` shall generate ranges by [EQ-06-079](#eq-06-079) through [EQ-06-082](#eq-06-082). | Relative error at most $`10^{-12}`$ for the full-precision scale grid and worked range. Across seven cases the joint normalized-error test requires adjusted $`p>0.01`$. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-032]`, [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[TV-RAD-036]` and [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-035]`. |
| <a id="req-rad-033"></a>REQ-RAD-033 | `SNR-GAUSS` shall report `sigma_r_m` by [EQ-06-083](#eq-06-083). | Relative error at most $`10^{-12}`$ for the full-precision reported scales and worked detection. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[REQ-RAD-033]` and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[TV-RAD-036]`. |
| <a id="req-rad-034"></a>REQ-RAD-034 | `SNR-GAUSS` shall take range noise as the seventh receiver normal. | Seven normals within $`10^{-14}`$ relative, 14 raw draws. In paired looks all detection fields except range and its standard deviation compare equal with `==`. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-036]` and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-034]`. |

## 6.6a Multiple targets within the beam and gate (MDL-RAD-MULTITGT-v1)

<a id="mdl-rad-multitgt-v1"></a>
### MDL-RAD-MULTITGT-v1 Multiple targets within the beam and gate

The [run context](../../src/app/run_context.cpp) identifies the target $`n_J`$ whose cue opened the track scheduled for look $`J`$. Let $`\mathcal N`$ be the run's target IDs. Select the set $`\mathcal N_J`$ once per look, then test its members at each dwell start.

- `SUPERPOSE-ALL` (default) admits echoes from any qualifying target, including neighbors in sidelobes. Their complex voltages add before receiver noise.
- `OWN-ECHO` (validation) tests only $`n_J`$. Skip all other targets before querying their state or drawing RCS or phase. They contribute no truth rows and their illumination counters stay unchanged. If $`n_J`$ fails a test, the dwell has no target contribution. The usual receiver noise and [false-alarm rules](#mdl-rad-fa-v1) still apply.

The same choice determines the [candidate tracks](07_tracker_track_management.md#761-principles) for association. See the [model guide](../model_guide.md#own-echo) for when to use the validation setting.

<a id="eq-06-039"></a>
**EQ-06-039 Contributing targets** [A] to select echoes before summation (ADR-0027)

```math
\begin{aligned}
\mathcal N_J&=\begin{cases}
\mathcal N&\text{SUPERPOSE-ALL},\\
\{n_J\}&\text{OWN-ECHO},
\end{cases}\\
\mathcal T&=\{n\in\mathcal N_J\mid\mathrm{alive}(n,t_i^{tr})\land C(\mathbf p_n(t_i^{tr});\tau_e,0)\land\mathrm{GATE}(n)\},\\
\mathcal T_j&=\{n\in\mathcal T\mid j_n=j\}.
\end{aligned}
```

1. Visit members of $`\mathcal N_J`$ in increasing `TargetId`. For each [live target](05_target_models.md#eq-05-059), query its ENU position $`\mathbf p_n`$ and velocity at $`t_i^{tr}`$.
2. Evaluate the [coverage test](04_coordinates_earth.md#eq-04-038) $`C`$ with that position, the commanded pulse duration $`\tau_e`$ and zero margin. Skip a target that fails.
3. Convert each accepted position to range, bearing and elevation. Apply [6.6](#mdl-rad-range-v1) for `GATE` and bin $`j_n`$. Skip a target outside the gate. Compute range rate for the remaining targets. Apply no cutoff based on distance from the beam center.
4. Retain one truth row per contributor in visit order. Sort the channel contributions by bin number, then target ID, for the [channel sums](#652-channel-samples).

The order of the coverage and gate tests does not change $`\mathcal T`$. The program tests the gate first ([6.13.3](#6133-execution-procedure)) because this test takes less time and excludes most targets.

**Example.** At 30 km with waveform 8 and a 4 m² mean RCS, the mean link SNR is 44.2485 dB. At the first bearing sidelobe of the broadside sum pattern, the two-way gain is −41.8911 dB under `PUBLISHED`. The mean SNR there is still 2.3574 dB [D].

Each contribution's truth row records the target's [illumination counter](05_target_models.md#mdl-tgt-rcscorr-v1) $`\ell`$ before its increment at look end.

**Which target supplies the origin?** For `BLAIR-OR` use the contributors in the detecting dwell. For `NCI` use the union over all dwells for that bin. Denote the relevant set by $`\mathcal U_j`$ and the phase-independent magnitude in dwell $`i`$ by $`m_{n,i}=\lvert\alpha_{n,i}\Sigma_{n,i}^2\rvert`$, evaluated as [`abs(v)`](#651-target-term).

<a id="eq-06-040"></a>
**EQ-06-040 Origin and merged return** [A] to assign one label to an unresolved measurement (ADR-0027)

```math
\begin{aligned}
M_{n,j}&=\begin{cases}
m_{n,i}&\text{BLAIR-OR},\\
\displaystyle\sum_{i:\ n\in\mathcal T_{j,i}}m_{n,i}&\text{NCI},
\end{cases}\\
n_j^*&=\min\left(\underset{n\in\mathcal U_j}{\mathrm{arg\,max}}\ M_{n,j}\right),\qquad
\mathrm{MERGED}_j\iff\lvert\mathcal U_j\rvert\ge2.
\end{aligned}
```

Here $`\mathcal T_{j,i}`$ is the set for bin $`j`$ in dwell $`i`$. For a nonempty set, start each score $`M_{n,j}`$ at its first magnitude and add subsequent magnitudes in increasing dwell order. Choose the largest score. An exact tie goes to the **smallest target ID**, including when all scores are zero.
The sensor uses the origin's truth for `SNR-GAUSS` range and for `GAUSS-249` angles with nonzero noiseless power. It stores the label in `TruthDet.provenance`. For a sampled false alarm the set is empty, `provenance` is `kNoTarget` (`0xFFFFFFFF`), `false_alarm` is true and the count is zero.

**Contributor count and warning.** A merged detection depends on contributors across the decision interval, while the warning depends on their strengths within one dwell.

| Output | When | Which targets count |
|---|---|---|
| `TruthDet.n_contrib` and `merged` | Once per detection | Count distinct IDs in $`\mathcal U_j`$, regardless of power. Saturate at 255 for the unsigned byte. Set `merged` for a count of at least two. |
| `W-SAMEBIN` | Once per qualifying dwell and bin, even without detection | At least two contributors in this dwell individually meet $`p_n\ge p_{warn}`$. |

<a id="eq-06-077"></a>
**EQ-06-077 Mean contribution for the warning** [D]

```math
p_n=\bar\Re_n\Sigma_n^4 c_s^2 c_{d,n}^2
```

Start from [EQ-06-007](#eq-06-007) with the cached look-start mean and current range. Multiply successively by $`\Sigma_n`$ four times, the command's $`c_s`$ twice and $`c_{d,n}`$ twice.
The internal threshold `kSameBinWarnLin` is $`p_{warn}=1`$ (0 dB) to count echoes at least as strong as mean noise [A] (ADR-0027). At look end issue the warnings in increasing dwell and bin order before measuring detections. In `events.csv`, `i1` holds the dwell start in µs and `i2` the bin number. The warning leaves the samples unchanged.
Under `SUPERPOSE-ALL`, two targets that occupy a bin in different dwells can produce one merged `NCI` detection without a same-bin warning. Under `OWN-ECHO`, the union in [EQ-06-040](#eq-06-040) contains at most one ID. Neither a merged detection nor `W-SAMEBIN` is possible.

**Record of MDL-RAD-MULTITGT-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `SUPERPOSE-ALL` (default) retains complex interference between unresolved echoes [A]. `OWN-ECHO` (`VALIDATION`) isolates the intended target [A]. |
| Domain and errors | Target IDs must increase strictly at construction. `OWN-ECHO` requires a known target at look start. Either violation gives `E-RES INTERNAL`. |
| Random draws | [Section 6.5.3](#653-random-number-use) specifies the phase, RCS and receiver streams. |
| Deviations | PRM-407 excludes echoes outside the field of view. PRM-616 combines unresolved targets. PRM-617 includes sidelobes. PRM-626 allows the signal to drop abruptly at the field-of-view boundary. |
| Code | [Coverage](../../src/world/radar/multitarget.cpp), [contributions](../../src/world/radar/radar_sensor.cpp), [target selection](../../src/app/run_context.cpp), [association](../../src/control/trackmgmt/track_manager.cpp) |
| Tests | [TV-RAD-012](#tv-rad-012), [TV-RAD-024](#tv-rad-024), [TST-RAD-007](#tst-rad-007) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), p. A-3, eqs. (A.1)–(A.4), for the linear combination of voltages [P]. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-013"></a>REQ-RAD-013 | The sensor shall sum complex voltages within each channel before adding noise once per bin and dwell. | Two-target components and power within $`10^{-6}`$ relative and ratios within $`10^{-4}`$ relative. The sensor case reports two contributors and a merged return. Equal magnitudes select the lower ID. | [test_monopulse.cpp](../../tests/unit/radar/test_monopulse.cpp) `[TV-RAD-024]`, [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-011]` and [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[sensor]`, [EQ-06-040](#eq-06-040) tie case. |
| <a id="req-rad-014"></a>REQ-RAD-014 | `DwellReturn` and `Detection` shall exclude target identity, true state, RCS and origin labels. The sensor shall return the origin only in `TruthSidecar`. | Zero such fields in the [control messages](../../src/core/messages.hpp). | [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) `[REQ-RAD-014]` scans the header for truth identifiers including `TargetId`, `rcs_m2` and `provenance`. |
| <a id="req-rad-038"></a>REQ-RAD-038 | Under `OWN-ECHO` only the cue target shall contribute and only the scheduled track may receive detections. | Match the look, target ID, illumination history, seed, run index and next [detection ID](12_logs_manifest.md#1242-detectionscsv). All return and sidecar fields equal the single-target reference with either look rule, 1 or 3 dwells, false alarms off or on and either ID order. Zero neighbor illuminations, assignments or updates. Unknown or missing target gives `E-RES INTERNAL`. | [Sensor](../../tests/unit/radar/test_sensor_cases.cpp), [tracker](../../tests/unit/tracker/test_manager_rules.cpp), [test hook](../../tests/unit/tracker/test_gate_bypass.cpp) and [run assembly](../../tests/unit/app/test_run_assembly.cpp) `[REQ-RAD-038]`. |

## 6.6b Doppler (MDL-RAD-DOPPLER-v1)

<a id="mdl-rad-doppler-v1"></a>
### MDL-RAD-DOPPLER-v1 Doppler mismatch loss

The Doppler model scales each target's voltage before the sensor adds echoes. An error in predicted range rate can reduce the matched-filter output. The same factor applies to all three channels, so it cancels from a single target's noiseless ratios whenever their denominators are nonzero [D].

Let $`v_r`$ be the [true range rate](04_coordinates_earth.md#eq-04-033) at dwell start and $`\hat v_r`$ the command's `rdot_hat_mps`, both in m/s. Approach gives negative range rate. Use the resolved `radar.wavelength_m` for $`\lambda`$ and the commanded pulse duration $`\tau_e`$ in seconds.

<a id="eq-06-041"></a>
**EQ-06-041 Residual Doppler frequency and voltage factor** [D]

```math
\Delta f_d=\frac{2(v_r-\hat v_r)}{\lambda},\qquad
c_d=\begin{cases}1&\text{MATCHED},\\
\lvert\mathrm{sinc}(\Delta f_d\tau_e)\rvert&\text{RESIDUAL}.\end{cases}
```

`MATCHED` returns one. For `RESIDUAL` subtract the commanded range rate from the true range rate, double the difference and divide by the wavelength to get the frequency error in Hz. Multiply by $`\tau_e`$ to obtain $`x`$. Return one if $`x=0`$. Otherwise form $`z=\pi x`$ once and return $`\lvert\sin z/z\rvert`$.
For a constant-amplitude coded pulse the phase code cancels at zero delay. The normalized magnitude of the integral of $`\exp(\mathrm{j}2\pi\Delta f_d t)`$ from 0 to $`\tau_e`$ is this absolute sinc [D]. The model isolates mismatch by omitting range change during the pulse and range–Doppler coupling [A] (ADR-0028).

**Sign convention.** The signed power gain is $`20\log_{10}c_d`$ dB. Record the positive loss as `0.0 - 20.0*log10(cd)`, giving positive zero at unity. For waveform 8 and $`\lambda=0.075`$ m, a residual of 100 m/s gives −0.9091 dB gain and 0.9091 dB loss [D].

**Record of MDL-RAD-DOPPLER-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `MATCHED` (default) omits the Doppler term [P]. `RESIDUAL` (experimental) uses the predicted rate to isolate mismatch loss at zero delay [A] + [D]. |
| Domain and errors | A nonfinite recorded loss fails the look-end check with `E-NUM NONFINITE`. |
| Deviations | PRM-618 omits mismatch loss in the reference case. |
| Code | [doppler.cpp](../../src/world/radar/doppler.cpp) |
| Tests | [TV-RAD-014](#tv-rad-014), [TST-RAD-008](#tst-rad-008) |
| Sources | [Blair and Watson (1996)](C_references.md#blair1996tr), p. 7-2, for the reference waveform restrictions. |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-015"></a>REQ-RAD-015 | `MATCHED` shall give unity gain. `RESIDUAL` shall apply [EQ-06-041](#eq-06-041) to sum and difference terms. | For 10, 50 and 100 m/s the reference losses are 0.0089, 0.2237 and 0.9091 dB within 0.0001 dB. At −100 m/s the sensor checks noiseless bearing ratio and scaled power within $`10^{-12}`$ relative. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[REQ-RAD-015]` and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[TST-RAD-008]`. |

## 6.7 Detection (MDL-RAD-DETECT-v1, MDL-RAD-FA-v1)

<a id="mdl-rad-detect-v1"></a>
### MDL-RAD-DETECT-v1 Per-bin observed SNR and threshold decisions

The [look rule](#mdl-rad-lookcomb-v1) determines whether the sensor tests each dwell separately or sums power over the look. This span is the *decision interval*. If the statistic for an evaluated bin exceeds the threshold, the sensor reports it in `Detection.snr_lin`.

| Rule | Decision interval | Statistic | Commanded threshold |
|---|---|---|---|
| `BLAIR-OR` | Dwell $`i`$ | $`\Re_i`$ from [EQ-06-033](#eq-06-033) | $`\eta`$ for every dwell |
| `NCI` | One look | $`Z=\sum_{i=0}^{k-1}\Re_i`$ | $`\eta_k`$ for the entire sum |

[MDL-RRM-PFA-v1](08_resource_management.md#mdl-rrm-pfa-v1) supplies [`radar_control.pfa_lin`](../../registry/rrm.toml), the design probability $`P_{fa}`$ of a false alarm per bin decision. Its default is $`10^{-6}`$. The dispatcher supplies the corresponding linear threshold even with false alarms disabled.

With noise alone, [EQ-06-033](#eq-06-033) is half the sum of two independent squared standard normals. It has an exponential distribution of mean one. The sum over $`k`$ dwells has a gamma distribution with shape $`k`$ and scale one [D].

<a id="eq-06-043"></a>
**EQ-06-043 Single-dwell threshold** [D]

```math
\Pr(\Re>\eta\mid\mathrm{noise})=e^{-\eta},\qquad\eta=-\ln P_{fa}
```

<a id="eq-06-044"></a>
**EQ-06-044 Integrated threshold** [D]

```math
Q(k,x)=e^{-x}\sum_{m=0}^{k-1}\frac{x^m}{m!},\qquad\eta_k=Q^{-1}(k,P_{fa})
```

$`Q`$ is the upper-tail probability for this gamma distribution. Invert it in the second argument. For $`k=1`$ the result is [EQ-06-043](#eq-06-043).

<a id="eq-06-045"></a>
**EQ-06-045 Single-dwell threshold test, [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-7** [P]

```math
\text{detect in dwell }i\iff\Re_i>\eta_{cmd}
```

Use `threshold_lin` for $`\eta_{cmd}`$. Apply [EQ-06-045](#eq-06-045) in `BLAIR-OR`. In `NCI` accumulate $`Z`$ from zero in increasing dwell order and test $`Z>\eta_{cmd}`$ once ([EQ-06-058](#eq-06-058)). Equality gives no detection in either test. The [false-alarm sampler](#mdl-rad-fa-v1) accounts separately for bins outside this calculation.

**Threshold table.** At initialization the [resource manager](../../src/control/rrm/threshold.cpp) fills entries for $`k=1,\ldots,k_{max}`$. `BLAIR-OR` repeats $`-\ln P_{fa}`$ for every count. `NCI` calls `q_inverse(k, pfa)` for each count. The manifest's `tables.eta_k` records `k`, `pfa` and `eta_hex`, the binary64 bits prefixed by `0x` with 16 lowercase hexadecimal digits. For each sensor look the dispatcher uses the job's dwell count to look up the threshold and copies that threshold to each command.

These are rounded linear thresholds [D]. Use the first column of values for all `BLAIR-OR` counts and the column for $`k`$ under `NCI`.

| $`P_{fa}`$ | 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|
| $`10^{-4}`$ | 9.210340 | 11.756371 | 13.928171 | 15.913814 | 17.782007 |
| $`10^{-5}`$ | 11.512925 | 14.236628 | 16.553528 | 18.665797 | 20.648079 |
| $`10^{-6}`$ | 13.815511 | 16.688421 | 19.129168 | 21.350457 | 23.431523 |
| $`10^{-8}`$ | 18.420681 | 21.535785 | 24.181314 | 26.584739 | 28.831981 |
| $`10^{-12}`$ | 27.631021 | 31.099873 | 34.052374 | 36.733010 | 39.235823 |

For example, at $`P_{fa}=10^{-6}`$, two observed powers of 9 in the same bin give $`Z=18`$. Under `NCI` the sum exceeds 16.688421, giving one detection. Under `BLAIR-OR` neither dwell exceeds 13.815511 [D].

**Inverting the tail.** Use [INF-NUM-v1](03_execution_semantics.md#inf-num-v1) method N4 for the `NCI` threshold and the multi-dwell draw below. For a tail probability $`y`$, set $`L=\ln y`$ once. At a trial $`x`$ initialize $`t=S=1`$. For $`m=1,\ldots,k-1`$ update `t = (t*x)/m` then `S = S+t`. Set $`g(x)=(-x+\ln S)-L`$. Retain the last $`t`$ and $`S`$ for the derivative.

1. Set $`\mathrm{lo}=-L`$. Return it if $`g(\mathrm{lo})=0`$. Start $`\mathrm{hi}=\mathrm{lo}+k`$. While $`g(\mathrm{hi})\ge0`$, add $`k`$ to the upper end, allowing at most 1,000 additions.
2. Start at $`x=0.5(\mathrm{lo}+\mathrm{hi})`$. If $`g(x)=0`$, return $`x`$. If positive, replace the lower end by $`x`$, otherwise the upper end.
3. Form $`x'=x-g(x)/(-t/S)`$. Return $`x'`$ if $`\lvert x'-x\rvert\le10^{-14}x'`$. **Test convergence before testing the bracket.**
4. If $`x'`$ is strictly between the updated ends, use it as the next $`x`$. Otherwise use $`0.5(\mathrm{lo}+\mathrm{hi})`$. Repeat from the evaluation in step 2 for at most 100 iterations in total.

**Record of MDL-RAD-DETECT-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR-IQ` (default) tests power derived from the I/Q samples. |
| Domain and errors | Configured $`P_{fa}`$ outside $`[10^{-12},10^{-2}]`$ gives `E-CFG CFG_RANGE`. Invalid probability or count passed to the table constructor gives `E-RES INTERNAL`. A command needs a finite, strictly positive threshold (`E-RES SENSOR_CMD`). |
| Numerical method | N4 requires $`k\ge1`$, $`0<y<1`$ and, for $`k\ge2`$, $`y\le0.01`$. Its failures give `E-NUM` with `NUM_DOMAIN` for invalid arguments, `NUM_ETA_BRACKET` for bracket exhaustion or `NUM_ETA_ITER` for iteration exhaustion. Table construction reports them from `DISPATCHER` with `kNoTime`. |
| Deviations | PRM-002 excludes electronic countermeasures and passive dwells. PRM-619 fixes the design probability across policies. |
| Code | [detect.cpp](../../src/world/radar/detect.cpp), [gammainv.cpp](../../src/core/num/gammainv.cpp) |
| Tests | [TV-RAD-015](#tv-rad-015), [TV-RAD-016](#tv-rad-016), [TV-RAD-026](#tv-rad-026), [TV-RAD-027](#tv-rad-027) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-016"></a>REQ-RAD-016 | For directly evaluated bins the sensor shall require the statistic in [EQ-06-045](#eq-06-045) or [EQ-06-058](#eq-06-058) to exceed the command threshold. | The predicate rejects equality and accepts the next larger binary64 value at 13.815510557964274. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[REQ-RAD-016]` checks `detected` directly. |
| <a id="req-rad-017"></a>REQ-RAD-017 | Control and the sensor threshold helpers shall use [EQ-06-043](#eq-06-043) and [EQ-06-044](#eq-06-044). | All 25 integrated thresholds within $`10^{-12}`$ relative of full precision and $`5\times10^{-7}`$ absolute of the rounded table. Dwell thresholds equal `-log(pfa)`. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-015]` checks both precisions. [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm]`, EQ-08-028 case, checks the control table against full precision. |

<a id="mdl-rad-fa-v1"></a>
### MDL-RAD-FA-v1 Thermal-noise false alarms

A thermal false alarm is a detection from a bin with no contributing target in the decision interval. [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-5 and 2-7, include these detections and assign them their bin ranges [P]. With `ON` the sensor samples their number, locations and conditional channel values.

**Decision interval.** Let $`k_t`$ count the dwells in one decision, and let $`\eta_t`$ be the actual command threshold. Run `FA_SAMPLE` after the directly evaluated bins, with a fresh purpose-8 `FALSE-ALARM` stream for each row's interval. Use the master seed and run index as in [6.5.3](#653-random-number-use).

| Rule | Calls | $`k_t`$ | Command | Entity (µs) | Index |
|---|---|---|---|---|---|
| `BLAIR-OR` | One per dwell | 1 | Dwell $`i`$ | $`t_i^{tr}`$ | $`i`$ |
| `NCI` | One per look | $`k`$ | Dwell 0 | $`t_s`$ | 0 |

**Eligible bins.** Walk $`\mathcal J`$ in increasing order. Skip every bin evaluated in [6.5.3](#653-random-number-use), including the entire union for `NCI`. Compute the remaining centers with [EQ-06-035](#eq-06-035) or [EQ-06-037](#eq-06-037). Keep each bin whose center lies within the look's [receive window](04_coordinates_earth.md#eq-04-037), including its endpoints. Denote the ordered list of bin numbers by $`\mathcal E`$ and its length by $`n_e`$. The filter leaves `n_bins_gate` unchanged.
For example, with 19 empty relative bins at 90 m spacing and the gate centered 400 m below the upper receive limit, indices −9 through 4 remain. The count draw therefore uses 14 trials [D]. For a 1 ms dwell, the waveform 8 receive window can hold at most 1,354 centers spaced 90 m apart [D]. A longer dwell extends that window.

<a id="eq-06-046"></a>
**EQ-06-046 Count, conditional power and dwell allocation** [D]

```math
\begin{aligned}
p_0&=Q(k_t,\eta_t),\qquad N_{FA}\sim\mathrm{Binomial}(n_e,p_0),\\
Z\mid Z>\eta_t&\ \stackrel{d}{=}\ Q^{-1}(k_t,u\,p_0),\qquad u\sim U(0,1],\\
\Re_l&=Z\frac{x_l}{\sum_{h=0}^{k_t-1}x_h},\qquad x_l\sim\mathrm{Exp}(1)\quad(k_t>1).
\end{aligned}
```

Here $`Z`$ is the total noise power of a selected bin. Conditioning on a threshold exceedance restricts its upper-tail probability to the interval from zero to $`p_0`$. Independent exponential powers conditioned on their sum have uniform proportions on the simplex. Normalizing fresh independent exponentials gives those proportions [D]. For $`k_t=1`$ put $`\Re_0=Z`$.

**`FA_SAMPLE` procedure.** Use one stream throughout the following steps. Make each draw separately using the [stream functions](../../src/core/rng/stream.cpp).

1. Compute `p0 = q_closed(k_t, eta_t)`. Start $`S=0,t=1`$. For $`m=0,\ldots,k_t-1`$, first update `t = t*(eta_t/m)` if $`m>0`$, then add $`t`$ to $`S`$. Return `exp(-eta_t)*S` as $`p_0`$. This recurrence divides before multiplying. N4 multiplies first.
2. To draw `binomial(n_e, p0)`, run $`n_e`$ trials and count those for which `uniform01() < p0`. If $`N_{FA}=0`$, stop. The trials determine only the count. For example, 69 eligible bins at $`p_0=10^{-3}`$ give an expected count of 0.069 per decision [D].
3. Select $`N_{FA}`$ distinct positions with `choose_sorted`. Conceptually start with $`0,\ldots,n_e-1`$. At each position $`q`$ from 0 through $`N_{FA}-1`$, swap its value with the value at `uniform_int(q, n_e-1)`. Sort the selected prefix in ascending order. For each resulting position in $`\mathcal E`$, complete steps 4–6 before starting the next bin.
4. Draw `u = 1.0 - uniform01()`. For $`k_t=1`$, store `Z = eta_t - log(u)`. For larger counts, store the result of `q_inverse(k_t, u*p0)`.
5. For $`k_t>1`$, draw all $`k_t`$ exponentials in increasing $`l`$ using `-log(1.0 - uniform01())`. Start the sum $`X`$ at $`x_0`$, adding the rest from left to right. Store each power as `Z*(x[l]/X)`.
6. For each $`l`$ in order, draw the phase $`\psi_l=2\pi\,\mathrm{uniform01}()`$. Form $`a=\sqrt{2\Re_l}`$, then $`s_l=(a\cos\psi_l,a\sin\psi_l)`$ as an I/Q pair. Draw four standard normals in order for elevation I, elevation Q, bearing I and bearing Q. Append the candidate with bin number, $`k_t`$, $`Z`$, all dwell powers and all three complex samples per dwell.

**Draw counts.** Step 2 consumes exactly $`n_e`$ raw draws. Step 3 uses one accepted integer per selected bin plus any rejected draws. For a span $`d=n_e-q`$, reject raw unsigned 64-bit values below $`2^{64}\bmod d`$, then add the accepted value modulo $`d`$ to $`q`$. Steps 4–6 consume 10 more raw draws per selected bin at $`k_t=1`$, or $`1+10k_t`$ at $`k_t>1`$. These counts include two draws per normal.
**Reporting.** Selection is final. Do not repeat the threshold test. For example, a zero uniform in step 4 gives $`u=1`$ and hence $`Z=\eta_t`$ for one dwell. The two paths use the sampled values as follows.

- `BLAIR-OR` reconstructs observed power as `0.5*norm2(s)` from the complex sum, with zero noiseless power and no contributors.
- `NCI` passes the stored split powers together with the complex samples to the combined measurement. It uses the stored $`Z`$ for the correction, `snr_lin` and the range uncertainty input $`Z-k`$.

Both paths use the angle conversion for detections without a target ([6.8.4](#684-variants)) and the bin center for range. Set `TruthDet.false_alarm` and sort the complete candidate list by increasing bin before assigning detection IDs. For `BLAIR-OR` this sort is per dwell.

**Association constraints.** `IPDA-PDA` requires false alarms `ON` and opportunistic updates `OFF`. It excludes `BLAIR-OR` when the maximum dwell count for this check is at least two. Violations give `E-CFG CFG_COMBINATION`. By default, `radar_control.policy_may_change` includes `K`, so the policy can request up to `radar.max_dwells_per_look` dwells. Use that maximum even if all configured counts are one. If the scenario withholds `K`, take the largest count among the used classes and active algorithm tables, including `track_mgmt.init_dwells` when confirmation differs from `IMMEDIATE` ([CH10](10_scenarios.md)).

**Record of MDL-RAD-FA-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `OFF` (default) skips sampling false alarms because their expected count at the default gate and probability is at most $`19\times10^{-6}`$ per look under `NCI` [A] (ADR-0017). `ON` (experimental) samples the conditional noise law [D]. |
| Domain and errors | A failed multi-dwell inversion propagates the [N4 error](#mdl-rad-detect-v1) from `SENSOR` at the stream's entity time. |
| Random draws | Only `ON` opens the purpose-8 streams specified above. No `RX-NOISE` draw is needed for a sampled bin. |
| Deviations | PRM-620 omits empty-bin detections by default. PRM-702 concerns the tracker's approximate false-alarm density. |
| Code | [false_alarm.cpp](../../src/world/radar/false_alarm.cpp) |
| Tests | [TV-RAD-029](#tv-rad-029), [TV-RAD-028](#tv-rad-028) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-018"></a>REQ-RAD-018 | With `ON` the sensor shall generate sampled false alarms by [EQ-06-046](#eq-06-046) in `FA_SAMPLE` order. | At $`k_t=3`$, $`P_{fa}=10^{-6}`$, all 200,000 sampled totals exceed threshold, split sums agree within $`10^{-12}`$ relative and the conditional-mean test requires $`p>0.01`$. Paired sensor cases compare bin, power, elevation and draw counts for equality. | [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-028]` for power, [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[fa]` for repeatability and [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[fa]` for window filtering. Empirical count distribution for 69 bins — Not tested in the public suite. |

## 6.8 Monopulse angle measurements (MDL-RAD-MONOPULSE-v1)

<a id="mdl-rad-monopulse-v1"></a>
### MDL-RAD-MONOPULSE-v1 Channel I/Q, monopulse ratios, measured angles, and angular standard deviations

*Monopulse* estimates direction from a single echo. Near the beam center, the ratio of each difference channel to the sum channel ([6.5](#65-channel-voltages-and-iq-samples-signal-portion-of-mdl-rad-monopulse-v1)) varies with angular offset on that axis. For each detected bin the sensor returns bearing and elevation, their standard deviations in radians, their correlation and a domain warning flag.
The default `BLAIR-CAL` and the linear `BLAIR-SIGNAL` use the same ratios but convert them to angles and slopes differently. The experimental `GAUSS-249` draws angles around the true direction and reconstructs the ratios ([6.8.4](#684-variants)).

#### 6.8.1 Monopulse ratios and measured angles

Work in the two axis arguments of [6.4.1](#641-axis-arguments) and [6.4.7](#647-axis-arguments-for-uv-exact). On axis $`a\in\{e,b\}`$ let $`x_p^a`$ be the pointing argument and $`x_m^a`$ the measured argument. The two subscripts on $`d_{a,I}`$ select the axis and the in-phase component. $`Q`$ denotes the quadrature component. A star denotes complex conjugation.

<a id="eq-06-047"></a><a id="eq-06-048"></a>
**EQ-06-047, EQ-06-048 In-phase and corrected ratios, [Blair and Watson (1996)](C_references.md#blair1996tr), eqs. (2.41)–(2.44), (A.16) and (A.68)** [P]

```math
r_a=\frac{\mathrm{Re}(d_a s^*)}{\lvert s\rvert^2}
    =\frac{s_I d_{a,I}+s_Q d_{a,Q}}{s_I s_I+s_Q s_Q},
\qquad \hat\eta_a=\left(1+\frac{1}{2\Re}\right)r_a .
```

Here $`\Re=\lvert s\rvert^2/2`$ is the observed linear power in one dwell. The correction accounts for unknown target amplitude (source p. A-12).
`r_e_lin` and `r_b_lin` store the ratios before correction. For `NCI`, use the combined ratios and correction of [EQ-06-059](#eq-06-059) and [EQ-06-060](#eq-06-060) in both conversions.

**Linear conversion.** `BLAIR-SIGNAL` treats the corrected ratio as proportional to the angular offset (source eq. (2.40)). Use the full corrected ratio even outside the domain specified in [6.8.2](#682-estimating-angular-standard-deviation).

<a id="eq-06-049"></a><a id="eq-06-050"></a>
**EQ-06-049, EQ-06-050 Linear angle and monopulse slope, source eqs. (2.45)–(2.48)** [P]

```math
x_m^a=x_p^a+\frac{\hat\eta_a}{k_m^a},
\qquad k_m^a=k_{m0}\cos x_p^a .
```

$`k_{m0}`$ is the configured broadside slope in rad⁻¹. For all three variants under `BE-SEPARABLE`, $`x_p^b=\hat B`$ and $`x_p^e=\hat E-e_b`$. Return $`b_m=x_m^b`$ and $`e_m=x_m^e+e_b`$. Under `UV-EXACT` use the pointing arguments of [EQ-06-026](#eq-06-026) and convert the result by [6.8.3](#683-converting-uv-exact-measured-angles).

**Calibrated conversion.** A single slope cannot reproduce the pattern ratio over the whole beam, even without noise. For example, point the default pattern at bearing 0° and elevation 15°, place the target at bearing 0.5° and the same elevation, and use a noiseless echo of amplitude $`\Gamma=10^9`$. The linear conversion then gives a bearing error of about −0.465 mrad [D]. Away from broadside, even the ratio at the pointing direction can be nonzero. `BLAIR-CAL` inverts the pattern ratio itself [A] (ADR-9029).

<a id="eq-06-088"></a>
**EQ-06-088 Error function and local slope** [D]

```math
\eta_a(x;p)=\frac{D_a(x,p)}{S_a(x,p)},\qquad
\kappa_a(x;p)=\frac{D'_a(x,p)}{S_a(x,p)}
              -\eta_a(x;p)\frac{S'_a(x,p)}{S_a(x,p)} .
```

Fix $`p=x_p^a`$. $`S_a`$ and $`D_a`$ are the axis sum and difference from [EQ-06-020](#eq-06-020). Primes denote derivatives with respect to target argument $`x`$ at fixed $`p`$ ([EQ-06-091](#eq-06-091)). Set the common normalization constant $`c_N`$ to 1 in both evaluations. Its scale cancels. $`\eta_a`$ is an axis response, distinct from the detection threshold $`\eta`$. The slope $`\kappa_a`$ in rad⁻¹ is distinct from the element coefficient $`\kappa`$ in [EQ-06-017](#eq-06-017).

<a id="eq-06-089"></a>
**EQ-06-089 Inverse and tangent continuation** [A] to keep the conversion continuous at the two limits

```math
\begin{aligned}
t&=\begin{cases}
\hat\eta_a & \lvert\hat\eta_a\rvert<2,\\
\mathrm{copysign}(2,\hat\eta_a) & \text{otherwise},
\end{cases}\\
\eta_a(x_*;p)&=t,\qquad
x_m^a=\begin{cases}
x_* & \lvert\hat\eta_a\rvert<2,\\
x_*+(\hat\eta_a-t)/\kappa_a(x_*;p)&\text{otherwise}.
\end{cases}
\end{aligned}
```

Find $`x_*`$ on the increasing branch through $`p`$ with $`S_a>0`$. At and beyond either limit, $`x_*`$ is the edge angle. Return the slope at $`x_*`$ in both cases. The excess beyond the limit still changes the reported angle.

1. Reject a nonfinite corrected ratio. At $`p`$ require positive sum and $`\lvert\eta_a(p;p)\rvert<2`$. If the ratio there equals $`t`$, return $`p`$ exactly after checking for a finite positive slope.
2. Let $`g`$ be +1 if $`t>\eta_a(p;p)`$ and −1 otherwise. Set the step to $`0.25\,(\mathrm{deg\_to\_rad}(\theta_{sq0})/\cos p)`$ using the configured broadside squint in degrees. Probe $`p+g(q\,\mathrm{step})`$ for $`q=1,\ldots,64`$. Require positive sum, finite ratio and a strict increase in $`g\eta_a`$ at each probe. Stop at the first $`g\eta_a\ge gt`$. Failure to reach it fails the conversion.
3. Order that probe and its predecessor by angle as $`l,h`$, with ratios $`y_l,y_h`$. Start at $`x=l+(t-y_l)((h-l)/(y_h-y_l))`$. If this is outside the open bracket, use $`l+0.5(h-l)`$.
4. In each of at most 200 iterations, require finite ratio and finite positive slope at $`x`$. Form $`f=\eta_a(x;p)-t`$. If $`\lvert f\rvert\le10^{-12}\max(1,\lvert t\rvert)`$, check that a crossing lies within $`2.5\times10^{-13}`$ rad. Accept zero residual immediately. Otherwise step that distance toward the root, left for $`f>0`$, right for $`f<0`$. Accept $`x`$ if the probe reaches or passes the bracket boundary, or its ratio reaches or passes $`t`$ in that direction.
5. If the estimate did not pass, replace $`l`$ by $`x`$ for $`f<0`$ and $`h`$ by $`x`$ otherwise. Try $`x-f/\kappa_a(x;p)`$ strictly inside the updated bracket. Use its midpoint by the same formula otherwise. Exhausting the iterations or obtaining a nonfinite final angle fails the conversion.

Evaluate the elevation-like axis and then the bearing-like axis. Check both results before computing either uncertainty. A failed conversion stops measurement assembly.

#### 6.8.2 Estimating angular standard deviation

[Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-12, give a domain of observed SNR above 3 dB and ratio magnitude below 2 [P]. PHAROS uses the corrected ratio for the domain flag. It clips the **uncorrected** input only in the uncertainty calculation [A] to bound the ratio term while retaining the measured offset (ADR-0041).

<a id="eq-06-052"></a>
**EQ-06-052 Ratio cap and domain warning** [A] to flag extrapolation and UV rescaling

```math
\begin{aligned}
r_{a,c}&=\mathrm{copysign}\big(\min(\lvert r_a\rvert,r_{max}),r_a\big),\\
\mathrm{domain\_warn}&=(\lvert\hat\eta_e\rvert\ge2)\lor
(\lvert\hat\eta_b\rvert\ge2)\lor\mathrm{shrunk}.
\end{aligned}
```

The reference key `radar.monopulse.r_max_lin` sets $`r_{max}`$. The warning boundary remains 2. Observed power alone never sets the flag. `shrunk` is true only for the radial rescaling in [6.8.3](#683-converting-uv-exact-measured-angles).
For each flagged detection the sensor emits one `W-MONODOMAIN` at look end. For example, with the beam on broadside and a noiseless echo at a [2.5° bearing offset](../../tests/unit/radar/test_sensor_cases.cpp), the detection retains a bearing ratio of about 4.66218 and raises one warning.

<a id="eq-06-051"></a>
**EQ-06-051 Single-dwell standard deviation with the linear slope, source eqs. (2.49)–(2.50)** [P] + [A] for the cap in [EQ-06-052](#eq-06-052)

```math
\hat\sigma_a=\frac{1}{k_m^a\sqrt{2\Re}}
              \left(1+\frac{1}{2\Re}\right)
              \sqrt{1+\frac{r_{a,c}^2}{4\Re}} .
```

The key `radar.monopulse.sigma_model` selects the ratio term in the standard deviation. The default `BLAIR-249` gives [EQ-06-051](#eq-06-051) for one dwell. The experimental `OFFAXIS` includes the effect of sum-channel noise. Both use the statistic $`\Xi=\Re`$ and multiplicity $`m=1`$ for one dwell, or the summed power $`\Xi=Z`$ and $`m=k`$ for a combined bin. Clip the supplied ratio $`r`$ by [EQ-06-052](#eq-06-052) and set $`F=1+m/(2\Xi)`$.

<a id="eq-06-084"></a>
**EQ-06-084 Angular uncertainty by ratio model** [D] + [A] to use mean power for the correction and total power for the leading factor

```math
\begin{aligned}
\beta_a&=\begin{cases}
\sqrt{1+((m\,r_{a,c})r_{a,c})/(4\Xi)} & \text{BLAIR-249},\\
\sqrt{1+(F r_{a,c})^2} & \text{OFFAXIS},
\end{cases}\\
\varsigma_a(\Xi,r;m)&=\left(\frac{1}{k_m^a\sqrt{2\Xi}}\,F\right)\beta_a .
\end{aligned}
```

Form the reciprocal first, multiply by $`F`$ and then by $`\beta_a`$. For `OFFAXIS` form $`F r_{a,c}`$ once and square it.
To see how `OFFAXIS` propagates noise [D], take a noiseless sum $`\alpha`$ and real ratio $`y`$. Write $`s=\alpha+w_s`$ and $`d=y\alpha+w_d`$. To first order the ratio error is $`\mathrm{Re}((w_d-yw_s)\alpha^*)/\lvert\alpha\rvert^2`$. Independent equal-variance channel noise gives a variance factor $`1+y^2`$. PHAROS substitutes $`F r_{a,c}`$ for $`y`$. This error relative to truth differs from the conditional variance at fixed observed amplitude in source eqs. (A.64)–(A.66).

<a id="eq-06-090"></a>
**EQ-06-090 Calibrated angular standard deviation** [D]

```math
\hat\sigma_a=\left(\frac{1}{\kappa_a(x_*;p)\sqrt{2\Xi}}\,F\right)\beta_a .
```

`BLAIR-CAL` uses the local or edge slope from [EQ-06-089](#eq-06-089) with the same ratio model. For `BE-SEPARABLE`, return the two axis standard deviations directly and set `rho_be` to zero.

#### 6.8.3 Converting `UV-EXACT` measured angles

For every variant, let $`\theta_u=x_m^b`$ and $`\theta_v=x_m^e`$ be the measured axis angles. Let $`\hat\sigma_u,\hat\sigma_v`$ be their standard deviations. Convert both the angles and their uncertainty to bearing and elevation.

1. Form $`u=\sin\theta_u`$ and $`v=\sin\theta_v`$, set `shrunk` to false and compute $`r^2=u u+v v`$. If $`r^2>1-2\times10^{-12}`$, compute $`\sqrt{1-2\times10^{-12}}/\sqrt{r^2}`$ with **two separate square roots**. Multiply $`u`$ and $`v`$ by this factor and set `shrunk` true [A] to keep the point inside the UV disk (ADR-0063).
2. At the resulting pair, call `uv_to_be` ([EQ-04-016](04_coordinates_earth.md#eq-04-016)) and then `jac_be_wrt_uv` ([EQ-04-035](04_coordinates_earth.md#eq-04-035)). Both apply their own domain checks. They give $`(b_m,e_m)`$ and the Jacobian $`J_g=\mathbf J_{BE,UV}`$. Propagate any `GEO_UV_EDGE` or `GEO_ZENITH` exception from these functions.
3. Without rescaling, use $`c_u=\cos\theta_u`$ and $`c_v=\cos\theta_v`$. After rescaling use $`c_u=\cos(\arcsin u)`$ and $`c_v=\cos(\arcsin v)`$ at the rescaled point.

<a id="eq-06-053"></a>
**EQ-06-053 Covariance in bearing and elevation** [D]

```math
\begin{aligned}
J&=J_g\,\mathrm{diag}(c_u,c_v),\qquad
A=\hat\sigma_u^2,\quad C=\hat\sigma_v^2,\\
(C_{BE})_{ij}&=(J_{i0} A)J_{j0}+(J_{i1} C)J_{j1},\\
\hat\sigma_b&=\sqrt{(C_{BE})_{00}},\qquad
\hat\sigma_e=\sqrt{(C_{BE})_{11}},\qquad
\rho_{be}=\frac{(C_{BE})_{01}}{\hat\sigma_b\hat\sigma_e}.
\end{aligned}
```

Output indices 0 and 1 denote bearing and elevation. For each row of $`J_g`$ in order, multiply the first entry by $`c_u`$ and the second by $`c_v`$. Then compute $`A`$, $`C`$ and the covariance entries 00, 01 and 11 in that order.

For example, with a 15° face tilt, start from 40.5° bearing and 35.3° elevation. The axis angles are about 32.008088° and 23.424829°. Axis standard deviations of 1.5 and 2.0 mrad give 2.189138 and 1.884826 mrad in bearing and elevation, with correlation 0.378870 [D].

#### 6.8.4 Variants

**Gaussian comparison.** `GAUSS-249` draws each angle around the true direction of the [origin target](#eq-06-040) $`n_j^*`$. Its standard deviation uses the noiseless channel sums of **all** contributors and the observed power. If there is no origin target or the noiseless sum-channel power over the decision interval is zero, the sensor uses `BLAIR-SIGNAL` with the observed samples. This includes sampled false alarms. `BLAIR-CAL` uses its own conversion even for sampled false alarms.

<a id="eq-06-054"></a>
**EQ-06-054 Gaussian angle for one dwell** [A] to compare signal processing with additive angle error (ADR-0063)

```math
r_a^{(0)}=\frac{\mathrm{Re}(\bar d_a\bar s^*)}{\lvert\bar s\rvert^2},\qquad
\hat\sigma_{g,a}=\varsigma_a(\Re,r_a^{(0)};1),\qquad
x_m^a=x^a_{t,n_j^*}+\hat\sigma_{g,a}z_a .
```

Bars denote the noiseless sums of [6.5.2](#652-channel-samples). $`x^a_{t,n_j^*}`$ is the target's true axis argument. $`z_e,z_b`$ are the in-phase values $`w_{eI},w_{bI}`$ already drawn for the difference channels. Transform the generating standard deviations with the angles.

<a id="eq-06-086"></a>
**EQ-06-086 Gaussian angle for a combined bin** [A] to center the error on the mean direction over the target's lifetime within the look

```math
\begin{aligned}
\bar r_a^{(0)}&=\frac{\sum_i\mathrm{Re}(\bar d_{a,i}\bar s_i^*)}
                        {\sum_i\lvert\bar s_i\rvert^2},\qquad
\hat\sigma_{g,a}=\varsigma_a(Z,\bar r_a^{(0)};k),\\
x_m^a&=\frac{\sum_{i\in\mathcal I}x^a_{t,n_j^*}(t_i^{tr})}{\lvert\mathcal I\rvert}
         +\hat\sigma_{g,a}z_a .
\end{aligned}
```

Sum the channel terms over all dwells. $`\mathcal I`$ contains each dwell whose truth time lies in the target's lifetime, even when it contributed to another bin or none. Use $`z_a`$ from dwell 0, even when the target first contributes later.
In both Gaussian paths reconstruct $`r_a=k_m^a(x_m^a-x_p^a)/F`$ and then $`\hat\eta_a=F r_a`$ **before** converting coordinates. Apply [EQ-06-052](#eq-06-052) to those corrected ratios and the rescaling flag.

| Key | Symbol | Meaning | Unit | Type | Default | Allowed range | Source | Tag | Layer |
|---|---|---|---|---|---|---|---|---|---|
| `radar.monopulse.km0_prad` | $`k_{m0}`$ | Broadside slope for linear and Gaussian conversion | rad⁻¹ | `float64` | 48.0 | (0, inf) | [Blair and Watson (1996)](C_references.md#blair1996tr), eqs. (2.47)–(2.48) | [P] | `REFERENCE` |
| `radar.monopulse.r_max_lin` | $`r_{max}`$ | Cap to limit uncertainty outside the source domain | — | `float64` | 2.0 | (0, inf) | Source p. 2-12, ADR-0041 | [A] | `REFERENCE` |
| `radar.monopulse.sigma_model` | — | Ratio term to compare the source estimate with first-order propagation | — | `enum{BLAIR-249, OFFAXIS}` | BLAIR-249 | — | Source eqs. (2.49)–(2.50) | [A] | `REFERENCE` |

**Record of MDL-RAD-MONOPULSE-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR-CAL` (default) requires `BLAIR-PI`, 55 elements per side and 0.9° broadside squint. `BLAIR-SIGNAL` accepts other shapes with `BLAIR-PI`. `GAUSS-249` (experimental) accepts either pattern. |
| Domain and errors | Incompatible configuration gives `E-CFG CFG_COMBINATION`. Calibration failure gives `E-NUM RAD_MONO_CAL` at look end. |
| Deviations | PRM-003 omits multipath and clutter. PRM-007 uses source eqs. (2.49)–(2.50) for the figure 2.5 comparison. PRM-621 specifies out-of-domain handling. PRM-627 uses calibrated angles and slopes. |
| Code | [monopulse.cpp](../../src/world/radar/monopulse.cpp), [monopulse.hpp](../../src/world/radar/monopulse.hpp) and [look_combine.cpp](../../src/world/radar/look_combine.cpp) |
| Tests | [TV-RAD-011](#tv-rad-011), [TV-RAD-022](#tv-rad-022), [TV-RAD-023](#tv-rad-023), [TV-RAD-024](#tv-rad-024), [TST-RAD-011](#tst-rad-011) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-019"></a>REQ-RAD-019 | `BLAIR-SIGNAL` shall use [EQ-06-047](#eq-06-047) through [EQ-06-050](#eq-06-050) for a dwell and [EQ-06-084](#eq-06-084) for uncertainty. | Tabulated deviations within 0.0001 mrad. Bonferroni-adjusted $`p>0.01`$ for four simulated cases. With a changed slope and cap, the bearing and deviation equal the values computed from the new settings. | [test_monopulse.cpp](../../tests/unit/radar/test_monopulse.cpp) `[TV-RAD-022]`, [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-023]` and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[radar][sensor][REFERENCE]` |
| <a id="req-rad-020"></a>REQ-RAD-020 | The sensor shall apply [EQ-06-052](#eq-06-052) to the ratio used for uncertainty and report one `W-MONODOMAIN` per detection satisfying [EQ-06-052](#eq-06-052). | At 2.5° offset, one warning and the default capped uncertainty. UV rescaling is checked separately. | [test_monopulse.cpp](../../tests/unit/radar/test_monopulse.cpp) `[REQ-RAD-020]`, `[UV-EXACT]` and [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor]` |
| <a id="req-rad-035"></a>REQ-RAD-035 | `BLAIR-CAL` shall convert the unclipped corrected ratio by [EQ-06-088](#eq-06-088) and [EQ-06-089](#eq-06-089) and report uncertainty by [EQ-06-090](#eq-06-090). | Reference angles within $`10^{-12}`$ rad and slopes within $`10^{-10}`$ relative. Return pointing exactly for its own ratio. Single-dwell deviations within $`10^{-7}`$ relative in the slope test. | [test_monopulse_cal.cpp](../../tests/unit/radar/test_monopulse_cal.cpp) `[BLAIR-CAL]` |

## 6.9 Combining dwells in a look (MDL-RAD-LOOKCOMB-v1)

<a id="mdl-rad-lookcomb-v1"></a>
### MDL-RAD-LOOKCOMB-v1 Dwell combination and combined measurements

[Section 6.7](#mdl-rad-detect-v1) gives the decision interval, statistic and threshold for each rule. Both rules deliver their measurements at look end, but they differ in what they return.

| Property | `BLAIR-OR` | `NCI` |
|---|---|---|
| Output and order | `dwells[i].det`, by dwell then increasing bin | `look_det`, by increasing bin |
| Detection key and `k_int` | That dwell's key and 1 | First dwell's key and $`k`$ |
| Angle | One dwell's ratios or Gaussian measurement | Combined ratios or one Gaussian measurement about mean live truth |
| `t_meas_us` | Dwell truth time $`t_i^{tr}`$ | Mean of all dwell starts, rounded down to whole µs |

#### 6.9.1 `BLAIR-OR` (source combination, validation variant)

<a id="eq-06-057"></a>
**EQ-06-057 Per-dwell decision, [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and 5-1** [P]

```math
\text{detect in dwell }i\text{ at bin }j\quad\Longleftrightarrow\quad\Re_{ij}>\eta .
```

For a bin with a contributor, compare the power from [EQ-06-033](#eq-06-033) with the commanded threshold and use [6.8](#68-monopulse-angle-measurements-mdl-rad-monopulse-v1) for each detection. Add any sampled false alarms from [6.7](#67-detection-mdl-rad-detect-v1-mdl-rad-fa-v1). A look counts as successful in the probability calculation if **any** dwell detects the target. The sensor keeps **every** detection.
For example, a [three-dwell look](../../tests/unit/radar/test_sensor.cpp) with a return above threshold in the same bin each time yields three detections.

#### 6.9.2 `NCI` (model default)

<a id="eq-06-058"></a>
**EQ-06-058 Noncoherent decision by square-law integration, [Shnidman (2002)](C_references.md#shnidman2002required), eqs. (1)–(7)** [P]

```math
Z_j=\sum_{i=0}^{k-1}\Re_{ij},\qquad
\text{detect at bin }j\quad\Longleftrightarrow\quad Z_j>\eta_k .
```

Use the union of bin numbers with contributors in any dwell. Within that union, a dwell without a contribution to $`j`$ still supplies noise to $`Z_j`$. Outside the union the false-alarm rule of [6.7](#67-detection-mdl-rad-detect-v1-mdl-rad-fa-v1) applies once for the look.

[`FINISH_NCI`](#6133-execution-procedure) gives the order of operations for one bin. The equations below omit the bin index $`j`$.

<a id="eq-06-059"></a>
**EQ-06-059 Combined monopulse ratio** [D] + [A] to weight dwells by observed power (ADR-0049)

```math
\bar r_a=\frac{\sum_i\mathrm{Re}(d_{a,i}s_i^*)}{\sum_i\lvert s_i\rvert^2}.
```

Sum each set of terms in increasing dwell order, starting from zero, then divide once. Recompute the denominator from the samples, including for a sampled false alarm. When all individual ratios exist, substitution of [EQ-06-047](#eq-06-047) gives $`\sum_i\Re_i r_{a,i}/Z`$ in exact arithmetic. The cross-product form also works when one $`s_i`$ is zero. The weighting adapts [Blair and Watson (1996)](C_references.md#blair1996tr), eqs. (A.53)–(A.54), p. A-10, from bins to dwells [B].

For example, suppose the sum samples for two dwells are 0 and 6, both real, and the corresponding bearing differences are 1 and 3. Then $`Z=18`$ and $`\bar r_b=18/36=0.5`$. Although the first dwell alone has no defined ratio, [EQ-06-059](#eq-06-059) still gives a combined ratio.

<a id="eq-06-060"></a>
**EQ-06-060 Combined correction and linear-slope uncertainty** [A] to retain the single-dwell correction at the mean observed power (ADR-0049)

```math
\hat\eta_a=\left(1+\frac{k}{2Z}\right)\bar r_a,\qquad
\hat\sigma_a=\varsigma_a(Z,\bar r_a;k) .
```

The correction adapts the use of mean power in source eqs. (2.51)–(2.57) [B]. Use the first expression for both signal conversions. `BLAIR-SIGNAL` uses the second expression and [EQ-06-049](#eq-06-049). `BLAIR-CAL` uses [EQ-06-089](#eq-06-089) and [EQ-06-090](#eq-06-090). At fixed $`Z`$ and zero ratio, increasing $`k`$ increases the correction factor in the reported standard deviation [D].

The correction can leave a bias at low SNR. For example, in [TV-RAD-025](#tv-rad-025), with SW0, three dwells at 8 dB each in the target direction and a 0.6° bearing offset, the corrected bearing ratio in detected looks [averages](../../results/VALIDATION/unit_tests.txt) about 0.874 of its noiseless value [D].

#### 6.9.3 Unit of application for $`P_{fa}`$

<a id="eq-06-061"></a>
**EQ-06-061 Design probability per decision** [A] to hold the noise-only probability fixed for each threshold comparison (ADR-0042)

```math
P_{fa,d}=P_{fa},\qquad \eta=-\ln P_{fa,d},\qquad
\eta_k=Q^{-1}(k,P_{fa}) .
```

Under `BLAIR-OR`, $`P_{fa,d}`$ applies to each dwell, so there are $`k`$ decisions per bin. Under `NCI`, $`P_{fa}`$ applies to the sum. [Section 6.7](#mdl-rad-detect-v1) gives the thresholds and an example.

#### 6.9.4 Test vector: look $`P_d`$ at 100 km

For waveform 8, 1 m² mean RCS, `PUBLISHED` link constant and unit pattern gain, the mean linear signal SNR at 100 km is 53.86117813475789. At $`P_{fa}=10^{-6}`$, [TV-RAD-017](#tv-rad-017) gives these look detection probabilities [D]. With independent illuminations, `SW3` shares a sample across dwells and `SW4` draws per dwell ([MDL-TGT-RCSFLUCT-v1](05_target_models.md#mdl-tgt-rcsfluct-v1)).

| Fluctuation | Rule | $`k=1`$ | $`k=3`$ | $`k=5`$ |
|---|---|---:|---:|---:|
| SW3 | `BLAIR-OR` | 0.900619 | 0.947030 | 0.959908 |
| SW3 | `NCI` | 0.900619 | 0.978733 | 0.989674 |
| SW4 | `BLAIR-OR` | 0.900619 | 0.999018 | 0.999990 |
| SW4 | `NCI` | 0.900619 | 0.999836 | 1.000000 |

The entries are rounded to six decimal places. [The full test](../../tests/unit/radar/test_detect_pd.cpp) includes SW1 and a separate SW0 check. For the inverse question, [TV-RAD-018](#tv-rad-018) gives the per-dwell SNR required for SW3 to reach $`P_d=0.9`$ with either rule. Section [6.10](#610-analytical-detection-probability-mdl-rad-pdcalc-v1) defines the calculation.

**Record of MDL-RAD-LOOKCOMB-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `NCI` (default) integrates before the decision. The [benchmark preset](../../presets/blair96_radar.toml) selects `BLAIR-OR` (validation). |
| Domain and errors | 1 through the configured maximum of at most 5 dwells. Invalid commands, including unequal `NCI` fields outside `key`, give `E-RES SENSOR_CMD` ([6.13.1](#6131-boundary-types)). The association conflicts in [6.7](#mdl-rad-fa-v1) give `E-CFG CFG_COMBINATION`. |
| Deviations | PRM-622 selects noncoherent integration by default. PRM-516 specifies RCS sharing within a look. |
| Code | [look_combine.cpp](../../src/world/radar/look_combine.cpp) and [radar_sensor.cpp](../../src/world/radar/radar_sensor.cpp) |
| Tests | [TV-RAD-017](#tv-rad-017), [TV-RAD-025](#tv-rad-025), [TV-RAD-026](#tv-rad-026) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-021"></a>REQ-RAD-021 | Under `BLAIR-OR`, the sensor shall return every threshold-exceeding bin measurement in dwell order then increasing bin number. | Three strong returns in three dwells give one detection per dwell with the matching index and time. | [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-021]` |
| <a id="req-rad-022"></a>REQ-RAD-022 | Under `NCI`, the sensor shall make one decision per evaluated bin by [EQ-06-058](#eq-06-058) and return one measurement per detected bin using [6.9.2](#692-nci-model-default) and the selected [6.8](#68-monopulse-angle-measurements-mdl-rad-monopulse-v1) conversion. | Four dwells give one detection with the exact summed statistic. Ratio forms agree within $`4.5\times10^{-16}`$ on the sample. For three noiseless Gaussian dwells both mean angles compare equal and bearing deviation agrees within $`10^{-12}`$ relative. | [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) and [test_monopulse.cpp](../../tests/unit/radar/test_monopulse.cpp) `[REQ-RAD-022]`, [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-025]` and [test_monopulse_cal.cpp](../../tests/unit/radar/test_monopulse_cal.cpp) `[BLAIR-CAL]` |
| <a id="req-rad-024"></a>REQ-RAD-024 | Radar control shall apply the design false-alarm probability to each decision by [EQ-06-061](#eq-06-061). | For the five tested probabilities and $`k=1`$ through 5 the tracking table gives exactly `-log(pfa)` under `BLAIR-OR` and the reference threshold within $`10^{-12}`$ relative under `NCI`. | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm]` and [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[REQ-RAD-024]` |

## 6.10 Analytical detection probability (MDL-RAD-PDCALC-v1)

<a id="mdl-rad-pdcalc-v1"></a>
### MDL-RAD-PDCALC-v1 Analytical $`P_d`$ and required SNR

For one target that stays in a given bin, $`P_d`$ is the probability that the look detects it. The test reference computes this probability from the mean signal SNR per dwell and inverts it to find the SNR required for a specified $`P_d`$.

| Where | Calculation |
|---|---|
| Sensor during a run | Compares a statistic from noisy channel samples with the command threshold ([6.9](#69-combining-dwells-in-a-look-mdl-rad-lookcomb-v1)). |
| [Planning](../../src/control/plan/plan_pd.cpp) and [cue generation](05_target_models.md#mdl-tgt-cue-v1) | Use the [numerical service](../../src/core/num/pd_series.cpp) INF-NUM-v1 N5, [CH03 3.10.5](03_execution_semantics.md#3105-n5-pd-mixture-series-detection-probability). |
| [Radar tests](../../tests/unit/radar/pdcalc_oracle.hpp) | Use the series and quadrature below to check N5 and supply expected detection rates (ADR-9006). |

Use the same mean linear signal SNR $`\bar S`$ for every dwell, including the applicable gain and losses. The other inputs to `pd_look` are the dwell count $`k`$, the design false-alarm probability $`P_{fa}`$ per decision, the [fluctuation case](05_target_models.md#mdl-tgt-rcsfluct-v1) SW0 through SW4 and the look rule.

#### 6.10.1 The $`\chi^2`$ formulation

Let $`x_i`$ be the signal SNR before receiver noise in dwell $`i`$ and $`X=\sum_i x_i`$. Given $`X`$, twice the observed sum $`2Z`$ has a noncentral chi-square distribution with $`2k`$ degrees of freedom and noncentrality $`2X`$ [Shnidman (2002)](C_references.md#shnidman2002required), eq. (2), p. 1059 [P]. The equivalent mixture uses an integer count $`J`$.

<a id="eq-06-062"></a>
**EQ-06-062 Poisson mixture** [D]

```math
J\mid X\sim\mathrm{Poisson}(X),\qquad
Z\mid (J,X)\sim\mathrm{Gamma}(k+J,1).
```

Gamma arguments are shape and scale. For fluctuating targets, the shape of the total signal depends on whether the dwells share a sample.

<a id="eq-06-063"></a>
**EQ-06-063 Distribution of signal SNR, source eqs. (3)–(4), pp. 1059–1060** [P]

```math
\bar X=k\bar S,\quad
K=\begin{cases}
\infty & \text{SW0},\\
1 & \text{SW1},\\
k & \text{SW2},\\
2 & \text{SW3},\\
2k & \text{SW4},
\end{cases}
\qquad
X\sim\mathrm{Gamma}(K,\bar X/K)\quad (K<\infty,\ \bar X>0).
```

SW0 fixes $`X=\bar X`$. When $`\bar S=0`$, take $`X=0`$ in every case.

#### 6.10.2 `EXACT`: `NCI` series

For fixed $`J`$, the gamma upper tail equals the probability that a Poisson variable of mean $`\eta_k`$ is less than $`k+J`$. Sum first over this Poisson variable. Its mass at $`m`$ is $`\pi_m`$. Write $`\rho_\ell=\Pr(J=\ell)`$.

<a id="eq-06-064"></a>
**EQ-06-064 Look detection by noncoherent integration, [Shnidman (2002)](C_references.md#shnidman2002required), eqs. (6)–(7), p. 1059** [P]

```math
P_d^{NCI}=\sum_{m=0}^{\infty}\pi_m S_J(m-k),\qquad
S_J(j)=\begin{cases}
1 & j<0,\\
1-\sum_{\ell=0}^j\rho_\ell & j\ge0 .
\end{cases}
```

<a id="eq-06-065"></a>
**EQ-06-065 Probability recurrences** [D]

```math
\begin{aligned}
\pi_0&=e^{-\eta_k},&
\pi_m&=\pi_{m-1}(\eta_k/m),\quad m\ge1,\\
\rho_0&=\begin{cases}
e^{-\bar X}&K=\infty,\\
(K/(K+\bar X))^K&K<\infty,
\end{cases}&
\rho_{\ell+1}&=\begin{cases}
(\rho_\ell\bar X)/(\ell+1)&K=\infty,\\
((\rho_\ell(K+\ell))/(\ell+1))q&K<\infty .
\end{cases}
\end{aligned}
```

For finite $`K`$, compute $`q=\bar X/(K+\bar X)`$ and initialize $`\rho_0`$ with `pow`. For SW0 with $`\bar X\ge745`$, initialize $`\rho_0`$ to zero to avoid a vanishing exponential.

1. Obtain $`\eta_k`$ from `q_inverse`. Require $`\eta_k\le39.24`$ for the series. Set $`M=\lceil\eta_k+12\sqrt{\eta_k}+30\rceil`$ [A] to truncate the upper Poisson tail (ADR-0062).
2. Start the total and the cumulative mass of $`J`$ at zero. For $`m=0,\ldots,M`$ in order, use $`\pi_0`$ first and update $`\pi_m`$ before each later term.
3. For $`j=m-k<0`$, add $`\pi_m`$. Otherwise extend the cumulative mass through index $`j`$, adding each $`\rho_\ell`$ only once in increasing order. Multiply $`\pi_m`$ by the larger of zero and one minus that cumulative mass, and add the product.
4. Clamp the total to $`[0,1]`$ using `fmin(fmax(total, 0), 1)`.

#### 6.10.3 `EXACT`: `BLAIR-OR`

Use the dwell threshold $`\eta=-\ln P_{fa}`$. Let $`p_0(x)`$ be the SW0 series of [6.10.2](#6102-exact-nci-series) for $`k=1`$, $`\bar X=x`$ and threshold $`\eta`$. Use the following two closed forms for single-dwell fluctuation.

<a id="eq-06-066"></a>
**EQ-06-066 One dwell with SW1 or SW3, [van Keuk and Blackman (1993)](C_references.md#vankeuk1993phased), eq. (5) for SW1** [D] + [P] for SW1

```math
P_1(\bar S)=e^{-\eta/(1+\bar S)},\qquad
P_3(\bar S)=e^{-\eta/(1+h)}
\left(1+\frac{\eta h}{(1+h)(1+h)}\right),\qquad h=\bar S/2 .
```

For independent dwell outcomes, use $`H(p)=1-(1-p)^k`$, evaluated with `pow`. With SW1 or SW3, first condition on the shared signal value $`x`$. Receiver noises remain independent, so the conditional probability is $`f(x)=H(p_0(x))`$.

<a id="eq-06-067"></a>
**EQ-06-067 At least one dwell detection** [D]

```math
P_d^{OR}=\begin{cases}
H(p_0(\bar S))&\text{SW0},\\
H(P_1(\bar S))&\text{SW2},\\
H(P_3(\bar S))&\text{SW4},\\
\mathbb E_x[f(x)]&\text{SW1 or SW3},\quad x\sim\mathrm{Gamma}(K,\theta).
\end{cases}
```

For a mean below $`10^{-300}`$, return $`H(e^{-\eta})`$ directly for all cases. Otherwise the expectation uses $`K=1`$ for SW1 or 2 for SW3, with $`\theta=\bar S/K`$. The test helper uses quadrature for these two cases even for one dwell.

**Quadrature.** Start with 11 panels up to $`x_c=\eta+10\sqrt{\eta}+10`$. At low mean SNR the density concentrates near zero. Halve the first panel repeatedly until its width is at most $`\theta`$. For the resulting $`N`$ panels, set $`e_0=0`$ and $`e_p=x_c 2^{p-N}`$ for $`p=1,\ldots,N`$. In panel $`p`$, put $`a=e_{p-1}`$, $`b=e_p`$ and $`h_p=0.5(b-a)`$. With Gauss–Legendre nodes $`t_\nu`$ and weights $`w_\nu`$, the evaluation point is $`\xi_{p\nu}=h_p t_\nu+0.5(b+a)`$. The tail uses Gauss–Laguerre nodes $`y_\nu`$ and weights $`\omega_\nu`$ for weight $`e^{-y}`$.

<a id="eq-06-068"></a>
**EQ-06-068 Shared-signal expectation** [A] to resolve the low end with short panels and integrate the remaining tail (ADR-0062)

```math
\begin{aligned}
g(x)&=\exp((K-1)\ln x-x/\theta-K\ln\theta),\quad x>0,\\
L&=\exp(-x_c/\theta-K\ln\theta)\,\theta,\qquad x_\nu=x_c+\theta y_\nu,\\
\mathbb E_x[f(x)]&\approx
\sum_{p=1}^{N}\sum_{\nu=1}^{16} h_p w_\nu f(\xi_{p\nu})g(\xi_{p\nu})
+\sum_{\nu=1}^{32} L\omega_\nu f(x_\nu)x_\nu^{K-1}.
\end{aligned}
```

Here $`g`$ is the gamma density. Use the [binary64 nodes and weights](../../tests/unit/radar/pdcalc_oracle.cpp) in the order given.
Start one total at zero and add each term left to right, in panel and then node order. Continue into the tail in array order, using 1 or $`x_\nu`$ for the last factor. Clamp the result as in [6.10.2](#6102-exact-nci-series).

**Low-SNR check.** For one dwell at $`P_{fa}=10^{-6}`$, [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) compares SW1 and SW3 with [EQ-06-066](#eq-06-066) at mean SNRs of $`10^{-7},10^{-4},10^{-3}`$ and at and below the zero-mean cutoff. The absolute tolerance is $`10^{-10}`$.

#### 6.10.5 Required SNR

<a id="eq-06-072"></a>
**EQ-06-072 Inverse detection probability** [D]

```math
P_d(\bar S_{req})=P_d^*,\qquad
s_{req}=10\log_{10}\bar S_{req}\quad\text{in dB}.
```

Hold the other inputs fixed. At each trial level $`s`$ in dB, `req_snr_db` evaluates $`P_d`$ at `pow(10.0, s / 10.0)`. The reference always starts with $`l=-30`$ and $`h=80`$ dB. The lower endpoint probability must be below $`P_d^*`$ and the upper one above $`P_d^*`$, or the calculation throws `std::runtime_error`. While $`h-l>10^{-9}`$ dB, evaluate the midpoint $`s=l+0.5(h-l)`$. Replace $`l`$ by $`s`$ if the probability is below $`P_d^*`$, and $`h`$ by $`s`$ otherwise. Return the final midpoint.

For example, for SW3 at $`P_{fa}=10^{-6}`$ and $`P_d^*=0.9`$, [TV-RAD-018](#tv-rad-018) gives 17.296 dB for one dwell with either rule. For five dwells the per-dwell figures are 11.759 dB for `NCI` and 14.978 dB for `BLAIR-OR`. Against MATLAB `detectability`, the [recorded](../../results/VALIDATION/unit_tests.txt) maximum absolute `NCI` differences over the test cases for SW0, SW1, SW3 and SW4 are 0.113598, 0.0170381, 0.0134965 and 0.0733097 dB, respectively [D].

#### 6.10.6 Test vectors: $`P_d`$ versus range

[TV-RAD-019](#tv-rad-019) evaluates [EQ-06-007](#eq-06-007) at 13 ranges from 20 to 140 km in steps of 10 km, for mean RCS values 1, 0.1 and 0.01 m². Use waveform 8, the `PUBLISHED` link constant, unit pattern gain, reference STC and $`P_{fa}=10^{-6}`$. These are link calculations without a receive-window check. The 140 km point is outside the 1 ms [receive window](04_coordinates_earth.md#452-range-window) but inside the 1.5 ms window selected for a prediction of 140 km.

| Mean RCS | Range | Rule | Case | Dwells | $`P_d`$ [D] |
|---|---:|---|---|---:|---:|
| 1 m² | 140 km | `BLAIR-OR` | SW3 | 5 | 0.6784 |
| 0.1 m² | 100 km | `NCI` | SW4 | 3 | 0.4443 |

[TV-RAD-020](#tv-rad-020) inverts the sweep to find the ranges at which SW3 reaches $`P_d`$ of 0.9 and 0.5 under both rules.

**Accuracy on the test grids.** [TV-RAD-031](#tv-rad-031) uses $`P_{fa}=10^{-3},10^{-6},10^{-12}`$, $`k=1,2,3,5`$ and 11 SNRs from −10 through 50 dB. The [recorded](../../results/VALIDATION/unit_tests.txt) maximum absolute differences from the MATLAB probabilities are $`1.13687\times10^{-13}`$ for `NCI`, $`4.46509\times10^{-11}`$ for `BLAIR-OR` with a shared fluctuating signal and $`8.99281\times10^{-15}`$ for the other `BLAIR-OR` cases [D]. For the separate [TV-RAD-019](#tv-rad-019) range sweep the maxima are $`7.23033\times10^{-12}`$ for `BLAIR-OR` and $`5.04818\times10^{-13}`$ for `NCI` [D].

**Record of MDL-RAD-PDCALC-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `EXACT` (default) uses the series and, for shared fluctuations under `BLAIR-OR`, quadrature. |
| Domain and errors | Declared inputs are $`\bar S\ge0`$, $`1\le k\le5`$ and $`10^{-12}\le P_{fa}\le10^{-2}`$. The helper checks only some of these limits. A failed `q_inverse` call or series threshold check throws `std::runtime_error`. A `threshold_dwell` input outside $`(0,1)`$ throws `std::domain_error` in `pd_look`. |
| Deviations | PRM-014 distinguishes the integration model from the MATLAB `detectability` comparison. |
| Code | [pdcalc_oracle.cpp](../../tests/unit/radar/pdcalc_oracle.cpp) and [pdcalc_oracle.hpp](../../tests/unit/radar/pdcalc_oracle.hpp) |
| Tests | [TV-RAD-016](#tv-rad-016), [TV-RAD-017](#tv-rad-017), [TV-RAD-018](#tv-rad-018), [TV-RAD-019](#tv-rad-019), [TV-RAD-020](#tv-rad-020), [TV-RAD-031](#tv-rad-031) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-025"></a>REQ-RAD-025 | `EXACT` shall use [EQ-06-064](#eq-06-064) through [EQ-06-068](#eq-06-068) and agree with the reference grid. | Maximum absolute probability difference at most $`10^{-9}`$ against MATLAB. Against N5, $`10^{-12}`$ for `NCI` and $`10^{-10}`$ for `BLAIR-OR`. | [test_matlab_oracle.cpp](../../tests/unit/radar/test_matlab_oracle.cpp) and [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-031]` |
| <a id="req-rad-026"></a>REQ-RAD-026 | The sensor I/Q model's look detection fraction shall agree statistically with `EXACT`. | Joint $`p>0.01`$ for five cases of 400,000 looks each, counting at most one success per look. | [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-026]` |

## 6.12 Energy and radar time (MDL-RAD-ENERGY-v1)

<a id="mdl-rad-energy-v1"></a>
### MDL-RAD-ENERGY-v1 Dwell energy and radar time

The sensor reports the transmit energy of each executed dwell in `DwellReturn.energy_j`.

<a id="eq-06-076"></a>
**EQ-06-076 Dwell energy and look totals, [Blair and Watson (1996)](C_references.md#blair1996tr), p. 6-1 for dwell costs** [P] + [D] for totals

```math
E_d=P_t\,\tau_e(w),\qquad E_{look}=k E_d,\qquad T_{look}=k t_d .
```

$`P_t`$ is the configured peak power in W, $`\tau_e(w)`$ the pulse duration in seconds for waveform $`w`$, and $`t_d`$ the duration of one dwell in this look (µs). A look of $`k`$ dwells uses $`E_{look}`$ joules and $`T_{look}`$ µs of dwell time, excluding the beam switch. In a configured run all dwells use the same waveform. For example, with the reference 1 MW, waveform 8 at 93.6 µs and $`t_d=1000`$ µs, each dwell costs 93.6 J. Consecutive full dwells give a duty factor of 9.36% and average transmit power of 93.6 kW [D].

The [evaluator](../../src/eval/evaluator.cpp) adds energy and radar time over the looks spent on a target ([CH11 EQ-11-034](11_evaluation_metrics.md#eq-11-034)).

**Record of MDL-RAD-ENERGY-v1** ([registry](../../registry/rad.toml))

| Field | Specification |
|---|---|
| Variants | `BLAIR` (default) charges the transmitted pulse energy. |
| Domain and errors | Waveforms 1 through 8 in the table. Selecting a run waveform other than 8 gives `E-CFG CFG_RANGE`. |
| Code | [energy.cpp](../../src/world/radar/energy.cpp) and [evaluator.cpp](../../src/eval/evaluator.cpp) |
| Tests | [TV-RAD-003](#tv-rad-003), [TST-RAD-004](#tst-rad-004) |

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-028"></a>REQ-RAD-028 | The sensor shall record $`P_t\tau_e`$ for each executed dwell. | Energy helper within $`10^{-12}`$ relative for all eight waveforms. The four-dwell sensor test checks each return against `93.6e-6 * 1e6` J by equality. | [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[TV-RAD-003]` and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-022]` |

## 6.13 Sensor input/output schemas and execution procedure

One `TRACK`, `INIT` or `CONFIRM` job makes one sensor look. The run context calls `begin_look` after dispatch. At each `DWELL_START` it records the timeline dwell before calling `execute_dwell`. At `LOOK_END` it calls `finish_look`. A `SEARCH` job has no dwell commands and makes none of these calls.

The sensor saves each dwell's command, target contributions and truth rows until the look ends. Only then does it draw receiver noise and form detections. The split lets `NCI` sample a bin in an earlier dwell even if a target first enters that bin in a later dwell.

The caller supplies two reusable buffers. `LookReturn` goes to track management. `TruthSidecar` carries the target identities, truth values and detection labels for recording and evaluation. A detection ID joins the two paths.

### 6.13.1 Boundary types

The declarations in [types.hpp](../../include/pharos/types.hpp), [messages.hpp](../../src/core/messages.hpp) and [truth_sidecar.hpp](../../src/world/radar/truth_sidecar.hpp) specify the field types. Times are integer µs. Ranges and rates are in m and m/s, and output angles are in bearing and elevation radians.

**Command contract.** `DwellCommand.key` pairs the dwell start with its zero-based index. `look_start_us` is the first dwell start. The command also carries the duration of each dwell (`dwell_us`), predicted direction, range and range rate, gate half-length, waveform, linear threshold and job and track IDs. A zero `track_id` means no track. The sensor never uses this field to select targets. The run context supplies the target separately at look start. Neither the command nor the return carries a target ID.

`check_command` stops at the first failed check, in this order. Each failed predicate gives `E-RES SENSOR_CMD` from `SENSOR` at `key.start_us`.

| Order | Required condition |
|---:|---|
| 1 | A look is open. |
| 2 | The kind is `TRACK`, `INIT` or `CONFIRM`. |
| 3 | The waveform number is 1 through 8. This checks a table index. Run configuration selects waveform 8 ([6.3](#63-waveforms-dwells-and-timing-mdl-rad-waveform-v1-mdl-rad-dwell-v1-mdl-rad-dwelltiming-v1)). |
| 4 | `look_k` is at least 1 and at most the configured maximum. |
| 5 | `key.idx` is less than `look_k`. |
| 6 | `look_start_us`, `look_k` and `dwell_us` match the open look. |
| 7 | The indexed dwell slot is still absent. |
| 8 | `key.start_us` equals `dwell_start_us(look_start_us, key.idx, td)`. |
| 9 | `threshold_lin` is finite and strictly positive. |
| 10 | `fov_angle_inside` accepts the commanded bearing and elevation. |
| 11 | `gate_half_m` equals the configured tracking gate half-length. |
| 12 | For `NCI`, every field outside `key` equals the corresponding field in every present slot. |

For `BLAIR-OR` the sensor skips step 12. Step 12 includes `rdot_hat_mps` even under `MATCHED`, as well as both IDs. Floating comparisons here use `==`, so signed zeros compare equal and a NaN never matches.

**Return contract.** The list that contains a `Detection` depends on the look rule ([6.9](#69-combining-dwells-in-a-look-mdl-rad-lookcomb-v1)). `angle_src` is `MONOPULSE` for every measurement, including Gaussian comparisons and false alarms. `snr_lin` is the observed statistic. The range rule of [6.6](#66-range-gates-and-range-measurements-mdl-rad-range-v1) sets `range_m` and `sigma_r_m`.
Each `DwellReturn` reports the gate's bin count in `n_bins_gate` and the [count of evaluated bins](#653-random-number-use) in `n_bins_computed`, both as unsigned 16-bit integers. The configuration check for waveform 8 keeps them in range. A direct command with 22.5 m bins can exceed that range, and the stored count then wraps modulo 65,536.

`LookReturn.used_dwells()` exposes the first `min(k, 5)` slots. `combine` encodes `BLAIR_OR` as 0 and `NCI` as 1. `LookExec.combine` adds 1 for recording.

**Truth contract.** `TruthSidecar.rows` contains one `TruthRow` per admitted target and dwell, in execution order and then increasing target ID. The host executes dwells in increasing index order. On return, every row must have a finite observed power in `obs_snr_lin`, even after a missed detection. Several targets in one bin receive the same observation.
`TruthSidecar.det` contains one `TruthDet` per detection in emission order, with the same ID. [Section 6.6a](#mdl-rad-multitgt-v1) defines its origin, contributor count, merged flag and false-alarm flag.

### 6.13.2 Interface

[IRadarSensor](../../src/world/radar/sensor_api.hpp) defines the three calls. At each cue the run context saves its target by `cue_id`. At `TRACK_INIT` it uses the recorded source cue to associate that target with the new track. It passes the result as the fourth argument of `begin_look(start, count, duration, target)`. Only `OWN-ECHO` reads that argument. The sensor retains the selected index for `execute_dwell(cmd)`.

[RadarSensor](../../src/world/radar/radar_sensor.hpp) takes `RadarSensorSetup` and references to the target simulator, RCS sampler and record sink. These services outlive the sensor. The setup supplies the resolved [radar configuration](../../src/world/radar/radar_params.hpp), geometry, master seed, run index, optional draw counters and run-start error time.

**Initialization.** Check the resolved settings with `check_radar_config`. A failure gives `E-RES INTERNAL` at setup start. Build the antenna pattern and compute the link and amplitude constants. The [target ID list](05_target_models.md#513-query-api) stays fixed for the run. Start with no look open, `ts = 0`, `k = 0` and detection ID 1.

### 6.13.3 Execution procedure

The procedures follow [radar_sensor.cpp](../../src/world/radar/radar_sensor.cpp). They omit branches enabled only in tests. A failure stops the operation immediately. `CMD(t)` means `E-RES SENSOR_CMD` at time `t`. `NUM(rule,t)` means `E-NUM` with the indicated rule and time. Use checked time operations for dwell start, look end and the sum of starts for the mean time tag ([CH00 0.9](00_document_guide.md#09-time-and-coordinate-conventions), `E-RES TIME_OVERFLOW`).

**Open the look.** Initialize `look_no` and each target's `touched_stamp` and `rcs_stamp` to zero at run start. A valid `begin_look` resets the look even if one is already open. Each dwell slot holds a command and its contributions until look end.
Use the duration `td` of this look for the local geometry `geo`, including echo eligibility and empty-bin filtering under both `NCI` and `BLAIR-OR`.

```text
BEGIN_LOOK(start, count, duration, target)
    if count < 1 or count > configured maximum: CMD(start)
    if duration < 1: CMD(start)
    open = true
    ts = start
    k = count
    td = duration
    if variant is OWN-ECHO:
        if target is kNoTarget or absent from ids: stop with E-RES INTERNAL at start
        positions = the single position of target in ids
    else:
        positions = all positions in ids
    geo = copy of geometry with dwell length td / 1e6 seconds
    look_no = look_no + 1
    mark every raw slot absent
    clear rows
    clear touched
```

**Execute one dwell.** Check the gate and then the coverage before computing range rate or drawing a target sample. A failed bin assignment stops the run only for a covered target. A NaN range goes on to the coverage test, which stops the run with `GEO_R_MIN`. Even if the target first contributes later, use its [mean RCS](05_target_models.md#mdl-tgt-rcsmean-v1) at $`t_s`$.

```text
EXECUTE_DWELL(cmd)
    check_command(cmd) in the order of 6.13.1
    i = cmd.key.idx
    t = cmd.key.start_us
    D = reference to raw[i]
    D.present = true
    D.cmd = cmd
    clear D.contrib and D.warn_bins
    wf = waveform(cmd.waveform)
    D.tt = dwell_start_us(cmd.look_start_us, i, td)
    D.bins = gate_bins(range variant, cmd.r_hat_m, cmd.gate_half_m, wf.dr_m)
    if the bin calculation failed: NUM(RAD_RANGE_BIN, t)
    D.xp = pattern.axis_args(cmd.b_hat_rad, cmd.e_hat_rad)
    cs = scan_factor(scan variant, cmd.b_hat_rad, cmd.e_hat_rad, site tilt)
    D.row_begin = size(rows)

    for p in positions in increasing order:
        n = ids[p]
        life = targets.lifetime(n)
        if D.tt outside [life.t_spawn_us, life.t_stop_us): continue
        q = targets.query_enu(n, D.tt)
        R = slant_range(q.position)
        a = assign_bin(range variant, R, cmd.r_hat_m, cmd.gate_half_m,
                       wf.dr_m, D.bins)
        if assignment succeeded and not a.in_gate and R is not NaN: continue
        if sensor_target_coverage(geo, q.position, cmd.waveform) rejects: continue
        if assignment failed: NUM(RAD_RANGE_BIN, t)
        (R, B, E) = enu_to_rbe(site, q.position)
        j = a.j
        vr = range_rate(q.position, q.velocity)
        if touched_stamp[p] != look_no:
            touched_stamp[p] = look_no
            append p to touched
        if rcs_stamp[p] != look_no:
            rcs_stamp[p] = look_no
            mean[p] = targets.query_enu(n, ts).rcs_mean_m2
            sample_look(n, illum[p], life.t_spawn_us, ts, mean[p],
                        samples[p][0:k])
        sig = samples[p][i]

        xt = pattern.axis_args(B, E)
        pv = pattern.eval(xt, D.xp)
        cd = doppler_factor(variant, vr, cmd.rdot_hat_mps, wf.tau_e_s, wavelength)
        G = amplitude_gamma(K0, wf.tau_e_s, sig, R, reference)
        S = pv.sigma
        amp = (G * cs) * cd
        v = (amp * S) * S
        rbar = link_snr(omega0, wf.tau_e_s, mean[p], R, reference)
        pn = contrib_power(rbar, S, cs, cd)
        if pn >= 1.0: append j to D.warn_bins
        phi = TWO_PI * stream(PHASE, n, t).uniform01()

        row = default TruthRow
        set row key, target, truth time to cmd.key, n, D.tt
        store R, B, E, vr, j, sig, rbar as range, angles, rate, bin, RCS, mean SNR
        row.snr_inst_lin = 0.5 * (v * v)
        row.sigma_lin = S
        row.pointing_loss_db = pattern.pointing_loss_db(pv)
        row.scan_gain_db = pattern.scan_gain_db(pv)
        row.doppler_loss_db = 0.0 - 20.0 * log10(cd)
        row.illum_count = illum[p]
        append row to rows

        phasor = (amp * cos(phi), amp * sin(phi))
        u = scale(phasor, S)
        append (n, j, scale(u, S), scale(u, pv.delta_e), scale(u, pv.delta_b),
                xt, R, abs(v)) to D.contrib
    D.row_end = size(rows)
    sort D.contrib by (bin, target ID) ascending
```

Here `[0:k]` is a writable span of $`k`$ elements. [MDL-TGT-RCSCORR-v1](05_target_models.md#mdl-tgt-rcscorr-v1) supplies the sampling rule. Every `stream` also takes the run's master seed and index. Convert time keys to unsigned 64-bit integers. `scale` multiplies the two components separately. The last contribution field is the magnitude used to select the origin.

**Receiver noise and observations.** At look end, use the [draw order in 6.5.3](#653-random-number-use) for each evaluated bin and dwell.

```text
NOISE(D, i, j)
    b = j - D.bins.j_min
    stream = stream(RX-NOISE, D.cmd.key.start_us, i * 65536 + b)
    draw normals in order: ws.I, ws.Q, we.I, we.Q, wb.I, wb.Q
    wr = next normal for SNR-GAUSS, otherwise 0
    return (ws, we, wb, wr)

GROUP(D, j)
    return the contiguous span of D.contrib with bin j, possibly empty

SUM(group)
    initialize three complex accumulators to zero
    for each contribution in span order:
        add the sum, elevation and bearing terms to their respective accumulators
    return the three accumulators

OBSERVE(D, j, r)
    for q from D.row_begin up to but excluding D.row_end:
        if rows[q].bin == j: rows[q].obs_snr_lin = r
```

**Finish the look.** Compute the error time first. An unopened or incomplete look fails before either output buffer is cleared. Complete the same-bin warnings for all dwells before making any detection decisions.

```text
FINISH_LOOK(ret, side)
    end = look_end_us(ts, k if k > 0 else 1, td)
    if not open: CMD(end)
    for i = 0 through k-1:
        if raw[i] is absent: CMD(end)
    ret.clear()
    side.clear()
    open = false
    for i = 0 through k-1:
        sort raw[i].warn_bins ascending
        for each run of at least two equal bin numbers j:
            emit W-SAMEBIN at end for job, dwell start and j
    set ret.look_start_us, ret.k, ret.combine to ts, k, selected rule
    for i = 0 through k-1:
        set ret.dwells[i] key to raw[i].cmd.key and executed to true
        set n_bins_gate to uint16(raw[i].bins.count())
        set energy_j by EQ-06-076 using this command's waveform

    if BLAIR-OR:
        clear per_dwell[i] for i = 0 through k-1
        FINISH_BLAIR_OR(ret)
        for i = 0 through k-1:
            for c in per_dwell[i]:
                EMIT(c, ret.dwells[i].det, side, raw[i].cmd.job_id, end)
    else:
        clear nci
        FINISH_NCI(ret)
        for c in nci:
            EMIT(c, ret.look_det, side, raw[0].cmd.job_id, end)

    for p in touched: illum[p] = illum[p] + 1
    copy rows into side.rows in existing order
    CHECK_FINITE(ret, side, end)

EMIT(c, destination, side, job, end)
    c.det.id = next_id
    c.truth.id = next_id
    next_id = next_id + 1
    append c.det to destination
    append c.truth to side.det
    if c.det.domain_warn: emit W-MONODOMAIN at end for job and c.det.id
```

`next_id` persists across looks. Both warnings go to `events.csv` with source `SENSOR` and empty target ID. `W-SAMEBIN` carries the multiple-target model ID. `W-MONODOMAIN` carries the monopulse model ID.

**Sampled false alarms.** In both branches, `FA` calls the [sampler](../../src/world/radar/false_alarm.cpp) in the draw order of [`FA_SAMPLE`](#mdl-rad-fa-v1). Finish generating all candidates for this call before starting any angle or range conversion.

```text
FA(D, i, computed, count)
    st = stream(FALSE-ALARM, D.cmd.key.start_us, i)
    win = receive limits for D's waveform, range variant, gate center, bin width
    clear fa_cand
    fa_sample(st, D.bins, computed, count, D.cmd.threshold_lin, win,
              fa_cand, eligible scratch, index scratch, D.cmd.key.start_us)
    return fa_cand
```

**Per-dwell branch.** In the following procedures `norm2` returns `I*I + Q*Q`. A triple of channels is always ordered sum, elevation difference, bearing difference. Addition of triples is component by component.

```text
FINISH_BLAIR_OR(ret)
    for i = 0 through k-1:
        D = raw[i]
        clear computed
        for each distinct j in D.contrib in ascending order:
            g = GROUP(D, j)
            noise = NOISE(D, i, j)
            nf = SUM(g)
            (s, de, db) = nf + noise.channels
            r = 0.5 * norm2(s)
            OBSERVE(D, j, r)
            x = 0.5 * norm2(nf.s)
            append j to computed
            if r > D.cmd.threshold_lin:
                append MEASURE_DWELL(D, j, (s,de,db), r, x, g, nf, noise)
                    to per_dwell[i]
        ret.dwells[i].n_bins_computed = uint16(size(computed))
        if false alarms ON:
            for fc in FA(D, i, computed, 1):
                f = fc.d[0]
                append MEASURE_DWELL(D, fc.j, f.channels, 0.5 * norm2(f.s),
                                     0, empty span, zero triple, zero noise)
                    to per_dwell[i]
            sort per_dwell[i] by increasing bin

MEASURE_DWELL(D, j, observed, r, x, g, nf, noise)
    if norm2(observed.s) == 0: NUM(NONFINITE, D.cmd.key.start_us)
    create default candidate c
    set c.det key, k_int, bin, snr_lin to D.cmd.key, 1, j, r
    has_src = g is nonempty
    origin = provenance_dwell(g) if has_src else kNoTarget
    set c.truth from origin, size(g) and has_src by 6.6a
    initialize reference range and truth axes to zero
    if has_src: read the range and truth axes from the origin's contribution
    if GAUSS-249 and has_src and x != 0:
        m = Gaussian measurement EQ-06-054 from truth axes, nf, noise and r
    else:
        m = signal measurement from observed and r, calibrated only for BLAIR-CAL
    STORE_ANGLES(c.det, m)
    RANGE(c.det, D, has_src, reference range, x, r - 1, noise.wr)
    c.det.t_meas_us = D.tt
    return c
```

**Combined branch.** For each bin, retain the contributions `g`, observed channels and powers `d`, and noiseless sums `nf` in dwell order. Keep the noise from dwell 0 for the Gaussian angle and range options.

```text
FINISH_NCI(ret)
    D0 = raw[0]
    tag = meas_time_nci_us(ts, k, td) using all k starts (EQ-06-014)
    collect all contributor bin numbers from raw[0:k], sort and remove duplicates
    U = the resulting list
    for j in U:
        X = 0
        Z = 0
        for i = 0 through k-1:
            D = raw[i]
            g[i] = GROUP(D, j)
            noise = NOISE(D, i, j)
            if i == 0: noise0 = noise
            sums = SUM(g[i])
            d[i].channels = sums + noise.channels
            d[i].r = 0.5 * norm2(d[i].s)
            nf[i] = sums
            OBSERVE(D, j, d[i].r)
            X = X + 0.5 * norm2(sums.s)
            Z = Z + d[i].r
        if not (Z > D0.cmd.threshold_lin): continue

        create default candidate c
        set c.det key, k_int, bin, snr_lin to D0.cmd.key, k, j, Z
        clear scores
        for i = 0 through k-1:
            for term in g[i] in target ID order:
                if first occurrence of term.n: scores[term.n] = term.mag
                else: scores[term.n] = scores[term.n] + term.mag
        has_src = scores is nonempty
        origin = kNoTarget
        best = -1
        for (n, score) in order of first occurrence:
            if score > best or (score == best and n < origin):
                origin = n
                best = score
        set c.truth from origin, size(scores) and has_src by 6.6a
        compare = GAUSS-249 and has_src and X != 0

        initialize mean range and both mean axes to zero
        if has_src and (compare or SNR-GAUSS):
            get the lifetime of origin
            set three sums and live count to zero
            for i = 0 through k-1:
                if raw[i].tt outside that half-open lifetime: continue
                q = targets.query_enu(origin, raw[i].tt)
                (R, B, E) = enu_to_rbe(site, q.position)
                xt = pattern.axis_args(B, E)
                accumulate R, xt.b, xt.e in the three sums
                increase live count by 1
            divide each sum by live count to obtain the three means
        if compare:
            m = Gaussian measurement EQ-06-086 from mean axes, nf, noise0.we.I, noise0.wb.I and Z
        else:
            m = combined signal measurement from d and Z, calibrated only for BLAIR-CAL
        STORE_ANGLES(c.det, m)
        RANGE(c.det, D0, has_src, mean range, X, Z - k, noise0.wr)
        c.det.t_meas_us = tag
        append c to nci

    set n_bins_computed = uint16(size(U)) in every used dwell return
    if false alarms ON:
        for fc in FA(D0, 0, U, k):
            copy the k synthesized channel triples and powers into d in order
            create default candidate c
            set c.det key, k_int, bin, snr_lin to D0.cmd.key, k, fc.j, fc.z
            m = combined signal measurement from d and fc.z, calibrated only for BLAIR-CAL
            STORE_ANGLES(c.det, m)
            RANGE(c.det, D0, false, 0, 0, fc.z - k, 0)
            c.det.t_meas_us = tag
            c.truth.provenance = kNoTarget
            c.truth.false_alarm = true
            append c to nci
        sort nci by increasing bin
```

**Measurement assembly.** Each measurement above uses the pointing arguments of its dwell or, for `NCI`, of dwell 0. For signal measurements form the two ratios and correct them before converting either axis. If either calibrated axis fails, stop with `NUM(RAD_MONO_CAL, end)` including the bin and both corrected ratios. For Gaussian measurements first generate both axis angles and reconstruct the ratios. In either case apply the coordinate conversion of [6.8](#68-monopulse-angle-measurements-mdl-rad-monopulse-v1) to the angles and their standard deviations and set the combined warning flag.

```text
STORE_ANGLES(det, m)
    copy m.r_e, m.r_b into det.r_e_lin, det.r_b_lin
    copy the converted bearing, elevation, both deviations and rho_be
    det.angle_src = MONOPULSE
    det.domain_warn = m.warn

RANGE(det, D, has_src, reference, X, statistic, wr)
    j = det.bin
    center = D.cmd.r_hat_m
    dr = bin width of D.cmd.waveform
    if SNR-GAUSS:
        if has_src: det.range_m = reference + sigma_r_m(X, dr, kr, ff) * wr
        else: det.range_m = bin_range_m(GATE-RELATIVE, j, center, dr)
        det.sigma_r_m = sigma_r_m(statistic, dr, kr, ff)
    else:
        det.range_m = bin_range_m(range variant, j, center, dr)
        det.sigma_r_m = dr / sqrt(12)
```

Here `kr` and `ff` are `radar.range.snr_k_lin` and `radar.range.snr_fixed_frac_lin` ([6.6.1](#661-snr-gauss-snr-dependent-range-accuracy-validation-variant)). The test for an origin target in `RANGE` is independent of the nonzero-power test for Gaussian angles.

**Final checks.** `CHECK_FINITE` checks each used dwell's energy and then its detections, in order. It then checks the combined detections and finally the truth rows. The first nonfinite value gives `E-NUM NONFINITE` at look end with the field group and the zero-based index within that group.

| Field group after `finish_look` | Check order from index 0 |
|---|---|
| `DwellReturn.energy_j` | `energy_j` |
| `Detection` | `range_m`, `snr_lin`, `r_e_lin`, `r_b_lin`, `e_rad`, `b_rad`, `sigma_e_rad`, `sigma_b_rad`, `rho_be`, `sigma_r_m` |
| `TruthRow` | `range_m`, `b_rad`, `e_rad`, `vr_mps`, `rcs_m2`, `snr_mean_lin`, `snr_inst_lin`, `obs_snr_lin`, `sigma_lin`, `pointing_loss_db`, `scan_gain_db`, `doppler_loss_db` |

**After return.** The [recorder](../../src/app/world_records.cpp) joins detections and truth labels by detection ID and writes them before association ([CH12](12_logs_manifest.md)). The [run context](../../src/app/run_context.cpp) then passes `TruthSidecar` to the evaluator and only `LookReturn` to track management. In `dwells.csv` an `NCI` detection counts in `n_det` of dwell 0 because it carries that dwell's key.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-rad-029"></a>REQ-RAD-029 | With the same ordered commands and random keys, sensor results shall be independent of intervening truth and RCS queries. | In more than 100 three-dwell looks, extra out-of-order queries leave detection and truth fields equal, with bitwise agreement on real values. Final counters for next ID, illumination and warnings agree. | [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[REQ-RAD-029]` |
| <a id="req-rad-030"></a>REQ-RAD-030 | The sensor shall increment each target's illumination count once at look end if it entered the set of [EQ-06-039](#eq-06-039) in any dwell. | Two targets in three dwells per look across 50 looks each finish at count 50. Each truth row carries the pre-increment count. | [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-030]` |

## 6.14 Approximations and error limits

The registry and tests refer to the sensor's approximations and their effects by the item numbers below.

| Item | Effect | Evidence |
|---|---|---|
| 1 | **Travel time.** Truth is sampled at transmission. With $`c=299{,}792{,}458`$ m/s, the displacement over $`R/c`$ at 285.76 km, the farthest complete echo of the default longest dwell, and a constant 457 m/s is 0.436 m. | [D] |
| 2 | **Sequential dwells.** First and last samples are $`(k-1)t_d`$ apart. At 2,000 m/s, five 1 ms dwells span 8 m of motion and five 2 ms dwells span 16 m. | [D] |
| 3 | **Straddle loss.** Bin assignment incurs no attenuation. For comparison, a triangular voltage response $`1-\lvert u\rvert`$ at offset $`u`$ in bin widths gives −6.02 dB at half a bin. Uniform offsets give mean power $`2\int_0^{1/2}(1-u)^2\,du=7/12`$, or −2.34 dB. | [D] |
| 5 | **Off-axis uncertainty.** Divide the error by its reported standard deviation to normalize it. With `BLAIR-SIGNAL`, SW0, 20 dB and a 0.3° offset, the normalized bearing error has a standard deviation of 1.03069 averaged over blocks. The mean bearing error is −0.291324 mrad. With three-dwell `NCI`, SW3 and zero offset, the standard deviation of the normalized bearing error averages 0.998868 at 8 dB per dwell and 0.99982 at 12 dB. | [Recorded results](../../results/VALIDATION/unit_tests.txt), [TV-RAD-023](#tv-rad-023), [TV-RAD-025](#tv-rad-025) |
| 6 | **Linear conversion.** In the 0.5° example of [6.8.1](#681-monopulse-ratios-and-measured-angles) the calibrated absolute error is at most $`10^{-13}`$ rad. | [test_monopulse_cal.cpp](../../tests/unit/radar/test_monopulse_cal.cpp) `[BLAIR-CAL]` |
| 7 | **Link constant.** `PUBLISHED` gives a higher reference value than `EXACT` ([6.2](#62-radar-constants-and-link-budget-mdl-rad-link-v1-mdl-rad-stc-v1)). | [TV-RAD-002](#tv-rad-002) |
| 8 | **Amplitude constant.** The choice in item 7 also sets the voltage scale ([EQ-06-008](#eq-06-008)). | [TV-RAD-002](#tv-rad-002) |
| 9 | **Pattern normalization.** Retaining 1.43 raises broadside $`P_d`$ at the reference settings ([6.4.3](#643-normalization)). | [TV-RAD-017](#tv-rad-017) |
| 10 | **Beamwidth.** The one-way broadside width of `BLAIR-PI` is 2.224139°, 7.33% below the nominal 2.4° in [Blair and Watson (1996)](C_references.md#blair1996tr), pp. 2-1 and 2-7 [P]. | [TV-RAD-008](#tv-rad-008) |
| 11 | **False alarms off.** Across $`n`$ eligible empty bins the omitted expectation is $`nP_{fa}`$ per decision interval, at most $`6.9\times10^{-5}`$ for 69 bins at $`P_{fa}=10^{-6}`$. Count each dwell separately under `BLAIR-OR` ([6.7](#67-detection-mdl-rad-detect-v1-mdl-rad-fa-v1)). | [TV-RAD-029](#tv-rad-029) |
| 13 | **Doppler matching.** `MATCHED` gives unity gain. At 0.075 m wavelength with waveform 8, range rate errors of 300, 1,000 and 2,000 m/s give gains of −10.4080, −17.8886 and −55.9046 dB under `RESIDUAL` ([6.6b](#66b-doppler-mdl-rad-doppler-v1)). | [TV-RAD-014](#tv-rad-014) |
| 14 | **Second-time-around echoes.** The receive window excludes late echoes. There is no folding at $`c t_d/2`$, which is 149.896 km for $`t_d=1`$ ms and the speed of light in item 1. | [D], [EQ-04-037](04_coordinates_earth.md#eq-04-037) |
| 15 | **Refraction.** The sensor uses geometric angles. The line-of-sight test determines visibility without adjusting these angles. | [CH04 4.3.4](04_coordinates_earth.md#434-scope-of-refraction) |
| 16 | **Speed of light.** The tabulated bin widths equal $`3\times10^8\tau_s/2`$ in meters for subpulse duration $`\tau_s`$ in seconds. They exceed the widths computed with the receive window's 299,792,458 m/s by about 0.069%. | [D] |
| 17 | **Target extent.** Each admitted point target supplies one direction and one range per dwell. The point model omits glint, as in [Blair and Watson (1996)](C_references.md#blair1996tr), p. 7-1. | [P] |
| 18 | **Range–Doppler coupling.** The model omits coupling and intrapulse motion. At a range rate of 2,000 m/s the range changes by 0.1872 m during waveform 8's 93.6 µs pulse. | [D] |
| 19 | **Partial blanking.** The receive window admits or rejects the whole echo. There is no gain correction for partial overlap at an edge. | [EQ-04-037](04_coordinates_earth.md#eq-04-037) |
| 20 | **Environment.** Clutter, multipath, jamming and range-gate pull-off are absent. | [CH00 0.2](00_document_guide.md#02-scope), PRM-003 |
| 21 | **Range uncertainty cap.** The cap limits the noise component for weak returns ([EQ-06-079](#eq-06-079)). | [TV-RAD-032](#tv-rad-032) |
| 22 | **Integration loss.** For `SNR-GAUSS` the reference SNR adds the noiseless sum-channel powers across dwells after combining all contributors in each dwell. There is no additional integration loss. | [D], [EQ-06-081](#eq-06-081) |
| 23 | **Reference range.** For `SNR-GAUSS` under `NCI` with constant range rate and an origin target alive at all dwell starts, its mean range equals its range at the unrounded mean time. If it is alive at only some starts, its range uses those starts while the timestamp still uses all $`k`$. | [D] |
| 24 | **Reported range uncertainty.** In detected three-dwell `NCI` looks with SW0 at 8 dB per dwell, the block standard deviations of normalized range error average 1.00093 using the generating deviation and 1.09109 using the reported deviation. At 12 dB the latter is 0.999663. | [TV-RAD-035](#tv-rad-035) |
| 25 | **Scan loss.** `BLAIR` omits the projected-area factor ([6.4a](#64a-scan-loss-mdl-rad-scanloss-v1)). | [TV-RAD-013](#tv-rad-013), [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor]` |
| 26 | **Adaptive threshold.** The threshold uses known noise power. There is no loss from estimating it in reference cells. | [D], [EQ-06-043](#eq-06-043) and [EQ-06-044](#eq-06-044) |
| 27 | **Atmospheric attenuation.** The link uses a fixed total loss with no separate gas absorption term varying with range or elevation. | [EQ-06-006](#eq-06-006) |
| 28 | **Range sidelobes.** A target contributes to one bin, following [Blair and Watson (1996)](C_references.md#blair1996tr), p. 2-5. The model spreads no pulse-compression energy to other bins. | [P] |
| 29 | **Bin changes.** For uniform starting position within a bin and constant range rate, an 8 m shift (item 2) crosses an edge with probability $`8/\Delta r`$, or 8.9% at 90 m and 35.6% at 22.5 m. Within the gate, `NCI` tests the two bins separately. | [D] |
| 31 | **Field-of-view boundary.** A target that fails the angular coverage test contributes nothing even if the beam's main lobe extends past that boundary (PRM-626). | [EQ-04-038](04_coordinates_earth.md#eq-04-038) |
| 32 | **Azimuth scale.** At fixed elevation the bearing derivative of $`\cos E\sin B`$ is $`\cos E`$ times that of $`\sin B`$. For the same small direction-cosine interval near broadside in bearing, the separable model's local bearing width is therefore smaller by $`1-\cos E`$ (13.40% at 30° elevation). | [D] |

## 6.15 Test-vector collection

### 6.15.1 Test vectors

[Finding a test](../validation.md#finding-a-test) explains the selectors. The [radar tests](../../cmake/units/radar.cmake) include a separate Monte Carlo (MC) suite selected with `[mc]`. Tolerances are absolute unless marked relative.

For MC tests the final $`p`$-value must exceed 0.01. A band is the allowed deviation before the test measures the excess in standard errors. The joint rate test uses [EQ-14-008](14_verification_validation.md#eq-14-008). When a case combines several $`p`$-values it takes the minimum times their count, capped at one.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-rad-001"></a>TV-RAD-001 | Eight link SNRs at 100 km, STC values and knee | 0.00015 dB vs four decimals, 0.5 dB for printed waveforms 1–2 and 0.05 dB for 3–8. Unity at the knee. | [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[TV-RAD-001]` |
| <a id="tv-rad-002"></a>TV-RAD-002 | $`\Omega_0`$ and $`K_0`$ for both link variants | Exact bits, 0.00015 dB vs rounded values, $`10^{-6}`$ relative for linear `EXACT` $`\Omega_0`$, 0.0001 dB for the difference. | [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[TV-RAD-002]` |
| <a id="tv-rad-003"></a>TV-RAD-003 | Subpulse duration, bandwidth, uniform range deviation, receive limits, energy and bin width | $`10^{-9}`$ relative, $`10^{-12}`$ for energy and width. Rounded values within 0.00005 MHz, 0.00005 m for deviation and 0.005 m for limits. | [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[TV-RAD-003]` |
| <a id="tv-rad-004"></a>TV-RAD-004 | Gate bin counts, including absolute-grid alternatives | Exact integers. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-004]` |
| <a id="tv-rad-005"></a>TV-RAD-005 | Membership, bin centers, rounding ties and integer overflow guard | Exact decisions, indices and centers. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-005]`, [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor]` |
| <a id="tv-rad-006"></a>TV-RAD-006 | Dwell starts and `NCI` time tags for $`k=1,2,3,5`$ | Exact µs. | [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[TV-RAD-006]` |
| <a id="tv-rad-007"></a>TV-RAD-007 | `BLAIR-PI` channel voltages and normalization | $`10^{-9}`$ relative for nonzero entries, $`10^{-15}`$ for zero elevation difference. Unit peak exact, ratio invariant to $`10^{-14}`$ relative and loss to $`10^{-12}`$ dB. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[TV-RAD-007]` |
| <a id="tv-rad-008"></a>TV-RAD-008 | One- and two-way widths and corresponding table nodes at 0°, 30°, 45° and 60° | 0.00001°. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[TV-RAD-008]` |
| <a id="tv-rad-009"></a>TV-RAD-009 | Two-way pointing loss for both patterns | 0.001 dB, $`10^{-9}`$ dB for the Gaussian voltage identity. Gaussian difference voltages exactly zero. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[TV-RAD-009]` |
| <a id="tv-rad-010"></a>TV-RAD-010 | Steering gain at 60° | 0.0001 dB one way and 0.001 dB two ways. Zero pointing loss at beam center. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[TV-RAD-010]` |
| <a id="tv-rad-011"></a>TV-RAD-011 | Monopulse secants over the one-way beamwidth and broadside center derivative | 0.001 rad⁻¹, also 0.002 relative for secants against $`48\cos x_p`$. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[TV-RAD-011]` |
| <a id="tv-rad-012"></a>TV-RAD-012 | First sidelobe position, levels, SNR and SW3 $`P_d`$ | 0.00005°, 0.001 dB and $`10^{-6}`$ in probability. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[TV-RAD-012]` |
| <a id="tv-rad-013"></a>TV-RAD-013 | Projected cosine and one-way gain. A separate test compares $`10\log_{10}(\cos\theta_0)`$ with `phased.URA` directivity changes in dB. | $`10^{-6}`$ for cosine, 0.0001 dB for rounded gains and changes, 0.1 dB across models. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[TV-RAD-013]`, [test_matlab_oracle.cpp](../../tests/unit/radar/test_matlab_oracle.cpp) `[TV-RAD-013]` |
| <a id="tv-rad-014"></a>TV-RAD-014 | Doppler response, sign of loss, residual speed and zero-delay cut | 0.0001 dB, exact unity at match, $`10^{-6}`$ for rounded magnitude and 0.000331 against `ambgfun`. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-014]`, [test_matlab_oracle.cpp](../../tests/unit/radar/test_matlab_oracle.cpp) `[TV-RAD-014]` |
| <a id="tv-rad-015"></a>TV-RAD-015 | 25 thresholds and reconstructed upper tails | $`10^{-12}`$ relative, $`5\times10^{-7}`$ for rounded thresholds, exact negative log at $`k=1`$ and 0.00005 dB for the single dB example. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-015]` |
| <a id="tv-rad-016"></a>TV-RAD-016 | Single-dwell SW1 and SW3 closed forms and series | $`10^{-8}`$. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-016]` |
| <a id="tv-rad-017"></a>TV-RAD-017 | 100 km probabilities for six combinations, SW0 complement, normalization and link changes | $`10^{-6}`$ for six decimals and alternate link, $`5\times10^{-11}`$ for complement, 0.00005 for four decimals and $`10^{-9}`$ against MATLAB. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-017]`, [test_matlab_oracle.cpp](../../tests/unit/radar/test_matlab_oracle.cpp) `[TV-RAD-019]` |
| <a id="tv-rad-018"></a>TV-RAD-018 | Required SNR for `NCI` and SW3 `BLAIR-OR`, plus `NCI` vs `detectability` | 0.001 dB for the table. MATLAB limits for SW0, SW1, SW3 and SW4 are 0.114, 0.019, 0.016 and 0.085 dB, each plus 0.0005 dB. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-018]`, [test_matlab_oracle.cpp](../../tests/unit/radar/test_matlab_oracle.cpp) `[TV-RAD-018]` |
| <a id="tv-rad-019"></a>TV-RAD-019 | Range sweep across three mean RCS values, 13 ranges and five dwell counts | Equal SNR inputs, $`10^{-9}`$ for probabilities including MATLAB, 0.00005 and 0.0005 dB for rounded examples. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-019]`, [test_matlab_oracle.cpp](../../tests/unit/radar/test_matlab_oracle.cpp) `[TV-RAD-019]` |
| <a id="tv-rad-020"></a>TV-RAD-020 | SW3 ranges at $`P_d=0.9`$ and 0.5 | 0.001 km and 0.005 km for the two-decimal example. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-020]` |
| <a id="tv-rad-022"></a>TV-RAD-022 | Both angular uncertainty rules, clipping and the slope at 60° | 0.0001 mrad and $`10^{-12}`$ rad⁻¹. | [test_monopulse.cpp](../../tests/unit/radar/test_monopulse.cpp) `[TV-RAD-022]` |
| <a id="tv-rad-023"></a>TV-RAD-023 | Four `BLAIR-SIGNAL` cases, normalized bearing scatter and offset bias, 100 blocks of 4,000 looks each | MC bands of 0.005 on axis and 0.01 at 0.3°, plus 0.01 mrad for mean error. | [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-023]` |
| <a id="tv-rad-024"></a>TV-RAD-024 | Noiseless two-target sum, power, ratios and provenance ties | $`10^{-6}`$ relative for channels and power, $`10^{-4}`$ relative for ratios, 0.00005 dB, exact winner. | [test_monopulse.cpp](../../tests/unit/radar/test_monopulse.cpp) `[TV-RAD-024]` |
| <a id="tv-rad-025"></a>TV-RAD-025 | Three-dwell SW3 bearing scatter (100 blocks of 15,000 looks), SW0 mean corrected ratio relative to truth (100 blocks of 10,000) and the two forms of [EQ-06-059](#eq-06-059) | MC bands 0.01 and 0.003 respectively, $`5\times10^{-7}`$ for the reference ratio, $`4.5\times10^{-16}`$ between forms. | [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-025]` |
| <a id="tv-rad-026"></a>TV-RAD-026 | Five look detection rates against analytical probabilities, 400,000 looks per case | Joint MC rate test, $`5\times10^{-6}`$ for rounded reference probabilities. | [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-026]` |
| <a id="tv-rad-027"></a>TV-RAD-027 | Two single-dwell noise exceedance rates, one three-dwell rate and mean single-dwell power | Joint MC rate test and zero band on mean, $`5\times10^{-7}`$ for the rounded three-dwell threshold. | [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-027]` |
| <a id="tv-rad-028"></a>TV-RAD-028 | Conditional false-alarm power for three dwells, 100 blocks of 2,000 | All above threshold, split preserves total to $`10^{-12}`$ relative. Zero MC band on mean, 0.00005 for the rounded analytic value. | [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-028]` |
| <a id="tv-rad-029"></a>TV-RAD-029 | Gate counts times $`P_{fa}`$ for both bin widths | $`10^{-12}`$ relative. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-029]` |
| <a id="tv-rad-031"></a>TV-RAD-031 | N5 against the test oracle, then the oracle against the MATLAB grid of 132 inputs per rule and fluctuation case | N5 limits of $`10^{-12}`$ for `NCI` and $`10^{-10}`$ for `BLAIR-OR`. MATLAB limits of $`1.2\times10^{-13}`$ for `NCI`, $`4.5\times10^{-11}`$ for SW1 and SW3 OR, $`10^{-14}`$ for other OR cases, each plus $`10^{-15}`$. | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[TV-RAD-031]`, [test_matlab_oracle.cpp](../../tests/unit/radar/test_matlab_oracle.cpp) `[TV-RAD-031]` |
| <a id="tv-rad-032"></a>TV-RAD-032 | `SNR-GAUSS` range deviations and the cap transition | $`5\times10^{-7}`$ m for rounded entries, $`10^{-12}`$ relative for full precision and exact cap comparisons. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-032]` |
| <a id="tv-rad-033"></a>TV-RAD-033 | Noise and root-sum-square examples of [Curry (2005)](C_references.md#curry2005performance), eqs. (8.5)–(8.6) | 0.00005 m for four decimals, 0.1 m or 0.01 m for the printed values. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-033]` |
| <a id="tv-rad-034"></a>TV-RAD-034 | Six range deviations against tabulated `radarDataGenerator` references | $`10^{-9}`$ relative. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-034]` |
| <a id="tv-rad-035"></a>TV-RAD-035 | Seven range-error cases, 100 blocks of 4,000 looks each | Zero MC bands on mean and scatter using generating deviation, 0.01 on scatter using reported deviation. | [test_mc.cpp](../../tests/unit/radar/test_mc.cpp) `[TV-RAD-035]` |
| <a id="tv-rad-036"></a>TV-RAD-036 | Phase and receiver keys, samples, power, measured range and uncertainty through the third dwell | Exact keys and draw counts, $`10^{-14}`$ relative for seven normals, $`10^{-12}`$ relative for phase, sum components, power, range and deviations. | [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) `[TV-RAD-036]`, [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[TV-RAD-036]` |
| <a id="tv-rad-037"></a>TV-RAD-037 | Far off-axis `GAUSS` underflow with threshold $`10^{-300}`$, pointing fallback and provenance | $`10^{-9}`$ relative for loss and its quadratic argument, exact zero noiseless power, fallback angles and origin target ID. | [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[TV-RAD-037]` |
| <a id="tv-rad-038"></a>TV-RAD-038 | Two-way width lookup, endpoint clamping and midpoint errors | 0.00001° at listed nodes, exact clamp bits, worst midpoint at index 599 with error at most $`1.48\times10^{-7}+5\times10^{-10}`$ rad. | [test_pattern.cpp](../../tests/unit/radar/test_pattern.cpp) `[TV-RAD-038]` |
| Calibrated inverse | [Reference data](../../tests/unit/radar/tv_rad_cal_data.hpp) for eight pointings and 80 conversions, round trips and local uncertainty | Reference angles within $`10^{-12}`$ rad, slopes within $`10^{-10}`$ relative, local uncertainty within $`10^{-7}`$ relative. Round trips within $`10^{-12}`$ rad on the regular grid and $`10^{-10}`$ rad just inside the edges. | [test_monopulse_cal.cpp](../../tests/unit/radar/test_monopulse_cal.cpp) `[BLAIR-CAL]` |
| Calibration interval | C++ scan from −64.2° to 64.2° by 0.01°, 401 samples per pointing. | Strict increase, positive sum and slope. The minimum slope inside the edges lies strictly between 19 and 19.5 rad⁻¹. | [test_monopulse_cal.cpp](../../tests/unit/radar/test_monopulse_cal.cpp) `[BLAIR-CAL]` |
| Calibration failures | Missing crossing, zero slope, nonfinite input and exhausted iterations | Failed conversion. Sensor failures report `E-NUM RAD_MONO_CAL` from `SENSOR` at look end. | [test_monopulse_cal.cpp](../../tests/unit/radar/test_monopulse_cal.cpp) `[BLAIR-CAL]` |
| Command checks | Invalid commands, including a repeated slot, and accepted job kinds | `E-RES SENSOR_CMD` from `SENSOR` on rejection. | [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) and [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor][cmd]` |
| Run regression | Three scenarios with each of `BLAIR-CAL` and `BLAIR-SIGNAL` | Successful completion and exact first 16 characters of each result hash. | [test_run_assembly.cpp](../../tests/unit/app/test_run_assembly.cpp) `[app][monopulse]` |
| Allocation | `pu_radar_alloc_tests` after warm-up, both look rules | Zero allocations over 30 looks in each quiet case. Over 150 looks at $`P_{fa}=0.01`$, total allocations at most the number of decision intervals with false alarms. | [test_alloc.cpp](../../tests/unit/radar/test_alloc.cpp) `[radar][alloc]` |
| <a id="tv-rrm-019"></a>TV-RRM-019 | Waveform and timing in jobs, radar view and dwell commands | Waveform 8 exactly and exact times in µs. | [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm][tv]` |
| <a id="tv-scn-016"></a>TV-SCN-016 | Default look rule, benchmark preset and waveform selection | Exact variants, waveform 8 and rejection of ID 7 with `CFG_RANGE`. | [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[TV-SCN-016]` |

### 6.15.2 Test index

The Tolerance column links to the requirements that give each group's acceptance criteria. Only bracketed tags are test selectors.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-rad-001"></a>TST-RAD-001 | Link and amplitude constants | [REQ-RAD-001](#req-rad-001), [REQ-RAD-002](#req-rad-002) | [TV-RAD-001](#tv-rad-001), [TV-RAD-002](#tv-rad-002), [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) `[radar][link][REFERENCE]` and `[REQ-RAD-002]` |
| <a id="tst-rad-002"></a>TST-RAD-002 | Pattern, beamwidth, sidelobes, scan and pointing loss | [REQ-RAD-007](#req-rad-007), [REQ-RAD-008](#req-rad-008) | [TV-RAD-007](#tv-rad-007), [TV-RAD-008](#tv-rad-008), [TV-RAD-009](#tv-rad-009), [TV-RAD-010](#tv-rad-010), [TV-RAD-011](#tv-rad-011), [TV-RAD-012](#tv-rad-012), [TV-RAD-013](#tv-rad-013), [TV-RAD-037](#tv-rad-037), [TV-RAD-038](#tv-rad-038), [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor]` |
| <a id="tst-rad-003"></a>TST-RAD-003 | Channel samples and random keys | [REQ-RAD-009](#req-rad-009), [REQ-RAD-010](#req-rad-010) | [TV-RAD-024](#tv-rad-024), [TV-RAD-027](#tv-rad-027), [TV-RAD-036](#tv-rad-036), [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-010]` |
| <a id="tst-rad-004"></a>TST-RAD-004 | Duration, dwell count and energy | [REQ-RAD-003](#req-rad-003), [REQ-RAD-004](#req-rad-004), [REQ-RAD-028](#req-rad-028), [REQ-RAD-036](#req-rad-036), [REQ-RAD-037](#req-rad-037) | [TV-RAD-003](#tv-rad-003), [test_link_waveform.cpp](../../tests/unit/radar/test_link_waveform.cpp) and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[TST-RAD-004]`, [test_validate.cpp](../../tests/unit/config/test_validate.cpp) `[TST-RAD-004]` for rejection of six dwells and of a shortest dwell above the longest, [test_dwell_rule.cpp](../../tests/unit/base/test_dwell_rule.cpp) `[dwell_rule]` for [EQ-06-092](#eq-06-092), [test_look_window.cpp](../../tests/unit/radar/test_look_window.cpp) `[look_window]` for the receive window of each look, [test_dwell_runs.cpp](../../tests/unit/app/test_dwell_runs.cpp) `[dwell_runs]` for complete runs |
| <a id="tst-rad-005"></a>TST-RAD-005 | Truth times and measurement timestamps | [REQ-RAD-005](#req-rad-005), [REQ-RAD-006](#req-rad-006) | [TV-RAD-006](#tv-rad-006), [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-021]` and `[REQ-RAD-022]` |
| <a id="tst-rad-006"></a>TST-RAD-006 | Gate and range measurement | [REQ-RAD-011](#req-rad-011), [REQ-RAD-012](#req-rad-012) | [TV-RAD-004](#tv-rad-004), [TV-RAD-005](#tv-rad-005), [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-011]` |
| <a id="tst-rad-007"></a>TST-RAD-007 | Contributors and origin | [REQ-RAD-013](#req-rad-013), [REQ-RAD-014](#req-rad-014), [REQ-RAD-038](#req-rad-038) | [TV-RAD-024](#tv-rad-024), [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-011]` and [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor]` for [REQ-RAD-013](#req-rad-013), [test_messages.cpp](../../tests/unit/kernel/test_messages.cpp) `[REQ-RAD-014]` for [REQ-RAD-014](#req-rad-014), and the [REQ-RAD-038](#req-rad-038) sensor, tracker and run tests. |
| <a id="tst-rad-008"></a>TST-RAD-008 | Doppler response | [REQ-RAD-015](#req-rad-015) | [TV-RAD-014](#tv-rad-014), [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[TST-RAD-008]` |
| <a id="tst-rad-009"></a>TST-RAD-009 | Strict comparison and thresholds | [REQ-RAD-016](#req-rad-016), [REQ-RAD-017](#req-rad-017) | [TV-RAD-015](#tv-rad-015), [TV-RAD-027](#tv-rad-027), [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[REQ-RAD-016]` and [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[app][l2]` for 174 logged `BLAIR-OR` decisions |
| <a id="tst-rad-010"></a>TST-RAD-010 | False alarms | [REQ-RAD-018](#req-rad-018) | [TV-RAD-028](#tv-rad-028), [TV-RAD-029](#tv-rad-029), [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) and [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor][fa]` |
| <a id="tst-rad-011"></a>TST-RAD-011 | Angles, calibration and domain warnings | [REQ-RAD-019](#req-rad-019), [REQ-RAD-020](#req-rad-020), [REQ-RAD-035](#req-rad-035) | [TV-RAD-011](#tv-rad-011), [TV-RAD-022](#tv-rad-022), [TV-RAD-023](#tv-rad-023), [test_monopulse_cal.cpp](../../tests/unit/radar/test_monopulse_cal.cpp) `[TST-RAD-011]` and [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor]` |
| <a id="tst-rad-012"></a>TST-RAD-012 | Combination and decision interval | [REQ-RAD-021](#req-rad-021), [REQ-RAD-022](#req-rad-022), [REQ-RAD-024](#req-rad-024) | [TV-RAD-017](#tv-rad-017), [TV-RAD-025](#tv-rad-025), [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-021]` and `[REQ-RAD-022]`, [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) `[REQ-RAD-024]` and [test_job_rules.cpp](../../tests/unit/rrm/test_job_rules.cpp) `[rrm]` |
| <a id="tst-rad-013"></a>TST-RAD-013 | Detection probability and simulated rates | [REQ-RAD-025](#req-rad-025), [REQ-RAD-026](#req-rad-026) | [TV-RAD-016](#tv-rad-016), [TV-RAD-017](#tv-rad-017), [TV-RAD-018](#tv-rad-018), [TV-RAD-019](#tv-rad-019), [TV-RAD-020](#tv-rad-020), [TV-RAD-026](#tv-rad-026), [TV-RAD-031](#tv-rad-031) |
| <a id="tst-rad-015"></a>TST-RAD-015 | Query order and illumination count | [REQ-RAD-029](#req-rad-029), [REQ-RAD-030](#req-rad-030) | [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[REQ-RAD-029]` and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[REQ-RAD-030]` |
| <a id="tst-rad-017"></a>TST-RAD-017 | `SNR-GAUSS` range and receiver draws | [REQ-RAD-032](#req-rad-032), [REQ-RAD-033](#req-rad-033), [REQ-RAD-034](#req-rad-034) | [TV-RAD-032](#tv-rad-032), [TV-RAD-033](#tv-rad-033), [TV-RAD-034](#tv-rad-034), [TV-RAD-035](#tv-rad-035), [TV-RAD-036](#tv-rad-036), [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) and [test_sensor.cpp](../../tests/unit/radar/test_sensor.cpp) `[TST-RAD-017]` |
