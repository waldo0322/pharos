<!-- SPDX-License-Identifier: CC-BY-4.0 -->
# 14 Verification and validation plan

Describes PHAROS v1.1.0.

**Verification** checks whether PHAROS follows its rules. **Validation** compares individual models with outside work. The table ranks the evidence by how independent the reference is, strongest first.

| Reference | What is compared | What agreement shows | What remains open |
|---|---|---|---|
| [Blair and Watson (1996)](C_references.md#blair1996tr) or MATLAB R2026b | [Signal strength, antenna response and target paths](#144-component-comparisons-with-the-public-benchmark), [detection probabilities](#1432-matlab-r2026b-oracle-inventory) and [tracking errors](#1437-system-level-matlab-replay) | Outside work supports the result for the cases compared. | A value used to [fit a model](#1441-principles) measures only that fit. For detection, MATLAB checks the calculation used to test PHAROS. The comparison of tracking errors has no pass limit. |
| A separate calculation in the project | [Job starts, detection assignments and filter updates](#1436-replay-and-statistical-comparison-procedures), [static revisit tables](../validation.md#static-revisit-tables) and [some vector outputs](#1415-evidence-levels) | Two implementations agree within the stated limits. | Both can share an error in the equations. |
| A rule or worked example | Job timing, scores, file formats and error messages | PHAROS follows the rule in the tested cases. | Whether the rule describes a real radar. |
| An earlier run | [Reference runs](#1471-golden-set) and [paper runs](../validation.md#repeatability-and-paper-results) | The compared hashes, or their first 16 digits, are unchanged. | Whether the earlier results were correct. |

Changing when a policy requests an observation (*look*) can change the measurement, the estimated target state and the next request. **No outside reference covers this closed loop as a whole.** Tests compare runs with each other, with an expected trend or with a limit. Track loss rates describe the modeled conditions and cannot predict those of a real radar.

[Chapter 01](01_requirements.md) states what PHAROS promises. This chapter gives the pass criteria and explains how tests combine models. [Chapter 15](15_experiment_protocol.md) defines the policy comparison. The [validation report](../validation.md) gives results and [commands](../validation.md#how-to-rerun-a-check).

| Question | Where to look |
|---|---|
| What does a pass mean? | [Test levels](#1412-test-levels) and [decisions](#1413-decision-classes) |
| How are vector files used? | [Tolerances and hashes](#1414-declaring-and-freezing-tolerances), [format](#1416-test-vector-file-format) and [test programs](#1422-vector-summary-by-chapter) |
| Where is a model or source rule checked? | [Test definitions](#1410-test-definitions) and [static checks](#1424-static-checks) |
| Which checks are independent? | [Reference calculations](#143-independent-oracle-comparisons) and [benchmark](#144-component-comparisons-with-the-public-benchmark) |
| How do tests close the loop? | [Single target](#145-l2-single-target-closed-loop-tests) and [multiple targets](#146-l3-multitarget-system-tests) |
| What must repeat and what may vary? | [Reference runs](#1471-golden-set), [statistical decisions](#1473-statistical-decision-rules) and [random keys](#1476-test-random-number-keys) |
| What checks apply to new code? | [Extensions](#148-testing-a-policy-extension) and [releases](#149-release-checks) |
| Where do I look up an ID? | [Tests](#1410-test-definitions), [vectors](#1411-test-vectors) and [requirements](#1412-requirements-summary) |

## 14.0 Overview

### 14.0.1 What this chapter defines

This chapter defines [tests, test vectors and requirements](00_document_guide.md#06-identifiers) with the [area code](00_document_guide.md#061-common-rules) `VV`.

### 14.0.2 Model entries in this chapter

[INF-VVSTAT-v1](#inf-vvstat-v1) defines how tests compare samples with a reference.

The [sensor harness MDL-VV-HARNESS-v1](#mdl-vv-harness-v1) points the beam at a stationary target's simulated position (*truth*) or a fixed offset from it.

### 14.0.3 Notation

| Symbol | Meaning | Unit |
|---|---|---|
| $`r`$ | Run index | — |
| $`w,c`$ | Block of run indices and index of a test setting or level, respectively | — |
| $`k`$ | Number of dwells (transmit-and-receive intervals) in one look | — |
| $`P_d,P_{fa}`$ | Detection probability and design false-alarm probability per decision in a range interval (*bin*) | — |
| $`K`$ | Consecutive missed detections needed for deletion | Looks |
| $`x_c,n_c,p_c`$ | Event count, trials and expected event probability in setting $`c`$ | — |
| $`b_0`$ | Allowance for approximation error in a reference | Output unit |
| $`\Phi`$ | Standard normal cumulative distribution function (CDF), the probability of a value at or below the argument | — |
| $`Q_d`$ | Probability that a chi-square variable with $`d`$ degrees of freedom exceeds the argument | — |

## 14.1 Strategy

### 14.1.1 Verification and validation

[Verification and validation](#14-verification-and-validation-plan) can apply different limits to the same result. [TV-RAD-001](06_radar_sensor_model.md#tv-rad-001) computes the signal-to-noise ratio (SNR) of eight waveforms for a target with a radar cross section of 1 m² at 100 km.

- **Verification** allows 0.00015 dB from the expected model value recorded to four decimal places.
- **Validation** allows half a unit in the last place printed in [Table 2.2](#1442-tables-21-and-22), 0.5 dB for waveforms 1–2 and 0.05 dB for 3–8. Only values [unused in fitting](#1441-principles) supply independent evidence.

### 14.1.2 Test levels

Test levels describe how much of PHAROS runs. A *harness* controls inputs and collects outputs.

| Test level | What runs | Example |
|---|---|---|
| L0 | One function | [TV-EXE-001](03_execution_semantics.md#tv-exe-001) compares stream keys and initial random words exactly. |
| L1 | One component on controlled inputs | The [tracker test](../../tests/unit/tracker/test_imm.cpp) compares filter states with stored Python results. |
| L2 | One target in a closed loop or a [sensor harness](#mdl-vv-harness-v1) | The [loop test](../../tests/unit/app/test_closed_loop.cpp) checks track confirmation at 701,000 µs in `SCN-BLAIR-T1` and subsequent look starts. |
| L3 | Multiple targets, campaigns or repeated runs | [Three policies on the same 12 targets](#1464-determinism-crn-and-cross-build-reproducibility) must see identical target motion and initial reports (*cues*). |

**Counting tests.** A *test program* is an executable such as `pu_radar_tests` containing named *test cases*. A *CTest entry* runs one command, often a selection of cases, and can [pass with a skipped case](../validation.md#how-to-rerun-a-check).

**Test access.** A *hook build* compiles a second copy of a library with `PHAROS_TEST_HOOKS`. [Only tests link these copies](#1424-static-checks). Test hooks are separate from [policy hooks](08_resource_management.md#86a2-hooks-and-timing).

| Access | What a test can observe or control |
|---|---|
| `pu_scenario_th` | [`ICandidateObserver`](../../src/world/scenario/scenario.hpp) receives accepted and rejected candidates in generation order. |
| `pu_radar_th` | [`SensorTestHooks`](../../src/world/radar/radar_sensor.hpp) can replace receiver noise with fixed samples or zeros, set a target's amplitude to zero after the phase draw or change the relative calibration tolerance. |
| `pu_tracker_th` | [`TrackerHooks`](../../src/core/test_hooks.hpp) can [bypass the scheduled track's association gate](#1451-truth-guided-harness) for matching detections or check assignments against exhaustive gating with candidate reduction disabled ([TST-TRK-013](07_tracker_track_management.md#tst-trk-013)). |
| Ordinary build | An [observer](../../tests/unit/app/test_run_assembly.cpp) on `run_one` can raise a run error and a [completion callback](../../tests/unit/campaign/test_campaign_run.cpp) can interrupt a campaign. The run probe [`IRunProbe`](../../src/app/run_probe.hpp), fourth argument of `detail::run_one_probed`, can read the run context from `context_ready` before the first record to `context_gone` after finalization. |
| `pu_runctx_th` | [Run assembly](../../cmake/units/runctx.cmake) links these copies and `pu_eval_core_th`, which has no hook of its own. The [assignment test](../../tests/unit/tracker/test_candidate_reduction.cpp) installs its hook through the probe before the first event. |
| Test registry | For `TV-SCN-017` a [copy of the embedded registry](../../tests/harness/bindings/bind_scn.cpp) adds one test plug-in per policy layer. |

### 14.1.3 Decision classes

A test passes only if all its required checks pass. A statistical check can use a *p-value*, the probability under the reference model of a result at least as extreme as the one observed.

| Decision | Used for | What passes |
|---|---|---|
| Exact | Times, order, tokens, files and hashes | The specified values, bits or bytes agree exactly. |
| Tolerance | Calculated numbers | The error stays within the [declared tolerance](#1414-declaring-and-freezing-tolerances). |
| Statistical | Rates, means and trends | The p-value must exceed the threshold for agreement or fall below it for a trend, separately for each metric. |
| Limit | A rate, increase or delay that must stay small | In every setting its upper confidence bound, or for a delay its median, meets the limit. The [upper bound on false deletion](#eq-14-024) has no public campaign result. |

[`STAT-H`](#1473-statistical-decision-rules) tests agreement with a known distribution. [`STAT-B`](#1473-statistical-decision-rules) allows for error in the reference. For [`SHOW`](#1473-statistical-decision-rules), each metric must show a trend in the first or an optional second sample.

[TV-TGT-029](05_target_models.md#tv-tgt-029) combines limits on the sample mean and variance with $`p>0.01`$ for the distribution.

### 14.1.4 Declaring and freezing tolerances

Declare the expected value, method and tolerance in advance so a result cannot set its own limit [A]. The [comparisons](../../tests/harness/tv/compare.cpp) reject nonfinite values on either side.

<a id="eq-14-001"></a>
**EQ-14-001 Agreement within a tolerance** [D]

```math
\lvert y-y^\star\rvert \le
\max\!\left(\varepsilon_{abs},\ \varepsilon_{rel}\lvert y^\star\rvert\right)
```

For result $`y`$ and reference $`y^\star`$, $`\varepsilon_{abs}`$ (`abs`) is in output units and $`\varepsilon_{rel}`$ (`rel`) scales the reference magnitude. An omitted term is zero.

**Example.** The larger term sets the limit. For $`y^\star=10^{-7}`$, `abs` = `1e-12` and `rel` = `0.001`, the limit is $`\max(10^{-12},10^{-10})=10^{-10}`$. A result of $`1.0011\times10^{-7}`$ differs by about $`1.1\times10^{-10}`$ and fails. [TV-VV-001](../../tests/vectors/TV-VV-001.toml) tests the comparison itself, so this case passes when the difference and `pass = false` match the stored answers [D].

<a id="eq-14-002"></a>
**EQ-14-002 Distance in units of the last place (ULPs)** [D]

```math
o(x)=
\begin{cases}
b(x) & b(x)\ge 0,\\
-\big(b(x)\mathbin{\&}(2^{63}-1)\big) & b(x)\lt 0,
\end{cases}
\qquad d_{ulp}(x,y)=\lvert o(x)-o(y)\rvert .
```

The distance counts steps between neighboring binary64 values. `EXACT` requires zero steps, so +0 and −0 agree. Read the bits of finite $`x`$ as a signed 64-bit integer $`b(x)`$. Bitwise AND clears the sign bit before negation. The distance can exceed the signed range, so subtract the smaller mapped integer from the larger in unsigned arithmetic modulo $`2^{64}`$.

The [vector file](#1416-test-vector-file-format) field `basis` explains a limit without setting its value. Files use `EXACT` for exact results, `APPROX-FN` for approximate functions and `NUMERICAL` for numerical methods. The three unused bases are `ROUNDING` (printed values), `FIGURE` (readings from figures) and `STATISTICAL` (sampling variation).

**Two hashes** distinguish edits to the description from changes to the test. The [loader](../../tests/harness/tv/tv_file.cpp) computes both. Neither is checked against a stored hash for the supplied files.

<a id="eq-14-004"></a>
**EQ-14-004 Whole-file hash** [D]

```math
h_v=\mathrm{SHA256}(\mathrm{bytes}(v))
```

For vector file $`v`$, `file_sha256` covers every byte, including metadata and line endings.

The *freeze hash* (`freeze_sha256`) excludes metadata. Its input is an object with two arrays.

1. `cases` keeps file order and every present `name`, `input`, `expected`, `tolerance`, `stat`, `calib` and `post_hoc` field, including any hexadecimal strings paired with real outputs.
2. `data` keeps only `path` and `sha256` for each auxiliary file in ascending order of UTF-8 path bytes. Use an empty array when there are none.

Convert integers to decimal strings by [EQ-10-002](10_scenarios.md#eq-10-002) and hash the [canonical JSON](10_scenarios.md#1019-configuration-and-scenario-hashes-eq-10-002--eq-10-004) in UTF-8 with SHA-256. [`tvlib.py freeze`](../../tests/vectors/README.md#who-writes-the-files) prints this hash. A title edit changes only the whole-file hash. Neither hash establishes when the limit was chosen.

### 14.1.5 Evidence levels

Each of the [67 vector files](../../tests/vectors/README.md#current-coverage) identifies the [reference](#14-verification-and-validation-plan) in `meta.evidence`.

| Value | Reference | Files |
|---|---|---|
| `CLOSED-FORM` | A formula or rule evaluated by the generator | 63 |
| `ORACLE` | A separate calculation, such as the higher-precision [matrix exponential](03_execution_semantics.md#tv-exe-011) | `TV-EXE-011` and `TV-GEO-001` through `TV-GEO-003` |
| `PUBLISHED` | A value cited in `meta.source` | None. [Benchmark comparisons](#144-component-comparisons-with-the-public-benchmark) run in test programs. |

The [tag](00_document_guide.md#010-evidence-tags-and-evidence-types) in `meta.tag` says what supports the value, while [`basis`](#1414-declaring-and-freezing-tolerances) explains the tolerance.

### 14.1.6 Test-vector file format

A *vector file* holds one test vector with one or more cases. [Generators](../../tests/vectors/README.md#who-writes-the-files) write `tests/vectors/<TV ID>.toml` in TOML 1.0, UTF-8 without a byte order mark, with LF line endings. A new file also needs a C++ [binding](../../tests/vectors/README.md#adding-a-tv).

**Example.** This complete file uses the first case of [TV-VV-001](../../tests/vectors/TV-VV-001.toml). The operation measures the distance to the next binary64 value above 1.0. Its answer is an integer, exactly one step.

```toml
[meta]
id = "TV-VV-001"
format_version = "1.0"
title = "Tolerance primitives EQ-14-001 and EQ-14-002"
models = ["INF-VVSTAT-v1"]
evidence = "CLOSED-FORM"
tag = "D"

[meta.generator]
script = "tools/python/ch14/vv_tol.py"
script_sha256 = "8adf84ed8134252557e6f747e472ae0ce8b745a1d7e008da231c95a6fdb795e4"
env = { python = "3.12.7" }

[[case]]
name = "d_ulp(1.0, 1.0000000000000002)"

[case.input]
op = "ULP"
x = 1.0
y = 1.0000000000000002

[case.expected]
d_ulp = 1

[case.tolerance]
mode = "EXACT"
basis = "EXACT"
```

**File fields.** A dot denotes a table member. Fields are required unless marked otherwise.

| Field | Type | Meaning |
|---|---|---|
| `meta.id` | String | [Vector ID](00_document_guide.md#061a-format-checks), identical to the filename before `.toml`, including case |
| `meta.format_version` | String | `"1.0"` |
| `meta.title` | String | One-line description |
| `meta.models` | Array of strings | Item IDs, optionally qualified by `:` and a variant name. May be empty. |
| `meta.evidence` | String | [Origin of the answer](#1415-evidence-levels) |
| `meta.tag` | String | `P`, `S`, `D` or `A` |
| `meta.source` | String | Citation key and location. Required for `PUBLISHED`, optional otherwise. |
| `meta.generator.script` | String | Repository-relative path, possibly `tv_emit.py` for rule-derived answers |
| `meta.generator.script_sha256` | String | SHA-256 of that script's bytes, 64 lowercase hexadecimal digits |
| `meta.generator.env` | Table of strings | Version of `python` and optional versions of `numpy`, `scipy` and `mpmath` |
| `[[case]]` | Array of tables | Nonempty, in evaluation order |
| `case.name` | String | Case name, unique within the file |
| `case.input`, `case.expected` | Tables | Inputs and expected outputs by name |
| `case.tolerance` | Table | One comparison for all outputs or one per output |
| `case.stat` | Table | Required for any `STAT` output, otherwise optional |
| `[[data]]` | Array of tables | Optional auxiliary files. Omit if empty. |
| `data.path` | String | Unique path under `tests/vectors/data/` without `..`, relative to the repository. Sort by ascending UTF-8 bytes. |
| `data.sha256` | String | SHA-256 of the auxiliary file's bytes, 64 lowercase hexadecimal digits |
| `data.format` | String | `JSON` or `CSV` |

An input such as `manifest` in [TV-LOG-006](../../tests/vectors/TV-LOG-006.toml) names an auxiliary file by its `data.path`.

The format also accepts string arrays `meta.adr` and `meta.generator.oracle_tables`, a `matlab` version in `env` and Booleans `case.calib` and `case.post_hoc`. No supplied file uses them.

**Generator versions.** Files record Python 3.12.7 and, for packages imported directly or through sibling modules, NumPy 1.26.4, SciPy 1.13.1 and mpmath 1.3.0. Other versions trigger a [warning at generation](../../tools/vv/tvlib.py).

**Names and values.** Each chapter's `tv_emit.py` lists inputs and outputs. Their [names](../../tests/vectors/README.md#keys) use ASCII letters, digits, underscores and hyphens. The vector guide specifies [real and unsigned integer formats](../../tests/vectors/README.md#values).

In `case.expected`, real scalars and arrays under `EXACT` or `ULP` require a `<name>_hex` companion in Python `float.hex()` notation. Other outputs omit it. The two forms must agree in shape and bits, including the sign of zero. The [parser test](../../tests/unit/tv/test_tv_harness.cpp) reads `0.95449856086334217` as `0x1.e8b4090df967dp-1`, `0.85554496902647603` as `0x1.b609fd7c73bc8p-1` and `5e-324` as the smallest positive binary64 value [D].

**Comparisons.** A string `mode` in `case.tolerance` selects a common comparison. Otherwise give one table per output. Each requires strings `mode` and [`basis`](#1414-declaring-and-freezing-tolerances). Bounds `abs` and `rel` must be nonnegative numbers and `ulp` a nonnegative integer. Unused bounds must be valid but have no effect.

| `mode` | Required bounds | Decision |
|---|---|---|
| `EXACT` | None | Equal values, [zero ULP distance](#eq-14-002) for reals. |
| `ULP` | `ulp` | Real distance at most `ulp` steps. Other scalar types require equality. |
| `TOL` | `abs` or `rel` or both | [EQ-14-001](#eq-14-001) for reals and for two integers converted to binary64. Strings and Booleans require equality. |
| `STAT` | None | Count the output without judging it. |

The supplied files use only `EXACT` and `TOL`. For a separate [statistical test](#1473-statistical-decision-rules), `case.stat` requires `class` (`STAT-H` or `STAT-B`), `test`, `n`, `theta_ref`, `b0`, `units` and `key_entity`. The [Python checker](../../tools/vv/tvlib.py) accepts `BINOM`, `MULTICELL`, `MULTINOM`, `VAR` or `BAND` for `test`.

<a id="alg-14-1"></a>
**Algorithm 14.1 TOLERANCE-LIFECYCLE** applies tolerances [declared in advance](#1414-declaring-and-freezing-tolerances).

1. **Select.** [`--verify vectors`](02_system_architecture.md#255-gui-start-and---verify-bundles) visits regular `TV-*.toml` files directly in the vector folder in ID order. A missing folder gives `FAIL`. Files without a [`kEngine` function](#1422-vector-summary-by-chapter) get `NOT-RUN`. A test program fails on a missing selected file.
2. **Load.** The [C++ loader](../../tests/harness/tv/tv_file.cpp) checks the allowed fields, unique case names, each output's `mode` and `basis`, bounds, hexadecimal companions and auxiliary hashes. CTest uses this loader on every file. Python also [verifies the generator hash](#1435-oracle-result-tables) when writing a file or through [`tvlib.py check`](../../tests/vectors/README.md#who-writes-the-files).
3. **Compute.** A vector's [binding](../../tests/harness/tv/binding.cpp) computes the outputs and must read every input. The file supplies the expected values.
4. **Compare.** Each judged output must occur once with the expected name and type, so `1` differs from `1.0`. [Compare](../../tests/harness/tv/compare.cpp) arrays by position and tables by name, recursively with equal sizes. Extra or duplicate outputs fail.
5. **Decide.** The first load error, binding error, unread input or failed comparison gives `FAIL` for the file. Otherwise the command reports `PASS` and counts unjudged `STAT` outputs. [Test programs](../../tests/unit/tv/tv_test_util.hpp) warn for each.

**Generator check.** For [18 files](../../tools/vv/test_tvlib.py) the CTest entry [`pu_tv_emitter_field_counts`](../../tools/build/README.md#tests) compares generated case counts and input and output names only. [CMake](../../cmake/units/tv_pipeline.cmake) adds it if Python 3.11 or later can import NumPy, SciPy and mpmath.

### 14.1.7 Test definitions

The [test index](#1410-test-definitions) maps test IDs to the checks and their acceptance criteria.

## 14.2 L0 unit tests

### 14.2.1 Principles

A [stream key](#1476-test-random-number-keys) fixes the sequence for exact [comparisons of random draws](03_execution_semantics.md#tv-exe-001) at test level L0, while [distribution checks](#distribution-checks) assess the mean, variance and shape of large samples.

### 14.2.2 Vector summary by chapter

The [inventory](../../tests/vectors/README.md#current-coverage) groups files by chapter. A binding's *runner* determines which program can evaluate it.

| Runner | Vector files | Test program | `pharos.exe --verify vectors` |
|---|---|---|---|
| `kEngine` | 62 files | `pu_tv_pipeline_tests` | Evaluates each file |
| `kTests` | `TV-ARC-005`, `TV-EXE-005`, `TV-SCN-017`, `TV-VV-001` | `pu_tv_pipeline_tests` | `NOT-RUN` |
| `kTestHooks` | `TV-SCN-009` | `pu_tv_pipeline_th_tests` | `NOT-RUN` |

The [coverage test](../../tests/unit/tv/test_tv_vectors.cpp) `[TV][coverage]` requires one binding per file and a file per binding. Each binding runs as a [case named by vector ID](../../tests/vectors/README.md#tests). Vectors without files include [TV-SCN-007](../../tests/unit/scenario/test_load.cpp) and all those in [chapters 05](05_target_models.md) through [09](09_scheduling_algorithms.md), [11](11_evaluation_metrics.md) and [13](13_gui.md). Test programs hold their data.

### 14.2.3 Core checks by model

The [test definitions](#1410-test-definitions) link to each model's index of checks, tolerances, files and tags.

### 14.2.4 Static checks

Static checks inspect files and build settings without a simulation. Code comments label the policy scans S1 and hook separation S6.

| What is checked | Check | Where it runs |
|---|---|---|
| S1. Two scans inspect include paths and reject 14 strings such as `getenv`, `clock(` and `Truth` in the source and header files of [eight built-in policies](09_scheduling_algorithms.md#tst-alg-001). | [test_sources.cpp](../../tests/unit/plugins_l1/test_sources.cpp) for `vkb`, `wb`, `tb` and `mwmr`, [test_meta.cpp](../../tests/unit/plugins_l2/test_meta.cpp) for `wmdd`, `wedd`, `dm` and `hpedf` | `pu_policies_l1_tests` `[sources]` and `pu_policies_l2_tests` `[policies_l2][meta]` |
| The generated log schema table, column definitions and guide must match the files on disk. | [log_schema_tool.py](../../tools/schema/log_schema_tool.py) | [`pu_log_schema_and_guide_check`](../../cmake/units/logs.cmake) when CMake finds Python |
| S6. Only the hook build has the candidate observer and an evaluation function for `TV-SCN-009`. | [Ordinary](../../tests/unit/tv/test_tv_vectors.cpp) and [hook](../../tests/unit/tv/test_tv_hooks.cpp) vector tests | Compilation for the observer, CTest for the function |

**Scope of rule S1.** The scans cover only some [prohibited practices](03_execution_semantics.md#371-prohibited-practices). Two further rules are outside the scans. Under rule S1, ban 11 (No. 11 in that list), only [platform code](../../src/app/platform/platform_win32.cpp) reads the Windows registry for the processor name. Arithmetic on `Time` needs checked operations or a prior bound. The [integer grid](../../src/core/time.hpp) uses signed integers with its own bounds.

**Scope of rule S6.** [`pharos.exe`](../../cmake/units/cli.cmake) links the ordinary libraries, so it has no test hooks and registers no test policy.

[Chapter 02](02_system_architecture.md) covers the [truth firewall](02_system_architecture.md#alg-2-2), [compiler options](02_system_architecture.md#eq-02-010), [registry](02_system_architecture.md#alg-2-7), [published tables](02_system_architecture.md#21011-ci) and [plug-in registration](02_system_architecture.md#tst-arc-012).

## 14.3 Independent oracle comparisons

A *reference calculation* computes the expected result separately, for example by trying every assignment of detections to tracks.

### 14.3.1 Oracle types and independence

In these headings and in `ORACLE`, *oracle* means a reference calculation. It is unrelated to a policy's [permission to query true acceleration](08_resource_management.md#87-truth-barrier-and-the-oracle-exception).

[Independence](#14-verification-and-validation-plan) depends on what the calculations share. [TV-TGT-003](05_target_models.md#tv-tgt-003) compares position, velocity and acceleration with a separate Dormand–Prince solver at 3,000 random times on each of four paths. The detection test shares a threshold calculation with PHAROS and relies on the [MATLAB values](#1432-matlab-r2026b-oracle-inventory) to reveal errors there. Python and mpmath can expose coding and rounding errors but cannot detect a mistake in a shared equation.

### 14.3.2 MATLAB R2026b oracle inventory

These tests run without MATLAB. [test_matlab_oracle.cpp](../../tests/unit/radar/test_matlab_oracle.cpp) uses [stored R2026b values](../../tests/unit/radar/tv_rad_matlab_data.hpp) for the first six rows. [test_range_doppler.cpp](../../tests/unit/radar/test_range_doppler.cpp) holds the last row's values.

**Detection probability is checked in two steps.** The first four rows compare a [reference calculation in test code](../../tests/unit/radar/pdcalc_oracle.cpp) with MATLAB. On the first grid, [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) then compares PHAROS's planning functions with that calculation.

Noncoherent integration (`NCI`) sums dwell energies. `BLAIR-OR` accepts a detection in any dwell. Swerling cases `SW0`–`SW4` describe echo fluctuations. Unless stated otherwise, $`k`$ ranges from 1 to 5 and $`P_{fa}=10^{-6}`$ per bin decision. Unmarked tolerances are absolute.

| Quantity | C++ calculation | MATLAB reference | Cases | Tolerance |
|---|---|---|---|---|
| Look detection probability $`P_d`$ | `pd_look` | `ncx2cdf`, `marcumq`, `integral` | Both rules and all five models at $`P_{fa}=10^{-3},10^{-6},10^{-12}`$, $`k=1,2,3,5`$ and 11 SNRs from −10 to 50 dB | [Both steps in TV-RAD-031](06_radar_sensor_model.md#tv-rad-031) |
| Required SNR | `req_snr_db` | [`detectability` uses approximations](../validation.md#reference-calculation-against-matlab) | `NCI` for `SW0`, `SW1`, `SW3` and `SW4` at $`P_d=0.5,0.9,0.99`$ | 0.114, 0.019, 0.016 and 0.085 dB, respectively, plus 0.0005 dB each for rounding |
| $`P_d`$ at 100 km | `pd_look` | `integral` | Waveform 8, 1 m², both rules for the same four models | 1e-9 |
| $`P_d`$ by range | `pd_look` at MATLAB SNR | `integral` | Waveform 8, 20–140 km in 10 km steps, 1, 0.1 and 0.01 m². `SW3` with both rules and `SW4` with `NCI` | 1e-9 |
| Steering gain change | The test evaluates $`10\log_{10}\cos\theta`$ directly, without a PHAROS function. | `phased.URA` directivity relative to broadside (straight ahead) | Steering angle $`\theta`$ = 30°, 45°, 60° | 0.1 dB |
| Doppler factor | `RESIDUAL` | `ambgfun` at zero delay and sinc magnitude | Waveform 8, four frequencies from 0 to 12,207.031 Hz | 0.000331 and 1e-6, respectively |
| Range standard deviation | `sigma_r_m` with coefficient $`\sqrt{3}/\pi`$ | `radarDataGenerator` | Four SNRs at 90 m bin spacing without a [fixed random error](06_radar_sensor_model.md#eq-06-080). The third also at 22.5 m, and at 90 m with a fixed random error of standard deviation 0.05 times the spacing | Relative 1e-9 |

The last three rows cover optional settings. Defaults are [`BLAIR` steering loss](06_radar_sensor_model.md#mdl-rad-scanloss-v1), [`MATCHED` Doppler response](06_radar_sensor_model.md#mdl-rad-doppler-v1) and a [range standard deviation](06_radar_sensor_model.md#mdl-rad-range-v1) of one bin width divided by $`\sqrt{12}`$.

### 14.3.3 Python, SciPy, and mpmath references

The repository includes the three Python scripts linked below. It holds only the results of the other rows, of the [MATLAB tables](#1432-matlab-r2026b-oracle-inventory) and of the [filter updates](#alg-14-3).

| Quantity | C++ calculation | Reference | Cases | Tolerance | Test file |
|---|---|---|---|---|---|
| Detection and range | SNR from PHAROS, then `pd_look` and bisection in test code | [Python values](../../tests/unit/radar/tv_rad_detection_data.hpp) | [Range grid](#1432-matlab-r2026b-oracle-inventory), then `SW3` with both rules at $`P_d=0.9`$ and 0.5 | SNR exact, 1e-9 in probability, 0.001 km in range | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) |
| Monopulse angle | `BLAIR-CAL` | [mpmath, 40 digits](../../tools/python/ch06/mono_cal_ref.py) | Eight pointings, center and ratio limits ±2, 80 conversions | 1e-14 in center ratio, 1e-12 rad in angle, relative 1e-10 in slope | [test_monopulse_cal.cpp](../../tests/unit/radar/test_monopulse_cal.cpp) |
| Initial state | Least-squares state and standard deviations | [mpmath, 50 digits](../../tools/python/ch07/tv_trk018_ls.py) for the three- and eight-fix cases | Cue alone or with three or eight position fixes at 0.1 s look intervals. Eight fixes use looks 1–8 or 1–3 and 8–12 with four missed detections. | Relative 1e-8, 1e-9 m/s for zero velocity, exact reference times for three and eight fixes | [test_init.cpp](../../tests/unit/tracker/test_init.cpp) |
| Binomial limits | `cp_lower`, `cp_upper` | mpmath `betainc` roots, 40 digits | 15 [TV-EVL-007](11_evaluation_metrics.md#tv-evl-007) rows | 1e-10 against ten-decimal values. Each endpoint may narrow the reference interval by at most 1e-14. | [test_cp_decision.cpp](../../tests/unit/eval_stats/test_cp_decision.cpp) |
| Two-sided binomial probability | `binom_p2` in the [test library](#inf-vvstat-v1) | SciPy `binom.cdf` and `binom.sf` | Six rows from [TV-VV-007](#tv-vv-007) and [TV-VV-008](#tv-vv-008) | Relative 1e-10 | [test_vvstat_binom.cpp](../../tests/unit/eval_stats/test_vvstat_binom.cpp) |
| Paired differences | Root mean square, median, mean | [Python resampling and SciPy t](../../tools/python/ch11/ref_stat_rows.py) | 9,999 resamples of six pairs for root mean square and five for median. Mean on five complete pairs of seven | Differences and resampled limits exact, t limits and p-value relative 1e-9, reported correlations absolute 1e-12 | [test_paired.cpp](../../tests/unit/eval_stats/test_paired.cpp) |

### 14.3.5 Oracle result tables

The C++ tests store reference results without generator hashes. For [vector files](#1416-test-vector-file-format) the loader checks the generator entry's form. [`tvlib.py check`](../../tools/vv/tvlib.py) also matches `script_sha256` against the script's hash ([REQ-VV-004](#req-vv-004)). No public test traces the stored results to their generators ([TST-VV-004](#tst-vv-004)).

### 14.3.6 Replay and statistical comparison procedures

Most rows compare PHAROS with a second calculation. The probability in (b) and the comparison in (f) check test code alone.

| Question | Reference calculation | Cases | Agreement | Test |
|---|---|---|---|---|
| (a) <a id="alg-14-3"></a>**Algorithm 14.3 IMM-REPLAY**. Does the interacting multiple model (IMM) filter update correctly? | [Python predictions and updates](../../tests/unit/tracker/tv_imm_ref.hpp) | Six updates from 0.5 to 4.5 s with two or three models and both [mixing rules](07_tracker_track_management.md#743-mixing), `AUGMENT-OWN` (default) and `ZERO-FILL` | 1e-9 absolute for probabilities and relative for standard deviations. State error at most $`10^{-9}\max(1,\lvert y^\star\rvert)`$ per reference component $`y^\star`$ | [TV-TRK-006](07_tracker_track_management.md#tv-trk-006), [TV-TRK-007](07_tracker_track_management.md#tv-trk-007), [TST-TRK-010](07_tracker_track_management.md#tst-trk-010) |
| (b) <a id="alg-14-4"></a>**Algorithm 14.4 EXIST-REPLAY**. How many consecutive missed detections delete a track, and how likely is that in 180 s? | The existence update and [EQ-07-047](07_tracker_track_management.md#eq-07-047) each give $`K`$. Recursion gives the probability of reaching $`K`$ with one independent look per interval after a detection. | Seven values of $`P_d`$ by five intervals, effective probability $`0.99P_d`$ | Both counts must match the [stored count](../../tests/unit/tracker/test_exist.cpp) in each of 35 settings. Probability within 1e-5 of the stored percentage divided by 100 | [TV-TRK-009](07_tracker_track_management.md#tv-trk-009) |
| (c) Is the cheapest assignment found when a pair costs its squared gate distance (`MAHAL`)? | Exhaustive one-to-one matching up to cost 11.3448667301 per pair. Each unassigned track or detection costs half that limit. | [2,000 random matrices](../../tests/unit/tracker/test_assoc.cpp) of 1–6 rows and columns, including ties | If any pair qualifies, total cost within 1e-9 of the minimum. Ties need only agree in cost. | [TST-TRK-012](07_tracker_track_management.md#tst-trk-012) |
| (d) Is the motion noise covariance correct? | PHAROS's [matrix exponential](../../src/core/num/expm.hpp) over 0.7 s | Constant velocity and constant acceleration with continuous noise (`CWNA`) only | Relative 1e-13 and 1e-12, respectively | [TV-TRK-022](07_tracker_track_management.md#tv-trk-022) |
| (e) <a id="alg-14-5"></a>**Algorithm 14.5 DISPATCH-ORACLE**. Do job start times agree? | Separate non-preemptive earliest-deadline-first loop | [500 random task sets](../../tests/unit/rrm/test_timeline.cpp) of 1–30 tracks over 2 s | Exact track, release, deadline and start for each job ID started by the loop | [TST-RRM-008](08_resource_management.md#tst-rrm-008) |
| (f) Is `pd_look` accurate at low mean SNR? | [EQ-06-066](06_radar_sensor_model.md#eq-06-066) for one dwell | `BLAIR-OR` with `SW1` and `SW3` at $`P_{fa}=10^{-6}`$ and five linear mean SNRs from 1e-301 to 1e-3 | 1e-10 | [test_detect_pd.cpp](../../tests/unit/radar/test_detect_pd.cpp) |

**Motion noise (d).** Row (a) uses the default discrete noise (`DWNA`). For `CWNA` the test compares [constant velocity](07_tracker_track_management.md#eq-07-008) and [constant acceleration](07_tracker_track_management.md#eq-07-014) formulas with covariance $`Q`$ below. For one axis, start with zero matrices $`A,B`$ of order 2 for velocity or 3 for acceleration. Set the first superdiagonal of $`A`$ to one and the last diagonal entry of $`B`$ to 2 or 1,225, respectively. The right blocks give the transition $`F`$ and covariance.

```math
\exp\left(0.7\begin{bmatrix}-A&B\\0&A^{\mathsf T}\end{bmatrix}\right)
=\begin{bmatrix}E_{11}&E_{12}\\0&E_{22}\end{bmatrix},
\qquad F=E_{22}^{\mathsf T},\qquad Q=F E_{12}.
```

**Dispatch (e).** The reference loop advances its own clock without an event queue. [Substitutes for the sensor and tracker](../../tests/unit/rrm/harness.hpp) make every look succeed. Each look is one job.

1. Confirmation releases the first job, due one period later. Completion requests the next by [EQ-08-015](08_resource_management.md#eq-08-015) with a 100 ms minimum interval. At a tie, completion precedes confirmations in track ID order.
2. When the antenna is idle, the loop starts the released job with the earliest deadline among those that can finish by the run end. Ties favor the earliest release, then the lowest job ID. The job holds the antenna until the look ends.

### 14.3.7 System-level MATLAB replay

The replay compares PHAROS with MATLAB R2026b's stock IMM from the Sensor Fusion and Tracking Toolbox on the same detections ([REQ-VV-027](#req-vv-027)). PHAROS supplies look times, assignments and track lifetime, so replay cannot check scheduling, association or deletion. Whole-run error ratios include startup, where the filters start differently. PHAROS uses a cue and eight position measurements, MATLAB the first detection without an [angle warning](06_radar_sensor_model.md#eq-06-052).

The [validation report](../validation.md#tracking-filter) gives the runs, scoring and results. Four rules apply when replaying the looks through another filter.

1. **Runs and detections.** The [extractor](../../tools/exp/tracker_replay_extract.ps1) requires complete `OK` runs with the expected scenario, run index, seed, policy, executable and commit. For each completed look on the primary track it requires one matching assignment on detection and none otherwise. It stops on a mismatch or if that look also updated another track.
2. **Coordinates.** PHAROS measures bearing clockwise from north and MATLAB azimuth counterclockwise from east. In degrees, azimuth is 90° minus bearing, wrapped to $`[-180^\circ,180^\circ)`$. The covariance with elevation changes sign.
3. **Time.** From confirmation both filters are scored at `truth_t_us`, even on missed detections. For a truth time after the last update, the [replay](../../tools/exp/tracker_replay.m) predicts a copy of the stock filter to that time.
4. **Looks.** Ratios in `paired_ratios.csv` use looks with finite position and velocity errors for both filters. In `accuracy.csv` each filter uses its own looks with both errors finite. Here `manoeuvre` means true acceleration above 5 m/s².

<a id="alg-14-13"></a>
<a id="alg-14-14"></a>
<a id="eq-14-033"></a>
**Algorithm 14.13 MLX-REPLAY**, **Algorithm 14.14 MLX-COMPARE** and **EQ-14-033** cover a matched tracker and existence comparison with no public test ([TST-VV-028](#tst-vv-028), [TV-VV-017](#tv-vv-017)).

## 14.4 Component comparisons with the public benchmark

### 14.4.1 Principles

The public benchmark is [Blair and Watson (1996)](C_references.md#blair1996tr), which describes a radar and six target paths. A printed number stands for every value that rounds to it, so a comparison allows half a unit in the last printed place. A number that helped choose a model, as for the antenna pattern and target paths below, cannot confirm it. Tighter limits compare PHAROS with its own stored values and catch unintended changes.

### 14.4.2 Tables 2.1 and 2.2

The waveform test compares each SNR with its printed value ([REQ-VV-007](#req-vv-007)).

<a id="eq-14-006"></a>
**EQ-14-006 Comparison with printed values** [D]

```math
\lvert y_{model}-y_{pub}\rvert\le \tfrac12 q
```

For waveform 8, Table 2.2 prints $`y_{pub}`$ = 17.3 dB. The last place $`q`$ = 0.1 dB gives an interval of 17.25 to 17.35 dB. With a 93.6 µs pulse, a 1 m² target at 100 km and the `PUBLISHED` link constant of 257.6 dB, [EQ-06-007](06_radar_sensor_model.md#eq-06-007) gives $`y_{model}`$ = 17.3128 dB to four decimal places [D].

| Quantity | Printed in [P] | Comparison [D] | Tolerance | Test |
|---|---|---|---|---|
| Link constant | Table 2.1 inputs, p. 2-4, and eq. (2.8), p. 2-3 | `PUBLISHED` uses the printed 257.6 dB. Recomputing from the inputs (`EXACT`) gives 257.4307 dB, **0.1693 dB lower and outside the rounding interval**. | Exact bits for both constants, 0.00015 dB for `EXACT` and 0.0001 dB for the difference | [TV-RAD-002](06_radar_sensor_model.md#tv-rad-002) |
| Dwell SNR | Table 2.2, p. 2-4 | `PUBLISHED` at 100 km and 1 m² | [Limits for both comparisons](#1411-verification-and-validation) | [TV-RAD-001](06_radar_sensor_model.md#tv-rad-001) |
| Subpulse duration and bin spacing | Table 2.2, p. 2-4 | Pulse length divided by subpulse count gives 150 ns for waveforms 1–6 and 600 ns for 7–8. Half the distance traveled at 300,000,000 m/s gives 22.5 and 90 m. | Relative 1e-9 for duration and relative 1e-12 for spacing | [TV-RAD-003](06_radar_sensor_model.md#tv-rad-003) |

### 14.4.3 Digitized-figure comparisons

<a id="eq-14-005"></a>
**EQ-14-005** and [TV-VV-004](#tv-vv-004) cover pixel-to-value conversion and comparison with radar curves, for which there is no public test.

### 14.4.4 Values printed in the text

The table separates printed values from the model values used in the tests. No public test gives a combined verdict for [TV-VV-003](#tv-vv-003).

| Quantity | Printed in [P] | Comparison [D] | Tolerance | Test |
|---|---|---|---|---|
| One-way and two-way beamwidths | pp. 2-1 and 2-7, 2.4° and 1.6° at broadside, 4.5° and 3.2° at 60° | Direct and tabulated `BLAIR-PI` widths at 0°, 30°, 45° and 60°. Only the one-way broadside width, 2.224139°, falls outside rounding (PRM-611). | 1e-5° against model values | [TV-RAD-008](06_radar_sensor_model.md#tv-rad-008) |
| One-way loss at 60° | p. 2-8, 0.4 dB | The printed loss guided the choice of `BLAIR-PI`. | 0.0001 dB against model loss of 0.3835 dB | [TV-RAD-010](06_radar_sensor_model.md#tv-rad-010) |
| Monopulse slope | p. 2-10, 24 rad⁻¹ at 60° | Change in monopulse ratio per radian across the one-way width at 0°, 20°, 40° and 60° | 0.001 rad⁻¹ against stored slopes and 0.2% against 48 times the cosine of the steering angle | [TV-RAD-011](06_radar_sensor_model.md#tv-rad-011) |

The tests of the [tracking gate](06_radar_sensor_model.md#tv-rad-005), [dwell timing](06_radar_sensor_model.md#req-rad-003), [minimum interval](08_resource_management.md#tv-rrm-001), [range limit for loss](11_evaluation_metrics.md#tv-evl-002) and [cost formulas](11_evaluation_metrics.md#tv-evl-014) check how PHAROS applies the benchmark's definitions.

### 14.4.5 Trajectory columns in Table 6.1

The six [benchmark paths T1 through T6](../validation.md#target-trajectories) (`RECON-FIG`, flat Earth) were fitted to Figures 4.1–4.6 and Table 6.1, p. 6-2. [TV-TGT-008](05_target_models.md#tv-tgt-008) and [TV-TGT-009](05_target_models.md#tv-tgt-009) check [limits](05_target_models.md#537-acceptance-criteria-and-recorded-results-eq-05-023) for duration, peak acceleration and horizontal path. [TV-TGT-035](05_target_models.md#tv-tgt-035) checks conversion from figure coordinates.

[T1's peak acceleration](05_target_models.md#538-differences-from-the-source) fell 5.2% below the printed value. The lower limit was then widened from −5% to −6%, so the comparison records a known difference [D]. The share of time above 5 m/s² falls below the printed share on all six paths, for example 28.5% versus 70% for T5 [D]. The test compares these shares only with the stored reconstruction.

### 14.4.6 Earlier solution results as contextual references

Other tracking systems' results give context only ([REQ-VV-008](#req-vv-008)). The [single-target comparison](../validation.md#single-target-closed-loop) reports PHAROS's results.

<a id="alg-14-8"></a>
<a id="eq-14-025"></a>
The range of mean sampling periods in **Algorithm 14.8 BLAIR-REFERENCE** and **EQ-14-025** has no public test.

## 14.5 L2 single-target closed-loop tests

How does a tracking error affect the next look? Aiming at the wrong position can reduce the chance of detection and leave the tracker without a correction. The [period sweep](#1454-monotonicity-across-fixed-revisit-periods) and [log checks](#1455-recomputing-pointing-loss-from-logs) run this loop in the test program.

The [detection](#1452-look-detection-probability-versus-analytical-values) and [range](#1456-range-gates-and-measurements) tests drive the sensor alone. The [deletion table](#1457-deletion-statistics-versus-analytical-tables) checks arithmetic, while the [GC-6 campaigns](#1458-quantitative-criterion-tests-false-deletion-and-deletion-delay) define a full-run test of false deletion with no public results.

### 14.5.1 Truth-guided harness

<a id="mdl-vv-harness-v1"></a>
**MDL-VV-HARNESS-v1 Truth-guided test harness**

How can a test hold the pointing error fixed after a missed detection? The *sensor harness* aims relative to a stationary target's true position. It drives the sensor directly, bypassing the policy, tracker and range-based choice of dwell length.

<a id="alg-14-7"></a>
**Algorithm 14.7 HARNESS-RUN**

1. Place target 0 at fixed range, bearing and elevation (`FIXED-BE`) with mean radar cross section (RCS) 1 m². Store its east, north and up coordinates. Use `FLAT` Earth, line of sight `NONE`, 15° tilt and zero site latitude, longitude, height and antenna azimuth.
2. Use `PUBLISHED` link and pattern normalization, `BLAIR-PI` pattern, `BE-SEPARABLE` angles, `GATE-RELATIVE` range, `SUPERPOSE-ALL` echoes and no false alarms. Other sensor settings keep their defaults. Draw RCS independently between looks. Unless specified otherwise, use the [`OR-SW3` combination](#1452-look-detection-probability-versus-analytical-values), bearing 0°, elevation 15°, zero offsets and look spacing $`T_h=100{,}000`$ µs.
3. Start look $`j=1,2,\ldots`$ at $`s_j=jT_h`$ with job ID $`j`$, track ID 1 and the test's [random-number keys](#1476-test-random-number-keys).
4. Convert the stored position at $`s_j`$ back to range, bearing and elevation. Add offsets to these values and hold the aim for the whole look.
5. Use waveform 8, a range gate half-width of 775 m and the `TRACK` threshold for the combination rule and dwell count $`k`$ at false-alarm probability $`10^{-6}`$.
6. Pass $`s_j`$, $`k`$, **1 ms** and `kNoTarget` to [`begin_look`](06_radar_sensor_model.md#6133-execution-procedure). Repeat the look start, count and dwell length in each `execute_dwell` command. Dwell $`i=0,\ldots,k-1`$ starts at $`s_j+i\cdot1{,}000`$ µs. Call `finish_look` once.
7. Count detections in dwell order for `BLAIR-OR` or in the combined return for noncoherent integration (`NCI`). A positive count marks a detected look. Retain the gate center, the first detection's bin and range if present, and the first available pointing loss.

The beam points straight ahead of the antenna face (*broadside*) in the detection tests. With scan gain 0 dB, range and pointing loss determine the mean signal-to-noise ratio (SNR) per dwell.

<a id="eq-14-007"></a>
**EQ-14-007 Harness mean SNR** [D]

```math
\bar S_h(R)=\bar\Re(R)\,\Sigma_0^4\,10^{-L_p/10}
```

Here $`R`$ is range, $`\bar\Re(R)`$ the linear [link SNR](06_radar_sensor_model.md#eq-06-007), $`\Sigma_0`$ the [broadside sum response](06_radar_sensor_model.md#eq-06-022) and $`L_p`$ the [pointing loss](06_radar_sensor_model.md#eq-06-023) in dB, zero for a centered beam.

**Gate bypass.** The sensor harness uses no [test hooks](#1412-test-levels). A [tracker test](../../tests/unit/tracker/test_gate_bypass.cpp) bypasses the association gate that screens detections against a track's prediction. No full run uses this hook.

With the bypass, a detection of unknown origin or from another target gives `E-RES INTERNAL`. The scheduled track chooses first in each dwell (`BLAIR-OR`) or look (`NCI`). Under global nearest neighbor it reserves the detection with the smallest squared gate distance, breaking ties in bin order. Under [`IPDA-PDA`](07_tracker_track_management.md#767-experimental-ipda-pda) it reserves all detections.

**Record of MDL-VV-HARNESS-v1** ([registry](../../registry/vv.toml))

| Field | Specification |
|---|---|
| Variants | `TRUTH-POINT` and `TRUTH-OFFSET` exist only in tests to give zero or known pointing error [A]. `ENGINE-LOOP` is unimplemented and no run can select any of the three (`E-CFG CFG_MODEL_ID`). |
| Domain and errors | A `FIXED-BE` point outside the field of view, line of sight or receive window is a test configuration error. |
| Code | [Test interfaces](../../tests/harness/harness_api.hpp), [sensor driver and cases](../../tests/unit/app/test_harness_vv.cpp) |
| Tests | [TST-VV-012](#tst-vv-012) and [TST-VV-015](#tst-vv-015) use the sensor harness. [TST-VV-014](#tst-vv-014) uses full runs. |

### 14.5.2 Look detection probability versus analytical values

Does the fraction of detected looks match the [analytical probability](06_radar_sensor_model.md#mdl-rad-pdcalc-v1)? The *full sample* of 200,000 looks per setting [passed all four comparisons](../validation.md#simulated-detections-and-planning) and the [independence test](../../results/VALIDATION/unit_tests.txt).

[TST-VV-012](#tst-vv-012) runs the [sensor harness](#alg-14-7) for `OR-SW3`, `OR-SW4`, `NCI-SW3` and `NCI-SW4`. The prefix selects [how dwells combine](06_radar_sensor_model.md#mdl-rad-lookcomb-v1). The [RCS draw](05_target_models.md#mdl-tgt-rcsfluct-v1) is per look for `SW3` and per dwell for `SW4`.

Each combination covers 50, 70, 90, 110 and 130 km with one to five dwells each. Two extra `OR-SW3` settings at 50 km use one dwell and a beam bearing of 0°. Target bearing is half or all of a [one-way beamwidth](06_radar_sensor_model.md#645-beamwidth). [14.7.6](#1476-test-random-number-keys) numbers the 102 settings.

[TV-VV-005](#tv-vv-005) checks the calculation against stored values. The statistical test uses **unrounded** probabilities calculated with the SNR in [EQ-14-007](#eq-14-007) because a value printed as `1.000000` can still allow a missed detection.

| Comparison | Reduced sample (default) | Full sample (`[mc]`) | Statistic |
|---|---|---|---|
| Detected looks, one test per combination | 4,000 looks per setting | 200,000 looks per setting | [EQ-14-008](#eq-14-008) across settings |
| Independence across looks, `OR-SW3` at 130 km with one dwell | 40,000 looks | 200,000 looks | Upper chi-square tail with three degrees of freedom |

**Independence.** Does a detection predict another 1, 2 or 10 looks later? For each lag, split the sequence into blocks twice that long and pair corresponding looks in the two halves. At lag 2, pair looks 1 and 3, then 2 and 4. Each lag gives 20,000 or 100,000 pairs in a two-by-two table of outcomes. Expected counts equal row total times column total divided by pair count. The statistic sums the squared count errors, each divided by its expected count, over all three tables and skips zero expectations.

**Decision.** For each sample size, [all five p-values](../../tests/unit/app/test_harness_vv.cpp) must exceed $`0.01/20=0.0005`$. This is the first [Holm](11_evaluation_metrics.md#eq-11-050) cutoff for a planned family of 20 tests. With valid p-values, the chance of rejecting a correct sensor is at most $`5\times0.0005=0.25\%`$ [D].

With 25 settings of 200,000 looks at detection probability 0.5, the test finds an error of about 0.0016 in all settings, or of about 0.0079 in one, with a chance of about 90% ([EQ-14-016](#eq-14-016)) [D].

### 14.5.4 Monotonicity across fixed revisit periods

Do pointing and position errors grow with the interval between looks? The [CTest entry `pu_runctx_tests_mc`](../../results/VALIDATION/ctest_summary.txt) passed with [TST-VV-014](#tst-vv-014). Each period (0.5, 1, 1.5 or 2 s) gets [20 runs](#1476-test-random-number-keys) of [`SCN-ARC-SINGLE`](../../scenarios/scn_arc_single.toml) at 90 km for 180 s with one dwell per tracking look and earliest-deadline-first (EDF) dispatch.

The test measures root mean square errors in [cross-range pointing](11_evaluation_metrics.md#eq-11-020) (metric 21) and [position after updates](11_evaluation_metrics.md#eq-11-019) (metric 10). All runs must finish with `OK`. The default [accuracy set](11_evaluation_metrics.md#mdl-evl-acc-v1) `MAINTAINED` excludes failed targets. A run with a failed target has neither metric and is left out. Every other run must supply both, and at least ten runs per period must remain.

The [`[mc]` case](../../tests/unit/app/test_l2_checks.cpp) requires $`p\lt0.01`$ for each increasing trend by the one-sided Jonckheere–Terpstra [rank test](#eq-14-017) with the [tie-corrected normal approximation](#eq-14-018).

### 14.5.5 Recomputing pointing loss from logs

Can the logged angles reproduce pointing loss and scan gain? The program `pu_runctx_tests` [passed](../validation.md#single-target-closed-loop) with [TST-SYS-004](01_requirements.md#tst-sys-004) (b) on run index 0 of `SCN-ARC-SINGLE` and `SCN-BLAIR-T1` at recording level `logging.level` = `L3`.

Only [`dwells.csv`](12_logs_manifest.md#1241-dwellscsv) rows with `truth_in_gate` = `1` enter the comparison. In `SCN-ARC-SINGLE` the total row count must match the observed dwell count with at least one row in gate. In `SCN-BLAIR-T1` all 174 rows must be in gate.

The [test](../../tests/unit/app/test_l2_checks.cpp) evaluates `BLAIR-PI` with `BE-SEPARABLE` angles, `PUBLISHED` normalization and the run's site. It uses `truth_b_rad` and `truth_e_rad` for the target and `b_hat_rad` and `e_hat_rad` for the beam.

<a id="eq-14-031"></a>
**EQ-14-031 Log-recalculation agreement** [A] with absolute tolerances because either quantity can be zero

```math
\lvert L_p-L_p^{log}\rvert\le10^{-9}\ \mathrm{dB},
\qquad
\lvert G_{sc}-G_{sc}^{log}\rvert\le10^{-9}\ \mathrm{dB}
```

The test compares recalculated loss $`L_p`$ and scan gain $`G_{sc}`$ with `truth_pointing_loss_db` and `truth_scan_gain_db`, respectively.

### 14.5.6 Range gates and measurements

Does the sensor put the target in the right bin and ignore it outside the gate? The program `pu_runctx_tests` [passed](../../results/VALIDATION/ctest_summary.txt) with [TST-VV-015](#tst-vv-015) on the [sensor harness](#alg-14-7).

The *range gate* extends 775 m on either side of the commanded range. It groups returns into *bins* 90 m apart. A gate offset $`\delta_r`$ from a target at 50 km puts the target at $`-\delta_r`$ relative to the center. Each offset gets 200 `OR-SW3` looks with one dwell and zero angular offsets.

| Gate offset (m) | Expected bin | Detected looks per offset |
|---|---|---|
| −44.999 and +44.999 | 0 | At least 180 |
| −45 and +45 | +1 and −1, respectively | At least 180 |
| −774.999 and +774.999 | +9 and −9, respectively | At least 180 |
| ±775.001 and ±776 | Outside the gate | 0 |

For the first detection in each look, the bin must match exactly (half-bin ties round away from zero). The [`GATE-RELATIVE` range](06_radar_sensor_model.md#eq-06-035) must equal the gate center plus 90 m times the bin index exactly.

**Range noise.** The optional range model `SNR-GAUSS` adds Gaussian error to the target's range. Its standard deviation falls with increasing SNR above the [cap threshold](06_radar_sensor_model.md#eq-06-079). [TV-RAD-035](06_radar_sensor_model.md#tv-rad-035) centers the beam on a target at 100 km with `UNIT-BORESIGHT` normalization. For mean SNR $`x`$ dB per dwell, the mean RCS is $`\sigma_x=10^{(x-S_{100})/10}`$ m². Use the unrounded `PUBLISHED` link SNR $`S_{100}`$ for waveform 8 and 1 m² at 100 km (17.312758 dB rounded). In the [seven cases](../../tests/unit/radar/test_mc.cpp) `SW0` means no fluctuation.

| Fluctuation | Combination and dwells | Per-dwell SNR |
|---|---|---|
| `SW0` | `BLAIR-OR`, 1 | 13, 15 and 20 dB |
| `SW0` | `NCI`, 3 | 8 and 12 dB |
| `SW3` | `BLAIR-OR`, 1 | Mean 12 and 17.3128 dB |

Range error is measured range minus mean true range over the dwells. Divided by the standard deviation that generated it, the error has reference mean 0 and standard deviation 1. Divided by the reported one, it has a reference standard deviation stored in the test, and the [band test](#eq-14-011) allows 0.01 around it. [Chapter 06](06_radar_sensor_model.md#6151-test-vectors) gives the p-value rule and [TST-RAD-017](06_radar_sensor_model.md#tst-rad-017) compares both range models.

### 14.5.7 Deletion statistics versus analytical tables

How often would independent missed detections delete a track? **The calculated probability is below 0.7% in 180 s in all nine cases** [D]. [TV-VV-013](#tv-vv-013) checks the calculation. [TST-VV-016](#tst-vv-016) [skips the comparison with observed rates](../validation.md#how-to-rerun-a-check) because the test cannot inject a confirmed track.

The [test](../../tests/unit/app/test_harness_vv.cpp) pairs rounded one-dwell `OR-SW3` detection probabilities $`P_d`$ of 0.955598, 0.836373 and 0.609683 at 90, 110 and 130 km with revisit periods $`T_h`$ of 0.5, 1 and 1.5 s.

A track's [existence probability](07_tracker_track_management.md#78-existence-probability) estimates the chance that it follows a real target. Here a detection resets it to $`1-10^{-12}`$. Deletion occurs when $`K`$ consecutive missed detections first drive it **below** 0.1. The [update](07_tracker_track_management.md#781-recursion) assumes disappearance probability 0.0005 per second and hit probability $`0.99P_d`$. The looks themselves fail to detect the target with probability $`1-P_d`$, as with the [gate bypassed](#1451-truth-guided-harness).

<a id="eq-14-023"></a>
**EQ-14-023 False-deletion probability from consecutive missed detections** [D]

```math
N_L=\frac{180\ \mathrm{s}}{T_h},\qquad
P_{FD}=\Pr\{\text{at least }K\text{ consecutive missed detections in }N_L\text{ looks}\}
```

Start with probability 1 at count zero. At each look before deletion, the count returns to zero with probability $`P_d`$ and increases by one otherwise. Once the count reaches $`K`$, it stays there. The probability of this after $`N_L`$ looks is $`P_{FD}`$.

**Example.** At 130 km with one look per second, deletion takes 11 consecutive missed detections. Its probability in 180 looks is 0.33%. At 90 km four suffice, but the higher detection probability reduces the chance to 0.07% [D].

### 14.5.8 Quantitative criterion tests: false deletion and deletion delay

**False deletion.** How often does the existence rule delete a track while its target is visible? The `gate_confirm_gc6_*.toml` campaigns (GC-6) have **no [public results](../validation.md#what-is-not-validated) in either [block of run indices](#1476-test-random-number-keys)**. For [TST-TRK-018](07_tracker_track_management.md#tst-trk-018), only block 2 can pass. The one-sided 95% upper confidence bound on the false-deletion probability must be at most 1% in all 64 settings.

Each file specifies one setting, a fixed sample (`LOOK`) of 3,000 runs of 180 s in [`SCN-ARC-SINGLE`](../../scenarios/scn_arc_single.toml) with `NCI`, `SW3` and the default gate (`UNION-16`).

| Setting | Values |
|---|---|
| Dwells per tracking look | 1, 2, 3, 5 |
| Slant range (km) | 50, 90, 110, 130 |
| Fixed revisit period (s) | 0.5, 1, 1.5, 2 |

File suffixes number settings $`c`$ in table order, with period varying fastest. Thus `c00` means one dwell at 50 km every 0.5 s and `c63` five dwells at 130 km every 2 s. Files with `w2` use block 2, the others block 0.

Among $`n_c`$ runs with status `OK`, $`x_c`$ counts those whose [first failure](11_evaluation_metrics.md#1151-failure-causes) is [`FAILED/F2A/EXISTENCE`](12_logs_manifest.md#target-outcome). This means that the existence rule deleted the primary track while the target was in coverage and a beam and range gate centered on the estimate would still have contained it. Runs with an earlier loss (`F1`) or no confirmation count only in the denominator.

<a id="eq-14-024"></a>
**EQ-14-024 Quantitative-criterion decisions** [D]

```math
\begin{aligned}
\text{False deletion} &:\quad U_{0.05}(x_c,n_c)\le F_{FD}=0.01 &&\text{for every GC-6 setting},\\
\text{Deletion delay} &:\quad \mathrm{median}_c(L)\le c_L K^{ref}_c,\quad c_L=2 &&\text{for every delay setting}.
\end{aligned}
```

For $`x_c\lt n_c`$ the [Clopper–Pearson upper bound](11_evaluation_metrics.md#eq-11-042) $`U_{0.05}`$ is the failure rate at which the chance of at most $`x_c`$ such failures is 0.05.

**Example.** Both the cause and the denominator matter. In a [synthetic case](../../tools/exp/test_gate_confirm.py), 1,500 of 3,000 `OK` runs confirmed the target, with 20 `F2A/EXISTENCE` and one `F2A/COVARIANCE`. The bound for 20 in 3,000 is **0.00967270, a pass**. Counting 21 in 3,000 gives 0.01006461 and counting 20 in 1,500 gives 0.01931609. Both exceed the limit [D].

[TV-VV-014](#tv-vv-014) checks that 20 is the largest passing count. For independent runs at the same true rate in each setting, the chance that all 64 pass is 0.973 at 0.3% and only 0.004 at 0.5% [D].

**Reading the results.** Run the 64 block 2 campaigns into one folder and pass it to [`gate_confirm.py item4`](../../tools/exp/gate_confirm.py) with an existing output folder (`--out`) and the executable used (`--release-exe`). The checker counts outcomes in each PHAROS run's [`targets.csv`](12_logs_manifest.md#1262-targetscsv) and compares them with campaign totals.

In `item4_gc6.csv` only `existence_upper95` decides `pass` or `fail` in `existence_verdict`. A missing campaign gives `not run`. An otherwise valid setting is `incomplete` with fewer than 3,000 `OK` runs or any abort or rejection.

In `item4_summary.csv`, [item 4](#14512-gate-confirmation-runs) is **`met` only if all 64 block 2 settings pass and the supplied executable matches the recorded hashes**. Any `fail` gives `not met`. The verdict is `not run` without campaigns and otherwise `not determined`. If the block 2 campaigns used different executables, or an executable other than the supplied one, the checker stops with an error and gives no verdict.

**Deletion delay.** No public test measures the delay after forced signal loss and no public file lists the settings of [TST-TRK-019](07_tracker_track_management.md#tst-trk-019). In [EQ-14-024](#eq-14-024), $`L`$ counts consecutive missed detections from signal loss through deletion by `EXISTENCE`. Its median may be at most twice the [single-dwell reference](07_tracker_track_management.md#req-trk-021) $`K^{ref}_c`$. [TV-VV-014](#tv-vv-014) checks this limit with example medians only.

### 14.5.9 The 20 Hz decision grid

Does the evaluator check for loss between looks? [TST-EVL-004](11_evaluation_metrics.md#tst-evl-004) checks the [50 ms grid](11_evaluation_metrics.md#eq-11-006) with scripted input, but no public test covers a gap in a full run ([TST-VV-017](#tst-vv-017)).

### 14.5.10 NEES/NIS consistency

Do errors fit the filter's uncertainty when motion follows its model ([REQ-VV-025](#req-vv-025))? No public test checks the [normalized squared errors](11_evaluation_metrics.md#eq-11-021) of state estimates (NEES) and innovations (NIS) in this case ([TST-TRK-024](07_tracker_track_management.md#tst-trk-024)), though the [validation report](../validation.md#tracking-filter) gives mean NEES for six benchmark trajectories.

### 14.5.11 False alarms `ON` versus `OFF`

Do false alarms change position-error losses (`F1`)? [TST-RAD-010](06_radar_sensor_model.md#tst-rad-010) checks the sensor alone, but no public test pairs runs with false alarms enabled and disabled to compare losses ([TST-VV-029](#tst-vv-029)).

### 14.5.12 Gate-confirmation runs

Does the default gate keep single-target failures low without more failures or track swaps for close targets than with the comparison gate `COMB-P99`? **With one target 200 to 760 m behind the other, some upper bounds exceeded their limits** (item 3 below and [validation report](../validation.md#what-is-not-validated)). The `gate_confirm_*.toml` campaigns and checker are public, but their result files are not. The worker-count check and the `mono_cmp_*.toml` campaigns on angle conversions stand at the end of this section.

The [association gate](07_tracker_track_management.md#mdl-trk-gate-v1) screens detections for track updates. The default, `UNION-16`, allows a [squared distance](07_tracker_track_management.md#eq-07-064) up to 16 from any one motion mode's prediction. `COMB-P99` uses the combined prediction and a limit of about 11.34, the 99th percentile of the chi-square distribution with three degrees of freedom. A [campaign arm](10_scenarios.md#inf-campaign-v1) names one configuration.

| Campaign | Comparison | Campaign files |
|---|---|---|
| GC-1 | T1 through T6 separately, one dwell at periods of 0.5, 0.75, 1 and 1.5 s, six arms | [Block 0](../../tests/campaigns/gate_confirm_gc1.toml), [block 1](../../tests/campaigns/gate_confirm_gc1_w1.toml) |
| GC-2B | Same targets, one dwell at 1 s, declared and tenfold mean RCS, three arms | [Block 0](../../tests/campaigns/gate_confirm_gc2b.toml), [block 1](../../tests/campaigns/gate_confirm_gc2b_w1.toml) |
| GC-3 | Two targets, six arms, periods of 1 and 2 s, assignment costs `MAHAL` and `MAHAL-LOGDET` | [Parallel](../../tests/campaigns/gate_confirm_gc3_par.toml), [crossing](../../tests/campaigns/gate_confirm_gc3_cross.toml) |
| GC-6 | [False deletion](#1458-quantitative-criterion-tests-false-deletion-and-deletion-delay), one file per setting and block | [Block 0](../../tests/campaigns/gate_confirm_gc6_c00.toml), [block 2](../../tests/campaigns/gate_confirm_gc6_w2_c00.toml) |

[`gate_confirm.py checklist`](../../tools/exp/gate_confirm.py) reads one folder of campaign outputs with at most one GC-6 block. Its `summary.csv` in the `--out` folder gives one or more verdicts for each item in the table below. The file also lists item 5, which has no run statistic. In GC-1 and GC-2B the [two-stage rule](11_evaluation_metrics.md#eq-11-045) extends undecided cells from 200 to 1,000 runs.

| Item | Comparison | Pass condition |
|---|---|---|
| 1. Single-target failure | GC-1 block 0, `UNION-16`, two-stage decision with a 4% limit on the failure fraction | `PASS` for all 24 target and period combinations |
| 2. Increase in failures | `UNION-16` block 0, 0.5 s vs. 1 s in GC-1 and tenfold vs. declared RCS in GC-2B | One-sided McNemar $`p>0.05`$ for every target in both comparisons |
| 3. Close targets | GC-3, `UNION-16` minus `COMB-P99` at equal settings, with and without updates from another track's look | Every one-sided 95% upper bound at most 0.02 for failure probability and 0.02 swaps per run |
| 4. False deletion | GC-6 block 2 | [EQ-14-024 and the executable check](#1458-quantitative-criterion-tests-false-deletion-and-deletion-delay) |
| 6. Repeat and reference | Repeat items 1 and 2 in block 1. Compare GC-1 block 0 `UNION-16-Q` with 24 reference counts. | Same limits for the repeat and $`\min(1,24\min p)>0.01`$ for the two-sided Fisher tests |

**Paired failures (items 2 and 6).** McNemar's test pairs first-stage runs of equal index with `OK` on both sides. Only pairs with one failure contribute. Under equal rates each such pair is a fair coin toss. The p-value is the chance of at least as many failures as observed on the tested side (0.5 s or tenfold RCS), or 1 if no pair differs. **A pass means no increase was detected. It does not establish equal rates.**

In the [synthetic T1 example](../../tools/exp/test_gate_confirm.py) with ten pairs, runs 1, 2 and 5 fail at 0.5 s and runs 2 and 7 at 1 s. Run 2 fails on both sides, so three pairs differ and two fail only at 0.5 s. This gives $`p=(3+1)/8=0.5`$, a pass [D].

**Reference counts (item 6).** Fisher's exact test compares failures in all `OK` runs of `UNION-16-Q` with counts from an unpublished study of that gate. The checker stores rates for 1,000 runs per cell on T3 through T5 and 200 otherwise. This arm sets the assumed association probability `track_mgmt.exist.pg` to 0.99886601571021468, the chi-square probability up to 16 with three degrees of freedom. With row and column totals fixed, the p-value sums the probabilities of tables no more likely than the observed one.

**Close targets (item 3).** The [parallel targets](../../tests/scenarios/scn_gate_pair_par.toml) fly south toward the radar, `b` behind `a`, until `a` turns right at 40–50 s. The [crossing targets](../../tests/scenarios/scn_gate_pair_cross.toml) fly east and west, with `a` turning left or right at 78–88 s. Turns use 4 or 7 g. When `b` appears, its north coordinate exceeds `a`'s by 200, 300, 500 or 760 m. These offsets fit within the 775 m range gate half-width, so one look can return both echoes. The arm suffix `-OFF` disables updates from another track's look.

A swap occurs when a track changes targets. The checker pairs `OK` runs by index for each target's failure indicator (0 or 1) and total swaps per run. Each upper bound is the mean difference plus its [standard error](#eq-14-032) times the 95th percentile of Student's t distribution with one fewer degree of freedom than pairs. Both geometries require `OK` at all 200 [run indices](#1476-test-random-number-keys) in every compared cell. Otherwise the verdict is `not determined`, or `not run` without GC-3 campaigns.

**Outside the checklist.** `outside_gc1.csv` compares `UNION-16` with `COMMON-16` and `UNION-16-Q` in GC-1 block 0 by [two-sided McNemar tests](11_evaluation_metrics.md#eq-11-048). The [worker-count campaign](../../tests/campaigns/gate_confirm_gc1_threads.toml) repeats six `UNION-16` cells at 1.5 s. Batch files must agree byte for byte across worker counts and their rows must match GC-1. No public script compares them.

**Angle conversions.** Do more targets fail with the default [angle conversion](06_radar_sensor_model.md#mdl-rad-monopulse-v1) `BLAIR-CAL` than with `BLAIR-SIGNAL`? The campaigns below have no public result files. [`mono_compare.py`](../../tools/exp/mono_compare.py) pairs by run index and target ID, reporting counts and, for single targets, one-sided McNemar p-values on first-stage pairs. It sets no pass limit.

[E2](../../tests/campaigns/mono_cmp_e2.toml) and E4 ([W0](../../tests/campaigns/mono_cmp_e4_w0.toml), [W1](../../tests/campaigns/mono_cmp_e4_w1.toml)) vary T4's mean RCS. [E9](../../tests/campaigns/mono_cmp_e9.toml) varies T5's revisit period. E6 ([W0](../../tests/campaigns/mono_cmp_e6_w0.toml), [W1](../../tests/campaigns/mono_cmp_e6_w1.toml)) gives descriptive counts for 100 targets per run. W0 and W1 are two sets of run indices.

[E3](../../tests/campaigns/mono_cmp_e3.toml) multiplies the declared mean RCS of T1 through T6 by 157.34, 125.53, 607.78, 10, 595.50 and 236.02, respectively. The initial [link SNR](06_radar_sensor_model.md#eq-06-007) then rounds to 49.468 dB for all six [D].

## 14.6 L3 multitarget system tests

Test level L3 checks [agreement between runs](#1464-determinism-crn-and-cross-build-reproducibility), [multitarget behavior](#1465-multitarget-sensing-and-association) and the statistics used to compare runs.

### 14.6.1 Dispatcher sufficient-condition property tests

<a id="alg-14-9"></a>
**Algorithm 14.9 DISPATCH-PROPERTY**

No public test checks that a [sufficient condition](08_resource_management.md#eq-08-021) rules out deadline misses on random task sets ([TST-VV-018](#tst-vv-018)). [TV-RRM-012](08_resource_management.md#tv-rrm-012) and [TV-RRM-004](08_resource_management.md#tv-rrm-004) check bounds on fixed sets, while the [dispatcher comparison](#1436-replay-and-statistical-comparison-procedures) checks start times on 500 random sets.

### 14.6.2 Monotonicity across overload levels

No public test checks whether mean tracking lateness and the [mean revisit interval](11_evaluation_metrics.md#eq-11-030) increase with target count ([TST-VV-019](#tst-vv-019)). The [fixed-period test](#1454-monotonicity-across-fixed-revisit-periods) counts pairs in which the longer period gives the larger error.

<a id="eq-14-017"></a>
**EQ-14-017 Jonckheere–Terpstra statistic** [D]

```math
J=\sum_{i\lt j}\sum_{a=1}^{n_i}\sum_{b=1}^{n_j}\psi(x_{ia},x_{jb}),
\qquad
\psi(u,v)=\begin{cases}1&u\lt v\\1/2&u=v\\0&u>v.\end{cases}
```

Level $`i`$ contributes $`n_i`$ retained runs with values $`x_{ia}`$. Each tie counts as half an increase.

<a id="eq-14-018"></a>
**EQ-14-018 Mean, tie-corrected variance and upper tail** [D]

```math
\begin{aligned}
\mathbb E[J]&=(N^2-\sum_i n_i^2)/4,\\
A&=N(N-1)(2N+5)-\sum_i n_i(n_i-1)(2n_i+5)-\sum_j g_j(g_j-1)(2g_j+5),\\
\mathrm{Var}(J)&=\frac{A}{72}
+\frac{\sum_i n_i(n_i-1)(n_i-2)\sum_j g_j(g_j-1)(g_j-2)}{36N(N-1)(N-2)}
+\frac{\sum_i n_i(n_i-1)\sum_j g_j(g_j-1)}{8N(N-1)},\\
z&=\frac{J-\mathbb E[J]}{\sqrt{\mathrm{Var}(J)}},\qquad p=1-\Phi(z).
\end{aligned}
```

Here $`N=\sum_i n_i`$ and $`g_j`$ is the frequency of the $`j`$th distinct value across levels. Omit terms with zero denominator. Nonpositive variance gives $`p=1`$.

The caller chooses the method. The [registry](../../registry/vv.toml) specifies the normal tail for $`N\ge40`$. For smaller samples, [shuffle](#1476-test-random-number-keys) the values 200,000 times, keeping level sizes fixed. If $`J^{(b)}`$ is the score after shuffle $`b`$, use $`p=(1+\#\{b:J^{(b)}\ge J\})/200{,}001`$. [TV-VV-011](#tv-vv-011) checks both methods.

### 14.6.3 The causal chain

No public test relates start delay to pointing error ([TST-VV-020](#tst-vv-020)). A [unit case](../../tests/unit/eval_stats/test_vvstat_tv.cpp) checks rank correlation and the one-sided t test on small samples.

<a id="eq-14-026"></a>
**EQ-14-026 Run-level chain statistics** [D]

```math
\rho_r=\mathrm{Spearman}\big((s_j-r_j)_{j\in\mathcal J_r},(\nu_j)_{j\in\mathcal J_r}\big).
```

For run $`r`$, $`\mathcal J_r`$ contains `TRACK` looks with truth for the primary target. Spearman's $`\rho_r`$ correlates the ranks of [start delay](08_resource_management.md#852-late-jobs-and-records) (start $`s_j`$ minus effective release $`r_j`$) and [normalized pointing error](11_evaluation_metrics.md#eq-11-020) $`\nu_j`$. Ties get average ranks. Unequal lengths, fewer than two pairs or constant ranks give no value.

<a id="eq-14-027"></a>
**EQ-14-027 One-sided t decision** [D]

```math
p=1-F_t\left(\frac{\bar y}{s_y/\sqrt{R'}},R'-1\right).
```

Here $`\bar y,s_y`$ are the mean and sample standard deviation of $`R'`$ run correlations. The [upper tail of the t distribution](11_evaluation_metrics.md#eq-11-047) tests for a positive mean. Fewer than two values raise `VvError`. Constant values give $`p=0`$ if positive and $`p=1`$ otherwise.

### 14.6.4 Determinism, CRN, and cross-build reproducibility

Each comparison varies one aspect of a run under otherwise [identical conditions](03_execution_semantics.md#eq-03-001). [Common random numbers (CRN)](03_execution_semantics.md#363-what-crn-does-and-does-not-guarantee) let different policies share targets and cues.

| What changes | What must agree exactly | Test |
|---|---|---|
| Repeat `SCN-BLAIR-T1` | Five [stream digests](03_execution_semantics.md#eq-03-025), result hash and manifest digest within one process. Result hash across launches. | [REQ-EXE-001](03_execution_semantics.md#req-exe-001) |
| Recording level or campaign detail | Five stream digests and result hash. Across recording levels also the hash of the result settings. | [TST-LOG-005](12_logs_manifest.md#tst-log-005) |
| Maneuver thresholds in evaluation | Digests of `truth`, `timeline`, `meas` and `track` | [TST-EVL-001](11_evaluation_metrics.md#tst-evl-001) |
| Wall-clock delays after dispatch or in layer L2 ordering calls | Five stream digests and result hash for dispatch, encoded timeline for ordering | [TST-RRM-019](08_resource_management.md#tst-rrm-019) |
| Policy (EDF, VKB or WB) | Truth digest, truth rows and cues | [TST-EXE-014](03_execution_semantics.md#tst-exe-014), [TST-LOG-022](12_logs_manifest.md#tst-log-022) |
| GUI pause, step and resume, or live runs at ×1 or maximum speed | Five stream digests, result hash and log file bytes against the batch run | [TST-EXE-021](03_execution_semantics.md#tst-exe-021), [TST-GUI-001](13_gui.md#tst-gui-001) |
| One or four workers, or resume with a damaged `DONE` | Five batch CSV files, `campaign_hash` and `manifest_digest`. After resume also the first ten result hashes per cell. | [TST-EXE-022](03_execution_semantics.md#tst-exe-022), [TST-LOG-024](12_logs_manifest.md#tst-log-024) |

<a id="alg-14-10"></a>
**Algorithm 14.10 CROSS-BUILD**

The public suite checks neither [reproducibility across machines or clean rebuilds](03_execution_semantics.md#385-reproducibility-grades) nor hash agreement between a hook build and the release build. Nor does it replay the recorded dwell commands of a run to compare the stream digests ([TST-VV-027](#tst-vv-027)).

### 14.6.5 Multitarget sensing and association

Two targets in one beam can contribute to one measurement. Tests cover the [sum of echoes](06_radar_sensor_model.md#tv-rad-024) and their [sources](06_radar_sensor_model.md#tst-rad-007), the tracker's [assignment](07_tracker_track_management.md#tst-trk-012) and [candidate reduction](07_tracker_track_management.md#tst-trk-013), and the evaluator's [identity swaps](11_evaluation_metrics.md#tst-evl-012) and [set distance](11_evaluation_metrics.md#tst-evl-022).

### 14.6.6 Error rates of the two-stage sampling rule

How often does the [two-stage rule](11_evaluation_metrics.md#eq-11-045) decide incorrectly? For a 4% limit and true failure probability $`F`$ of 5%, about 0.25% of cells pass. At the limit, 94.1% remain undecided after 1,000 runs [D].

Assume independent `OK` runs with one evaluated target each. Under the [default rule](11_evaluation_metrics.md#111011-sample-size-rules), at most 2 failures in 200 runs give `PASS` and at least 15 give `FAIL`. Otherwise the cell adds 800 runs. The cumulative cutoffs are 27 and 54, with `UNDECIDED` between them.

Probabilities and mean run counts are rounded from [TV-EVL-008](11_evaluation_metrics.md#tv-evl-008). [TV-VV-016](#tv-vv-016) also checks the 4% case.

| $`F`$ | `PASS` | `FAIL` | `UNDECIDED` | Mean number of runs |
|---:|---:|---:|---:|---:|
| 0.01 | 0.999998 | 0.000000 | 0.000002 | 459 |
| 0.03 | 0.350282 | 0.001180 | 0.648537 | 952 |
| 0.04 | 0.028427 | 0.030787 | 0.940786 | 978 |
| 0.05 | 0.002525 | 0.327035 | 0.670440 | 936 |
| 0.08 | 0.000010 | 0.999463 | 0.000527 | 488 |

## 14.7 Regression, golden sets, and statistical decisions

### 14.7.1 Golden set

A *reference run* has stored hashes for detecting changes. Two test files store result hashes.

- [TST-ARC-016](02_system_architecture.md#tst-arc-016) checks each of two single-target runs with a fixed dwell length against its own stored 64-digit result hash. Each run is repeated from both of its resolved files without the line that selects the dwell model.
- [`[app][monopulse]`](../../tests/unit/app/test_run_assembly.cpp) compares the first 16 hexadecimal digits for `SCN-BLAIR-T1`, `SCN-ARC-SINGLE` and `SCN-LOAD-BASE` at run index 0, each with the [default angle conversion](06_radar_sensor_model.md#mdl-rad-monopulse-v1) and `BLAIR-SIGNAL`. The [user guide](../user_guide.md#determinism-and-reproducibility) lists the default prefixes.

A *golden* is a folder with a reference run's five stream digests and full result hash. **The public tree has no goldens**, so the [verification bundles](02_system_architecture.md#255-gui-start-and---verify-bundles) report `SKIP` for them. `--verify golden` names `SCN-ARC-SINGLE`, `SCN-BLAIR-T1`, `SCN-VV-OVERLOAD` and `SCN-VV-VARIANTS` at run index 0. The first two also belong to `--verify smoke`, and the last has no public scenario file. [REQ-VV-018](#req-vv-018) uses temporary goldens.

The [candidate reduction test](../../tests/unit/tracker/test_candidate_reduction.cpp) requires [`SCN-VV-OVERLOAD`](../../tests/scenarios/scn_vv_overload.toml) to match the parsed [300-target scenario](../../scenarios/scn_overload_demo.toml) except for `meta.id` = `SCN-VV-OVERLOAD`, `meta.purpose` = `TEST`, `run.end_us` = `30000000` and recording level `logging.level` = `L1`.

<a id="alg-14-11"></a>
**Algorithm 14.11 MAKE-GOLDEN**

1. Find the scenario in `scenarios/` then `tests/scenarios/`. The [verifier](../../src/app/verify.cpp) uses the lowercase ID with `_` for `-` and adds `.toml`.
2. From an `OK` run's manifest, fill `golden.toml` and `hashes.csv` in `tests/golden/<scenario ID>/` as in [CH02 2.5.5](02_system_architecture.md#255-gui-start-and---verify-bundles).

A changed [result hash](03_execution_semantics.md#eq-03-025) means at least one of the five stream digests differs. A prefix checks only those digits, and even full agreement cannot establish physical accuracy.

<a id="alg-14-12"></a>
**Algorithm 14.12 FIRST-DIVERGENCE**

The public suite has no procedure to locate the first differing record.

### 14.7.2 Updating goldens

There is no public procedure for updating [goldens](#1471-golden-set).

### 14.7.3 Statistical decision rules

<a id="inf-vvstat-v1"></a>
**Each statistical test of the simulator decides alone by its own criterion, without a retry.** A correct model can fail by chance. At the usual threshold of 0.01, the risk of false rejection is at most 1% for a single valid p-value in an agreement test, and no rule limits this risk for the whole suite. Fixed [keys](#1476-test-random-number-keys) give the same p-values under the [same conditions](03_execution_semantics.md#eq-03-001).

In INF-VVSTAT-v1 a small [p-value](#1413-decision-classes) counts against a known distribution (`STAT-H`) or agreement within a reference allowance (`STAT-B`). Passing means the sample did not rule out agreement. For `SHOW` a small p-value supports a trend. A failed trend or bound check leaves the claim unestablished.

| Question | Rule | Statistical pass criterion | Tests |
|---|---|---|---|
| Do detection counts fit? | [EQ-14-008](#eq-14-008) | Each sensor harness combination gives $`p>0.0005`$. Radar cases require $`p>0.01`$ after any adjustment for several p-values. | [TST-VV-012](#tst-vv-012), [TV-RAD-026](06_radar_sensor_model.md#tv-rad-026), [TV-RAD-027](06_radar_sensor_model.md#tv-rad-027) |
| Are look detections independent? | [Three lags](#1452-look-detection-probability-versus-analytical-values) | The joint p-value exceeds 0.0005. | [TST-VV-012](#tst-vv-012) |
| Does a mean or standard deviation fit? | [EQ-14-011](#eq-14-011), [EQ-14-012](#eq-14-012) | After any adjustment, $`p>0.01`$. | [TV-RAD-023](06_radar_sensor_model.md#tv-rad-023), [TV-RAD-025](06_radar_sensor_model.md#tv-rad-025), [TV-RAD-027](06_radar_sensor_model.md#tv-rad-027), [TV-RAD-028](06_radar_sensor_model.md#tv-rad-028), [TV-RAD-035](06_radar_sensor_model.md#tv-rad-035) |
| Does a distribution fit? | [Kolmogorov–Smirnov](#distribution-checks) | The adjusted generator p-value or each fluctuation p-value exceeds 0.01. | [TST-EXE-012](03_execution_semantics.md#tst-exe-012), [TV-TGT-029](05_target_models.md#tv-tgt-029) |
| Do errors grow with period? | [EQ-14-017](#eq-14-017), [EQ-14-018](#eq-14-018), [EQ-14-019](#eq-14-019) | Both metrics give $`p\lt0.01`$ without a retry. | [TST-VV-014](#tst-vv-014) |
| Is false deletion rare enough? | [EQ-14-024](#eq-14-024) | No public result. The 95% upper bound must be at most 0.01 in every setting. | [GC-6](#1458-quantitative-criterion-tests-false-deletion-and-deletion-delay) |
| How much can failures or swaps increase? | Upper end of [EQ-14-032](#eq-14-032) | No public [result files](../validation.md#what-is-not-validated). The 95% upper bounds must be at most 0.02 in failure probability and 0.02 swaps per run. | [GC-3](#14512-gate-confirmation-runs) |

Only [unit tests](../../tests/unit/eval_stats/test_vvstat_tv.cpp) exercise the rules for [normal-sample variance](#eq-14-010), [category counts](#eq-14-030), [Holm with retry](#eq-14-013), [sample planning](#eq-14-015), [rank correlation](#eq-14-026), [positive means](#eq-14-027) and [paired equivalence](#eq-14-032).

**Count tests.** At setting $`c`$, count $`x_c`$ successes in $`n_c`$ independent trials of probability $`p_c`$. The single and joint tests raise `VvError` for $`n_c\lt2`$ or $`p_c`$ outside $`[0,1]`$.

<a id="eq-14-009"></a>
**EQ-14-009 Exact two-sided binomial p-value** [D]

```math
p_c^{bin}=\min\left(1,2\min\{\Pr(X\le x_c),\Pr(X\ge x_c)\}\right),
\qquad X\sim\mathrm{Bin}(n_c,p_c).
```

Both tails include the observed count.

<a id="eq-14-008"></a>
**EQ-14-008 Multicell goodness of fit** [D]

```math
\begin{aligned}
V_c&=n_cp_c(1-p_c),\qquad C=\#\{c:0\lt p_c\lt1\},\\
X^2&=\sum_{c\in\mathcal C_\chi}\frac{(x_c-n_cp_c)^2}{V_c}
+\sum_{c\in\mathcal C_e}Q_1^{-1}(p_c^{bin}),\qquad p=Q_C(X^2).
\end{aligned}
```

Each independent setting with $`0\lt p_c\lt1`$ adds one degree of freedom. Those with $`V_c\ge V_{min}=25`$ form $`\mathcal C_\chi`$ and use the normal approximation. The other random settings $`\mathcal C_e`$ use the chi-square value with upper tail $`p_c^{bin}`$, zero at $`p_c^{bin}=1`$.

**Deterministic settings** ($`p_c=0`$ or $`1`$) contribute zero for a match. Any mismatch gives $`X^2=\infty`$ and $`p=0`$. Matching deterministic settings alone give $`p=1`$.

For example, take the [test triples](../../tests/unit/eval_stats/test_vvstat_tv.cpp) $`(x_c,n_c,p_c)=(0,10,0),(55,100,0.5),(10,10,1),(45,100,0.5)`$. Only the second and fourth contribute, each $`5^2/25=1`$. Thus $`C=2`$ and $`p=Q_2(2)=e^{-1}`$.

<a id="eq-14-030"></a>
**EQ-14-030 Multinomial goodness of fit** [D]

```math
X_M^2=\sum_{j=1}^{n_{cat}}\frac{(O_j-N\pi_j)^2}{N\pi_j},
\qquad N=\sum_j O_j,\qquad p=Q_{n_{cat}-1}(X_M^2).
```

Category $`j`$ has count $`O_j`$ and probability $`\pi_j`$. While the smallest expected count is below five, merge its category with the neighbor of smaller expectation, adding observed and expected counts. Ties for the minimum or between neighbors favor the earlier category. Use the remaining $`n_{cat}`$ categories. Unequal list lengths or fewer than two categories before or after merging raise `VvError`.

<a id="eq-14-010"></a>
**EQ-14-010 Variance of a normal sample** [D]

```math
X_v=(N-1)s^2/\sigma_0^2,\qquad
p=\min(1,2\min\{1-Q_{N-1}(X_v),Q_{N-1}(X_v)\}).
```

Here $`s^2`$ is the sample variance of $`N\ge2`$ observations and $`\sigma_0`$ is the expected standard deviation.

<a id="eq-14-011"></a>
**EQ-14-011 Band test for an approximate reference** [A] to allow for approximation error in the reference

```math
p^B=\begin{cases}
1 & \lvert\hat\theta-\theta_{ref}\rvert\le b_0,\\
2\left[1-G\left((\lvert\hat\theta-\theta_{ref}\rvert-b_0)/\widehat{SE}\right)\right]&\text{otherwise}.
\end{cases}
```

Only deviations of the estimate $`\hat\theta`$ from $`\theta_{ref}`$ beyond $`b_0`$ count. For an exact reference $`b_0=0`$. With known standard error $`\widehat{SE}`$, `band_p` uses `units` = 0 and $`G=\Phi`$. For $`U`$ independent units, $`G`$ is the [cumulative t distribution](11_evaluation_metrics.md#eq-11-047) with $`U-1`$ degrees of freedom. Negative unit counts and counts from 1 to 49 raise `VvError`.

<a id="eq-14-012"></a>
**EQ-14-012 Standard error across independent units** [D]

```math
\hat\theta=\frac1U\sum_{u=1}^U\theta_u,\qquad
\widehat{SE}=\sqrt{\frac{\sum_{u=1}^U(\theta_u-\hat\theta)^2}{U(U-1)}}.
```

In the [radar block tests](../../tests/unit/radar/radar_test_util.hpp) each of $`U=100`$ blocks supplies a mean or standard deviation $`\theta_u`$.

<a id="distribution-checks"></a>
**Distribution checks.** [Random words](03_execution_semantics.md#tv-exe-001) must match exactly. The Kolmogorov–Smirnov test checks the distribution separately. For $`N`$ draws, $`D_N`$ is the largest absolute difference between the observed and expected cumulative distribution functions. With $`x=\sqrt N D_N`$ the asymptotic p-value is $`2\sum_{j=1}^{\infty}(-1)^{j-1}\exp(-2j^2x^2)`$, clamped to $`[0,1]`$.

The [generator limits](03_execution_semantics.md#req-exe-015) are 3.2905 for absolute standardized errors of means and variances and 1.9495 for $`x`$. Each is exceeded with probability about 0.001 under its reference distribution [D].

**Several p-values in one test.** More values give more chances for a small one. The Bonferroni adjustment multiplies the minimum by the count and caps the result at one. The [generator test](../../tests/unit/base/test_rng_moments.cpp) combines 35. The [radar tests](../../tests/unit/radar/test_mc.cpp) combine five for TV-RAD-023, three for TV-RAD-025, two for TV-RAD-027 and 21 for TV-RAD-035.

The [sensor harness](#1452-look-detection-probability-versus-analytical-values) applies $`0.01/20=0.0005`$, the first Holm cutoff for 20 tests, to each of its five p-values. The labels “S1 bundle” and “S3 bundle” group tests and are unrelated to [static check S1](#1424-static-checks).

**Families of tests.** For $`m`$ tests judged together, the family-wise error rate is the probability of rejecting at least one true hypothesis. Only [TV-VV-009](#tv-vv-009) uses the rule below, which limits it.

<a id="eq-14-013"></a>
**EQ-14-013 Family decision** [A] to reduce false failures by requiring a second rejection

```math
\mathcal R_0=\mathrm{Holm}_{\alpha_F}\big((p_t^{(0)})_{t=1}^m\big),
\qquad \mathcal D=\{t\in\mathcal R_0:p_t^{(1)}\le\alpha_R\}.
```

Holm limits the family-wise error rate to $`\alpha_F=0.01`$. The failure set $`\mathcal D`$ requires rejection again at $`\alpha_R=0.01`$.

<a id="alg-14-6"></a>
**Algorithm 14.6 BUNDLE-DECIDE**

1. Supply an identifier and first-round p-value $`p_t^{(0)}`$ for each test $`t`$. The length of this list sets $`m`$.
2. Form the rejection set $`\mathcal R_0`$ by [Holm's rule](11_evaluation_metrics.md#eq-11-050).
3. Supply each rejected test with one retry value $`p_t^{(1)}`$ from a fresh sample. A missing value raises `VvError`.
4. Return results in input order, with `kPass` outside $`\mathcal R_0`$, `kFail` in $`\mathcal D`$ and `kRerunPass` for the remaining first-round rejections.

<a id="eq-14-014"></a>
**EQ-14-014 Probability of a false failure** [D]

```math
\Pr(\mathcal D\ne\varnothing)
\le\alpha_R\,\mathbb E\lvert\mathcal R_0\rvert
\le\alpha_R\sum_{j=1}^{m}\binom mj
\left(\frac{\alpha_F}{m-j+1}\right)^j.
```

Assume all hypotheses hold, p-values are valid and retries are independent of the first round. The second bound also needs independent first-round values, since $`j`$ rejections require $`j`$ values at or below Holm's $`j`$th cutoff. At $`m=20`$ it gives about $`1.0053\times10^{-4}`$.

**Planning the sample.** [TV-VV-010](#tv-vv-010) checks sample size and detectable changes at the strictest first-round level $`\alpha_F/m`$. Power $`1-\beta=0.9`$ is the target probability of detecting the specified change in that round.

<a id="eq-14-015"></a>
**EQ-14-015 Sample size for a proportion** [D]

```math
n_{req}=\left\lceil\left(
\frac{(z_{1-\alpha_F/(2m)}+z_{1-\beta})\sqrt{p_c(1-p_c)}}{\delta}
\right)^2\right\rceil.
```

Here $`z_q`$ is the standard normal quantile at probability $`q`$ and $`\delta`$ the absolute change to detect.

<a id="eq-14-016"></a>
**EQ-14-016 Minimum detectable change across cells** [D]

```math
\begin{aligned}
\Pr\{{\chi'}^2_{N_{cell}}(\lambda_{req})>Q_{N_{cell}}^{-1}(\alpha_F/m)\}&=1-\beta,\\
\delta_{one}=\sqrt{\lambda_{req}p_c(1-p_c)/n_c},\qquad
\delta_{all}&=\delta_{one}/\sqrt{N_{cell}}.
\end{aligned}
```

The $`N_{cell}`$ settings share $`n_c`$ and $`p_c`$. The noncentrality $`\lambda_{req}`$ shifts the chi-square distribution to give the required power for a change in one setting or an equal change in magnitude in all settings.

**Standard deviation.** For $`N`$ normal values let $`d=N-1`$ and $`\varrho`$ be the ratio of true to expected standard deviation. Both tails of the [variance test](#eq-14-010) count toward power. Set $`c_{lo}=Q_d^{-1}(1-\alpha_F/(2m))`$ and $`c_{hi}=Q_d^{-1}(\alpha_F/(2m))`$.

```math
Q_d(c_{hi}/\varrho^2)+1-Q_d(c_{lo}/\varrho^2)=1-\beta.
```

The relative change is $`\lvert\varrho-1\rvert`$. Solve on $`[1,2]`$ for an increase and $`[0.5,1]`$ for a decrease.

<a id="eq-14-032"></a>
**EQ-14-032 Paired equivalence and paired-difference intervals** [D]

```math
\begin{aligned}
\Delta y_r&=y^M_r-y^P_r,\qquad
\overline{\Delta y}=\frac1U\sum_{r=1}^U\Delta y_r,\qquad
s_\Delta^2=\frac{\sum_{r=1}^U(\Delta y_r-\overline{\Delta y})^2}{U-1},\\
\mathrm{se}_\Delta&=s_\Delta/\sqrt U,\qquad
\Delta_m=\max(\kappa s_P,\delta_{floor}),\\
\mathrm{equivalent}&\iff
\left[\overline{\Delta y}-t_{1-\alpha_T,U-1}\mathrm{se}_\Delta,\ \overline{\Delta y}+t_{1-\alpha_T,U-1}\mathrm{se}_\Delta\right]
\subset(-\Delta_m,\Delta_m).
\end{aligned}
```

The inputs are paired differences and a margin. Each pair compares a reference $`y^M_r`$ with PHAROS $`y^P_r`$ on the same input. For ratios use $`\kappa=0.25`$, PHAROS sample standard deviation $`s_P`$ and floor $`\delta_{floor}=0.005`$ to keep the margin positive [A]. Fewer than 50 pairs raise `VvError` by default in the equivalence test. At $`\alpha_T=0.05`$ per side the 90% t interval decides equivalence. The test also returns a 95% interval. Constant differences give zero standard error.

<a id="eq-14-019"></a>
**EQ-14-019 Property demonstration (`SHOW`)** [A] because either sample can demonstrate the specified direction

```math
\mathrm{pass}\iff (p^{(0)}\lt\alpha_S)
\ \lor\ (p^{(1)}\text{ supplied and }p^{(1)}\lt\alpha_S),
\qquad\alpha_S=0.01.
```

A second p-value is optional. With two valid p-values the probability of a false demonstration is at most 0.02, the sum of the two individual limits.

**Record of INF-VVSTAT-v1** ([registry](../../registry/vv.toml))

| Field | Specification |
|---|---|
| Variants | `STANDARD` [A] fixes a common set of rules so test programs can reproduce decisions. |
| Numerical method | To preserve small probabilities, sum each binomial tail directly from the count or outward from the mode if the tail crosses it. Chi-square tails use the incomplete gamma series for $`x\lt d+2`$ and a continued fraction otherwise. The series and binomial sums past the mode stop below a relative term of $`10^{-17}`$. Normal and chi-square quantiles use 200 bisections. |
| Constants | These are test constants only. `vv.alpha_family`, `vv.alpha_retry` and `vv.show_alpha` are 0.01, `vv.power` is 0.9, `vv.chi2_min_var` is 25, `vv.min_units` is 50, `vv.equiv.alpha` is 0.05 and `vv.equiv.kappa` ($`\kappa`$) is 0.25. The 200,000 permutations use [`vv.seed.master`](#1476-test-random-number-keys). |
| Reference values | Two mean sampling periods give [context](#1446-earlier-solution-results-as-contextual-references). `vv.ref.t_lo_s` is 0.85 s [P] [Blair and Watson (1996)](C_references.md#blair1996tr), p. 1-4. `vv.ref.t_hi_s` is 2.71 s [P] [Kirubarajan et al. (1998)](C_references.md#kirubarajan1998immpdaf), p. 1128, Table III. No file can set them and no run reads them. |
| Code | [Interface](../../tests/vvstat/vvstat.hpp), [distributions](../../tests/vvstat/vvstat_dist.cpp), [decisions](../../tests/vvstat/vvstat_tests.cpp) |
| Tests | [TST-VV-005](#tst-vv-005), [TV-VV-001](#tv-vv-001), [TV-VV-007](#tv-vv-007) through [TV-VV-011](#tv-vv-011), [TV-VV-018](#tv-vv-018) |
| Sources | [B] [Holm (1979)](C_references.md#holm1979simple), [Clopper and Pearson (1934)](C_references.md#clopper1934use), [Jonckheere (1954)](C_references.md#jonckheere1954distribution), [Terpstra (1952)](C_references.md#terpstra1952asymptotic), [Schuirmann (1987)](C_references.md#schuirmann1987comparison) |

### 14.7.6 Test random-number keys

Which random numbers do the tests draw? Each [key](03_execution_semantics.md#eq-03-012) fixes a sequence of 64-bit words. To repeat the draws, use the same keys and apply the same transformations in the same order. The tables below give master seeds and run indices for the gate campaigns and selected statistical tests. Gate campaigns count runs $`j`$ from zero in each cell and block $`w`$. The [base index](03_execution_semantics.md#362-run-indices-and-cells) is $`r`$ at $`j=0`$. For the test programs, the table uses $`M_V=20{,}261{,}023`$ (`vv.seed.master`), chapter number $`a`$ and `TST` suffix $`h`$.

| Test | Master seed | Run index $`r`$ |
|---|---|---|
| [GC-6](#1458-quantitative-criterion-tests-false-deletion-and-deletion-delay) | 20,261,111 | $`w\cdot2^{28}+10^6c+j`$, block 0 or 2, setting $`c`$ = 0–63, $`j`$ = 0–2,999. Only block 2 can give `met`. |
| [GC-1 and GC-2B](#14512-gate-confirmation-runs) | 20,261,111 | $`w\cdot2^{28}+j`$, block 0 or 1. All cells use $`j`$ = 0–199, extended to 999 for undecided cells. |
| [GC-3](#14512-gate-confirmation-runs) | 20,261,111 | Block 0 only, $`r=j`$ = 0–199. |
| Sensor tests and [period sweep](#1454-monotonicity-across-fixed-revisit-periods) | $`M_t=2^{32}(1000a+h)+M_V`$ | $`10^6c+j`$ for setting $`c`$ and run or sample block $`j`$, both from zero. |
| Inputs with [purpose 99](03_execution_semantics.md#361-purpose-codes) (`TEST`) | Usually $`M_V`$ | 0 in the examples below. |

**GC-6 example.** The file number is the [setting](#1458-quantitative-criterion-tests-false-deletion-and-deletion-delay) $`c`$. In [`w2_c01`](../../tests/campaigns/gate_confirm_gc6_w2_c01.toml), $`w=2`$ and $`c=1`$. Thus `run_index_base` is $`2\cdot2^{28}+10^6=537{,}870{,}912`$.

**Test inputs.** The [stream key](03_execution_semantics.md#eq-03-012) takes master seed, run index, purpose, entity and index. For purpose 99 the usual entity is $`1000a+h`$, with separate indices for different streams. The [target test](../../tests/unit/targets/test_blair6.cpp) uses entity 5,004 and indices 1, 4, 5 and 6.

For [TV-VV-011](#tv-vv-011), [shuffle](../../tests/vvstat/vvstat_tests.cpp) $`b=0,\ldots,199{,}999`$ uses $`(M_V,0,99,14{,}005,10^6+b)`$ for both samples. Each shuffle starts with the original values in level order. For $`i=N-1`$ down to 1, swap positions $`i`$ and `uniform_int(0,i)`, inclusive, then split the shuffled values at the original level boundaries.

**Model draws.** With $`M_t`$ and [model purposes](03_execution_semantics.md#361-purpose-codes), the [sensor harness](../../tests/unit/app/test_harness_vv.cpp) starts at 0.1 s and [radar look blocks](../../tests/unit/radar/test_mc.cpp) at 1 s. Both advance by 0.1 s per look, numbering dwells from zero.

| Test | $`1000a+h`$ | Settings $`c`$ | $`j`$ |
|---|---|---|---|
| [TST-VV-012](#tst-vv-012) | 14,012 | 0–24 `OR-SW3`, 25–26 its offsets at half and full one-way beamwidth, 27–51 `OR-SW4`, 52–76 `NCI-SW3`, 77–101 `NCI-SW4`, 102 independence. Each group of 25 covers 50 to 130 km in 20 km steps, with $`k=1,\ldots,5`$ at each range. | 0 for both sample sizes |
| [TST-VV-014](#tst-vv-014) | 14,014 | 0–3 for periods of 0.5, 1, 1.5 and 2 s | 0–19 |
| [TST-VV-015](#tst-vv-015) | 14,015 | 0–9 for range offsets of magnitude 44.999, 45, 774.999, 775.001 and 776 m, negative then positive at each magnitude | 0 |
| TV-RAD-023 | 6,011 | 0–3 in test order | 0–99 |
| TV-RAD-025 | 6,012 | 0 and 1 for angles at 8 and 12 dB, 4 for the offset, 9 for receiver noise in the sample comparison | 0–99 for 0, 1 and 4. Only 0 and 1 for 9 |
| TV-RAD-026 | 6,013 | 0–4 in test order | 0 |
| TV-RAD-027 | 6,009 | 0 and 2 for one dwell, 1 for three dwells | 0 |
| TV-RAD-028 | 6,010 | 0 | 0–99 |
| TV-RAD-035 | 6,017 | 0–6 in test order | 0–99 |

### 14.7.7 Test-sensitivity demonstration

The public suite has no sensitivity test that injects defects into separate builds.

## 14.8 Testing a policy extension

The [policy guide](../policy_guide.md#test-the-rule-before-comparing-outcomes) covers registration and checks of job order and start times. [TST-SYS-011](01_requirements.md#tst-sys-011) tests its example `CLASSFP`.

## 14.9 Release checks

The [validation report](../validation.md#how-to-rerun-a-check) explains how to repeat the [recorded checks](../../results/VALIDATION/README.txt) and [compares the two paper campaigns with the v1.0.0 archive](../validation.md#repeatability-and-paper-results).

## 14.10 Test definitions

Each module's index defines its tests. [Section 14.10.11](#141011-tests-defined-in-this-chapter-vv) defines `TST-VV` tests.

Pass the tag in the index row, in quotes, to the Catch2 test program that contains the file. Its [build unit](02_system_architecture.md#2102-cmake-configuration) in [`cmake/units`](../../cmake/units) names the program.

| Selected test files | Test program |
|---|---|
| `test_harness_vv.cpp` and `test_l2_checks.cpp` | `pu_runctx_tests` |
| `test_vvstat_tv.cpp` and `test_vvstat_binom.cpp` | `pu_eval_stats_vvstat_tests` |
| `test_tv_vectors.cpp` and `test_tv_harness.cpp` | `pu_tv_pipeline_tests` |
| `test_mc.cpp` and `test_sensor_cases.cpp` | `pu_radar_tests` |
| `test_verify.cpp` | `pu_cli_tests` |

For example, `pu_runctx_tests.exe "[mc][TST-VV-012]"` selects the [full sample](#1452-look-detection-probability-versus-analytical-values) of [TST-VV-012](#tst-vv-012) by matching both tags.

### 14.10.1 Execution semantics (CH03)

The [execution tests](03_execution_semantics.md#311-test-vector-and-test-summaries) include separate [numerical vectors](03_execution_semantics.md#3106-n3n1n2-test-vectors).

### 14.10.2 Coordinates and Earth (CH04)

<a id="tst-geo-001"></a><a id="tst-geo-002"></a><a id="tst-geo-003"></a><a id="tst-geo-004"></a><a id="tst-geo-005"></a><a id="tst-geo-006"></a><a id="tst-geo-007"></a><a id="tst-geo-008"></a><a id="tst-geo-009"></a><a id="tst-geo-010"></a><a id="tst-geo-011"></a><a id="tst-geo-012"></a><a id="tst-geo-013"></a><a id="tst-geo-014"></a><a id="tst-geo-015"></a><a id="tst-geo-016"></a>
A `TST-GEO-<nnn>` tag on a [geometry test](04_coordinates_earth.md#472-test-vectors) maps to `REQ-GEO-<nnn>` under [frames](04_coordinates_earth.md#req-geo-001), [Earth models](04_coordinates_earth.md#req-geo-008), [line of sight](04_coordinates_earth.md#req-geo-012) or [coverage](04_coordinates_earth.md#req-geo-014). [REQ-GEO-006](04_coordinates_earth.md#req-geo-006) and [REQ-GEO-013](04_coordinates_earth.md#req-geo-013) have no public test.

### 14.10.3 Targets (CH05)

The [target vectors](05_target_models.md#512-test-vectors) and [requirements](05_target_models.md#513-requirements) cover motion, fluctuations and cues. The [speed test](../../tests/unit/targets/test_aircraft_seg.cpp) `[targets][airseg][checks]` accepts 50 m/s and flags the next smaller binary64 value on 24 courses with both Earth models.

### 14.10.4 Radar sensor (CH06)

The [sensor tests](06_radar_sensor_model.md#615-test-vector-collection) include a [detection probability sweep](06_radar_sensor_model.md#6106-test-vectors-p_d-versus-range).

### 14.10.5 Tracking and track management (CH07)

The [tracker index](07_tracker_track_management.md#714-test-vectors-and-tests) includes the comparison of reduced and exhaustive assignment in every dwell of a 300-target run ([TST-TRK-013](07_tracker_track_management.md#tst-trk-013)).

### 14.10.6 Resource management (CH08)

<a id="tv-rrm-029"></a><a id="tst-rrm-017"></a><a id="tv-rrm-007"></a>
The [resource management tests](08_resource_management.md#816-tests) cover scheduling and policy requests.

### 14.10.7 Built-in algorithms (CH09)

<a id="tst-alg-012"></a><a id="tst-alg-018"></a><a id="tv-alg-011"></a><a id="tv-alg-013"></a><a id="tv-alg-015"></a>
The [policy index](09_scheduling_algorithms.md#912-tests) covers requested intervals, dwell counts and job order.

### 14.10.8 Scenarios (CH10)

The [scenario tests](10_scenarios.md#109-test-vectors-and-test-summary) include [generator vectors](10_scenarios.md#1046-test-vectors). [Path tests](../../tests/unit/scenario/test_resolver.cpp) `[scenario]` check rejection of invalid maneuver times.

### 14.10.9 Evaluation (CH11)

The [evaluation index](11_evaluation_metrics.md#1113-test-vectors-and-tests) covers metrics and statistics. At the minimum `evaluation.stat.alpha` of 0.001, an [aggregation case](../../tests/unit/campaign/test_aggregate_tv.cpp) `[campaign]` requires the method [`DEC_MAX`](11_evaluation_metrics.md#eq-11-044) and a confidence level of 0.9995 on 16 decision rows.

### 14.10.10 Logs and manifests (CH12)

The [recording index](12_logs_manifest.md#1212-test-vectors-and-test-summary) covers files and hashes. Two [policy tests](../../tests/unit/cli/test_pattern.py) check admission counts (`pu_policy_pattern`) and omission of `admission` when no decision was deferred (`pu_policy_config`).

### 14.10.11 Tests defined in this chapter (VV)

The [vector index](#1411-test-vectors) gives the limits for individual vectors.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tst-vv-005"></a>TST-VV-005 | [TV-VV-001](#tv-vv-001), [TV-VV-007](#tv-vv-007) through [TV-VV-011](#tv-vv-011) and [TV-VV-018](#tv-vv-018). [EQ-14-008](#eq-14-008) with mixed, deterministic and impossible counts. | Vector limits and exact degrees of freedom. Mixed case statistic exactly 2, p-value $`e^{-1}`$ within `1e-12` relative error. Deterministic matches and impossible counts give 1 and 0 exactly. | [test_tv_vectors.cpp](../../tests/unit/tv/test_tv_vectors.cpp) and [test_vvstat_tv.cpp](../../tests/unit/eval_stats/test_vvstat_tv.cpp) `[TST-VV-005]` |
| <a id="tst-vv-012"></a>TST-VV-012 | [TV-VV-005](#tv-vv-005) and [detection counts](#1452-look-detection-probability-versus-analytical-values) versus unrounded probabilities for four combinations. Independence at lags of 1, 2 and 10 looks. | Each of five p-values above 0.0005 for both the reduced and full samples. | [test_harness_vv.cpp](../../tests/unit/app/test_harness_vv.cpp) `[app][vv][TST-VV-012]` for all cases, full sample `[mc][TST-VV-012]` |
| <a id="tst-vv-014"></a>TST-VV-014 | Increasing trend in cross-range pointing error (metric 21) and position error after updates (metric 10) at [four revisit periods](#1454-monotonicity-across-fixed-revisit-periods) in `SCN-ARC-SINGLE`. | All 20 runs per period `OK`, at least 10 with both metrics. Every omitted run must lack both and have a failed target. Both Jonckheere–Terpstra p-values below 0.01 without a retry. | [test_l2_checks.cpp](../../tests/unit/app/test_l2_checks.cpp) `[mc][app][l2][TST-VV-014]` |
| <a id="tst-vv-015"></a>TST-VV-015 | Range gate, bin and measured range at [ten gate offsets](#1456-range-gates-and-measurements), 200 looks each. | At least 180 looks with detections per in-gate offset and none outside. Each first detection in the expected bin at exactly the gate center plus 90 m times the bin index. | [test_harness_vv.cpp](../../tests/unit/app/test_harness_vv.cpp) `[app][vv][TST-VV-015]` |

<a id="tst-vv-016"></a>TST-VV-016, the comparison of observed deletion rates with [TV-VV-013](#tv-vv-013), is always skipped in [test_harness_vv.cpp](../../tests/unit/app/test_harness_vv.cpp) `[app][vv][TV-VV-013]`.

**Without a public test** <a id="tst-vv-001"></a>TST-VV-001, <a id="tst-vv-004"></a>TST-VV-004, <a id="tst-vv-006"></a>TST-VV-006, <a id="tst-vv-007"></a>TST-VV-007, <a id="tst-vv-008"></a>TST-VV-008, <a id="tst-vv-009"></a>TST-VV-009, <a id="tst-vv-010"></a>TST-VV-010, <a id="tst-vv-011"></a>TST-VV-011, <a id="tst-vv-017"></a>TST-VV-017, <a id="tst-vv-018"></a>TST-VV-018, <a id="tst-vv-019"></a>TST-VV-019, <a id="tst-vv-020"></a>TST-VV-020, <a id="tst-vv-021"></a>TST-VV-021, <a id="tst-vv-027"></a>TST-VV-027, <a id="tst-vv-028"></a>TST-VV-028 and <a id="tst-vv-029"></a>TST-VV-029.

### 14.10.12 System requirements (CH01)

The [system index](01_requirements.md#155-tests-delegated-to-ch14) covers requirements that span modules.

### 14.10.13 System architecture (CH02)

The [architecture index](02_system_architecture.md#212-test-vectors-and-test-index) covers the truth firewall, plug-in registration, build settings and the package check.

### 14.10.14 GUI (CH13)

The [GUI vectors](13_gui.md#138-test-vectors) and [tests](13_gui.md#139-required-tests) cover live display, replay and comparison, including [TST-GUI-014](13_gui.md#tst-gui-014) on pairs of run folders.

### 14.10.15 Experiment protocol (CH15)

The [experiment index](15_experiment_protocol.md#157-test-vectors-and-tests) covers static revisit tables and the two paper campaigns.

### 14.10.16 Document rules (Appendices D and E)

<a id="tv-doc-102"></a><a id="tv-doc-103"></a><a id="tv-doc-104"></a><a id="tv-doc-105"></a><a id="tv-doc-106"></a><a id="tv-doc-107"></a><a id="tv-doc-108"></a><a id="tv-doc-109"></a><a id="tv-doc-110"></a><a id="tv-doc-111"></a><a id="tv-doc-112"></a><a id="tv-doc-113"></a><a id="tv-doc-114"></a><a id="tst-doc-004"></a><a id="tst-doc-101"></a><a id="tst-doc-102"></a><a id="tst-doc-103"></a><a id="tst-doc-104"></a><a id="tst-doc-105"></a><a id="tst-doc-106"></a><a id="tst-doc-107"></a><a id="tv-doc-101"></a><a id="tv-doc-115"></a><a id="tv-doc-117"></a><a id="tv-doc-118"></a>
For two synthetic configurations, <a id="tv-doc-116"></a>TV-DOC-116 checks the exact list and order of deviations per model and the separate list for the document in [test_models.cpp](../../tests/unit/manifest/test_models.cpp) `[manifest][TV-DOC-116]`.

### 14.10.17 Publication checks (Appendix F)

The publication checks <a id="tv-pub-009"></a>TV-PUB-009 and <a id="tv-pub-017"></a>TV-PUB-017 have no public test.

## 14.11 Test vectors

Only [TV-VV-001](#tv-vv-001) has a vector file. The other tested vectors use data in the test programs.

In the table, *abs* and *rel* give the limits on absolute and relative error. *Half a unit* refers to the last printed digit of a rounded reference.

| ID | What it checks | Tolerance | File and tag |
|---|---|---|---|
| <a id="tv-vv-001"></a>TV-VV-001 | Seven binary64 distances in units of the last place and five absolute differences with their pass decisions | Exact distances, differences and decisions | [TV-VV-001.toml](../../tests/vectors/TV-VV-001.toml) and [bind_vv.cpp](../../tests/harness/bindings/bind_vv.cpp) `[TV][VV][tests][TST-VV-005]` |
| <a id="tv-vv-005"></a>TV-VV-005 | Mean signal-to-noise ratio per dwell at five ranges. Detection probabilities for [four combinations](#1452-look-detection-probability-versus-analytical-values) with one to five dwells. Pointing loss at two offsets at 50 km. | abs `5e-7` dB and `5e-7 + 1e-12` in probability. Offset loss abs `5e-5` dB. Probability abs `5e-7` at half the one-way beamwidth and `5e-10` at the full width. | [test_harness_vv.cpp](../../tests/unit/app/test_harness_vv.cpp) `[app][vv][TV-VV-005]` |
| <a id="tv-vv-007"></a>TV-VV-007 | Two-sided binomial, variance and band tests, multinomial fit and inverse chi-square transformation | rel `1e-12` for variance statistics, `1e-9` for multinomial statistics and `1e-6` for probabilities and inverse values. Exact endpoints and degrees of freedom, half a unit for rounded checks. | [test_vvstat_tv.cpp](../../tests/unit/eval_stats/test_vvstat_tv.cpp) `[vvstat][TV-VV-007]` |
| <a id="tv-vv-008"></a>TV-VV-008 | Individual contributions, total and p-value for two groups of five binomial settings, plus an impossible count | rel `1e-6`, half a unit for rounded p-values. Exact zeros, method flags and degrees of freedom where checked. | [test_vvstat_tv.cpp](../../tests/unit/eval_stats/test_vvstat_tv.cpp) `[vvstat][TV-VV-008]` |
| <a id="tv-vv-009"></a>TV-VV-009 | Holm adjustment and retest decisions for six tests, rejection of missing retest input, thresholds and error calculations for a family of 20 | abs `1e-15` for adjusted p-values, half a unit for rounded values, exact decisions and exception | [test_vvstat_tv.cpp](../../tests/unit/eval_stats/test_vvstat_tv.cpp) `[vvstat][TV-VV-009]` |
| <a id="tv-vv-010"></a>TV-VV-010 | Required sample sizes, minimum detectable changes in one or all settings and increases and decreases in standard deviation | Exact sample sizes, rel `1e-4` for changes and the chi-square noncentrality parameter, half a unit for rounded checks | [test_vvstat_tv.cpp](../../tests/unit/eval_stats/test_vvstat_tv.cpp) `[vvstat][TV-VV-010]` |
| <a id="tv-vv-011"></a>TV-VV-011 | Jonckheere–Terpstra trend test on two data sets with ties, permutations and a constant case | Exact statistic, mean, counts and constant-case p-value. Variance, standardized statistic and normal p-value rel `1e-6`, permutation p-value rel `1e-12`. | [test_vvstat_tv.cpp](../../tests/unit/eval_stats/test_vvstat_tv.cpp) `[vvstat][TV-VV-011]` |
| <a id="tv-vv-013"></a>TV-VV-013 | Count of consecutive missed detections to deletion and probability of false deletion in nine cases of [EQ-14-023](#eq-14-023). | Exact counts and abs `5e-7` for probability. | [test_harness_vv.cpp](../../tests/unit/app/test_harness_vv.cpp) `[app][vv][TV-VV-013]` |
| <a id="tv-vv-014"></a>TV-VV-014 | False-deletion limit at 20 versus 21 events in 3,000 runs, pass probabilities for one, 16 and 64 settings, sign-test cutoff for 500 trials and deletion-delay decisions | Exact cutoffs and decisions. Rounded limits and probabilities abs `5e-7` in the application test, full-precision references rel `1e-6` in the statistics test. | [test_harness_vv.cpp](../../tests/unit/app/test_harness_vv.cpp) `[app][vv][TV-VV-014]`, [test_vvstat_tv.cpp](../../tests/unit/eval_stats/test_vvstat_tv.cpp) `[vvstat][TV-VV-014]` |
| <a id="tv-vv-016"></a>TV-VV-016 | Two-stage decision boundaries at failure probability 0.04, probability of no pass at 0.01 and binomial upper tails for 20,000 trials at 0.05 | Exact cutoffs. At 0.04, abs `1e-6` for probabilities and 0.005 runs for the mean. Other probabilities rel `1e-6`, half a unit for the rounded value. Upper tail above `1e-4` at 1,117 events and at most `1e-4` at 1,118. | [test_vvstat_tv.cpp](../../tests/unit/eval_stats/test_vvstat_tv.cpp) `[vvstat][TV-VV-016]` |
| <a id="tv-vv-018"></a>TV-VV-018 | Paired equivalence margins and intervals for 50 varying or constant differences, and rejection of 49 inputs | rel `1e-9` for the varying sample's estimates, critical value and interval endpoints. Exact margins, decisions, constant cases and exception. | [test_vvstat_tv.cpp](../../tests/unit/eval_stats/test_vvstat_tv.cpp) `[vvstat][TV-VV-018]` |

**Without a public test** <a id="tv-vv-003"></a>TV-VV-003, <a id="tv-vv-004"></a>TV-VV-004, <a id="tv-vv-015"></a>TV-VV-015 and <a id="tv-vv-017"></a>TV-VV-017.

## 14.12 Requirements summary

The Test column links to the index row for each limit defined there.

| ID | Requirement | Acceptance | Test |
|---|---|---|---|
| <a id="req-vv-001"></a>REQ-VV-001 | Every vector file shall conform to the [vector format](#1416-test-vector-file-format). | Zero format violations, including mismatches in the hashes of listed data files. | [tvlib.py](../../tools/vv/tvlib.py) `check` and [test_tv_harness.cpp](../../tests/unit/tv/test_tv_harness.cpp) `[TV][harness]` for loader cases. |
| <a id="req-vv-004"></a>REQ-VV-004 | Each vector file shall identify its generator in `meta.generator`. | A Python version string and an existing script whose SHA-256 matches `script_sha256` in 64 lowercase hexadecimal digits. | [tvlib.py](../../tools/vv/tvlib.py) `check` for the match and [test_tv_harness.cpp](../../tests/unit/tv/test_tv_harness.cpp) `[TV][harness]` for digest syntax. |
| <a id="req-vv-005"></a>REQ-VV-005 | The repository and distribution shall exclude MathWorks example and data files and MATLAB Coder output. | Same acceptance as [REQ-ARC-037](02_system_architecture.md#req-arc-037). | Not tested in the public suite. |
| <a id="req-vv-006"></a>REQ-VV-006 | The family decision shall apply Holm's adjustment and require a retest p-value for each rejected test. | [TV-VV-009](#tv-vv-009) must reproduce the rejection set and final decisions and reject a missing retest value. | [TST-VV-005](#tst-vv-005) |
| <a id="req-vv-007"></a>REQ-VV-007 | Checks against printed values shall allow for the precision of the source. | Errors within the source rounding limits. | [TV-RAD-001](06_radar_sensor_model.md#tv-rad-001) |
| <a id="req-vv-008"></a>REQ-VV-008 | Comparisons with results reported for other tracking systems shall give context only. | No pass or fail decision from a difference in reported performance. | Not tested in the public suite. |
| <a id="req-vv-009"></a>REQ-VV-009 | The sensor harness and verification statistics shall be linked only into test programs. | No [sensor harness](../../cmake/units/runctx.cmake) or [verification statistics](../../cmake/units/eval_stats.cmake) in `pharos.exe`. | Not tested in the public suite. |
| <a id="req-vv-010"></a>REQ-VV-010 | The sensor harness shall test the detection rate and independence between looks. | All five p-values above the cutoff at both sample sizes. | [TST-VV-012](#tst-vv-012) |
| <a id="req-vv-011"></a>REQ-VV-011 | The fixed-period sweep shall test for increasing pointing and position errors as revisit periods lengthen. | Run counts and both trends meet the limits. | [TST-VV-014](#tst-vv-014) |
| <a id="req-vv-012"></a>REQ-VV-012 | The sensor harness shall check `GATE-RELATIVE` range measurements through the sensor. | Detection counts within limits, exact bins and ranges. | [TST-VV-015](#tst-vv-015) |
| <a id="req-vv-013"></a>REQ-VV-013 | The deletion calculation shall derive the count of consecutive missed detections from the existence rule. | Exact counts, probabilities within tolerance. | [TV-VV-013](#tv-vv-013) |
| <a id="req-vv-014"></a>REQ-VV-014 | Under [the default sampling rule](11_evaluation_metrics.md#eq-11-006), the evaluator shall check for position-error loss between looks on the 20 Hz grid. | With `PREPOINT` disabled, the scripted case gives `F1` at 18,550,000 µs with reason `GRID`. | [TST-EVL-004](11_evaluation_metrics.md#tst-evl-004) |
| <a id="req-vv-015"></a>REQ-VV-015 | Under the [assumptions of the deadline bounds](08_resource_management.md#853-properties), EDF dispatch shall miss no deadline up to run end on a static task set that satisfies the sufficient condition [without reserved blocks](08_resource_management.md#eq-08-021) or [with periodic blocks](08_resource_management.md#eq-08-022). | No miss in the five-track case with blocks, whose bound is 0.27988. Relative error at most `1e-12` for the four task sets without blocks and `1e-9` for the bounds in the two reserved-block cases. | [TV-RRM-012](08_resource_management.md#tv-rrm-012), [TV-RRM-004](08_resource_management.md#tv-rrm-004) |
| <a id="req-vv-018"></a>REQ-VV-018 | The [golden check](#1471-golden-set) shall compare all six hashes and require run index 0 for the four named scenarios. | A temporary `SCN-BLAIR-T1` golden with matching hashes gives `PASS`. A changed track digest or run index 1 gives `FAIL`. The [smoke check](02_system_architecture.md#255-gui-start-and---verify-bundles) gives `FAIL` for a changed result hash. A missing folder gives `SKIP`. | [test_verify.cpp](../../tests/unit/cli/test_verify.cpp) `[cli][verify][golden]` |
| <a id="req-vv-026"></a>REQ-VV-026 | For fixed commands and random keys, extra queries of target state and radar cross section shall leave sensor results unchanged. | Same acceptance as [REQ-RAD-029](06_radar_sensor_model.md#req-rad-029). | [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor][REQ-RAD-029]` |
| <a id="req-vv-027"></a>REQ-VV-027 | The [MATLAB filter replay](#1437-system-level-matlab-replay) shall compare estimates at common times from confirmation onward. | The replay reports the ratio of PHAROS to reference root mean square error for position and velocity separately, using the same looks with finite errors. No pass limit applies. | [tracker_replay.m](../../tools/exp/tracker_replay.m), standalone comparison |
| <a id="req-vv-028"></a>REQ-VV-028 | The sensor shall omit false-alarm draws with false alarms set to `OFF`. | In the `OWN-ECHO` shared-bin cases with one or three dwells under both combination rules, zero draws with `OFF` and at least one with `ON`. | [test_sensor_cases.cpp](../../tests/unit/radar/test_sensor_cases.cpp) `[radar][sensor][REQ-RAD-038]` |

<a id="req-vv-016"></a>REQ-VV-016 ([mean lateness and mean revisit interval under overload](#1462-monotonicity-across-overload-levels)), <a id="req-vv-017"></a>REQ-VV-017 ([start delay and pointing error](#1463-the-causal-chain)) and <a id="req-vv-025"></a>REQ-VV-025 ([filter consistency](#14510-neesnis-consistency)) concern checks with no public test.
